#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

namespace mts::modnode_lazy {

// ============================================================================
// Lossless Demand-Driven Lazy UI Tooltip Provenance (m_Children) for the
// Top 6 Non-CPopGroup CModifierNode Owner Classes in Stellaris v4.6.2 (9281)
// ============================================================================
// Motivation (R1 100% vt[2] coverage probe in lab-1224):
//   Across 15 game-months, CModifierNodeManager::Update (0x0033d380) burns
//   6.36s wall / ~42.5s worker CPU. Stage 8A (S8A1) only elided m_Children on
//   CPopGroup (0x00740700 = 0.17s CPU, 0.4%). These 6 owner classes account
//   for 41.90s CPU (98.5% — 250x larger target):
//     bit 0 (0x01): t24 (0x00d96a30) — 15.13s CPU (35.4%)
//     bit 1 (0x02): G5  (0x00f2d0d0) — 11.83s CPU (27.6%)
//     bit 2 (0x04): G3  (0x00dd28c0) —  8.12s CPU (19.3%)
//     bit 3 (0x08): G2  (0x008f4a90) —  2.86s CPU ( 6.6%)
//     bit 4 (0x10): t30 (0x008c3ba0) —  2.55s CPU ( 6.0%)
//     bit 5 (0x20): t21 (0x00ea78f0) —  1.41s CPU ( 3.4%)
//
// Safety Invariants (mirrors S8A1, zero conflicts with month_edge_diag vt2):
//   1. [mod + 0xa8] == 1 at rest (restored before every rebuild returns).
//   2. All-or-nothing gating: elision only activates when S8A2..S8A8 (all 7
//      audited CModifier::m_Children UI tooltip readers) AND S5D1 (0x002ca070)
//      are active.
//   3. CEntityPool + handle generation + mod_addr verification before ever
//      touching any owner object field or SRWLOCK (zero UAF / invalid deref).
//   4. S5D1 safe source cloning: if any elided node is passed as `src` to
//      CModifier::AddModifier while `dst->m_nTrackDepth > 0`, materializes
//      `src` and holds `src->srw` shared around `svt[10]` Clone.
//   5. Default OFF (`MTS_OPT_MODNODE_LAZY_MASK=0`).
// ============================================================================

inline constexpr size_t   kNumClasses           = 6u;
inline constexpr uint32_t kAllClassMask         = (1u << kNumClasses) - 1u;

// Env keys (all default OFF)
inline constexpr const wchar_t* kEnvMask        = L"MTS_OPT_MODNODE_LAZY_MASK";
inline constexpr const wchar_t* kEnvVerify      = L"MTS_OPT_MODNODE_LAZY_VERIFY";
inline constexpr const wchar_t* kEnvTiming      = L"MTS_OPT_MODNODE_LAZY_TIMING";

// Audited Stellaris v4.6.2 CModifierNode / CModifier / CEntityPool offsets
inline constexpr size_t   kModNodeModOff        = 0x50u;
inline constexpr size_t   kModNodeDirtyOff      = 0x108u;
inline constexpr size_t   kModNodeSrwLockOff    = 0x110u;
inline constexpr size_t   kModNodeFreelistOff   = 0x150u;

inline constexpr size_t   kModIdsDataOff        = 0x10u;
inline constexpr size_t   kModIdsCapOff         = 0x18u;
inline constexpr size_t   kModIdsSizeOff        = 0x1cu;
inline constexpr size_t   kModValsDataOff       = 0x38u;
inline constexpr size_t   kModValsCapOff        = 0x40u;
inline constexpr size_t   kModValsSizeOff       = 0x44u;
inline constexpr size_t   kModChildrenSizeOff   = 0x9cu;
inline constexpr size_t   kModTrackDepthOff     = 0xa8u;
inline constexpr size_t   kModClearVfnIndex     = 13u;

inline constexpr uint32_t kModNodeManagerPtrRva = 0x03359b78u;
inline constexpr size_t   kModMgrTrackDirtyOff  = 0x988u;

inline constexpr size_t   kPoolSlotsPtrOff      = 0x18u;
inline constexpr size_t   kPoolCapacityOff      = 0x20u;
inline constexpr size_t   kPoolMaxIdOff         = 0x24u;

struct ClassSpec {
    const char* name;
    uint32_t    fn_rva;
    uint32_t    pool_rva;
    uint32_t    null_rva;
    size_t      handle_off;
    size_t      node_off;
    size_t      mod_off;
    uint8_t     expected_sig[16];
};

inline constexpr ClassSpec kClassSpecs[kNumClasses] = {
    {
        "t24", 0x00d96a30u, 0x03357ba0u, 0x03358130u, 0x30u, 0x10a8u, 0x10f8u,
        { 0x48,0x89,0x5c,0x24,0x10, 0x48,0x89,0x4c,0x24,0x08, 0x55,0x56,0x57,0x41,0x54,0x41 }
    },
    {
        "G5",  0x00f2d0d0u, 0x0335a360u, 0x03357ec0u, 0x18u, 0x07d0u, 0x0820u,
        { 0x48,0x89,0x5c,0x24,0x10, 0x48,0x89,0x74,0x24,0x18, 0x48,0x89,0x7c,0x24,0x20,0x48 }
    },
    {
        "G3",  0x00dd28c0u, 0x0335a1c8u, 0x033587a8u, 0x18u, 0x0b38u, 0x0b88u,
        { 0x48,0x89,0x5c,0x24,0x08, 0x55,0x56,0x57,0x41,0x54, 0x41,0x55,0x41,0x56,0x41,0x57 }
    },
    {
        "G2",  0x008f4a90u, 0x0335a1d8u, 0x03358ba0u, 0x10u, 0x0330u, 0x0380u,
        { 0x48,0x89,0x5c,0x24,0x10, 0x48,0x89,0x4c,0x24,0x08, 0x55,0x56,0x57,0x41,0x54,0x41 }
    },
    {
        "t30", 0x008c3ba0u, 0x0335a1f8u, 0x03358fd8u, 0x08u, 0x0a00u, 0x0a50u,
        { 0x48,0x89,0x54,0x24,0x10, 0x48,0x89,0x4c,0x24,0x08, 0x55,0x53,0x56,0x57,0x41,0x54 }
    },
    {
        "t21", 0x00ea78f0u, 0x0335a1f0u, 0x03358f30u, 0x08u, 0x0200u, 0x0250u,
        { 0x48,0x89,0x5c,0x24,0x08, 0x48,0x89,0x74,0x24,0x10, 0x57,0x48,0x83,0xec,0x70,0x48 }
    },
};

struct ClassStatsSnapshot {
    uint64_t calls                 = 0;
    uint64_t elided                = 0;
    uint64_t in_materialize        = 0;
    uint64_t passthrough           = 0;
    uint64_t children_pre_cleared  = 0;
    uint64_t tooltip_mat           = 0;
    uint64_t tooltip_already       = 0;
    uint64_t src_mat               = 0;
    uint64_t src_mat_in_s5d1       = 0;
    uint64_t src_shared_clones     = 0;
    uint64_t sim_restored          = 0;
    uint64_t verify_checks         = 0;
    uint64_t verify_mismatches     = 0;
    uint64_t rebuild_qpc           = 0;
};

struct StatsSnapshot {
    bool               enabled        = false;
    bool               installed      = false;
    uint32_t           active_mask    = 0;
    uint32_t           requested_mask = 0;
    bool               verify_enabled = false;
    bool               timing_enabled = false;
    uint32_t           hooks_ok       = 0;
    uint32_t           hooks_failed   = 0;
    uint64_t           map_overflow   = 0;
    uint64_t           qpc_freq       = 0;
    ClassStatsSnapshot cls[kNumClasses]{};
};

// Lifecycle & telemetry
OptModuleResult init_opt_modnode_lazy(const MtContext& ctx);
void            shutdown_opt_modnode_lazy(bool process_terminating);
void            append_opt_modnode_lazy_json(char* buf, size_t buf_cap, size_t* pos);
StatsSnapshot   get_stats() noexcept;
uint32_t        parse_mask_str(const wchar_t* s) noexcept;

// Hermetic unit-test harness
using RebuildFn = void (__fastcall*)(void* owner, void* node);
using ClearFn   = void (__fastcall*)(void* mod, void* freelist);

struct TestHarnessConfig {
    uint32_t  active_mask            = kAllClassMask;
    bool      verify_enabled         = false;
    bool      timing_enabled         = false;
    DWORD     main_thread_id         = 0;
    void*     mod_node_mgr           = nullptr;
    void*     pools[kNumClasses]{};
    void*     null_sentinels[kNumClasses]{};
    RebuildFn orig_rebuild[kNumClasses]{};
    ClearFn   fn_clear_mod           = nullptr;
};

bool configure_test_harness(const TestHarnessConfig& cfg) noexcept;
void reset_test_harness() noexcept;
bool is_elided_for_test(uint32_t cls_idx, uint32_t handle) noexcept;
void test_ensure_tooltip(const void* mod) noexcept;
void* test_clone_src_safe(const void* src_mod, void* freelist, void* (__fastcall* clone_fn)(const void*, void*)) noexcept;
void __fastcall test_invoke_detour(uint32_t cls_idx, void* owner, void* node);

} // namespace mts::modnode_lazy
