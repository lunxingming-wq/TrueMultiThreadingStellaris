// Unit tests for opt_combat_sweep: random fleets, compared with the original two passes.
#include "combat_sweep.h"
#include "opt_combat_sweep.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <random>
#include <thread>
#include <vector>

using namespace mts;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok || g_pass < 40) std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

static constexpr size_t kFleetSize = 0x1400;

template <class T>
static void put(uint8_t* p, size_t at, T v) { std::memcpy(p + at, &v, sizeof(T)); }

struct World {
    std::vector<uint8_t>  mem;
    std::vector<uint8_t*> slots;
    std::vector<uint32_t> handles;
    std::vector<uint8_t>  null_fleet;
    uint8_t               pool[0x28] = {};

    World(uint32_t seed, int32_t n, int war) : mem(static_cast<size_t>(n) * kFleetSize), slots(static_cast<size_t>(n) * 2u),
                                               null_fleet(kFleetSize) {
        std::mt19937 r(seed);
        const auto pick = [&r](uint32_t k) { return r() % k; };
        for (int32_t i = 0; i < n; ++i) {
            uint8_t* const f = mem.data() + static_cast<size_t>(i) * kFleetSize;
            slots[static_cast<size_t>(i) * 2u + 1u] = pick(50) ? f : nullptr;
            const uint32_t handle = (pick(3) << 24) | static_cast<uint32_t>(i);
            put(f, fleet_at::kHandle, pick(40) ? handle : handle ^ 0x01000000u); // now and then a stale handle
            handles.push_back(handle);
            put(f, fleet_at::kState, pick(20) ? 2u : pick(7));
            put(f, fleet_at::kFlags, (pick(30) ? 0u : 1u << 21) | (pick(15) ? 1u << 10 : 0u) | pick(256));
            f[fleet_at::kKind] = static_cast<uint8_t>(pick(25) ? pick(12) : 12);
            const int32_t ships = static_cast<int32_t>(pick(5));
            put(f, fleet_at::kShips, ships);
            put(f, fleet_at::kLostShips, static_cast<int32_t>(pick(2)));
            put(f, fleet_at::kHiddenShips, static_cast<int32_t>(pick(8) ? 0 : pick(4)));
            uint8_t* const c = f + fleet_at::kCombat;
            put(c, 0x78, f);
            if (war && !pick(static_cast<uint32_t>(war))) put(c, combat_at::kFights, 1 + static_cast<int32_t>(pick(3)));
            put(c, combat_at::kTargets, pick(9) ? 0 : static_cast<int32_t>(pick(5)) - 1);
            put(c, combat_at::kContacts, pick(9) ? 0 : 1);
            c[combat_at::kSighted] = pick(9) ? 0 : 1;
        }
        put(null_fleet.data(), fleet_at::kFlags, 0u);
        rebind();
    }
    World(const World& o) : mem(o.mem), slots(o.slots), handles(o.handles), null_fleet(o.null_fleet) {
        for (size_t i = 1; i < slots.size(); i += 2) {
            if (slots[i]) slots[i] = mem.data() + (o.slots[i] - o.mem.data());
        }
        for (size_t i = 0; i < mem.size(); i += kFleetSize) put(mem.data() + i, fleet_at::kCombat + 0x78, mem.data() + i);
        rebind();
    }
    void rebind() {
        put(pool, 0x18, slots.data());
        put(pool, 0x20, static_cast<uint32_t>(slots.size() / 2u));
    }
    FleetList list() { return { handles.data(), pool, null_fleet.data() }; }
    int64_t   count() const { return static_cast<int64_t>(handles.size()); }
    int64_t   index_of(const uint8_t* combat) const { return (combat - fleet_at::kCombat - mem.data()) / static_cast<int64_t>(kFleetSize); }
};

static World* g_world = nullptr;
static uint32_t g_enemies = 0; // one fleet in this many meets an enemy; 0 = peace
static std::vector<int64_t> g_order;

// Stand-in for 0xE96010: changes only its own fleet.
static void __fastcall search(uint8_t* c) {
    CombatSearch::clear_results(c);
    const uint8_t* const f = fleet_field<uint8_t*>(c, 0x78);
    const uint32_t h = fleet_field<uint32_t>(f, fleet_at::kHandle) * 2654435761u;
    if (g_enemies == 0u || h % g_enemies != 0u) return;
    put(c, combat_at::kTargets, static_cast<int32_t>(h >> 28 & 3u));
    put(c, combat_at::kContacts, static_cast<int32_t>(h >> 30 & 1u));
    c[combat_at::kSighted] = static_cast<uint8_t>(h >> 31);
}

// Stand-in for 0xE97860: ends or starts fights, also for other fleets before and after it.
static void __fastcall resolve(uint8_t* c) {
    const int64_t i = g_world->index_of(c);
    g_order.push_back(i);
    put(c, combat_at::kFights, fleet_field<int32_t>(c, combat_at::kFights) + fleet_field<int32_t>(c, combat_at::kTargets) - 1);
    for (const int64_t other : { (i * 7 + 3) % g_world->count(), i + 1 }) {
        if (other >= g_world->count() || (i & 3) != 0) continue;
        uint8_t* const o = g_world->mem.data() + static_cast<size_t>(other) * kFleetSize;
        put(o + fleet_at::kCombat, combat_at::kFights, static_cast<int32_t>(i % 5));
        if (i % 11 == 0) put(o, fleet_at::kState, 5u);
    }
}

static bool is_valid(uint8_t* fleet) { return fleet[0x100] == 0; }

// The two loops as the game has them.
static void original(World& w) {
    const FleetList l = w.list();
    for (int64_t i = 0; i < w.count(); ++i) {
        uint8_t* const f = l.at(i);
        if (fleet_gone(f)) continue;
        uint8_t* const c = f + fleet_at::kCombat;
        CombatSearch::clear_results(c);
        if (fleet_never_fights(f) || !(fleet_field<uint32_t>(f, fleet_at::kFlags) >> 10 & 1u) || f[fleet_at::kKind] == 0x0c) continue;
        search(c);
    }
    for (int64_t i = 0; i < w.count(); ++i) {
        uint8_t* const f = l.at(i);
        if (!is_valid(f) || fleet_gone(f)) continue;
        const int32_t ships = fleet_field<int32_t>(f, fleet_at::kShips), hidden = fleet_field<int32_t>(f, fleet_at::kHiddenShips);
        if (ships != 0 && hidden > 0 && hidden >= ships - fleet_field<int32_t>(f, fleet_at::kLostShips)) continue;
        uint8_t* const c = f + fleet_at::kCombat;
        if (fleet_never_fights(f) || !combat_has_work(c)) continue;
        resolve(c);
    }
}

static void swept(World& w, CombatSweep& sweep, uint32_t threads) {
    CombatSearch job;
    job.list  = w.list();
    job.count = w.count();
    job.body  = &search;
    std::vector<std::thread> pool;
    for (uint32_t t = 1; t < threads; ++t) pool.emplace_back([&job, t, threads] { CombatSearch::worker(t, threads, &job); });
    CombatSearch::worker(0u, threads, &job);
    for (auto& t : pool) t.join();
    job.finish(sweep);
    combat_resolve(sweep, w.list(), w.count(), is_valid, &resolve);
}

static bool same(World& a, World& b) {
    for (size_t i = 0; i < a.mem.size(); i += kFleetSize) {
        put(a.mem.data() + i, fleet_at::kCombat + 0x78, uint64_t{ 0 });
        put(b.mem.data() + i, fleet_at::kCombat + 0x78, uint64_t{ 0 });
    }
    return a.mem == b.mem;
}

int main() {
    uint64_t idle = 0, partial = 0, checked = 0;
    bool     memory_ok = true, order_ok = true, verify_ok = true;
    for (uint32_t seed = 1; seed <= 300u; ++seed) {
        const int32_t n   = seed % 10u == 0u ? 1 + static_cast<int32_t>(seed % 40u) : 200 + static_cast<int32_t>(seed);
        const int     war = seed % 3u == 0u ? 0 : static_cast<int>(seed % 90u) + 2;
        World a(seed, n, war);
        for (size_t i = 0; i < a.mem.size(); i += kFleetSize) a.mem[i + 0x100] = (seed * i / kFleetSize) % 37u == 5u;
        g_enemies = seed % 4u == 0u ? 0u : seed % 60u + 1u;
        World b(a), c(a);
        g_world = &a; g_order.clear(); original(a);
        const auto want = g_order;
        CombatSweep sweep, verify;
        verify.verify = true;
        g_world = &b; g_order.clear(); swept(b, sweep, 1u + seed % 5u);
        order_ok = order_ok && g_order == want;
        g_world = &c; g_order.clear(); swept(c, verify, 1u + seed % 3u);
        verify_ok = verify_ok && g_order == want && verify.mismatches == 0u;
        memory_ok = memory_ok && same(a, b) && same(a, c);
        idle += sweep.idle;
        partial += sweep.skipped > 0u && sweep.idle == 0u;
        checked += want.size();
        if (g_order != want) std::printf("seed %u: %zu handled, %zu expected\n", seed, g_order.size(), want.size());
    }
    check(order_ok, "the same fleets are handled in the same order");
    check(memory_ok, "all fleets end in the same state");
    check(verify_ok, "VERIFY walks everything and finds nothing missed");
    check(idle > 10u && partial > 10u && checked > 1000u, "the worlds cover peace, war and everything between");
    std::printf("idle %llu, partly skipped %llu, handled %llu\n", static_cast<unsigned long long>(idle),
                static_cast<unsigned long long>(partial), static_cast<unsigned long long>(checked));

    // Pass 2 without a matching pass 1 must look at everything.
    {
        World w(5u, 300, 4), v(w);
        CombatSweep sweep;
        sweep.first_work = CombatSweep::kNoWork;
        sweep.counted    = 299;
        g_enemies = 0u;
        g_world = &w; g_order.clear();
        combat_resolve(sweep, w.list(), w.count(), is_valid, &resolve);
        check(!g_order.empty() && sweep.skipped == 0u, "a different fleet count means no skipping");
        g_world = &v; g_order.clear();
        sweep.first_work = CombatSweep::kNoWork;
        combat_resolve(sweep, v.list(), v.count(), is_valid, &resolve);
        check(!g_order.empty() && sweep.skipped == 0u, "the result of pass 1 is used only once");
    }
    // VERIFY notices a missed fleet and still handles it.
    {
        World w(5u, 300, 4);
        CombatSweep sweep;
        sweep.verify     = true;
        sweep.first_work = CombatSweep::kNoWork;
        sweep.counted    = 300;
        g_world = &w; g_order.clear();
        combat_resolve(sweep, w.list(), w.count(), is_valid, &resolve);
        check(sweep.mismatches == g_order.size() && !g_order.empty(), "VERIFY counts and repairs missed fleets");
    }

    MtContext ctx{};
    SetEnvironmentVariableW(L"MTS_OPT_COMBAT_SWEEP_MASK", nullptr);
    check(!combat_sweep::init_opt_combat_sweep(ctx).enabled && !g_combat_sweep.on, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_COMBAT_SWEEP_MASK", L"1");
    SetEnvironmentVariableW(L"MTS_OPT_COMBAT_SWEEP_VERIFY", L"1");
    check(combat_sweep::init_opt_combat_sweep(ctx).installed && g_combat_sweep.on && g_combat_sweep.verify, "switches are read");
    combat_sweep::shutdown_opt_combat_sweep(false);
    check(!g_combat_sweep.on, "off after shutdown");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
