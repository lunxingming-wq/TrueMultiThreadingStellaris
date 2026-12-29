#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

namespace mts::modnode_fast {

// ============================================================================
// Wave 2 Lossless CModifier / CModifierNode Hot-Path Optimizations (v4.6.2)
// ============================================================================
// Controlled by a single bitmask env var (default OFF = 0):
//   MTS_OPT_MODNODE_FAST_MASK
//     bit 0 (0x01): 0x002d2d30 MarkDirtyChildren  - linearizable leaf fast-skip
//     bit 1 (0x02): 0x0044d940 MergeLinear_44d940 - dense cat_mask + AVX2/hash merge
//     bit 2 (0x04): 0x008883c0 AddStaticModList   - leaf skip + batched MarkDirtyChildren
//     bit 3 (0x08): 0x0097b430 AddScaledChildList - leaf skip + batched MarkDirtyChildren
//     bit 4 (0x10): 0x0059eef0 AddModScaled       - leaf skip + dense cat_mask
//     bit 5 (0x20): 0x0084e440 AddModMasked       - leaf skip + dense cat_mask + zero-mask skip
//     bit 6 (0x40): 0x004966c0 S7M2c              - leaf skip inside opt_s7m_species_ethic
//     bit 7 (0x80): 0x002ca070 S5D1               - dense cat_mask + O(N+M) TLS hash index
//
//   MTS_OPT_MODNODE_FAST_VERIFY = 0|1 (default 0)
//   MTS_OPT_MODNODE_FAST_TIMING = 0|1 (default 0)
// ============================================================================

inline constexpr uint32_t kBitMarkDirtyLeaf   = 1u << 0; // 0x01
inline constexpr uint32_t kBitMergeLinear     = 1u << 1; // 0x02
inline constexpr uint32_t kBitStaticList      = 1u << 2; // 0x04
inline constexpr uint32_t kBitScaledChildList = 1u << 3; // 0x08
inline constexpr uint32_t kBitAddModScaled    = 1u << 4; // 0x10
inline constexpr uint32_t kBitAddModMasked    = 1u << 5; // 0x20
inline constexpr uint32_t kBitS7m2cLeaf       = 1u << 6; // 0x40
inline constexpr uint32_t kBitS5d1FastLookup  = 1u << 7; // 0x80
inline constexpr uint32_t kAllMask            = 0xFFu;

inline constexpr const wchar_t* kEnvMask   = L"MTS_OPT_MODNODE_FAST_MASK";
inline constexpr const wchar_t* kEnvVerify = L"MTS_OPT_MODNODE_FAST_VERIFY";
inline constexpr const wchar_t* kEnvTiming = L"MTS_OPT_MODNODE_FAST_TIMING";

// Verified Stellaris v4.6.2 (9281) RVAs
inline constexpr uint32_t kRvaMarkDirtyChildren = 0x002d2d30u;
inline constexpr uint32_t kRvaMergeLinear44d940 = 0x0044d940u;
inline constexpr uint32_t kRvaAddStaticList     = 0x008883c0u;
inline constexpr uint32_t kRvaAddScaledList     = 0x0097b430u;
inline constexpr uint32_t kRvaAddModScaled      = 0x0059eef0u;
inline constexpr uint32_t kRvaAddModMasked      = 0x0084e440u;

// Internal read-only/routing helper RVAs
inline constexpr uint32_t kRvaModAddModifier    = 0x002ca070u;
inline constexpr uint32_t kRvaAddScaledChild    = 0x006ee240u;
inline constexpr uint32_t kRvaModReserveIds     = 0x0028d7f0u;
inline constexpr uint32_t kRvaModReserveVals    = 0x00295850u;
inline constexpr uint32_t kRvaModNodeManagerPtr = 0x03359b78u;
inline constexpr uint32_t kRvaModDefsTablePtr   = 0x02a42d50u;

inline constexpr size_t   kModMgrTrackDirtyOff  = 0x988u;
inline constexpr size_t   kModNodeModOff        = 0x50u;
inline constexpr size_t   kModNodeAcceptMaskOff = 0xfcu; // == 0x50 + 0xac
inline constexpr size_t   kModNodeFreelistOff   = 0x150u;

inline constexpr uint8_t kSigMarkDirtyChildren[16] = {
    0x85,0xd2, 0x0f,0x84,0x6b,0x03,0x00,0x00, 0x48,0x8b,0xc4, 0x48,0x89,0x58,0x08, 0x48
};
inline constexpr uint8_t kSigMergeLinear44d940[16] = {
    0x40,0x53, 0x55, 0x56, 0x41,0x55, 0x48,0x83,0xec,0x38, 0x48,0x63,0x6a,0x44, 0x49,0x8b
};
inline constexpr uint8_t kSigAddStaticList[16] = {
    0x4c,0x8b,0xdc, 0x55, 0x57, 0x41,0x56, 0x41,0x57, 0x48,0x83,0xec,0x48, 0x48,0x8b,0x79
};
inline constexpr uint8_t kSigAddScaledList[16] = {
    0x40,0x55, 0x57, 0x41,0x56, 0x41,0x57, 0x48,0x83,0xec,0x38, 0x48,0x8b,0xb9,0x50,0x02
};
inline constexpr uint8_t kSigAddModScaled[16] = {
    0x48,0x89,0x5c,0x24,0x10, 0x48,0x89,0x74,0x24,0x18, 0x57, 0x48,0x83,0xec,0x40, 0x48
};
inline constexpr uint8_t kSigAddModMasked[16] = {
    0x48,0x89,0x5c,0x24,0x10, 0x48,0x89,0x74,0x24,0x18, 0x57, 0x48,0x83,0xec,0x40, 0x48
};

struct StatsSnapshot {
    bool     enabled        = false;
    bool     installed      = false;
    uint32_t requested_mask = 0;
    uint32_t active_mask    = 0;
    bool     verify_enabled = false;
    bool     timing_enabled = false;
    uint32_t hooks_ok       = 0;
    uint32_t hooks_failed   = 0;

    uint64_t md_zero_skips  = 0;
    uint64_t md_leaf_skips  = 0;
    uint64_t md_full_runs   = 0;

    uint64_t ml_calls       = 0;
    uint64_t ml_hash_calls  = 0;
    uint64_t ml_avx2_calls  = 0;
    uint64_t ml_fallbacks   = 0;
    uint64_t ml_entries_upd = 0;
    uint64_t ml_entries_add = 0;

    uint64_t sl_calls       = 0;
    uint64_t sl_leaf_skips  = 0;
    uint64_t sl_batched_md  = 0;
    uint64_t sl_items       = 0;

    uint64_t sc_calls       = 0;
    uint64_t sc_leaf_skips  = 0;
    uint64_t sc_batched_md  = 0;
    uint64_t sc_items       = 0;

    uint64_t ms_calls       = 0;
    uint64_t ms_leaf_skips  = 0;
    uint64_t ms_noop_skips  = 0;

    uint64_t mm_calls       = 0;
    uint64_t mm_leaf_skips  = 0;
    uint64_t mm_noop_skips  = 0;

    uint64_t verify_checks     = 0;
    uint64_t verify_mismatches = 0;
};

OptModuleResult init_opt_modnode_fast(const MtContext& ctx);
void            shutdown_opt_modnode_fast(bool process_terminating);
void            append_opt_modnode_fast_json(char* buf, size_t buf_cap, size_t* pos);
StatsSnapshot   get_stats() noexcept;
uint32_t        parse_mask_str(const wchar_t* s) noexcept;

// Hermetic unit-test harness
using MarkDirtyFn      = void (__fastcall*)(void* node, uint32_t cat_mask);
using MergeLinearFn    = void (__fastcall*)(void* dst, const void* src, int64_t scale);
using AddStaticListFn  = void (__fastcall*)(const void* list, void* dst, uint32_t inc_mask);
using AddScaledListFn  = void (__fastcall*)(const void* list, void* dst, uint32_t inc_mask);
using AddModScaledFn   = void (__fastcall*)(void* dst, const void* src, int64_t scale);
using AddModMaskedFn   = void (__fastcall*)(void* dst, const void* src, int64_t scale, uint32_t inc_mask, const uint32_t* exc_mask_ptr);
using ModAddModifierFn = void (__fastcall*)(void* dst, const void* src, void* freelist, int64_t scale,
                                            uint32_t inc_mask, uint32_t exc_mask, void* const* label_override);
using AddScaledChildFn = void (__fastcall*)(void* dst_mod, const void* entry, void* freelist,
                                            int64_t parent_scale, uint32_t inc_mask);
using ModReserveFn     = void (__fastcall*)(void* arr, int32_t new_cap);

struct TestHarnessConfig {
    uint32_t         active_mask          = kAllMask;
    bool             verify_enabled       = false;
    bool             has_avx2             = true;
    void*            mod_node_mgr         = nullptr;
    void*            mod_defs_table       = nullptr;
    MarkDirtyFn      orig_mark_dirty      = nullptr;
    MergeLinearFn    orig_merge_linear    = nullptr;
    AddStaticListFn  orig_add_static_list = nullptr;
    AddScaledListFn  orig_add_scaled_list = nullptr;
    AddModScaledFn   orig_add_mod_scaled  = nullptr;
    AddModMaskedFn   orig_add_mod_masked  = nullptr;
    ModAddModifierFn fn_mod_add_mod       = nullptr;
    AddScaledChildFn fn_add_scaled_child  = nullptr;
    ModReserveFn     fn_mod_res_ids       = nullptr;
    ModReserveFn     fn_mod_res_vals      = nullptr;
};

void configure_test_harness(const TestHarnessConfig& cfg) noexcept;
void reset_test_harness() noexcept;

void test_mark_dirty(void* node, uint32_t cat_mask);
void test_merge_linear(void* dst, const void* src, int64_t scale);
void test_add_static_list(const void* list, void* dst, uint32_t inc_mask);
void test_add_scaled_list(const void* list, void* dst, uint32_t inc_mask);
void test_add_mod_scaled(void* dst, const void* src, int64_t scale);
void test_add_mod_masked(void* dst, const void* src, int64_t scale, uint32_t inc_mask, const uint32_t* exc_mask_ptr);

} // namespace mts::modnode_fast
