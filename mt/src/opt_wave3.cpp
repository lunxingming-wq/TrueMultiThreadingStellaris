#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "opt_wave3.h"
#include "config.h"
#include "hook.h"
#include "opt_auto_survey.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <intrin.h>
#include <new>
#include <windows.h>

namespace mts::wave3 {

namespace {

constexpr size_t   kMaxTlsSlots    = 256u;
constexpr int32_t  kMaxResources   = 256;
constexpr int32_t  kMaxBuckets     = 2048;
constexpr int32_t  kFixedPointOne  = 100000;

#pragma warning(push)
#pragma warning(disable: 4324)
struct alignas(64) ThreadStats {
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
#pragma warning(pop)

// Per-thread reusable contiguous T5 scratch slab (zero malloc/free per ship after warmup).
// Self-clearing: only non-zero entries are touched & reset to 0 during flush.
struct T5Scratch {
    int32_t       nr          = 0;
    int32_t       nb          = 0;
    int32_t       stride      = 0; // (nr + 3) & ~3, so every bucket slice is 32B-aligned
    size_t        slab_qwords = 0;
    int64_t*      slab        = nullptr; // 32B-aligned via _aligned_malloc
    EcoSrcBucket* bkts        = nullptr;
    int64_t*      ovl         = nullptr;
    EcoSrcTable   tbl{};

    ~T5Scratch() noexcept {
        release();
    }

    void release() noexcept {
        if (slab) { _aligned_free(slab); slab = nullptr; }
        if (bkts) { std::free(bkts); bkts = nullptr; }
        if (ovl)  { std::free(ovl);  ovl  = nullptr; }
        nr = nb = stride = 0;
        slab_qwords = 0;
    }

    bool ensure(int32_t need_nr, int32_t need_nb, uintptr_t bkt_vtbl, uintptr_t alloc_ptr) noexcept {
        const int32_t need_stride = (need_nr + 3) & ~3;
        const size_t  need_qwords = static_cast<size_t>(1 + need_nb) * static_cast<size_t>(need_stride);
        if (slab && bkts && ovl && need_nr <= nr && need_nb <= nb && need_stride == stride) {
            // Re-wire exact sizes without reallocating; slab contents are guaranteed zero!
            tbl.top.self_ptr      = &tbl.top.arr;
            tbl.top.arr.data      = slab;
            tbl.top.arr.cap       = need_nr;
            tbl.top.arr.size      = need_nr;
            tbl.top.arr.alloc_ptr = alloc_ptr;
            tbl.buckets.vtbl      = bkt_vtbl;
            tbl.buckets.data      = bkts;
            tbl.buckets.cap       = nb;
            tbl.buckets.size      = need_nb;
            if (need_nr != nr) {
                for (int32_t b = 0; b < need_nb; ++b) {
                    bkts[b].self_ptr      = &bkts[b].arr;
                    bkts[b].arr.cap       = need_nr;
                    bkts[b].arr.size      = need_nr;
                    bkts[b].arr.alloc_ptr = alloc_ptr;
                }
            }
            return true;
        }
        // First time or capacity grew: reallocate cleanly and zero once.
        release();
        auto* new_slab = static_cast<int64_t*>(_aligned_malloc(need_qwords * sizeof(int64_t), 32));
        auto* new_bkts = (need_nb > 0)
            ? static_cast<EcoSrcBucket*>(std::malloc(static_cast<size_t>(need_nb) * sizeof(EcoSrcBucket)))
            : static_cast<EcoSrcBucket*>(std::malloc(sizeof(EcoSrcBucket)));
        auto* new_ovl = static_cast<int64_t*>(std::malloc(static_cast<size_t>(need_nr) * sizeof(int64_t)));
        if (!new_slab || !new_bkts || !new_ovl) {
            if (new_slab) _aligned_free(new_slab);
            if (new_bkts) std::free(new_bkts);
            if (new_ovl)  std::free(new_ovl);
            return false;
        }
        std::memset(new_slab, 0, need_qwords * sizeof(int64_t));
        std::memset(new_ovl, 0, static_cast<size_t>(need_nr) * sizeof(int64_t));

        slab        = new_slab;
        bkts        = new_bkts;
        ovl         = new_ovl;
        nr          = need_nr;
        nb          = need_nb;
        stride      = need_stride;
        slab_qwords = need_qwords;

        tbl.top.self_ptr      = &tbl.top.arr;
        tbl.top.arr.data      = slab;
        tbl.top.arr.cap       = need_nr;
        tbl.top.arr.size      = need_nr;
        tbl.top.arr.alloc_ptr = alloc_ptr;
        tbl.buckets.vtbl      = bkt_vtbl;
        tbl.buckets.data      = bkts;
        tbl.buckets.cap       = need_nb;
        tbl.buckets.size      = need_nb;

        for (int32_t b = 0; b < need_nb; ++b) {
            bkts[b].self_ptr      = &bkts[b].arr;
            bkts[b].arr.data      = slab + static_cast<size_t>(1 + b) * static_cast<size_t>(need_stride);
            bkts[b].arr.cap       = need_nr;
            bkts[b].arr.size      = need_nr;
            bkts[b].arr.alloc_ptr = alloc_ptr;
        }
        return true;
    }

    bool headers_intact(int32_t need_nr, int32_t need_nb) const noexcept {
        if (tbl.top.self_ptr != &tbl.top.arr || tbl.top.arr.data != slab || tbl.top.arr.size != need_nr) {
            return false;
        }
        if (tbl.buckets.data != bkts || tbl.buckets.size != need_nb) {
            return false;
        }
        return true;
    }

    void zero_all() noexcept {
        if (slab && slab_qwords > 0) {
            std::memset(slab, 0, slab_qwords * sizeof(int64_t));
        }
    }
};

struct State {
    uintptr_t        exe_base          = 0;
    MtLogFn          log_fn            = nullptr;
    bool             enabled           = false;
    bool             installed         = false;
    bool             test_mode         = false;
    bool             verify_enabled    = false;
    bool             timing_enabled    = false;
    bool             has_avx2          = false;
    uint32_t         requested_mask    = 0;
    uint32_t         active_mask       = 0;
    uint32_t         hooks_ok          = 0;
    uint32_t         hooks_failed      = 0;
    DWORD            tls_idx           = TLS_OUT_OF_INDEXES;

    int32_t          test_num_res      = 0;
    uint8_t          test_debug_byte   = 0;
    void*            test_country_pool = nullptr;
    void*            test_country_null = nullptr;
    bool             (*test_enter_scope)(void*) noexcept = nullptr;
    void             (*test_leave_scope)() noexcept      = nullptr;

    AiC83590Fn       orig_ai_c83590    = nullptr;
    EcoCalcOneShipFn orig_eco_calc_one = nullptr;
    EcoT5LockXaddFn  orig_eco_t5_lock  = nullptr;

    EcoDbdaa0Fn      fn_dbdaa0         = nullptr;
    EcoT5UpkeepFn    fn_t5_upkeep      = nullptr;
    uintptr_t        va_bkt_vtbl       = 0;
    uintptr_t        va_alloc_ptr      = 0;
    uintptr_t        va_ovl_vtbl       = 0;
};

State                 g_w3o{};
ThreadStats           g_tls_slots[kMaxTlsSlots]{};
std::atomic<uint32_t> g_tls_count{0u};
std::atomic<bool>     g_verify_failed{false};
std::atomic<uint32_t> g_verify_logs{0u};

__forceinline ThreadStats* get_stats_tls() noexcept {
    if (g_w3o.test_mode) {
        return &g_tls_slots[0];
    }
    if (g_w3o.tls_idx != TLS_OUT_OF_INDEXES) {
        const DWORD gle = GetLastError();
        auto* s = static_cast<ThreadStats*>(TlsGetValue(g_w3o.tls_idx));
        if (s) {
            SetLastError(gle);
            return s;
        }
        const uint32_t idx = g_tls_count.fetch_add(1u, std::memory_order_relaxed);
        s = &g_tls_slots[idx < kMaxTlsSlots ? idx : (kMaxTlsSlots - 1u)];
        TlsSetValue(g_w3o.tls_idx, s);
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

__forceinline T5Scratch& get_t5_scratch() noexcept {
    static thread_local T5Scratch t_scratch;
    return t_scratch;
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

__forceinline uint8_t read_eco_debug_byte() noexcept {
    if (g_w3o.test_mode) return g_w3o.test_debug_byte;
    if (!g_w3o.exe_base) return 1u;
    return *reinterpret_cast<const uint8_t*>(g_w3o.exe_base + kRvaEcoDebugByte);
}

__forceinline int32_t read_num_resources() noexcept {
    if (g_w3o.test_mode) return g_w3o.test_num_res;
    if (!g_w3o.exe_base) return 0;
    const auto* mgr = *reinterpret_cast<const uint8_t* const*>(g_w3o.exe_base + kRvaResMgrPtr);
    if (!mgr) return 0;
    return *reinterpret_cast<const int32_t*>(mgr + 0x64u);
}

__forceinline void* resolve_country_from_ai(const void* ai_obj) noexcept {
    if (!ai_obj) return nullptr;
    const uint8_t* pool = g_w3o.test_mode
        ? static_cast<const uint8_t*>(g_w3o.test_country_pool)
        : *reinterpret_cast<const uint8_t* const*>(g_w3o.exe_base + kRvaCountryPoolPtr);
    const uint8_t* null_c = g_w3o.test_mode
        ? static_cast<const uint8_t*>(g_w3o.test_country_null)
        : *reinterpret_cast<const uint8_t* const*>(g_w3o.exe_base + kRvaCountryNullPtr);
    if (!pool) return const_cast<uint8_t*>(null_c);
    const uint32_t handle = *reinterpret_cast<const uint32_t*>(
        static_cast<const uint8_t*>(ai_obj) + kAiCountryHandleOff);
    const uint32_t idx = handle & 0x00FFFFFFu;
    const uint32_t cap = *reinterpret_cast<const uint32_t*>(pool + kPoolCapacityOff);
    if (idx < cap) {
        const auto* slots = *reinterpret_cast<const uint8_t* const*>(pool + kPoolSlotsPtrOff);
        if (slots) {
            const auto* entry = *reinterpret_cast<const uint8_t* const*>(
                slots + static_cast<size_t>(idx) * 16u + 8u);
            if (entry && *reinterpret_cast<const uint32_t*>(entry + kCountryHandleOff) == handle) {
                return const_cast<uint8_t*>(entry);
            }
        }
    }
    return const_cast<uint8_t*>(null_c);
}

// ============================================================================
// bit 0 (0x01): AI_c83590 (0x00c83590) -> external AS2 temp_ship scope
// ============================================================================
void __fastcall hk_ai_c83590(void* ai_obj, void* a2, void* a3, void* a4) {
    ThreadStats* const st = get_stats_tls();
    ++st->ai_calls;

    bool scoped = false;
    if ((g_w3o.active_mask & kBitAiC83590Scope) != 0u && ai_obj != nullptr) {
        void* const country = resolve_country_from_ai(ai_obj);
        if (country != nullptr) {
            if (g_w3o.test_mode) {
                scoped = g_w3o.test_enter_scope ? g_w3o.test_enter_scope(country) : false;
            } else {
                scoped = mts::auto_survey::enter_external_temp_ship_scope(country);
            }
            if (scoped) ++st->ai_scopes_entered;
        } else {
            ++st->ai_country_miss;
        }
    }

    g_w3o.orig_ai_c83590(ai_obj, a2, a3, a4);

    if (scoped) {
        if (g_w3o.test_mode) {
            if (g_w3o.test_leave_scope) g_w3o.test_leave_scope();
        } else {
            mts::auto_survey::leave_external_temp_ship_scope();
        }
    }
}

// ============================================================================
// Helper: Flush one bucket slice [0..n) with AVX2 zero-skip & self-clear
// ============================================================================
__forceinline uint64_t flush_slice_skip_zero_and_clear(
    int64_t* __restrict dst,
    int64_t* __restrict src,
    int32_t             n,
    bool                use_avx2) noexcept
{
    uint64_t added = 0;
    int32_t i = 0;
    if (use_avx2 && n >= 4) {
        const int32_t limit = n - 3;
        for (; i < limit; i += 4) {
            const __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i*>(src + i));
            if (!_mm256_testz_si256(v, v)) {
                for (int k = 0; k < 4; ++k) {
                    const int64_t val = src[i + k];
                    if (val != 0) {
                        src[i + k] = 0;
                        _InterlockedExchangeAdd64(dst + i + k, val);
                        ++added;
                    }
                }
            }
        }
        _mm256_zeroupper();
    }
    for (; i < n; ++i) {
        const int64_t val = src[i];
        if (val != 0) {
            src[i] = 0;
            _InterlockedExchangeAdd64(dst + i, val);
            ++added;
        }
    }
    return added;
}

// Helper: Clear overlap resources in src without adding to dst
static void clear_overlap_in_scratch(T5Scratch& sc, int32_t nr, int32_t nb, uint64_t* ovl_zeroed_out) noexcept {
    int32_t ovl_idx[kMaxResources];
    int32_t ovl_cnt = 0;
    for (int32_t i = 0; i < nr; ++i) {
        if (sc.ovl[i] != 0) {
            ovl_idx[ovl_cnt++] = i;
        }
    }
    if (ovl_cnt == 0) return;

    uint64_t cleared = 0;
    for (int32_t k = 0; k < ovl_cnt; ++k) {
        const int32_t r = ovl_idx[k];
        if (sc.slab[r] != 0) {
            sc.slab[r] = 0;
            ++cleared;
        }
    }
    for (int32_t b = 0; b < nb; ++b) {
        int64_t* const bdata = sc.bkts[b].arr.data;
        for (int32_t k = 0; k < ovl_cnt; ++k) {
            const int32_t r = ovl_idx[k];
            if (bdata[r] != 0) {
                bdata[r] = 0;
                ++cleared;
            }
        }
    }
    *ovl_zeroed_out += cleared;
}

// Shadow verification helper: runs orig_calc_one_ship into a fresh zeroed dst_ref
// and compares element-by-element against sc (before sc is cleared/flushed).
static bool verify_t5_against_vanilla(
    void*        ship,
    void*        a2,
    void*        ship_type,
    EcoDstTable* dst,
    T5Scratch&   sc,
    int32_t      nr,
    int32_t      nb,
    ThreadStats* st) noexcept
{
    const int32_t dtop_n = dst->top_size;
    if (dtop_n < 0 || dtop_n > kMaxResources || nb != dst->bkt_size) {
        return true;
    }

    EcoDstTable ref_dst{};
    ref_dst.vtbl     = dst->vtbl;
    ref_dst.top_cap  = dtop_n;
    ref_dst.top_size = dtop_n;
    ref_dst.bkt_cap  = nb;
    ref_dst.bkt_size = nb;

    const size_t total_q = static_cast<size_t>(dtop_n) +
                           (nb > 0 ? static_cast<size_t>(nb) * static_cast<size_t>(nr) : 0u);
    auto* ref_mem = (total_q > 0)
        ? static_cast<int64_t*>(std::calloc(total_q, sizeof(int64_t)))
        : nullptr;
    auto* ref_bkts = (nb > 0)
        ? static_cast<EcoDstBucket*>(std::calloc(static_cast<size_t>(nb), sizeof(EcoDstBucket)))
        : nullptr;
    if ((total_q > 0 && !ref_mem) || (nb > 0 && !ref_bkts)) {
        std::free(ref_mem);
        std::free(ref_bkts);
        return true;
    }

    ref_dst.top_data = ref_mem;
    ref_dst.buckets  = ref_bkts;
    size_t off = static_cast<size_t>(dtop_n);
    for (int32_t b = 0; b < nb; ++b) {
        const int32_t bn = dst->buckets[b].size;
        if (bn < 0 || bn > nr) {
            std::free(ref_mem);
            std::free(ref_bkts);
            return true;
        }
        ref_bkts[b].vtbl = dst->buckets[b].vtbl;
        ref_bkts[b].data = ref_mem + off;
        ref_bkts[b].cap  = bn;
        ref_bkts[b].size = bn;
        off += static_cast<size_t>(bn);
    }

    g_w3o.orig_eco_calc_one(ship, a2, ship_type, &ref_dst);

    bool ok = true;
    ++st->verify_checks;
    for (int32_t i = 0; i < dtop_n; ++i) {
        const int64_t got = (i < nr) ? sc.slab[i] : 0;
        if (got != ref_dst.top_data[i]) {
            ok = false;
            if (g_verify_logs.fetch_add(1u, std::memory_order_relaxed) < 16u && g_w3o.log_fn) {
                g_w3o.log_fn("[opt_wave3] VERIFY MISMATCH top[%d] fast=%lld van=%lld",
                             i, static_cast<long long>(got), static_cast<long long>(ref_dst.top_data[i]));
            }
            break;
        }
    }
    if (ok) {
        for (int32_t b = 0; b < nb && ok; ++b) {
            const int32_t bn = ref_bkts[b].size;
            const int64_t* const sdata = sc.bkts[b].arr.data;
            for (int32_t i = 0; i < bn; ++i) {
                if (sdata[i] != ref_bkts[b].data[i]) {
                    ok = false;
                    if (g_verify_logs.fetch_add(1u, std::memory_order_relaxed) < 16u && g_w3o.log_fn) {
                        g_w3o.log_fn("[opt_wave3] VERIFY MISMATCH bkt[%d][%d] fast=%lld van=%lld",
                                     b, i, static_cast<long long>(sdata[i]),
                                     static_cast<long long>(ref_bkts[b].data[i]));
                    }
                    break;
                }
            }
        }
    }
    if (!ok) {
        ++st->verify_mismatches;
        g_verify_failed.store(true, std::memory_order_release);
    }

    std::free(ref_mem);
    std::free(ref_bkts);
    return ok;
}

// ============================================================================
// bit 1 (0x02): Eco_CalcOneShip (0x017d6f40) -> T5 zero-alloc scratch + AVX2
// ============================================================================
void __fastcall hk_eco_calc_one_ship(void* ship, void* a2, void* ship_type, void* out_table) {
    ThreadStats* const st = get_stats_tls();
    ++st->eco_calls;

    if (!ship || !ship_type || !out_table ||
        !g_w3o.fn_dbdaa0 || !g_w3o.fn_t5_upkeep ||
        (g_w3o.verify_enabled && g_verify_failed.load(std::memory_order_acquire))) {
        g_w3o.orig_eco_calc_one(ship, a2, ship_type, out_table);
        return;
    }

    const auto* const stype = static_cast<const uint8_t*>(ship_type);
    if (stype[8] != 5u || read_eco_debug_byte() != 0u) {
        g_w3o.orig_eco_calc_one(ship, a2, ship_type, out_table);
        return;
    }

    // Exact 3 vanilla early-out guards from 0x1417d6f79..0x1417d6faa
    if ((stype[9] & 1u) != 0u) {
        ++st->eco_t5_early_out;
        return;
    }
    {
        auto* const ship_sub518 = static_cast<uint8_t*>(ship) + 0x518u;
        const auto* const vtbl  = *reinterpret_cast<const uintptr_t* const*>(ship_sub518);
        using Vt10Fn = const uint8_t* (__fastcall*)(void*);
        const uint8_t* const info = reinterpret_cast<Vt10Fn>(vtbl[2])(ship_sub518);
        const uint32_t kind_m1 = *reinterpret_cast<const uint32_t*>(info + 0x12cu) - 1u;
        if (kind_m1 <= 1u) {
            ++st->eco_t5_early_out;
            return;
        }
        const uint32_t flags30 = *reinterpret_cast<const uint32_t*>(info + 0x30u);
        if (((flags30 >> 12) & 1u) != 0u) {
            ++st->eco_t5_early_out;
            return;
        }
    }

    auto* const dst = static_cast<EcoDstTable*>(out_table);
    const int32_t nr = read_num_resources();
    const int32_t nb = dst->bkt_size;
    if (nr <= 0 || nr > kMaxResources || nb < 0 || nb > kMaxBuckets) {
        ++st->eco_t5_fallbacks;
        g_w3o.orig_eco_calc_one(ship, a2, ship_type, out_table);
        return;
    }

    T5Scratch& sc = get_t5_scratch();
    if (!sc.ensure(nr, nb, g_w3o.va_bkt_vtbl, g_w3o.va_alloc_ptr)) {
        ++st->eco_t5_fallbacks;
        g_w3o.orig_eco_calc_one(ship, a2, ship_type, out_table);
        return;
    }

    // 1. Evaluate overlap mask via 0x00dbdaa0 into reused TLS overlap buffer
    std::memset(sc.ovl, 0, static_cast<size_t>(nr) * sizeof(int64_t));
    EcoOverlapTbl ovl_tbl{};
    ovl_tbl.self_ptr      = &ovl_tbl.arr;
    ovl_tbl.arr.data      = sc.ovl;
    ovl_tbl.arr.cap       = nr;
    ovl_tbl.arr.size      = nr;
    ovl_tbl.vt_ptr        = &ovl_tbl.vtbl;
    ovl_tbl.vtbl          = g_w3o.va_ovl_vtbl;
    ovl_tbl.vt_data       = sc.ovl;
    ovl_tbl.vt_size       = nr;
    ovl_tbl.vt_cap        = nr;
    g_w3o.fn_dbdaa0(ship, &ovl_tbl);

    // 2. Run Eco_ShipUpkeepT5 (0x017f8240) into self-cleared TLS scratch slab
    g_w3o.fn_t5_upkeep(static_cast<uint8_t*>(ship) + 0x510u, &sc.tbl, kFixedPointOne);

    // Safety guard in case Eco_ShipUpkeepT5 ever resized a buffer unexpectedly
    if (!sc.headers_intact(nr, nb)) {
        ++st->eco_t5_fallbacks;
        sc.release();
        g_w3o.orig_eco_calc_one(ship, a2, ship_type, out_table);
        return;
    }

    // 3. Zero overlapping resources across top + buckets (matching 0x1417d7197..0x1417d7229)
    clear_overlap_in_scratch(sc, nr, nb, &st->eco_t5_ovl_zeroed);

    // 4. Optional bit-exact shadow verification against vanilla orig_eco_calc_one
    if (g_w3o.verify_enabled) {
        verify_t5_against_vanilla(ship, a2, ship_type, dst, sc, nr, nb, st);
    }

    // 5. Fused AVX2 zero-skip & self-clearing lock xadd flush into out_table
    const bool use_avx2 = g_w3o.has_avx2;
    const int32_t dtop_n = dst->top_size;
    uint64_t added_top = 0;
    uint64_t added_bkt = 0;
    uint64_t scanned   = 0;

    if (dtop_n > 0 && dst->top_data) {
        const int32_t n = (dtop_n < nr) ? dtop_n : nr;
        added_top = flush_slice_skip_zero_and_clear(dst->top_data, sc.slab, n, use_avx2);
        scanned += static_cast<uint64_t>(n);
        for (int32_t i = n; i < nr; ++i) sc.slab[i] = 0;
    } else {
        for (int32_t i = 0; i < nr; ++i) sc.slab[i] = 0;
    }

    if (nb > 0 && dst->buckets) {
        for (int32_t b = 0; b < nb; ++b) {
            const int32_t bn = dst->buckets[b].size;
            int64_t* const sdata = sc.bkts[b].arr.data;
            if (bn > 0 && dst->buckets[b].data) {
                const int32_t n = (bn < nr) ? bn : nr;
                added_bkt += flush_slice_skip_zero_and_clear(dst->buckets[b].data, sdata, n, use_avx2);
                scanned += static_cast<uint64_t>(n);
                for (int32_t i = n; i < nr; ++i) sdata[i] = 0;
            } else {
                for (int32_t i = 0; i < nr; ++i) sdata[i] = 0;
            }
        }
    }

    ++st->eco_t5_fast;
    st->eco_t5_xadd_top   += added_top;
    st->eco_t5_xadd_bkt   += added_bkt;
    st->eco_t5_slots_scan += scanned;
}

// ============================================================================
// bit 2 (0x04): Eco_T5_LockXadd (0x017d7520) -> skip-zero lock xadd
// ============================================================================
void __fastcall hk_eco_t5_lock_xadd(void* dst_ptr, const void* src_ptr) {
    ThreadStats* const st = get_stats_tls();
    ++st->lock_calls;

    if (!dst_ptr || !src_ptr) {
        if (g_w3o.orig_eco_t5_lock) g_w3o.orig_eco_t5_lock(dst_ptr, src_ptr);
        return;
    }

    const auto* const dst = static_cast<const EcoDstTable*>(dst_ptr);
    const auto* const src = static_cast<const EcoSrcTable*>(src_ptr);

    uint64_t done = 0;
    uint64_t skip = 0;

    const int32_t top_n = dst->top_size;
    if (top_n > 0 && dst->top_data && src->top.self_ptr && src->top.self_ptr->data) {
        const int64_t* const svals = src->top.self_ptr->data;
        int64_t* const dvals = dst->top_data;
        for (int32_t i = 0; i < top_n; ++i) {
            const int64_t v = svals[i];
            if (v != 0) {
                _InterlockedExchangeAdd64(dvals + i, v);
                ++done;
            } else {
                ++skip;
            }
        }
    }

    const int32_t nb = dst->bkt_size;
    if (nb > 0 && dst->buckets && src->buckets.data) {
        for (int32_t b = 0; b < nb; ++b) {
            const int32_t bn = dst->buckets[b].size;
            if (bn <= 0 || !dst->buckets[b].data) continue;
            const EcoSrcBucket& sb = src->buckets.data[b];
            if (!sb.self_ptr || !sb.self_ptr->data) continue;
            const int64_t* const svals = sb.self_ptr->data;
            int64_t* const dvals = dst->buckets[b].data;
            for (int32_t i = 0; i < bn; ++i) {
                const int64_t v = svals[i];
                if (v != 0) {
                    _InterlockedExchangeAdd64(dvals + i, v);
                    ++done;
                } else {
                    ++skip;
                }
            }
        }
    }

    st->lock_xadd_done += done;
    st->lock_xadd_skip += skip;
}

} // namespace

uint32_t parse_mask_str(const wchar_t* s) noexcept {
    if (!s) return 0u;
    while (*s == L' ' || *s == L'\t') ++s;
    if (*s == L'\0') return 0u;
    if (_wcsicmp(s, L"0") == 0 || _wcsicmp(s, L"off") == 0 || _wcsicmp(s, L"false") == 0) return 0u;
    if (_wcsicmp(s, L"all") == 0 || _wcsicmp(s, L"on") == 0 || _wcsicmp(s, L"true") == 0) return kAllMask;
    wchar_t* endp = nullptr;
    const unsigned long v = std::wcstoul(s, &endp, 0);
    if (endp == s) return 0u;
    return static_cast<uint32_t>(v) & kAllMask;
}

OptModuleResult init_opt_wave3(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "wave3";

    wchar_t env_buf[64] = {};
    const DWORD len = GetEnvironmentVariableW(kEnvMask, env_buf, 64);
    const uint32_t req_mask = (len > 0 && len < 64) ? parse_mask_str(env_buf) : 0u;
    if (req_mask == 0u) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (%ls=0)", kEnvMask);
        return res;
    }

    g_w3o = State{};
    g_w3o.exe_base       = ctx.exe_base;
    g_w3o.log_fn         = ctx.log_fn;
    g_w3o.enabled        = true;
    g_w3o.test_mode      = false;
    g_w3o.requested_mask = req_mask;
    g_w3o.verify_enabled = mts_env_bool(kEnvVerify, false);
    g_w3o.timing_enabled = mts_env_bool(kEnvTiming, false);
    g_w3o.has_avx2       = detect_avx2();
    g_w3o.tls_idx        = TlsAlloc();
    g_tls_count.store(0u, std::memory_order_relaxed);
    g_verify_failed.store(false, std::memory_order_relaxed);
    g_verify_logs.store(0u, std::memory_order_relaxed);
    std::memset(g_tls_slots, 0, sizeof(g_tls_slots));

    g_w3o.fn_dbdaa0    = reinterpret_cast<EcoDbdaa0Fn>(ctx.exe_base + kRvaEcoT5Dbdaa0);
    g_w3o.fn_t5_upkeep = reinterpret_cast<EcoT5UpkeepFn>(ctx.exe_base + kRvaEcoT5Upkeep);
    g_w3o.va_bkt_vtbl  = ctx.exe_base + kRvaEcoBktVtbl;
    g_w3o.va_alloc_ptr = ctx.exe_base + kRvaEcoAllocPtr;
    g_w3o.va_ovl_vtbl  = ctx.exe_base + kRvaEcoOvlVtbl;

    uint32_t ok = 0;
    uint32_t fail = 0;
    uint32_t active = 0;

    if ((req_mask & kBitAiC83590Scope) != 0u) {
        if (mts_install_detour(
                "W3_AI_c83590_Scope",
                ctx.exe_base + kRvaAiC83590,
                reinterpret_cast<void*>(&hk_ai_c83590),
                reinterpret_cast<void**>(&g_w3o.orig_ai_c83590),
                kSigAiC83590, sizeof(kSigAiC83590))) {
            ++ok; active |= kBitAiC83590Scope;
        } else {
            ++fail;
        }
    }
    if ((req_mask & kBitEcoT5Scratch) != 0u) {
        if (mts_install_detour(
                "W3_Eco_CalcOneShip_T5",
                ctx.exe_base + kRvaEcoCalcOneShip,
                reinterpret_cast<void*>(&hk_eco_calc_one_ship),
                reinterpret_cast<void**>(&g_w3o.orig_eco_calc_one),
                kSigEcoCalcOneShip, sizeof(kSigEcoCalcOneShip))) {
            ++ok; active |= kBitEcoT5Scratch;
        } else {
            ++fail;
        }
    }
    if ((req_mask & kBitEcoT5SkipZero) != 0u) {
        if (mts_install_detour(
                "W3_Eco_T5_LockXadd",
                ctx.exe_base + kRvaEcoT5LockXadd,
                reinterpret_cast<void*>(&hk_eco_t5_lock_xadd),
                reinterpret_cast<void**>(&g_w3o.orig_eco_t5_lock),
                kSigEcoT5LockXadd, sizeof(kSigEcoT5LockXadd))) {
            ++ok; active |= kBitEcoT5SkipZero;
        } else {
            ++fail;
        }
    }

    g_w3o.active_mask  = active;
    g_w3o.hooks_ok     = ok;
    g_w3o.hooks_failed = fail;
    g_w3o.installed    = (ok > 0);

    res.enabled      = true;
    res.installed    = g_w3o.installed;
    res.hooks_ok     = ok;
    res.hooks_failed = fail;
    std::snprintf(res.summary, sizeof(res.summary),
                  "mask=0x%x/0x%x avx2=%d verify=%d hooks=%u/%u",
                  active, req_mask, g_w3o.has_avx2 ? 1 : 0,
                  g_w3o.verify_enabled ? 1 : 0, ok, ok + fail);
    return res;
}

StatsSnapshot get_stats() noexcept {
    StatsSnapshot s{};
    s.enabled        = g_w3o.enabled;
    s.installed      = g_w3o.installed;
    s.verify_enabled = g_w3o.verify_enabled;
    s.timing_enabled = g_w3o.timing_enabled;
    s.requested_mask = g_w3o.requested_mask;
    s.active_mask    = g_w3o.active_mask;
    s.hooks_ok       = g_w3o.hooks_ok;
    s.hooks_failed   = g_w3o.hooks_failed;

    const uint32_t n = g_w3o.test_mode ? 1u : g_tls_count.load(std::memory_order_acquire);
    const uint32_t lim = (n < kMaxTlsSlots) ? n : static_cast<uint32_t>(kMaxTlsSlots);
    for (uint32_t i = 0; i < lim; ++i) {
        const auto& t = g_tls_slots[i];
        s.ai_calls          += t.ai_calls;
        s.ai_scopes_entered += t.ai_scopes_entered;
        s.ai_country_miss   += t.ai_country_miss;
        s.eco_calls         += t.eco_calls;
        s.eco_t5_fast       += t.eco_t5_fast;
        s.eco_t5_early_out  += t.eco_t5_early_out;
        s.eco_t5_fallbacks  += t.eco_t5_fallbacks;
        s.eco_t5_xadd_top   += t.eco_t5_xadd_top;
        s.eco_t5_xadd_bkt   += t.eco_t5_xadd_bkt;
        s.eco_t5_ovl_zeroed += t.eco_t5_ovl_zeroed;
        s.eco_t5_slots_scan += t.eco_t5_slots_scan;
        s.lock_calls        += t.lock_calls;
        s.lock_xadd_done    += t.lock_xadd_done;
        s.lock_xadd_skip    += t.lock_xadd_skip;
        s.verify_checks     += t.verify_checks;
        s.verify_mismatches += t.verify_mismatches;
    }
    return s;
}

void shutdown_opt_wave3(bool /*process_terminating*/) {
    if (!g_w3o.enabled) return;
    if (g_w3o.log_fn) {
        const StatsSnapshot s = get_stats();
        g_w3o.log_fn(
            "[opt_wave3] shutdown: mask=0x%x verify=%d "
            "ai(calls=%llu,scoped=%llu,cmiss=%llu) "
            "eco(calls=%llu,t5_fast=%llu,early=%llu,fb=%llu,scan=%llu,xadd_top=%llu,xadd_bkt=%llu,ovl=%llu) "
            "lock(calls=%llu,done=%llu,skip=%llu) v=%llu/%llu",
            s.active_mask, s.verify_enabled ? 1 : 0,
            static_cast<unsigned long long>(s.ai_calls),
            static_cast<unsigned long long>(s.ai_scopes_entered),
            static_cast<unsigned long long>(s.ai_country_miss),
            static_cast<unsigned long long>(s.eco_calls),
            static_cast<unsigned long long>(s.eco_t5_fast),
            static_cast<unsigned long long>(s.eco_t5_early_out),
            static_cast<unsigned long long>(s.eco_t5_fallbacks),
            static_cast<unsigned long long>(s.eco_t5_slots_scan),
            static_cast<unsigned long long>(s.eco_t5_xadd_top),
            static_cast<unsigned long long>(s.eco_t5_xadd_bkt),
            static_cast<unsigned long long>(s.eco_t5_ovl_zeroed),
            static_cast<unsigned long long>(s.lock_calls),
            static_cast<unsigned long long>(s.lock_xadd_done),
            static_cast<unsigned long long>(s.lock_xadd_skip),
            static_cast<unsigned long long>(s.verify_checks),
            static_cast<unsigned long long>(s.verify_mismatches));
    }
    g_w3o.enabled = false;
}

void append_opt_wave3_json(char* buf, size_t buf_cap, size_t* pos) {
    const StatsSnapshot s = get_stats();
    mts_json_appendf(
        buf, buf_cap, pos,
        "{\"enabled\":%s,\"active_mask\":%u,\"verify\":%s,"
        "\"ai_calls\":%llu,\"ai_scopes\":%llu,"
        "\"eco_calls\":%llu,\"eco_t5_fast\":%llu,\"eco_t5_xadd_top\":%llu,\"eco_t5_xadd_bkt\":%llu,"
        "\"eco_t5_slots_scan\":%llu,\"lock_done\":%llu,\"lock_skip\":%llu,"
        "\"verify_checks\":%llu,\"verify_mismatches\":%llu}",
        s.enabled ? "true" : "false", s.active_mask, s.verify_enabled ? "true" : "false",
        static_cast<unsigned long long>(s.ai_calls),
        static_cast<unsigned long long>(s.ai_scopes_entered),
        static_cast<unsigned long long>(s.eco_calls),
        static_cast<unsigned long long>(s.eco_t5_fast),
        static_cast<unsigned long long>(s.eco_t5_xadd_top),
        static_cast<unsigned long long>(s.eco_t5_xadd_bkt),
        static_cast<unsigned long long>(s.eco_t5_slots_scan),
        static_cast<unsigned long long>(s.lock_xadd_done),
        static_cast<unsigned long long>(s.lock_xadd_skip),
        static_cast<unsigned long long>(s.verify_checks),
        static_cast<unsigned long long>(s.verify_mismatches));
}

// ============================================================================
// Hermetic Unit-Test Harness
// ============================================================================
void configure_test_harness(const TestHarnessConfig& cfg) noexcept {
    g_w3o = State{};
    g_w3o.enabled           = true;
    g_w3o.installed         = true;
    g_w3o.test_mode         = true;
    g_w3o.active_mask       = cfg.active_mask;
    g_w3o.requested_mask    = cfg.active_mask;
    g_w3o.verify_enabled    = cfg.verify_enabled;
    g_w3o.has_avx2          = cfg.has_avx2;
    g_w3o.test_num_res      = cfg.num_resources;
    g_w3o.test_debug_byte   = cfg.debug_byte;
    g_w3o.orig_ai_c83590    = cfg.orig_ai_c83590;
    g_w3o.orig_eco_calc_one = cfg.orig_eco_calc_one;
    g_w3o.orig_eco_t5_lock  = cfg.orig_eco_t5_lock;
    g_w3o.fn_dbdaa0         = cfg.fn_dbdaa0;
    g_w3o.fn_t5_upkeep      = cfg.fn_t5_upkeep;
    g_w3o.test_country_pool = cfg.country_pool;
    g_w3o.test_country_null = cfg.country_null;
    g_w3o.test_enter_scope  = cfg.enter_scope;
    g_w3o.test_leave_scope  = cfg.leave_scope;
    g_w3o.va_bkt_vtbl       = 0x11111111ULL;
    g_w3o.va_alloc_ptr      = 0x22222222ULL;
    g_w3o.va_ovl_vtbl       = 0x33333333ULL;
    g_w3o.tls_idx           = TLS_OUT_OF_INDEXES;
    g_tls_count.store(0u, std::memory_order_relaxed);
    g_verify_failed.store(false, std::memory_order_relaxed);
    g_verify_logs.store(0u, std::memory_order_relaxed);
    std::memset(g_tls_slots, 0, sizeof(g_tls_slots));
}

void reset_test_harness() noexcept {
    get_t5_scratch().release();
    g_w3o = State{};
    g_tls_count.store(0u, std::memory_order_relaxed);
    g_verify_failed.store(false, std::memory_order_relaxed);
    std::memset(g_tls_slots, 0, sizeof(g_tls_slots));
}

void test_ai_c83590(void* ai_obj, void* a2, void* a3, void* a4) {
    hk_ai_c83590(ai_obj, a2, a3, a4);
}

void test_eco_calc_one_ship(void* ship, void* a2, void* ship_type, void* out_table) {
    hk_eco_calc_one_ship(ship, a2, ship_type, out_table);
}

void test_eco_t5_lock_xadd(void* dst_table, const void* src_table) {
    hk_eco_t5_lock_xadd(dst_table, src_table);
}

} // namespace mts::wave3
