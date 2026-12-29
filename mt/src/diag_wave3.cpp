#include "diag_wave3.h"
#include "config.h"
#include "hook.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <windows.h>

#pragma warning(disable: 4324)

namespace mts {
namespace {

enum class W3Gate : uint8_t {
    AlwaysMonthly = 0, // main thread in MonthlyUpdate
    AnyMonthly    = 1, // any thread in MonthlyUpdate
    InEcoUpkeep   = 2, // any thread while inside Eco_CalcShipUpkeep
    InAIC83590    = 3, // same thread while inside AI_c83590
};

struct W3Spec {
    const char* name;
    uint32_t    rva;
    uint8_t     sig[4];
    W3Gate      gate;
};

static constexpr W3Spec kW3Specs[] = {
    // 0: root
    { "MonthlyUpdate",       0x002fe420u, {0x40, 0x55, 0x56, 0x57}, W3Gate::AlwaysMonthly },
    // 1..2: Eco top
    { "Eco_DAG_Run",         0x01d110c0u, {0x40, 0x53, 0x48, 0x83}, W3Gate::AlwaysMonthly },
    { "Eco_CalcShipUpkeep",  0x017d6600u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::AnyMonthly },
    // 3..18: Eco inner (gated on in_eco_upkeep > 0)
    { "Eco_CalcOneShip",     0x017d6f40u, {0x40, 0x55, 0x57, 0x41}, W3Gate::InEcoUpkeep },
    { "Eco_ShipUpkeepLoop",  0x017f8d00u, {0x4c, 0x89, 0x4c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_ShipUpkeepT5",    0x017f8240u, {0x4c, 0x89, 0x4c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_ApplyEcoMod",     0x00461860u, {0x4c, 0x89, 0x4c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_ApplyModSub1",    0x00463430u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_ApplyModSub2",    0x00463690u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_AddUpkeepEntry",  0x01851a60u, {0x4c, 0x89, 0x44, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_T5_de2030",       0x00de2030u, {0x48, 0x89, 0x54, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_17c2e00",         0x017c2e00u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_461020",          0x00461020u, {0x40, 0x53, 0x41, 0x56}, W3Gate::InEcoUpkeep },
    { "Eco_T5_LockXadd",     0x017d7520u, {0x40, 0x55, 0x41, 0x54}, W3Gate::InEcoUpkeep },
    { "Eco_7ac050",          0x007ac050u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_dd8980",          0x00dd8980u, {0x48, 0x83, 0xec, 0x28}, W3Gate::InEcoUpkeep },
    { "Eco_Apply4652c0",     0x004652c0u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
    { "Eco_Apply464970",     0x00464970u, {0x41, 0x81, 0xf8, 0x5f}, W3Gate::InEcoUpkeep },
    { "Eco_1850240",         0x01850240u, {0x48, 0x89, 0x6c, 0x24}, W3Gate::InEcoUpkeep },
    // 19: AI root
    { "AI_c83590",           0x00c83590u, {0x48, 0x89, 0x4c, 0x24}, W3Gate::AnyMonthly },
    // 20..32: AI_c83590 inner (gated on TLS in_c83590 > 0)
    { "AI_f2a6d0",           0x00f2a6d0u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InAIC83590 },
    { "AI_PickFleetOrDes",   0x00c825c0u, {0x48, 0x8b, 0xc4, 0x44}, W3Gate::InAIC83590 },
    { "AI_646400",           0x00646400u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InAIC83590 },
    { "AI_b29f60",           0x00b29f60u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InAIC83590 },
    { "AI_deb860",           0x00deb860u, {0x48, 0x83, 0xec, 0x28}, W3Gate::InAIC83590 },
    { "AI_92ef70",           0x0092ef70u, {0x83, 0xf9, 0x09, 0x0f}, W3Gate::InAIC83590 },
    { "AI_7ce410",           0x007ce410u, {0x40, 0x53, 0x48, 0x83}, W3Gate::InAIC83590 },
    { "AI_970d20",           0x00970d20u, {0x48, 0x8b, 0x15, 0xc1}, W3Gate::InAIC83590 },
    { "AI_718de0",           0x00718de0u, {0x83, 0xb9, 0xf4, 0x00}, W3Gate::InAIC83590 },
    { "AI_967ae0",           0x00967ae0u, {0x48, 0x8b, 0x15, 0x11}, W3Gate::InAIC83590 },
    { "AI_b4fc00",           0x00b4fc00u, {0x44, 0x8b, 0x52, 0x08}, W3Gate::InAIC83590 },
    { "AI_a688f0",           0x00a688f0u, {0x8b, 0x11, 0xb8, 0xab}, W3Gate::InAIC83590 },
    { "AI_c92200",           0x00c92200u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InAIC83590 },
    // 33: Eco dispatch
    { "Eco_17fc4a0",         0x017fc4a0u, {0x48, 0x89, 0x5c, 0x24}, W3Gate::InEcoUpkeep },
};

static constexpr uint32_t kIdMonthly    = 0u;
static constexpr uint32_t kIdEcoUpkeep  = 2u;
static constexpr uint32_t kIdEcoOneShip = 3u;
static constexpr uint32_t kIdEcoT5Lock  = 13u;
static constexpr uint32_t kIdAIC83590   = 19u;

static constexpr size_t kW3ExtCount = 3u;
static constexpr const char* kW3ExtNames[kW3ExtCount] = {
    "Ext_AS2_out",
    "Ext_AI_bpW",
    "Ext_AI_bpH",
};

static constexpr size_t kW3Count = sizeof(kW3Specs) / sizeof(kW3Specs[0]);
static constexpr size_t kW3MaxDepth = 64u;
static constexpr size_t kW3MaxThreads = 64u;

struct W3Frame {
    uintptr_t orig_ret = 0;
    uintptr_t entry_rsp = 0;
    uint64_t  begin_qpc = 0;
    uint64_t  child_qpc = 0;
    uint32_t  id = 0;
    uint32_t  tag = 0;
};

struct alignas(64) W3ThreadSlot {
    W3Frame  stack[kW3MaxDepth]{};
    uint32_t depth = 0;
    uint32_t tid = 0;
    int32_t  in_c83590 = 0;
    uint32_t eco_worker_hits = 0;
};

struct W3SlowSample {
    uint64_t qpc = 0;
    uint32_t tid = 0;
    uint32_t tag = 0;
    uint32_t month = 0;
    uint32_t id = 0;
};

struct W3State {
    std::atomic<bool>     enabled{false};
    uint64_t              qpc_freq = 1;
    MtLogFn    log_fn = nullptr;
    DWORD      tls_idx = TLS_OUT_OF_INDEXES;
    HookRecord hooks[kW3Count]{};
    bool       hooked[kW3Count]{};
    uint32_t   ok = 0;
    uint32_t   skip = 0;
    uint32_t   fail = 0;

    std::atomic<uint32_t> monthly_tid{0};
    std::atomic<int32_t>  in_monthly{0};
    std::atomic<int32_t>  in_eco_upkeep{0};
    std::atomic<uint32_t> eco_ship_total{0};
    std::atomic<uint32_t> month_count{0};
    std::atomic<uint32_t> slot_alloc{0};
    W3ThreadSlot* slots = nullptr;

    std::atomic<uint64_t> calls[kW3Count]{};
    std::atomic<uint64_t> incl_qpc[kW3Count]{};
    std::atomic<uint64_t> self_qpc[kW3Count]{};
    std::atomic<uint64_t> max_qpc[kW3Count]{};
    std::atomic<uint64_t> m_calls[kW3Count]{};
    std::atomic<uint64_t> m_incl_qpc[kW3Count]{};
    std::atomic<uint64_t> m_self_qpc[kW3Count]{};

    std::atomic<uint64_t> ext_calls[kW3ExtCount]{};
    std::atomic<uint64_t> ext_qpc[kW3ExtCount]{};
    std::atomic<uint64_t> t5_res_sum{0};
    std::atomic<uint64_t> t5_bkt_sum{0};

    SRWLOCK      slow_lock = SRWLOCK_INIT;
    W3SlowSample top_ai[8]{};
};

static W3State g_w3{};

static inline uint64_t w3_qpc() noexcept {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<uint64_t>(li.QuadPart);
}

static double qpc_to_ms(uint64_t q) noexcept {
    return (static_cast<double>(q) * 1000.0) / static_cast<double>(g_w3.qpc_freq);
}

static W3ThreadSlot* w3_get_slot(uint32_t tid) noexcept {
    if (g_w3.tls_idx == TLS_OUT_OF_INDEXES || !g_w3.slots) return nullptr;
    auto* s = static_cast<W3ThreadSlot*>(TlsGetValue(g_w3.tls_idx));
    if (s) return s;
    const uint32_t idx = g_w3.slot_alloc.fetch_add(1u, std::memory_order_relaxed);
    if (idx >= kW3MaxThreads) return nullptr;
    s = &g_w3.slots[idx];
    s->tid = tid;
    s->depth = 0;
    s->in_c83590 = 0;
    s->eco_worker_hits = 0;
    TlsSetValue(g_w3.tls_idx, s);
    return s;
}

static void w3_update_max(std::atomic<uint64_t>& dst, uint64_t v) noexcept {
    uint64_t cur = dst.load(std::memory_order_relaxed);
    while (v > cur && !dst.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

static void w3_record_slow_ai(uint64_t dur, uint32_t tid, uint32_t tag, uint32_t month, uint32_t id) noexcept {
    if (dur < g_w3.qpc_freq / 200ULL) return; // >= 5ms only
    AcquireSRWLockExclusive(&g_w3.slow_lock);
    size_t min_i = 0;
    for (size_t i = 1; i < 8; ++i) {
        if (g_w3.top_ai[i].qpc < g_w3.top_ai[min_i].qpc) min_i = i;
    }
    if (dur > g_w3.top_ai[min_i].qpc) {
        g_w3.top_ai[min_i] = { dur, tid, tag, month, id };
    }
    ReleaseSRWLockExclusive(&g_w3.slow_lock);
}

static void w3_log_month(uint32_t m_idx, uint64_t total_qpc) noexcept {
    if (!g_w3.log_fn) return;
    char line[2400];
    size_t pos = 0;
    pos += static_cast<size_t>(std::snprintf(
        line + pos, sizeof(line) - pos,
        "[wave3_diag4] M#%u total=%.2fms ships=%u |",
        m_idx, qpc_to_ms(total_qpc),
        g_w3.eco_ship_total.load(std::memory_order_relaxed)));
    for (size_t i = 1; i < kW3Count && pos + 80 < sizeof(line); ++i) {
        const uint64_t c = g_w3.m_calls[i].load(std::memory_order_relaxed);
        if (c == 0) continue;
        const double ims = qpc_to_ms(g_w3.m_incl_qpc[i].load(std::memory_order_relaxed));
        const double sms = qpc_to_ms(g_w3.m_self_qpc[i].load(std::memory_order_relaxed));
        if (ims < 0.5 && sms < 0.5) continue;
        pos += static_cast<size_t>(std::snprintf(
            line + pos, sizeof(line) - pos,
            " %s=%.1f/%.1f(%llu)",
            kW3Specs[i].name, ims, sms,
            static_cast<unsigned long long>(c)));
    }
    g_w3.log_fn("%s", line);
}

static char gate_char(W3Gate g) noexcept {
    switch (g) {
    case W3Gate::AlwaysMonthly: return 'M';
    case W3Gate::AnyMonthly:    return 'A';
    case W3Gate::InEcoUpkeep:   return 'E';
    case W3Gate::InAIC83590:    return 'I';
    }
    return '?';
}

} // namespace

OptModuleResult init_diag_wave3(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "diag_wave3";
    if (!mts_env_bool(L"MTS_WAVE3_DIAG", false)) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_WAVE3_DIAG=0)");
        return res;
    }

    LARGE_INTEGER fq{};
    QueryPerformanceFrequency(&fq);
    g_w3.enabled = false;
    g_w3.qpc_freq = (fq.QuadPart > 0) ? static_cast<uint64_t>(fq.QuadPart) : 1ULL;
    g_w3.log_fn = ctx.log_fn;
    g_w3.tls_idx = TlsAlloc();
    g_w3.slots = static_cast<W3ThreadSlot*>(VirtualAlloc(
        nullptr, sizeof(W3ThreadSlot) * kW3MaxThreads, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (g_w3.tls_idx == TLS_OUT_OF_INDEXES || !g_w3.slots) {
        std::snprintf(res.summary, sizeof(res.summary), "alloc failed");
        return res;
    }
    g_w3.enabled = true;

    for (size_t i = 0; i < kW3Count; ++i) {
        const auto& s = kW3Specs[i];
        const uintptr_t target = ctx.exe_base + s.rva;
        if (mts_is_target_detoured(target)) {
            ++g_w3.skip;
            if (g_w3.log_fn) {
                g_w3.log_fn("[wave3_diag3] SKIP %-20s RVA=0x%08x (already_detoured)", s.name, s.rva);
            }
            continue;
        }
        const HookStatus st = hook_install_timing(
            target,
            static_cast<uint32_t>(i),
            reinterpret_cast<uintptr_t>(&w3_enter_thunk),
            s.sig,
            sizeof(s.sig),
            &g_w3.hooks[i]);
        if (st == HookStatus::Ok) {
            g_w3.hooked[i] = true;
            ++g_w3.ok;
        } else {
            ++g_w3.fail;
            if (g_w3.log_fn) {
                g_w3.log_fn("[wave3_diag3] FAIL %-20s RVA=0x%08x reason=%s", s.name, s.rva, hook_status_str(st));
            }
        }
    }

    res.enabled = (g_w3.ok > 0);
    res.installed = (g_w3.ok > 0);
    std::snprintf(res.summary, sizeof(res.summary),
                  "enabled v4 ok=%u skip=%u fail=%u", g_w3.ok, g_w3.skip, g_w3.fail);
    return res;
}

bool w3_diag_active() noexcept {
    return g_w3.enabled.load(std::memory_order_relaxed);
}

bool w3_in_c83590() noexcept {
    if (!g_w3.enabled.load(std::memory_order_relaxed) || g_w3.tls_idx == TLS_OUT_OF_INDEXES) {
        return false;
    }
    auto* const s = static_cast<W3ThreadSlot*>(TlsGetValue(g_w3.tls_idx));
    return (s != nullptr && s->in_c83590 > 0);
}

uint64_t w3_qpc_now() noexcept {
    return w3_qpc();
}

void w3_ext_add(uint32_t ext_id, uint64_t qpc_dur) noexcept {
    if (ext_id >= kW3ExtCount) return;
    g_w3.ext_calls[ext_id].fetch_add(1u, std::memory_order_relaxed);
    g_w3.ext_qpc[ext_id].fetch_add(qpc_dur, std::memory_order_relaxed);
}

void shutdown_diag_wave3(bool /*process_terminating*/) {
    if (!g_w3.enabled) return;
    g_w3.enabled = false;
    if (g_w3.log_fn) {
        const uint32_t m_raw = g_w3.month_count.load(std::memory_order_relaxed);
        const uint32_t mc = m_raw ? m_raw : 1u;
        const uint32_t tseen = g_w3.slot_alloc.load(std::memory_order_relaxed);
        uint32_t eco_threads = 0;
        for (uint32_t t = 0; t < tseen && t < kW3MaxThreads; ++t) {
            if (g_w3.slots[t].eco_worker_hits > 0) ++eco_threads;
        }
        g_w3.log_fn("[wave3_diag4] SUMMARY months=%u threads_seen=%u eco_worker_threads=%u t5_res_sum=%llu t5_bkt_sum=%llu (E/A/I incl/self = CPU-ms sum across threads)",
                    m_raw, tseen, eco_threads,
                    static_cast<unsigned long long>(g_w3.t5_res_sum.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(g_w3.t5_bkt_sum.load(std::memory_order_relaxed)));
        for (size_t i = 0; i < kW3Count; ++i) {
            const uint64_t c = g_w3.calls[i].load(std::memory_order_relaxed);
            if (c == 0 && g_w3.hooked[i]) continue;
            const uint64_t iq = g_w3.incl_qpc[i].load(std::memory_order_relaxed);
            const uint64_t sq = g_w3.self_qpc[i].load(std::memory_order_relaxed);
            const uint64_t mq = g_w3.max_qpc[i].load(std::memory_order_relaxed);
            g_w3.log_fn("[wave3_diag4]   %-20s g=%c hooked=%d calls=%llu incl=%.2fms (avg=%.2fms/mo) self=%.2fms (avg=%.2fms/mo) max=%.2fms",
                        kW3Specs[i].name,
                        gate_char(kW3Specs[i].gate),
                        g_w3.hooked[i] ? 1 : 0,
                        static_cast<unsigned long long>(c),
                        qpc_to_ms(iq), qpc_to_ms(iq) / mc,
                        qpc_to_ms(sq), qpc_to_ms(sq) / mc,
                        qpc_to_ms(mq));
        }
        for (size_t e = 0; e < kW3ExtCount; ++e) {
            const uint64_t ec = g_w3.ext_calls[e].load(std::memory_order_relaxed);
            const uint64_t eq = g_w3.ext_qpc[e].load(std::memory_order_relaxed);
            g_w3.log_fn("[wave3_diag4]   %-20s g=X calls=%llu incl=%.2fms (avg=%.2fms/mo)",
                        kW3ExtNames[e],
                        static_cast<unsigned long long>(ec),
                        qpc_to_ms(eq), qpc_to_ms(eq) / mc);
        }
        for (size_t i = 0; i < 8; ++i) {
            const auto& sp = g_w3.top_ai[i];
            if (sp.qpc == 0) continue;
            g_w3.log_fn("[wave3_diag4]   SLOW %-18s M#%u tid=%u cid=0x%08x dur=%.2fms",
                        kW3Specs[sp.id].name, sp.month, sp.tid, sp.tag, qpc_to_ms(sp.qpc));
        }
    }
}

} // namespace mts

extern "C" uintptr_t w3_on_enter(
    uint32_t   hook_id,
    uintptr_t  orig_ret_addr,
    uintptr_t  orig_rcx,
    uintptr_t* ret_addr_slot)
{
    using namespace mts;
    if (hook_id >= kW3Count) return 0u;
    const uintptr_t tramp = g_w3.hooks[hook_id].trampoline_addr;
    if (!g_w3.enabled) return tramp;

    const W3Gate gate = kW3Specs[hook_id].gate;
    if (hook_id != kIdMonthly) {
        if (g_w3.in_monthly.load(std::memory_order_acquire) <= 0) {
            return tramp;
        }
        if (gate == W3Gate::InEcoUpkeep &&
            g_w3.in_eco_upkeep.load(std::memory_order_acquire) <= 0) {
            return tramp;
        }
        if (gate == W3Gate::AlwaysMonthly &&
            g_w3.monthly_tid.load(std::memory_order_relaxed) != GetCurrentThreadId()) {
            return tramp;
        }
    }

    const uint32_t tid = GetCurrentThreadId();
    W3ThreadSlot* s = nullptr;
    if (gate == W3Gate::InAIC83590) {
        s = (g_w3.tls_idx != TLS_OUT_OF_INDEXES)
                ? static_cast<W3ThreadSlot*>(TlsGetValue(g_w3.tls_idx))
                : nullptr;
        if (!s || s->in_c83590 <= 0) return tramp;
    }

    bool entered_monthly = false;
    bool entered_eco = false;
    bool entered_ai = false;

    if (hook_id == kIdMonthly) {
        const int32_t prev = g_w3.in_monthly.fetch_add(1, std::memory_order_acq_rel);
        if (prev == 0) {
            g_w3.monthly_tid.store(tid, std::memory_order_release);
            for (size_t i = 0; i < kW3Count; ++i) {
                g_w3.m_calls[i].store(0, std::memory_order_relaxed);
                g_w3.m_incl_qpc[i].store(0, std::memory_order_relaxed);
                g_w3.m_self_qpc[i].store(0, std::memory_order_relaxed);
            }
            g_w3.eco_ship_total.store(0, std::memory_order_relaxed);
        } else if (g_w3.monthly_tid.load(std::memory_order_relaxed) != tid) {
            g_w3.in_monthly.fetch_sub(1, std::memory_order_release);
            return tramp;
        }
        entered_monthly = true;
    }

    if (!s) s = w3_get_slot(tid);
    if (!s) {
        if (entered_monthly) g_w3.in_monthly.fetch_sub(1, std::memory_order_release);
        return tramp;
    }

    const uintptr_t entry_rsp = reinterpret_cast<uintptr_t>(ret_addr_slot);
    const uintptr_t exit_thunk = reinterpret_cast<uintptr_t>(&w3_exit_thunk);

    while (s->depth > 0u) {
        const W3Frame& top = s->stack[s->depth - 1u];
        if (entry_rsp > top.entry_rsp ||
            (entry_rsp == top.entry_rsp && orig_ret_addr != exit_thunk)) {
            if (top.id == kIdMonthly) g_w3.in_monthly.fetch_sub(1, std::memory_order_release);
            if (top.id == kIdEcoUpkeep) g_w3.in_eco_upkeep.fetch_sub(1, std::memory_order_release);
            if (top.id == kIdAIC83590 && s->in_c83590 > 0) --s->in_c83590;
            --s->depth;
        } else {
            break;
        }
    }

    if (s->depth < kW3MaxDepth) {
        uint32_t tag = 0;
        if (hook_id == kIdAIC83590) {
            ++s->in_c83590;
            entered_ai = true;
            if (orig_rcx != 0u) {
                tag = *reinterpret_cast<const uint32_t*>(orig_rcx + 0x3a0u);
            }
        } else if (hook_id == kIdEcoUpkeep) {
            g_w3.in_eco_upkeep.fetch_add(1, std::memory_order_acq_rel);
            entered_eco = true;
            if (orig_rcx != 0u) {
                const uintptr_t mgr = *reinterpret_cast<const uintptr_t*>(orig_rcx);
                if (mgr != 0u) {
                    const uint32_t nships = *reinterpret_cast<const uint32_t*>(mgr + 0x14u);
                    g_w3.eco_ship_total.store(nships, std::memory_order_relaxed);
                }
            }
        } else if (hook_id == kIdEcoOneShip) {
            ++s->eco_worker_hits;
        } else if (hook_id == kIdEcoT5Lock && orig_rcx != 0u) {
            const int32_t nr = *reinterpret_cast<const int32_t*>(orig_rcx + 0x14u);
            const int32_t nb = *reinterpret_cast<const int32_t*>(orig_rcx + 0x2cu);
            if (nr > 0) g_w3.t5_res_sum.fetch_add(static_cast<uint64_t>(nr), std::memory_order_relaxed);
            if (nb > 0) g_w3.t5_bkt_sum.fetch_add(static_cast<uint64_t>(nb), std::memory_order_relaxed);
        }
        W3Frame& f = s->stack[s->depth++];
        f.orig_ret = orig_ret_addr;
        f.entry_rsp = entry_rsp;
        f.begin_qpc = w3_qpc();
        f.child_qpc = 0;
        f.id = hook_id;
        f.tag = tag;
        *ret_addr_slot = exit_thunk;
    } else {
        if (entered_monthly) g_w3.in_monthly.fetch_sub(1, std::memory_order_release);
        if (entered_eco) g_w3.in_eco_upkeep.fetch_sub(1, std::memory_order_release);
        if (entered_ai && s->in_c83590 > 0) --s->in_c83590;
    }

    return tramp;
}

extern "C" uintptr_t w3_on_exit(uintptr_t entry_rsp) {
    using namespace mts;
    const uint64_t end_qpc = w3_qpc();
    auto* const s = (g_w3.tls_idx != TLS_OUT_OF_INDEXES)
                        ? static_cast<W3ThreadSlot*>(TlsGetValue(g_w3.tls_idx))
                        : nullptr;
    if (!s || s->depth == 0u) return 0u;

    while (s->depth > 1u && s->stack[s->depth - 1u].entry_rsp < entry_rsp) {
        const W3Frame skipped = s->stack[--s->depth];
        if (skipped.id == kIdMonthly) g_w3.in_monthly.fetch_sub(1, std::memory_order_release);
        if (skipped.id == kIdEcoUpkeep) g_w3.in_eco_upkeep.fetch_sub(1, std::memory_order_release);
        if (skipped.id == kIdAIC83590 && s->in_c83590 > 0) --s->in_c83590;
    }

    const W3Frame f = s->stack[--s->depth];
    const uint64_t dur = (end_qpc >= f.begin_qpc) ? (end_qpc - f.begin_qpc) : 0u;
    const uint64_t self = (dur >= f.child_qpc) ? (dur - f.child_qpc) : 0u;

    bool recursive = false;
    for (uint32_t k = 0; k < s->depth; ++k) {
        if (s->stack[k].id == f.id) { recursive = true; break; }
    }

    g_w3.calls[f.id].fetch_add(1u, std::memory_order_relaxed);
    g_w3.m_calls[f.id].fetch_add(1u, std::memory_order_relaxed);
    g_w3.self_qpc[f.id].fetch_add(self, std::memory_order_relaxed);
    g_w3.m_self_qpc[f.id].fetch_add(self, std::memory_order_relaxed);
    if (!recursive) {
        g_w3.incl_qpc[f.id].fetch_add(dur, std::memory_order_relaxed);
        g_w3.m_incl_qpc[f.id].fetch_add(dur, std::memory_order_relaxed);
    }
    w3_update_max(g_w3.max_qpc[f.id], dur);

    if (f.id == kIdAIC83590) {
        if (s->in_c83590 > 0) --s->in_c83590;
        w3_record_slow_ai(dur, s->tid, f.tag, g_w3.month_count.load(std::memory_order_relaxed) + 1u, f.id);
    } else if (f.id == kIdEcoUpkeep) {
        g_w3.in_eco_upkeep.fetch_sub(1, std::memory_order_release);
    }

    if (s->depth > 0u) {
        s->stack[s->depth - 1u].child_qpc += dur;
    }

    if (f.id == kIdMonthly) {
        const int32_t rem = g_w3.in_monthly.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (rem == 0) {
            g_w3.monthly_tid.store(0, std::memory_order_release);
            const uint32_t m_idx = g_w3.month_count.fetch_add(1u, std::memory_order_relaxed) + 1u;
            w3_log_month(m_idx, dur);
        }
    }

    return f.orig_ret;
}
