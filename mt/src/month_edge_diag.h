#pragma once

#include "config.h"
#include "hook.h"
#include "mt_module.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <windows.h>

namespace mts {

// ============================================================================
// Track 2 Diagnostic Module: Month-Edge Stalls & Repeated ModNode Updates
// ============================================================================
// Default OFF (MTS_MONTH_EDGE_DIAG=0): zero memory allocated, zero extra hooks,
// zero file I/O, zero thread enumeration/suspension.
//
// Targets verified against Stellaris Corona Borealis v4.6.2 (9281)
// (all 5 outer 12-byte prologue signatures reused verbatim from dllmain.cpp;
// zero RVA overlaps with all 4.6.2 optimization modules and all v3.14 modules):
//   - 0x002fe420 MonthlyUpdate                (dllmain.cpp:34, stolen 6B)
//   - 0x017d78a0 CEconomicUnitManager::Update (dllmain.cpp:40, stolen 5B)
//   - 0x007c6230 CCountry::MonthlyUpdate      (dllmain.cpp:43, stolen 5B)
//   - 0x00544ff0 COnAction::Fire              (dllmain.cpp:49, stolen 6B, before RIP-rel @ +10)
//   - 0x007c2070 CountryDaily_7c2070          (dllmain.cpp:48, mislabeled "CloakDetect", stolen 5B)
//
// Already-hooked sites tapped via optional atomic callbacks in mt_module.h/hook.cpp
// (zero double-hooking, zero standalone test link coupling):
//   - 0x0033d380 CModifierNodeManager::Update          (opt_s5_daily.cpp S5C1)
//   - 0x003445b0 CModifierNodeManager::CollectDirty    (opt_s4_daily.cpp S4D2)
//   - 0x00ba0990 CDelayedEvents::DailyUpdate           (opt_s5_daily.cpp S5A1)
//   - 0x00740700 CPopGroup::RebuildModifierNode        (opt_s8a_popmod_lazy.cpp S8A1)
//
// Note: Phase 2b (MEDG v2, gated by MTS_MONTH_EDGE_DIAG_NODE=1, default OFF)
// adds verified 4.6.2 (9281) diagnostics from load-guard #35/#42:
//   - A1: Tap already-hooked S5D6 (0x002d4040) for first MarkDirty per flush epoch
//         and first direct root (caller != 0x002d2e97), recording mgr[0x941] state
//   - A2: Detour 0x002d26e0 CModifierNode::EnsureUpdated (SIG12 verified, stolen 5B)
//         only while g_mts_me_active_modnode_seq != 0, counting unchanged m_Ids/m_Vals
//   - A3: Time 0x007b73b0 (6B), 0x007e2f20 (5B), 0x0071d9e0 (5B) + count-only 0x003d7be0 (5B)
//         with cumulative SubStageSummary emitted on CountryDaily7c2070 exit.

namespace month_edge_rva {

inline constexpr uint32_t kMonthlyUpdate           = 0x002fe420u;
inline constexpr uint32_t kEcoUnitMgrUpdate        = 0x017d78a0u;
inline constexpr uint32_t kCountryMonthlyUpdate    = 0x007c6230u;
inline constexpr uint32_t kOnActionFire            = 0x00544ff0u;
inline constexpr uint32_t kCountryDaily7c2070      = 0x007c2070u;

// Phase 2b (MEDG v2) verified 4.6.2 (9281) targets (load-guard #35/#42)
inline constexpr uint32_t kNodeEnsureUpdated       = 0x002d26e0u;
inline constexpr uint32_t kInner7b73b0             = 0x007b73b0u;
inline constexpr uint32_t kInner7e2f20             = 0x007e2f20u;
inline constexpr uint32_t kInner71d9e0             = 0x0071d9e0u;
inline constexpr uint32_t kCount3d7be0             = 0x003d7be0u;
inline constexpr uint32_t kVt2_t_08                = 0x006ec190u; // owner vt[2] thunk (idOff=0x08, 24 owner vtables, 27B, stolen 7B)
inline constexpr uint32_t kVt2_t31_t23             = 0x00752580u; // owner_t31_02591490 & owner_t23_02581f10 vt[2] thunk (27B, stolen 7B)
inline constexpr uint32_t kVt2_t_20                = 0x00855170u; // owner vt[2] thunk (idOff=0x20, 3 owner vtables, 27B, stolen 7B)
inline constexpr uint32_t kVt2_t_30                = 0x00db21f0u; // owner vt[2] thunk (idOff=0x30, 1 owner vtable, 27B, stolen 7B)
inline constexpr uint32_t kVt2_t32                 = 0x00de7e40u; // owner_t32_025c50a0 vt[2] thunk (27B, stolen 7B)
inline constexpr uint32_t kMarkDirtyChildrenRetRva = 0x002d2e97u; // return site inside 0x002d2d30 calling 0x002d4040

// Verified offsets inside CModifierNodeManager (from opt_s7_popmod.h / phase2b_disasm.txt)
inline constexpr size_t   kModMgrDirtyFlagOff      = 0x941u;
inline constexpr size_t   kModMgrTrackDirtyOff     = 0x988u;
inline constexpr size_t   kModMgrFlushGuardOff     = 0x989u;

// Verified offsets inside CModifierNode & embedded CModifier (from 0x002d26e0 / opt_s8a_popmod_lazy.h)
inline constexpr size_t   kNodeIdOff               = 0x08u;
inline constexpr size_t   kNodeOwnerOff            = 0x48u;
inline constexpr size_t   kNodeDelegateFnOff       = 0x10u; // [owner+0x10] = real C++ member fn ptr (phase2c_disasm.txt)
inline constexpr size_t   kNodeModOff              = 0x50u;
inline constexpr size_t   kNodeDirtyOff            = 0x108u;
inline constexpr size_t   kNodeSrwLockOff          = 0x110u;
inline constexpr size_t   kModIdsDataOff           = 0x10u;
inline constexpr size_t   kModIdsSizeOff           = 0x1cu;
inline constexpr size_t   kModValsDataOff          = 0x38u;
inline constexpr size_t   kModValsSizeOff          = 0x44u;
inline constexpr size_t   kModValStride            = 16u;
inline constexpr int32_t  kMaxPayloadElems         = 65536;

} // namespace month_edge_rva

inline constexpr uint32_t kMeMagic              = 0x4744454Du; // "MEDG" little-endian
inline constexpr uint32_t kMeSchemaVersion      = 2u;
inline constexpr size_t   kMeDefaultRingCap     = 262144u;     // 262144 * 64B = 16 MiB (lazy alloc only when enabled)
inline constexpr size_t   kMeMaxThreads         = 64u;
inline constexpr size_t   kMeMaxShadowDepth     = 64u;
inline constexpr size_t   kMeBaseOuterHookCount = 5u;
inline constexpr size_t   kMeOuterHookCount     = 8u;          // 0..4 base outers + 5..7 CountryDaily7c2070 inner timers
inline constexpr size_t   kMeNodeClassBuckets   = 16u;         // 0..14 exact (owner_vt, delegate_fn/node_vt), 15 = overflow
inline constexpr size_t   kMeVt2ClassBuckets    = 48u;         // 0..46 exact (owner_vt, delegate_fn), 47 = overflow (covers all 34 vtables)
inline constexpr size_t   kMeSubStageCount      = 4u;          // 0=7b73b0, 1=7e2f20, 2=71d9e0, 3=3d7be0 (counter-only)
inline constexpr size_t   kMePrevHashSlots      = 65536u;      // direct-mapped diagnostic prev-flush hash table (power of 2)

inline constexpr uint32_t kMeHdrFlagOuterHooks     = 1u << 0;
inline constexpr uint32_t kMeHdrFlagNodeDiag       = 1u << 1;
inline constexpr uint32_t kMeHdrFlagEnsureHooked   = 1u << 2;
inline constexpr uint32_t kMeHdrFlagInner7cHooked  = 1u << 3;
inline constexpr uint32_t kMeHdrFlagVt2Hooked      = 1u << 4;

inline constexpr uint32_t kMeMarkFlagFirstS5D6     = 1u << 0;
inline constexpr uint32_t kMeMarkFlagDirectRoot    = 1u << 1;
inline constexpr uint32_t kMeMarkFlag941AlreadySet = 1u << 2;

enum class MeRecordKind : uint16_t {
    ModNodeUpdate    = 1,
    CollectDirty     = 2,
    OuterStage       = 3,
    DelayedEvents    = 4,
    PopModSummary    = 5,
    MarkDirtyRoot    = 6, // MEDG v2: A1 first S5D6 / direct root per flush epoch
    NodeClassSummary = 7, // MEDG v2: A2 per-(tid, owner_vt, node_vt) EnsureUpdated summary per flush
    SubStageSummary  = 8, // MEDG v2: A3 cumulative sub-stage delta per CountryDaily7c2070 >= min_us
    Vt2ClassSummary  = 9, // MEDG v2.1: A2 per-(tid, owner_vt, delegate_fn) owner->vt[2] summary per flush
    HistorySet       = 10, // local companion of 9, identical group fields
    HistoryOverlap   = 11, // local companion of 9, baseline reasons and overlap
    HistoryLineage   = 12  // local companion of 9, aggregate reference alignment
};

enum class MeStageId : uint16_t {
    None                 = 0,
    MonthlyUpdate        = 1,
    EcoUnitUpdate        = 2,
    CountryMonthlyUpdate = 3,
    OnActionFire         = 4,
    CountryDaily7c2070   = 5,
    DelayedEvents        = 6,
    ModNodeUpdate        = 7,
    Inner7b73b0          = 8,
    Inner7e2f20          = 9,
    Inner71d9e0          = 10
};

inline constexpr uint32_t kMeStageMaskMonthly        = 1u << 0;
inline constexpr uint32_t kMeStageMaskEcoUnit        = 1u << 1;
inline constexpr uint32_t kMeStageMaskCountryMonthly = 1u << 2;
inline constexpr uint32_t kMeStageMaskOnActionFire   = 1u << 3;
inline constexpr uint32_t kMeStageMaskCountry7c2070  = 1u << 4;
inline constexpr uint32_t kMeStageMaskDelayedEvents  = 1u << 5;
inline constexpr uint32_t kMeStageMaskModNode        = 1u << 6;
inline constexpr uint32_t kMeStageMaskInner7b73b0    = 1u << 7;
inline constexpr uint32_t kMeStageMaskInner7e2f20    = 1u << 8;
inline constexpr uint32_t kMeStageMaskInner71d9e0    = 1u << 9;

// Packed metadata bits for ModNodeUpdate records (record.meta):
//   bits  0..15: enclosing_stage_mask
//   bit      16: mgr[0x988] before (track_dirty_on_add)
//   bit      17: mgr[0x988] after
//   bit      18: mgr[0x989] before (flush_guard)
//   bit      19: mgr[0x989] after
//   bits 20..27: reentry depth (1 = outermost)
inline constexpr uint32_t me_pack_modnode_meta(
    uint32_t stage_mask,
    uint8_t  flag988_before,
    uint8_t  flag988_after,
    uint8_t  flag989_before,
    uint8_t  flag989_after,
    uint32_t depth) noexcept
{
    return (stage_mask & 0xFFFFu) |
           ((flag988_before ? 1u : 0u) << 16) |
           ((flag988_after  ? 1u : 0u) << 17) |
           ((flag989_before ? 1u : 0u) << 18) |
           ((flag989_after  ? 1u : 0u) << 19) |
           ((depth & 0xFFu) << 20);
}

struct alignas(64) MonthEdgeFileHeader {
    uint32_t magic;            // 0x00: "MEDG" (0x4744454D)
    uint32_t version;          // 0x04: kMeSchemaVersion
    uint32_t record_size;      // 0x08: sizeof(MonthEdgeRecord) == 64
    uint32_t flags;            // 0x0C: bit0=hooks_outer_installed
    uint64_t qpc_freq;         // 0x10: QueryPerformanceFrequency
    uint64_t record_count;     // 0x18: number of committed records written
    uint64_t dropped_count;    // 0x20: number of dropped records (ring full)
    uint64_t empty_tls_skips;  // 0x28: CollectDirty empty TLS skips observed
    uint64_t empty_main_skips; // 0x30: CollectDirty empty main skips observed
    uint32_t exe_size_of_image;// 0x38: PE SizeOfImage for RVA verification
    uint32_t min_us;           // 0x3C: configured MTS_MONTH_EDGE_DIAG_MIN_US
};
static_assert(sizeof(MonthEdgeFileHeader) == 64, "MonthEdgeFileHeader must be 64 bytes");

struct alignas(64) MonthEdgeRecord {
    uint64_t begin_qpc; // 0x00
    uint64_t end_qpc;   // 0x08
    uint64_t aux0;      // 0x10: CollectDirty=key_xor64 | ModNode=pop_calls|(pop_elided<<32) | Outer/Delayed=nested_mod_qpc | PopMod=pop_qpc
    uint64_t aux1;      // 0x18: CollectDirty=key_sum64 | ModNode=total_pop_qpc | Outer/Delayed=nested_pop_calls | PopMod=0
    uint32_t tid;       // 0x20
    uint32_t seq;       // 0x24: monotonic ModNodeUpdate sequence tying CollectDirty & PopModSummary
    uint32_t rva;       // 0x28: caller_rva (exe-relative, 0 if external) or CollectDirty first_node_vtable_rva
    uint32_t meta;      // 0x2C: ModNode packed meta | CollectDirty type_idx | Outer stage_mask
    uint32_t count_a;   // 0x30: ModNode epoch_before | CollectDirty extracted | Outer nested_mod_calls | PopMod calls
    uint32_t count_b;   // 0x34: ModNode epoch_after  | CollectDirty collected | Outer nested_del_calls | PopMod elided
    uint16_t kind;      // 0x38: MeRecordKind
    uint16_t stage_id;  // 0x3A: MeStageId
    uint32_t reserved;  // 0x3C: ModNode total_collected | Outer depth | CollectDirty flags
};
static_assert(sizeof(MonthEdgeRecord) == 64, "MonthEdgeRecord must be 64 bytes");

// ============================================================================
// Pure Core: SplitMix64 Order-Independent Key-Set Fingerprint
// ============================================================================
inline uint64_t me_mix_u32(uint32_t x) noexcept {
    uint64_t z = static_cast<uint64_t>(x) + 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

struct MeKeyFingerprint {
    uint64_t xor64 = 0;
    uint64_t sum64 = 0;
};

struct MeModPayloadHash {
    uint64_t h0        = 0;
    uint64_t h1        = 0;
    int32_t  ids_size  = 0;
    int32_t  vals_size = 0;
    bool     valid     = false;
};

// Pure diagnostic content hash over CModifier m_Ids (int32[]) + m_Vals (ModVal16[]).
// Note: used strictly for MEDG v2 A2 ceiling measurement (never for skipping work).
inline MeModPayloadHash me_hash_modifier_payload(const void* mod_ptr) noexcept {
    MeModPayloadHash out{};
    if (!mod_ptr) return out;
    const auto* mod = static_cast<const uint8_t*>(mod_ptr);
    const int32_t n_ids  = *reinterpret_cast<const int32_t*>(mod + month_edge_rva::kModIdsSizeOff);
    const int32_t n_vals = *reinterpret_cast<const int32_t*>(mod + month_edge_rva::kModValsSizeOff);
    if (n_ids < 0 || n_ids > month_edge_rva::kMaxPayloadElems ||
        n_vals < 0 || n_vals > month_edge_rva::kMaxPayloadElems)
    {
        return out;
    }
    const auto* ids_ptr = *reinterpret_cast<const uint8_t* const*>(mod + month_edge_rva::kModIdsDataOff);
    const auto* vals_ptr = *reinterpret_cast<const uint8_t* const*>(mod + month_edge_rva::kModValsDataOff);
    if ((n_ids > 0 && !ids_ptr) || (n_vals > 0 && !vals_ptr)) {
        return out;
    }

    uint64_t h0 = 0xcbf29ce484222325ULL;
    uint64_t h1 = 0x9e3779b97f4a7c15ULL;
    auto mix_u64 = [&h0, &h1](uint64_t v) noexcept {
        h0 ^= v;
        h0 *= 0x100000001b3ULL;
        uint64_t z = v + h1 + 0x9e3779b97f4a7c15ULL;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        h1 = z ^ (z >> 31);
    };

    mix_u64(static_cast<uint64_t>(static_cast<uint32_t>(n_ids)) |
            (static_cast<uint64_t>(static_cast<uint32_t>(n_vals)) << 32));

    if (n_ids > 0) {
        const auto* p = reinterpret_cast<const uint32_t*>(ids_ptr);
        for (int32_t i = 0; i < n_ids; ++i) {
            mix_u64(static_cast<uint64_t>(p[i]));
        }
    }
    if (n_vals > 0) {
        const auto* p = reinterpret_cast<const uint64_t*>(vals_ptr);
        const size_t n_q = static_cast<size_t>(n_vals) * (month_edge_rva::kModValStride / sizeof(uint64_t));
        for (size_t i = 0; i < n_q; ++i) {
            mix_u64(p[i]);
        }
    }

    out.h0        = h0;
    out.h1        = h1;
    out.ids_size  = n_ids;
    out.vals_size = n_vals;
    out.valid     = true;
    return out;
}

inline bool me_payload_equal(const MeModPayloadHash& a, const MeModPayloadHash& b) noexcept {
    return a.valid && b.valid &&
           a.ids_size == b.ids_size &&
           a.vals_size == b.vals_size &&
           a.h0 == b.h0 &&
           a.h1 == b.h1;
}

inline void me_fp_add(MeKeyFingerprint& fp, uint32_t key) noexcept {
    const uint64_t h = me_mix_u32(key);
    fp.xor64 ^= h;
    fp.sum64 += h;
}

inline MeKeyFingerprint me_hash_keys_unordered(const uint32_t* keys, size_t count) noexcept {
    MeKeyFingerprint fp{};
    if (!keys) return fp;
    for (size_t i = 0; i < count; ++i) {
        me_fp_add(fp, keys[i]);
    }
    return fp;
}

// ============================================================================
// Lock-Free Bounded MPSC Buffer (non-wrapping, zero torn reads, zero locks)
// ============================================================================
class MonthEdgeRing {
public:
    MonthEdgeRing() = default;
    ~MonthEdgeRing() { release(); }

    MonthEdgeRing(const MonthEdgeRing&) = delete;
    MonthEdgeRing& operator=(const MonthEdgeRing&) = delete;

    bool init(size_t capacity) noexcept {
        release();
        if (capacity == 0) return false;
        HANDLE heap = GetProcessHeap();
        auto* rec = static_cast<MonthEdgeRecord*>(
            HeapAlloc(heap, 0, sizeof(MonthEdgeRecord) * capacity));
        auto* ready = static_cast<std::atomic<uint8_t>*>(
            HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(std::atomic<uint8_t>) * capacity));
        if (!rec || !ready) {
            if (rec) HeapFree(heap, 0, rec);
            if (ready) HeapFree(heap, 0, ready);
            return false;
        }
        records_  = rec;
        ready_    = ready;
        capacity_ = capacity;
        cursor_.store(0, std::memory_order_relaxed);
        dropped_.store(0, std::memory_order_relaxed);
        return true;
    }

    void release() noexcept {
        HANDLE heap = GetProcessHeap();
        if (records_) {
            HeapFree(heap, 0, records_);
            records_ = nullptr;
        }
        if (ready_) {
            HeapFree(heap, 0, ready_);
            ready_ = nullptr;
        }
        capacity_ = 0;
        cursor_.store(0, std::memory_order_relaxed);
        dropped_.store(0, std::memory_order_relaxed);
    }

    void reset() noexcept {
        if (!ready_ || capacity_ == 0) return;
        std::memset(ready_, 0, sizeof(std::atomic<uint8_t>) * capacity_);
        cursor_.store(0, std::memory_order_release);
        dropped_.store(0, std::memory_order_release);
    }

    bool push(const MonthEdgeRecord& rec) noexcept {
        if (!records_ || !ready_) return false;
        const size_t idx = cursor_.fetch_add(1u, std::memory_order_relaxed);
        if (idx >= capacity_) {
            dropped_.fetch_add(1u, std::memory_order_relaxed);
            return false;
        }
        records_[idx] = rec;
        ready_[idx].store(1u, std::memory_order_release);
        return true;
    }

    size_t capacity() const noexcept { return capacity_; }

    size_t claimed_count() const noexcept {
        const size_t c = cursor_.load(std::memory_order_acquire);
        return (c < capacity_) ? c : capacity_;
    }

    uint64_t dropped_count() const noexcept {
        return dropped_.load(std::memory_order_relaxed);
    }

    // Read only committed records up to claimed_count(). Stops at first uncommitted
    // slot unless `skip_uncommitted` is true (useful for safe concurrent snapshots).
    size_t copy_committed(MonthEdgeRecord* out, size_t max_out, bool skip_uncommitted = false) const noexcept {
        if (!records_ || !ready_ || !out || max_out == 0) return 0;
        const size_t lim = claimed_count();
        size_t written = 0;
        for (size_t i = 0; i < lim && written < max_out; ++i) {
            if (ready_[i].load(std::memory_order_acquire) == 0u) {
                if (skip_uncommitted) continue;
                break;
            }
            out[written++] = records_[i];
        }
        return written;
    }

    bool write_binary_file(const wchar_t* path, MonthEdgeFileHeader hdr) const noexcept {
        if (!path || path[0] == L'\0' || !records_ || !ready_) return false;
        HANDLE h = CreateFileW(
            path,
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        const size_t lim = claimed_count();
        size_t committed = 0;
        for (size_t i = 0; i < lim; ++i) {
            if (ready_[i].load(std::memory_order_acquire) == 0u) continue;
            ++committed;
        }
        hdr.magic         = kMeMagic;
        hdr.version       = kMeSchemaVersion;
        hdr.record_size   = static_cast<uint32_t>(sizeof(MonthEdgeRecord));
        hdr.record_count  = static_cast<uint64_t>(committed);
        hdr.dropped_count = dropped_count();

        auto write_all = [h](const void* data, size_t bytes) noexcept -> bool {
            const auto* p = static_cast<const uint8_t*>(data);
            size_t left = bytes;
            while (left > 0) {
                const DWORD chunk = (left > (64u * 1024u * 1024u)) ? (64u * 1024u * 1024u) : static_cast<DWORD>(left);
                DWORD w = 0;
                if (!WriteFile(h, p, chunk, &w, nullptr) || w != chunk) return false;
                p += w;
                left -= w;
            }
            return true;
        };

        bool ok = write_all(&hdr, sizeof(hdr));
        if (ok && committed == lim) {
            ok = write_all(records_, lim * sizeof(MonthEdgeRecord));
        } else if (ok) {
            for (size_t i = 0; i < lim && ok; ++i) {
                if (ready_[i].load(std::memory_order_acquire) != 0u) {
                    ok = write_all(&records_[i], sizeof(MonthEdgeRecord));
                }
            }
        }
        CloseHandle(h);
        return ok;
    }

private:
    MonthEdgeRecord*       records_  = nullptr;
    std::atomic<uint8_t>*  ready_    = nullptr;
    size_t                 capacity_ = 0;
    std::atomic<size_t>    cursor_{0};
    std::atomic<uint64_t>  dropped_{0};
};

// ============================================================================
// Outer Hook Spec & Stats Snapshot
// ============================================================================
struct MeOuterHookSpec {
    const char* name;
    uint32_t    rva;
    MeStageId   stage_id;
    uint8_t     expected_sig[12];
};

// All 5 base outer signatures copied verbatim from mt/src/dllmain.cpp;
// 3 CountryDaily7c2070 inner signatures verified verbatim from load-guard #35 (4.6.2 9281).
inline constexpr MeOuterHookSpec kMeOuterHookSpecs[kMeOuterHookCount] = {
    { "ME_MonthlyUpdate",        month_edge_rva::kMonthlyUpdate,        MeStageId::MonthlyUpdate,        {0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57} },
    { "ME_EcoUnitMgrUpdate",     month_edge_rva::kEcoUnitMgrUpdate,     MeStageId::EcoUnitUpdate,        {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,0x89} },
    { "ME_CountryMonthlyUpdate", month_edge_rva::kCountryMonthlyUpdate, MeStageId::CountryMonthlyUpdate, {0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41} },
    { "ME_OnActionFire",         month_edge_rva::kOnActionFire,         MeStageId::OnActionFire,         {0x40,0x55,0x41,0x54,0x41,0x56,0x48,0x83,0xec,0x40,0x80,0x3d} },
    { "ME_CountryDaily7c2070",   month_edge_rva::kCountryDaily7c2070,   MeStageId::CountryDaily7c2070,   {0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x55,0x56} },
    { "ME_Inner7b73b0",          month_edge_rva::kInner7b73b0,          MeStageId::Inner7b73b0,          {0x40,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x81,0x28,0x2f,0x00} },
    { "ME_Inner7e2f20",          month_edge_rva::kInner7e2f20,          MeStageId::Inner7e2f20,          {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x20,0x44,0x88} },
    { "ME_Inner71d9e0",          month_edge_rva::kInner71d9e0,          MeStageId::Inner71d9e0,          {0x4c,0x89,0x4c,0x24,0x20,0x4c,0x89,0x44,0x24,0x18,0x48,0x89} },
};

// Verified 12B signatures for raw detours in Plan A (load-guard #35/#42/#59, 4.6.2 9281)
inline constexpr uint8_t kMeSigNodeEnsureUpdated[12] = {0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x30,0x48,0x8b}; // stolen 5B
inline constexpr uint8_t kMeSigCount3d7be0[12]       = {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48}; // stolen 5B
inline constexpr uint8_t kMeSigVt2_t_08[12]           = {0x48,0x8b,0x41,0x08,0x4c,0x8b,0xc9,0x44,0x8b,0x40,0x08,0x44}; // stolen 7B
inline constexpr uint8_t kMeSigVt2_t31_t23[12]       = {0x48,0x8b,0x41,0x08,0x4c,0x8b,0xc9,0x44,0x8b,0x40,0x10,0x44}; // stolen 7B
inline constexpr uint8_t kMeSigVt2_t_20[12]           = {0x48,0x8b,0x41,0x08,0x4c,0x8b,0xc9,0x44,0x8b,0x40,0x20,0x44}; // stolen 7B
inline constexpr uint8_t kMeSigVt2_t_30[12]           = {0x48,0x8b,0x41,0x08,0x4c,0x8b,0xc9,0x44,0x8b,0x40,0x30,0x44}; // stolen 7B
inline constexpr uint8_t kMeSigVt2_t32[12]           = {0x48,0x8b,0x41,0x08,0x4c,0x8b,0xc9,0x44,0x8b,0x40,0x18,0x44}; // stolen 7B

struct MonthEdgeDiagStatsSnapshot {
    bool     enabled               = false;
    bool     installed             = false;
    bool     outer_hooks_active    = false;
    bool     node_diag_active      = false;
    bool     ensure_updated_hooked = false;
    bool     inner_7c_hooks_active = false;
    bool     vt2_hooks_active      = false;
    uint32_t hooks_ok              = 0;
    uint32_t hooks_failed          = 0;
    uint32_t hooks_skipped         = 0;
    uint32_t min_us                = 0;
    uint32_t collect_min           = 0;
    uint64_t records_written       = 0;
    uint64_t records_dropped       = 0;
    uint64_t modnode_updates       = 0;
    uint64_t collect_batches       = 0;
    uint64_t popmod_summaries      = 0;
    uint64_t delayed_events        = 0;
    uint64_t outer_events          = 0;
    uint64_t mark_dirty_roots      = 0;
    uint64_t node_class_summaries  = 0;
    uint64_t vt2_class_summaries   = 0;
    uint64_t sub_stage_summaries   = 0;
    uint64_t ensure_calls_active   = 0;
    uint64_t ensure_dirty_zero     = 0;
    uint64_t ensure_node_invalid   = 0;
    uint64_t empty_tls_skips       = 0;
    uint64_t empty_main_skips      = 0;
    uint64_t stale_unwinds         = 0;
    uint64_t shadow_overflows      = 0;
    bool     flushed_ok            = false;
};

// Module Lifecycle (called from dllmain.cpp on V462_9281 only)
OptModuleResult            init_month_edge_diag(const MtContext& ctx);
void                       shutdown_month_edge_diag(bool process_terminating);
void                       append_month_edge_diag_json(char* buf, size_t buf_cap, size_t* pos);
MonthEdgeDiagStatsSnapshot get_month_edge_diag_stats() noexcept;
bool                       month_edge_diag_flush_now() noexcept;

// Test-only hermetic controls (never called in production)
struct MeTestConfig {
    uintptr_t exe_base       = 0;
    uint32_t  exe_size       = 0;
    size_t    ring_capacity  = 1024u;
    int       min_us         = 0;
    int       collect_min    = 0;
    bool      node_diag      = false;
    wchar_t   out_path[MAX_PATH] = {};
};
using MeEnsureUpdatedFn = void (__fastcall*)(void* node_ptr);
using MeCount3d7be0Fn   = uint8_t (__fastcall*)(void* a, void* b, void* c);
using MeVt2RebuildFn    = void (__fastcall*)(void* owner, void* node);
bool    month_edge_diag_test_init(const MeTestConfig& cfg) noexcept;
void    month_edge_diag_test_shutdown() noexcept;
size_t  month_edge_diag_test_copy_records(MonthEdgeRecord* out, size_t max_out) noexcept;
bool    month_edge_diag_test_install_outer_hook(
    uint32_t slot_idx,
    uintptr_t target_addr,
    MeStageId stage_id,
    const uint8_t* expected_sig,
    size_t sig_len,
    HookStatus* out_status) noexcept;
void    month_edge_diag_test_set_orig_ensure(MeEnsureUpdatedFn fn) noexcept;
void    month_edge_diag_test_call_ensure_updated(void* node_ptr) noexcept;
void    month_edge_diag_test_set_orig_count_3d7be0(MeCount3d7be0Fn fn) noexcept;
uint8_t month_edge_diag_test_call_count_3d7be0(void* a, void* b, void* c) noexcept;
void    month_edge_diag_test_set_orig_vt2_t32(MeVt2RebuildFn fn) noexcept;
void    month_edge_diag_test_call_vt2_t32(void* owner, void* node) noexcept;
void    month_edge_diag_test_set_orig_vt2_t31_t23(MeVt2RebuildFn fn) noexcept;
void    month_edge_diag_test_call_vt2_t31_t23(void* owner, void* node) noexcept;

} // namespace mts

extern "C" {
void      me_enter_thunk();
void      me_exit_thunk();
uintptr_t me_on_enter(uint32_t hook_id, uintptr_t orig_ret_addr, uintptr_t orig_rcx, uintptr_t* ret_addr_slot);
uintptr_t me_on_exit(uintptr_t entry_rsp);
}
