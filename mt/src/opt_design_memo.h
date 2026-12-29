#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

namespace mts::design_memo {

// ============================================================================
// Opt 1 Module: Ship Designer Component Weight & Gate Per-Call Memoization
//               (opt_design_memo)
// ============================================================================
// Audited against Stellaris v4.6.2 "Corona Borealis" (9281),
// ImageBase 0x140000000, TimeDateStamp 0x6b12a621, SizeOfImage 0x03a68000.
//
// Motivation (D3g MEDG v2 + Country-1217):
//   - CountryDaily7c2070 (n=239, sum=3,609.4ms, >=100ms=7): all 7 spikes of
//     103.80-157.81ms come from 0x007b73b0 -> 0x007e2f20 (82.8%, 735.76ms,
//     190 calls), generating 2,941,528 calls to 0x003d7be0 (vt[4] modifier
//     evaluator invoked inside 0x003d8eb0 <- weightAt 0x007246d0).
//   - Country-1217/A1 proved inside 0x007e37e0 (designAt):
//       * weightAt (0x007246d0): 769,307 / 799,862 hits (96.2%), 0 diffs,
//         0 ctxchange, 0 changed, 0 wrongret, saving 193.741 / 226.078ms.
//       * gateAt (0x005e3860): 356,766 / 722,114 hits (49.4%), 0 diffs when
//         keyed on all 6 args, 11,148 changes when keyed on component alone.
//
// Call graph (4.6.2 9281, zero RVA overlap with all v4.6.2/v3.14 modules and
// zero collision with month-edge 8ca7102 / load-guard 371b1c5 / auto-survey):
//   0x007e2f20 -> 0x007e1b70 -> 0x007e37e0 (designAt, 1 caller: 0x007e1c01)
//                            -> 0x007e4a90 (designAux, 3 callers: 0x007e1c31/47/5d)
//   Both reach 0x00e5d3c0 (ret 0x00e5d57f -> weightAt, ret 0x00e5d5ae -> gateAt).
//
// Safety guarantees:
//   - Strictly scoped to a SINGLE synchronous 0x007e37e0 or 0x007e4a90 call
//     on the calling thread (zero cross-call cache, zero helper threads,
//     zero gameplay rule cuts, zero RNG/order changes).
//   - weightAt fast path verifies:
//       * active ScopeFrame (depth > 0) and exact _ReturnAddress() == 0x00e5d57f
//       * game-rules debug byte [0x0339b42b] == 0
//       * constant scope pointer AND 0x88-byte scope snapshot (invalidates O(1)
//         if changed; disables caching for frame if orig mutates scope bytes)
//       * component template immutability tuple (comp, mods_ptr, base_val, mod_count)
//   - gateAt (opt-in MTS_OPT_DESIGN_MEMO_GATE=0 default) additionally requires:
//       * full 6-arg key (comp, design, country, slot_obj, slot_type, is_hidden)
//       * live FNV-1a 64-bit digest of design's installed section/extra slots
//         (matching 0x00723a90 reads at [design+0x18/+0x24/+0x30/+0x3c])
//       * bypass when comp->+0x7f0->+0x110->+0x178 != 0 (unaudited 0x00e90c50)
//   - Shadow verify (MTS_OPT_DESIGN_MEMO_VERIFY=0|1|N|all) checks return value,
//     return pointer, scope immutability, and global RNG counter [0x033660d8].
//     On any mismatch, uses orig result and disables caching for the frame.
//   - All switches default OFF:
//       MTS_OPT_DESIGN_MEMO        = 0          (master switch)
//       MTS_OPT_DESIGN_MEMO_AUX    = 1          (include 0x007e4a90 scopes when master=1)
//       MTS_OPT_DESIGN_MEMO_GATE   = 0          (opt-in 0x005e3860 memo)
//       MTS_OPT_DESIGN_MEMO_VERIFY = 0          (0|1|N|all live shadow verifier)
// ============================================================================

namespace rva {

// Exclusive .pdata-ENTRY detour targets (4 sites, 0 overlap with all modules)
inline constexpr uint32_t kDesignAt              = 0x007e37e0u; // sz=0x631, stolen 5B
inline constexpr uint32_t kDesignAux             = 0x007e4a90u; // sz=0xa9e, stolen 7B
inline constexpr uint32_t kWeightAt              = 0x007246d0u; // sz=0x1a1, stolen 5B
inline constexpr uint32_t kGateAt                = 0x005e3860u; // sz=0x09f, stolen 5B

// Exact return sites inside 0x00e5d3c0 (NEVER hooked)
inline constexpr uint32_t kRetWeightFromE5d3c0   = 0x00e5d57fu; // after call 0x007246d0 @ 0x00e5d57a
inline constexpr uint32_t kRetGateFromE5d3c0     = 0x00e5d5aeu; // after call 0x005e3860 @ 0x00e5d5a9

// Audited engine globals (read-only)
inline constexpr uint32_t kGblGlobalRngCount     = 0x033660d8u;
inline constexpr uint32_t kGblGameRulesDebugByte = 0x0339b42bu;

// Audited struct layout constants
inline constexpr size_t   kScopeSnapshotBytes    = 0x88u;  // CGameScope byte snapshot (Country-1217 audit.h)
inline constexpr size_t   kCompModsPtrOff        = 0x880u; // (0x860 + 0x20) modifier array pointer
inline constexpr size_t   kCompBaseWeightOff     = 0x870u; // (0x860 + 0x10) int64 base weight
inline constexpr size_t   kCompModCountOff       = 0x88cu; // (0x860 + 0x2c) int32 modifier count

// Gate 0x00723a90 layout constants (verified from Country-1217/723a90.txt)
inline constexpr size_t   kCompTypeInfoOff       = 0x7f0u;
inline constexpr size_t   kTypeInfoSubOff        = 0x110u;
inline constexpr size_t   kTypeSubSpecialFlagOff = 0x178u;
inline constexpr size_t   kDesignSectionsPtrOff  = 0x18u;
inline constexpr size_t   kDesignSectionsCntOff  = 0x24u;
inline constexpr size_t   kDesignExtraPtrOff     = 0x30u;
inline constexpr size_t   kDesignExtraCntOff     = 0x3cu;
inline constexpr size_t   kSectionSlotsPtrOff    = 0x50u;
inline constexpr size_t   kSectionSlotsCntOff    = 0x5cu;
inline constexpr size_t   kSlotStrideBytes       = 0x20u;
inline constexpr size_t   kSlotIdOff             = 0x08u;
inline constexpr size_t   kSlotCompOff           = 0x10u;

inline constexpr uint32_t kMaxScopeDepth         = 4u;
inline constexpr size_t   kWeightTableCap        = 4096u;
inline constexpr size_t   kGateTableCap          = 4096u;
inline constexpr uint32_t kMaxProbeSteps         = 64u;
inline constexpr int32_t  kMaxDigestSections     = 64;
inline constexpr int32_t  kMaxDigestTotalSlots   = 512;
inline constexpr int32_t  kMaxDigestExtra        = 64;

} // namespace rva

struct DesignMemoVerifyEntry {
    const char*    name;
    uint32_t       rva;
    const uint8_t* expected_bytes;
    size_t         len;
    bool           is_code_patch;
};

struct DesignMemoStatsSnapshot {
    bool     enabled                  = false;
    bool     installed                = false;
    bool     aux_enabled              = false;
    bool     gate_enabled             = false;
    bool     fast_teb_tls             = false;
    uint32_t hooks_ok                 = 0;
    uint32_t hooks_failed             = 0;

    // Outer scopes
    uint64_t design_at_calls          = 0;
    uint64_t design_aux_calls         = 0;
    uint64_t depth_overflows          = 0;

    // weightAt (0x007246d0) memo
    uint64_t weight_calls             = 0;
    uint64_t weight_hits              = 0;
    uint64_t weight_misses            = 0;
    uint64_t weight_fallbacks         = 0;
    uint64_t weight_debug_bypass      = 0;
    uint64_t weight_scope_changes     = 0;
    uint64_t weight_scope_mutated     = 0;
    uint64_t weight_table_full        = 0;
    uint64_t weight_wrong_ret         = 0;
    uint64_t design_at_weight_hits    = 0;
    uint64_t design_aux_weight_hits   = 0;

    // gateAt (0x005e3860) memo (opt-in)
    uint64_t gate_calls               = 0;
    uint64_t gate_hits                = 0;
    uint64_t gate_misses              = 0;
    uint64_t gate_fallbacks           = 0;
    uint64_t gate_table_full          = 0;

    // Live shadow verification (MTS_OPT_DESIGN_MEMO_VERIFY)
    uint64_t verify_limit             = 0;
    uint64_t weight_verify_checks     = 0;
    uint64_t weight_verify_mismatches = 0;
    uint64_t weight_verify_rng_diffs  = 0;
    uint64_t weight_verify_scope_diff = 0;
    uint64_t weight_verify_ret_diffs  = 0;
    uint64_t gate_verify_checks       = 0;
    uint64_t gate_verify_mismatches   = 0;
    uint64_t gate_verify_rng_diffs    = 0;
};

// Pure testable helpers
uint64_t parse_design_memo_verify_limit(const wchar_t* value) noexcept;
bool     compute_design_slot_digest(uintptr_t design, uint64_t* out_digest) noexcept;

// Optional hermetic mock environment for standalone unit tests (never used in production)
struct DesignMemoTestMockEnv {
    void*           orig_design_at    = nullptr;
    void*           orig_design_aux   = nullptr;
    void*           orig_weight_at    = nullptr;
    void*           orig_gate_at      = nullptr;
    const uint32_t* p_global_rng      = nullptr;
    const uint8_t*  p_debug_byte      = nullptr;
    uintptr_t       mock_ret_weight   = 0; // If non-zero, bypass exact _ReturnAddress() check when matching
    uintptr_t       mock_ret_gate     = 0;
    bool            skip_ret_check    = false;
    bool            aux_enabled       = true;
    bool            gate_enabled      = false;
    uint64_t        verify_limit      = 0;
};

// Direct detour entry points exposed for hermetic unit tests
uint64_t __fastcall hk_design_at(void* country, void* section, void* unused_r8, void* slot_ctx, uint32_t role_flag);
uint64_t __fastcall hk_design_aux(void* country, void* section, uint8_t mode_r8b, uint32_t role_flag, void* slot_ctx);
int64_t* __fastcall hk_weight_at(uintptr_t comp, int64_t* out_w, uintptr_t scope);
uint8_t  __fastcall hk_gate_at(uintptr_t comp, uintptr_t design, uintptr_t country, uintptr_t slot_obj, uint32_t slot_type, uint8_t is_hidden);

void configure_design_memo_test_mock_env(const DesignMemoTestMockEnv* env) noexcept;
void reset_design_memo_stats() noexcept;

size_t                  get_design_memo_verify_table(const DesignMemoVerifyEntry** out_entries) noexcept;
DesignMemoStatsSnapshot get_design_memo_stats() noexcept;
size_t                  format_design_memo_shutdown_summary(char* buf, size_t buf_cap, const DesignMemoStatsSnapshot& s) noexcept;

OptModuleResult init_opt_design_memo(const MtContext& ctx);
void            shutdown_opt_design_memo(bool process_terminating);
void            append_opt_design_memo_json(char* buf, size_t buf_cap, size_t* pos);

} // namespace mts::design_memo
