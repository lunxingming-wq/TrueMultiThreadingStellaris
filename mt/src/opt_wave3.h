#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

namespace mts::wave3 {

// ============================================================================
// Wave 3 Lossless Monthly-Peak Optimizations (Stellaris v4.6.2 / 9281)
// ============================================================================
// Pinpointed by R6 (w3d3) & R9 (w3d6) clean 15-month diagnostics:
//   - AI_c83590 (0x00c83590): 64.2-74.1 ms/mo single-threaded wall (cid=0).
//     Ext_AS2_out (0x00ebc370 outside FindAutoSurvey) = 224,251 calls / 15 mo
//     (14,950/mo) burning 52.17 ms/mo (88.8% of AI_c83590 self time!).
//   - Eco_CalcOneShip (0x017d6f40) T5 path (ship_type[8]==5, 3,559 ships/mo):
//     Eco_461020 + Eco_17c2e00 = 1,081,936 heap allocs/mo + Eco_7ac050 frees/mo;
//     Eco_T5_LockXadd (0x017d7520) = ~35.6M unconditional lock xadd/mo across
//     11 worker threads (~303.7 ms/mo CPU pure contention!).
//
// Controlled by MTS_OPT_WAVE3_MASK (default OFF = 0):
//   bit 0 (0x01): 0x00c83590 AI_c83590 external AS2 temp_ship scope cache
//   bit 1 (0x02): 0x017d6f40 Eco_CalcOneShip T5 zero-alloc TLS scratch + AVX2
//                 zero-skip self-clearing lock xadd flush
//   bit 2 (0x04): 0x017d7520 Eco_T5_LockXadd skip-zero lock xadd (direct callers)
//
//   MTS_OPT_WAVE3_VERIFY = 0|1 (default 0; live bit-exact shadow verification)
//   MTS_OPT_WAVE3_TIMING = 0|1 (default 0)
// ============================================================================

inline constexpr uint32_t kBitAiC83590Scope  = 1u << 0; // 0x01
inline constexpr uint32_t kBitEcoT5Scratch   = 1u << 1; // 0x02
inline constexpr uint32_t kBitEcoT5SkipZero  = 1u << 2; // 0x04
inline constexpr uint32_t kAllMask           = 0x07u;

inline constexpr const wchar_t* kEnvMask   = L"MTS_OPT_WAVE3_MASK";
inline constexpr const wchar_t* kEnvVerify = L"MTS_OPT_WAVE3_VERIFY";
inline constexpr const wchar_t* kEnvTiming = L"MTS_OPT_WAVE3_TIMING";

// Verified Stellaris v4.6.2 (9281) RVAs
inline constexpr uint32_t kRvaAiC83590       = 0x00c83590u;
inline constexpr uint32_t kRvaEcoCalcOneShip = 0x017d6f40u;
inline constexpr uint32_t kRvaEcoT5LockXadd  = 0x017d7520u;

// Audited internal helpers & globals (called/read directly, never hooked)
inline constexpr uint32_t kRvaEcoT5Dbdaa0    = 0x00dbdaa0u;
inline constexpr uint32_t kRvaEcoT5Upkeep    = 0x017f8240u;
inline constexpr uint32_t kRvaResMgrPtr      = 0x03357ad8u;
inline constexpr uint32_t kRvaEcoDebugByte   = 0x0339b42bu;
inline constexpr uint32_t kRvaEcoBktVtbl     = 0x025344f0u;
inline constexpr uint32_t kRvaEcoAllocPtr    = 0x02adc1b0u;
inline constexpr uint32_t kRvaEcoOvlVtbl     = 0x025366a0u;
inline constexpr uint32_t kRvaCountryPoolPtr = 0x0335a1e8u;
inline constexpr uint32_t kRvaCountryNullPtr = 0x03358118u;

inline constexpr size_t   kAiCountryHandleOff = 0x3a0u;
inline constexpr size_t   kCountryHandleOff   = 0x020u;
inline constexpr size_t   kPoolSlotsPtrOff    = 0x018u;
inline constexpr size_t   kPoolCapacityOff    = 0x020u;

inline constexpr uint8_t kSigAiC83590[12] = {
    0x48,0x89,0x4c,0x24,0x08, 0x55,0x53,0x56,0x57,0x41,0x54,0x41
};
inline constexpr uint8_t kSigEcoCalcOneShip[12] = {
    0x40,0x55, 0x57, 0x41,0x54, 0x41,0x56, 0x41,0x57, 0x48,0x81,0xec
};
inline constexpr uint8_t kSigEcoT5LockXadd[12] = {
    0x40,0x55, 0x41,0x54, 0x41,0x57, 0x4c,0x63,0x59,0x14, 0x45,0x33
};

// Exact engine layout structs used by Eco_CalcOneShip / Eco_ShipUpkeepT5 / Eco_T5_LockXadd
struct EcoInt64Arr {
    int64_t*  data;
    int32_t   cap;
    int32_t   size;
    uintptr_t alloc_ptr;
};
static_assert(sizeof(EcoInt64Arr) == 0x18, "EcoInt64Arr must be 24 bytes");

struct EcoSrcBucket {
    EcoInt64Arr* self_ptr;
    EcoInt64Arr  arr;
};
static_assert(sizeof(EcoSrcBucket) == 0x20, "EcoSrcBucket must be 32 bytes");

struct EcoSrcVec {
    uintptr_t     vtbl;
    EcoSrcBucket* data;
    int32_t       cap;
    int32_t       size;
};
static_assert(sizeof(EcoSrcVec) == 0x18, "EcoSrcVec must be 24 bytes");

struct EcoSrcTable {
    EcoSrcBucket top;
    EcoSrcVec    buckets;
};
static_assert(sizeof(EcoSrcTable) == 0x38, "EcoSrcTable must be 56 bytes");

struct EcoDstBucket {
    uintptr_t vtbl;
    int64_t*  data;
    int32_t   cap;
    int32_t   size;
};
static_assert(sizeof(EcoDstBucket) == 0x18, "EcoDstBucket must be 24 bytes");

struct EcoDstTable {
    uintptr_t     vtbl;
    int64_t*      top_data;
    int32_t       top_cap;
    int32_t       top_size;
    uintptr_t     pad18;
    EcoDstBucket* buckets;
    int32_t       bkt_cap;
    int32_t       bkt_size;
};
static_assert(sizeof(EcoDstTable) == 0x30, "EcoDstTable must be 48 bytes");

struct EcoOverlapTbl {
    EcoInt64Arr* self_ptr;
    uintptr_t    pad08;
    EcoInt64Arr  arr;
    void*        vt_ptr;
    uintptr_t    vtbl;
    int64_t*     vt_data;
    int32_t      vt_size;
    int32_t      vt_cap;
};

struct StatsSnapshot {
    bool     enabled        = false;
    bool     installed      = false;
    bool     verify_enabled = false;
    bool     timing_enabled = false;
    uint32_t requested_mask = 0;
    uint32_t active_mask    = 0;
    uint32_t hooks_ok       = 0;
    uint32_t hooks_failed   = 0;

    uint64_t ai_calls          = 0;
    uint64_t ai_scopes_entered = 0;
    uint64_t ai_country_miss   = 0;

    uint64_t eco_calls         = 0;
    uint64_t eco_t5_fast       = 0;
    uint64_t eco_t5_early_out  = 0;
    uint64_t eco_t5_fallbacks  = 0;
    uint64_t eco_t5_xadd_top   = 0;
    uint64_t eco_t5_xadd_bkt   = 0;
    uint64_t eco_t5_ovl_zeroed = 0;
    uint64_t eco_t5_slots_scan = 0;

    uint64_t lock_calls        = 0;
    uint64_t lock_xadd_done    = 0;
    uint64_t lock_xadd_skip    = 0;

    uint64_t verify_checks     = 0;
    uint64_t verify_mismatches = 0;
};

OptModuleResult init_opt_wave3(const MtContext& ctx);
void            shutdown_opt_wave3(bool process_terminating);
void            append_opt_wave3_json(char* buf, size_t buf_cap, size_t* pos);
StatsSnapshot   get_stats() noexcept;
uint32_t        parse_mask_str(const wchar_t* s) noexcept;

// Hermetic unit-test harness
using AiC83590Fn       = void (__fastcall*)(void* ai_obj, void* a2, void* a3, void* a4);
using EcoCalcOneShipFn = void (__fastcall*)(void* ship, void* a2, void* ship_type, void* out_table);
using EcoT5LockXaddFn  = void (__fastcall*)(void* dst_table, const void* src_table);
using EcoDbdaa0Fn      = void (__fastcall*)(void* ship, void* overlap_tbl);
using EcoT5UpkeepFn    = void (__fastcall*)(void* ship_sub510, void* scratch_tbl, int32_t scale);

struct TestHarnessConfig {
    uint32_t         active_mask          = kAllMask;
    bool             verify_enabled       = false;
    bool             has_avx2             = true;
    int32_t          num_resources        = 0;
    uint8_t          debug_byte           = 0;
    AiC83590Fn       orig_ai_c83590       = nullptr;
    EcoCalcOneShipFn orig_eco_calc_one    = nullptr;
    EcoT5LockXaddFn  orig_eco_t5_lock     = nullptr;
    EcoDbdaa0Fn      fn_dbdaa0            = nullptr;
    EcoT5UpkeepFn    fn_t5_upkeep         = nullptr;
    void*            country_pool         = nullptr;
    void*            country_null         = nullptr;
    bool             (*enter_scope)(void* country) noexcept = nullptr;
    void             (*leave_scope)() noexcept              = nullptr;
};

void configure_test_harness(const TestHarnessConfig& cfg) noexcept;
void reset_test_harness() noexcept;
void test_ai_c83590(void* ai_obj, void* a2, void* a3, void* a4);
void test_eco_calc_one_ship(void* ship, void* a2, void* ship_type, void* out_table);
void test_eco_t5_lock_xadd(void* dst_table, const void* src_table);

} // namespace mts::wave3
