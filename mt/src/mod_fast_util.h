#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <new>
#include <windows.h>

namespace mts::modfast {

// Shared header-only, zero-link-coupling primitives for Wave 2 modifier kernels:
//   - Shared 128 KiB L2-resident dense mod_id -> category_mask table (eliminates
//     176-byte-stride L2/L3 misses across all worker threads, zero TLS bloat).
//   - Generation-stamped lazy TLS open-addressing (mod_id -> dst_slot) hash index
//     (turns O(N_src * N_dst) scans on t24/t30/t21/G3 avg 134..299 ids into O(N+M)).
//   - Exact linearizable leaf-node check (reads rw_lock before child_count under TSO).

inline constexpr size_t   kDenseDefCap       = 16384u; // 16K * 8B = 128 KiB shared
inline constexpr uint32_t kModDefStride      = 0xb0u;
inline constexpr size_t   kModDefCatOff      = 0x9cu;
inline constexpr size_t   kModDefFlagsOff    = 0xa8u;
inline constexpr int64_t  kFixedPointOne     = 100000LL;

inline constexpr size_t   kModNodeChildLockOff  = 0x124u;
inline constexpr size_t   kModNodeChildCountOff = 0x138u;

inline std::atomic<const uint8_t*> g_dense_defs_base{nullptr};
inline std::atomic<uint32_t>       g_dense_defs_tag{1u};
inline std::atomic<uint64_t>       g_dense_def_cat[kDenseDefCap]{};
inline SRWLOCK                     g_dense_reset_lock = SRWLOCK_INIT;

inline void reset_dense_def_cat(const uint8_t* defs_base = nullptr) noexcept {
    AcquireSRWLockExclusive(&g_dense_reset_lock);
    uint32_t next = g_dense_defs_tag.load(std::memory_order_relaxed) + 1u;
    if (next == 0u) {
        for (size_t i = 0; i < kDenseDefCap; ++i) {
            g_dense_def_cat[i].store(0ULL, std::memory_order_relaxed);
        }
        next = 1u;
    }
    g_dense_defs_base.store(defs_base, std::memory_order_release);
    g_dense_defs_tag.store(next, std::memory_order_release);
    ReleaseSRWLockExclusive(&g_dense_reset_lock);
}

__forceinline uint32_t lookup_def_cat_raw(const uint8_t* defs, int32_t id) noexcept {
    return *reinterpret_cast<const uint32_t*>(
        defs + static_cast<ptrdiff_t>(id) * static_cast<ptrdiff_t>(kModDefStride) + kModDefCatOff);
}

__forceinline uint32_t lookup_def_cat_dense(const uint8_t* defs, int32_t id) noexcept {
    if (id < 0 || static_cast<size_t>(id) >= kDenseDefCap) {
        return lookup_def_cat_raw(defs, id);
    }
    const uint8_t* cur_base = g_dense_defs_base.load(std::memory_order_acquire);
    uint32_t tag = g_dense_defs_tag.load(std::memory_order_acquire);
    if (cur_base != defs) {
        reset_dense_def_cat(defs);
        tag = g_dense_defs_tag.load(std::memory_order_acquire);
    }
    const uint64_t packed = g_dense_def_cat[static_cast<size_t>(id)].load(std::memory_order_relaxed);
    if (static_cast<uint32_t>(packed >> 32) == tag) {
        return static_cast<uint32_t>(packed & 0xFFFFFFFFULL);
    }
    const uint32_t cat = lookup_def_cat_raw(defs, id);
    g_dense_def_cat[static_cast<size_t>(id)].store(
        (static_cast<uint64_t>(tag) << 32) | static_cast<uint64_t>(cat),
        std::memory_order_relaxed);
    return cat;
}

__forceinline uint32_t scan_cat_mask_dense(const int32_t* ids, int32_t count, const uint8_t* defs) noexcept {
    if (!ids || count <= 0) return 0u;
    uint32_t mask = 0u;
    for (int32_t i = 0; i < count; ++i) {
        mask |= lookup_def_cat_dense(defs, ids[i]);
    }
    return mask;
}

__forceinline uint32_t scan_cat_mask_vanilla(const int32_t* ids, int32_t count, const uint8_t* defs) noexcept {
    if (!ids || count <= 0) return 0u;
    uint32_t mask = 0u;
    for (int32_t i = 0; i < count; ++i) {
        mask |= lookup_def_cat_raw(defs, ids[i]);
    }
    return mask;
}

__forceinline uint32_t combine_dirty_cat_mask(uint32_t dst_cat, uint32_t src_or_cat, uint32_t inc_mask) noexcept {
    uint32_t combined = dst_cat;
    if (src_or_cat != 0xFFFFFFFFu) {
        combined = (combined == 0xFFFFFFFFu) ? src_or_cat : (combined & src_or_cat);
    }
    if (combined == 0xFFFFFFFFu) {
        return inc_mask;
    }
    return (inc_mask == 0xFFFFFFFFu) ? combined : (combined & inc_mask);
}

// Linearizable leaf check on x86-64 TSO: read rw_lock FIRST, then child_count.
// Reading lock before count prevents missing a concurrent insertion whose lock
// acquire/insert/release straddled our reads.
__forceinline bool is_modnode_leaf(const uint8_t* node) noexcept {
    const uint32_t rw_lock = *reinterpret_cast<const volatile uint32_t*>(node + kModNodeChildLockOff);
    if (rw_lock != 0u) return false;
    const uint32_t child_cnt = *reinterpret_cast<const volatile uint32_t*>(node + kModNodeChildCountOff);
    return child_cnt == 0u;
}

__forceinline int64_t fixed_mul_exact(int64_t a, int64_t b) noexcept {
    constexpr uint64_t kBias = 0xb504f333ULL;
    constexpr uint64_t kSpan = 0x16a09e666ULL;
    const uint64_t ua = static_cast<uint64_t>(a) + kBias;
    const uint64_t ub = static_cast<uint64_t>(b) + kBias;
    if (ua <= kSpan && ub <= kSpan) {
        return (a * b) / kFixedPointOne;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const int64_t q  = hi / kFixedPointOne;
    const int64_t r  = hi - q * kFixedPointOne;
    return (r * lo) / kFixedPointOne + q * lo;
}

__forceinline void mark_def_used_norfo(uint8_t* def_entry) noexcept {
    auto* const p = reinterpret_cast<volatile uint32_t*>(def_entry + kModDefFlagsOff);
    if ((*p & 0x20000000u) == 0u) {
        _InterlockedOr(reinterpret_cast<volatile long*>(def_entry + kModDefFlagsOff), 0x20000000L);
    }
}

__forceinline uint32_t hash_mod_id(int32_t id) noexcept {
    uint32_t h = static_cast<uint32_t>(id);
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return h;
}

// Per-thread generation-stamped open-addressing (mod_id -> dst_slot) table.
// Heap-allocated lazily per thread (~12 KiB initial for 1024 slots) so static TLS stays 8 bytes.
struct ModIdHashTable {
    struct Slot {
        uint32_t gen;
        int32_t  id;
        int32_t  slot_idx;
    };

    Slot*    slots = nullptr;
    uint32_t cap   = 0u;
    uint32_t mask  = 0u;
    uint32_t gen   = 0u;
    uint32_t count = 0u;

    ~ModIdHashTable() noexcept {
        delete[] slots;
    }

    static uint32_t round_up_pow2(uint32_t x) noexcept {
        uint32_t p = 1024u;
        while (p < x && p < (1u << 20)) p <<= 1;
        return p;
    }

    bool ensure_cap(uint32_t min_cap) noexcept {
        if (slots && cap >= min_cap) return true;
        const uint32_t new_cap = round_up_pow2(min_cap);
        Slot* next = new (std::nothrow) Slot[new_cap]();
        if (!next) return false;
        delete[] slots;
        slots = next;
        cap   = new_cap;
        mask  = new_cap - 1u;
        gen   = 0u;
        count = 0u;
        return true;
    }

    void begin_build() noexcept {
        ++gen;
        if (gen == 0u) {
            if (slots) std::memset(slots, 0, static_cast<size_t>(cap) * sizeof(Slot));
            gen = 1u;
        }
        count = 0u;
    }

    __forceinline int32_t find(int32_t id) const noexcept {
        uint32_t idx = hash_mod_id(id) & mask;
        const uint32_t cur_gen = gen;
        for (;;) {
            const Slot& s = slots[idx];
            if (s.gen != cur_gen) return -1;
            if (s.id == id) return s.slot_idx;
            idx = (idx + 1u) & mask;
        }
    }

    // Preserves first-match semantics if duplicate IDs exist in dst.
    __forceinline void insert_if_absent(int32_t id, int32_t slot_idx) noexcept {
        uint32_t idx = hash_mod_id(id) & mask;
        const uint32_t cur_gen = gen;
        for (;;) {
            Slot& s = slots[idx];
            if (s.gen != cur_gen) {
                s.gen      = cur_gen;
                s.id       = id;
                s.slot_idx = slot_idx;
                ++count;
                return;
            }
            if (s.id == id) return;
            idx = (idx + 1u) & mask;
        }
    }

    bool build_from(const int32_t* ids, int32_t dst_n, int32_t expected_add) noexcept {
        const uint32_t est = static_cast<uint32_t>(dst_n + (expected_add > 0 ? expected_add : 0));
        if (est > (1u << 19)) return false;
        const uint32_t need_cap = est * 2u + 16u;
        if (!ensure_cap(need_cap)) return false;
        begin_build();
        for (int32_t i = 0; i < dst_n; ++i) {
            insert_if_absent(ids[i], i);
        }
        return true;
    }

    // Returns false if rehash failed (caller should fall back to linear/AVX2).
    bool insert_growing(int32_t id, int32_t slot_idx, const int32_t* dst_ids, int32_t dst_n_including_new) noexcept {
        if ((count + 1u) * 2u > cap) {
            if (!build_from(dst_ids, dst_n_including_new, 32)) {
                return false;
            }
            return true;
        }
        insert_if_absent(id, slot_idx);
        return true;
    }
};

// Returns heap-allocated per-thread ModIdHashTable (only 8B static TLS pointer).
inline ModIdHashTable* get_tls_mod_id_hash() noexcept {
    static thread_local ModIdHashTable* t_tbl = nullptr;
    if (!t_tbl) {
        t_tbl = new (std::nothrow) ModIdHashTable();
    }
    return t_tbl;
}

} // namespace mts::modfast
