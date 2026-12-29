#include "month_edge_diag.h"
#include "daily_boundary.h"
#include "history_audit.h"
#include <new>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <intrin.h>

namespace mts {

namespace {

struct MeShadowFrame {
    uintptr_t orig_ret_addr   = 0;
    uintptr_t entry_rsp       = 0;
    uint64_t  begin_qpc       = 0;
    uint64_t  snap_mod_qpc    = 0;
    uint64_t  snap_pop_calls  = 0;
    uint64_t  snap_sub_qpc[3]   = {};
    uint64_t  snap_sub_calls[3] = {};
    uint64_t  snap_cnt_3d7be0   = 0;
    uint32_t  snap_mod_calls  = 0;
    uint32_t  snap_del_calls  = 0;
    uint32_t  caller_rva      = 0;
    uint32_t  enclosing_mask  = 0;
    uint16_t  stage_id        = 0;
    uint16_t  depth_in_stage  = 0;
};

struct MeNodeClassBucket {
    uint32_t owner_vt_rva = 0;
    uint32_t node_vt_rva  = 0;
    uint32_t calls        = 0;
    uint32_t unchanged    = 0;
    uint32_t empty_both   = 0;
    uint32_t used         = 0;
    uint64_t cpu_qpc      = 0;
    uint64_t ids_sum      = 0;
};

#pragma warning(push)
#pragma warning(disable: 4324)
struct alignas(64) MeThreadSlot {
    std::atomic<uint32_t> tid{0};
    uint32_t shadow_depth     = 0;
    uint32_t shadow_overflows = 0;
    uint32_t stale_unwinds    = 0;

    uint16_t stage_depth[12]  = {}; // indexed by MeStageId (0..10)
    uint32_t stage_mask       = 0;

    // Monotonic per-thread counters for nested attribution across recursion
    uint32_t modnode_calls    = 0;
    uint32_t delayed_calls    = 0;
    uint64_t modnode_qpc      = 0;
    uint64_t popmod_calls_all = 0;

    // MEDG v2 A3 cumulative sub-stage counters for CountryDaily7c2070 (0=7b73b0, 1=7e2f20, 2=71d9e0)
    uint64_t sub_qpc[3]       = {};
    uint64_t sub_calls[3]     = {};
    uint64_t cnt_3d7be0       = 0;

    // Per-thread active ModNodeUpdate attribution (written strictly by owning thread,
    // read by main thread only after CModifierNodeManager::Update barrier completes).
    std::atomic<uint32_t> pop_seq{0};
    uint32_t pop_calls        = 0;
    uint32_t pop_elided       = 0;
    uint64_t pop_qpc          = 0;

    std::atomic<uint32_t> collect_seq{0};
    uint64_t collect_total    = 0;

    // MEDG v2 A2 per-thread EnsureUpdated class buckets (drained on cb_modnode_exit after join)
    std::atomic<uint32_t> node_seq{0};
    MeNodeClassBucket node_buckets[kMeNodeClassBuckets] = {};

    // MEDG v2.1 A2 per-thread owner->vt[2] class buckets (keyed by owner_vt_rva, delegate_rva)
    std::atomic<uint32_t> vt2_seq{0};
    MeNodeClassBucket vt2_buckets[kMeVt2ClassBuckets] = {};
    history_audit::Counts history[kMeVt2ClassBuckets]{};
    uint32_t historyOrdinal = 0;

    // Diagnostic counters for 0x002d26e0 skipped entries while active flush running
    uint64_t ensure_calls_active = 0;
    uint64_t ensure_dirty_zero   = 0;
    uint64_t ensure_node_invalid = 0;

    // Per-thread empty-skip accumulators (zero cross-core RFO!)
    uint64_t empty_tls_skips  = 0;
    uint64_t empty_main_skips = 0;

    // Per-thread outer ModNodeUpdate stack (supports hypothetical reentry safely)
    struct ModFrame {
        uint64_t begin_qpc    = 0;
        uint32_t seq          = 0;
        uint32_t caller_rva   = 0;
        uint32_t epoch_before = 0;
        uint32_t stage_mask   = 0;
        uint8_t  f988_before  = 0;
        uint8_t  f989_before  = 0;
        uint8_t  pad[2]       = {};
    } mod_stack[8] = {};
    uint32_t mod_depth = 0;

    struct DelayedFrame {
        uint64_t begin_qpc      = 0;
        uint64_t snap_mod_qpc   = 0;
        uint64_t snap_pop_calls = 0;
        uint32_t snap_mod_calls = 0;
        uint32_t caller_rva     = 0;
        uint32_t stage_mask     = 0;
    } del_stack[16] = {};
    uint32_t del_depth = 0;

    MeShadowFrame shadow_stack[kMeMaxShadowDepth] = {};
};
#pragma warning(pop)

struct MeOuterHookState {
    uint32_t   rva      = 0;
    MeStageId  stage_id = MeStageId::None;
    HookRecord record{};
};

struct MePrevNodeHash {
    uint64_t observation = 0;
    std::atomic<uint32_t> stamp{0}; // odd=writing, even=stable
    uint32_t  last_seq  = 0;
    uintptr_t node_ptr  = 0;
    uint64_t  h0        = 0;
    uint64_t  h1        = 0;
    int32_t   ids_size  = 0;
    int32_t   vals_size = 0;
};

struct MeGlobalState {
    bool             enabled               = false;
    bool             installed             = false;
    bool             outer_hooks_active    = false;
    bool             node_diag_active      = false;
    bool             ensure_updated_hooked = false;
    bool             inner_7c_hooks_active = false;
    bool             vt2_hooks_active      = false;
    bool             flushed_ok            = false;
    uintptr_t        exe_base              = 0;
    uint32_t         exe_size              = 0;
    uint64_t         qpc_freq              = 1;
    uint64_t         min_qpc               = 0;
    uint32_t         min_us                = 1000;
    uint32_t         collect_min           = 64;
    uint32_t         hooks_ok              = 0;
    uint32_t         hooks_failed          = 0;
    uint32_t         hooks_skipped         = 0;
    DWORD            tls_idx               = TLS_OUT_OF_INDEXES;
    wchar_t          out_path[MAX_PATH]    = {};
    MtLogFn          log_fn                = nullptr;

    MeEnsureUpdatedFn orig_ensure_updated  = nullptr;
    MeCount3d7be0Fn   orig_count_3d7be0    = nullptr;
    MeVt2RebuildFn    orig_vt2_t_08        = nullptr;
    MeVt2RebuildFn    orig_vt2_t31_t23     = nullptr;
    MeVt2RebuildFn    orig_vt2_t_20        = nullptr;
    MeVt2RebuildFn    orig_vt2_t_30        = nullptr;
    MeVt2RebuildFn    orig_vt2_t32         = nullptr;

    MeOuterHookState outer_hooks[kMeOuterHookCount] = {};
    MonthEdgeRing    ring{};

    std::atomic<uint32_t> slot_count{0};
    std::atomic<uint32_t> next_mod_seq{1};
    std::atomic<uint32_t> dirty_epoch{1};
    std::atomic<uint32_t> first_s5d6_epoch{0};
    std::atomic<uint32_t> first_root_epoch{0};
    std::atomic<uint32_t> last_modnode_seq{0};
    std::atomic<uint64_t> stat_modnode_updates{0};
    std::atomic<uint64_t> stat_collect_batches{0};
    std::atomic<uint64_t> stat_popmod_summaries{0};
    std::atomic<uint64_t> stat_delayed_events{0};
    std::atomic<uint64_t> stat_outer_events{0};
    std::atomic<uint64_t> stat_mark_dirty_roots{0};
    std::atomic<uint64_t> stat_node_class_summaries{0};
    std::atomic<uint64_t> stat_vt2_class_summaries{0};
    std::atomic<uint64_t> stat_sub_stage_summaries{0};

    void reset() noexcept {
        enabled               = false;
        installed             = false;
        outer_hooks_active    = false;
        node_diag_active      = false;
        ensure_updated_hooked = false;
        inner_7c_hooks_active = false;
        vt2_hooks_active      = false;
        flushed_ok            = false;
        exe_base              = 0;
        exe_size              = 0;
        qpc_freq              = 1;
        min_qpc               = 0;
        min_us                = 1000;
        collect_min           = 64;
        hooks_ok              = 0;
        hooks_failed          = 0;
        hooks_skipped         = 0;
        tls_idx               = TLS_OUT_OF_INDEXES;
        out_path[0]           = L'\0';
        log_fn                = nullptr;
        orig_ensure_updated   = nullptr;
        orig_count_3d7be0     = nullptr;
        orig_vt2_t_08         = nullptr;
        orig_vt2_t31_t23      = nullptr;
        orig_vt2_t_20         = nullptr;
        orig_vt2_t_30         = nullptr;
        orig_vt2_t32          = nullptr;
        for (size_t i = 0; i < kMeOuterHookCount; ++i) {
            outer_hooks[i] = MeOuterHookState{};
        }
        ring.release();
        slot_count.store(0u, std::memory_order_relaxed);
        next_mod_seq.store(1u, std::memory_order_relaxed);
        dirty_epoch.store(1u, std::memory_order_relaxed);
        first_s5d6_epoch.store(0u, std::memory_order_relaxed);
        first_root_epoch.store(0u, std::memory_order_relaxed);
        last_modnode_seq.store(0u, std::memory_order_relaxed);
        stat_modnode_updates.store(0u, std::memory_order_relaxed);
        stat_collect_batches.store(0u, std::memory_order_relaxed);
        stat_popmod_summaries.store(0u, std::memory_order_relaxed);
        stat_delayed_events.store(0u, std::memory_order_relaxed);
        stat_outer_events.store(0u, std::memory_order_relaxed);
        stat_mark_dirty_roots.store(0u, std::memory_order_relaxed);
        stat_node_class_summaries.store(0u, std::memory_order_relaxed);
        stat_vt2_class_summaries.store(0u, std::memory_order_relaxed);
        stat_sub_stage_summaries.store(0u, std::memory_order_relaxed);
    }
};

MeGlobalState   g_me{};
MeThreadSlot*   g_me_slots = nullptr;
MePrevNodeHash* g_me_prev_hashes = nullptr;
static_assert(kMePrevHashSlots % history_audit::kWays == 0);
constexpr size_t kAuditSets = kMePrevHashSlots / history_audit::kWays;
history_audit::Set* g_history_sets = nullptr;

inline uint64_t me_qpc_now() noexcept {
    LARGE_INTEGER q{};
    QueryPerformanceCounter(&q);
    return static_cast<uint64_t>(q.QuadPart);
}

inline uint32_t me_stage_bit(MeStageId id) noexcept {
    switch (id) {
        case MeStageId::MonthlyUpdate:        return kMeStageMaskMonthly;
        case MeStageId::EcoUnitUpdate:        return kMeStageMaskEcoUnit;
        case MeStageId::CountryMonthlyUpdate: return kMeStageMaskCountryMonthly;
        case MeStageId::OnActionFire:         return kMeStageMaskOnActionFire;
        case MeStageId::CountryDaily7c2070:   return kMeStageMaskCountry7c2070;
        case MeStageId::DelayedEvents:        return kMeStageMaskDelayedEvents;
        case MeStageId::ModNodeUpdate:        return kMeStageMaskModNode;
        case MeStageId::Inner7b73b0:          return kMeStageMaskInner7b73b0;
        case MeStageId::Inner7e2f20:          return kMeStageMaskInner7e2f20;
        case MeStageId::Inner71d9e0:          return kMeStageMaskInner71d9e0;
        default:                              return 0u;
    }
}

inline int me_sub_stage_index(MeStageId id) noexcept {
    switch (id) {
        case MeStageId::Inner7b73b0: return 0;
        case MeStageId::Inner7e2f20: return 1;
        case MeStageId::Inner71d9e0: return 2;
        default:                     return -1;
    }
}

inline uint32_t me_addr_to_rva(uintptr_t addr) noexcept {
    if (!g_me.exe_base || !g_me.exe_size || addr < g_me.exe_base) return 0u;
    const uintptr_t off = addr - g_me.exe_base;
    return (off < static_cast<uintptr_t>(g_me.exe_size)) ? static_cast<uint32_t>(off) : 0u;
}

inline uint32_t me_query_exe_image_size(HMODULE exe_mod, uintptr_t exe_base) noexcept {
    if (!exe_base) {
        exe_base = reinterpret_cast<uintptr_t>(exe_mod);
    }
    if (!exe_base) return 0u;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe_base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0u;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(exe_base + static_cast<uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0u;
    return nt->OptionalHeader.SizeOfImage;
}

inline MeThreadSlot* me_get_thread_slot() noexcept {
    if (!g_me_slots || g_me.tls_idx == TLS_OUT_OF_INDEXES) return nullptr;
    auto* slot = static_cast<MeThreadSlot*>(TlsGetValue(g_me.tls_idx));
    if (slot) return slot;

    const DWORD cur_tid = GetCurrentThreadId();
    const uint32_t idx = g_me.slot_count.fetch_add(1u, std::memory_order_acq_rel);
    if (idx >= kMeMaxThreads) {
        return nullptr;
    }
    slot = &g_me_slots[idx];
    slot->tid.store(cur_tid, std::memory_order_release);
    TlsSetValue(g_me.tls_idx, slot);
    return slot;
}

inline void me_stage_push(MeThreadSlot* slot, MeStageId id) noexcept {
    const size_t idx = static_cast<size_t>(id);
    if (idx < _countof(slot->stage_depth)) {
        if (slot->stage_depth[idx]++ == 0u) {
            slot->stage_mask |= me_stage_bit(id);
        }
    }
}

inline void me_stage_pop(MeThreadSlot* slot, MeStageId id) noexcept {
    const size_t idx = static_cast<size_t>(id);
    if (idx < _countof(slot->stage_depth) && slot->stage_depth[idx] > 0u) {
        if (--slot->stage_depth[idx] == 0u) {
            slot->stage_mask &= ~me_stage_bit(id);
        }
    }
}

inline uint8_t me_safe_read_flag(const void* mgr, size_t off) noexcept {
    if (!mgr) return 0u;
    return *(static_cast<const uint8_t*>(mgr) + off);
}

inline void me_logf(const char* fmt, ...) noexcept {
    if (!g_me.log_fn) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_me.log_fn("%s", buf);
}

inline void me_build_default_out_path(HMODULE dll_mod, wchar_t* out, size_t cap) noexcept {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    wchar_t mod_path[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(dll_mod, mod_path, static_cast<DWORD>(_countof(mod_path)));
    if (len == 0 || len >= _countof(mod_path)) {
        wcsncpy_s(out, cap, L"month_edge_diag.bin", _TRUNCATE);
        return;
    }
    wchar_t* slash = std::wcsrchr(mod_path, L'\\');
    wchar_t* fslash = std::wcsrchr(mod_path, L'/');
    if (fslash && (!slash || fslash > slash)) slash = fslash;
    constexpr const wchar_t kName[] = L"month_edge_diag.bin";
    constexpr size_t kNameLen = (sizeof(kName) / sizeof(kName[0])) - 1u;
    wchar_t* dst = slash ? (slash + 1) : mod_path;
    const size_t prefix = static_cast<size_t>(dst - mod_path);
    if (prefix + kNameLen + 1u < cap) {
        std::wmemcpy(out, mod_path, prefix);
        std::wmemcpy(out + prefix, kName, kNameLen + 1u);
    } else {
        wcsncpy_s(out, cap, kName, _TRUNCATE);
    }
}

uint32_t cb_modnode_enter(void* mgr, uintptr_t caller_addr, uint32_t epoch_before) noexcept {
    if (!g_me.enabled) return 0u;
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return 0u;
    const uint32_t seq = g_me.next_mod_seq.fetch_add(1u, std::memory_order_relaxed);
    const uint32_t safe_seq = (seq == 0u) ? g_me.next_mod_seq.fetch_add(1u, std::memory_order_relaxed) : seq;

    if (slot->mod_depth < _countof(slot->mod_stack)) {
        auto& mf = slot->mod_stack[slot->mod_depth];
        mf.begin_qpc    = me_qpc_now();
        mf.seq          = safe_seq;
        mf.caller_rva   = me_addr_to_rva(caller_addr);
        mf.epoch_before = epoch_before;
        mf.stage_mask   = slot->stage_mask;
        mf.f988_before  = me_safe_read_flag(mgr, month_edge_rva::kModMgrTrackDirtyOff);
        mf.f989_before  = me_safe_read_flag(mgr, month_edge_rva::kModMgrFlushGuardOff);
    }
    ++slot->mod_depth;
    me_stage_push(slot, MeStageId::ModNodeUpdate);
    if (slot->mod_depth == 1u) {
        g_mts_me_active_modnode_seq.store(safe_seq, std::memory_order_release);
    }
    return safe_seq;
}

void cb_modnode_exit(uint32_t seq, void* mgr, uint32_t epoch_after) noexcept {
    const uint64_t end_qpc = me_qpc_now();
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot || slot->mod_depth == 0u) return;

    const uint32_t depth = slot->mod_depth;
    --slot->mod_depth;
    me_stage_pop(slot, MeStageId::ModNodeUpdate);

    if (slot->mod_depth == 0u) {
        g_mts_me_active_modnode_seq.store(0u, std::memory_order_release);
        g_me.last_modnode_seq.store(seq, std::memory_order_release);
        uint32_t next_ep = g_me.dirty_epoch.fetch_add(1u, std::memory_order_acq_rel) + 1u;
        if (next_ep == 0u) {
            g_me.dirty_epoch.fetch_add(1u, std::memory_order_acq_rel);
        }
    }

    if (slot->mod_depth >= _countof(slot->mod_stack)) return;
    const auto& mf = slot->mod_stack[slot->mod_depth];
    const uint64_t dur = (end_qpc >= mf.begin_qpc) ? (end_qpc - mf.begin_qpc) : 0u;
    ++slot->modnode_calls;
    slot->modnode_qpc += dur;

    uint32_t total_pop_calls  = 0u;
    uint32_t total_pop_elided = 0u;
    uint64_t total_pop_qpc    = 0u;
    uint64_t total_collected  = 0u;

    const bool emit_upd = (dur >= g_me.min_qpc);
    if (emit_upd && g_me_slots) {
        uint32_t nslots = g_me.slot_count.load(std::memory_order_acquire);
        if (nslots > kMeMaxThreads) nslots = static_cast<uint32_t>(kMeMaxThreads);
        for (uint32_t i = 0; i < nslots; ++i) {
            const MeThreadSlot& ts = g_me_slots[i];
            const uint32_t tid = ts.tid.load(std::memory_order_acquire);
            if (tid == 0u) continue;
            if (ts.collect_seq.load(std::memory_order_acquire) == seq) {
                total_collected += ts.collect_total;
            }
            if (ts.pop_seq.load(std::memory_order_acquire) == seq && ts.pop_calls > 0u) {
                total_pop_calls  += ts.pop_calls;
                total_pop_elided += ts.pop_elided;
                total_pop_qpc    += ts.pop_qpc;

                MonthEdgeRecord pr{};
                pr.begin_qpc = mf.begin_qpc;
                pr.end_qpc   = end_qpc;
                pr.aux0      = ts.pop_qpc;
                pr.tid       = tid;
                pr.seq       = seq;
                pr.count_a   = ts.pop_calls;
                pr.count_b   = ts.pop_elided;
                pr.kind      = static_cast<uint16_t>(MeRecordKind::PopModSummary);
                pr.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
                if (g_me.ring.push(pr)) {
                    g_me.stat_popmod_summaries.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            if (g_me.node_diag_active && ts.node_seq.load(std::memory_order_acquire) == seq) {
                for (size_t b = 0; b < kMeNodeClassBuckets; ++b) {
                    const MeNodeClassBucket& bk = ts.node_buckets[b];
                    if (bk.used == 0u || bk.calls == 0u) continue;
                    MonthEdgeRecord nr{};
                    nr.begin_qpc = mf.begin_qpc;
                    nr.end_qpc   = end_qpc;
                    nr.aux0      = bk.cpu_qpc;
                    nr.aux1      = bk.ids_sum;
                    nr.tid       = tid;
                    nr.seq       = seq;
                    nr.rva       = bk.owner_vt_rva;
                    nr.meta      = bk.node_vt_rva;
                    nr.count_a   = bk.calls;
                    nr.count_b   = bk.unchanged;
                    nr.kind      = static_cast<uint16_t>(MeRecordKind::NodeClassSummary);
                    nr.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
                    nr.reserved  = bk.empty_both;
                    if (g_me.ring.push(nr)) {
                        g_me.stat_node_class_summaries.fetch_add(1u, std::memory_order_relaxed);
                    }
                }
            }
            if (g_me.node_diag_active && ts.vt2_seq.load(std::memory_order_acquire) == seq) {
                for (size_t b = 0; b < kMeVt2ClassBuckets; ++b) {
                    const MeNodeClassBucket& bk = ts.vt2_buckets[b];
                    if (bk.used == 0u || bk.calls == 0u) continue;
                    MonthEdgeRecord vr{};
                    vr.begin_qpc = mf.begin_qpc;
                    vr.end_qpc   = end_qpc;
                    vr.aux0      = bk.cpu_qpc;
                    vr.aux1      = bk.ids_sum;
                    vr.tid       = tid;
                    vr.seq       = seq;
                    vr.rva       = bk.owner_vt_rva;
                    vr.meta      = bk.node_vt_rva; // stores delegate_rva ([owner+0x10])
                    vr.count_a   = bk.calls;
                    vr.count_b   = bk.unchanged;   // unchanged vs previous flush
                    vr.kind      = static_cast<uint16_t>(MeRecordKind::Vt2ClassSummary);
                    vr.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
                    vr.reserved  = bk.empty_both;  // first_seen count
                    if (g_me.ring.push(vr)) {
                        g_me.stat_vt2_class_summaries.fetch_add(1u, std::memory_order_relaxed);
                    }
                    if (g_history_sets) {
                        const auto& h = ts.history[b];
                        MonthEdgeRecord rec = vr;
                        rec.kind = static_cast<uint16_t>(MeRecordKind::HistorySet);
                        rec.aux0 = history_audit::pack(h.same, h.different);
                        rec.aux1 = history_audit::pack(h.cold, h.collision);
                        rec.count_a = h.repeated;
                        rec.count_b = h.busy;
                        rec.reserved = h.invalid;
                        (void)g_me.ring.push(rec);
                        rec.kind = static_cast<uint16_t>(MeRecordKind::HistoryOverlap);
                        rec.aux0 = history_audit::pack(h.oldCold, h.oldCollision);
                        rec.aux1 = history_audit::pack(h.oldBusy, h.oldRepeat);
                        rec.count_a = h.recovered;
                        rec.count_b = h.recoveredDifferent;
                        rec.reserved = h.conflicts;
                        (void)g_me.ring.push(rec);
                        rec.kind = static_cast<uint16_t>(MeRecordKind::HistoryLineage);
                        rec.aux0 = history_audit::pack(h.older, h.newer);
                        rec.aux1 = history_audit::pack(h.other, h.olderDiff);
                        rec.count_a = h.newerDiff;
                        rec.count_b = h.otherDiff;
                        rec.reserved = h.identicalDiff;
                        (void)g_me.ring.push(rec);
                    }
                }
            }
        }
    }

    if (emit_upd) {
        const uint8_t f988_after = me_safe_read_flag(mgr, month_edge_rva::kModMgrTrackDirtyOff);
        const uint8_t f989_after = me_safe_read_flag(mgr, month_edge_rva::kModMgrFlushGuardOff);
        MonthEdgeRecord rec{};
        rec.begin_qpc = mf.begin_qpc;
        rec.end_qpc   = end_qpc;
        rec.aux0      = static_cast<uint64_t>(total_pop_calls) |
                        (static_cast<uint64_t>(total_pop_elided) << 32);
        rec.aux1      = total_pop_qpc;
        rec.tid       = slot->tid.load(std::memory_order_relaxed);
        rec.seq       = seq;
        rec.rva       = mf.caller_rva;
        rec.meta      = me_pack_modnode_meta(
                            mf.stage_mask,
                            mf.f988_before, f988_after,
                            mf.f989_before, f989_after,
                            depth);
        rec.count_a   = mf.epoch_before;
        rec.count_b   = epoch_after;
        rec.kind      = static_cast<uint16_t>(MeRecordKind::ModNodeUpdate);
        rec.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
        rec.reserved  = (total_collected > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<uint32_t>(total_collected);
        if (g_me.ring.push(rec)) {
            g_me.stat_modnode_updates.fetch_add(1u, std::memory_order_relaxed);
        }
    }
}

void cb_collect_dirty(
    uint32_t seq, uint32_t type_idx, uint32_t extracted, uint32_t collected,
    uint64_t key_xor64, uint64_t key_sum64, uintptr_t first_vtable_ptr,
    uint64_t begin_qpc, uint64_t end_qpc) noexcept
{
    if (!g_me.enabled) return;
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;

    if (seq != 0u) {
        if (slot->collect_seq.load(std::memory_order_relaxed) != seq) {
            slot->collect_total = collected;
            slot->collect_seq.store(seq, std::memory_order_release);
        } else {
            slot->collect_total += collected;
        }
    }

    if (extracted < g_me.collect_min && collected < g_me.collect_min) {
        return;
    }

    MonthEdgeRecord rec{};
    rec.begin_qpc = begin_qpc;
    rec.end_qpc   = end_qpc;
    rec.aux0      = key_xor64;
    rec.aux1      = key_sum64;
    rec.tid       = slot->tid.load(std::memory_order_relaxed);
    rec.seq       = seq;
    rec.rva       = me_addr_to_rva(first_vtable_ptr);
    rec.meta      = type_idx;
    rec.count_a   = extracted;
    rec.count_b   = collected;
    rec.kind      = static_cast<uint16_t>(MeRecordKind::CollectDirty);
    rec.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
    rec.reserved  = (first_vtable_ptr != 0u && rec.rva == 0u) ? 1u : 0u; // 1 = vtable outside exe image
    if (g_me.ring.push(rec)) {
        g_me.stat_collect_batches.fetch_add(1u, std::memory_order_relaxed);
    }
}

void cb_empty_skip(bool is_main) noexcept {
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;
    if (is_main) {
        ++slot->empty_main_skips;
    } else {
        ++slot->empty_tls_skips;
    }
}

uint64_t cb_delayed_enter(uintptr_t caller_addr) noexcept {
    if (!g_me.enabled) return 0u;
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return 0u;

    const uint32_t idx = slot->del_depth;
    if (idx < _countof(slot->del_stack)) {
        auto& df = slot->del_stack[idx];
        df.begin_qpc      = me_qpc_now();
        df.snap_mod_qpc   = slot->modnode_qpc;
        df.snap_pop_calls = slot->popmod_calls_all;
        df.snap_mod_calls = slot->modnode_calls;
        df.caller_rva     = me_addr_to_rva(caller_addr);
        df.stage_mask     = slot->stage_mask;
    }
    ++slot->del_depth;
    me_stage_push(slot, MeStageId::DelayedEvents);
    return static_cast<uint64_t>(idx) + 1u;
}

void cb_delayed_exit(uint64_t /*token*/) noexcept {
    const uint64_t end_qpc = me_qpc_now();
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot || slot->del_depth == 0u) return;

    const uint32_t depth = slot->del_depth;
    --slot->del_depth;
    me_stage_pop(slot, MeStageId::DelayedEvents);
    ++slot->delayed_calls;

    if (slot->del_depth >= _countof(slot->del_stack)) return;
    const auto& df = slot->del_stack[slot->del_depth];
    const uint64_t dur = (end_qpc >= df.begin_qpc) ? (end_qpc - df.begin_qpc) : 0u;
    if (dur < g_me.min_qpc) return;

    MonthEdgeRecord rec{};
    rec.begin_qpc = df.begin_qpc;
    rec.end_qpc   = end_qpc;
    rec.aux0      = slot->modnode_qpc - df.snap_mod_qpc;
    rec.aux1      = slot->popmod_calls_all - df.snap_pop_calls;
    rec.tid       = slot->tid.load(std::memory_order_relaxed);
    rec.seq       = 0u;
    rec.rva       = df.caller_rva;
    rec.meta      = df.stage_mask;
    rec.count_a   = slot->modnode_calls - df.snap_mod_calls;
    rec.count_b   = 0u;
    rec.kind      = static_cast<uint16_t>(MeRecordKind::DelayedEvents);
    rec.stage_id  = static_cast<uint16_t>(MeStageId::DelayedEvents);
    rec.reserved  = depth;
    if (g_me.ring.push(rec)) {
        g_me.stat_delayed_events.fetch_add(1u, std::memory_order_relaxed);
    }
}

void cb_popmod_sample(uint32_t seq, uint64_t begin_qpc, uint64_t end_qpc, uint8_t elided) noexcept {
    if (!g_me.enabled || seq == 0u) return;
    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;

    const uint64_t dur = (end_qpc >= begin_qpc) ? (end_qpc - begin_qpc) : 0u;
    ++slot->popmod_calls_all;

    if (slot->pop_seq.load(std::memory_order_relaxed) != seq) {
        slot->pop_calls  = 1u;
        slot->pop_elided = elided ? 1u : 0u;
        slot->pop_qpc    = dur;
        slot->pop_seq.store(seq, std::memory_order_release);
    } else {
        ++slot->pop_calls;
        if (elided) ++slot->pop_elided;
        slot->pop_qpc += dur;
    }
}

void cb_mark_dirty(
    void* mgr, const void* node_ptr, uintptr_t caller_addr,
    uint32_t node_id, uint32_t type_id, uint32_t cat_mask) noexcept
{
    if (!g_me.enabled || !g_me.node_diag_active || !node_ptr) return;

    const uint32_t epoch = g_me.dirty_epoch.load(std::memory_order_relaxed);
    const uint32_t caller_rva = me_addr_to_rva(caller_addr);
    const bool is_direct = (caller_rva != month_edge_rva::kMarkDirtyChildrenRetRva);

    bool emit_first = false;
    bool emit_root  = false;
    if (g_me.first_s5d6_epoch.load(std::memory_order_relaxed) != epoch) {
        uint32_t expected = g_me.first_s5d6_epoch.load(std::memory_order_relaxed);
        while (expected != epoch) {
            if (g_me.first_s5d6_epoch.compare_exchange_weak(
                    expected, epoch, std::memory_order_acq_rel, std::memory_order_relaxed))
            {
                emit_first = true;
                break;
            }
        }
    }
    if (is_direct && g_me.first_root_epoch.load(std::memory_order_relaxed) != epoch) {
        uint32_t expected = g_me.first_root_epoch.load(std::memory_order_relaxed);
        while (expected != epoch) {
            if (g_me.first_root_epoch.compare_exchange_weak(
                    expected, epoch, std::memory_order_acq_rel, std::memory_order_relaxed))
            {
                emit_root = true;
                break;
            }
        }
    }
    if (!emit_first && !emit_root) return;

    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;

    const auto* node = static_cast<const uint8_t*>(node_ptr);
    const uintptr_t node_vt = *reinterpret_cast<const uintptr_t*>(node);
    const uintptr_t mod_vt  = *reinterpret_cast<const uintptr_t*>(node + month_edge_rva::kNodeModOff);
    const void* owner_ptr   = *reinterpret_cast<const void* const*>(node + month_edge_rva::kNodeOwnerOff);
    const uintptr_t owner_vt = owner_ptr ? *reinterpret_cast<const uintptr_t*>(owner_ptr) : 0u;

    const uint32_t node_vt_rva  = me_addr_to_rva(node_vt);
    const uint32_t mod_vt_rva   = me_addr_to_rva(mod_vt);
    const uint32_t owner_vt_rva = me_addr_to_rva(owner_vt);

    uint32_t ptr_flags = 0u;
    if (node_vt != 0u && node_vt_rva == 0u)   ptr_flags |= 1u << 0;
    if (mod_vt != 0u && mod_vt_rva == 0u)     ptr_flags |= 1u << 1;
    if (owner_vt != 0u && owner_vt_rva == 0u) ptr_flags |= 1u << 2;
    if (!owner_ptr)                           ptr_flags |= 1u << 3;

    uint32_t mflags = 0u;
    if (emit_first) mflags |= kMeMarkFlagFirstS5D6;
    if (emit_root)  mflags |= kMeMarkFlagDirectRoot;
    if (me_safe_read_flag(mgr, month_edge_rva::kModMgrDirtyFlagOff) != 0u) {
        mflags |= kMeMarkFlag941AlreadySet;
    }

    MonthEdgeRecord rec{};
    rec.begin_qpc = me_qpc_now();
    rec.end_qpc   = 0u;
    rec.aux0      = static_cast<uint64_t>(owner_vt_rva) | (static_cast<uint64_t>(mod_vt_rva) << 32);
    rec.aux1      = static_cast<uint64_t>(node_vt_rva)  | (static_cast<uint64_t>(cat_mask) << 32);
    rec.tid       = slot->tid.load(std::memory_order_relaxed);
    rec.seq       = epoch;
    rec.rva       = caller_rva;
    rec.meta      = mflags | ((type_id & 0xFFFFu) << 16);
    rec.count_a   = node_id;
    rec.count_b   = g_me.last_modnode_seq.load(std::memory_order_relaxed);
    rec.kind      = static_cast<uint16_t>(MeRecordKind::MarkDirtyRoot);
    rec.stage_id  = static_cast<uint16_t>(MeStageId::ModNodeUpdate);
    rec.reserved  = ptr_flags;
    if (g_me.ring.push(rec)) {
        g_me.stat_mark_dirty_roots.fetch_add(1u, std::memory_order_relaxed);
    }
}

void me_record_ensure_bucket(
    MeThreadSlot* slot,
    uint32_t seq,
    uint32_t owner_vt_rva,
    uint32_t node_vt_rva,
    bool unchanged,
    bool empty_both,
    uint64_t dur_qpc,
    uint64_t after_ids) noexcept
{
    if (slot->node_seq.load(std::memory_order_relaxed) != seq) {
        slot->node_seq.store(0u, std::memory_order_relaxed);
        std::memset(slot->node_buckets, 0, sizeof(slot->node_buckets));
    }

    size_t target = kMeNodeClassBuckets - 1u;
    for (size_t i = 0; i < kMeNodeClassBuckets - 1u; ++i) {
        MeNodeClassBucket& bk = slot->node_buckets[i];
        if (bk.used != 0u && bk.owner_vt_rva == owner_vt_rva && bk.node_vt_rva == node_vt_rva) {
            target = i;
            break;
        }
        if (bk.used == 0u) {
            bk.used         = 1u;
            bk.owner_vt_rva = owner_vt_rva;
            bk.node_vt_rva  = node_vt_rva;
            target = i;
            break;
        }
    }
    MeNodeClassBucket& dst = slot->node_buckets[target];
    if (target == kMeNodeClassBuckets - 1u && dst.used == 0u) {
        dst.used         = 1u;
        dst.owner_vt_rva = 0xFFFFFFFFu;
        dst.node_vt_rva  = 0u;
    }
    ++dst.calls;
    if (unchanged)  ++dst.unchanged;
    if (empty_both) ++dst.empty_both;
    dst.cpu_qpc += dur_qpc;
    dst.ids_sum += after_ids;
    slot->node_seq.store(seq, std::memory_order_release);
}

void __fastcall detour_node_ensure_updated(void* node_ptr) {
    MeEnsureUpdatedFn orig = g_me.orig_ensure_updated;
    if (!orig) return;
    if (!g_me.enabled || !g_me.node_diag_active || !node_ptr) {
        orig(node_ptr);
        return;
    }
    const uint32_t seq = g_mts_me_active_modnode_seq.load(std::memory_order_relaxed);
    if (seq == 0u) {
        orig(node_ptr);
        return;
    }
    auto* const node = static_cast<uint8_t*>(node_ptr);
    MeThreadSlot* const diag_slot = me_get_thread_slot();
    if (diag_slot) ++diag_slot->ensure_calls_active;
    if (*reinterpret_cast<const int32_t*>(node + month_edge_rva::kNodeIdOff) == -1) {
        if (diag_slot) ++diag_slot->ensure_node_invalid;
        orig(node_ptr);
        return;
    }
    if (*reinterpret_cast<const volatile uint8_t*>(node + month_edge_rva::kNodeDirtyOff) == 0u) {
        if (diag_slot) ++diag_slot->ensure_dirty_zero;
        orig(node_ptr);
        return;
    }

    auto* const srw = reinterpret_cast<SRWLOCK*>(node + month_edge_rva::kNodeSrwLockOff);
    const void* mod_ptr = node + month_edge_rva::kNodeModOff;

    AcquireSRWLockShared(srw);
    const bool was_dirty = (*reinterpret_cast<const volatile uint8_t*>(node + month_edge_rva::kNodeDirtyOff) != 0u);
    const MeModPayloadHash before = was_dirty ? me_hash_modifier_payload(mod_ptr) : MeModPayloadHash{};
    ReleaseSRWLockShared(srw);

    if (!was_dirty) {
        orig(node_ptr);
        return;
    }

    const uint64_t t0 = me_qpc_now();
    orig(node_ptr);
    const uint64_t t1 = me_qpc_now();

    AcquireSRWLockShared(srw);
    const MeModPayloadHash after = me_hash_modifier_payload(mod_ptr);
    ReleaseSRWLockShared(srw);

    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;

    const uintptr_t node_vt = *reinterpret_cast<const uintptr_t*>(node);
    const void* owner_ptr   = *reinterpret_cast<const void* const*>(node + month_edge_rva::kNodeOwnerOff);
    const uintptr_t owner_vt = owner_ptr ? *reinterpret_cast<const uintptr_t*>(owner_ptr) : 0u;
    const uint32_t node_vt_rva  = me_addr_to_rva(node_vt);
    const uint32_t owner_vt_rva = me_addr_to_rva(owner_vt);

    const bool unchanged  = me_payload_equal(before, after);
    const bool empty_both = before.valid && after.valid &&
                            before.ids_size == 0 && before.vals_size == 0 &&
                            after.ids_size == 0 && after.vals_size == 0;
    const uint64_t dur = (t1 >= t0) ? (t1 - t0) : 0u;
    const uint64_t after_ids = (after.valid && after.ids_size > 0) ? static_cast<uint64_t>(after.ids_size) : 0u;
    me_record_ensure_bucket(slot, seq, owner_vt_rva, node_vt_rva, unchanged, empty_both, dur, after_ids);
}

inline size_t me_prev_hash_idx(uintptr_t ptr) noexcept {
    uint64_t z = static_cast<uint64_t>(ptr) + 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<size_t>((z ^ (z >> 31)) & (kMePrevHashSlots - 1u));
}

void me_record_vt2_bucket(
    MeThreadSlot* slot,
    uint32_t seq,
    uint32_t owner_vt_rva,
    uint32_t delegate_rva,
    bool unchanged_prev,
    bool first_seen,
    history_audit::Result oldResult,
    history_audit::Result newResult,
    history_audit::Reference directRef,
    history_audit::Reference groupedRef,
    uint64_t dur_qpc,
    uint64_t after_ids) noexcept
{
    if (slot->vt2_seq.load(std::memory_order_relaxed) != seq) {
        slot->vt2_seq.store(0u, std::memory_order_relaxed);
        std::memset(slot->vt2_buckets, 0, sizeof(slot->vt2_buckets));
        std::memset(slot->history, 0, sizeof(slot->history));
    }
    size_t target = kMeVt2ClassBuckets - 1u;
    for (size_t i = 0; i < kMeVt2ClassBuckets - 1u; ++i) {
        MeNodeClassBucket& bk = slot->vt2_buckets[i];
        if (bk.used != 0u && bk.owner_vt_rva == owner_vt_rva && bk.node_vt_rva == delegate_rva) {
            target = i;
            break;
        }
        if (bk.used == 0u) {
            bk.used         = 1u;
            bk.owner_vt_rva = owner_vt_rva;
            bk.node_vt_rva  = delegate_rva;
            target = i;
            break;
        }
    }
    MeNodeClassBucket& dst = slot->vt2_buckets[target];
    if (target == kMeVt2ClassBuckets - 1u && dst.used == 0u) {
        dst.used         = 1u;
        dst.owner_vt_rva = 0xFFFFFFFFu;
        dst.node_vt_rva  = 0u;
    }
    ++dst.calls;
    if (unchanged_prev) ++dst.unchanged;
    if (first_seen)     ++dst.empty_both; // repurposed in Vt2ClassSummary as first_seen
    slot->history[target].add(oldResult, newResult, directRef, groupedRef);
    dst.cpu_qpc += dur_qpc;
    dst.ids_sum += after_ids;
    slot->vt2_seq.store(seq, std::memory_order_release);
}

void me_vt2_wrap(MeVt2RebuildFn orig, void* owner, void* node_ptr) noexcept {
    if (!orig) return;
    if (!g_me.enabled || !g_me.node_diag_active || !owner || !node_ptr) {
        orig(owner, node_ptr);
        return;
    }
    const uint32_t seq = g_mts_me_active_modnode_seq.load(std::memory_order_relaxed);
    if (seq == 0u) {
        orig(owner, node_ptr);
        return;
    }

    // Read owner metadata BEFORE orig (never acquires node SRWLOCK to avoid deadlock).
    const uintptr_t owner_vt = *reinterpret_cast<const uintptr_t*>(owner);
    const uintptr_t del_fn   = *reinterpret_cast<const uintptr_t*>(
        static_cast<const uint8_t*>(owner) + month_edge_rva::kNodeDelegateFnOff);
    const uint32_t owner_vt_rva = me_addr_to_rva(owner_vt);
    const uint32_t delegate_rva = me_addr_to_rva(del_fn);

    const uint64_t t0 = me_qpc_now();
    orig(owner, node_ptr);
    const uint64_t t1 = me_qpc_now();

    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return;

    const auto* node = static_cast<const uint8_t*>(node_ptr);
    const MeModPayloadHash after = me_hash_modifier_payload(node + month_edge_rva::kNodeModOff);

    bool unchanged_prev = false;
    bool first_seen     = true;
    using history_audit::Result;
    Result oldResult = Result::Invalid;
    Result newResult = Result::Invalid;
    history_audit::Reference directRef{}, groupedRef{};
    if (g_me_prev_hashes && after.valid) {
        const uint64_t observation = history_audit::pack(++slot->historyOrdinal,
            slot->tid.load(std::memory_order_relaxed));
        const auto token = reinterpret_cast<uintptr_t>(node_ptr);
        const size_t index = me_prev_hash_idx(token);
        MePrevNodeHash& ph = g_me_prev_hashes[index];
        oldResult = Result::Busy;
        uint32_t s = ph.stamp.load(std::memory_order_acquire);
        if ((s & 1u) == 0u && ph.stamp.compare_exchange_strong(
                s, s + 1u, std::memory_order_acq_rel, std::memory_order_relaxed))
        {
            if (ph.node_ptr == reinterpret_cast<uintptr_t>(node_ptr) &&
                ph.last_seq != 0u && ph.last_seq != seq)
            {
                first_seen = false;
                unchanged_prev = (ph.ids_size == after.ids_size &&
                                  ph.vals_size == after.vals_size &&
                                  ph.h0 == after.h0 &&
                                  ph.h1 == after.h1);
            }
            oldResult = !first_seen ? (unchanged_prev ? Result::Same : Result::Different) :
                (!ph.last_seq ? Result::Cold : (ph.node_ptr == token ? Result::Repeated : Result::Collision));
            directRef = {ph.last_seq, ph.observation};
            ph.observation = observation;
            ph.last_seq  = seq;
            ph.node_ptr  = reinterpret_cast<uintptr_t>(node_ptr);
            ph.h0        = after.h0;
            ph.h1        = after.h1;
            ph.ids_size  = after.ids_size;
            ph.vals_size = after.vals_size;
            ph.stamp.store(s + 2u, std::memory_order_release);
        }
        if (g_history_sets) {
            newResult = g_history_sets[index % kAuditSets].observe(
                token, seq, {after.h0, after.h1, after.ids_size, after.vals_size}, observation, &groupedRef);
        }
    }

    const uint64_t dur = (t1 >= t0) ? (t1 - t0) : 0u;
    const uint64_t after_ids = (after.valid && after.ids_size > 0) ? static_cast<uint64_t>(after.ids_size) : 0u;
    me_record_vt2_bucket(slot, seq, owner_vt_rva, delegate_rva, unchanged_prev, first_seen,
                         oldResult, newResult, directRef, groupedRef, dur, after_ids);
}

void __fastcall detour_vt2_t_08(void* owner, void* node_ptr) {
    me_vt2_wrap(g_me.orig_vt2_t_08, owner, node_ptr);
}

void __fastcall detour_vt2_t31_t23(void* owner, void* node_ptr) {
    me_vt2_wrap(g_me.orig_vt2_t31_t23, owner, node_ptr);
}

void __fastcall detour_vt2_t_20(void* owner, void* node_ptr) {
    me_vt2_wrap(g_me.orig_vt2_t_20, owner, node_ptr);
}

void __fastcall detour_vt2_t_30(void* owner, void* node_ptr) {
    me_vt2_wrap(g_me.orig_vt2_t_30, owner, node_ptr);
}

void __fastcall detour_vt2_t32(void* owner, void* node_ptr) {
    me_vt2_wrap(g_me.orig_vt2_t32, owner, node_ptr);
}

uint8_t __fastcall detour_count_3d7be0(void* a, void* b, void* c) {
    MeCount3d7be0Fn orig = g_me.orig_count_3d7be0;
    if (g_me.enabled && g_me.node_diag_active) {
        if (MeThreadSlot* const slot = me_get_thread_slot()) {
            ++slot->cnt_3d7be0;
        }
    }
    return orig ? orig(a, b, c) : 0u;
}

void me_register_callbacks(bool enable_mark_dirty) noexcept {
    MtsMonthEdgeCallbacks cbs{};
    cbs.modnode_enter = &cb_modnode_enter;
    cbs.modnode_exit  = &cb_modnode_exit;
    cbs.collect_dirty = &cb_collect_dirty;
    cbs.empty_skip    = &cb_empty_skip;
    cbs.delayed_enter = &cb_delayed_enter;
    cbs.delayed_exit  = &cb_delayed_exit;
    cbs.popmod_sample = &cb_popmod_sample;
    cbs.mark_dirty    = enable_mark_dirty ? &cb_mark_dirty : nullptr;
    mts_set_month_edge_cbs(&cbs);
}

void me_sum_empty_skips(
    uint64_t* out_tls, uint64_t* out_main, uint64_t* out_stale, uint64_t* out_ovf,
    uint64_t* out_ens_calls = nullptr, uint64_t* out_ens_dirty0 = nullptr, uint64_t* out_ens_inv = nullptr) noexcept
{
    uint64_t tls = 0, main = 0, stale = 0, ovf = 0;
    uint64_t ec = 0, ed0 = 0, ei = 0;
    if (g_me_slots) {
        uint32_t n = g_me.slot_count.load(std::memory_order_acquire);
        if (n > kMeMaxThreads) n = static_cast<uint32_t>(kMeMaxThreads);
        for (uint32_t i = 0; i < n; ++i) {
            tls   += g_me_slots[i].empty_tls_skips;
            main  += g_me_slots[i].empty_main_skips;
            stale += g_me_slots[i].stale_unwinds;
            ovf   += g_me_slots[i].shadow_overflows;
            ec    += g_me_slots[i].ensure_calls_active;
            ed0   += g_me_slots[i].ensure_dirty_zero;
            ei    += g_me_slots[i].ensure_node_invalid;
        }
    }
    if (out_tls)        *out_tls        = tls;
    if (out_main)       *out_main       = main;
    if (out_stale)      *out_stale      = stale;
    if (out_ovf)        *out_ovf        = ovf;
    if (out_ens_calls)  *out_ens_calls  = ec;
    if (out_ens_dirty0) *out_ens_dirty0 = ed0;
    if (out_ens_inv)    *out_ens_inv    = ei;
}

void me_alloc_slots(bool need_prev_hashes) noexcept {
    if (!g_me_slots) {
        g_me_slots = static_cast<MeThreadSlot*>(
            HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(MeThreadSlot) * kMeMaxThreads));
    }
    if (need_prev_hashes && !g_me_prev_hashes) {
        g_history_sets = new (std::nothrow) history_audit::Set[kAuditSets]{};
        g_me_prev_hashes = static_cast<MePrevNodeHash*>(
            HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(MePrevNodeHash) * kMePrevHashSlots));
    }
    if (g_me.tls_idx == TLS_OUT_OF_INDEXES) {
        g_me.tls_idx = TlsAlloc();
    }
}

void me_free_slots() noexcept {
    delete[] g_history_sets;
    g_history_sets = nullptr;
    if (g_me.tls_idx != TLS_OUT_OF_INDEXES) {
        TlsFree(g_me.tls_idx);
        g_me.tls_idx = TLS_OUT_OF_INDEXES;
    }
    if (g_me_prev_hashes) {
        HeapFree(GetProcessHeap(), 0, g_me_prev_hashes);
        g_me_prev_hashes = nullptr;
    }
    if (g_me_slots) {
        HeapFree(GetProcessHeap(), 0, g_me_slots);
        g_me_slots = nullptr;
    }
}

} // namespace

DailyBoundaryTimer::DailyBoundaryTimer(DailyBoundary label) noexcept
    : start_(g_me.enabled && g_me.node_diag_active ? me_qpc_now() : 0u),
      label_(label) {}

DailyBoundaryTimer::~DailyBoundaryTimer() noexcept {
    if (!start_ || !g_me.enabled) return;
    const uint64_t end = me_qpc_now();
    if (end < start_) return;
    // Match the 100 us cutoff of the earlier daily trace for Focus.
    if (label_ == DailyBoundary::Focus &&
        end - start_ < (g_me.qpc_freq + 9999u) / 10000u) return;
    MonthEdgeRecord rec{};
    rec.begin_qpc = start_;
    rec.end_qpc = end;
    rec.tid = GetCurrentThreadId();
    rec.kind = static_cast<uint16_t>(MeRecordKind::OuterStage);
    rec.stage_id = static_cast<uint16_t>(label_);
    if (g_me.ring.push(rec)) {
        g_me.stat_outer_events.fetch_add(1u, std::memory_order_relaxed);
    }
}

OptModuleResult init_month_edge_diag(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "month_edge_diag";

    const MonthEdgeDiagConfig cfg = config_read_month_edge_diag();
    if (!cfg.enabled) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_MONTH_EDGE_DIAG=0)");
        return res;
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_me.reset();
    g_me.enabled     = true;
    g_me.exe_base    = ctx.exe_base;
    g_me.exe_size    = me_query_exe_image_size(ctx.exe_module, ctx.exe_base);
    g_me.qpc_freq    = (freq.QuadPart > 0) ? static_cast<uint64_t>(freq.QuadPart) : 1ULL;
    g_me.min_us      = static_cast<uint32_t>(cfg.min_us);
    g_me.collect_min = static_cast<uint32_t>(cfg.collect_min);
    g_me.min_qpc     = (g_me.qpc_freq * static_cast<uint64_t>(cfg.min_us)) / 1000000ULL;
    g_me.log_fn      = ctx.log_fn;

    if (cfg.out_path[0] != L'\0') {
        wcsncpy_s(g_me.out_path, _countof(g_me.out_path), cfg.out_path, _TRUNCATE);
    } else {
        me_build_default_out_path(ctx.dll_module, g_me.out_path, _countof(g_me.out_path));
    }

    me_alloc_slots(cfg.node_diag);
    if (!g_me_slots || (cfg.node_diag && !g_me_prev_hashes) ||
        g_me.tls_idx == TLS_OUT_OF_INDEXES || !g_me.ring.init(kMeDefaultRingCap))
    {
        g_me.ring.release();
        me_free_slots();
        g_me.enabled = false;
        std::snprintf(res.summary, sizeof(res.summary), "alloc failed");
        return res;
    }

    g_me.node_diag_active = cfg.node_diag;
    me_register_callbacks(cfg.node_diag);

    if (ctx.exe_base != 0u) {
        if (cfg.hook_outers) {
            for (size_t i = 0; i < kMeBaseOuterHookCount; ++i) {
                const auto& spec = kMeOuterHookSpecs[i];
                auto& slot = g_me.outer_hooks[i];
                slot.rva      = spec.rva;
                slot.stage_id = spec.stage_id;
                const uintptr_t target = ctx.exe_base + spec.rva;

                if (mts_is_target_detoured(target)) {
                    ++g_me.hooks_skipped;
                    me_logf("ME_DIAG SKIP %-28s RVA=0x%08x reason=already_detoured", spec.name, spec.rva);
                    continue;
                }
                const HookStatus st = hook_install_timing(
                    target,
                    static_cast<uint32_t>(i),
                    reinterpret_cast<uintptr_t>(&me_enter_thunk),
                    spec.expected_sig,
                    sizeof(spec.expected_sig),
                    &slot.record);
                if (st == HookStatus::Ok) {
                    ++g_me.hooks_ok;
                    me_logf("ME_DIAG OK   %-28s RVA=0x%08x stolen=%uB", spec.name, spec.rva, slot.record.stolen_len);
                } else {
                    ++g_me.hooks_failed;
                    me_logf("ME_DIAG FAIL %-28s RVA=0x%08x reason=%s", spec.name, spec.rva, hook_status_str(st));
                }
            }
            g_me.outer_hooks_active = (g_me.hooks_ok > 0u);
        }

        if (cfg.node_diag) {
            uint32_t inner_ok = 0u;
            for (size_t i = kMeBaseOuterHookCount; i < kMeOuterHookCount; ++i) {
                const auto& spec = kMeOuterHookSpecs[i];
                auto& slot = g_me.outer_hooks[i];
                slot.rva      = spec.rva;
                slot.stage_id = spec.stage_id;
                const uintptr_t target = ctx.exe_base + spec.rva;

                if (mts_is_target_detoured(target)) {
                    ++g_me.hooks_skipped;
                    me_logf("ME_DIAG SKIP %-28s RVA=0x%08x reason=already_detoured", spec.name, spec.rva);
                    continue;
                }
                const HookStatus st = hook_install_timing(
                    target,
                    static_cast<uint32_t>(i),
                    reinterpret_cast<uintptr_t>(&me_enter_thunk),
                    spec.expected_sig,
                    sizeof(spec.expected_sig),
                    &slot.record);
                if (st == HookStatus::Ok) {
                    ++g_me.hooks_ok;
                    ++inner_ok;
                    me_logf("ME_DIAG OK   %-28s RVA=0x%08x stolen=%uB", spec.name, spec.rva, slot.record.stolen_len);
                } else {
                    ++g_me.hooks_failed;
                    me_logf("ME_DIAG FAIL %-28s RVA=0x%08x reason=%s", spec.name, spec.rva, hook_status_str(st));
                }
            }

            const uintptr_t ensure_target = ctx.exe_base + month_edge_rva::kNodeEnsureUpdated;
            if (mts_is_target_detoured(ensure_target)) {
                ++g_me.hooks_skipped;
                me_logf("ME_DIAG SKIP %-28s RVA=0x%08x reason=already_detoured",
                        "ME_NodeEnsureUpdated", month_edge_rva::kNodeEnsureUpdated);
            } else {
                void* orig_ptr = nullptr;
                if (mts_install_detour(
                        "ME_NodeEnsureUpdated",
                        ensure_target,
                        reinterpret_cast<void*>(&detour_node_ensure_updated),
                        &orig_ptr,
                        kMeSigNodeEnsureUpdated,
                        sizeof(kMeSigNodeEnsureUpdated)))
                {
                    g_me.orig_ensure_updated = reinterpret_cast<MeEnsureUpdatedFn>(orig_ptr);
                    g_me.ensure_updated_hooked = true;
                    ++g_me.hooks_ok;
                    me_logf("ME_DIAG OK   %-28s RVA=0x%08x detour=raw",
                            "ME_NodeEnsureUpdated", month_edge_rva::kNodeEnsureUpdated);
                } else {
                    ++g_me.hooks_failed;
                    me_logf("ME_DIAG FAIL %-28s RVA=0x%08x reason=detour_failed",
                            "ME_NodeEnsureUpdated", month_edge_rva::kNodeEnsureUpdated);
                }
            }

            const uintptr_t cnt_target = ctx.exe_base + month_edge_rva::kCount3d7be0;
            if (mts_is_target_detoured(cnt_target)) {
                ++g_me.hooks_skipped;
                me_logf("ME_DIAG SKIP %-28s RVA=0x%08x reason=already_detoured",
                        "ME_Count3d7be0", month_edge_rva::kCount3d7be0);
            } else {
                void* orig_ptr = nullptr;
                if (mts_install_detour(
                        "ME_Count3d7be0",
                        cnt_target,
                        reinterpret_cast<void*>(&detour_count_3d7be0),
                        &orig_ptr,
                        kMeSigCount3d7be0,
                        sizeof(kMeSigCount3d7be0)))
                {
                    g_me.orig_count_3d7be0 = reinterpret_cast<MeCount3d7be0Fn>(orig_ptr);
                    ++g_me.hooks_ok;
                    ++inner_ok;
                    me_logf("ME_DIAG OK   %-28s RVA=0x%08x detour=counter",
                            "ME_Count3d7be0", month_edge_rva::kCount3d7be0);
                } else {
                    ++g_me.hooks_failed;
                    me_logf("ME_DIAG FAIL %-28s RVA=0x%08x reason=detour_failed",
                            "ME_Count3d7be0", month_edge_rva::kCount3d7be0);
                }
            }
            g_me.inner_7c_hooks_active = (inner_ok > 0u);

            uint32_t vt2_ok = 0u;
            struct Vt2Spec { const char* name; uint32_t rva; const uint8_t* sig; void* detour; MeVt2RebuildFn* out_orig; };
            const Vt2Spec vt2_specs[5] = {
                { "ME_Vt2_t_08",    month_edge_rva::kVt2_t_08,    kMeSigVt2_t_08,    reinterpret_cast<void*>(&detour_vt2_t_08),    &g_me.orig_vt2_t_08    },
                { "ME_Vt2_t31_t23", month_edge_rva::kVt2_t31_t23, kMeSigVt2_t31_t23, reinterpret_cast<void*>(&detour_vt2_t31_t23), &g_me.orig_vt2_t31_t23 },
                { "ME_Vt2_t_20",    month_edge_rva::kVt2_t_20,    kMeSigVt2_t_20,    reinterpret_cast<void*>(&detour_vt2_t_20),    &g_me.orig_vt2_t_20    },
                { "ME_Vt2_t_30",    month_edge_rva::kVt2_t_30,    kMeSigVt2_t_30,    reinterpret_cast<void*>(&detour_vt2_t_30),    &g_me.orig_vt2_t_30    },
                { "ME_Vt2_t32",     month_edge_rva::kVt2_t32,     kMeSigVt2_t32,     reinterpret_cast<void*>(&detour_vt2_t32),     &g_me.orig_vt2_t32     },
            };
            for (const auto& vs : vt2_specs) {
                const uintptr_t target = ctx.exe_base + vs.rva;
                if (mts_is_target_detoured(target)) {
                    ++g_me.hooks_skipped;
                    me_logf("ME_DIAG SKIP %-28s RVA=0x%08x reason=already_detoured", vs.name, vs.rva);
                    continue;
                }
                void* orig_ptr = nullptr;
                if (mts_install_detour(vs.name, target, vs.detour, &orig_ptr, vs.sig, 12u)) {
                    *vs.out_orig = reinterpret_cast<MeVt2RebuildFn>(orig_ptr);
                    ++g_me.hooks_ok;
                    ++vt2_ok;
                    me_logf("ME_DIAG OK   %-28s RVA=0x%08x detour=vt2", vs.name, vs.rva);
                } else {
                    ++g_me.hooks_failed;
                    me_logf("ME_DIAG FAIL %-28s RVA=0x%08x reason=detour_failed", vs.name, vs.rva);
                }
            }
            g_me.vt2_hooks_active = (vt2_ok > 0u);
        }
    }

    g_me.installed   = true;
    res.enabled      = true;
    res.installed    = true;
    res.hooks_ok     = g_me.hooks_ok;
    res.hooks_failed = g_me.hooks_failed;
    std::snprintf(
        res.summary, sizeof(res.summary),
        "ring=%zu min_us=%u col_min=%u node=%d ens=%d in7c=%d vt2=%d hooks=%u(skip=%u,fail=%u)",
        kMeDefaultRingCap, g_me.min_us, g_me.collect_min,
        g_me.node_diag_active ? 1 : 0,
        g_me.ensure_updated_hooked ? 1 : 0,
        g_me.inner_7c_hooks_active ? 1 : 0,
        g_me.vt2_hooks_active ? 1 : 0,
        g_me.hooks_ok, g_me.hooks_skipped, g_me.hooks_failed);
    return res;
}

bool month_edge_diag_flush_now() noexcept {
    if (!g_me.enabled || g_me.out_path[0] == L'\0') return false;
    MonthEdgeFileHeader hdr{};
    uint32_t hflags = 0u;
    if (g_me.outer_hooks_active)    hflags |= kMeHdrFlagOuterHooks;
    if (g_me.node_diag_active)      hflags |= kMeHdrFlagNodeDiag;
    if (g_me.ensure_updated_hooked) hflags |= kMeHdrFlagEnsureHooked;
    if (g_me.inner_7c_hooks_active) hflags |= kMeHdrFlagInner7cHooked;
    if (g_me.vt2_hooks_active)      hflags |= kMeHdrFlagVt2Hooked;
    hdr.flags = hflags;
    hdr.qpc_freq = g_me.qpc_freq;
    me_sum_empty_skips(&hdr.empty_tls_skips, &hdr.empty_main_skips, nullptr, nullptr);
    hdr.exe_size_of_image = g_me.exe_size;
    hdr.min_us = g_me.min_us;
    const bool ok = g_me.ring.write_binary_file(g_me.out_path, hdr);
    g_me.flushed_ok = ok;
    return ok;
}

void shutdown_month_edge_diag(bool process_terminating) {
    if (!g_me.enabled) return;

    const bool flushed = month_edge_diag_flush_now();
    uint64_t tls_s = 0, main_s = 0, stale = 0, ovf = 0;
    uint64_t ec = 0, ed0 = 0, ei = 0;
    me_sum_empty_skips(&tls_s, &main_s, &stale, &ovf, &ec, &ed0, &ei);
    me_logf("ME_DIAG FLUSH ok=%d ver=%u records=%zu dropped=%llu modnode=%llu collect=%llu popmod=%llu delayed=%llu outer=%llu markroot=%llu nodecls=%llu vt2cls=%llu substage=%llu ens=%llu(d0=%llu,inv=%llu) empty_tls=%llu empty_main=%llu stale=%llu ovf=%llu",
            flushed ? 1 : 0,
            kMeSchemaVersion,
            g_me.ring.claimed_count(),
            static_cast<unsigned long long>(g_me.ring.dropped_count()),
            static_cast<unsigned long long>(g_me.stat_modnode_updates.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_collect_batches.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_popmod_summaries.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_delayed_events.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_outer_events.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_mark_dirty_roots.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_node_class_summaries.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_vt2_class_summaries.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_me.stat_sub_stage_summaries.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(ec),
            static_cast<unsigned long long>(ed0),
            static_cast<unsigned long long>(ei),
            static_cast<unsigned long long>(tls_s),
            static_cast<unsigned long long>(main_s),
            static_cast<unsigned long long>(stale),
            static_cast<unsigned long long>(ovf));

    mts_set_month_edge_cbs(nullptr);

    if (!process_terminating) {
        for (size_t i = kMeOuterHookCount; i > 0; --i) {
            if (g_me.outer_hooks[i - 1].record.installed) {
                hook_uninstall(&g_me.outer_hooks[i - 1].record);
            }
        }
        g_me.ring.release();
        me_free_slots();
        g_me.enabled = false;
        g_me.installed = false;
        g_me.outer_hooks_active = false;
        g_me.node_diag_active = false;
        g_me.ensure_updated_hooked = false;
        g_me.inner_7c_hooks_active = false;
        g_me.vt2_hooks_active = false;
    }
}

MonthEdgeDiagStatsSnapshot get_month_edge_diag_stats() noexcept {
    MonthEdgeDiagStatsSnapshot s{};
    s.enabled               = g_me.enabled;
    s.installed             = g_me.installed;
    s.outer_hooks_active    = g_me.outer_hooks_active;
    s.node_diag_active      = g_me.node_diag_active;
    s.ensure_updated_hooked = g_me.ensure_updated_hooked;
    s.inner_7c_hooks_active = g_me.inner_7c_hooks_active;
    s.vt2_hooks_active      = g_me.vt2_hooks_active;
    s.hooks_ok              = g_me.hooks_ok;
    s.hooks_failed          = g_me.hooks_failed;
    s.hooks_skipped         = g_me.hooks_skipped;
    s.min_us                = g_me.min_us;
    s.collect_min           = g_me.collect_min;
    s.records_written       = static_cast<uint64_t>(g_me.ring.claimed_count());
    s.records_dropped       = g_me.ring.dropped_count();
    s.modnode_updates       = g_me.stat_modnode_updates.load(std::memory_order_relaxed);
    s.collect_batches       = g_me.stat_collect_batches.load(std::memory_order_relaxed);
    s.popmod_summaries      = g_me.stat_popmod_summaries.load(std::memory_order_relaxed);
    s.delayed_events        = g_me.stat_delayed_events.load(std::memory_order_relaxed);
    s.outer_events          = g_me.stat_outer_events.load(std::memory_order_relaxed);
    s.mark_dirty_roots      = g_me.stat_mark_dirty_roots.load(std::memory_order_relaxed);
    s.node_class_summaries  = g_me.stat_node_class_summaries.load(std::memory_order_relaxed);
    s.vt2_class_summaries   = g_me.stat_vt2_class_summaries.load(std::memory_order_relaxed);
    s.sub_stage_summaries   = g_me.stat_sub_stage_summaries.load(std::memory_order_relaxed);
    s.flushed_ok            = g_me.flushed_ok;
    me_sum_empty_skips(&s.empty_tls_skips, &s.empty_main_skips, &s.stale_unwinds, &s.shadow_overflows,
                       &s.ensure_calls_active, &s.ensure_dirty_zero, &s.ensure_node_invalid);
    return s;
}

void append_month_edge_diag_json(char* buf, size_t buf_cap, size_t* pos) {
    const MonthEdgeDiagStatsSnapshot s = get_month_edge_diag_stats();
    if (!s.enabled) {
        mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": false}");
        return;
    }
    mts_json_appendf(
        buf, buf_cap, pos,
        "{\"enabled\": true, \"installed\": %s, \"outer_hooks_active\": %s, "
        "\"node_diag_active\": %s, \"ensure_updated_hooked\": %s, \"inner_7c_hooks_active\": %s, \"vt2_hooks_active\": %s, "
        "\"hooks_ok\": %u, \"hooks_failed\": %u, \"hooks_skipped\": %u, "
        "\"min_us\": %u, \"collect_min\": %u, "
        "\"records_written\": %llu, \"records_dropped\": %llu, "
        "\"modnode_updates\": %llu, \"collect_batches\": %llu, "
        "\"popmod_summaries\": %llu, \"delayed_events\": %llu, \"outer_events\": %llu, "
        "\"mark_dirty_roots\": %llu, \"node_class_summaries\": %llu, \"vt2_class_summaries\": %llu, \"sub_stage_summaries\": %llu, "
        "\"ensure_calls_active\": %llu, \"ensure_dirty_zero\": %llu, \"ensure_node_invalid\": %llu, "
        "\"empty_tls_skips\": %llu, \"empty_main_skips\": %llu, "
        "\"stale_unwinds\": %llu, \"shadow_overflows\": %llu}",
        s.installed ? "true" : "false",
        s.outer_hooks_active ? "true" : "false",
        s.node_diag_active ? "true" : "false",
        s.ensure_updated_hooked ? "true" : "false",
        s.inner_7c_hooks_active ? "true" : "false",
        s.vt2_hooks_active ? "true" : "false",
        s.hooks_ok, s.hooks_failed, s.hooks_skipped,
        s.min_us, s.collect_min,
        static_cast<unsigned long long>(s.records_written),
        static_cast<unsigned long long>(s.records_dropped),
        static_cast<unsigned long long>(s.modnode_updates),
        static_cast<unsigned long long>(s.collect_batches),
        static_cast<unsigned long long>(s.popmod_summaries),
        static_cast<unsigned long long>(s.delayed_events),
        static_cast<unsigned long long>(s.outer_events),
        static_cast<unsigned long long>(s.mark_dirty_roots),
        static_cast<unsigned long long>(s.node_class_summaries),
        static_cast<unsigned long long>(s.vt2_class_summaries),
        static_cast<unsigned long long>(s.sub_stage_summaries),
        static_cast<unsigned long long>(s.ensure_calls_active),
        static_cast<unsigned long long>(s.ensure_dirty_zero),
        static_cast<unsigned long long>(s.ensure_node_invalid),
        static_cast<unsigned long long>(s.empty_tls_skips),
        static_cast<unsigned long long>(s.empty_main_skips),
        static_cast<unsigned long long>(s.stale_unwinds),
        static_cast<unsigned long long>(s.shadow_overflows));
}

bool month_edge_diag_test_init(const MeTestConfig& cfg) noexcept {
    month_edge_diag_test_shutdown();
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_me.reset();
    g_me.enabled     = true;
    g_me.installed   = true;
    g_me.exe_base    = cfg.exe_base;
    g_me.exe_size    = cfg.exe_size;
    g_me.qpc_freq    = (freq.QuadPart > 0) ? static_cast<uint64_t>(freq.QuadPart) : 1ULL;
    g_me.min_us      = static_cast<uint32_t>(cfg.min_us >= 0 ? cfg.min_us : 0);
    g_me.collect_min = static_cast<uint32_t>(cfg.collect_min >= 0 ? cfg.collect_min : 0);
    g_me.min_qpc     = (g_me.qpc_freq * static_cast<uint64_t>(g_me.min_us)) / 1000000ULL;
    if (cfg.out_path[0] != L'\0') {
        wcsncpy_s(g_me.out_path, _countof(g_me.out_path), cfg.out_path, _TRUNCATE);
    }
    me_alloc_slots(cfg.node_diag);
    if (!g_me_slots || (cfg.node_diag && !g_me_prev_hashes) ||
        g_me.tls_idx == TLS_OUT_OF_INDEXES || !g_me.ring.init(cfg.ring_capacity))
    {
        month_edge_diag_test_shutdown();
        return false;
    }
    g_me.node_diag_active = cfg.node_diag;
    me_register_callbacks(cfg.node_diag);
    return true;
}

void month_edge_diag_test_set_orig_ensure(MeEnsureUpdatedFn fn) noexcept {
    g_me.orig_ensure_updated = fn;
}

void month_edge_diag_test_call_ensure_updated(void* node_ptr) noexcept {
    detour_node_ensure_updated(node_ptr);
}

void month_edge_diag_test_set_orig_count_3d7be0(MeCount3d7be0Fn fn) noexcept {
    g_me.orig_count_3d7be0 = fn;
}

uint8_t month_edge_diag_test_call_count_3d7be0(void* a, void* b, void* c) noexcept {
    return detour_count_3d7be0(a, b, c);
}

void month_edge_diag_test_set_orig_vt2_t32(MeVt2RebuildFn fn) noexcept {
    g_me.orig_vt2_t32 = fn;
}

void month_edge_diag_test_call_vt2_t32(void* owner, void* node) noexcept {
    detour_vt2_t32(owner, node);
}

void month_edge_diag_test_set_orig_vt2_t31_t23(MeVt2RebuildFn fn) noexcept {
    g_me.orig_vt2_t31_t23 = fn;
}

void month_edge_diag_test_call_vt2_t31_t23(void* owner, void* node) noexcept {
    detour_vt2_t31_t23(owner, node);
}

void month_edge_diag_test_shutdown() noexcept {
    mts_set_month_edge_cbs(nullptr);
    for (size_t i = kMeOuterHookCount; i > 0; --i) {
        if (g_me.outer_hooks[i - 1].record.installed) {
            hook_uninstall(&g_me.outer_hooks[i - 1].record);
        }
        g_me.outer_hooks[i - 1] = MeOuterHookState{};
    }
    g_me.ring.release();
    me_free_slots();
    g_me.reset();
}

size_t month_edge_diag_test_copy_records(MonthEdgeRecord* out, size_t max_out) noexcept {
    return g_me.ring.copy_committed(out, max_out, false);
}

bool month_edge_diag_test_install_outer_hook(
    uint32_t slot_idx,
    uintptr_t target_addr,
    MeStageId stage_id,
    const uint8_t* expected_sig,
    size_t sig_len,
    HookStatus* out_status) noexcept
{
    if (!g_me.enabled || slot_idx >= kMeOuterHookCount || !target_addr) {
        if (out_status) *out_status = HookStatus::InvalidArg;
        return false;
    }
    auto& slot = g_me.outer_hooks[slot_idx];
    slot.rva      = me_addr_to_rva(target_addr);
    slot.stage_id = stage_id;
    const HookStatus st = hook_install_timing(
        target_addr,
        slot_idx,
        reinterpret_cast<uintptr_t>(&me_enter_thunk),
        expected_sig,
        sig_len,
        &slot.record);
    if (out_status) *out_status = st;
    if (st == HookStatus::Ok) {
        ++g_me.hooks_ok;
        g_me.outer_hooks_active = true;
        return true;
    }
    ++g_me.hooks_failed;
    return false;
}

} // namespace mts

extern "C" uintptr_t me_on_enter(
    uint32_t   hook_id,
    uintptr_t  orig_ret_addr,
    uintptr_t  /*orig_rcx*/,
    uintptr_t* ret_addr_slot)
{
    using namespace mts;
    if (hook_id >= kMeOuterHookCount) return 0u;
    const auto& hs = g_me.outer_hooks[hook_id];
    const uintptr_t tramp = hs.record.trampoline_addr;
    if (!g_me.enabled) return tramp;

    MeThreadSlot* const slot = me_get_thread_slot();
    if (!slot) return tramp;

    const uintptr_t entry_rsp = reinterpret_cast<uintptr_t>(ret_addr_slot);
    const uintptr_t exit_thunk = reinterpret_cast<uintptr_t>(&me_exit_thunk);

    while (slot->shadow_depth > 0u) {
        const MeShadowFrame& top = slot->shadow_stack[slot->shadow_depth - 1u];
        if (entry_rsp > top.entry_rsp ||
            (entry_rsp == top.entry_rsp && orig_ret_addr != exit_thunk))
        {
            me_stage_pop(slot, static_cast<MeStageId>(top.stage_id));
            --slot->shadow_depth;
            ++slot->stale_unwinds;
        } else {
            break;
        }
    }

    if (slot->shadow_depth < kMeMaxShadowDepth) {
        MeShadowFrame& f = slot->shadow_stack[slot->shadow_depth++];
        f.orig_ret_addr  = orig_ret_addr;
        f.entry_rsp      = entry_rsp;
        f.begin_qpc      = me_qpc_now();
        f.snap_mod_qpc   = slot->modnode_qpc;
        f.snap_pop_calls = slot->popmod_calls_all;
        for (int k = 0; k < 3; ++k) {
            f.snap_sub_qpc[k]   = slot->sub_qpc[k];
            f.snap_sub_calls[k] = slot->sub_calls[k];
        }
        f.snap_cnt_3d7be0 = slot->cnt_3d7be0;
        f.snap_mod_calls = slot->modnode_calls;
        f.snap_del_calls = slot->delayed_calls;
        f.caller_rva     = me_addr_to_rva(orig_ret_addr);
        f.enclosing_mask = slot->stage_mask;
        f.stage_id       = static_cast<uint16_t>(hs.stage_id);
        const size_t sid = static_cast<size_t>(hs.stage_id);
        f.depth_in_stage = (sid < _countof(slot->stage_depth)) ? static_cast<uint16_t>(slot->stage_depth[sid] + 1u) : 1u;

        me_stage_push(slot, hs.stage_id);
        *ret_addr_slot = exit_thunk;
    } else {
        ++slot->shadow_overflows;
    }

    return tramp;
}

extern "C" uintptr_t me_on_exit(uintptr_t entry_rsp) {
    using namespace mts;
    const uint64_t end_qpc = me_qpc_now();
    MeThreadSlot* const slot = (g_me.tls_idx != TLS_OUT_OF_INDEXES)
                                   ? static_cast<MeThreadSlot*>(TlsGetValue(g_me.tls_idx))
                                   : nullptr;
    if (!slot || slot->shadow_depth == 0u) return 0u;

    while (slot->shadow_depth > 1u &&
           slot->shadow_stack[slot->shadow_depth - 1u].entry_rsp < entry_rsp)
    {
        const MeShadowFrame& skipped = slot->shadow_stack[--slot->shadow_depth];
        me_stage_pop(slot, static_cast<MeStageId>(skipped.stage_id));
        ++slot->stale_unwinds;
    }

    const MeShadowFrame f = slot->shadow_stack[--slot->shadow_depth];
    me_stage_pop(slot, static_cast<MeStageId>(f.stage_id));

    const uint64_t dur = (end_qpc >= f.begin_qpc) ? (end_qpc - f.begin_qpc) : 0u;
    const MeStageId st_id = static_cast<MeStageId>(f.stage_id);
    const int sub_idx = me_sub_stage_index(st_id);
    if (sub_idx >= 0) {
        ++slot->sub_calls[sub_idx];
        if (f.depth_in_stage == 1u) {
            slot->sub_qpc[sub_idx] += dur;
        }
    }

    if (g_me.enabled && dur >= g_me.min_qpc) {
        MonthEdgeRecord rec{};
        rec.begin_qpc = f.begin_qpc;
        rec.end_qpc   = end_qpc;
        rec.aux0      = slot->modnode_qpc - f.snap_mod_qpc;
        rec.aux1      = slot->popmod_calls_all - f.snap_pop_calls;
        rec.tid       = slot->tid.load(std::memory_order_relaxed);
        rec.seq       = 0u;
        rec.rva       = f.caller_rva;
        rec.meta      = f.enclosing_mask;
        rec.count_a   = slot->modnode_calls - f.snap_mod_calls;
        rec.count_b   = slot->delayed_calls - f.snap_del_calls;
        rec.kind      = static_cast<uint16_t>(MeRecordKind::OuterStage);
        rec.stage_id  = f.stage_id;
        rec.reserved  = f.depth_in_stage;
        if (g_me.ring.push(rec)) {
            g_me.stat_outer_events.fetch_add(1u, std::memory_order_relaxed);
        }

        if (g_me.node_diag_active && st_id == MeStageId::CountryDaily7c2070) {
            static constexpr uint32_t kSubRvas[3] = {
                month_edge_rva::kInner7b73b0,
                month_edge_rva::kInner7e2f20,
                month_edge_rva::kInner71d9e0,
            };
            const uint32_t tid = slot->tid.load(std::memory_order_relaxed);
            for (int k = 0; k < 3; ++k) {
                const uint64_t calls_d = slot->sub_calls[k] - f.snap_sub_calls[k];
                if (calls_d == 0u) continue;
                MonthEdgeRecord sr{};
                sr.begin_qpc = f.begin_qpc;
                sr.end_qpc   = end_qpc;
                sr.aux0      = slot->sub_qpc[k] - f.snap_sub_qpc[k];
                sr.aux1      = calls_d;
                sr.tid       = tid;
                sr.seq       = 0u;
                sr.rva       = kSubRvas[k];
                sr.meta      = 0u; // timed sub-stage
                sr.count_a   = (calls_d > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<uint32_t>(calls_d);
                sr.count_b   = 0u;
                sr.kind      = static_cast<uint16_t>(MeRecordKind::SubStageSummary);
                sr.stage_id  = f.stage_id;
                sr.reserved  = 0u;
                if (g_me.ring.push(sr)) {
                    g_me.stat_sub_stage_summaries.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            const uint64_t cnt_d = slot->cnt_3d7be0 - f.snap_cnt_3d7be0;
            if (cnt_d > 0u) {
                MonthEdgeRecord cr{};
                cr.begin_qpc = f.begin_qpc;
                cr.end_qpc   = end_qpc;
                cr.aux0      = 0u;
                cr.aux1      = cnt_d;
                cr.tid       = tid;
                cr.seq       = 0u;
                cr.rva       = month_edge_rva::kCount3d7be0;
                cr.meta      = 1u; // counter-only
                cr.count_a   = (cnt_d > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<uint32_t>(cnt_d);
                cr.count_b   = 0u;
                cr.kind      = static_cast<uint16_t>(MeRecordKind::SubStageSummary);
                cr.stage_id  = f.stage_id;
                cr.reserved  = 0u;
                if (g_me.ring.push(cr)) {
                    g_me.stat_sub_stage_summaries.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        }
    }

    return f.orig_ret_addr;
}
