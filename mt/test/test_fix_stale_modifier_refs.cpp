// Unit tests for fix_stale_modifier_refs: only entries that point at foreign memory are cleared.
#include "fix_stale_modifier_refs.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

using namespace mts::stale_modifier_refs;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

template <typename T>
static void put(uint8_t* p, T v) { std::memcpy(p, &v, sizeof(v)); }
template <typename T>
static T get(const uint8_t* p) { T v; std::memcpy(&v, p, sizeof(v)); return v; }

static void put_string(uint8_t* s, const char* text) {
    const size_t n = std::strlen(text);
    put<uint64_t>(s + kStringLength, n);
    put<uint64_t>(s + kStringCapacity, n < 16 ? 15u : n);
    if (n < 16) std::memcpy(s + kStringData, text, n + 1);
    else        put<const char*>(s + kStringData, text);
}

constexpr const char* kLong  = "file: common/component_templates/00_utilities.txt:77";
constexpr const char* kLong2 = "file: common/component_templates/00_utilities.txt:78";

struct Pair {
    alignas(16) uint8_t entry[0x70] = {};
    alignas(16) uint8_t value[kValueSize] = {};
    Pair(uintptr_t vtable, const char* place) {
        put<uint8_t*>(entry + kEntryObject, value);
        put_string(entry + kEntryPlace, place);
        put_string(entry + kEntryName, "shipsize_test_hull_add");
        put<uintptr_t>(value, vtable);
        put<uint32_t>(value + kValueModifier, kNoModifier);
        put_string(value + kValuePlace, place);
    }
};

// Gives the memory of the next entry back while a pass is running, as another thread could.
static uint8_t* g_vanishing = nullptr;
static void free_while_logging(const char*, ...) {
    if (g_vanishing) VirtualFree(g_vanishing, 0, MEM_RELEASE);
    g_vanishing = nullptr;
}

static LONG WINAPI report_crash(EXCEPTION_POINTERS* e) {
    std::printf("[FAIL] crashed: code %lx at exe+%llx, address %llx\n", e->ExceptionRecord->ExceptionCode,
                static_cast<unsigned long long>(e->ContextRecord->Rip - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),
                static_cast<unsigned long long>(e->ExceptionRecord->ExceptionInformation[1]));
    std::fflush(stdout);
    return EXCEPTION_EXECUTE_HANDLER;
}

static uint8_t* must_alloc(void* at, size_t size, DWORD type, DWORD protect) {
    void* const p = VirtualAlloc(at, size, type, protect);
    if (!p) {
        std::printf("[FAIL] no memory for the test, error %lu\n", GetLastError());
        std::exit(1);
    }
    return static_cast<uint8_t*>(p);
}

int main() {
    SetUnhandledExceptionFilter(&report_crash);
    constexpr uintptr_t kImage = 0x140000000ull;
    constexpr size_t    kSize  = 0x3a68000u;
    constexpr uintptr_t kVt    = kImage + 0x2534510u;

    Pair live(kVt, kLong), live_short(kVt, "a.txt:1"), moved(kVt, kLong), reused(0x3020202020202020ull, kLong);
    Pair resolved(kVt, kLong), other_place(kVt, kLong), cleared(kVt, kLong), broken_text(kVt, kLong);
    put<uint32_t>(resolved.value + kValueModifier, 0xfc39u);
    put_string(other_place.value + kValuePlace, kLong2);
    put<uint8_t*>(cleared.entry + kEntryObject, nullptr);
    put<const char*>(broken_text.value + kValuePlace + kStringData, reinterpret_cast<const char*>(0x31));

    check(inspect(live.entry, kImage, kSize) == Ref::Live, "a value that is still there stays listed");
    check(inspect(live_short.entry, kImage, kSize) == Ref::Live, "same with a short inline file name");
    check(inspect(reused.entry, kImage, kSize) == Ref::Reused, "text where the vtable was");
    check(inspect(resolved.entry, kImage, kSize) == Ref::Live, "a value that already has a number");
    put<uint32_t>(resolved.value + kValueModifier, 0x656e6f6eu);
    check(inspect(resolved.entry, kImage, kSize) == Ref::Reused, "text where the number was");
    put<uint32_t>(resolved.value + kValueModifier, 0u);
    check(inspect(resolved.entry, kImage, kSize) == Ref::Reused, "zero where the number was");
    check(inspect(other_place.entry, kImage, kSize) == Ref::OtherValue, "another value from a different line (reversed list)");
    check(inspect(broken_text.entry, kImage, kSize) == Ref::Reused, "file name pointer leads nowhere");
    check(inspect(cleared.entry, kImage, kSize) == Ref::Cleared, "entry without address");

    // The value sits at the end of a page; the next page is not readable.
    auto* const pages = must_alloc(nullptr, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    DWORD old = 0;
    VirtualProtect(pages + 0x1000, 0x1000, PAGE_NOACCESS, &old);
    uint8_t* const edge = pages + 0x1000 - kValueSize;
    std::memcpy(edge, moved.value, kValueSize);
    put<uint8_t*>(moved.entry + kEntryObject, edge);
    check(inspect(moved.entry, kImage, kSize) == Ref::Live, "a value that ends at the last readable byte");
    put<uint8_t*>(moved.entry + kEntryObject, edge + 0x10);
    check(inspect(moved.entry, kImage, kSize) == Ref::Unreadable, "a value that reaches into unreadable memory");
    VirtualFree(pages, 0, MEM_RELEASE);
    put<uint8_t*>(moved.entry + kEntryObject, edge);
    check(inspect(moved.entry, kImage, kSize) == Ref::Unreadable, "memory was given back");

    uint8_t* entries[] = { live.entry, reused.entry, nullptr, cleared.entry, moved.entry, live_short.entry, resolved.entry, other_place.entry };
    alignas(16) uint8_t list[0x18] = {};
    put<uint8_t**>(list + kListData, entries);
    put<int32_t>(list + kListCount, 8);
    uint8_t before[kValueSize];
    std::memcpy(before, reused.value, kValueSize);
    const Totals t = clear_stale(list, kImage, kSize, nullptr);
    check(t.entries == 7 && t.live == 2 && t.other == 1 && t.stale == 3, "counts");
    check(get<uint8_t*>(other_place.entry) == other_place.value, "an entry that points to another value is left to the game");
    check(get<uint8_t*>(live.entry) == live.value && get<uint8_t*>(live_short.entry) == live_short.value, "live entries keep their address");
    check(!get<uint8_t*>(reused.entry) && !get<uint8_t*>(moved.entry) && !get<uint8_t*>(resolved.entry), "stale entries are cleared");
    check(std::memcmp(before, reused.value, kValueSize) == 0, "the foreign memory itself is not touched");
    const Totals again = clear_stale(list, kImage, kSize, nullptr);
    check(again.stale == 0 && again.live == 2, "a second pass finds nothing new");

    // The crash: a single value in use, noted address 8 bytes further.
    alignas(16) uint8_t in_use[kValueSize + 16] = {};
    put<uintptr_t>(in_use, kVt);
    put<uint32_t>(in_use + kValueModifier, kNoModifier);
    put_string(in_use + kValuePlace, "a.txt:1");
    Pair shifted(kVt, kLong), into_garbage(0x20ull, kLong);
    put<uint8_t*>(shifted.entry + kEntryObject, in_use + kArrayShift);
    uint8_t* crash_entries[] = { shifted.entry, into_garbage.entry };
    put<uint8_t**>(list + kListData, crash_entries);
    put<int32_t>(list + kListCount, 2);
    const Totals crash = clear_stale(list, kImage, kSize, nullptr);
    check(crash.stale == 2 && crash.harmful == 1, "the damage seen in the crashes is recognised");
    check(!get<uint8_t*>(shifted.entry), "and prevented");

    // Memory that disappears between the check and the read.
    uint8_t* const shared = must_alloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    std::memcpy(shared + 0x800, live.value, kValueSize);
    Pair first(kVt, kLong), second(kVt, kLong);
    put<uint8_t*>(first.entry + kEntryObject, shared); // zeros: stale, so the pass logs it
    put<uint8_t*>(second.entry + kEntryObject, shared + 0x800);
    uint8_t* vanishing_entries[] = { first.entry, second.entry };
    put<uint8_t**>(list + kListData, vanishing_entries);
    g_vanishing = shared;
    const Totals gone_midway = clear_stale(list, kImage, kSize, &free_while_logging);
    check(!g_vanishing && gone_midway.stale == 2 && !get<uint8_t*>(second.entry), "memory that disappears during the pass does no harm");

    // Switch and code checks.
    auto* const image = must_alloc(nullptr, 0x3a68000u, MEM_RESERVE, PAGE_NOACCESS);
    const uint32_t parts[] = { 0u, kBeforeLoop & ~0xfffu, kLoop & ~0xfffu, kListGlobal & ~0xfffu };
    for (const uint32_t at : parts) {
        must_alloc(image + at, 0x1000, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    }
    put<int32_t>(image + 0x3c, 0x80);
    reinterpret_cast<IMAGE_NT_HEADERS64*>(image + 0x80)->OptionalHeader.SizeOfImage = 0x3a68000u;
    mts::MtContext ctx{};
    ctx.exe_base = reinterpret_cast<uintptr_t>(image);
    SetEnvironmentVariableW(L"MTS_FIX_STALE_MODIFIER_REFS", nullptr);
    mts::OptModuleResult r = init_fix_stale_modifier_refs(ctx);
    check(!r.enabled && !r.installed, "off by default");
    SetEnvironmentVariableW(L"MTS_FIX_STALE_MODIFIER_REFS", L"1");
    std::memcpy(image + kBeforeLoop, kBeforeLoopSig, sizeof(kBeforeLoopSig));
    std::memcpy(image + kLoop, kLoopSig, sizeof(kLoopSig));
    r = init_fix_stale_modifier_refs(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "refuses when one of the three places differs");
    std::memcpy(image + kWrite, kWriteSig, sizeof(kWriteSig));
    // Stand-in body after the known bytes: undo the prologue and return.
    const uint8_t body[] = { 0x48, 0x83, 0xc4, 0x20, 0x48, 0x8b, 0x5c, 0x24, 0x18, 0x5e, 0xc3 }; // add rsp,20h; mov rbx,[rsp+18h]; pop rsi; ret
    std::memcpy(image + kBeforeLoop + sizeof(kBeforeLoopSig), body, sizeof(body));
    r = init_fix_stale_modifier_refs(ctx);
    check(r.installed && r.hooks_ok == 1u, "installs on the known code");
    put<uintptr_t>(live.value, ctx.exe_base + 0x2534510u);
    Pair gone(0x20ull, kLong);
    uint8_t* game_entries[] = { live.entry, gone.entry };
    put<uint8_t**>(list + kListData, game_entries);
    put<int32_t>(list + kListCount, 2);
    put<uint8_t*>(image + kListGlobal, list);
    alignas(16) uint8_t self[0x20] = {};
    reinterpret_cast<void* (__fastcall*)(void*)>(image + kBeforeLoop)(self);
    check(get<uint8_t*>(live.entry) == live.value && !get<uint8_t*>(gone.entry), "the detour cleans the game's list");
    put<uint8_t*>(image + kListGlobal, nullptr);
    reinterpret_cast<void* (__fastcall*)(void*)>(image + kBeforeLoop)(self);
    check(true, "no list yet: nothing happens");
    shutdown_fix_stale_modifier_refs(false);

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
