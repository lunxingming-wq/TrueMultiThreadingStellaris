#include "opt_modnode_lazy.h"

#include "hook.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <malloc.h>
#include <windows.h>

namespace mts::modnode_lazy {

namespace {

// ============================================================================
// Constants & Flat Lock-Free Lookup / Per-Class Slot Tables
// ============================================================================

constexpr uint64_t kElidedFlagBit       = 1ULL << 63;
constexpr uint32_t kMaxPoolSlots        = 262144u;   // 2 MiB virtual reserve per class
constexpr uint32_t kSlotCommitChunk     = 4096u;     // 32 KiB commit chunk
constexpr uint32_t kModMapCapacity      = 1u << 19;  // 524,288 slots (8 MiB committed lazily)
constexpr uint32_t kModMapMask          = kModMapCapacity - 1u;
constexpr uint32_t kModMapMaxProbe      = 64u;
constexpr size_t   kMaxMatStackDepth    = 8u;

using ModClearVfnFn = void (__fastcall*)(void* mod, void* freelist);

struct ModMapSlot {
    std::atomic<uintptr_t> key;
    std::atomic<uint32_t>  val; // ((cls_idx + 1u) << 24) | slot_idx
};
static_assert(sizeof(ModMapSlot) == 16u, "ModMapSlot must be 16 bytes");

struct alignas(64) ClassThreadCounters {
    uint64_t calls                = 0;
    uint64_t elided               = 0;
    uint64_t in_materialize       = 0;
    uint64_t passthrough          = 0;
    uint64_t children_pre_cleared = 0;
    uint64_t tooltip_mat          = 0;
    uint64_t tooltip_already      = 0;
    uint64_t src_mat              = 0;
    uint64_t src_mat_in_s5d1      = 0;
    uint64_t src_shared_clones    = 0;
    uint64_t sim_restored         = 0;
    uint64_t verify_checks        = 0;
    uint64_t verify_mismatches    = 0;
    uint64_t rebuild_qpc          = 0;
};

struct alignas(64) ThreadStats {
    ThreadStats*        next = nullptr;
    ClassThreadCounters cls[kNumClasses]{};
    const void*         mat_stack[kMaxMatStackDepth]{};
    uint32_t            mat_depth        = 0;
    uint8_t             in_shadow_verify = 0;
};

struct RuntimeState {
    bool      enabled          = false;
    bool      installed        = false;
    bool      verify_enabled   = false;
    bool      timing_enabled   = false;
    bool      hermetic_mode    = false;
    uint32_t  requested_mask   = 0;
    uint32_t  active_mask      = 0;
    uint32_t  hooks_ok         = 0;
    uint32_t  hooks_failed     = 0;
    uintptr_t exe_base         = 0;
    DWORD     main_thread_id   = 0;
    MtLogFn   log_fn           = nullptr;
    uint64_t  qpc_freq         = 0;

    RebuildFn orig_rebuild[kNumClasses]{};
    void*     test_pools[kNumClasses]{};
    void*     test_nulls[kNumClasses]{};
    void*     test_mgr         = nullptr;
    ClearFn   test_clear_mod   = nullptr;

    std::atomic<uint64_t>* elided_slots[kNumClasses]{};
    std::atomic<uint32_t>  committed_slots[kNumClasses]{};
    SRWLOCK                commit_lock[kNumClasses]{};
    ModMapSlot*            mod_map          = nullptr;
    std::atomic<uint64_t>  map_overflow{0};
    std::atomic<uint32_t>  verify_logs{0};
};

RuntimeState               g_mnl{};
DWORD                      g_tls_idx = TLS_OUT_OF_INDEXES;
std::atomic<ThreadStats*>  g_stats_head{nullptr};
alignas(64) ThreadStats    g_fallback_stats{};

inline void mnl_logf(const char* fmt, ...) {
    if (!g_mnl.log_fn) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_mnl.log_fn("%s", buf);
}

inline uint64_t mix64(uint64_t x) noexcept {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

inline void ensure_tls_initialized() noexcept {
    if (g_tls_idx == TLS_OUT_OF_INDEXES) {
        g_tls_idx = TlsAlloc();
    }
}

__declspec(noinline) ThreadStats* alloc_thread_stats() noexcept {
    if (g_tls_idx == TLS_OUT_OF_INDEXES) {
        return &g_fallback_stats;
    }
    auto* st = static_cast<ThreadStats*>(_aligned_malloc(sizeof(ThreadStats), 64u));
    if (!st) {
        return &g_fallback_stats;
    }
    new (st) ThreadStats();
    if (!TlsSetValue(g_tls_idx, st)) {
        _aligned_free(st);
        return &g_fallback_stats;
    }
    ThreadStats* head = g_stats_head.load(std::memory_order_relaxed);
    do {
        st->next = head;
    } while (!g_stats_head.compare_exchange_weak(
        head, st, std::memory_order_release, std::memory_order_relaxed));
    return st;
}

__forceinline ThreadStats* get_stats_tls() noexcept {
    if (g_tls_idx != TLS_OUT_OF_INDEXES) {
        if (auto* st = static_cast<ThreadStats*>(TlsGetValue(g_tls_idx))) {
            return st;
        }
    }
    return alloc_thread_stats();
}

void zero_all_thread_stats() noexcept {
    std::memset(g_fallback_stats.cls, 0, sizeof(g_fallback_stats.cls));
    g_fallback_stats.mat_depth = 0;
    g_fallback_stats.in_shadow_verify = 0;
    ThreadStats* cur = g_stats_head.load(std::memory_order_acquire);
    while (cur) {
        std::memset(cur->cls, 0, sizeof(cur->cls));
        cur->mat_depth = 0;
        cur->in_shadow_verify = 0;
        cur = cur->next;
    }
}

inline bool is_mod_being_materialized(const ThreadStats* st, const void* mod) noexcept {
    const uint32_t d = st->mat_depth;
    for (uint32_t i = 0; i < d; ++i) {
        if (st->mat_stack[i] == mod) return true;
    }
    return false;
}

// ============================================================================
// Lazy Virtual Memory Tables
// ============================================================================

void free_tables() noexcept {
    if (g_mnl.mod_map) {
        VirtualFree(g_mnl.mod_map, 0, MEM_RELEASE);
        g_mnl.mod_map = nullptr;
    }
    for (size_t c = 0; c < kNumClasses; ++c) {
        if (g_mnl.elided_slots[c]) {
            VirtualFree(g_mnl.elided_slots[c], 0, MEM_RELEASE);
            g_mnl.elided_slots[c] = nullptr;
        }
        g_mnl.committed_slots[c].store(0u, std::memory_order_relaxed);
    }
    g_mnl.map_overflow.store(0u, std::memory_order_relaxed);
}

bool init_tables(uint32_t mask) noexcept {
    if (!g_mnl.mod_map) {
        void* p = VirtualAlloc(nullptr, static_cast<size_t>(kModMapCapacity) * sizeof(ModMapSlot),
                               MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!p) return false;
        g_mnl.mod_map = static_cast<ModMapSlot*>(p);
    } else {
        std::memset(g_mnl.mod_map, 0, static_cast<size_t>(kModMapCapacity) * sizeof(ModMapSlot));
    }
    g_mnl.map_overflow.store(0u, std::memory_order_relaxed);

    for (size_t c = 0; c < kNumClasses; ++c) {
        InitializeSRWLock(&g_mnl.commit_lock[c]);
        if ((mask & (1u << c)) == 0u) continue;
        if (!g_mnl.elided_slots[c]) {
            void* p = VirtualAlloc(nullptr, static_cast<size_t>(kMaxPoolSlots) * sizeof(std::atomic<uint64_t>),
                                   MEM_RESERVE, PAGE_READWRITE);
            if (!p) {
                free_tables();
                return false;
            }
            g_mnl.elided_slots[c] = static_cast<std::atomic<uint64_t>*>(p);
            g_mnl.committed_slots[c].store(0u, std::memory_order_relaxed);
        } else {
            const uint32_t comm = g_mnl.committed_slots[c].load(std::memory_order_relaxed);
            if (comm > 0u) {
                std::memset(g_mnl.elided_slots[c], 0, static_cast<size_t>(comm) * sizeof(std::atomic<uint64_t>));
            }
        }
    }
    return true;
}

__declspec(noinline) bool commit_slots_cold(uint32_t cls_idx, uint32_t slot_idx) noexcept {
    if (cls_idx >= kNumClasses || slot_idx >= kMaxPoolSlots || !g_mnl.elided_slots[cls_idx]) {
        return false;
    }
    AcquireSRWLockExclusive(&g_mnl.commit_lock[cls_idx]);
    uint32_t cur = g_mnl.committed_slots[cls_idx].load(std::memory_order_relaxed);
    if (slot_idx < cur) {
        ReleaseSRWLockExclusive(&g_mnl.commit_lock[cls_idx]);
        return true;
    }
    uint32_t target = ((slot_idx / kSlotCommitChunk) + 1u) * kSlotCommitChunk;
    if (target > kMaxPoolSlots) target = kMaxPoolSlots;
    const size_t off_bytes = static_cast<size_t>(cur) * sizeof(std::atomic<uint64_t>);
    const size_t add_bytes = static_cast<size_t>(target - cur) * sizeof(std::atomic<uint64_t>);
    uint8_t* const base = reinterpret_cast<uint8_t*>(g_mnl.elided_slots[cls_idx]) + off_bytes;
    const bool ok = (VirtualAlloc(base, add_bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    if (ok) {
        g_mnl.committed_slots[cls_idx].store(target, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_mnl.commit_lock[cls_idx]);
    return ok;
}

__forceinline bool ensure_slot_committed(uint32_t cls_idx, uint32_t slot_idx) noexcept {
    if (slot_idx >= kMaxPoolSlots) return false;
    if (slot_idx < g_mnl.committed_slots[cls_idx].load(std::memory_order_acquire)) {
        return true;
    }
    return commit_slots_cold(cls_idx, slot_idx);
}

__forceinline void mod_map_upsert(uintptr_t mod_addr, uint32_t cls_idx, uint32_t slot_idx) noexcept {
    ModMapSlot* const tbl = g_mnl.mod_map;
    if (!tbl || mod_addr == 0u || slot_idx >= 0x01000000u) return;
    const uint32_t packed = ((cls_idx + 1u) << 24) | slot_idx;
    const uint32_t start  = static_cast<uint32_t>(mix64(mod_addr)) & kModMapMask;
    for (uint32_t p = 0; p < kModMapMaxProbe; ++p) {
        ModMapSlot& s = tbl[(start + p) & kModMapMask];
        uintptr_t k = s.key.load(std::memory_order_relaxed);
        if (k == mod_addr) {
            if (s.val.load(std::memory_order_relaxed) != packed) {
                s.val.store(packed, std::memory_order_release);
            }
            return;
        }
        if (k == 0u) {
            uintptr_t expected = 0u;
            if (s.key.compare_exchange_strong(expected, mod_addr,
                                              std::memory_order_acq_rel, std::memory_order_relaxed))
            {
                s.val.store(packed, std::memory_order_release);
                return;
            }
            if (expected == mod_addr) {
                if (s.val.load(std::memory_order_relaxed) != packed) {
                    s.val.store(packed, std::memory_order_release);
                }
                return;
            }
        }
    }
    g_mnl.map_overflow.fetch_add(1u, std::memory_order_relaxed);
}

__forceinline bool mod_map_lookup(uintptr_t mod_addr, uint32_t* out_cls, uint32_t* out_slot) noexcept {
    const ModMapSlot* const tbl = g_mnl.mod_map;
    if (!tbl || mod_addr == 0u) return false;
    const uint32_t start = static_cast<uint32_t>(mix64(mod_addr)) & kModMapMask;
    for (uint32_t p = 0; p < kModMapMaxProbe; ++p) {
        const ModMapSlot& s = tbl[(start + p) & kModMapMask];
        const uintptr_t k = s.key.load(std::memory_order_acquire);
        if (k == mod_addr) {
            const uint32_t packed = s.val.load(std::memory_order_acquire);
            const uint32_t tag_cls = packed >> 24;
            if (tag_cls >= 1u && tag_cls <= kNumClasses) {
                *out_cls  = tag_cls - 1u;
                *out_slot = packed & 0x00FFFFFFu;
                return true;
            }
            return false;
        }
        if (k == 0u) {
            return false;
        }
    }
    return false;
}

// ============================================================================
// Pool / Global / Clear Helpers
// ============================================================================

inline uint8_t* resolve_pool(uint32_t cls_idx) noexcept {
    if (g_mnl.hermetic_mode) return static_cast<uint8_t*>(g_mnl.test_pools[cls_idx]);
    if (g_mnl.exe_base == 0u) return nullptr;
    return *reinterpret_cast<uint8_t* const*>(g_mnl.exe_base + kClassSpecs[cls_idx].pool_rva);
}

inline const void* resolve_null_sentinel(uint32_t cls_idx) noexcept {
    if (g_mnl.hermetic_mode) return g_mnl.test_nulls[cls_idx];
    if (g_mnl.exe_base == 0u) return nullptr;
    return *reinterpret_cast<const void* const*>(g_mnl.exe_base + kClassSpecs[cls_idx].null_rva);
}

inline uint8_t* resolve_mgr() noexcept {
    if (g_mnl.hermetic_mode) return static_cast<uint8_t*>(g_mnl.test_mgr);
    if (g_mnl.exe_base == 0u) return nullptr;
    return *reinterpret_cast<uint8_t* const*>(g_mnl.exe_base + kModNodeManagerPtrRva);
}

inline void invoke_clear_mod(uint8_t* mod, uint8_t* freelist) noexcept {
    if (g_mnl.hermetic_mode && g_mnl.test_clear_mod) {
        g_mnl.test_clear_mod(mod, freelist);
        return;
    }
    void** vt = *reinterpret_cast<void***>(mod);
    auto fn = reinterpret_cast<ModClearVfnFn>(vt[kModClearVfnIndex]);
    fn(mod, freelist);
}

// Verified lookup of live owner pointer from CEntityPool<T>
inline uint8_t* lookup_verified_owner(const void* mod, uint32_t cls_idx, uint32_t slot_idx, uint32_t* out_handle) noexcept {
    if (cls_idx >= kNumClasses || (g_mnl.active_mask & (1u << cls_idx)) == 0u) return nullptr;
    if (!g_mnl.elided_slots[cls_idx]) return nullptr;
    uint8_t* const pool = resolve_pool(cls_idx);
    if (!pool) return nullptr;

    const uint32_t pool_cap  = *reinterpret_cast<const uint32_t*>(pool + kPoolCapacityOff);
    const uint32_t committed = g_mnl.committed_slots[cls_idx].load(std::memory_order_acquire);
    if (slot_idx >= pool_cap || slot_idx >= committed) return nullptr;

    const uint8_t* const slots = *reinterpret_cast<const uint8_t* const*>(pool + kPoolSlotsPtrOff);
    if (!slots) return nullptr;

    const ClassSpec& spec = kClassSpecs[cls_idx];
    uint8_t* const owner = *reinterpret_cast<uint8_t* const*>(slots + static_cast<size_t>(slot_idx) * 16u + 8u);
    const void* const null_sent = resolve_null_sentinel(cls_idx);
    if (!owner || owner == null_sent || (owner + spec.mod_off) != static_cast<const uint8_t*>(mod)) {
        return nullptr;
    }
    const uint32_t handle = *reinterpret_cast<const uint32_t*>(owner + spec.handle_off);
    if ((handle & 0x00FFFFFFu) != slot_idx) return nullptr;

    if (out_handle) *out_handle = handle;
    return owner;
}

// ============================================================================
// Simulation Array Snapshot (Matches S8A1 ModSimSnapshot)
// ============================================================================

struct alignas(8) ModVal16 {
    uint64_t lo;
    uint64_t hi;
};
static_assert(sizeof(ModVal16) == 16u, "ModVal16 must be 16 bytes");

struct ModSimSnapshot {
    static constexpr int32_t kInlineCap = 64;
    int32_t   ids_inline[kInlineCap]{};
    ModVal16  vals_inline[kInlineCap]{};
    int32_t*  ids_heap  = nullptr;
    ModVal16* vals_heap = nullptr;
    int32_t   ids_len   = 0;
    int32_t   vals_len  = 0;
    bool      valid     = false;

    ~ModSimSnapshot() {
        if (ids_heap) std::free(ids_heap);
        if (vals_heap) std::free(vals_heap);
    }

    int32_t*        ids_buf() noexcept        { return ids_heap ? ids_heap : ids_inline; }
    const int32_t*  ids_buf() const noexcept  { return ids_heap ? ids_heap : ids_inline; }
    ModVal16*       vals_buf() noexcept       { return vals_heap ? vals_heap : vals_inline; }
    const ModVal16* vals_buf() const noexcept { return vals_heap ? vals_heap : vals_inline; }

    bool capture(const uint8_t* mod) noexcept {
        const int32_t n_ids  = *reinterpret_cast<const int32_t*>(mod + kModIdsSizeOff);
        const int32_t n_vals = *reinterpret_cast<const int32_t*>(mod + kModValsSizeOff);
        if (n_ids < 0 || n_vals < 0 || n_ids > 65536 || n_vals > 65536) return false;
        const int32_t*  src_ids  = *reinterpret_cast<const int32_t* const*>(mod + kModIdsDataOff);
        const ModVal16* src_vals = *reinterpret_cast<const ModVal16* const*>(mod + kModValsDataOff);
        if ((n_ids > 0 && !src_ids) || (n_vals > 0 && !src_vals)) return false;
        if (n_ids > kInlineCap) {
            ids_heap = static_cast<int32_t*>(std::malloc(static_cast<size_t>(n_ids) * sizeof(int32_t)));
            if (!ids_heap) return false;
        }
        if (n_vals > kInlineCap) {
            vals_heap = static_cast<ModVal16*>(std::malloc(static_cast<size_t>(n_vals) * sizeof(ModVal16)));
            if (!vals_heap) return false;
        }
        if (n_ids > 0) std::memcpy(ids_buf(), src_ids, static_cast<size_t>(n_ids) * sizeof(int32_t));
        if (n_vals > 0) std::memcpy(vals_buf(), src_vals, static_cast<size_t>(n_vals) * sizeof(ModVal16));
        ids_len  = n_ids;
        vals_len = n_vals;
        valid    = true;
        return true;
    }

    bool equals(const uint8_t* mod) const noexcept {
        if (!valid) return false;
        const int32_t n_ids  = *reinterpret_cast<const int32_t*>(mod + kModIdsSizeOff);
        const int32_t n_vals = *reinterpret_cast<const int32_t*>(mod + kModValsSizeOff);
        if (n_ids != ids_len || n_vals != vals_len) return false;
        if (n_ids > 0) {
            const int32_t* cur_ids = *reinterpret_cast<const int32_t* const*>(mod + kModIdsDataOff);
            if (!cur_ids || std::memcmp(cur_ids, ids_buf(), static_cast<size_t>(n_ids) * sizeof(int32_t)) != 0) return false;
        }
        if (n_vals > 0) {
            const ModVal16* cur_vals = *reinterpret_cast<const ModVal16* const*>(mod + kModValsDataOff);
            if (!cur_vals || std::memcmp(cur_vals, vals_buf(), static_cast<size_t>(n_vals) * sizeof(ModVal16)) != 0) return false;
        }
        return true;
    }

    bool restore_if_fits(uint8_t* mod) const noexcept {
        if (!valid) return false;
        const int32_t cap_ids  = *reinterpret_cast<const int32_t*>(mod + kModIdsCapOff);
        const int32_t cap_vals = *reinterpret_cast<const int32_t*>(mod + kModValsCapOff);
        if (ids_len > cap_ids || vals_len > cap_vals) return false;
        int32_t*  dst_ids  = *reinterpret_cast<int32_t**>(mod + kModIdsDataOff);
        ModVal16* dst_vals = *reinterpret_cast<ModVal16**>(mod + kModValsDataOff);
        if ((ids_len > 0 && !dst_ids) || (vals_len > 0 && !dst_vals)) return false;
        if (ids_len > 0) std::memcpy(dst_ids, ids_buf(), static_cast<size_t>(ids_len) * sizeof(int32_t));
        if (vals_len > 0) std::memcpy(dst_vals, vals_buf(), static_cast<size_t>(vals_len) * sizeof(ModVal16));
        *reinterpret_cast<int32_t*>(mod + kModIdsSizeOff)  = ids_len;
        *reinterpret_cast<int32_t*>(mod + kModValsSizeOff) = vals_len;
        return true;
    }
};

// ============================================================================
// On-Demand Materialization (Tooltip & S5D1 Source Safety)
// ============================================================================

__declspec(noinline) void materialize_node_cold(
    uint32_t     cls_idx,
    uint8_t*     owner,
    uint32_t     slot_idx,
    uint64_t     expected_tag,
    bool         from_s5d1,
    ThreadStats* st) noexcept
{
    RebuildFn orig = g_mnl.orig_rebuild[cls_idx];
    if (!orig) return;

    const ClassSpec& spec = kClassSpecs[cls_idx];
    uint8_t* const node = owner + spec.node_off;
    uint8_t* const mod  = owner + spec.mod_off;
    auto* const    srw  = reinterpret_cast<PSRWLOCK>(node + kModNodeSrwLockOff);

    AcquireSRWLockExclusive(srw);

    uint32_t recheck_handle = 0;
    uint8_t* recheck_owner  = lookup_verified_owner(mod, cls_idx, slot_idx, &recheck_handle);
    const uint64_t want_tag = kElidedFlagBit | static_cast<uint64_t>(recheck_handle);
    const uint64_t cur_tag  = g_mnl.elided_slots[cls_idx][slot_idx].load(std::memory_order_acquire);

    if (recheck_owner != owner || want_tag != expected_tag || cur_tag != expected_tag) {
        ReleaseSRWLockExclusive(srw);
        if (!from_s5d1) ++st->cls[cls_idx].tooltip_already;
        return;
    }

    ModSimSnapshot pre_sim{};
    const bool have_snapshot = pre_sim.capture(mod);

    int32_t saved_track = *reinterpret_cast<const int32_t*>(mod + kModTrackDepthOff);
    if (saved_track <= 0) saved_track = 1;

    invoke_clear_mod(mod, node + kModNodeFreelistOff);
    *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = saved_track;

    // Suppress mgr->m_bTrackDirtyOnAdd ONLY on main UI thread outside S5D1 worker execution.
    uint8_t* const mgr = resolve_mgr();
    uint8_t saved_mgr_track = 0u;
    bool    restored_mgr    = false;
    if (!from_s5d1 && mgr && g_mnl.main_thread_id != 0u && GetCurrentThreadId() == g_mnl.main_thread_id) {
        saved_mgr_track = mgr[kModMgrTrackDirtyOff];
        if (saved_mgr_track != 0u) {
            mgr[kModMgrTrackDirtyOff] = 0u;
            restored_mgr = true;
        }
    }

    const bool pushed = (st->mat_depth < kMaxMatStackDepth);
    if (pushed) {
        st->mat_stack[st->mat_depth++] = mod;
    }
    orig(owner, node);
    if (pushed) {
        --st->mat_depth;
    }

    if (restored_mgr) {
        mgr[kModMgrTrackDirtyOff] = saved_mgr_track;
    }

    *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = saved_track;

    if (have_snapshot && !pre_sim.equals(mod)) {
        const uint8_t node_dirty = *reinterpret_cast<const uint8_t*>(node + kModNodeDirtyOff);
        if (node_dirty == 0u && pre_sim.restore_if_fits(mod)) {
            ++st->cls[cls_idx].sim_restored;
        }
    }

    uint64_t expected_clear = expected_tag;
    g_mnl.elided_slots[cls_idx][slot_idx].compare_exchange_strong(
        expected_clear, 0ULL, std::memory_order_release, std::memory_order_relaxed);

    if (from_s5d1) {
        ++st->cls[cls_idx].src_mat;
        if (mts_me_active_modnode_seq() != 0u ||
            (g_mnl.main_thread_id != 0u && GetCurrentThreadId() != g_mnl.main_thread_id))
        {
            ++st->cls[cls_idx].src_mat_in_s5d1;
        }
    } else {
        ++st->cls[cls_idx].tooltip_mat;
    }

    ReleaseSRWLockExclusive(srw);
}

void cb_ensure_tooltip(const void* mod) noexcept {
    if (g_mnl.active_mask == 0u || !mod || !g_mnl.mod_map) return;
    ThreadStats* const st = get_stats_tls();
    if (is_mod_being_materialized(st, mod) || st->in_shadow_verify != 0u) return;

    uint32_t cls_idx = 0u, slot_idx = 0u;
    if (!mod_map_lookup(reinterpret_cast<uintptr_t>(mod), &cls_idx, &slot_idx)) return;

    uint32_t handle = 0u;
    uint8_t* const owner = lookup_verified_owner(mod, cls_idx, slot_idx, &handle);
    if (!owner) return;

    const uint64_t expected_tag = kElidedFlagBit | static_cast<uint64_t>(handle);
    if (g_mnl.elided_slots[cls_idx][slot_idx].load(std::memory_order_acquire) != expected_tag) {
        ++st->cls[cls_idx].tooltip_already;
        return;
    }
    materialize_node_cold(cls_idx, owner, slot_idx, expected_tag, false, st);
}

void* cb_clone_src_safe(
    const void* src_mod,
    void*       freelist,
    void*       (__fastcall* clone_fn)(const void* src, void* fl)) noexcept
{
    if (!clone_fn) return nullptr;
    if (g_mnl.active_mask == 0u || !src_mod || !g_mnl.mod_map) {
        return clone_fn(src_mod, freelist);
    }

    uint32_t cls_idx = 0u, slot_idx = 0u;
    if (!mod_map_lookup(reinterpret_cast<uintptr_t>(src_mod), &cls_idx, &slot_idx)) {
        return clone_fn(src_mod, freelist);
    }

    uint32_t handle = 0u;
    uint8_t* const owner = lookup_verified_owner(src_mod, cls_idx, slot_idx, &handle);
    if (!owner) {
        return clone_fn(src_mod, freelist);
    }

    ThreadStats* const st = get_stats_tls();
    const uint64_t expected_tag = kElidedFlagBit | static_cast<uint64_t>(handle);
    if (g_mnl.elided_slots[cls_idx][slot_idx].load(std::memory_order_acquire) == expected_tag) {
        if (!is_mod_being_materialized(st, src_mod) && st->in_shadow_verify == 0u) {
            materialize_node_cold(cls_idx, owner, slot_idx, expected_tag, true, st);
        }
    }

    // Hold shared SRWLOCK around Clone when source is a tracked node so concurrent
    // materialization by another sibling thread cannot Clear() src->m_Children mid-clone.
    uint8_t* const node = owner + kClassSpecs[cls_idx].node_off;
    auto* const srw = reinterpret_cast<PSRWLOCK>(node + kModNodeSrwLockOff);
    AcquireSRWLockShared(srw);
    ++st->cls[cls_idx].src_shared_clones;
    void* cloned = clone_fn(src_mod, freelist);
    ReleaseSRWLockShared(srw);
    return cloned;
}

const MtsModNodeLazyCallbacks kCallbacks{
    &cb_ensure_tooltip,
    &cb_clone_src_safe,
};

// ============================================================================
// Templated Production Detour Handler (One Thin Wrapper Per Class 0..5)
// ============================================================================

template <uint32_t C>
void __fastcall detour_rebuild_class(void* owner_ptr, void* node_ptr) {
    static_assert(C < kNumClasses, "class index out of range");
    const ClassSpec& spec = kClassSpecs[C];
    RebuildFn orig = g_mnl.orig_rebuild[C];
    ThreadStats* const st = get_stats_tls();
    ClassThreadCounters& cs = st->cls[C];
    ++cs.calls;

    if ((g_mnl.active_mask & (1u << C)) == 0u || !owner_ptr || !node_ptr || !g_mnl.elided_slots[C]) {
        ++cs.passthrough;
        orig(owner_ptr, node_ptr);
        return;
    }

    auto* const owner = static_cast<uint8_t*>(owner_ptr);
    auto* const node  = static_cast<uint8_t*>(node_ptr);
    if (node != (owner + spec.node_off)) {
        ++cs.passthrough;
        orig(owner_ptr, node_ptr);
        return;
    }

    uint8_t* const mod = node + kModNodeModOff;
    if (is_mod_being_materialized(st, mod)) {
        ++cs.in_materialize;
        orig(owner_ptr, node_ptr);
        return;
    }

    const int32_t saved_track = *reinterpret_cast<const int32_t*>(mod + kModTrackDepthOff);
    if (saved_track <= 0) {
        ++cs.passthrough;
        orig(owner_ptr, node_ptr);
        return;
    }

    const uint32_t handle   = *reinterpret_cast<const uint32_t*>(owner + spec.handle_off);
    const uint32_t slot_idx = handle & 0x00FFFFFFu;
    if (!ensure_slot_committed(C, slot_idx)) {
        ++cs.passthrough;
        orig(owner_ptr, node_ptr);
        return;
    }

    const uint64_t tag = kElidedFlagBit | static_cast<uint64_t>(handle);
    mod_map_upsert(reinterpret_cast<uintptr_t>(mod), C, slot_idx);
    g_mnl.elided_slots[C][slot_idx].store(tag, std::memory_order_release);

    if (*reinterpret_cast<const int32_t*>(mod + kModChildrenSizeOff) > 0) {
        invoke_clear_mod(mod, node + kModNodeFreelistOff);
        ++cs.children_pre_cleared;
    }

    LARGE_INTEGER t0{}, t1{};
    const bool do_time = g_mnl.timing_enabled;
    if (do_time) QueryPerformanceCounter(&t0);

    *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = 0;
    orig(owner_ptr, node_ptr);
    *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = saved_track;

    if (do_time) {
        QueryPerformanceCounter(&t1);
        cs.rebuild_qpc += static_cast<uint64_t>(t1.QuadPart - t0.QuadPart);
    }

    ++cs.elided;

    // Optional shadow parity check: 100% on small pools (<=2048), 1-in-64 on live pools.
    if (g_mnl.verify_enabled && st->in_shadow_verify == 0u) {
        uint8_t* const pool = resolve_pool(C);
        const uint32_t pool_cap = pool ? *reinterpret_cast<const uint32_t*>(pool + kPoolCapacityOff) : 0u;
        const bool do_sample = (pool_cap <= 2048u) || ((cs.elided & 63ULL) == 1ULL);
        if (do_sample) {
            st->in_shadow_verify = 1u;
            ModSimSnapshot elided_sim{};
            if (elided_sim.capture(mod)) {
                ++cs.verify_checks;
                const int32_t elided_children = *reinterpret_cast<const int32_t*>(mod + kModChildrenSizeOff);
                invoke_clear_mod(mod, node + kModNodeFreelistOff);
                *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = saved_track;
                orig(owner_ptr, node_ptr);

                if (elided_children != 0 || !elided_sim.equals(mod)) {
                    ++cs.verify_mismatches;
                    if (g_mnl.verify_logs.fetch_add(1u, std::memory_order_relaxed) < 20u) {
                        mnl_logf("OPT_MODNODE_LAZY VERIFY MISMATCH [%s 0x%08x]: handle=0x%08x elided_ch=%d sim_ids=%d/%d",
                                 spec.name, spec.fn_rva, handle, elided_children,
                                 elided_sim.ids_len,
                                 *reinterpret_cast<const int32_t*>(mod + kModIdsSizeOff));
                    }
                }

                // Re-establish clean elided state
                invoke_clear_mod(mod, node + kModNodeFreelistOff);
                *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = 0;
                orig(owner_ptr, node_ptr);
                *reinterpret_cast<int32_t*>(mod + kModTrackDepthOff) = saved_track;
            }
            st->in_shadow_verify = 0u;
        }
    }

    g_mnl.elided_slots[C][slot_idx].store(tag, std::memory_order_release);
}

using DetourTableFn = void (__fastcall*)(void*, void*);
constexpr DetourTableFn kDetourFns[kNumClasses] = {
    &detour_rebuild_class<0>,
    &detour_rebuild_class<1>,
    &detour_rebuild_class<2>,
    &detour_rebuild_class<3>,
    &detour_rebuild_class<4>,
    &detour_rebuild_class<5>,
};

} // namespace

// ============================================================================
// Public Helpers & Lifecycle
// ============================================================================

uint32_t parse_mask_str(const wchar_t* s) noexcept {
    if (!s || !*s) return 0u;
    wchar_t* end = nullptr;
    unsigned long v = std::wcstoul(s, &end, 0);
    if (end == s) return 0u;
    return static_cast<uint32_t>(v) & kAllClassMask;
}

StatsSnapshot get_stats() noexcept {
    StatsSnapshot out{};
    out.enabled        = g_mnl.enabled;
    out.installed      = g_mnl.installed;
    out.active_mask    = g_mnl.active_mask;
    out.requested_mask = g_mnl.requested_mask;
    out.verify_enabled = g_mnl.verify_enabled;
    out.timing_enabled = g_mnl.timing_enabled;
    out.hooks_ok       = g_mnl.hooks_ok;
    out.hooks_failed   = g_mnl.hooks_failed;
    out.map_overflow   = g_mnl.map_overflow.load(std::memory_order_relaxed);
    out.qpc_freq       = g_mnl.qpc_freq;

    auto accum = [&](const ThreadStats& ts) {
        for (size_t c = 0; c < kNumClasses; ++c) {
            const auto& src = ts.cls[c];
            auto& dst = out.cls[c];
            dst.calls                += src.calls;
            dst.elided               += src.elided;
            dst.in_materialize       += src.in_materialize;
            dst.passthrough          += src.passthrough;
            dst.children_pre_cleared += src.children_pre_cleared;
            dst.tooltip_mat          += src.tooltip_mat;
            dst.tooltip_already      += src.tooltip_already;
            dst.src_mat              += src.src_mat;
            dst.src_mat_in_s5d1      += src.src_mat_in_s5d1;
            dst.src_shared_clones    += src.src_shared_clones;
            dst.sim_restored         += src.sim_restored;
            dst.verify_checks        += src.verify_checks;
            dst.verify_mismatches    += src.verify_mismatches;
            dst.rebuild_qpc          += src.rebuild_qpc;
        }
    };
    accum(g_fallback_stats);
    for (ThreadStats* cur = g_stats_head.load(std::memory_order_acquire); cur; cur = cur->next) {
        accum(*cur);
    }
    return out;
}

OptModuleResult init_opt_modnode_lazy(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "modnode_lazy";

    wchar_t mask_buf[64]{};
    const DWORD mlen = GetEnvironmentVariableW(kEnvMask, mask_buf, static_cast<DWORD>(_countof(mask_buf)));
    const uint32_t req_mask = (mlen > 0u && mlen < _countof(mask_buf)) ? parse_mask_str(mask_buf) : 0u;
    if (req_mask == 0u) {
        g_mnl.enabled = false;
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_MODNODE_LAZY_MASK=0)");
        return res;
    }

    if (ctx.exe_base == 0u) {
        g_mnl.enabled = false;
        std::snprintf(res.summary, sizeof(res.summary), "skipped (exe_base=0)");
        return res;
    }

    // All-or-nothing safety gate: require all 7 S8A tooltip readers AND S5D1!
    if (!mts_s8a_tooltip_readers_active()) {
        g_mnl.enabled = false;
        std::snprintf(res.summary, sizeof(res.summary), "skipped (S8A2..S8A8 tooltip readers inactive)");
        if (ctx.log_fn) {
            ctx.log_fn("OPT_MODNODE_LAZY: refused to activate (requires S8A2..S8A8 tooltip readers active)");
        }
        return res;
    }
    if (!mts_s5d1_mod_add_active()) {
        g_mnl.enabled = false;
        std::snprintf(res.summary, sizeof(res.summary), "skipped (S5D1 0x002ca070 inactive)");
        if (ctx.log_fn) {
            ctx.log_fn("OPT_MODNODE_LAZY: refused to activate (requires S5D1 0x002ca070 active)");
        }
        return res;
    }

    ensure_tls_initialized();
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);

    g_mnl.enabled        = true;
    g_mnl.installed      = false;
    g_mnl.hermetic_mode  = false;
    g_mnl.requested_mask = req_mask;
    g_mnl.active_mask    = 0u;
    g_mnl.hooks_ok       = 0u;
    g_mnl.hooks_failed   = 0u;
    g_mnl.exe_base       = ctx.exe_base;
    g_mnl.main_thread_id = GetCurrentThreadId();
    g_mnl.log_fn         = ctx.log_fn;
    g_mnl.qpc_freq       = static_cast<uint64_t>(freq.QuadPart > 0 ? freq.QuadPart : 1);
    g_mnl.verify_enabled = mts_env_bool(kEnvVerify, false);
    g_mnl.timing_enabled = mts_env_bool(kEnvTiming, false);
    g_mnl.verify_logs.store(0u, std::memory_order_relaxed);
    zero_all_thread_stats();

    if (!init_tables(req_mask)) {
        g_mnl.hooks_failed = 1u;
        res.enabled = true;
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "failed (VirtualAlloc)");
        return res;
    }

    // Publish callbacks BEFORE installing rebuild detours so zero race exists.
    mts_set_modnode_lazy_cbs(&kCallbacks);

    uint32_t installed_mask = 0u;
    for (uint32_t c = 0; c < kNumClasses; ++c) {
        if ((req_mask & (1u << c)) == 0u) continue;
        const ClassSpec& spec = kClassSpecs[c];
        char hook_name[64];
        std::snprintf(hook_name, sizeof(hook_name), "MNL_%s_Rebuild", spec.name);
        if (mts_install_detour(
                hook_name,
                ctx.exe_base + spec.fn_rva,
                reinterpret_cast<void*>(kDetourFns[c]),
                reinterpret_cast<void**>(&g_mnl.orig_rebuild[c]),
                spec.expected_sig,
                sizeof(spec.expected_sig)))
        {
            installed_mask |= (1u << c);
            ++g_mnl.hooks_ok;
        } else {
            ++g_mnl.hooks_failed;
        }
    }

    g_mnl.active_mask = installed_mask;
    g_mnl.installed   = (installed_mask != 0u);
    if (!g_mnl.installed) {
        mts_set_modnode_lazy_cbs(nullptr);
    }

    res.enabled      = g_mnl.enabled;
    res.installed    = g_mnl.installed;
    res.hooks_ok     = g_mnl.hooks_ok;
    res.hooks_failed = g_mnl.hooks_failed;
    std::snprintf(
        res.summary, sizeof(res.summary),
        "mask=0x%02x/0x%02x verify=%d timing=%d hooks=%u/%u",
        installed_mask, req_mask,
        g_mnl.verify_enabled ? 1 : 0,
        g_mnl.timing_enabled ? 1 : 0,
        g_mnl.hooks_ok,
        g_mnl.hooks_ok + g_mnl.hooks_failed);
    return res;
}

void shutdown_opt_modnode_lazy(bool process_terminating) {
    if (!g_mnl.enabled) return;

    const StatsSnapshot s = get_stats();
    if (g_mnl.log_fn) {
        double freq = static_cast<double>(s.qpc_freq > 0 ? s.qpc_freq : 1);
        mnl_logf("[opt_modnode_lazy] shutdown: mask=0x%02x verify=%d timing=%d map_ovf=%llu",
                 s.active_mask, s.verify_enabled ? 1 : 0, s.timing_enabled ? 1 : 0,
                 static_cast<unsigned long long>(s.map_overflow));
        for (size_t c = 0; c < kNumClasses; ++c) {
            if ((s.active_mask & (1u << c)) == 0u && s.cls[c].calls == 0u) continue;
            const auto& cs = s.cls[c];
            const double ms = s.timing_enabled ? (static_cast<double>(cs.rebuild_qpc) * 1000.0 / freq) : 0.0;
            mnl_logf(
                "[opt_modnode_lazy]   %-3s calls=%llu elided=%llu pass=%llu in_mat=%llu pre_clr=%llu "
                "t_mat=%llu t_alr=%llu s_mat=%llu(upd=%llu) s_clone=%llu rest=%llu v=%llu/%llu ms=%.2f",
                kClassSpecs[c].name,
                static_cast<unsigned long long>(cs.calls),
                static_cast<unsigned long long>(cs.elided),
                static_cast<unsigned long long>(cs.passthrough),
                static_cast<unsigned long long>(cs.in_materialize),
                static_cast<unsigned long long>(cs.children_pre_cleared),
                static_cast<unsigned long long>(cs.tooltip_mat),
                static_cast<unsigned long long>(cs.tooltip_already),
                static_cast<unsigned long long>(cs.src_mat),
                static_cast<unsigned long long>(cs.src_mat_in_s5d1),
                static_cast<unsigned long long>(cs.src_shared_clones),
                static_cast<unsigned long long>(cs.sim_restored),
                static_cast<unsigned long long>(cs.verify_checks),
                static_cast<unsigned long long>(cs.verify_mismatches),
                ms);
        }
    }

    g_mnl.active_mask = 0u;
    g_mnl.installed   = false;
    g_mnl.enabled     = false;
    mts_set_modnode_lazy_cbs(nullptr);

    if (!process_terminating) {
        free_tables();
        ThreadStats* cur = g_stats_head.exchange(nullptr, std::memory_order_acq_rel);
        while (cur) {
            ThreadStats* const nxt = cur->next;
            _aligned_free(cur);
            cur = nxt;
        }
        if (g_tls_idx != TLS_OUT_OF_INDEXES) {
            TlsFree(g_tls_idx);
            g_tls_idx = TLS_OUT_OF_INDEXES;
        }
    }
}

void append_opt_modnode_lazy_json(char* buf, size_t buf_cap, size_t* pos) {
    const StatsSnapshot s = get_stats();
    const double freq = static_cast<double>(s.qpc_freq > 0 ? s.qpc_freq : 1);
    mts_json_appendf(
        buf, buf_cap, pos,
        "{\"enabled\": %s, \"installed\": %s, \"active_mask\": %u, \"requested_mask\": %u, "
        "\"verify_enabled\": %s, \"timing_enabled\": %s, \"hooks_ok\": %u, \"hooks_failed\": %u, "
        "\"map_overflow\": %llu, \"classes\": [",
        s.enabled ? "true" : "false",
        s.installed ? "true" : "false",
        s.active_mask,
        s.requested_mask,
        s.verify_enabled ? "true" : "false",
        s.timing_enabled ? "true" : "false",
        s.hooks_ok,
        s.hooks_failed,
        static_cast<unsigned long long>(s.map_overflow));
    for (size_t c = 0; c < kNumClasses; ++c) {
        const auto& cs = s.cls[c];
        const double ms = s.timing_enabled ? (static_cast<double>(cs.rebuild_qpc) * 1000.0 / freq) : 0.0;
        mts_json_appendf(
            buf, buf_cap, pos,
            "%s{\"name\": \"%s\", \"calls\": %llu, \"elided\": %llu, \"pass\": %llu, "
            "\"in_mat\": %llu, \"pre_clr\": %llu, \"t_mat\": %llu, \"s_mat\": %llu, "
            "\"s_mat_upd\": %llu, \"s_clone\": %llu, \"sim_rest\": %llu, "
            "\"v_chk\": %llu, \"v_mis\": %llu, \"ms\": %.2f}",
            (c == 0u) ? "" : ", ",
            kClassSpecs[c].name,
            static_cast<unsigned long long>(cs.calls),
            static_cast<unsigned long long>(cs.elided),
            static_cast<unsigned long long>(cs.passthrough),
            static_cast<unsigned long long>(cs.in_materialize),
            static_cast<unsigned long long>(cs.children_pre_cleared),
            static_cast<unsigned long long>(cs.tooltip_mat),
            static_cast<unsigned long long>(cs.src_mat),
            static_cast<unsigned long long>(cs.src_mat_in_s5d1),
            static_cast<unsigned long long>(cs.src_shared_clones),
            static_cast<unsigned long long>(cs.sim_restored),
            static_cast<unsigned long long>(cs.verify_checks),
            static_cast<unsigned long long>(cs.verify_mismatches),
            ms);
    }
    mts_json_appendf(buf, buf_cap, pos, "]}");
}

// ============================================================================
// Hermetic Unit-Test Harness
// ============================================================================

bool configure_test_harness(const TestHarnessConfig& cfg) noexcept {
    ensure_tls_initialized();
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    const uint32_t mask = cfg.active_mask & kAllClassMask;
    if (!init_tables(mask)) return false;
    zero_all_thread_stats();

    g_mnl.enabled        = (mask != 0u);
    g_mnl.installed      = (mask != 0u);
    g_mnl.hermetic_mode  = true;
    g_mnl.requested_mask = mask;
    g_mnl.active_mask    = mask;
    g_mnl.verify_enabled = cfg.verify_enabled;
    g_mnl.timing_enabled = cfg.timing_enabled;
    g_mnl.main_thread_id = cfg.main_thread_id ? cfg.main_thread_id : GetCurrentThreadId();
    g_mnl.exe_base       = 0u;
    g_mnl.qpc_freq       = static_cast<uint64_t>(freq.QuadPart > 0 ? freq.QuadPart : 1);
    g_mnl.test_mgr       = cfg.mod_node_mgr;
    g_mnl.test_clear_mod = cfg.fn_clear_mod;
    g_mnl.log_fn         = nullptr;
    g_mnl.verify_logs.store(0u, std::memory_order_relaxed);
    for (size_t c = 0; c < kNumClasses; ++c) {
        g_mnl.test_pools[c]   = cfg.pools[c];
        g_mnl.test_nulls[c]   = cfg.null_sentinels[c];
        g_mnl.orig_rebuild[c] = cfg.orig_rebuild[c];
    }
    mts_set_modnode_lazy_cbs(&kCallbacks);
    return true;
}

void reset_test_harness() noexcept {
    mts_set_modnode_lazy_cbs(nullptr);
    g_mnl.active_mask   = 0u;
    g_mnl.installed     = false;
    g_mnl.enabled       = false;
    g_mnl.hermetic_mode = false;
    free_tables();
    zero_all_thread_stats();
}

bool is_elided_for_test(uint32_t cls_idx, uint32_t handle) noexcept {
    if (cls_idx >= kNumClasses || !g_mnl.elided_slots[cls_idx]) return false;
    const uint32_t slot = handle & 0x00FFFFFFu;
    if (slot >= g_mnl.committed_slots[cls_idx].load(std::memory_order_acquire)) return false;
    const uint64_t tag = kElidedFlagBit | static_cast<uint64_t>(handle);
    return g_mnl.elided_slots[cls_idx][slot].load(std::memory_order_acquire) == tag;
}

void test_ensure_tooltip(const void* mod) noexcept {
    cb_ensure_tooltip(mod);
}

void* test_clone_src_safe(
    const void* src_mod,
    void*       freelist,
    void*       (__fastcall* clone_fn)(const void*, void*)) noexcept
{
    return cb_clone_src_safe(src_mod, freelist, clone_fn);
}

void __fastcall test_invoke_detour(uint32_t cls_idx, void* owner, void* node) {
    if (cls_idx < kNumClasses) {
        kDetourFns[cls_idx](owner, node);
    }
}

} // namespace mts::modnode_lazy
