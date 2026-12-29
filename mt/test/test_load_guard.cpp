#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Allow unit test replay to intercept VirtualQuery cleanly when requested.
static bool g_vq_mock_enabled = false;
static uintptr_t g_vq_mock_addr = 0;
static DWORD g_vq_mock_state = 0;
static DWORD g_vq_mock_protect = 0;
static SIZE_T g_vq_mock_region = 4096;
static unsigned g_vq_mock_calls = 0;

static SIZE_T WINAPI test_virtual_query(LPCVOID addr, PMEMORY_BASIC_INFORMATION info, SIZE_T sz) {
    if (g_vq_mock_enabled && reinterpret_cast<uintptr_t>(addr) == g_vq_mock_addr && sz == sizeof(*info)) {
        ++g_vq_mock_calls;
        *info = {};
        info->BaseAddress = const_cast<void*>(addr);
        info->State       = g_vq_mock_state;
        info->Protect     = g_vq_mock_protect;
        info->RegionSize  = g_vq_mock_region;
        return sizeof(*info);
    }
    return VirtualQuery(addr, info, sz);
}

#define VirtualQuery test_virtual_query
#include "../src/trigger_load_guard.h"
#undef VirtualQuery

#include "../src/config.h"
#include "../src/hook.h"
#include "../src/opt_s4_ai.h"

namespace {

using namespace mts::load_guard;

int g_pass = 0;
int g_fail = 0;

void check_cond(bool cond, const char* msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", msg);
    }
}

void dummy_valid_fn() {}
void dummy_alt_fn() {}

bool allow_alt_fn(uintptr_t addr) noexcept {
    return addr == reinterpret_cast<uintptr_t>(&dummy_alt_fn);
}

bool is_exec_image_code(uintptr_t addr) noexcept {
    if (addr < 0x10000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) == 0u) return false;
    if (mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE) return false;
    constexpr DWORD kExecMask =
        PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (mbi.Protect & kExecMask) != 0u && (mbi.Protect & PAGE_GUARD) == 0u;
}

uint32_t ref_fnv1a_8bytes(uintptr_t v) {
    uint8_t bytes[8]{};
    std::memcpy(bytes, &v, 8);
    uint32_t h = 0x811c9dc5u;
    for (int i = 0; i < 8; ++i) {
        h ^= bytes[i];
        h *= 0x01000193u;
    }
    return h;
}

// ============================================================================
// Test 1: INI / Env Gating & Precedence (config.h / config.cpp)
// ============================================================================
void test_config_gating() {
    std::printf("[Test 1] INI gating & env-var-wins precedence...\n");
    const wchar_t* keys[] = {
        mts::config_keys::kLoadGuard,
        mts::config_keys::kLoadGuardValidate,
        mts::config_keys::kLoadGuardResolve
    };
    for (const wchar_t* k : keys) SetEnvironmentVariableW(k, nullptr);

    auto c0 = mts::config_read_load_guard();
    check_cond(!c0.enable && c0.enable_validate && c0.enable_resolve,
               "default config is enable=false, validate=true, resolve=true");

    const char ini1[] =
        "[load_guard]\r\n"
        "MTS_OPT_LOAD_GUARD = 1\r\n"
        "MTS_OPT_LOAD_GUARD_VALIDATE = 0\r\n"
        "MTS_OPT_LOAD_GUARD_RESOLVE = yes\r\n";
    auto r1 = mts::config_apply_ini_buffer(ini1, sizeof(ini1) - 1);
    check_cond(r1.keys_loaded == 3u, "INI loaded all 3 load-guard keys");
    auto c1 = mts::config_read_load_guard();
    check_cond(c1.enable && !c1.enable_validate && c1.enable_resolve,
               "INI parsed enable=true, validate=false, resolve=true");

    for (const wchar_t* k : keys) SetEnvironmentVariableW(k, nullptr);
    SetEnvironmentVariableW(mts::config_keys::kLoadGuard, L"0");
    SetEnvironmentVariableW(mts::config_keys::kLoadGuardResolve, L"off");
    const char ini2[] =
        "MTS_OPT_LOAD_GUARD = 1\n"
        "MTS_OPT_LOAD_GUARD_VALIDATE = invalid_bool\n"
        "MTS_OPT_LOAD_GUARD_RESOLVE = 1\n";
    auto r2 = mts::config_apply_ini_buffer(ini2, sizeof(ini2) - 1);
    check_cond(r2.keys_skipped_env == 2u && r2.keys_loaded == 1u,
               "pre-existing env vars strictly override INI");
    auto c2 = mts::config_read_load_guard();
    check_cond(!c2.enable && c2.enable_validate && !c2.enable_resolve,
               "env overrides honored and invalid bool falls back to default true");

    for (const wchar_t* k : keys) SetEnvironmentVariableW(k, nullptr);
}

// ============================================================================
// Test 2: S2, A4, 4 Siblings, Bonus 0x01BFBB80, Page States & Replay
// ============================================================================
void test_validate_sites_and_pages() {
    std::printf("[Test 2] ValidateAllTriggers guards & real page-state tests...\n");
    constexpr uintptr_t kFakeBase = 0x140000000ULL;
    const uintptr_t fn_valid = reinterpret_cast<uintptr_t>(&dummy_valid_fn);
    const uintptr_t fn_alt   = reinterpret_cast<uintptr_t>(&dummy_alt_fn);
    const uintptr_t code_lo  = fn_valid;
    const uintptr_t code_hi  = fn_valid + 1u;

    uintptr_t vt_s1[2]{ 0, fn_valid };
    uintptr_t vt_s17[18]{};
    vt_s17[1]  = fn_valid;
    vt_s17[17] = fn_valid;

    struct Child { uintptr_t vt; };
    struct SubChild { uintptr_t pad; uintptr_t vt; };
    Child child_ok{ reinterpret_cast<uintptr_t>(vt_s1) };
    Child child_b_ok{ reinterpret_cast<uintptr_t>(vt_s17) };
    SubChild sub_ok{ 0xDEADu, reinterpret_cast<uintptr_t>(vt_s1) };

    alignas(16) uint8_t trig[0x500]{};
    auto set_ptr = [&](size_t off, uintptr_t v) {
        std::memcpy(trig + off, &v, sizeof(v));
    };

    ValidatePassCounters pass{};
    auto run_site = [&](uint32_t rva, uintptr_t ro_lo = 0, uintptr_t ro_hi = 0,
                        OtherCodeFn other = allow_alt_fn) {
        return check_validate_target(trig, kFakeBase + rva, kFakeBase, ro_lo, ro_hi, code_lo, code_hi, other, pass);
    };

    // 2a. Unguarded validator bypasses immediately
    std::memset(trig, 0, sizeof(trig));
    auto r_ug = run_site(0x001C9600u);
    check_cond(r_ug.allow_call && pass.checked[static_cast<size_t>(SiteId::S2_1B67D00)] == 0,
               "unguarded RVA 0x001C9600 allowed with 0 checks");

    // 2b. S2 (0x01B67D00): valid in-game ro, valid out-of-game, third-party code, null/unaligned/bad method
    set_ptr(0x78u, reinterpret_cast<uintptr_t>(&child_ok));
    check_cond(run_site(rva::kS2NestedValidate, reinterpret_cast<uintptr_t>(vt_s1),
                        reinterpret_cast<uintptr_t>(vt_s1) + sizeof(vt_s1)).allow_call,
               "S2 healthy child in .rdata fast path -> ok");
    check_cond(run_site(rva::kS2NestedValidate).allow_call,
               "S2 healthy child via VirtualQuery -> ok");
    vt_s1[1] = fn_alt;
    check_cond(run_site(rva::kS2NestedValidate).allow_call,
               "S2 third-party exec method -> ok");
    vt_s1[1] = 0u;
    auto r_s2_zero = run_site(rva::kS2NestedValidate);
    check_cond(!r_s2_zero.allow_call && r_s2_zero.status == Status::invalid_method,
               "S2 null method -> invalid_method");
    vt_s1[1] = fn_valid;

    // Non-executable RW page as vtable[1] target rejected by is_exec_image_code
    void* rw_page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check_cond(rw_page != nullptr, "allocated RW non-exec page");
    if (rw_page) {
        std::memset(rw_page, 0xC3, 16);
        vt_s1[1] = reinterpret_cast<uintptr_t>(rw_page);
        auto r_nx = run_site(rva::kS2NestedValidate, 0, 0, &is_exec_image_code);
        check_cond(!r_nx.allow_call && r_nx.status == Status::invalid_method,
                   "S2 non-executable PAGE_READWRITE method rejected");
        VirtualFree(rw_page, 0, MEM_RELEASE);
        vt_s1[1] = fn_valid;
    }

    // MEM_RESERVE / PAGE_NOACCESS / PAGE_GUARD / MEM_FREE page-state tests
    void* page = VirtualAlloc(nullptr, 65536, MEM_RESERVE, PAGE_NOACCESS);
    check_cond(page != nullptr, "reserved test page");
    if (page) {
        // MEM_RESERVE as vtable
        child_ok.vt = reinterpret_cast<uintptr_t>(page);
        check_cond(run_site(rva::kS2NestedValidate).status == Status::unreadable_table,
                   "S2 MEM_RESERVE vtable -> unreadable_table");
        // PAGE_NOACCESS committed as vtable
        void* comm = VirtualAlloc(page, 4096, MEM_COMMIT, PAGE_NOACCESS);
        check_cond(comm == page, "committed PAGE_NOACCESS page");
        check_cond(run_site(rva::kS2NestedValidate).status == Status::unreadable_table,
                   "S2 PAGE_NOACCESS vtable -> unreadable_table");
        // PAGE_GUARD as vtable
        DWORD old_p = 0;
        VirtualProtect(page, 4096, PAGE_READONLY | PAGE_GUARD, &old_p);
        check_cond(run_site(rva::kS2NestedValidate).status == Status::unreadable_table,
                   "S2 PAGE_GUARD vtable -> unreadable_table");
        // Child pointer itself pointing to PAGE_NOACCESS -> unreadable_reference
        VirtualProtect(page, 4096, PAGE_NOACCESS, &old_p);
        set_ptr(0x78u, reinterpret_cast<uintptr_t>(page));
        check_cond(run_site(rva::kS2NestedValidate).status == Status::unreadable_reference,
                   "S2 PAGE_NOACCESS child -> unreadable_reference");

        // Region-size boundary check for A4 childB (slot 17 needs 18 * 8 = 144 bytes)
        VirtualProtect(page, 4096, PAGE_READWRITE, &old_p);
        set_ptr(0xC8u, reinterpret_cast<uintptr_t>(&child_ok));
        child_ok.vt = reinterpret_cast<uintptr_t>(vt_s1);
        const uintptr_t page_end = reinterpret_cast<uintptr_t>(page) + 4096u;
        // 136 bytes left in region -> too small for slot 17 (needs 144)
        Child child_b_short{ page_end - 136u };
        set_ptr(0xD0u, reinterpret_cast<uintptr_t>(&child_b_short));
        auto r_short = run_site(rva::kA4ScriptedValidate);
        check_cond(!r_short.allow_call && r_short.failed_site == SiteId::A4_1B01980_B &&
                       r_short.status == Status::unreadable_table,
                   "A4 childB slot 17 truncated region (136B < 144B) -> unreadable_table");
        // Exactly 144 bytes left -> readable!
        uintptr_t* exact_vt = reinterpret_cast<uintptr_t*>(page_end - 144u);
        exact_vt[17] = fn_valid;
        child_b_short.vt = reinterpret_cast<uintptr_t>(exact_vt);
        auto r_exact = run_site(rva::kA4ScriptedValidate);
        check_cond(r_exact.allow_call, "A4 childB slot 17 exact 144B boundary -> ok");

        // Release -> MEM_FREE 10,000-iteration loop vs healthy control
        set_ptr(0x78u, reinterpret_cast<uintptr_t>(&child_ok));
        check_cond(VirtualFree(page, 0, MEM_RELEASE) != 0, "released test page to MEM_FREE");
        bool loop_ok = true;
        for (int i = 0; i < 10000; ++i) {
            child_ok.vt = reinterpret_cast<uintptr_t>(page);
            if (run_site(rva::kS2NestedValidate).status != Status::unreadable_table) {
                loop_ok = false; break;
            }
            child_ok.vt = reinterpret_cast<uintptr_t>(vt_s1);
            if (!run_site(rva::kS2NestedValidate, reinterpret_cast<uintptr_t>(vt_s1),
                          reinterpret_cast<uintptr_t>(vt_s1) + sizeof(vt_s1)).allow_call) {
                loop_ok = false; break;
            }
        }
        check_cond(loop_ok, "10,000x MEM_FREE followed by intact control all matched");
    }

    // 2c. Recorded S2 diagnosis.json VirtualQuery replay (MEM_FREE=65536, PAGE_NOACCESS=1)
    g_vq_mock_enabled = true;
    g_vq_mock_addr    = reinterpret_cast<uintptr_t>(vt_s1);
    g_vq_mock_state   = 65536u; // MEM_FREE
    g_vq_mock_protect = 1u;     // PAGE_NOACCESS
    g_vq_mock_region  = 4096u;
    g_vq_mock_calls   = 0u;
    child_ok.vt = reinterpret_cast<uintptr_t>(vt_s1);
    set_ptr(0x78u, reinterpret_cast<uintptr_t>(&child_ok));
    auto r_rep_bad = run_site(rva::kS2NestedValidate);
    g_vq_mock_state   = MEM_COMMIT;
    g_vq_mock_protect = PAGE_READONLY;
    auto r_rep_ok  = run_site(rva::kS2NestedValidate);
    g_vq_mock_enabled = false;
    check_cond(r_rep_bad.status == Status::unreadable_table && r_rep_ok.allow_call && g_vq_mock_calls == 2u,
               "S2 recorded diagnosis.json replay: MEM_FREE/PAGE_NOACCESS -> unreadable_table, healthy -> ok");

    // 2d. A4 (0x01B01980) full branch coverage
    std::memset(trig, 0, sizeof(trig));
    ValidatePassCounters a4p{};
    auto run_a4 = [&]() {
        return check_validate_target(trig, kFakeBase + rva::kA4ScriptedValidate, kFakeBase,
                                     0, 0, code_lo, code_hi, allow_alt_fn, a4p);
    };
    // invalid A -> B not checked
    auto a4_no_a = run_a4();
    check_cond(!a4_no_a.allow_call && a4_no_a.failed_site == SiteId::A4_1B01980_A &&
                   a4p.checked[static_cast<size_t>(SiteId::A4_1B01980_B)] == 0,
               "A4 missing childA short-circuits without checking childB");
    // valid A + null B -> invalid with a4_b_is_null=true
    set_ptr(0xC8u, reinterpret_cast<uintptr_t>(&child_ok));
    auto a4_null_b = run_a4();
    check_cond(!a4_null_b.allow_call && a4_null_b.failed_site == SiteId::A4_1B01980_B &&
                   a4_null_b.a4_b_is_null && a4p.a4_b_missing_null == 1,
               "A4 valid childA + null childB -> skipped and flagged null_b");
    // valid A + unaligned dangling B -> invalid with a4_b_is_null=false
    set_ptr(0xD0u, 0x12345679u);
    auto a4_bad_b = run_a4();
    check_cond(!a4_bad_b.allow_call && a4_bad_b.failed_site == SiteId::A4_1B01980_B &&
                   !a4_bad_b.a4_b_is_null && a4p.a4_b_missing_null == 1,
               "A4 valid childA + dangling childB -> skipped with null_b=false");
    // valid A + valid B -> ok
    set_ptr(0xD0u, reinterpret_cast<uintptr_t>(&child_b_ok));
    auto a4_ok = run_a4();
    check_cond(a4_ok.allow_call, "A4 valid childA + valid childB(vt[17]) -> ok");
    // valid A + valid B vt except slot 17 == 0 -> invalid_method
    vt_s17[17] = 0u;
    auto a4_bad_m17 = run_a4();
    vt_s17[17] = fn_valid;
    check_cond(!a4_bad_m17.allow_call && a4_bad_m17.status == Status::invalid_method,
               "A4 childB null vt[17] -> invalid_method");

    // 2e. 4 sibling leaf validators + bonus 0x01BFBB80
    // 0x01B84BF0: ([+0x78] + 0x08)->vt[1]
    std::memset(trig, 0, sizeof(trig));
    set_ptr(0x78u, reinterpret_cast<uintptr_t>(&sub_ok));
    check_cond(run_site(rva::kSib1B84BF0).allow_call,
               "Sib_1B84BF0 reads vtable at ([+0x78]+0x08) -> ok even when [+0x78] holds non-vtable 0xDEAD");
    set_ptr(0x78u, UINTPTR_MAX - 7u);
    check_cond(!run_site(rva::kSib1B84BF0).allow_call,
               "Sib_1B84BF0 detects child+0x08 overflow cleanly");

    // 0x01B0E8E0: [+0x230]->vt[1]
    std::memset(trig, 0, sizeof(trig));
    check_cond(!run_site(rva::kSib1B0E8E0).allow_call, "Sib_1B0E8E0 rejects null [+0x230]");
    set_ptr(0x230u, reinterpret_cast<uintptr_t>(&child_ok));
    check_cond(run_site(rva::kSib1B0E8E0).allow_call, "Sib_1B0E8E0 accepts valid [+0x230]");

    // 0x01B4B010: [+0x450]->vt[1]
    std::memset(trig, 0, sizeof(trig));
    check_cond(!run_site(rva::kSib1B4B010).allow_call, "Sib_1B4B010 rejects null [+0x450]");
    set_ptr(0x450u, reinterpret_cast<uintptr_t>(&child_ok));
    check_cond(run_site(rva::kSib1B4B010).allow_call, "Sib_1B4B010 accepts valid [+0x450]");

    // 0x01BD2920: [+0x78]->vt[1]
    std::memset(trig, 0, sizeof(trig));
    check_cond(!run_site(rva::kSib1BD2920).allow_call, "Sib_1BD2920 rejects null [+0x78]");
    set_ptr(0x78u, reinterpret_cast<uintptr_t>(&child_ok));
    check_cond(run_site(rva::kSib1BD2920).allow_call, "Sib_1BD2920 accepts valid [+0x78]");

    // 0x01BFBB80 (bonus): conditional on [+0x480] != 0 -> [+0x458]->vt[1]
    std::memset(trig, 0, sizeof(trig));
    check_cond(run_site(rva::kSib1BFBB80).allow_call,
               "Sib_1BFBB80 allows null [+0x458] when [+0x480]==0");
    set_ptr(0x480u, 1u);
    check_cond(!run_site(rva::kSib1BFBB80).allow_call,
               "Sib_1BFBB80 rejects null [+0x458] when [+0x480]!=0");
    set_ptr(0x458u, reinterpret_cast<uintptr_t>(&child_ok));
    check_cond(run_site(rva::kSib1BFBB80).allow_call,
               "Sib_1BFBB80 accepts valid [+0x458] when [+0x480]!=0");
}

// ============================================================================
// Test 3: FNV-1a Pointer Hash & TombstoneSet Stress
// ============================================================================
void test_hash_and_tombstones() {
    std::printf("[Test 3] FNV-1a pointer hash & TombstoneSet growth/reuse...\n");
    const uintptr_t samples[] = {
        0ULL, 1ULL, 0x140000000ULL, 0x7FF6AB94C8E3ULL, 0xDEADBEEFCAFEBABEULL, UINTPTR_MAX
    };
    bool hash_ok = true;
    for (uintptr_t s : samples) {
        if (fnv1a_ptr_hash(s) != ref_fnv1a_8bytes(s)) hash_ok = false;
    }
    check_cond(hash_ok, "fnv1a_ptr_hash matches exact byte-by-byte reference");

    TombstoneSet ts;
    for (uintptr_t i = 1; i <= 5000u; ++i) {
        check_cond(ts.insert(0x100000u + i * 16u), "TombstoneSet insert succeeded");
    }
    bool all_found = (ts.size() == 5000u) && (ts.capacity() >= 16384u) && !ts.overflowed();
    for (uintptr_t i = 1; i <= 5000u; ++i) {
        if (!ts.contains(0x100000u + i * 16u)) all_found = false;
        if (ts.contains(0x100000u + i * 16u + 8u)) all_found = false;
    }
    check_cond(all_found, "TombstoneSet grew cleanly and retained 5000/5000 exact entries");

    ts.clear();
    check_cond(ts.size() == 0u && !ts.contains(0x100010u), "TombstoneSet clear() resets membership");
    check_cond(ts.insert(0x100010u) && ts.contains(0x100010u), "TombstoneSet reusable after clear()");
    ts.release();
    check_cond(ts.capacity() == 0u && ts.size() == 0u, "TombstoneSet release() frees backing pages");
}

// ============================================================================
// Test 4: ResolveAllTriggers Core (self-dtor, cross-dtor, reuse, depth limit)
// ============================================================================
struct MockBucket {
    uint32_t hash;
    uint8_t  active;
    uint8_t  pad[3];
    void*    ptr;
};
static_assert(sizeof(MockBucket) == 16, "MockBucket must match 16B stride");

struct MockTrigMgr {
    uint8_t     pad0[0x10];
    MockBucket* res_buckets; // +0x10
    int32_t     res_count;   // +0x18
    int32_t     res_mask;    // +0x1C
    uint8_t     res_extra;   // +0x20
    uint8_t     pad1[7];
    uint8_t     pad2[0x08];
    MockBucket* pen_buckets; // +0x30
    int32_t     pen_count;   // +0x38
    int32_t     pen_mask;    // +0x3C
    uint8_t     pen_extra;   // +0x40
    uint8_t     pad3[7];
};

struct MockResolveTrig {
    uintptr_t* vt;
    int        id;
    void     (*action)(MockResolveTrig*) noexcept;
};

struct ResolveHarness {
    static MockBucket sentinel[2];
    static TombstoneSet* ts;
    static MockTrigMgr* mgr;
    static std::vector<void*>* inserted;
    static std::vector<uint32_t>* hashes;
    static std::vector<int>* called;
    static std::vector<void*>* freed;
    static int warnings;
    static int warn_pending;
    static MockBucket pass2_buf[2];
    static MockResolveTrig* reuse_trig;
    static int depth_count;
    static bool infinite_mode;

    static void dispatch_vt13(void* p) noexcept {
        auto* t = static_cast<MockResolveTrig*>(p);
        called->push_back(t->id);
        if (t->action) t->action(t);
    }

    static void* get_empty() noexcept { return sentinel; }

    static void insert_res(void*, void*, uint32_t h, void* const* ptr_addr) noexcept {
        inserted->push_back(*ptr_addr);
        hashes->push_back(h);
        ++mgr->res_count;
    }

    static void free_buf(void* buf) noexcept { freed->push_back(buf); }

    static void warn_cb(int32_t, int32_t pending_left, int32_t) noexcept {
        ++warnings;
        warn_pending = pending_left;
    }
};

MockBucket ResolveHarness::sentinel[2] = { {0, 0, {}, nullptr}, {0, 0xFF, {}, nullptr} };
TombstoneSet* ResolveHarness::ts = nullptr;
MockTrigMgr* ResolveHarness::mgr = nullptr;
std::vector<void*>* ResolveHarness::inserted = nullptr;
std::vector<uint32_t>* ResolveHarness::hashes = nullptr;
std::vector<int>* ResolveHarness::called = nullptr;
std::vector<void*>* ResolveHarness::freed = nullptr;
int ResolveHarness::warnings = 0;
int ResolveHarness::warn_pending = 0;
MockBucket ResolveHarness::pass2_buf[2] = {};
MockResolveTrig* ResolveHarness::reuse_trig = nullptr;
int ResolveHarness::depth_count = 0;
bool ResolveHarness::infinite_mode = false;

void test_resolve_all_core() {
    std::printf("[Test 4] ResolveAllTriggers core (self-dtor, cross-dtor, address reuse, depth cap)...\n");
    uintptr_t vt[14]{};
    vt[13] = reinterpret_cast<uintptr_t>(&ResolveHarness::dispatch_vt13);
    const uintptr_t code_lo = vt[13];
    const uintptr_t code_hi = vt[13] + 1u;

    ResolveCallbacks cb{};
    cb.get_empty_buckets = &ResolveHarness::get_empty;
    cb.insert_resolved   = &ResolveHarness::insert_res;
    cb.free_buckets      = &ResolveHarness::free_buf;
    cb.invoke_resolve    = &ResolveHarness::dispatch_vt13;
    cb.on_depth_warning  = &ResolveHarness::warn_cb;

    TombstoneSet ts;
    std::vector<void*> inserted, freed;
    std::vector<uint32_t> hashes;
    std::vector<int> called;
    ResolveHarness::ts       = &ts;
    ResolveHarness::inserted = &inserted;
    ResolveHarness::hashes   = &hashes;
    ResolveHarness::called   = &called;
    ResolveHarness::freed    = &freed;

    // 4a. Healthy pass: exact order, FNV-1a hash, sentinel untouched, temp freed
    {
        inserted.clear(); hashes.clear(); called.clear(); freed.clear();
        MockResolveTrig t1{ vt, 1, nullptr }, t2{ vt, 2, nullptr };
        MockBucket buf[3] = {
            { 0, 1, {}, &t1 },
            { 0, 1, {}, &t2 },
            { 0, 0xFF, {}, nullptr }
        };
        MockTrigMgr mgr{};
        mgr.pen_buckets = buf; mgr.pen_count = 2; mgr.pen_mask = 1; mgr.pen_extra = 0;
        ResolveHarness::mgr = &mgr;

        auto st = run_resolve_all_core(reinterpret_cast<uint8_t*>(&mgr), ts, 0, 0, code_lo, code_hi, nullptr, cb);
        check_cond(st.passes == 1 && st.checked == 2 && st.skipped_call == 0 && st.skipped_insert == 0,
                   "healthy resolve: 1 pass, 2 checked, 0 skipped");
        check_cond(called.size() == 2 && called[0] == 1 && called[1] == 2,
                   "healthy resolve: exact vt[13] call order");
        check_cond(inserted.size() == 2 && inserted[0] == &t1 && inserted[1] == &t2 &&
                       hashes[0] == ref_fnv1a_8bytes(reinterpret_cast<uintptr_t>(&t1)) &&
                       hashes[1] == ref_fnv1a_8bytes(reinterpret_cast<uintptr_t>(&t2)),
                   "healthy resolve: exact insertions & FNV-1a hashes");
        check_cond(buf[0].active == 0 && buf[1].active == 0 && buf[2].active == 0xFF,
                   "healthy resolve: active flags cleared, sentinel intact");
        check_cond(freed.size() == 1 && freed[0] == buf,
                   "healthy resolve: single temp buffer freed once");
    }

    // 4b. Self-destruction + cross-destruction + address recycling across pass 1 -> pass 2
    {
        inserted.clear(); hashes.clear(); called.clear(); freed.clear();
        static MockResolveTrig* s_victim = nullptr;
        MockResolveTrig t_self{ vt, 10, [](MockResolveTrig* self) noexcept {
            ResolveHarness::ts->insert(reinterpret_cast<uintptr_t>(self));
        }};
        MockResolveTrig t_killer{ vt, 20, [](MockResolveTrig*) noexcept {
            // Destroy victim (later in pass 1) AND immediately recycle victim's address into pass 2!
            ResolveHarness::ts->insert(reinterpret_cast<uintptr_t>(s_victim));
            s_victim->id = 99; // reborn trigger at same address
            ResolveHarness::pass2_buf[0] = { 0, 1, {}, s_victim };
            ResolveHarness::pass2_buf[1] = { 0, 0xFF, {}, nullptr };
            ResolveHarness::mgr->pen_buckets = ResolveHarness::pass2_buf;
            ResolveHarness::mgr->pen_count   = 1;
            ResolveHarness::mgr->pen_mask    = 0;
            ResolveHarness::mgr->pen_extra   = 0;
        }};
        MockResolveTrig t_victim{ vt, 30, nullptr };
        s_victim = &t_victim;

        MockBucket buf1[4] = {
            { 0, 1, {}, &t_self },
            { 0, 1, {}, &t_killer },
            { 0, 1, {}, &t_victim },
            { 0, 0xFF, {}, nullptr }
        };
        MockTrigMgr mgr{};
        mgr.pen_buckets = buf1; mgr.pen_count = 3; mgr.pen_mask = 2; mgr.pen_extra = 0;
        ResolveHarness::mgr = &mgr;

        auto st = run_resolve_all_core(reinterpret_cast<uint8_t*>(&mgr), ts, 0, 0, code_lo, code_hi, nullptr, cb);
        check_cond(st.passes == 2 && st.skipped_insert == 1 && st.skipped_call == 1,
                   "pass 1 skipped self insert & victim call; ran pass 2 for recycled address");
        check_cond(called.size() == 3 && called[0] == 10 && called[1] == 20 && called[2] == 99,
                   "victim(30) not called in pass 1; reborn(99) called in pass 2");
        check_cond(inserted.size() == 2 && inserted[0] == &t_killer && inserted[1] == &t_victim,
                   "t_self excluded; t_killer & reborn t_victim inserted");
        check_cond(mgr.pen_buckets == buf1 && freed.size() == 1 && freed[0] == ResolveHarness::pass2_buf,
                   "2-pass swap retains buf1 in mgr and frees pass2_buf exactly once");
    }

    // 4c. Corrupt vtable in pending table skipped cleanly
    {
        inserted.clear(); hashes.clear(); called.clear(); freed.clear();
        void* bad_page = VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_NOACCESS);
        MockResolveTrig bad_t{ reinterpret_cast<uintptr_t*>(bad_page), 50, nullptr };
        MockResolveTrig ok_t{ vt, 51, nullptr };
        MockBucket buf[3] = {
            { 0, 1, {}, &bad_t },
            { 0, 1, {}, &ok_t },
            { 0, 0xFF, {}, nullptr }
        };
        MockTrigMgr mgr{};
        mgr.pen_buckets = buf; mgr.pen_count = 2; mgr.pen_mask = 1; mgr.pen_extra = 0;
        ResolveHarness::mgr = &mgr;

        auto st = run_resolve_all_core(reinterpret_cast<uint8_t*>(&mgr), ts, 0, 0, code_lo, code_hi, nullptr, cb);
        if (bad_page) VirtualFree(bad_page, 0, MEM_RELEASE);
        check_cond(st.invalid_vt == 1 && called.size() == 1 && called[0] == 51 && inserted.size() == 1,
                   "corrupt MEM_RESERVE vtable in ResolveAllTriggers skipped without faulting");
    }

    // 4d. Max 10 passes depth guard + warning callback
    {
        inserted.clear(); called.clear(); freed.clear(); ResolveHarness::warnings = 0;
        static MockBucket s_loop_bufs[2][2]{};
        static int s_loop_idx = 0;
        s_loop_idx = 0;
        static MockResolveTrig s_loop{ vt, 77, [](MockResolveTrig* self) noexcept {
            MockBucket* next = s_loop_bufs[s_loop_idx & 1];
            ++s_loop_idx;
            next[0] = { 0, 1, {}, self };
            next[1] = { 0, 0xFF, {}, nullptr };
            ResolveHarness::mgr->pen_buckets = next;
            ResolveHarness::mgr->pen_count   = 1;
            ResolveHarness::mgr->pen_mask    = 0;
            ResolveHarness::mgr->pen_extra   = 0;
        }};
        MockBucket buf[2] = { {0, 1, {}, &s_loop}, {0, 0xFF, {}, nullptr} };
        MockTrigMgr mgr{};
        mgr.pen_buckets = buf; mgr.pen_count = 1; mgr.pen_mask = 0; mgr.pen_extra = 0;
        ResolveHarness::mgr = &mgr;

        auto st = run_resolve_all_core(reinterpret_cast<uint8_t*>(&mgr), ts, 0, 0, code_lo, code_hi, nullptr, cb);
        check_cond(st.passes == 10 && st.depth_warnings == 1 && ResolveHarness::warnings == 1 &&
                       ResolveHarness::warn_pending == 1 && called.size() == 10 && freed.size() == 1,
                   "max 10-pass cap terminates cleanly, frees last temp buf, and emits depth warning");
    }

    // 4e. Empty manager with sentinel buffer never calls free_buckets
    {
        freed.clear();
        MockTrigMgr mgr{};
        mgr.pen_buckets = ResolveHarness::sentinel;
        mgr.pen_count = 0;
        auto st = run_resolve_all_core(reinterpret_cast<uint8_t*>(&mgr), ts, 0, 0, code_lo, code_hi, nullptr, cb);
        check_cond(st.passes == 0 && freed.empty(), "empty pending manager does zero work and never frees sentinel");
    }
}

// ============================================================================
// Test 5: Telemetry Atomics, Signatures, Stolen-Byte Safety & Zero RVA Overlap
// ============================================================================
void test_telemetry_and_hook_safety() {
    std::printf("[Test 5] Telemetry counters, 12B signatures, stolen bytes & RVA overlap...\n");
    TelemetryAtomics tel;
    ValidatePassCounters vp{};
    vp.checked[static_cast<size_t>(SiteId::S2_1B67D00)]   = 12;
    vp.invalid[static_cast<size_t>(SiteId::S2_1B67D00)]   = 2;
    vp.checked[static_cast<size_t>(SiteId::A4_1B01980_B)] = 5;
    vp.invalid[static_cast<size_t>(SiteId::A4_1B01980_B)] = 1;
    vp.a4_b_missing_null = 1;
    tel.flush_validate_pass(vp);
    ResolveRunStats rs{};
    rs.passes = 2; rs.checked = 100; rs.skipped_call = 3; rs.skipped_insert = 4;
    tel.flush_resolve_run(rs);
    auto snap = tel.snapshot(true, true, true, true);
    check_cond(snap.site_checked[0] == 12 && snap.site_invalid[0] == 2 &&
                   snap.site_checked[2] == 5 && snap.site_invalid[2] == 1 &&
                   snap.a4_b_missing_null == 1 && snap.resolve_passes == 2 &&
                   snap.resolve_checked == 100 && snap.resolve_skipped_call == 3 &&
                   snap.resolve_skipped_insert == 4,
               "TelemetryAtomics accurately flushes and snapshots per-site counters");
    tel.reset();
    auto snap0 = tel.snapshot(false, false, false, false);
    check_cond(snap0.site_checked[0] == 0 && snap0.resolve_passes == 0, "TelemetryAtomics reset() clears all");

    // Verify 12-byte prologue decode & stolen-byte safety for both new detour sites
    for (const auto& ve : kVerifyEntries) {
        size_t stolen = 0;
        bool safe = true;
        while (stolen < 5u) {
            auto ins = mts::decode_x64_insn(ve.expected_bytes + stolen, ve.len - stolen);
            if (!ins.valid || ins.len == 0 || ins.is_short_br || ins.is_ret || ins.is_rip_rel || ins.is_rel32_br) {
                safe = false;
                break;
            }
            stolen += ins.len;
        }
        check_cond(safe && stolen == 5u, "new detour prologue steals exact 5B with zero branch/ret/RIP-rel");
    }

    // Verify zero RVA overlap against all 14 opt_s4_ai verify-table entries
    const mts::S4AiVerifyEntry* s4_tbl = nullptr;
    const size_t s4_cnt = mts::get_s4_ai_verify_table(&s4_tbl);
    bool no_overlap = (s4_cnt == 14u);
    for (const auto& ve : kVerifyEntries) {
        for (size_t i = 0; i < s4_cnt; ++i) {
            const uint32_t a0 = ve.rva, a1 = ve.rva + static_cast<uint32_t>(ve.len);
            const uint32_t b0 = s4_tbl[i].rva, b1 = s4_tbl[i].rva + static_cast<uint32_t>(s4_tbl[i].len);
            if (a0 < b1 && b0 < a1) no_overlap = false;
        }
    }
    check_cond(no_overlap, "zero RVA overlap between LG1/LG2 and all 14 opt_s4_ai sites");
    // Ensure guarded ValidateAllTriggers targets are distinct
    const uint32_t val_rvas[] = {
        rva::kA4ScriptedValidate, rva::kSib1B0E8E0, rva::kSib1B4B010,
        rva::kS2NestedValidate, rva::kSib1B84BF0, rva::kSib1BD2920, rva::kSib1BFBB80
    };
    bool val_distinct = true;
    for (size_t i = 0; i < _countof(val_rvas); ++i) {
        for (size_t j = i + 1; j < _countof(val_rvas); ++j) {
            if (val_rvas[i] == val_rvas[j]) val_distinct = false;
        }
    }
    check_cond(val_distinct, "all 7 ValidateAllTriggers guarded RVAs are distinct and strictly ordered");
}

} // namespace

int main() {
    std::printf("=== Track 3 Load-Time Trigger Stability Guard Test Suite ===\n");
    test_config_gating();
    test_validate_sites_and_pages();
    test_hash_and_tombstones();
    test_resolve_all_core();
    test_telemetry_and_hook_safety();
    std::printf("\n=== Summary: %d PASS, %d FAIL ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
