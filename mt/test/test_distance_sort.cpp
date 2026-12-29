// Unit tests for opt_distance_sort: the country check is kept for one sort and no longer.
#include "country_read_scope.h"
#include "opt_distance_sort.h"

#include <cstdio>
#include <cstring>
#include <thread>
#include <windows.h>

using namespace mts::distance_sort;
using mts::t_country_read_scope;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

static int  g_country, g_other, g_snapshot;
static bool g_seen_inside = false, g_empty_at_start = false, g_verify_inside = false;
static bool g_other_thread_empty = false;
static int  g_nested = 0;
static uint8_t* g_image = nullptr;

// Runs where the game would compare entries.
static void inside_sort() {
    auto& s = t_country_read_scope;
    g_empty_at_start = s.find(&g_country, 7u, false) == nullptr;
    s.keep(&g_country, 7u, false, &g_snapshot);
    g_seen_inside   = s.find(&g_country, 7u, false) == &g_snapshot;
    g_verify_inside = s.verify;
    std::thread([] { g_other_thread_empty = t_country_read_scope.find(&g_country, 7u, false) == nullptr; }).join();
    if (g_nested > 0) {
        --g_nested;
        reinterpret_cast<void (__fastcall*)(void*, const int*)>(g_image + kSort)(reinterpret_cast<void*>(&inside_sort), nullptr);
        check(s.find(&g_country, 7u, false) == &g_snapshot, "a sort inside a sort does not end the outer one");
    }
}

int main() {
    auto& s = t_country_read_scope;
    s.keep(&g_country, 7u, false, &g_snapshot);
    check(!s.find(&g_country, 7u, false), "nothing is kept outside a scope");
    s.enter();
    check(!s.find(&g_country, 7u, false), "a new scope starts empty");
    s.keep(&g_country, 7u, false, &g_snapshot);
    check(s.find(&g_country, 7u, false) == &g_snapshot, "kept inside the scope");
    check(!s.find(&g_other, 7u, false), "another country is checked on its own");
    check(!s.find(&g_country, 8u, false), "a new galaxy graph is checked again");
    check(!s.find(&g_country, 7u, true), "the always open list is separate");
    s.leave();
    check(!s.find(&g_country, 7u, false) && s.depth == 0u, "forgotten when the scope ends");

    g_image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x3a68000u, MEM_RESERVE, PAGE_NOACCESS));
    for (const uint32_t at : { kSort & ~0xfffu, kCompare & ~0xfffu }) {
        VirtualAlloc(g_image + at, 0x1000, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    }
    mts::MtContext ctx{};
    ctx.exe_base = reinterpret_cast<uintptr_t>(g_image);
    SetEnvironmentVariableW(L"MTS_OPT_DISTANCE_SORT_MASK", nullptr);
    mts::OptModuleResult r = init_opt_distance_sort(ctx);
    check(!r.enabled && !r.installed, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_DISTANCE_SORT_MASK", L"1");
    std::memcpy(g_image + kSort, kSortSig, sizeof(kSortSig));
    r = init_opt_distance_sort(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "refuses when the comparison differs");
    std::memcpy(g_image + kCompare, kCompareSig, sizeof(kCompareSig));
    // Stand-in body after the known bytes: call the "list" as a function, undo the push, return.
    const uint8_t body[] = { 0x48, 0x83, 0xec, 0x20, 0xff, 0xd1, 0x48, 0x83, 0xc4, 0x20, 0x41, 0x5e, 0xc3 };
    std::memcpy(g_image + kSort + sizeof(kSortSig), body, sizeof(body));
    SetEnvironmentVariableW(L"MTS_OPT_DISTANCE_SORT_VERIFY", L"1");
    r = init_opt_distance_sort(ctx);
    check(r.installed && r.hooks_ok == 1u, "installs on the known code");

    const auto sort = reinterpret_cast<void (__fastcall*)(void*, const int*)>(g_image + kSort);
    sort(reinterpret_cast<void*>(&inside_sort), nullptr);
    check(g_seen_inside && g_verify_inside, "a sort opens a scope and passes the verify switch on");
    check(g_other_thread_empty, "other threads do not see it");
    check(!s.find(&g_country, 7u, false) && s.depth == 0u, "the scope ends with the sort");
    sort(reinterpret_cast<void*>(&inside_sort), nullptr);
    check(g_empty_at_start, "the next sort checks again");
    g_nested = 1;
    sort(reinterpret_cast<void*>(&inside_sort), nullptr);
    check(s.depth == 0u, "nested sorts are balanced");
    shutdown_opt_distance_sort(false);

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
