#include "fix_stale_modifier_refs.h"

#include <cstdio>
#include <cstring>

namespace mts::stale_modifier_refs {
namespace {

using FnBeforeLoop = void* (__fastcall*)(void* self);

FnBeforeLoop o_before_loop = nullptr;
MtLogFn      g_log         = nullptr;
uintptr_t    g_exe         = 0;
size_t       g_exe_size    = 0;

constexpr uint32_t kMaxLogged = 64u;

template <typename T>
T load(const uint8_t* p) noexcept {
    T v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

// VirtualQuery needs milliseconds on a large heap region, so the last region is remembered
// for the length of one pass (the entries sit close together).
struct Region {
    uintptr_t begin = 0;
    uintptr_t end   = 0;
};
Region g_known;

bool readable(const void* p, size_t n) noexcept {
    uintptr_t at = reinterpret_cast<uintptr_t>(p);
    const uintptr_t end = at + n;
    if (at < 0x10000u || end < at) return false;
    if (at >= g_known.begin && end <= g_known.end) return true;
    while (at < end) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof(m)) || m.State != MEM_COMMIT ||
            (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            return false;
        }
        g_known.begin = reinterpret_cast<uintptr_t>(m.BaseAddress);
        g_known.end   = g_known.begin + m.RegionSize;
        at = g_known.end;
    }
    return true;
}

struct Text {
    const char* data   = nullptr;
    uint64_t    length = 0;
};

// The string header itself must be readable. An unlikely length means it is not a string.
bool read_string(const uint8_t* s, Text* out) noexcept {
    out->length = load<uint64_t>(s + kStringLength);
    const uint64_t capacity = load<uint64_t>(s + kStringCapacity);
    if (out->length > capacity || capacity < 15u || out->length > 0x4000u) return false;
    if (capacity < 16u) {
        out->data = reinterpret_cast<const char*>(s + kStringData);
        return true;
    }
    out->data = load<const char*>(s + kStringData);
    return readable(out->data, static_cast<size_t>(out->length) + 1u);
}

// The checks that do not need the list entry.
bool is_script_value(const uint8_t* value, uintptr_t image_base, size_t image_size, Text* place) noexcept {
    const uintptr_t vtable = load<uintptr_t>(value);
    if (vtable < image_base || vtable >= image_base + image_size) return false;
    const uint32_t number = load<uint32_t>(value + kValueModifier);
    if (number != kNoModifier && (number == 0u || number >= kMaxModifier)) return false;
    return read_string(value + kValuePlace, place);
}

Ref inspect_in_pass(const uint8_t* entry, uintptr_t image_base, size_t image_size) noexcept {
    const auto* const value = load<const uint8_t*>(entry + kEntryObject);
    if (!value) return Ref::Cleared;
    if (!readable(value, kValueSize)) return Ref::Unreadable;
    Text noted, now;
    if (!is_script_value(value, image_base, image_size, &now)) return Ref::Reused;
    if (!read_string(entry + kEntryPlace, &noted)) return Ref::OtherValue;
    const bool same = noted.length == now.length &&
                      std::memcmp(noted.data, now.data, static_cast<size_t>(now.length)) == 0;
    return same ? Ref::Live : Ref::OtherValue;
}

struct Verdict {
    Ref       ref     = Ref::Unreadable;
    bool      harmful = false;
    uint64_t  number  = 0; // what the address holds now, for the log
    uintptr_t vtable  = 0;
};

// Other threads can give memory back between the check and the read. That must not end the
// game: a value whose memory just disappeared is as gone as one that was gone before.
Verdict judge(const uint8_t* entry, uintptr_t image_base, size_t image_size) noexcept {
    Verdict v{};
    __try {
        v.ref = inspect_in_pass(entry, image_base, image_size);
        if (v.ref == Ref::Reused) {
            const auto* const value = load<const uint8_t*>(entry + kEntryObject);
            v.number = load<uint64_t>(value + kValueModifier);
            v.vtable = load<uintptr_t>(value);
            Text ignored;
            v.harmful = readable(value - kArrayShift, kValueSize) &&
                        is_script_value(value - kArrayShift, image_base, image_size, &ignored);
        }
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        g_known = {};
        v = Verdict{};
    }
    return v;
}

void* __fastcall hk_before_loop(void* self) {
    void* const result = o_before_loop(self);
    auto* const list = load<uint8_t*>(reinterpret_cast<const uint8_t*>(g_exe + kListGlobal));
    if (list && load<int32_t>(list + kListCount) > 0) {
        const Totals t = clear_stale(list, g_exe, g_exe_size, g_log);
        if (g_log) g_log("STALEREF entries=%u live=%u other_value=%u cleared=%u harmful=%u", t.entries, t.live, t.other, t.stale, t.harmful);
    }
    return result;
}

template <size_t N>
bool matches(uintptr_t at, const uint8_t (&sig)[N]) noexcept {
    return std::memcmp(reinterpret_cast<const void*>(at), sig, N) == 0;
}

} // namespace

Ref inspect(const uint8_t* entry, uintptr_t image_base, size_t image_size) noexcept {
    g_known = {};
    return inspect_in_pass(entry, image_base, image_size);
}

Totals clear_stale(uint8_t* list, uintptr_t image_base, size_t image_size, MtLogFn log_fn) noexcept {
    Totals t{};
    g_known = {};
    auto** const   data  = load<uint8_t**>(list + kListData);
    const int32_t  count = load<int32_t>(list + kListCount);
    for (int32_t i = 0; data && i < count; ++i) {
        uint8_t* const entry = data[i];
        if (!entry) continue;
        ++t.entries;
        const Verdict v = judge(entry, image_base, image_size);
        if (v.ref == Ref::Live) ++t.live;
        if (v.ref == Ref::OtherValue) ++t.other;
        if (v.ref != Ref::Unreadable && v.ref != Ref::Reused) continue;
        ++t.stale;
        if (v.harmful) ++t.harmful;
        if (log_fn && t.stale <= kMaxLogged) {
            Text name, place;
            const bool has_name  = read_string(entry + kEntryName, &name);
            const bool has_place = read_string(entry + kEntryPlace, &place);
            const bool in_exe    = v.vtable >= image_base && v.vtable < image_base + image_size;
            log_fn("STALEREF %s%s value=%p +1a8=%llx vtable=%s%llx modifier=%s %s",
                   v.ref == Ref::Reused ? "reused" : "unreadable", v.harmful ? " HARMFUL" : "",
                   static_cast<const void*>(load<const uint8_t*>(entry + kEntryObject)),
                   static_cast<unsigned long long>(v.number), in_exe ? "exe+" : "",
                   static_cast<unsigned long long>(in_exe ? v.vtable - image_base : v.vtable),
                   has_name ? name.data : "?", has_place ? place.data : "?");
        }
        std::memset(entry + kEntryObject, 0, sizeof(void*));
    }
    return t;
}

OptModuleResult init_fix_stale_modifier_refs(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "fix_stale_modifier_refs";
    if (!mts_env_bool(L"MTS_FIX_STALE_MODIFIER_REFS", false)) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_FIX_STALE_MODIFIER_REFS=0)");
        return res;
    }
    res.enabled = true;
    if (!ctx.exe_base || !matches(ctx.exe_base + kBeforeLoop, kBeforeLoopSig) ||
        !matches(ctx.exe_base + kLoop, kLoopSig) || !matches(ctx.exe_base + kWrite, kWriteSig)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    const auto* const base = reinterpret_cast<const uint8_t*>(ctx.exe_base);
    const auto* const nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    g_exe      = ctx.exe_base;
    g_exe_size = nt->OptionalHeader.SizeOfImage;
    g_log      = ctx.log_fn;
    res.installed = mts_install_detour("stale_modifier_refs", ctx.exe_base + kBeforeLoop, reinterpret_cast<void*>(&hk_before_loop),
                                       reinterpret_cast<void**>(&o_before_loop), kBeforeLoopSig, sizeof(kBeforeLoopSig));
    res.hooks_ok     = res.installed ? 1u : 0u;
    res.hooks_failed = res.installed ? 0u : 1u;
    std::snprintf(res.summary, sizeof(res.summary), "%s", res.installed ? "ACTIVE" : "failed");
    return res;
}

void shutdown_fix_stale_modifier_refs(bool process_terminating) {
    (void)process_terminating; // Detours are removed centrally by mts_uninstall_all_detours().
}

} // namespace mts::stale_modifier_refs
