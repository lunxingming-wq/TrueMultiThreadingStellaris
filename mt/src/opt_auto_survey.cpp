#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "opt_auto_survey.h"
#include "config.h"
#include "diag_wave3.h"

#include <intrin.h>

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <new>
#include <windows.h>

namespace mts::auto_survey {

namespace {

// ============================================================================
// Audited 12-Byte Prologue Signatures (Stellaris v4.6.2 9281, TS=0x6b12a621)
// All 3 sites are exact .pdata BeginAddress entries with 5B non-branching
// `48 89 5c 24 08` (`mov qword ptr [rsp+8], rbx`) stolen bytes.
// ============================================================================

constexpr uint8_t kSigFindAutoSurveyOrder[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x44, 0x88, 0x4c, 0x24, 0x20, 0x44, 0x88
};
constexpr uint8_t kSigCanBuildStationAround[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89
};
constexpr uint8_t kSigGameRulesCanBuildStation[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89
};

constexpr AutoSurveyVerifyEntry kVerifyTable[] = {
    {
        "AS1_FindAutoSurveyOrder",
        rva::kFindAutoSurveyOrder,
        kSigFindAutoSurveyOrder,
        sizeof(kSigFindAutoSurveyOrder),
        false
    },
    {
        "AS2_CanBuildStationAround",
        rva::kCanBuildStationAround,
        kSigCanBuildStationAround,
        sizeof(kSigCanBuildStationAround),
        false
    },
    {
        "AS3_GameRulesCanBuildStation",
        rva::kGameRulesCanBuildStation,
        kSigGameRulesCanBuildStation,
        sizeof(kSigGameRulesCanBuildStation),
        false
    },
};

// ============================================================================
// Engine Function Pointer Typedefs (Windows x64 __fastcall)
// ============================================================================

using FnFindAutoSurveyOrder   = void*       (__fastcall*)(void* country, void* fleet, uint8_t b7, uint8_t b8, uint8_t b9);
using FnCanBuildStationAround = uint8_t     (__fastcall*)(void* target_iface, void* country, uint8_t kind, void* out_tooltip);
using FnGameRulesCanBuild     = uint8_t     (__fastcall*)(void* target_iface, void* country, uint8_t kind, void* out_tooltip);

using FnGetBestStationDesign  = const void* (__fastcall*)(void* country, uint8_t kind, uint8_t unused_r8b, void* target_iface);
using FnTempShipCtor          = void*       (__fastcall*)(void* ship_sub_10);
using FnTempShipInitDesign    = void        (__fastcall*)(void* temp_ship);
using FnTempShipDtor          = void        (__fastcall*)(void* ship_sub_10);
using FnTargetCanBuildE8      = uint8_t     (__fastcall*)(void* target_iface, void* country, void* temp_ship, void* out_tooltip);
using FnGameRulesCheckId      = uint8_t     (__fastcall*)(void* game_rules, int32_t rule_id, void* country, void* target_iface, void* out_tooltip);
using FnGameRulesCheckObs9    = uint8_t     (__fastcall*)(void* game_rules, void* country, void* target_iface, void* out_tooltip);

// ============================================================================
// Per-Thread Lazy Scope Slab & Lock-Free Telemetry
// ============================================================================

constexpr size_t   kTebTlsSlotsOffset = 0x1480u;
constexpr uint32_t kMaxThreads        = 256u;

struct alignas(16) TempShipSlot {
    alignas(16) uint8_t ship_buf[rva::kTempShipBufAllocBytes]{};
    uint32_t design_handle = 0;
    bool     initialized   = false;
    bool     build_ok      = false;
};

struct ScopeFrame {
    void*        country             = nullptr;
    bool         is_external         = false;
    bool         allow_rules_cache   = true;
    TempShipSlot ship_slots[4]{};   // 0=kind5, 1=kind6, 2=kind9, 3=kind15 (external only)
    TempShipSlot design_slots[4]{}; // keyed by design_handle for kind10 (external only)

    // 1-entry cache for CGameRules rule 0x7d across consecutive kind={5,6,9} checks
    // on the same (country, target_iface) inside this single 0x00e0f040 call.
    void*        last_target         = nullptr;
    void*        last_target_country = nullptr;
    bool         has_last_target     = false;
    bool         last_rule_7d_ok     = false;
};

#pragma warning(push)
#pragma warning(disable: 4324)
struct alignas(64) ThreadState {
    uint32_t   scope_depth = 0;
    bool       in_verify   = false;
    ScopeFrame scopes[rva::kMaxScopeDepth]{};

    // Counters
    uint64_t outer_calls           = 0;
    uint64_t outer_depth_overflows = 0;
    uint64_t inner_calls           = 0;
    uint64_t inner_cache_hits      = 0;
    uint64_t inner_cache_misses    = 0;
    uint64_t inner_fallbacks       = 0;
    uint64_t inner_dtor_calls      = 0;
    uint64_t rules_calls           = 0;
    uint64_t rules_7d_evals        = 0;
    uint64_t rules_7d_false_skips  = 0;
    uint64_t rules_7d_true_hits    = 0;
    uint64_t rules_fallbacks       = 0;

    uint64_t ext_scope_enters      = 0;
    uint64_t ext_inner_calls       = 0;
    uint64_t ext_inner_hits        = 0;
    uint64_t ext_inner_misses      = 0;
    uint64_t ext_inner_fallbacks   = 0;

    // QPC ticks (accumulated only when probe_enabled == true)
    uint64_t outer_ticks           = 0;
    uint64_t inner_ticks           = 0;
    uint64_t ship_build_ticks      = 0;
    uint64_t vt_e8_ticks           = 0;
    uint64_t rules_7d_ticks        = 0;
    uint64_t rules_rest_ticks      = 0;
};

struct GlobalState {
    bool      enabled             = false;
    bool      installed           = false;
    bool      cache_enabled       = false;
    bool      rules_cache_enabled = false;
    bool      probe_enabled       = false;
    uint32_t  hooks_ok            = 0;
    uint32_t  hooks_failed        = 0;
    uintptr_t exe_base            = 0;
    MtLogFn   log_fn              = nullptr;
    int64_t   qpc_freq            = 0;

    // Lazy per-thread state (only commits ~16 KiB on threads that actually call 0x00e0f040)
    DWORD                       tls_idx      = TLS_OUT_OF_INDEXES;
    bool                        fast_teb_tls = false;
    std::atomic<ThreadState*>   threads[kMaxThreads]{};
    volatile LONG               thread_count = 0;
    ThreadState*                test_fallback_tls = nullptr;

    // Original trampolines
    FnFindAutoSurveyOrder       orig_find_auto_survey     = nullptr;
    FnCanBuildStationAround     orig_can_build_station    = nullptr;
    FnGameRulesCanBuild         orig_game_rules_can_build = nullptr;

    // Resolved engine helpers & globals
    FnGetBestStationDesign      fn_get_best_design        = nullptr;
    FnTempShipCtor              fn_temp_ship_ctor         = nullptr;
    FnTempShipInitDesign        fn_temp_ship_init_design  = nullptr;
    FnTempShipDtor              fn_temp_ship_dtor         = nullptr;
    FnGameRulesCheckId          fn_game_rules_check_id    = nullptr;
    FnGameRulesCheckObs9        fn_game_rules_check_obs9  = nullptr;

    uintptr_t                   va_vtbl_temp_ship_init    = 0;
    uintptr_t                   va_vtbl_temp_ship_final   = 0;
    uintptr_t                   va_planet_can_build_e8    = 0;
    uintptr_t                   va_orbital_can_build_e8   = 0;

    void* const*                p_game_rules_mgr          = nullptr;
    const uintptr_t*            p_temp_ship_field_520     = nullptr;
    const uint32_t*             p_global_rng_count        = nullptr;
    const uint8_t*              p_game_rules_debug_byte   = nullptr;

    // Shadow verification (MTS_AUTO_SURVEY_VERIFY)
    uint64_t                    verify_limit              = 0;
    std::atomic<uint64_t>       verify_checks{0};
    std::atomic<uint64_t>       verify_mismatches{0};
    std::atomic<uint64_t>       verify_ship_byte_diffs{0};
    std::atomic<uint64_t>       verify_rng_diffs{0};
    std::atomic<uint32_t>       verify_logs_emitted{0};
    // A diagnostic discrepancy invalidates both caches for this module lifetime.
    // This is independent of telemetry resets and is only read in verification mode.
    std::atomic<bool>           verify_failed{false};
};
#pragma warning(pop)

GlobalState g_as{};

inline bool verification_failed() noexcept {
    return g_as.verify_limit != 0u && g_as.verify_failed.load(std::memory_order_acquire);
}

void as_logf(const char* fmt, ...) {
    if (!g_as.log_fn) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_as.log_fn("%s", buf);
}

inline uint64_t read_qpc() noexcept {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<uint64_t>(li.QuadPart);
}

double ticks_to_ms(uint64_t ticks) noexcept {
    if (g_as.qpc_freq <= 0) {
        return 0.0;
    }
    return (static_cast<double>(ticks) * 1000.0) / static_cast<double>(g_as.qpc_freq);
}

bool probe_fast_teb_tls(DWORD idx) noexcept {
    if (idx == TLS_OUT_OF_INDEXES || idx >= 64u) {
        return false;
    }
    constexpr uintptr_t kSentinel = 0x4A50555256455901ULL;
    void* const prev = TlsGetValue(idx);
    if (!TlsSetValue(idx, reinterpret_cast<void*>(kSentinel))) {
        return false;
    }
    const uintptr_t check = __readgsqword(static_cast<unsigned long>(kTebTlsSlotsOffset + idx * 8u));
    TlsSetValue(idx, prev);
    return check == kSentinel;
}

inline ThreadState* get_thread_state_fast() noexcept {
    if (g_as.tls_idx == TLS_OUT_OF_INDEXES) {
        return g_as.test_fallback_tls;
    }
    void* const raw = g_as.fast_teb_tls
        ? reinterpret_cast<void*>(__readgsqword(static_cast<unsigned long>(kTebTlsSlotsOffset + g_as.tls_idx * 8u)))
        : TlsGetValue(g_as.tls_idx);
    return static_cast<ThreadState*>(raw);
}

ThreadState* get_or_alloc_thread_state() noexcept {
    ThreadState* existing = get_thread_state_fast();
    if (existing != nullptr) {
        return existing;
    }
    if (g_as.tls_idx == TLS_OUT_OF_INDEXES) {
        if (g_as.test_fallback_tls == nullptr) {
            void* const mem = VirtualAlloc(nullptr, sizeof(ThreadState), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (mem == nullptr) return nullptr;
            g_as.test_fallback_tls = new (mem) ThreadState();
        }
        return g_as.test_fallback_tls;
    }
    const LONG slot = InterlockedIncrement(&g_as.thread_count) - 1;
    if (slot < 0 || static_cast<uint32_t>(slot) >= kMaxThreads) {
        return nullptr;
    }
    void* const mem = VirtualAlloc(nullptr, sizeof(ThreadState), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (mem == nullptr) {
        return nullptr;
    }
    ThreadState* const ts = new (mem) ThreadState();
    g_as.threads[slot].store(ts, std::memory_order_release);
    TlsSetValue(g_as.tls_idx, ts);
    return ts;
}

inline bool should_verify_now(const ThreadState* ts) noexcept {
    if (g_as.verify_limit == 0u || ts == nullptr || ts->in_verify) {
        return false;
    }
    return g_as.verify_checks.load(std::memory_order_relaxed) < g_as.verify_limit;
}

inline uint32_t read_global_rng_count() noexcept {
    return g_as.p_global_rng_count ? *g_as.p_global_rng_count : 0u;
}

void report_verify(
    const char* site,
    bool        ret_match,
    bool        ship_intact,
    bool        rng_intact,
    uint8_t     fast_ret,
    uint8_t     orig_ret,
    const void* target,
    uint8_t     kind)
{
    g_as.verify_checks.fetch_add(1u, std::memory_order_relaxed);
    if (!ship_intact) {
        g_as.verify_ship_byte_diffs.fetch_add(1u, std::memory_order_relaxed);
    }
    if (!rng_intact) {
        g_as.verify_rng_diffs.fetch_add(1u, std::memory_order_relaxed);
    }
    if (!ret_match || !ship_intact || !rng_intact) {
        if (!g_as.verify_failed.exchange(true, std::memory_order_acq_rel)) {
            as_logf("[AUTO_SURVEY] verification failed, using original evaluation for subsequent calls\n");
        }
        g_as.verify_mismatches.fetch_add(1u, std::memory_order_relaxed);
        if (g_as.verify_logs_emitted.fetch_add(1u, std::memory_order_relaxed) < 32u) {
            as_logf(
                "[AUTO_SURVEY VERIFY MISMATCH] site=%s target=%p kind=%u fast=%u orig=%u ship_ok=%u rng_ok=%u\n",
                site, target, static_cast<unsigned>(kind),
                static_cast<unsigned>(fast_ret), static_cast<unsigned>(orig_ret),
                ship_intact ? 1u : 0u, rng_intact ? 1u : 0u);
        }
    }
}

void destroy_scope_ships(ThreadState* ts, ScopeFrame& scope) noexcept {
    // Destroy in deterministic reverse slot order
    for (int i = 3; i >= 0; --i) {
        TempShipSlot& dslot = scope.design_slots[i];
        if (dslot.initialized && dslot.build_ok && g_as.fn_temp_ship_dtor != nullptr) {
            g_as.fn_temp_ship_dtor(dslot.ship_buf + rva::kTempShipSubObjOff);
            if (ts != nullptr) {
                ++ts->inner_dtor_calls;
            }
        }
        dslot.initialized   = false;
        dslot.build_ok      = false;
        dslot.design_handle = 0;
    }
    for (int i = 3; i >= 0; --i) {
        TempShipSlot& slot = scope.ship_slots[i];
        if (slot.initialized && slot.build_ok && g_as.fn_temp_ship_dtor != nullptr) {
            g_as.fn_temp_ship_dtor(slot.ship_buf + rva::kTempShipSubObjOff);
            if (ts != nullptr) {
                ++ts->inner_dtor_calls;
            }
        }
        slot.initialized   = false;
        slot.build_ok      = false;
        slot.design_handle = 0;
    }
    scope.country             = nullptr;
    scope.is_external         = false;
    scope.allow_rules_cache   = true;
    scope.last_target         = nullptr;
    scope.last_target_country = nullptr;
    scope.has_last_target     = false;
    scope.last_rule_7d_ok     = false;
}

struct ScopeGuard {
    ThreadState* ts     = nullptr;
    bool         active = false;

    ScopeGuard(ThreadState* t, void* country) noexcept : ts(t) {
        if (ts == nullptr || ts->scope_depth >= rva::kMaxScopeDepth) {
            if (ts != nullptr) {
                ++ts->outer_depth_overflows;
            }
            return;
        }
        ScopeFrame& f = ts->scopes[ts->scope_depth];
        f.country             = country;
        f.is_external         = false;
        f.allow_rules_cache   = true;
        f.last_target         = nullptr;
        f.last_target_country = nullptr;
        f.has_last_target     = false;
        f.last_rule_7d_ok     = false;
        for (int i = 0; i < 4; ++i) {
            f.ship_slots[i].initialized   = false;
            f.ship_slots[i].build_ok      = false;
            f.ship_slots[i].design_handle = 0;
            f.design_slots[i].initialized   = false;
            f.design_slots[i].build_ok      = false;
            f.design_slots[i].design_handle = 0;
        }
        ++ts->scope_depth;
        active = true;
    }

    ~ScopeGuard() noexcept {
        if (active && ts != nullptr && ts->scope_depth > 0u) {
            --ts->scope_depth;
            destroy_scope_ships(ts, ts->scopes[ts->scope_depth]);
        }
    }

    ScopeGuard(const ScopeGuard&)            = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
};

void bind_default_exe_pointers(uintptr_t base) noexcept {
    if (base == 0u) return;

    g_as.fn_get_best_design       = reinterpret_cast<FnGetBestStationDesign>(base + rva::kFnGetBestStationDesign);
    g_as.fn_temp_ship_ctor        = reinterpret_cast<FnTempShipCtor>(base + rva::kFnTempShipCtor);
    g_as.fn_temp_ship_init_design = reinterpret_cast<FnTempShipInitDesign>(base + rva::kFnTempShipInitDesign);
    g_as.fn_temp_ship_dtor        = reinterpret_cast<FnTempShipDtor>(base + rva::kFnTempShipDtor);
    g_as.fn_game_rules_check_id   = reinterpret_cast<FnGameRulesCheckId>(base + rva::kFnGameRulesCheckId);
    g_as.fn_game_rules_check_obs9 = reinterpret_cast<FnGameRulesCheckObs9>(base + rva::kFnGameRulesCheckObs9);

    g_as.va_vtbl_temp_ship_init   = base + rva::kVtblTempShipInit;
    g_as.va_vtbl_temp_ship_final  = base + rva::kVtblTempShipFinal;
    g_as.va_planet_can_build_e8   = base + rva::kFnPlanetCanBuildE8;
    g_as.va_orbital_can_build_e8  = base + rva::kFnOrbitalCanBuildE8;

    g_as.p_game_rules_mgr         = reinterpret_cast<void* const*>(base + rva::kGblGameRulesMgr);
    g_as.p_temp_ship_field_520    = reinterpret_cast<const uintptr_t*>(base + rva::kGblTempShipField520);
    g_as.p_global_rng_count       = reinterpret_cast<const uint32_t*>(base + rva::kGblGlobalRngCount);
    g_as.p_game_rules_debug_byte  = reinterpret_cast<const uint8_t*>(base + rva::kGblGameRulesDebugByte);
}

inline uint8_t dispatch_rule_after_7d(void* game_rules, void* country, void* target_iface, uint8_t kind) {
    if (kind == rva::kKindMining) {
        return g_as.fn_game_rules_check_id(game_rules, rva::kRuleIdStationKind5, country, target_iface, nullptr);
    }
    if (kind == rva::kKindResearch) {
        return g_as.fn_game_rules_check_id(game_rules, rva::kRuleIdStationKind6, country, target_iface, nullptr);
    }
    return g_as.fn_game_rules_check_obs9(game_rules, country, target_iface, nullptr);
}

inline bool is_audited_vt_e8(uintptr_t fn_addr) noexcept {
    return (fn_addr != 0u) &&
           (fn_addr == g_as.va_planet_can_build_e8 || fn_addr == g_as.va_orbital_can_build_e8);
}

void clear_thread_stats(ThreadState& s) noexcept {
    s.outer_calls           = 0;
    s.outer_depth_overflows = 0;
    s.inner_calls           = 0;
    s.inner_cache_hits      = 0;
    s.inner_cache_misses    = 0;
    s.inner_fallbacks       = 0;
    s.inner_dtor_calls      = 0;
    s.rules_calls           = 0;
    s.rules_7d_evals        = 0;
    s.rules_7d_false_skips  = 0;
    s.rules_7d_true_hits    = 0;
    s.rules_fallbacks       = 0;
    s.ext_scope_enters      = 0;
    s.ext_inner_calls       = 0;
    s.ext_inner_hits        = 0;
    s.ext_inner_misses      = 0;
    s.ext_inner_fallbacks   = 0;
    s.outer_ticks           = 0;
    s.inner_ticks           = 0;
    s.ship_build_ticks      = 0;
    s.vt_e8_ticks           = 0;
    s.rules_7d_ticks        = 0;
    s.rules_rest_ticks      = 0;
}

} // namespace

// ============================================================================
// Pure Testable Helpers
// ============================================================================

int32_t auto_survey_kind_to_slot(uint8_t kind) noexcept {
    switch (kind) {
        case rva::kKindMining:      return 0;
        case rva::kKindResearch:    return 1;
        case rva::kKindObservation: return 2;
        default:                    return -1;
    }
}

uint64_t parse_auto_survey_verify_limit(const wchar_t* value) noexcept {
    if (value == nullptr) return 0u;
    while (*value == L' ' || *value == L'\t') {
        ++value;
    }
    if (*value == L'\0') return 0u;
    if (_wcsicmp(value, L"0") == 0 || _wcsicmp(value, L"false") == 0 ||
        _wcsicmp(value, L"off") == 0 || _wcsicmp(value, L"no") == 0) {
        return 0u;
    }
    if (_wcsicmp(value, L"1") == 0 || _wcsicmp(value, L"true") == 0 ||
        _wcsicmp(value, L"on") == 0 || _wcsicmp(value, L"yes") == 0 ||
        _wcsicmp(value, L"all") == 0) {
        return UINT64_MAX;
    }
    wchar_t* endp = nullptr;
    const unsigned long long parsed = std::wcstoull(value, &endp, 10);
    if (endp == value) return 0u;
    return static_cast<uint64_t>(parsed);
}

// ============================================================================
// Detour 1 (AS1): 0x00e0f040 - FindAutoSurveyOrder (per-call scope owner)
// ============================================================================

void* __fastcall hk_find_auto_survey_order(void* country, void* fleet, uint8_t b7, uint8_t b8, uint8_t b9) {
    if (verification_failed()) {
        return g_as.orig_find_auto_survey(country, fleet, b7, b8, b9);
    }
    ThreadState* const ts = get_or_alloc_thread_state();
    if (ts == nullptr || ts->in_verify) {
        return g_as.orig_find_auto_survey(country, fleet, b7, b8, b9);
    }

    ++ts->outer_calls;
    const uint64_t t0 = g_as.probe_enabled ? read_qpc() : 0u;

    ScopeGuard guard(ts, country);
    void* const ret = g_as.orig_find_auto_survey(country, fleet, b7, b8, b9);

    if (g_as.probe_enabled) {
        ts->outer_ticks += (read_qpc() - t0);
    }
    return ret;
}

// ============================================================================
// Detour 2 (AS2): 0x00ebc370 - CanBuildStationAround (per-call temp_ship reuse)
// ============================================================================

uint8_t __fastcall hk_can_build_station_around(void* target_iface, void* country, uint8_t kind, void* out_tooltip) {
    ThreadState* const ts = get_thread_state_fast();
    if (ts == nullptr || ts->scope_depth == 0u || ts->in_verify || verification_failed()) {
        if (w3_diag_active() && w3_in_c83590()) {
            const uint64_t w3_t0 = w3_qpc_now();
            const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
            w3_ext_add(0u, w3_qpc_now() - w3_t0);
            return r;
        }
        return g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
    }

    ++ts->inner_calls;
    const uint64_t t_inner0 = g_as.probe_enabled ? read_qpc() : 0u;

    if (!g_as.cache_enabled) {
        const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
        if (g_as.probe_enabled) {
            ts->inner_ticks += (read_qpc() - t_inner0);
        }
        return r;
    }

    ScopeFrame& scope = ts->scopes[ts->scope_depth - 1u];
    const bool is_ext = scope.is_external;
    if (is_ext) {
        ++ts->ext_inner_calls;
    }
    int32_t slot_idx = auto_survey_kind_to_slot(kind);
    const bool is_kind15 = (is_ext && kind == rva::kKindStation15);
    const bool is_kind10 = (is_ext && kind == rva::kKindMegastructure10);
    if (is_kind15) {
        slot_idx = 3;
    }

    if ((slot_idx < 0 && !is_kind10) || out_tooltip != nullptr || country != scope.country ||
        target_iface == nullptr ||
        !g_as.fn_get_best_design || !g_as.fn_temp_ship_ctor ||
        !g_as.fn_temp_ship_init_design || !g_as.fn_temp_ship_dtor ||
        !g_as.p_temp_ship_field_520)
    {
        ++ts->inner_fallbacks;
        if (is_ext) ++ts->ext_inner_fallbacks;
        const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
        if (g_as.probe_enabled) {
            ts->inner_ticks += (read_qpc() - t_inner0);
        }
        return r;
    }

    const uintptr_t* const vtbl = *reinterpret_cast<const uintptr_t* const*>(target_iface);
    if (vtbl == nullptr) {
        ++ts->inner_fallbacks;
        if (is_ext) ++ts->ext_inner_fallbacks;
        const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
        if (g_as.probe_enabled) {
            ts->inner_ticks += (read_qpc() - t_inner0);
        }
        return r;
    }

    const uintptr_t vt_e8_addr = vtbl[rva::kTargetCanBuildVtIdx];
    if (!is_audited_vt_e8(vt_e8_addr)) {
        ++ts->inner_fallbacks;
        if (is_ext) ++ts->ext_inner_fallbacks;
        const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
        if (g_as.probe_enabled) {
            ts->inner_ticks += (read_qpc() - t_inner0);
        }
        return r;
    }

    TempShipSlot* slot_ptr = nullptr;
    uint32_t resolved_design_handle = 0u;
    bool have_design_handle = false;

    if (is_kind10) {
        const void* const design_ref = g_as.fn_get_best_design(country, kind, kind, target_iface);
        if (design_ref == nullptr) {
            ++ts->inner_fallbacks;
            if (is_ext) ++ts->ext_inner_fallbacks;
            const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
            if (g_as.probe_enabled) {
                ts->inner_ticks += (read_qpc() - t_inner0);
            }
            return r;
        }
        resolved_design_handle = *reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(design_ref) + rva::kDesignRefHandleOff);
        have_design_handle = true;
        for (int i = 0; i < 4; ++i) {
            if (scope.design_slots[i].initialized && scope.design_slots[i].design_handle == resolved_design_handle) {
                slot_ptr = &scope.design_slots[i];
                break;
            }
        }
        if (slot_ptr == nullptr) {
            for (int i = 0; i < 4; ++i) {
                if (!scope.design_slots[i].initialized) {
                    slot_ptr = &scope.design_slots[i];
                    break;
                }
            }
        }
        if (slot_ptr == nullptr) {
            ++ts->inner_fallbacks;
            if (is_ext) ++ts->ext_inner_fallbacks;
            const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
            if (g_as.probe_enabled) {
                ts->inner_ticks += (read_qpc() - t_inner0);
            }
            return r;
        }
    } else {
        slot_ptr = &scope.ship_slots[slot_idx];
    }

    TempShipSlot& slot = *slot_ptr;
    if (!slot.initialized) {
        ++ts->inner_cache_misses;
        if (is_ext) ++ts->ext_inner_misses;
        const uint64_t t_build0 = g_as.probe_enabled ? read_qpc() : 0u;

        uint32_t design_handle = resolved_design_handle;
        if (!have_design_handle) {
            // For kind != 10 (5, 6, 9, 15), 0x007e0700 ignores target_iface and calls 0x007e0020.
            const void* const design_ref = g_as.fn_get_best_design(country, kind, kind, target_iface);
            if (design_ref == nullptr) {
                ++ts->inner_fallbacks;
                if (is_ext) ++ts->ext_inner_fallbacks;
                if (g_as.probe_enabled) {
                    ts->ship_build_ticks += (read_qpc() - t_build0);
                }
                const uint8_t r = g_as.orig_can_build_station(target_iface, country, kind, out_tooltip);
                if (g_as.probe_enabled) {
                    ts->inner_ticks += (read_qpc() - t_inner0);
                }
                return r;
            }
            design_handle = *reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(design_ref) + rva::kDesignRefHandleOff);
        }
        slot.design_handle = design_handle;

        uint8_t* const sb = slot.ship_buf;
        *reinterpret_cast<uintptr_t*>(sb + 0x000u) = g_as.va_vtbl_temp_ship_init;
        *reinterpret_cast<uint64_t*>(sb + 0x008u)  = 0u;
        g_as.fn_temp_ship_ctor(sb + rva::kTempShipSubObjOff);
        slot.initialized = true;
        slot.build_ok    = true;

        *reinterpret_cast<uintptr_t*>(sb + rva::kTempShipField520Off)     = *g_as.p_temp_ship_field_520;
        *reinterpret_cast<uint64_t*>(sb + rva::kTempShipField528Off)      = 0u;
        *reinterpret_cast<uintptr_t*>(sb + 0x000u)                        = g_as.va_vtbl_temp_ship_final;
        *reinterpret_cast<uint32_t*>(sb + rva::kTempShipDesignHandleOff)  = design_handle;
        *reinterpret_cast<uint32_t*>(sb + rva::kTempShipField534Off)      = 0xFFFFFFFFu;
        g_as.fn_temp_ship_init_design(sb);

        if (g_as.probe_enabled) {
            ts->ship_build_ticks += (read_qpc() - t_build0);
        }
    } else {
        ++ts->inner_cache_hits;
        if (is_ext) ++ts->ext_inner_hits;
    }

    const bool do_verify = should_verify_now(ts);
    // Written and read only when do_verify is true.
    uint8_t ship_snapshot[rva::kTempShipBytes];
    uint32_t rng_before = 0u;
    if (do_verify) {
        std::memcpy(ship_snapshot, slot.ship_buf, rva::kTempShipBytes);
        rng_before = read_global_rng_count();
    }

    const uint64_t t_e8_0 = g_as.probe_enabled ? read_qpc() : 0u;
    const auto fn_e8 = reinterpret_cast<FnTargetCanBuildE8>(vt_e8_addr);
    uint8_t fast_ret = fn_e8(target_iface, country, slot.ship_buf, nullptr);
    if (g_as.probe_enabled) {
        ts->vt_e8_ticks += (read_qpc() - t_e8_0);
    }

    if (do_verify) {
        const bool ship_intact = (std::memcmp(ship_snapshot, slot.ship_buf, rva::kTempShipBytes) == 0);
        const uint32_t rng_after_fast = read_global_rng_count();
        ts->in_verify = true;
        const uint8_t orig_ret = g_as.orig_can_build_station(target_iface, country, kind, nullptr);
        ts->in_verify = false;
        const uint32_t rng_after_orig = read_global_rng_count();
        const bool rng_intact = (rng_after_fast == rng_before) && (rng_after_orig == rng_before);
        report_verify("AS2_temp_ship", fast_ret == orig_ret, ship_intact, rng_intact,
                      fast_ret, orig_ret, target_iface, kind);
        // Reuse the reference evaluation. Never call the original a second time
        // to recover, and never rewind shared RNG or other game state here.
        fast_ret = orig_ret;
    }

    if (g_as.probe_enabled) {
        ts->inner_ticks += (read_qpc() - t_inner0);
    }
    return fast_ret;
}

// ============================================================================
// Detour 3 (AS3): 0x00eba5a0 - GameRulesCanBuildStation (1-entry 0x7d cache)
// ============================================================================

uint8_t __fastcall hk_game_rules_can_build_station(void* target_iface, void* country, uint8_t kind, void* out_tooltip) {
    ThreadState* const ts = get_thread_state_fast();
    if (ts == nullptr || ts->scope_depth == 0u || ts->in_verify ||
        !g_as.cache_enabled || !g_as.rules_cache_enabled || verification_failed())
    {
        return g_as.orig_game_rules_can_build(target_iface, country, kind, out_tooltip);
    }

    ++ts->rules_calls;
    ScopeFrame& scope = ts->scopes[ts->scope_depth - 1u];
    if (!scope.allow_rules_cache) {
        return g_as.orig_game_rules_can_build(target_iface, country, kind, out_tooltip);
    }

    const int32_t slot_idx = auto_survey_kind_to_slot(kind);
    void* const game_rules = g_as.p_game_rules_mgr ? *g_as.p_game_rules_mgr : nullptr;
    const uint8_t debug_on = g_as.p_game_rules_debug_byte ? *g_as.p_game_rules_debug_byte : 1u;

    if (slot_idx < 0 || out_tooltip != nullptr || country != scope.country ||
        target_iface == nullptr || game_rules == nullptr || debug_on != 0u ||
        !g_as.fn_game_rules_check_id || !g_as.fn_game_rules_check_obs9)
    {
        ++ts->rules_fallbacks;
        return g_as.orig_game_rules_can_build(target_iface, country, kind, out_tooltip);
    }

    const bool do_verify = should_verify_now(ts);
    const uint32_t rng_before = do_verify ? read_global_rng_count() : 0u;

    bool rule_7d_ok = false;
    bool used_cache = false;
    if (scope.has_last_target && scope.last_target == target_iface && scope.last_target_country == country) {
        rule_7d_ok = scope.last_rule_7d_ok;
        used_cache = true;
    } else {
        ++ts->rules_7d_evals;
        const uint64_t t0 = g_as.probe_enabled ? read_qpc() : 0u;
        rule_7d_ok = (g_as.fn_game_rules_check_id(
            game_rules, rva::kRuleIdStationBase, country, target_iface, nullptr) != 0u);
        if (g_as.probe_enabled) {
            ts->rules_7d_ticks += (read_qpc() - t0);
        }
        scope.has_last_target     = true;
        scope.last_target         = target_iface;
        scope.last_target_country = country;
        scope.last_rule_7d_ok     = rule_7d_ok;
    }

    uint8_t fast_ret = 0u;
    if (!rule_7d_ok) {
        if (used_cache) {
            ++ts->rules_7d_false_skips;
        }
        fast_ret = 0u;
    } else {
        if (used_cache) {
            ++ts->rules_7d_true_hits;
        }
        const uint64_t t1 = g_as.probe_enabled ? read_qpc() : 0u;
        fast_ret = dispatch_rule_after_7d(game_rules, country, target_iface, kind);
        if (g_as.probe_enabled) {
            ts->rules_rest_ticks += (read_qpc() - t1);
        }
    }

    if (do_verify) {
        const uint32_t rng_after_fast = read_global_rng_count();
        ts->in_verify = true;
        const uint8_t orig_ret = g_as.orig_game_rules_can_build(target_iface, country, kind, nullptr);
        ts->in_verify = false;
        const uint32_t rng_after_orig = read_global_rng_count();
        const bool rng_intact = (rng_after_fast == rng_before) && (rng_after_orig == rng_before);
        report_verify(used_cache ? (rule_7d_ok ? "AS3_7d_true_hit" : "AS3_7d_false_skip") : "AS3_7d_eval",
                      fast_ret == orig_ret, true, rng_intact,
                      fast_ret, orig_ret, target_iface, kind);
        return orig_ret;
    }

    return fast_ret;
}

// ============================================================================
// Test Mock Config, Verify Table, Telemetry & Lifecycle
// ============================================================================

void configure_auto_survey_test_mock_env(const AutoSurveyTestMockEnv* env) noexcept {
    g_as.verify_failed.store(false, std::memory_order_relaxed);
    if (env == nullptr) {
        g_as.orig_find_auto_survey     = nullptr;
        g_as.orig_can_build_station    = nullptr;
        g_as.orig_game_rules_can_build = nullptr;
        bind_default_exe_pointers(g_as.exe_base);
        g_as.cache_enabled       = false;
        g_as.rules_cache_enabled = false;
        g_as.probe_enabled       = false;
        g_as.verify_limit        = 0u;
        return;
    }

    if (g_as.qpc_freq <= 0) {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        g_as.qpc_freq = f.QuadPart;
    }

    g_as.orig_find_auto_survey     = reinterpret_cast<FnFindAutoSurveyOrder>(env->orig_find_auto_survey);
    g_as.orig_can_build_station    = reinterpret_cast<FnCanBuildStationAround>(env->orig_can_build_station);
    g_as.orig_game_rules_can_build = reinterpret_cast<FnGameRulesCanBuild>(env->orig_game_rules_can_build);

    g_as.fn_get_best_design       = reinterpret_cast<FnGetBestStationDesign>(env->fn_get_best_design);
    g_as.fn_temp_ship_ctor        = reinterpret_cast<FnTempShipCtor>(env->fn_temp_ship_ctor);
    g_as.fn_temp_ship_init_design = reinterpret_cast<FnTempShipInitDesign>(env->fn_temp_ship_init_design);
    g_as.fn_temp_ship_dtor        = reinterpret_cast<FnTempShipDtor>(env->fn_temp_ship_dtor);
    g_as.fn_game_rules_check_id   = reinterpret_cast<FnGameRulesCheckId>(env->fn_game_rules_check_id);
    g_as.fn_game_rules_check_obs9 = reinterpret_cast<FnGameRulesCheckObs9>(env->fn_game_rules_check_obs9);

    g_as.va_vtbl_temp_ship_init   = env->va_vtbl_temp_ship_init;
    g_as.va_vtbl_temp_ship_final  = env->va_vtbl_temp_ship_final;
    g_as.va_planet_can_build_e8   = env->va_planet_can_build_e8;
    g_as.va_orbital_can_build_e8  = env->va_orbital_can_build_e8;

    g_as.p_game_rules_mgr         = env->p_game_rules_mgr;
    g_as.p_temp_ship_field_520    = env->p_temp_ship_field_520;
    g_as.p_global_rng_count       = env->p_global_rng_count;
    g_as.p_game_rules_debug_byte  = env->p_game_rules_debug_byte;

    g_as.cache_enabled       = env->cache_enabled;
    g_as.rules_cache_enabled = env->rules_cache_enabled;
    g_as.probe_enabled       = env->probe_enabled;
    g_as.verify_limit        = env->verify_limit;
    g_as.enabled             = env->cache_enabled || env->probe_enabled;
    g_as.installed           = g_as.enabled;

    if (g_as.tls_idx == TLS_OUT_OF_INDEXES) {
        g_as.tls_idx      = TlsAlloc();
        g_as.fast_teb_tls = probe_fast_teb_tls(g_as.tls_idx);
    }
}

void reset_auto_survey_stats() noexcept {
    const LONG n = g_as.thread_count;
    const uint32_t bound = (n <= 0)
        ? 0u
        : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
    for (uint32_t i = 0; i < bound; ++i) {
        ThreadState* const ts = g_as.threads[i].load(std::memory_order_acquire);
        if (ts != nullptr) {
            clear_thread_stats(*ts);
        }
    }
    if (g_as.test_fallback_tls != nullptr) {
        clear_thread_stats(*g_as.test_fallback_tls);
    }
    g_as.verify_checks.store(0u, std::memory_order_relaxed);
    g_as.verify_mismatches.store(0u, std::memory_order_relaxed);
    g_as.verify_ship_byte_diffs.store(0u, std::memory_order_relaxed);
    g_as.verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_as.verify_logs_emitted.store(0u, std::memory_order_relaxed);
}

size_t get_auto_survey_verify_table(const AutoSurveyVerifyEntry** out_entries) noexcept {
    if (out_entries != nullptr) {
        *out_entries = kVerifyTable;
    }
    return sizeof(kVerifyTable) / sizeof(kVerifyTable[0]);
}

AutoSurveyStatsSnapshot get_auto_survey_stats() noexcept {
    AutoSurveyStatsSnapshot s{};
    s.enabled                = g_as.enabled;
    s.installed              = g_as.installed;
    s.cache_enabled          = g_as.cache_enabled;
    s.rules_cache_enabled    = g_as.rules_cache_enabled;
    s.probe_enabled          = g_as.probe_enabled;
    s.fast_teb_tls           = g_as.fast_teb_tls;
    s.hooks_ok               = g_as.hooks_ok;
    s.hooks_failed           = g_as.hooks_failed;
    s.verify_limit           = g_as.verify_limit;
    s.verify_checks          = g_as.verify_checks.load(std::memory_order_relaxed);
    s.verify_mismatches      = g_as.verify_mismatches.load(std::memory_order_relaxed);
    s.verify_ship_byte_diffs = g_as.verify_ship_byte_diffs.load(std::memory_order_relaxed);
    s.verify_rng_diffs       = g_as.verify_rng_diffs.load(std::memory_order_relaxed);
    s.cache_suspended        = verification_failed();

    uint64_t outer_t = 0, inner_t = 0, build_t = 0, e8_t = 0, r7d_t = 0, rrest_t = 0;

    auto accum = [&](const ThreadState& ts) noexcept {
        s.outer_calls           += ts.outer_calls;
        s.outer_depth_overflows += ts.outer_depth_overflows;
        s.inner_calls           += ts.inner_calls;
        s.inner_cache_hits      += ts.inner_cache_hits;
        s.inner_cache_misses    += ts.inner_cache_misses;
        s.inner_fallbacks       += ts.inner_fallbacks;
        s.inner_dtor_calls      += ts.inner_dtor_calls;
        s.rules_calls           += ts.rules_calls;
        s.rules_7d_evals        += ts.rules_7d_evals;
        s.rules_7d_false_skips  += ts.rules_7d_false_skips;
        s.rules_7d_true_hits    += ts.rules_7d_true_hits;
        s.rules_fallbacks       += ts.rules_fallbacks;
        s.ext_scope_enters      += ts.ext_scope_enters;
        s.ext_inner_calls       += ts.ext_inner_calls;
        s.ext_inner_hits        += ts.ext_inner_hits;
        s.ext_inner_misses      += ts.ext_inner_misses;
        s.ext_inner_fallbacks   += ts.ext_inner_fallbacks;

        outer_t += ts.outer_ticks;
        inner_t += ts.inner_ticks;
        build_t += ts.ship_build_ticks;
        e8_t    += ts.vt_e8_ticks;
        r7d_t   += ts.rules_7d_ticks;
        rrest_t += ts.rules_rest_ticks;
    };

    const LONG n = g_as.thread_count;
    const uint32_t bound = (n <= 0)
        ? 0u
        : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
    for (uint32_t i = 0; i < bound; ++i) {
        const ThreadState* const ts = g_as.threads[i].load(std::memory_order_acquire);
        if (ts != nullptr) {
            accum(*ts);
        }
    }
    if (g_as.test_fallback_tls != nullptr) {
        accum(*g_as.test_fallback_tls);
    }

    s.outer_total_ms = ticks_to_ms(outer_t);
    s.inner_total_ms = ticks_to_ms(inner_t);
    s.ship_build_ms  = ticks_to_ms(build_t);
    s.vt_e8_ms       = ticks_to_ms(e8_t);
    s.rules_7d_ms    = ticks_to_ms(r7d_t);
    s.rules_rest_ms  = ticks_to_ms(rrest_t);
    return s;
}

size_t format_auto_survey_shutdown_summary(char* buf, size_t buf_cap, const AutoSurveyStatsSnapshot& s) noexcept {
    if (buf == nullptr || buf_cap == 0u) {
        return 0u;
    }
    int n = std::snprintf(
        buf,
        buf_cap,
        "[opt_auto_survey] shutdown"
        " outer_calls=%llu"
        " inner_calls=%llu"
        " inner_cache_hits=%llu"
        " inner_cache_misses=%llu"
        " inner_fallbacks=%llu"
        " inner_dtor_calls=%llu"
        " rules_calls=%llu"
        " rules_7d_evals=%llu"
        " rules_7d_false_skips=%llu"
        " rules_7d_true_hits=%llu"
        " rules_fallbacks=%llu"
        " verify_checks=%llu"
        " verify_mismatches=%llu"
        " verify_ship_byte_diffs=%llu"
        " verify_rng_diffs=%llu cache_suspended=%u"
        " ext_scopes=%llu ext_calls=%llu ext_hits=%llu ext_misses=%llu ext_fb=%llu",
        static_cast<unsigned long long>(s.outer_calls),
        static_cast<unsigned long long>(s.inner_calls),
        static_cast<unsigned long long>(s.inner_cache_hits),
        static_cast<unsigned long long>(s.inner_cache_misses),
        static_cast<unsigned long long>(s.inner_fallbacks),
        static_cast<unsigned long long>(s.inner_dtor_calls),
        static_cast<unsigned long long>(s.rules_calls),
        static_cast<unsigned long long>(s.rules_7d_evals),
        static_cast<unsigned long long>(s.rules_7d_false_skips),
        static_cast<unsigned long long>(s.rules_7d_true_hits),
        static_cast<unsigned long long>(s.rules_fallbacks),
        static_cast<unsigned long long>(s.verify_checks),
        static_cast<unsigned long long>(s.verify_mismatches),
        static_cast<unsigned long long>(s.verify_ship_byte_diffs),
        static_cast<unsigned long long>(s.verify_rng_diffs),
        s.cache_suspended ? 1u : 0u,
        static_cast<unsigned long long>(s.ext_scope_enters),
        static_cast<unsigned long long>(s.ext_inner_calls),
        static_cast<unsigned long long>(s.ext_inner_hits),
        static_cast<unsigned long long>(s.ext_inner_misses),
        static_cast<unsigned long long>(s.ext_inner_fallbacks));
    if (n < 0) {
        buf[0] = '\0';
        return 0u;
    }
    size_t pos = static_cast<size_t>(n);
    if (pos >= buf_cap) {
        return buf_cap - 1u;
    }
    if (s.probe_enabled) {
        const int m = std::snprintf(
            buf + pos,
            buf_cap - pos,
            " outer_total_ms=%.3f"
            " inner_total_ms=%.3f"
            " ship_build_ms=%.3f"
            " vt_e8_ms=%.3f"
            " rules_7d_ms=%.3f"
            " rules_rest_ms=%.3f",
            s.outer_total_ms,
            s.inner_total_ms,
            s.ship_build_ms,
            s.vt_e8_ms,
            s.rules_7d_ms,
            s.rules_rest_ms);
        if (m > 0) {
            pos += static_cast<size_t>(m);
            if (pos >= buf_cap) {
                pos = buf_cap - 1u;
            }
        }
    }
    return pos;
}

OptModuleResult init_opt_auto_survey(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "auto_survey";

    g_as.enabled             = false;
    g_as.installed           = false;
    g_as.cache_enabled       = false;
    g_as.rules_cache_enabled = false;
    g_as.probe_enabled       = false;
    g_as.hooks_ok            = 0;
    g_as.hooks_failed        = 0;
    g_as.exe_base            = ctx.exe_base;
    g_as.log_fn              = ctx.log_fn;
    g_as.verify_failed.store(false, std::memory_order_relaxed);
    g_as.verify_checks.store(0u, std::memory_order_relaxed);
    g_as.verify_mismatches.store(0u, std::memory_order_relaxed);
    g_as.verify_ship_byte_diffs.store(0u, std::memory_order_relaxed);
    g_as.verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_as.verify_logs_emitted.store(0u, std::memory_order_relaxed);

    const bool want_cache = mts_env_bool(kEnvAutoSurveyCache, false);
    const bool want_probe = mts_env_bool(kEnvAutoSurveyProbe, false);

    if (!want_cache && !want_probe) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_AUTO_SURVEY_CACHE=0 PROBE=0)");
        return res;
    }

    g_as.cache_enabled       = want_cache;
    g_as.rules_cache_enabled = want_cache && mts_env_bool(kEnvAutoSurveyRulesCache, true);
    g_as.probe_enabled       = want_probe;

    wchar_t verify_buf[64]{};
    const DWORD vlen = GetEnvironmentVariableW(kEnvAutoSurveyVerify, verify_buf, 64u);
    g_as.verify_limit = (vlen > 0u && vlen < 64u) ? parse_auto_survey_verify_limit(verify_buf) : 0u;

    g_as.enabled = true;
    res.enabled  = true;

    if (ctx.exe_base == 0u) {
        res.hooks_failed  = 1u;
        g_as.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "failed: exe_base == 0");
        return res;
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_as.qpc_freq = freq.QuadPart;

    if (g_as.tls_idx == TLS_OUT_OF_INDEXES) {
        g_as.tls_idx      = TlsAlloc();
        g_as.fast_teb_tls = probe_fast_teb_tls(g_as.tls_idx);
    }
    if (g_as.tls_idx == TLS_OUT_OF_INDEXES) {
        res.hooks_failed  = 1u;
        g_as.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "failed: TlsAlloc failed");
        return res;
    }

    bind_default_exe_pointers(ctx.exe_base);

    auto install_hook = [&](const char* name, uint32_t rva, void* detour, void** out_orig,
                            const uint8_t* sig, size_t sig_len) {
        if (mts_install_detour(name, ctx.exe_base + rva, detour, out_orig, sig, sig_len)) {
            ++res.hooks_ok;
        } else {
            ++res.hooks_failed;
        }
    };

    install_hook(
        "AS1_FindAutoSurveyOrder",
        rva::kFindAutoSurveyOrder,
        reinterpret_cast<void*>(&hk_find_auto_survey_order),
        reinterpret_cast<void**>(&g_as.orig_find_auto_survey),
        kSigFindAutoSurveyOrder,
        sizeof(kSigFindAutoSurveyOrder));

    install_hook(
        "AS2_CanBuildStationAround",
        rva::kCanBuildStationAround,
        reinterpret_cast<void*>(&hk_can_build_station_around),
        reinterpret_cast<void**>(&g_as.orig_can_build_station),
        kSigCanBuildStationAround,
        sizeof(kSigCanBuildStationAround));

    if (g_as.rules_cache_enabled) {
        install_hook(
            "AS3_GameRulesCanBuildStation",
            rva::kGameRulesCanBuildStation,
            reinterpret_cast<void*>(&hk_game_rules_can_build_station),
            reinterpret_cast<void**>(&g_as.orig_game_rules_can_build),
            kSigGameRulesCanBuildStation,
            sizeof(kSigGameRulesCanBuildStation));
    }

    res.installed     = (res.hooks_ok > 0u && res.hooks_failed == 0u);
    g_as.installed    = res.installed;
    g_as.hooks_ok     = res.hooks_ok;
    g_as.hooks_failed = res.hooks_failed;

    std::snprintf(
        res.summary,
        sizeof(res.summary),
        "hooks=%u/%u cache=%d rules_cache=%d probe=%d teb_tls=%d verify=%s",
        res.hooks_ok,
        res.hooks_ok + res.hooks_failed,
        g_as.cache_enabled ? 1 : 0,
        g_as.rules_cache_enabled ? 1 : 0,
        g_as.probe_enabled ? 1 : 0,
        g_as.fast_teb_tls ? 1 : 0,
        g_as.verify_limit > 0u ? "on" : "off");

    as_logf("[opt_auto_survey] %s\n", res.summary);
    return res;
}

void shutdown_opt_auto_survey(bool process_terminating) {
    if (!g_as.enabled && g_as.tls_idx == TLS_OUT_OF_INDEXES && g_as.test_fallback_tls == nullptr) {
        return;
    }

    if (g_as.enabled && g_as.log_fn != nullptr) {
        const AutoSurveyStatsSnapshot snap = get_auto_survey_stats();
        char summary[768]{};
        if (format_auto_survey_shutdown_summary(summary, sizeof(summary), snap) > 0u) {
            as_logf("%s", summary);
        }
    }

    if (!process_terminating) {
        const LONG n = InterlockedExchange(&g_as.thread_count, 0);
        const uint32_t bound = (n <= 0)
            ? 0u
            : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
        for (uint32_t i = 0; i < bound; ++i) {
            ThreadState* const ts = g_as.threads[i].exchange(nullptr, std::memory_order_acq_rel);
            if (ts != nullptr) {
                ts->~ThreadState();
                VirtualFree(ts, 0u, MEM_RELEASE);
            }
        }
        if (g_as.test_fallback_tls != nullptr) {
            g_as.test_fallback_tls->~ThreadState();
            VirtualFree(g_as.test_fallback_tls, 0u, MEM_RELEASE);
            g_as.test_fallback_tls = nullptr;
        }
        if (g_as.tls_idx != TLS_OUT_OF_INDEXES) {
            TlsFree(g_as.tls_idx);
            g_as.tls_idx      = TLS_OUT_OF_INDEXES;
            g_as.fast_teb_tls = false;
        }
    }

    g_as.enabled   = false;
    g_as.installed = false;
}

void append_opt_auto_survey_json(char* buf, size_t buf_cap, size_t* pos) {
    const AutoSurveyStatsSnapshot s = get_auto_survey_stats();
    if (!s.enabled) {
        mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": false}");
        return;
    }

    mts_json_appendf(
        buf,
        buf_cap,
        pos,
        "{"
        "\"enabled\": true, "
        "\"installed\": %s, "
        "\"cache_enabled\": %s, "
        "\"rules_cache_enabled\": %s, "
        "\"probe_enabled\": %s, "
        "\"fast_teb_tls\": %s, "
        "\"hooks_ok\": %u, "
        "\"hooks_failed\": %u, "
        "\"outer_calls\": %llu, "
        "\"outer_depth_overflows\": %llu, "
        "\"inner_calls\": %llu, "
        "\"inner_cache_hits\": %llu, "
        "\"inner_cache_misses\": %llu, "
        "\"inner_fallbacks\": %llu, "
        "\"inner_dtor_calls\": %llu, "
        "\"rules_calls\": %llu, "
        "\"rules_7d_evals\": %llu, "
        "\"rules_7d_false_skips\": %llu, "
        "\"rules_7d_true_hits\": %llu, "
        "\"rules_fallbacks\": %llu, "
        "\"outer_total_ms\": %.3f, "
        "\"inner_total_ms\": %.3f, "
        "\"ship_build_ms\": %.3f, "
        "\"vt_e8_ms\": %.3f, "
        "\"rules_7d_ms\": %.3f, "
        "\"rules_rest_ms\": %.3f, "
        "\"verify_enabled\": %s, "
        "\"verify_checks\": %llu, "
        "\"verify_mismatches\": %llu, "
        "\"verify_ship_byte_diffs\": %llu, "
        "\"verify_rng_diffs\": %llu, "
        "\"cache_suspended\": %s, "
        "\"ext_scopes\": %llu, "
        "\"ext_calls\": %llu, "
        "\"ext_hits\": %llu, "
        "\"ext_misses\": %llu, "
        "\"ext_fb\": %llu"
        "}",
        s.installed ? "true" : "false",
        s.cache_enabled ? "true" : "false",
        s.rules_cache_enabled ? "true" : "false",
        s.probe_enabled ? "true" : "false",
        s.fast_teb_tls ? "true" : "false",
        s.hooks_ok,
        s.hooks_failed,
        static_cast<unsigned long long>(s.outer_calls),
        static_cast<unsigned long long>(s.outer_depth_overflows),
        static_cast<unsigned long long>(s.inner_calls),
        static_cast<unsigned long long>(s.inner_cache_hits),
        static_cast<unsigned long long>(s.inner_cache_misses),
        static_cast<unsigned long long>(s.inner_fallbacks),
        static_cast<unsigned long long>(s.inner_dtor_calls),
        static_cast<unsigned long long>(s.rules_calls),
        static_cast<unsigned long long>(s.rules_7d_evals),
        static_cast<unsigned long long>(s.rules_7d_false_skips),
        static_cast<unsigned long long>(s.rules_7d_true_hits),
        static_cast<unsigned long long>(s.rules_fallbacks),
        s.outer_total_ms,
        s.inner_total_ms,
        s.ship_build_ms,
        s.vt_e8_ms,
        s.rules_7d_ms,
        s.rules_rest_ms,
        s.verify_limit > 0u ? "true" : "false",
        static_cast<unsigned long long>(s.verify_checks),
        static_cast<unsigned long long>(s.verify_mismatches),
        static_cast<unsigned long long>(s.verify_ship_byte_diffs),
        static_cast<unsigned long long>(s.verify_rng_diffs),
        s.cache_suspended ? "true" : "false",
        static_cast<unsigned long long>(s.ext_scope_enters),
        static_cast<unsigned long long>(s.ext_inner_calls),
        static_cast<unsigned long long>(s.ext_inner_hits),
        static_cast<unsigned long long>(s.ext_inner_misses),
        static_cast<unsigned long long>(s.ext_inner_fallbacks));
}

bool enter_external_temp_ship_scope(void* country) noexcept {
    if (!g_as.installed || !g_as.cache_enabled || country == nullptr || verification_failed()) {
        return false;
    }
    ThreadState* const ts = get_or_alloc_thread_state();
    if (ts == nullptr || ts->in_verify || ts->scope_depth >= rva::kMaxScopeDepth) {
        if (ts != nullptr && ts->scope_depth >= rva::kMaxScopeDepth) {
            ++ts->outer_depth_overflows;
        }
        return false;
    }
    ScopeFrame& f = ts->scopes[ts->scope_depth];
    f.country             = country;
    f.is_external         = true;
    f.allow_rules_cache   = false;
    f.last_target         = nullptr;
    f.last_target_country = nullptr;
    f.has_last_target     = false;
    f.last_rule_7d_ok     = false;
    for (int i = 0; i < 4; ++i) {
        f.ship_slots[i].initialized   = false;
        f.ship_slots[i].build_ok      = false;
        f.ship_slots[i].design_handle = 0;
        f.design_slots[i].initialized   = false;
        f.design_slots[i].build_ok      = false;
        f.design_slots[i].design_handle = 0;
    }
    ++ts->scope_depth;
    ++ts->ext_scope_enters;
    return true;
}

void leave_external_temp_ship_scope() noexcept {
    ThreadState* const ts = get_thread_state_fast();
    if (ts == nullptr || ts->scope_depth == 0u) {
        return;
    }
    --ts->scope_depth;
    destroy_scope_ships(ts, ts->scopes[ts->scope_depth]);
}

} // namespace mts::auto_survey
