#include "opt_load_lookup.h"

#include "game_code.h"
#include "stub_call.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace mts::load_lookup {
namespace {

constexpr uint32_t kThings    = 0x02a427a8u; // list of things to do after loading
constexpr size_t   kThingList = 0x08;        // List in it
constexpr uint32_t kRemove    = 0x01d7d380u; // removes all entries of an object
constexpr uint32_t kInsert    = 0x01d7d970u; // the only place that adds an entry

constexpr uint32_t kModifiers  = 0x02a42d50u; // List
constexpr uint32_t kName       = 0x002d49bbu; // r8d: hash of the name, edi: becomes its place
constexpr uint32_t kNameFound  = 0x002d49fdu;
constexpr uint32_t kNameNone   = 0x002d49ebu;
constexpr uint32_t kNew        = 0x004040fdu; // ebx: hash of the name, r8: becomes its entry
constexpr uint32_t kNewFound   = 0x00404249u;
constexpr uint32_t kNewNone    = 0x0040412eu; // eax: number of entries
constexpr uint32_t kWrite      = 0x00408160u; // r14: place of the entry that is written next

constexpr uint8_t kNameBefore[7]  = { 0x4c, 0x63, 0x0d, 0x9a, 0xe3, 0x76, 0x02 }; // movsxd r9, [number of modifiers]
constexpr uint8_t kNewBefore[7]   = { 0x48, 0x63, 0x05, 0x58, 0xec, 0x63, 0x02 }; // movsxd rax, [number of modifiers]
constexpr uint8_t kWriteBefore[7] = { 0x49, 0x69, 0xfe, 0xb0, 0x00, 0x00, 0x00 }; // imul rdi, r14, 0B0h
constexpr uint8_t kRemoveSig[]    = { 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x53, 0x55, 0x56, 0x57 };
constexpr uint8_t kInsertSig[]    = { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 };

constexpr game::Code kThingCodes[] = {
    { 0x01d7d380u, 0x01d7d72fu, 0x1d71510053250930ull },
    { 0x01d7d970u, 0x01d7dae7u, 0xd5e8b0cdad885bc2ull },
    { 0x01d7d7d0u, 0x01d7d881u, 0x5c4b398a981193bdull },
};
constexpr game::Code kModifierCodes[] = {
    { 0x002d4990u, 0x002d4a03u, 0x151fbfe0f6425926ull },
    { 0x004040c0u, 0x00404134u, 0x679f562921aa2228ull },
    { 0x00404249u, 0x00404252u, 0x3560584660f86eb0ull },
    { 0x00407f60u, 0x004081aau, 0x3022dd4a0551ace7ull },
};

constexpr uint64_t kLogEvery = 1u << 20; // questions of one kind

MtLogFn     g_log       = nullptr;
bool        g_verify    = false;
bool        g_active    = false;
uint8_t*    g_things    = nullptr;
RemoveFn    g_remove    = nullptr;
InsertFn    g_insert    = nullptr;
const List* g_modifiers = nullptr;
// Never freed: threads of the game may still use them at the end.
Owners*     g_owners    = nullptr;
FirstPlace* g_places    = nullptr;

std::atomic<DWORD>    g_thread{ 0 };   // the one that uses the list of things to do
std::atomic<bool>     g_off{ false };  // another thread uses it as well
std::atomic<uint64_t> g_nothing{ 0 }, g_removed{ 0 }, g_names{ 0 }, g_searched{ 0 };
std::atomic<uint32_t> g_wrong{ 0 };

const List& things() noexcept { return *reinterpret_cast<const List*>(g_things + kThingList); }

void report() noexcept {
    if (!g_log) return;
    g_log("LOADLOOKUP objects nothing=%llu removed=%llu left=%d recounts=%llu off=%d | modifiers asked=%llu searched=%llu known=%d | verify=%d wrong=%u",
          static_cast<unsigned long long>(g_nothing.load()), static_cast<unsigned long long>(g_removed.load()), g_things ? things().count : 0,
          static_cast<unsigned long long>(g_owners ? g_owners->recounts() : 0), g_off.load(), static_cast<unsigned long long>(g_names.load()),
          static_cast<unsigned long long>(g_searched.load()), g_modifiers ? g_modifiers->count : 0, g_verify, g_wrong.load());
}

void add_one(std::atomic<uint64_t>& n) noexcept {
    if ((n.fetch_add(1, std::memory_order_relaxed) + 1) % kLogEvery == 0) report();
}

void wrong(const char* what, long long is, long long should_be) noexcept {
    if (g_wrong.fetch_add(1, std::memory_order_relaxed) < 20 && g_log) g_log("LOADLOOKUP WRONG %s: %lld instead of %lld", what, is, should_be);
}

// The game uses this list without a lock, so it can only be one thread. Should that ever be wrong,
// the game's own functions do all of the work again.
bool may_use(const uint8_t* list) noexcept {
    if (list != g_things || g_off.load(std::memory_order_relaxed)) return false;
    const DWORD me    = GetCurrentThreadId();
    DWORD       owner = g_thread.load(std::memory_order_relaxed);
    if (owner == me || (owner == 0 && g_thread.compare_exchange_strong(owner, me))) return true;
    if (!g_off.exchange(true) && g_log) g_log("LOADLOOKUP off: threads %lu and %lu use the list", owner, me);
    return false;
}

int32_t __fastcall place_of(uint32_t key) noexcept {
    const List& l = *g_modifiers;
    add_one(g_names);
    int32_t i = -1;
    try {
        i = g_places->find(l, key);
    } catch (...) { // no memory
        g_searched.fetch_add(1, std::memory_order_relaxed);
        return FirstPlace::search(l, key);
    }
    if (g_verify) {
        if (const int32_t right = FirstPlace::search(l, key); right != i) {
            wrong("modifier", i, right);
            return right;
        }
    }
    return i;
}

const uint8_t* __fastcall entry_of(uint32_t key) noexcept {
    const int32_t i = place_of(key);
    return i < 0 ? nullptr : g_modifiers->entries + static_cast<size_t>(i) * FirstPlace::kEntry;
}

void __fastcall written(int32_t place) noexcept { g_places->written(place); }

} // namespace

void __fastcall remove_owner(uint8_t* list, const void* owner) {
    if (!may_use(list)) return g_remove(list, owner);
    bool has = true;
    try {
        has = g_owners->has(things(), owner);
    } catch (...) { // no memory
    }
    add_one(has ? g_removed : g_nothing);
    if (!has && !g_verify) return;
    const int32_t before = things().count;
    g_remove(list, owner);
    if (!has && things().count != before) wrong("entries of an object", 0, before - things().count);
    g_owners->removed(things(), owner);
}

void* __fastcall insert_entry(uint8_t* list, int32_t place, const uint8_t* entry) {
    if (!may_use(list)) return g_insert(list, place, entry);
    const void* const owner   = Owners::owner_of(entry);
    const bool        in_step = g_owners->before_adding(things());
    void* const       r       = g_insert(list, place, entry);
    try {
        g_owners->added(things(), owner, in_step);
    } catch (...) { // no memory: the number of entries does not match now, so they are counted again
    }
    return r;
}

void use_list(uint8_t* list, RemoveFn remove, InsertFn insert, bool verify) {
    g_things = list;
    g_remove = remove;
    g_insert = insert;
    g_verify = verify;
    g_owners = new Owners;
    g_thread = 0;
    g_off    = false;
}

void use_modifiers(const List* modifiers, bool verify) {
    g_modifiers = modifiers;
    g_verify    = verify;
    g_places    = new FirstPlace;
}

// The next two leave the search out: they do not return to the place they are called from.
bool install_name(uintptr_t at, const uint8_t (&before)[7], uintptr_t found, uintptr_t missing) {
    uint8_t stub[56] = {
        0x48, 0x83, 0xc4, 0x08,             // add  rsp, 8
        0x44, 0x89, 0xc1,                   // mov  ecx, r8d
        0xff, 0x15, 0x13, 0x00, 0x00, 0x00, // call [stub + 32]
        0x85, 0xc0,                         // test eax, eax
        0x78, 0x08,                         // js   +8
        0x89, 0xc7,                         // mov  edi, eax
        0xff, 0x25, 0x0f, 0x00, 0x00, 0x00, // jmp  [stub + 40]
        0xff, 0x25, 0x11, 0x00, 0x00, 0x00, // jmp  [stub + 48]
    };
    const auto work = &place_of;
    std::memcpy(stub + 32, &work, sizeof(work));
    std::memcpy(stub + 40, &found, sizeof(found));
    std::memcpy(stub + 48, &missing, sizeof(missing));
    return install_stub_call("load_lookup_name", at, before, stub);
}

bool install_new(uintptr_t at, const uint8_t (&before)[7], uintptr_t found, uintptr_t missing) {
    uint8_t stub[80] = {
        0x48, 0x83, 0xc4, 0x08,                   // add  rsp, 8
        0x89, 0xd9,                               // mov  ecx, ebx
        0xff, 0x15, 0x24, 0x00, 0x00, 0x00,       // call [stub + 48]
        0x48, 0x85, 0xc0,                         // test rax, rax
        0x74, 0x09,                               // je   +9
        0x49, 0x89, 0xc0,                         // mov  r8, rax
        0xff, 0x25, 0x1e, 0x00, 0x00, 0x00,       // jmp  [stub + 56]
        0x48, 0x8b, 0x05, 0x27, 0x00, 0x00, 0x00, // mov  rax, [stub + 72]
        0x8b, 0x00,                               // mov  eax, [rax]
        0xff, 0x25, 0x17, 0x00, 0x00, 0x00,       // jmp  [stub + 64]
    };
    const auto           work  = &entry_of;
    const int32_t* const count = &g_modifiers->count;
    std::memcpy(stub + 48, &work, sizeof(work));
    std::memcpy(stub + 56, &found, sizeof(found));
    std::memcpy(stub + 64, &missing, sizeof(missing));
    std::memcpy(stub + 72, &count, sizeof(count));
    return install_stub_call("load_lookup_new", at, before, stub);
}

bool install_write(uintptr_t at, const uint8_t (&before)[7]) {
    uint8_t stub[40] = {
        0x49, 0x69, 0xfe, 0xb0, 0x00, 0x00, 0x00, // imul rdi, r14, 0B0h
        0x48, 0x83, 0xec, 0x28,                   // sub  rsp, 28h
        0x44, 0x89, 0xf1,                         // mov  ecx, r14d
        0xff, 0x15, 0x0c, 0x00, 0x00, 0x00,       // call [stub + 32]
        0x48, 0x83, 0xc4, 0x28,                   // add  rsp, 28h
        0xc3,                                     // ret
    };
    const auto work = &written;
    std::memcpy(stub + 32, &work, sizeof(work));
    return install_stub_call("load_lookup_write", at, before, stub);
}

uint32_t wrong_answers() noexcept { return g_wrong.load(); }

OptModuleResult init_opt_load_lookup(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_load_lookup";
    const int mask = mts_env_int(L"MTS_OPT_LOAD_LOOKUP_MASK", 0) & 3;
    if (mask == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_LOAD_LOOKUP_MASK=0)");
        return res;
    }
    res.enabled = true;
    const uintptr_t exe = ctx.exe_base;
    if (!exe || !game::same_code(exe, kThingCodes) || !game::same_code(exe, kModifierCodes)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    g_log = ctx.log_fn;
    const bool verify = mts_env_bool(L"MTS_OPT_LOAD_LOOKUP_VERIFY", false);
    bool things_ok = false, modifiers_ok = false;
    if (mask & 1) {
        use_list(reinterpret_cast<uint8_t*>(exe + kThings), nullptr, nullptr, verify);
        // First the one that adds: without it the other one is of no use.
        things_ok = mts_install_detour("LoadLookup_insert", exe + kInsert, reinterpret_cast<void*>(&insert_entry), reinterpret_cast<void**>(&g_insert), kInsertSig, sizeof(kInsertSig)) &&
                    mts_install_detour("LoadLookup_remove", exe + kRemove, reinterpret_cast<void*>(&remove_owner), reinterpret_cast<void**>(&g_remove), kRemoveSig, sizeof(kRemoveSig));
        ++(things_ok ? res.hooks_ok : res.hooks_failed);
    }
    if (mask & 2) {
        use_modifiers(reinterpret_cast<const List*>(exe + kModifiers), verify);
        modifiers_ok = install_write(exe + kWrite, kWriteBefore) && install_name(exe + kName, kNameBefore, exe + kNameFound, exe + kNameNone) &&
                       install_new(exe + kNew, kNewBefore, exe + kNewFound, exe + kNewNone);
        ++(modifiers_ok ? res.hooks_ok : res.hooks_failed);
    }
    g_active = res.installed = res.hooks_ok > 0;
    std::snprintf(res.summary, sizeof(res.summary), "%s things=%d modifiers=%d verify=%d", res.hooks_failed ? "INCOMPLETE" : "ACTIVE", things_ok, modifiers_ok, verify);
    return res;
}

void shutdown_opt_load_lookup(bool process_terminating) {
    (void)process_terminating; // The patches are taken back centrally by mts_uninstall_all_detours().
    if (!g_active) return;
    g_active = false;
    report();
}

void append_opt_load_lookup_json(char* buf, size_t buf_cap, size_t* pos) {
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"active\": %s, \"nothing\": %llu, \"removed\": %llu, \"names\": %llu, \"wrong\": %u}",
                     g_active ? "true" : "false", static_cast<unsigned long long>(g_nothing.load()), static_cast<unsigned long long>(g_removed.load()),
                     static_cast<unsigned long long>(g_names.load()), g_wrong.load());
}

} // namespace mts::load_lookup
