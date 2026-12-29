#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

namespace mts::auto_survey {

// ============================================================================
// Track 1 Module: Auto-Station Finder (0x00e0f040) Per-Call Temp-Ship &
//                 CGameRules(0x7d) Reuse (opt_auto_survey)
// ============================================================================
// Audited against Stellaris v4.6.2 "Corona Borealis" (9281),
// ImageBase 0x140000000, TimeDateStamp 0x6b12a621.
//
// NOTE ON NAMING:
//   Stage 8B (opt_s8b_fleet_serial.h) labeled 0x00e0f040 as
//   `kS8bFnFindAutoSurveyOrder` (and S1g timed it under "auto_survey" at
//   4,049.8 ms / 360d across 48 calls, avg 84.4 ms, peak 91.51 ms, 1.08 cores).
//   Disassembly confirms 0x00e0f040 is the automated station-building order
//   finder for kind enum values 5, 6, and 9 (flags_70 bits 7, 8, 9), making
//   18 call sites to CanBuildStationAround (0x00ebc370) across every planet
//   ([sys+0x558]) and orbital object ([sys+0x600]) in [country+0x3370].
//
// DayTrace-1217/Q1 (682 samples inside 0x00e0f040) breakdown:
//   - 0x00ebc370 (CanBuildStationAround): 655 / 682 (96.0%)
//       * 0x007e0700 (GetBestStationDesign): 158 / 682 (23.2%)
//         For kind != 10 (5, 6, 9), target_iface is COMPLETELY IGNORED and
//         0x007e0020 linearly scans [g_GameState+0x7f0] (stride 0x68).
//       * 0x00df1640 + 0x00df1c90 + 0x001ca680: 366 / 682 (53.7%)
//         Constructs, fills via ship_design_stats.cpp (0x00fab1d0), and
//         destroys the EXACT same 0x538-byte temp CShip for every check.
//       * vt[0xe8/8] (0x00f2b460=128, 0x00ebc460=2): 130 / 682 (19.1%)
//         Never mutates temp_ship; 0x00eba5a0 runs 0x0063d260(rule=0x7d)
//         independently of `kind` up to 3x back-to-back on the same target.
//
// Safety guarantees:
//   - Strictly scoped to a SINGLE synchronous 0x00e0f040 invocation on the
//     calling thread (zero cross-call caching, zero staleness risk).
//   - Because 0x00df1640 stores self-referential CPdxHybridArray inline-buffer
//     pointers ([this+0x3b0] -> this+0x3c0, [this+0x3d8] -> this+0x3e8), each
//     cached 0x540-byte temp_ship is constructed & destroyed IN-PLACE at a
//     stable address (never memcpy'd or relocated).
//   - Only accelerates vt[0xe8/8] == 0x00f2b460 or 0x00ebc460 (both audited
//     read-only on temp_ship), kind in {5, 6, 9}, out_tooltip == nullptr, and
//     country == scope.country. All other calls fall back to orig_*.
//   - Zero gameplay rule cuts, zero ordering changes, zero RNG consumption.
//   - Default OFF until explicitly enabled via INI / env:
//       MTS_OPT_AUTO_SURVEY_CACHE=0|1       (master switch, default 0)
//       MTS_OPT_AUTO_SURVEY_RULES_CACHE=0|1 (0x00eba5a0 0x7d 1-entry cache, default 1 when CACHE=1)
//       MTS_OPT_AUTO_SURVEY_PROBE=0|1       (QPC sub-timing telemetry, default 0)
//       MTS_AUTO_SURVEY_VERIFY=0|1|N|all    (live shadow verifier: bool, 0x538B ship immutability, RNG)
// ============================================================================

namespace rva {

// Exclusive .pdata-ENTRY detour targets (3 sites, 0 overlap with v4.6.2/v3.14 modules)
inline constexpr uint32_t kFindAutoSurveyOrder      = 0x00e0f040u; // sz=0x11f7 (single caller 0x00e12446)
inline constexpr uint32_t kCanBuildStationAround    = 0x00ebc370u; // sz=0x00e3 (18 call sites in 0x00e0f040)
inline constexpr uint32_t kGameRulesCanBuildStation = 0x00eba5a0u; // sz=0x03fc (called by 0x00ebaa80)

// Audited read-only helpers & vtable targets (called/compared directly, NEVER hooked)
inline constexpr uint32_t kFnGetBestStationDesign   = 0x007e0700u; // const void*(country, kind, unused_r8b, target_iface)
inline constexpr uint32_t kFnTempShipCtor           = 0x00df1640u; // void*(ship_buf + 0x10)
inline constexpr uint32_t kFnTempShipInitDesign     = 0x00df1c90u; // void(ship_buf)
inline constexpr uint32_t kFnTempShipDtor           = 0x001ca680u; // void(ship_buf + 0x10)
inline constexpr uint32_t kFnPlanetCanBuildE8       = 0x00f2b460u; // vt[29] CPlanet (read-only on temp_ship)
inline constexpr uint32_t kFnOrbitalCanBuildE8      = 0x00ebc460u; // vt[29] orbital object (read-only on temp_ship)
inline constexpr uint32_t kFnGameRulesCheckId       = 0x0063d260u; // uint8_t(mgr, id, country, target, tooltip)
inline constexpr uint32_t kFnGameRulesCheckObs9     = 0x0063dab0u; // uint8_t(mgr, country, target, tooltip)

// Audited vtables & engine globals
inline constexpr uint32_t kVtblTempShipInit         = 0x02534068u;
inline constexpr uint32_t kVtblTempShipFinal        = 0x025340b8u;
inline constexpr uint32_t kGblGameRulesMgr          = 0x03357a00u;
inline constexpr uint32_t kGblTempShipField520      = 0x033584b8u;
inline constexpr uint32_t kGblGlobalRngCount        = 0x033660d8u;
inline constexpr uint32_t kGblGameRulesDebugByte    = 0x0339b42bu;

// Audited struct & vtable layout constants
inline constexpr size_t   kTempShipBytes            = 0x538u; // [0x000..0x538)
inline constexpr size_t   kTempShipBufAllocBytes    = 0x540u; // 16-byte aligned storage
inline constexpr size_t   kTempShipSubObjOff        = 0x010u; // ctor (0x00df1640) & dtor (0x001ca680) offset
inline constexpr size_t   kTempShipField520Off      = 0x520u; // *0x033584b8
inline constexpr size_t   kTempShipField528Off      = 0x528u; // 0
inline constexpr size_t   kTempShipDesignHandleOff  = 0x530u; // *(uint32_t*)(design_ref + 0x10)
inline constexpr size_t   kTempShipField534Off      = 0x534u; // 0xFFFFFFFFu
inline constexpr size_t   kDesignRefHandleOff       = 0x010u;
inline constexpr size_t   kTargetCanBuildVtIdx      = 29u;    // +0xe8

inline constexpr int32_t  kRuleIdStationBase        = 0x7d;
inline constexpr int32_t  kRuleIdStationKind5       = 0x7e;
inline constexpr int32_t  kRuleIdStationKind6       = 0x7f;

inline constexpr uint8_t  kKindMining               = 5u;
inline constexpr uint8_t  kKindResearch             = 6u;
inline constexpr uint8_t  kKindObservation          = 9u;
inline constexpr uint8_t  kKindMegastructure10      = 10u;
inline constexpr uint8_t  kKindStation15            = 15u;
inline constexpr uint32_t kMaxScopeDepth            = 4u;

} // namespace rva

struct AutoSurveyVerifyEntry {
    const char*    name;
    uint32_t       rva;
    const uint8_t* expected_bytes;
    size_t         len;
    bool           is_code_patch;
};

struct AutoSurveyStatsSnapshot {
    bool     enabled                 = false;
    bool     installed               = false;
    bool     cache_enabled           = false;
    bool     rules_cache_enabled     = false;
    bool     probe_enabled           = false;
    bool     fast_teb_tls            = false;
    uint32_t hooks_ok                = 0;
    uint32_t hooks_failed            = 0;

    // Outer 0x00e0f040 calls
    uint64_t outer_calls             = 0;
    uint64_t outer_depth_overflows   = 0;

    // Inner 0x00ebc370 temp-ship cache
    uint64_t inner_calls             = 0;
    uint64_t inner_cache_hits        = 0;
    uint64_t inner_cache_misses      = 0;
    uint64_t inner_fallbacks         = 0;
    uint64_t inner_dtor_calls        = 0;

    // CGameRules 0x00eba5a0 1-entry 0x7d cache
    uint64_t rules_calls             = 0;
    uint64_t rules_7d_evals          = 0;
    uint64_t rules_7d_false_skips    = 0;
    uint64_t rules_7d_true_hits      = 0;
    uint64_t rules_fallbacks         = 0;

    // Optional QPC sub-timing totals (only accumulated when MTS_OPT_AUTO_SURVEY_PROBE=1)
    double   outer_total_ms          = 0.0;
    double   inner_total_ms          = 0.0;
    double   ship_build_ms           = 0.0;
    double   vt_e8_ms                = 0.0;
    double   rules_7d_ms             = 0.0;
    double   rules_rest_ms           = 0.0;

    // External temp_ship scopes (e.g. AI_c83590 -> AS2_CanBuildStationAround)
    uint64_t ext_scope_enters        = 0;
    uint64_t ext_inner_calls         = 0;
    uint64_t ext_inner_hits          = 0;
    uint64_t ext_inner_misses        = 0;
    uint64_t ext_inner_fallbacks     = 0;

    // Shadow verification (MTS_AUTO_SURVEY_VERIFY)
    uint64_t verify_limit            = 0;
    uint64_t verify_checks           = 0;
    uint64_t verify_mismatches       = 0;
    uint64_t verify_ship_byte_diffs  = 0;
    uint64_t verify_rng_diffs        = 0;
    bool     cache_suspended         = false;  // Sticky until fresh module initialization.
};

// Pure testable helpers
int32_t  auto_survey_kind_to_slot(uint8_t kind) noexcept;
uint64_t parse_auto_survey_verify_limit(const wchar_t* value) noexcept;

// Optional hermetic mock environment for unit tests (never needed in production)
struct AutoSurveyTestMockEnv {
    void*    orig_find_auto_survey     = nullptr;
    void*    orig_can_build_station    = nullptr;
    void*    orig_game_rules_can_build = nullptr;

    void*    fn_get_best_design        = nullptr;
    void*    fn_temp_ship_ctor         = nullptr;
    void*    fn_temp_ship_init_design  = nullptr;
    void*    fn_temp_ship_dtor         = nullptr;
    void*    fn_game_rules_check_id    = nullptr;
    void*    fn_game_rules_check_obs9  = nullptr;

    uintptr_t va_vtbl_temp_ship_init   = 0;
    uintptr_t va_vtbl_temp_ship_final  = 0;
    uintptr_t va_planet_can_build_e8   = 0;
    uintptr_t va_orbital_can_build_e8  = 0;

    void* const*      p_game_rules_mgr        = nullptr;
    const uintptr_t*  p_temp_ship_field_520   = nullptr;
    const uint32_t*   p_global_rng_count      = nullptr;
    const uint8_t*    p_game_rules_debug_byte = nullptr;

    bool     cache_enabled             = false;
    bool     rules_cache_enabled       = false;
    bool     probe_enabled             = false;
    uint64_t verify_limit              = 0;
};

// Direct detour entry points exposed for hermetic unit tests
void*   __fastcall hk_find_auto_survey_order(void* country, void* fleet, uint8_t b7, uint8_t b8, uint8_t b9);
uint8_t __fastcall hk_can_build_station_around(void* target_iface, void* country, uint8_t kind, void* out_tooltip);
uint8_t __fastcall hk_game_rules_can_build_station(void* target_iface, void* country, uint8_t kind, void* out_tooltip);

void configure_auto_survey_test_mock_env(const AutoSurveyTestMockEnv* env) noexcept;
void reset_auto_survey_stats() noexcept;

size_t                  get_auto_survey_verify_table(const AutoSurveyVerifyEntry** out_entries) noexcept;
AutoSurveyStatsSnapshot get_auto_survey_stats() noexcept;
size_t                  format_auto_survey_shutdown_summary(char* buf, size_t buf_cap, const AutoSurveyStatsSnapshot& s) noexcept;

OptModuleResult init_opt_auto_survey(const MtContext& ctx);
void            shutdown_opt_auto_survey(bool process_terminating);
void            append_opt_auto_survey_json(char* buf, size_t buf_cap, size_t* pos);

// External synchronous temp_ship-only scope (used by Wave 3 AI_c83590 optimization)
bool            enter_external_temp_ship_scope(void* country) noexcept;
void            leave_external_temp_ship_scope() noexcept;

} // namespace mts::auto_survey
