#include "opt_distance_sort.h"

#include "country_read_scope.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace mts::distance_sort {
namespace {

constexpr uint64_t kLogEvery = 512u;

using SortFn = void (__fastcall*)(void* list, const int* order);
SortFn   o_sort = nullptr;
MtLogFn  g_log = nullptr;
bool     g_verify = false;

std::atomic<uint64_t> g_sorts{ 0 };
std::atomic<uint64_t> g_reused{ 0 };
std::atomic<uint64_t> g_mismatches{ 0 };

struct Scope {
    CountryReadScope& s;
    Scope() noexcept : s(t_country_read_scope) {
        s.enter();
        s.verify = g_verify;
    }
    ~Scope() {
        s.leave();
        if (s.depth != 0u) return;
        g_reused.fetch_add(s.reused, std::memory_order_relaxed);
        g_mismatches.fetch_add(s.mismatches, std::memory_order_relaxed);
        s.reused = s.mismatches = 0u;
    }
};

void __fastcall hk_sort(void* list, const int* order) {
    {
        const Scope scope;
        o_sort(list, order);
    }
    const uint64_t n = g_sorts.fetch_add(1u, std::memory_order_relaxed) + 1u;
    if (g_log && (n == 1u || n % kLogEvery == 0u)) {
        g_log("DISTSORT sorts=%llu reused=%llu verify=%d mismatches=%llu", static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(g_reused.load(std::memory_order_relaxed)), g_verify ? 1 : 0,
              static_cast<unsigned long long>(g_mismatches.load(std::memory_order_relaxed)));
    }
}

template <size_t N>
bool matches(uintptr_t at, const uint8_t (&sig)[N]) noexcept {
    return std::memcmp(reinterpret_cast<const void*>(at), sig, N) == 0;
}

} // namespace

OptModuleResult init_opt_distance_sort(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_distance_sort";
    if ((mts_env_int(L"MTS_OPT_DISTANCE_SORT_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_DISTANCE_SORT_MASK=0)");
        return res;
    }
    res.enabled = true;
    if (!ctx.exe_base || !matches(ctx.exe_base + kSort, kSortSig) || !matches(ctx.exe_base + kCompare, kCompareSig)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    g_log    = ctx.log_fn;
    g_verify = mts_env_bool(L"MTS_OPT_DISTANCE_SORT_VERIFY", false);
    res.installed = mts_install_detour("distance_sort", ctx.exe_base + kSort, reinterpret_cast<void*>(&hk_sort),
                                       reinterpret_cast<void**>(&o_sort), kSortSig, sizeof(kSortSig));
    res.hooks_ok     = res.installed ? 1u : 0u;
    res.hooks_failed = res.installed ? 0u : 1u;
    std::snprintf(res.summary, sizeof(res.summary), "%s verify=%d", res.installed ? "ACTIVE" : "failed", g_verify ? 1 : 0);
    return res;
}

void shutdown_opt_distance_sort(bool process_terminating) {
    (void)process_terminating; // Detours are removed centrally by mts_uninstall_all_detours().
}

void append_opt_distance_sort_json(char* buf, size_t buf_cap, size_t* pos) {
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"sorts\": %llu, \"reused\": %llu, \"mismatches\": %llu}",
                     static_cast<unsigned long long>(g_sorts.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(g_reused.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(g_mismatches.load(std::memory_order_relaxed)));
}

} // namespace mts::distance_sort
