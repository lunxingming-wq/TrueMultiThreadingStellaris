#include "opt_modnode_fast.h"
#include "mod_fast_util.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <intrin.h>
#include <windows.h>

namespace mts::modnode_fast {

namespace {

struct ModEntry16Raw {
    int64_t  val;
    int32_t  id;
    uint32_t pad;
};
static_assert(sizeof(ModEntry16Raw) == 16, "ModEntry16Raw must be 16 bytes");

#pragma warning(push)
#pragma warning(disable: 4324)
struct alignas(64) ThreadStats {
    uint64_t md_zero_skips     = 0;
    uint64_t md_leaf_skips     = 0;
    uint64_t md_full_runs      = 0;

    uint64_t ml_calls          = 0;
    uint64_t ml_hash_calls     = 0;
    uint64_t ml_avx2_calls     = 0;
    uint64_t ml_fallbacks      = 0;
    uint64_t ml_entries_upd    = 0;
    uint64_t ml_entries_add    = 0;

    uint64_t sl_calls          = 0;
    uint64_t sl_leaf_skips     = 0;
    uint64_t sl_batched_md     = 0;
    uint64_t sl_items          = 0;

    uint64_t sc_calls          = 0;
    uint64_t sc_leaf_skips     = 0;
    uint64_t sc_batched_md     = 0;
    uint64_t sc_items          = 0;

    uint64_t ms_calls          = 0;
    uint64_t ms_leaf_skips     = 0;
    uint64_t ms_noop_skips     = 0;

    uint64_t mm_calls          = 0;
    uint64_t mm_leaf_skips     = 0;
    uint64_t mm_noop_skips     = 0;

    uint64_t verify_checks     = 0;
    uint64_t verify_mismatches = 0;
};
#pragma warning(pop)

constexpr size_t kMaxTlsSlots = 256u;
ThreadStats           g_tls_slots[kMaxTlsSlots]{};
std::atomic<uint32_t> g_tls_count{0u};

struct State {
    uintptr_t        exe_base             = 0;
    MtLogFn          log_fn               = nullptr;
    bool             enabled              = false;
    bool             installed            = false;
    bool             test_mode            = false;
    bool             verify_enabled       = false;
    bool             timing_enabled       = false;
    bool             has_avx2             = false;
    uint32_t         requested_mask       = 0;
    uint32_t         active_mask          = 0;
    uint32_t         hooks_ok             = 0;
    uint32_t         hooks_failed         = 0;
    DWORD            tls_idx              = TLS_OUT_OF_INDEXES;

    void*            test_mgr             = nullptr;
    void*            test_defs            = nullptr;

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

State g_mnf{};

__forceinline ThreadStats* get_stats_tls() noexcept {
    if (g_mnf.tls_idx != TLS_OUT_OF_INDEXES) {
        const DWORD gle = GetLastError();
        auto* s = static_cast<ThreadStats*>(TlsGetValue(g_mnf.tls_idx));
        if (s) {
            SetLastError(gle);
            return s;
        }
        const uint32_t idx = g_tls_count.fetch_add(1u, std::memory_order_relaxed);
        s = &g_tls_slots[idx < kMaxTlsSlots ? idx : (kMaxTlsSlots - 1u)];
        TlsSetValue(g_mnf.tls_idx, s);
        SetLastError(gle);
        return s;
    }
    static thread_local ThreadStats* t_fb = nullptr;
    if (!t_fb) {
        const uint32_t idx = g_tls_count.fetch_add(1u, std::memory_order_relaxed);
        t_fb = &g_tls_slots[idx < kMaxTlsSlots ? idx : (kMaxTlsSlots - 1u)];
    }
    return t_fb;
}

__forceinline const uint8_t* resolve_mgr() noexcept {
    if (g_mnf.test_mode) return static_cast<const uint8_t*>(g_mnf.test_mgr);
    if (!g_mnf.exe_base) return nullptr;
    return *reinterpret_cast<const uint8_t* const*>(g_mnf.exe_base + kRvaModNodeManagerPtr);
}

__forceinline uint8_t* resolve_defs() noexcept {
    if (g_mnf.test_mode) return static_cast<uint8_t*>(g_mnf.test_defs);
    if (!g_mnf.exe_base) return nullptr;
    return *reinterpret_cast<uint8_t* const*>(g_mnf.exe_base + kRvaModDefsTablePtr);
}

bool detect_avx2() noexcept {
    int info[4] = {};
    __cpuid(info, 0);
    if (info[0] < 7) return false;
    __cpuid(info, 1);
    const bool osxsave = (info[2] & (1 << 27)) != 0;
    const bool avx     = (info[2] & (1 << 28)) != 0;
    if (!osxsave || !avx) return false;
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ULL) != 0x6ULL) return false;
    __cpuidex(info, 7, 0);
    return (info[1] & (1 << 5)) != 0;
}

__forceinline int32_t find_id_avx2(const int32_t* ids, int32_t count, int32_t target, bool use_avx2) noexcept {
    if (!ids || count <= 0) return -1;
    int32_t i = 0;
    if (use_avx2 && count >= 8) {
        const __m256i vt = _mm256_set1_epi32(target);
        const int32_t limit = count - 7;
        for (; i < limit; i += 8) {
            const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ids + i));
            const int m = _mm256_movemask_epi8(_mm256_cmpeq_epi32(v, vt));
            if (m != 0) {
                unsigned long bit = 0;
                _BitScanForward(&bit, static_cast<unsigned long>(m));
                _mm256_zeroupper();
                return i + static_cast<int32_t>(bit >> 2);
            }
        }
        _mm256_zeroupper();
    }
    for (; i < count; ++i) {
        if (ids[i] == target) return i;
    }
    return -1;
}

__forceinline int32_t find_id_scalar(const int32_t* ids, int32_t count, int32_t target) noexcept {
    for (int32_t i = 0; i < count; ++i) {
        if (ids[i] == target) return i;
    }
    return -1;
}

__forceinline void append_entry_direct(uint8_t* dst, int32_t id, int64_t val, uint8_t* def_e) noexcept {
    int32_t sz  = *reinterpret_cast<int32_t*>(dst + 0x1cu);
    int32_t cap = *reinterpret_cast<int32_t*>(dst + 0x18u);
    if (sz >= cap) {
        g_mnf.fn_mod_res_ids(dst + 0x08u, sz + 1);
    }
    int32_t* ids = *reinterpret_cast<int32_t**>(dst + 0x10u);
    ids[sz] = id;
    *reinterpret_cast<int32_t*>(dst + 0x1cu) = sz + 1;

    int32_t vsz  = *reinterpret_cast<int32_t*>(dst + 0x44u);
    int32_t vcap = *reinterpret_cast<int32_t*>(dst + 0x40u);
    if (vsz >= vcap) {
        g_mnf.fn_mod_res_vals(dst + 0x30u, vsz + 1);
    }
    auto* vals = *reinterpret_cast<ModEntry16Raw**>(dst + 0x38u);
    vals[vsz].val = val;
    vals[vsz].id  = id;
    vals[vsz].pad = 0u;
    *reinterpret_cast<int32_t*>(dst + 0x44u) = vsz + 1;

    modfast::mark_def_used_norfo(def_e);
}

// ============================================================================
// bit 0 (0x01): CModifierNode::MarkDirtyChildren (0x002d2d30)
// ============================================================================
void __fastcall hk_mark_dirty_children(void* node_ptr, uint32_t cat_mask) {
    ThreadStats* const st = get_stats_tls();
    if (cat_mask == 0u) {
        ++st->md_zero_skips;
        return;
    }
    if (!node_ptr) {
        if (g_mnf.orig_mark_dirty) g_mnf.orig_mark_dirty(node_ptr, cat_mask);
        return;
    }
    const auto* const node = static_cast<const uint8_t*>(node_ptr);
    if (modfast::is_modnode_leaf(node)) {
        ++st->md_leaf_skips;
        return;
    }
    ++st->md_full_runs;
    g_mnf.orig_mark_dirty(node_ptr, cat_mask);
}

// ============================================================================
// bit 1 (0x02): MergeLinear_44d940 (0x0044d940)
//   No m_Children; pure dense cat_mask + AVX2/TLS hash + zero-RFO bit 29.
// ============================================================================
void __fastcall hk_merge_linear_44d940(void* dst_ptr, const void* src_ptr, int64_t scale) {
    ThreadStats* const st = get_stats_tls();
    ++st->ml_calls;
    if (!dst_ptr || !src_ptr || dst_ptr == src_ptr || !g_mnf.fn_mod_res_ids || !g_mnf.fn_mod_res_vals) {
        ++st->ml_fallbacks;
        if (g_mnf.orig_merge_linear) g_mnf.orig_merge_linear(dst_ptr, src_ptr, scale);
        return;
    }

    auto* const dst       = static_cast<uint8_t*>(dst_ptr);
    const auto* const src = static_cast<const uint8_t*>(src_ptr);
    const int32_t src_n   = *reinterpret_cast<const int32_t*>(src + 0x44u);
    if (src_n <= 0) return;

    const uint32_t dst_acc = *reinterpret_cast<const uint32_t*>(dst + 0xacu);
    if (dst_acc == 0u) return;

    uint8_t* const defs = resolve_defs();
    const auto* const src_vals = *reinterpret_cast<const ModEntry16Raw* const*>(src + 0x38u);
    if (!defs || !src_vals) {
        ++st->ml_fallbacks;
        if (g_mnf.orig_merge_linear) g_mnf.orig_merge_linear(dst_ptr, src_ptr, scale);
        return;
    }

    const bool unscaled = (scale == modfast::kFixedPointOne);
    const bool use_avx2 = g_mnf.has_avx2;
    const bool verify   = g_mnf.verify_enabled;

    modfast::ModIdHashTable* htbl = nullptr;
    bool tried_hash = false;
    bool used_hash  = false;
    bool used_avx2  = false;

    for (int32_t i = 0; i < src_n; ++i) {
        const int32_t id   = src_vals[i].id;
        const uint32_t cat = modfast::lookup_def_cat_dense(defs, id);
        if (verify) {
            ++st->verify_checks;
            if (cat != modfast::lookup_def_cat_raw(defs, id)) {
                ++st->verify_mismatches;
            }
        }
        if ((dst_acc & cat) == 0u) continue;

        const int64_t add_val = unscaled ? src_vals[i].val : modfast::fixed_mul_exact(src_vals[i].val, scale);
        const int32_t dst_n   = *reinterpret_cast<const int32_t*>(dst + 0x1cu);
        const int32_t* dst_ids = *reinterpret_cast<const int32_t* const*>(dst + 0x10u);

        int32_t found = -1;
        if (!tried_hash && dst_n >= 24 && (src_n - i) >= 3) {
            tried_hash = true;
            modfast::ModIdHashTable* cand = modfast::get_tls_mod_id_hash();
            if (cand && cand->build_from(dst_ids, dst_n, src_n - i)) {
                htbl = cand;
                used_hash = true;
            }
        }

        if (htbl) {
            found = htbl->find(id);
            if (verify) {
                ++st->verify_checks;
                const int32_t ref_found = find_id_scalar(dst_ids, dst_n, id);
                if (found != ref_found) {
                    ++st->verify_mismatches;
                    found = ref_found;
                }
            }
        } else {
            used_avx2 = true;
            found = find_id_avx2(dst_ids, dst_n, id, use_avx2);
            if (verify) {
                ++st->verify_checks;
                const int32_t ref_found = find_id_scalar(dst_ids, dst_n, id);
                if (found != ref_found) {
                    ++st->verify_mismatches;
                    found = ref_found;
                }
            }
        }

        if (found >= 0) {
            auto* dst_vals = *reinterpret_cast<ModEntry16Raw**>(dst + 0x38u);
            dst_vals[found].val += add_val;
            ++st->ml_entries_upd;
        } else {
            uint8_t* const def_e = defs + static_cast<ptrdiff_t>(id) * static_cast<ptrdiff_t>(modfast::kModDefStride);
            append_entry_direct(dst, id, add_val, def_e);
            ++st->ml_entries_add;
            if (htbl) {
                const int32_t* new_ids = *reinterpret_cast<const int32_t* const*>(dst + 0x10u);
                if (!htbl->insert_growing(id, dst_n, new_ids, dst_n + 1)) {
                    htbl = nullptr;
                }
            }
        }
    }

    if (used_hash) ++st->ml_hash_calls;
    else if (used_avx2) ++st->ml_avx2_calls;
}

// ============================================================================
// bit 2 (0x04): AddStaticModList_8883c0 (0x008883c0)
//   Iterates 40B entries: entry+0x08 -> static_mod, entry+0x18 -> scale.
//   Skips cat_mask scans & MarkDirtyChildren on leaf dst; batches on non-leaf.
// ============================================================================
void __fastcall hk_add_static_list_8883c0(const void* list_ptr, void* dst_ptr, uint32_t inc_mask) {
    ThreadStats* const st = get_stats_tls();
    ++st->sl_calls;
    if (!list_ptr || !dst_ptr || !g_mnf.fn_mod_add_mod) {
        if (g_mnf.orig_add_static_list) g_mnf.orig_add_static_list(list_ptr, dst_ptr, inc_mask);
        return;
    }

    const auto* const list = static_cast<const uint8_t*>(list_ptr);
    const int32_t count    = *reinterpret_cast<const int32_t*>(list + 0x14u);
    if (count <= 0) return;
    const uint8_t* const data = *reinterpret_cast<const uint8_t* const*>(list + 0x08u);
    if (!data) return;

    const uint8_t* const mgr = resolve_mgr();
    if (!mgr) {
        if (g_mnf.orig_add_static_list) g_mnf.orig_add_static_list(list_ptr, dst_ptr, inc_mask);
        return;
    }

    auto* const dst = static_cast<uint8_t*>(dst_ptr);
    const bool track_dirty = (mgr[kModMgrTrackDirtyOff] != 0u);
    const bool dst_is_leaf = track_dirty && modfast::is_modnode_leaf(dst);

    const uint8_t* defs = nullptr;
    if (track_dirty && !dst_is_leaf) {
        defs = resolve_defs();
        if (!defs) {
            if (g_mnf.orig_add_static_list) g_mnf.orig_add_static_list(list_ptr, dst_ptr, inc_mask);
            return;
        }
    }

    if (dst_is_leaf) ++st->sl_leaf_skips;
    st->sl_items += static_cast<uint64_t>(count);

    const uint32_t dst_cat = *reinterpret_cast<const uint32_t*>(dst + kModNodeAcceptMaskOff);
    uint32_t batch_mask = 0u;
    void* const dst_mod = dst + kModNodeModOff;
    void* const fl      = dst + kModNodeFreelistOff;
    const bool verify   = g_mnf.verify_enabled;

    for (int32_t i = 0; i < count; ++i) {
        const uint8_t* const elem = data + static_cast<size_t>(i) * 0x28u;
        const uint8_t* const smod = *reinterpret_cast<const uint8_t* const*>(elem + 0x08u);
        const int64_t scale       = *reinterpret_cast<const int64_t*>(elem + 0x18u);

        if (track_dirty && !dst_is_leaf) {
            const int32_t* const ids = *reinterpret_cast<const int32_t* const*>(smod + 0x88u);
            const int32_t n_ids      = *reinterpret_cast<const int32_t*>(smod + 0x94u);
            const uint32_t src_or    = modfast::scan_cat_mask_dense(ids, n_ids, defs);
            const uint32_t item_msk  = modfast::combine_dirty_cat_mask(dst_cat, src_or, inc_mask);
            if (verify) {
                ++st->verify_checks;
                const uint32_t ref_or = modfast::scan_cat_mask_vanilla(ids, n_ids, defs);
                if (src_or != ref_or) ++st->verify_mismatches;
            }
            batch_mask |= item_msk;
        }

        g_mnf.fn_mod_add_mod(dst_mod, smod + 0x78u, fl, scale, inc_mask, 0u, nullptr);
    }

    if (track_dirty && !dst_is_leaf && batch_mask != 0u) {
        ++st->sl_batched_md;
        if (g_mnf.orig_mark_dirty) {
            g_mnf.orig_mark_dirty(dst_ptr, batch_mask);
        }
    }
}

// ============================================================================
// bit 3 (0x08): AddScaledChildList_97b430 (0x0097b430)
//   Iterates 32B entries at [list+0x250], count=[list+0x25c].
//   Skips cat_mask scans & MarkDirtyChildren on leaf dst; batches on non-leaf.
// ============================================================================
void __fastcall hk_add_scaled_list_97b430(const void* list_ptr, void* dst_ptr, uint32_t inc_mask) {
    ThreadStats* const st = get_stats_tls();
    ++st->sc_calls;
    if (!list_ptr || !dst_ptr || !g_mnf.fn_add_scaled_child) {
        if (g_mnf.orig_add_scaled_list) g_mnf.orig_add_scaled_list(list_ptr, dst_ptr, inc_mask);
        return;
    }

    const auto* const list = static_cast<const uint8_t*>(list_ptr);
    const int32_t count    = *reinterpret_cast<const int32_t*>(list + 0x25cu);
    if (count <= 0) return;
    const uint8_t* const data = *reinterpret_cast<const uint8_t* const*>(list + 0x250u);
    if (!data) return;

    const uint8_t* const mgr = resolve_mgr();
    if (!mgr) {
        if (g_mnf.orig_add_scaled_list) g_mnf.orig_add_scaled_list(list_ptr, dst_ptr, inc_mask);
        return;
    }

    auto* const dst = static_cast<uint8_t*>(dst_ptr);
    const bool track_dirty = (mgr[kModMgrTrackDirtyOff] != 0u);
    const bool dst_is_leaf = track_dirty && modfast::is_modnode_leaf(dst);

    const uint8_t* defs = nullptr;
    if (track_dirty && !dst_is_leaf) {
        defs = resolve_defs();
        if (!defs) {
            if (g_mnf.orig_add_scaled_list) g_mnf.orig_add_scaled_list(list_ptr, dst_ptr, inc_mask);
            return;
        }
    }

    if (dst_is_leaf) ++st->sc_leaf_skips;
    st->sc_items += static_cast<uint64_t>(count);

    const uint32_t dst_cat = *reinterpret_cast<const uint32_t*>(dst + kModNodeAcceptMaskOff);
    uint32_t batch_mask = 0u;
    void* const dst_mod = dst + kModNodeModOff;
    void* const fl      = dst + kModNodeFreelistOff;
    const bool verify   = g_mnf.verify_enabled;

    for (int32_t i = 0; i < count; ++i) {
        const uint8_t* const elem = data + static_cast<size_t>(i) * 0x20u;
        if (track_dirty && !dst_is_leaf) {
            const uint8_t* const src_mod = *reinterpret_cast<const uint8_t* const*>(elem + 0x00u);
            const uint32_t elem_mask     = *reinterpret_cast<const uint32_t*>(elem + 0x18u);
            const int32_t* const ids     = *reinterpret_cast<const int32_t* const*>(src_mod + 0x10u);
            const int32_t n_ids          = *reinterpret_cast<const int32_t*>(src_mod + 0x1cu);
            const uint32_t src_or        = elem_mask & modfast::scan_cat_mask_dense(ids, n_ids, defs);
            const uint32_t item_msk      = modfast::combine_dirty_cat_mask(dst_cat, src_or, inc_mask);
            if (verify) {
                ++st->verify_checks;
                const uint32_t ref_or = elem_mask & modfast::scan_cat_mask_vanilla(ids, n_ids, defs);
                if (src_or != ref_or) ++st->verify_mismatches;
            }
            batch_mask |= item_msk;
        }

        g_mnf.fn_add_scaled_child(dst_mod, elem, fl, modfast::kFixedPointOne, inc_mask);
    }

    if (track_dirty && !dst_is_leaf && batch_mask != 0u) {
        ++st->sc_batched_md;
        if (g_mnf.orig_mark_dirty) {
            g_mnf.orig_mark_dirty(dst_ptr, batch_mask);
        }
    }
}

// ============================================================================
// bit 4 (0x10): AddModScaled_59eef0 (0x0059eef0)
//   inc_mask = 0xFFFFFFFF, exc_mask = 0, label_override = nullptr.
// ============================================================================
void __fastcall hk_add_mod_scaled_59eef0(void* dst_ptr, const void* src_ptr, int64_t scale) {
    ThreadStats* const st = get_stats_tls();
    ++st->ms_calls;
    if (!dst_ptr || !src_ptr || !g_mnf.fn_mod_add_mod) {
        if (g_mnf.orig_add_mod_scaled) g_mnf.orig_add_mod_scaled(dst_ptr, src_ptr, scale);
        return;
    }

    const uint8_t* const mgr = resolve_mgr();
    if (!mgr) {
        if (g_mnf.orig_add_mod_scaled) g_mnf.orig_add_mod_scaled(dst_ptr, src_ptr, scale);
        return;
    }

    auto* const dst       = static_cast<uint8_t*>(dst_ptr);
    const auto* const src = static_cast<const uint8_t*>(src_ptr);
    const bool track_dirty = (mgr[kModMgrTrackDirtyOff] != 0u);
    const bool dst_is_leaf = track_dirty && modfast::is_modnode_leaf(dst);
    const uint32_t dst_cat = *reinterpret_cast<const uint32_t*>(dst + kModNodeAcceptMaskOff);

    if (dst_cat == 0u) {
        ++st->ms_noop_skips;
        return;
    }

    uint32_t mark_mask = 0u;
    if (track_dirty && !dst_is_leaf) {
        const uint8_t* const defs = resolve_defs();
        if (!defs) {
            if (g_mnf.orig_add_mod_scaled) g_mnf.orig_add_mod_scaled(dst_ptr, src_ptr, scale);
            return;
        }
        const int32_t* const ids = *reinterpret_cast<const int32_t* const*>(src + 0x10u);
        const int32_t n_ids      = *reinterpret_cast<const int32_t*>(src + 0x1cu);
        const uint32_t src_or    = modfast::scan_cat_mask_dense(ids, n_ids, defs);
        mark_mask = modfast::combine_dirty_cat_mask(dst_cat, src_or, 0xFFFFFFFFu);
        if (g_mnf.verify_enabled) {
            ++st->verify_checks;
            if (src_or != modfast::scan_cat_mask_vanilla(ids, n_ids, defs)) ++st->verify_mismatches;
        }
        if (mark_mask == 0u) {
            ++st->ms_noop_skips;
            return;
        }
    } else if (dst_is_leaf) {
        ++st->ms_leaf_skips;
    }

    g_mnf.fn_mod_add_mod(dst + kModNodeModOff, src_ptr, dst + kModNodeFreelistOff, scale, 0xFFFFFFFFu, 0u, nullptr);

    if (track_dirty && !dst_is_leaf && mark_mask != 0u && g_mnf.orig_mark_dirty) {
        g_mnf.orig_mark_dirty(dst_ptr, mark_mask);
    }
}

// ============================================================================
// bit 5 (0x20): AddModMasked_84e440 (0x0084e440)
//   exc_mask = *exc_mask_ptr; MarkDirty mask combines (dst_cat, src_or, inc_mask).
// ============================================================================
void __fastcall hk_add_mod_masked_84e440(
    void*           dst_ptr,
    const void*     src_ptr,
    int64_t         scale,
    uint32_t        inc_mask,
    const uint32_t* exc_mask_ptr)
{
    ThreadStats* const st = get_stats_tls();
    ++st->mm_calls;
    if (!dst_ptr || !src_ptr || !exc_mask_ptr || !g_mnf.fn_mod_add_mod) {
        if (g_mnf.orig_add_mod_masked) g_mnf.orig_add_mod_masked(dst_ptr, src_ptr, scale, inc_mask, exc_mask_ptr);
        return;
    }

    const uint8_t* const mgr = resolve_mgr();
    if (!mgr) {
        if (g_mnf.orig_add_mod_masked) g_mnf.orig_add_mod_masked(dst_ptr, src_ptr, scale, inc_mask, exc_mask_ptr);
        return;
    }

    auto* const dst        = static_cast<uint8_t*>(dst_ptr);
    const auto* const src  = static_cast<const uint8_t*>(src_ptr);
    const uint32_t dst_cat = *reinterpret_cast<const uint32_t*>(dst + kModNodeAcceptMaskOff);
    if ((dst_cat & inc_mask) == 0u) {
        ++st->mm_noop_skips;
        return;
    }

    const uint32_t exc_mask = *exc_mask_ptr;
    const bool track_dirty  = (mgr[kModMgrTrackDirtyOff] != 0u);
    const bool dst_is_leaf  = track_dirty && modfast::is_modnode_leaf(dst);

    uint32_t mark_mask = 0u;
    if (track_dirty && !dst_is_leaf) {
        const uint8_t* const defs = resolve_defs();
        if (!defs) {
            if (g_mnf.orig_add_mod_masked) g_mnf.orig_add_mod_masked(dst_ptr, src_ptr, scale, inc_mask, exc_mask_ptr);
            return;
        }
        const int32_t* const ids = *reinterpret_cast<const int32_t* const*>(src + 0x10u);
        const int32_t n_ids      = *reinterpret_cast<const int32_t*>(src + 0x1cu);
        const uint32_t src_or    = modfast::scan_cat_mask_dense(ids, n_ids, defs);
        mark_mask = modfast::combine_dirty_cat_mask(dst_cat, src_or, inc_mask);
        if (g_mnf.verify_enabled) {
            ++st->verify_checks;
            if (src_or != modfast::scan_cat_mask_vanilla(ids, n_ids, defs)) ++st->verify_mismatches;
        }
        if (mark_mask == 0u) {
            ++st->mm_noop_skips;
            return;
        }
    } else if (dst_is_leaf) {
        ++st->mm_leaf_skips;
    }

    g_mnf.fn_mod_add_mod(dst + kModNodeModOff, src_ptr, dst + kModNodeFreelistOff, scale, inc_mask, exc_mask, nullptr);

    if (track_dirty && !dst_is_leaf && mark_mask != 0u && g_mnf.orig_mark_dirty) {
        g_mnf.orig_mark_dirty(dst_ptr, mark_mask);
    }
}

void log_summary_line(const StatsSnapshot& s) {
    if (!g_mnf.log_fn) return;
    g_mnf.log_fn(
        "[opt_modnode_fast] shutdown: mask=0x%02x verify=%d "
        "md(zero=%llu,leaf=%llu,full=%llu) "
        "ml(calls=%llu,hash=%llu,avx2=%llu,fb=%llu,upd=%llu,add=%llu) "
        "sl(calls=%llu,leaf=%llu,bmd=%llu,items=%llu) "
        "sc(calls=%llu,leaf=%llu,bmd=%llu,items=%llu) "
        "ms(calls=%llu,leaf=%llu,noop=%llu) "
        "mm(calls=%llu,leaf=%llu,noop=%llu) v=%llu/%llu",
        s.active_mask, s.verify_enabled ? 1 : 0,
        static_cast<unsigned long long>(s.md_zero_skips),
        static_cast<unsigned long long>(s.md_leaf_skips),
        static_cast<unsigned long long>(s.md_full_runs),
        static_cast<unsigned long long>(s.ml_calls),
        static_cast<unsigned long long>(s.ml_hash_calls),
        static_cast<unsigned long long>(s.ml_avx2_calls),
        static_cast<unsigned long long>(s.ml_fallbacks),
        static_cast<unsigned long long>(s.ml_entries_upd),
        static_cast<unsigned long long>(s.ml_entries_add),
        static_cast<unsigned long long>(s.sl_calls),
        static_cast<unsigned long long>(s.sl_leaf_skips),
        static_cast<unsigned long long>(s.sl_batched_md),
        static_cast<unsigned long long>(s.sl_items),
        static_cast<unsigned long long>(s.sc_calls),
        static_cast<unsigned long long>(s.sc_leaf_skips),
        static_cast<unsigned long long>(s.sc_batched_md),
        static_cast<unsigned long long>(s.sc_items),
        static_cast<unsigned long long>(s.ms_calls),
        static_cast<unsigned long long>(s.ms_leaf_skips),
        static_cast<unsigned long long>(s.ms_noop_skips),
        static_cast<unsigned long long>(s.mm_calls),
        static_cast<unsigned long long>(s.mm_leaf_skips),
        static_cast<unsigned long long>(s.mm_noop_skips),
        static_cast<unsigned long long>(s.verify_checks),
        static_cast<unsigned long long>(s.verify_mismatches));
}

} // namespace

uint32_t parse_mask_str(const wchar_t* s) noexcept {
    if (!s || s[0] == L'\0') return 0u;
    wchar_t* end = nullptr;
    unsigned long v = std::wcstoul(s, &end, 0);
    if (end == s) return 0u;
    return static_cast<uint32_t>(v) & kAllMask;
}

StatsSnapshot get_stats() noexcept {
    StatsSnapshot out{};
    out.enabled        = g_mnf.enabled;
    out.installed      = g_mnf.installed;
    out.requested_mask = g_mnf.requested_mask;
    out.active_mask    = g_mnf.active_mask;
    out.verify_enabled = g_mnf.verify_enabled;
    out.timing_enabled = g_mnf.timing_enabled;
    out.hooks_ok       = g_mnf.hooks_ok;
    out.hooks_failed   = g_mnf.hooks_failed;

    uint32_t n = g_tls_count.load(std::memory_order_acquire);
    if (n > kMaxTlsSlots) n = static_cast<uint32_t>(kMaxTlsSlots);
    for (uint32_t i = 0; i < n; ++i) {
        const ThreadStats& ts = g_tls_slots[i];
        out.md_zero_skips     += ts.md_zero_skips;
        out.md_leaf_skips     += ts.md_leaf_skips;
        out.md_full_runs      += ts.md_full_runs;
        out.ml_calls          += ts.ml_calls;
        out.ml_hash_calls     += ts.ml_hash_calls;
        out.ml_avx2_calls     += ts.ml_avx2_calls;
        out.ml_fallbacks      += ts.ml_fallbacks;
        out.ml_entries_upd    += ts.ml_entries_upd;
        out.ml_entries_add    += ts.ml_entries_add;
        out.sl_calls          += ts.sl_calls;
        out.sl_leaf_skips     += ts.sl_leaf_skips;
        out.sl_batched_md     += ts.sl_batched_md;
        out.sl_items          += ts.sl_items;
        out.sc_calls          += ts.sc_calls;
        out.sc_leaf_skips     += ts.sc_leaf_skips;
        out.sc_batched_md     += ts.sc_batched_md;
        out.sc_items          += ts.sc_items;
        out.ms_calls          += ts.ms_calls;
        out.ms_leaf_skips     += ts.ms_leaf_skips;
        out.ms_noop_skips     += ts.ms_noop_skips;
        out.mm_calls          += ts.mm_calls;
        out.mm_leaf_skips     += ts.mm_leaf_skips;
        out.mm_noop_skips     += ts.mm_noop_skips;
        out.verify_checks     += ts.verify_checks;
        out.verify_mismatches += ts.verify_mismatches;
    }
    return out;
}

OptModuleResult init_opt_modnode_fast(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "modnode_fast";

    wchar_t mask_buf[64] = {};
    const DWORD mlen = GetEnvironmentVariableW(kEnvMask, mask_buf, 64);
    const uint32_t req_mask = (mlen > 0 && mlen < 64) ? parse_mask_str(mask_buf) : 0u;

    g_mnf = State{};
    g_mnf.requested_mask = req_mask;
    g_mnf.exe_base       = ctx.exe_base;
    g_mnf.log_fn         = ctx.log_fn;
    g_mnf.verify_enabled = mts_env_bool(kEnvVerify, false);
    g_mnf.timing_enabled = mts_env_bool(kEnvTiming, false);
    g_mnf.has_avx2       = detect_avx2();
    modfast::reset_dense_def_cat(nullptr);

    mts_set_s7m2c_leaf_skip(false);
    mts_set_s5d1_fast_lookup(false);

    if (req_mask == 0u) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_MODNODE_FAST_MASK=0)");
        return res;
    }
    if (ctx.exe_base == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "skipped (exe_base == 0)");
        return res;
    }

    g_mnf.tls_idx = TlsAlloc();
    g_mnf.fn_mod_add_mod      = reinterpret_cast<ModAddModifierFn>(ctx.exe_base + kRvaModAddModifier);
    g_mnf.fn_add_scaled_child = reinterpret_cast<AddScaledChildFn>(ctx.exe_base + kRvaAddScaledChild);
    g_mnf.fn_mod_res_ids      = reinterpret_cast<ModReserveFn>(ctx.exe_base + kRvaModReserveIds);
    g_mnf.fn_mod_res_vals     = reinterpret_cast<ModReserveFn>(ctx.exe_base + kRvaModReserveVals);
    g_mnf.orig_mark_dirty     = reinterpret_cast<MarkDirtyFn>(ctx.exe_base + kRvaMarkDirtyChildren);

    uint32_t active = 0u;
    if (req_mask & kBitMarkDirtyLeaf) {
        if (mts_install_detour("MNF_MarkDirtyChildren",
                               ctx.exe_base + kRvaMarkDirtyChildren,
                               reinterpret_cast<void*>(&hk_mark_dirty_children),
                               reinterpret_cast<void**>(&g_mnf.orig_mark_dirty),
                               kSigMarkDirtyChildren, sizeof(kSigMarkDirtyChildren)))
        {
            ++res.hooks_ok;
            active |= kBitMarkDirtyLeaf;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitMergeLinear) {
        if (mts_install_detour("MNF_MergeLinear44d940",
                               ctx.exe_base + kRvaMergeLinear44d940,
                               reinterpret_cast<void*>(&hk_merge_linear_44d940),
                               reinterpret_cast<void**>(&g_mnf.orig_merge_linear),
                               kSigMergeLinear44d940, sizeof(kSigMergeLinear44d940)))
        {
            ++res.hooks_ok;
            active |= kBitMergeLinear;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitStaticList) {
        if (mts_install_detour("MNF_AddStaticList8883c0",
                               ctx.exe_base + kRvaAddStaticList,
                               reinterpret_cast<void*>(&hk_add_static_list_8883c0),
                               reinterpret_cast<void**>(&g_mnf.orig_add_static_list),
                               kSigAddStaticList, sizeof(kSigAddStaticList)))
        {
            ++res.hooks_ok;
            active |= kBitStaticList;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitScaledChildList) {
        if (mts_install_detour("MNF_AddScaledList97b430",
                               ctx.exe_base + kRvaAddScaledList,
                               reinterpret_cast<void*>(&hk_add_scaled_list_97b430),
                               reinterpret_cast<void**>(&g_mnf.orig_add_scaled_list),
                               kSigAddScaledList, sizeof(kSigAddScaledList)))
        {
            ++res.hooks_ok;
            active |= kBitScaledChildList;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitAddModScaled) {
        if (mts_install_detour("MNF_AddModScaled59eef0",
                               ctx.exe_base + kRvaAddModScaled,
                               reinterpret_cast<void*>(&hk_add_mod_scaled_59eef0),
                               reinterpret_cast<void**>(&g_mnf.orig_add_mod_scaled),
                               kSigAddModScaled, sizeof(kSigAddModScaled)))
        {
            ++res.hooks_ok;
            active |= kBitAddModScaled;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitAddModMasked) {
        if (mts_install_detour("MNF_AddModMasked84e440",
                               ctx.exe_base + kRvaAddModMasked,
                               reinterpret_cast<void*>(&hk_add_mod_masked_84e440),
                               reinterpret_cast<void**>(&g_mnf.orig_add_mod_masked),
                               kSigAddModMasked, sizeof(kSigAddModMasked)))
        {
            ++res.hooks_ok;
            active |= kBitAddModMasked;
        } else {
            ++res.hooks_failed;
        }
    }
    if (req_mask & kBitS7m2cLeaf) {
        mts_set_s7m2c_leaf_skip(true);
        active |= kBitS7m2cLeaf;
    }
    if (req_mask & kBitS5d1FastLookup) {
        mts_set_s5d1_fast_lookup(true);
        active |= kBitS5d1FastLookup;
    }

    g_mnf.active_mask  = active;
    g_mnf.hooks_ok     = res.hooks_ok;
    g_mnf.hooks_failed = res.hooks_failed;
    g_mnf.enabled      = (active != 0u);
    g_mnf.installed    = g_mnf.enabled;
    res.enabled        = g_mnf.enabled;
    res.installed      = g_mnf.installed;

    std::snprintf(res.summary, sizeof(res.summary),
                  "mask=0x%02x/0x%02x avx2=%d verify=%d hooks=%u/%u s7m2c_leaf=%d s5d1_fast=%d",
                  active, req_mask, g_mnf.has_avx2 ? 1 : 0, g_mnf.verify_enabled ? 1 : 0,
                  res.hooks_ok, res.hooks_ok + res.hooks_failed,
                  (active & kBitS7m2cLeaf) ? 1 : 0,
                  (active & kBitS5d1FastLookup) ? 1 : 0);
    return res;
}

void shutdown_opt_modnode_fast(bool process_terminating) {
    if (!g_mnf.enabled) return;
    const StatsSnapshot s = get_stats();
    log_summary_line(s);
    if (!process_terminating) {
        mts_set_s7m2c_leaf_skip(false);
        mts_set_s5d1_fast_lookup(false);
        if (g_mnf.tls_idx != TLS_OUT_OF_INDEXES) {
            TlsFree(g_mnf.tls_idx);
            g_mnf.tls_idx = TLS_OUT_OF_INDEXES;
        }
        g_mnf.active_mask = 0u;
        g_mnf.enabled     = false;
        g_mnf.installed   = false;
    }
}

void append_opt_modnode_fast_json(char* buf, size_t buf_cap, size_t* pos) {
    const StatsSnapshot s = get_stats();
    mts_json_appendf(
        buf, buf_cap, pos,
        "\"modnode_fast\":{"
        "\"enabled\":%s,\"mask\":%u,\"verify\":%s,"
        "\"md_zero\":%llu,\"md_leaf\":%llu,\"md_full\":%llu,"
        "\"ml_calls\":%llu,\"ml_hash\":%llu,\"ml_avx2\":%llu,\"ml_fb\":%llu,"
        "\"ml_upd\":%llu,\"ml_add\":%llu,"
        "\"sl_calls\":%llu,\"sl_leaf\":%llu,\"sl_bmd\":%llu,\"sl_items\":%llu,"
        "\"sc_calls\":%llu,\"sc_leaf\":%llu,\"sc_bmd\":%llu,\"sc_items\":%llu,"
        "\"ms_calls\":%llu,\"ms_leaf\":%llu,\"ms_noop\":%llu,"
        "\"mm_calls\":%llu,\"mm_leaf\":%llu,\"mm_noop\":%llu,"
        "\"v_checks\":%llu,\"v_mismatch\":%llu"
        "}",
        s.enabled ? "true" : "false", s.active_mask, s.verify_enabled ? "true" : "false",
        static_cast<unsigned long long>(s.md_zero_skips),
        static_cast<unsigned long long>(s.md_leaf_skips),
        static_cast<unsigned long long>(s.md_full_runs),
        static_cast<unsigned long long>(s.ml_calls),
        static_cast<unsigned long long>(s.ml_hash_calls),
        static_cast<unsigned long long>(s.ml_avx2_calls),
        static_cast<unsigned long long>(s.ml_fallbacks),
        static_cast<unsigned long long>(s.ml_entries_upd),
        static_cast<unsigned long long>(s.ml_entries_add),
        static_cast<unsigned long long>(s.sl_calls),
        static_cast<unsigned long long>(s.sl_leaf_skips),
        static_cast<unsigned long long>(s.sl_batched_md),
        static_cast<unsigned long long>(s.sl_items),
        static_cast<unsigned long long>(s.sc_calls),
        static_cast<unsigned long long>(s.sc_leaf_skips),
        static_cast<unsigned long long>(s.sc_batched_md),
        static_cast<unsigned long long>(s.sc_items),
        static_cast<unsigned long long>(s.ms_calls),
        static_cast<unsigned long long>(s.ms_leaf_skips),
        static_cast<unsigned long long>(s.ms_noop_skips),
        static_cast<unsigned long long>(s.mm_calls),
        static_cast<unsigned long long>(s.mm_leaf_skips),
        static_cast<unsigned long long>(s.mm_noop_skips),
        static_cast<unsigned long long>(s.verify_checks),
        static_cast<unsigned long long>(s.verify_mismatches));
}

// ============================================================================
// Hermetic Unit-Test Harness
// ============================================================================
void configure_test_harness(const TestHarnessConfig& cfg) noexcept {
    g_mnf = State{};
    g_mnf.test_mode            = true;
    g_mnf.enabled              = (cfg.active_mask != 0u);
    g_mnf.installed            = g_mnf.enabled;
    g_mnf.active_mask          = cfg.active_mask;
    g_mnf.requested_mask       = cfg.active_mask;
    g_mnf.verify_enabled       = cfg.verify_enabled;
    g_mnf.has_avx2             = cfg.has_avx2;
    g_mnf.test_mgr             = cfg.mod_node_mgr;
    g_mnf.test_defs            = cfg.mod_defs_table;
    g_mnf.orig_mark_dirty      = cfg.orig_mark_dirty;
    g_mnf.orig_merge_linear    = cfg.orig_merge_linear;
    g_mnf.orig_add_static_list = cfg.orig_add_static_list;
    g_mnf.orig_add_scaled_list = cfg.orig_add_scaled_list;
    g_mnf.orig_add_mod_scaled  = cfg.orig_add_mod_scaled;
    g_mnf.orig_add_mod_masked  = cfg.orig_add_mod_masked;
    g_mnf.fn_mod_add_mod       = cfg.fn_mod_add_mod;
    g_mnf.fn_add_scaled_child  = cfg.fn_add_scaled_child;
    g_mnf.fn_mod_res_ids       = cfg.fn_mod_res_ids;
    g_mnf.fn_mod_res_vals      = cfg.fn_mod_res_vals;
    modfast::reset_dense_def_cat(static_cast<const uint8_t*>(cfg.mod_defs_table));
    // Zero existing slots without dropping g_tls_count so cached thread_local t_fb remains visible in get_stats().
    std::memset(g_tls_slots, 0, sizeof(g_tls_slots));
}

void reset_test_harness() noexcept {
    g_mnf = State{};
    modfast::reset_dense_def_cat(nullptr);
    std::memset(g_tls_slots, 0, sizeof(g_tls_slots));
}

void test_mark_dirty(void* node, uint32_t cat_mask) {
    hk_mark_dirty_children(node, cat_mask);
}

void test_merge_linear(void* dst, const void* src, int64_t scale) {
    hk_merge_linear_44d940(dst, src, scale);
}

void test_add_static_list(const void* list, void* dst, uint32_t inc_mask) {
    hk_add_static_list_8883c0(list, dst, inc_mask);
}

void test_add_scaled_list(const void* list, void* dst, uint32_t inc_mask) {
    hk_add_scaled_list_97b430(list, dst, inc_mask);
}

void test_add_mod_scaled(void* dst, const void* src, int64_t scale) {
    hk_add_mod_scaled_59eef0(dst, src, scale);
}

void test_add_mod_masked(void* dst, const void* src, int64_t scale, uint32_t inc_mask, const uint32_t* exc_mask_ptr) {
    hk_add_mod_masked_84e440(dst, src, scale, inc_mask, exc_mask_ptr);
}

} // namespace mts::modnode_fast
