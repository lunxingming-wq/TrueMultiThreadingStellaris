// Unit tests for opt_idle_fleet: random fleets, compared with a copy of the original step.
#include "idle_fleet.h"
#include "opt_idle_fleet.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include <windows.h>

using namespace mts;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

template <class T>
static void put(uint8_t* p, size_t at, T v) { std::memcpy(p + at, &v, sizeof(v)); }

static constexpr size_t   kSize    = IdleFleets::kFleetSize;
static constexpr uint32_t kSystems = 50;

static const uint8_t* __fastcall place_of(void* self) { return static_cast<const uint8_t*>(self) + 0x550; } // 0x00D9ACD0
static const void* const g_place_vtable[2] = { nullptr, reinterpret_cast<const void*>(&place_of) };

struct World {
    std::vector<uint8_t>        fleets;
    std::vector<uint8_t>        systems = std::vector<uint8_t>(kSystems * 0x40u);
    std::vector<const uint8_t*> slots   = std::vector<const uint8_t*>(kSystems * 2u);
    uint8_t                     pool[0x28]{};
    uint8_t                     none[0x10]{};
    const uint8_t*              pool_ptr = pool;
    const uint8_t*              none_ptr = none;
    size_t                      count;

    World(uint32_t seed, size_t n) : fleets(n * kSize), count(n) {
        std::mt19937 rng(seed);
        const auto pick = [&](uint32_t k) { return rng() % k; };
        for (auto& b : fleets) b = static_cast<uint8_t>(rng());
        for (uint32_t i = 0; i < kSystems; ++i) {
            put(systems.data() + i * 0x40u, 8, i | 0x03000000u);
            slots[i * 2u + 1u] = pick(10) ? systems.data() + i * 0x40u : nullptr;
        }
        put(pool, 0x18, slots.data());
        put(pool, 0x20, kSystems);
        put(none, 8, 0xffffffffu);
        for (size_t i = 0; i < n; ++i) {
            uint8_t* const f = fleet(i);
            uint8_t* const c = f + fleet_at::kCombat;
            put(f, fleet_at::kPlace, &g_place_vtable[0]);
            put(f, fleet_at::kPlaceSystem, (pick(kSystems + 5u)) | (pick(8) ? 0x03000000u : 0x04000000u)); // some stale or too large
            put(f, fleet_at::kFlags, (rng() & ~(1u << 5 | 1u << 21)) | (pick(9) ? 0u : 1u << 5) | (pick(9) ? 0u : 1u << 21));
            put(f, fleet_at::kShips, pick(4));
            put(f, fleet_at::kOrders, pick(5) ? 0 : 1);
            put(f, fleet_at::kDoneOrders, pick(9) ? 0 : 2);
            put(c, combat_at::kFights, pick(6) ? 0 : 3);
            put(c, combat_at::kOwner, f);
            if (pick(2)) { // as the step before left it
                put(c, combat_at::kCleared, uint64_t{ 0 });
                put(c, combat_at::kClearedFlags, uint16_t{ 0 });
            }
        }
    }
    uint8_t* fleet(size_t i) { return fleets.data() + i * kSize; }
    void     attach(IdleFleets& s) { s.systems = &pool_ptr; s.null_system = &none_ptr; }
};

static World* g_world;
static int    g_original_runs, g_heavy_runs;

// 0x003AA710 for one number, as compiled.
static int64_t original_divide(int64_t x, int64_t d) {
    if (static_cast<uint64_t>(x) + 0x53e2d6238da3ull <= 0xa7c5ac471b46ull) return x * 100000 / d;
    const int64_t whole = x / 100000 * 100000;
    return (x - whole) * 100000 / d + whole % d * 100000 / d + whole / d * 100000;
}

// 0x00D7EAF0 -> 0x00D9D190, 0x00E95320 -> 0x00E9AFC0, 0x001C7060, read from the machine code.
static void original_step(uint8_t* f) {
    ++g_original_runs;
    const uint32_t flags = fleet_field<uint32_t>(f, 0x1268);
    if (flags >> 5 & 1u) return;
    if (!(flags >> 21 & 1u)) {
        uint8_t* const c = f + 0x798;
        const int32_t fights = fleet_field<int32_t>(c, 0x1c);
        if (fights != 0) {
            ++g_heavy_runs;
            put(f, 0x700, fleet_field<uint32_t>(f, 0x700) + 1u); // stands for everything a fight does
        } else {
            const int64_t one = (int64_t{ fights } + 1) * 100000;
            const int64_t x = original_divide(fleet_field<int64_t>(c, 0x50), one), y = original_divide(fleet_field<int64_t>(c, 0x58), one);
            const uint32_t handle = fleet_field<uint32_t>(f, 0x5a8);
            const uint8_t* system = nullptr;
            if ((handle & 0xffffffu) < kSystems) system = g_world->slots[(handle & 0xffffffu) * 2u + 1u];
            if (!system || fleet_field<uint32_t>(system, 8) != handle) system = g_world->none;
            put(c, 0x50, x);
            put(c, 0x58, y);
            put(c, 0x60, uint64_t{ 0 });
            put(c, 0x68, fleet_field<uint32_t>(system, 8));
            put(c, 0x6c, uint16_t{ 0 });
        }
    }
    put(f, 0x123c, 0);
    if (fleet_field<int32_t>(f, 0x1224) != 0) {
        ++g_heavy_runs;
        put(f, 0x704, fleet_field<uint32_t>(f, 0x704) + 1u); // stands for everything an order does
    }
}

static void step_all(World& w, IdleFleets& s) {
    g_world = &w;
    w.attach(s);
    for (size_t i = 0; i < w.count; ++i) {
        IdleFleets::request(w.fleet(i));
        if (!s.handle(w.fleet(i), original_step)) original_step(w.fleet(i));
    }
    s.pass_done(static_cast<int64_t>(w.count));
}

int main() {
    // Dividing by 1 changes no position, however large.
    bool same = true;
    std::mt19937_64 rng(7);
    for (int i = 0; i < 2'000'000; ++i) {
        const int64_t v = static_cast<int64_t>(rng()) >> (rng() % 64u);
        same = same && original_divide(v, 100000) == v;
    }
    for (const int64_t v : { int64_t{ 0 }, int64_t{ -1 }, INT64_MAX, INT64_MIN, 0x53e2d6238da3ll, 0x53e2d6238da4ll, -0x53e2d6238da3ll, -0x53e2d6238da4ll }) {
        same = same && original_divide(v, 100000) == v;
    }
    check(same, "a position divided by 1 is the same position");

    int differences = 0, settled = 0, saved = 0, heavy_a = 0, heavy_b = 0;
    for (uint32_t seed = 1; seed <= 60; ++seed) {
        World a(seed, 300), b(seed, 300);
        for (size_t i = 0; i < b.count; ++i) put(b.fleet(i) + fleet_at::kCombat, combat_at::kOwner, b.fleet(i));
        IdleFleets off, on;
        on.on = true;
        for (int pass = 0; pass < 3; ++pass) {
            g_original_runs = g_heavy_runs = 0;
            step_all(a, off);
            const int all = g_original_runs;
            heavy_a += g_heavy_runs;
            g_original_runs = g_heavy_runs = 0;
            step_all(b, on);
            saved += all - g_original_runs;
            heavy_b += g_heavy_runs;
        }
        settled += static_cast<int>(on.settled);
        for (size_t i = 0; i < a.count; ++i) { // the owner is an address and differs between the worlds
            put(a.fleet(i) + fleet_at::kCombat, combat_at::kOwner, uint64_t{ 0 });
            put(b.fleet(i) + fleet_at::kCombat, combat_at::kOwner, uint64_t{ 0 });
            differences += std::memcmp(a.fleet(i), b.fleet(i), kSize) != 0;
        }
    }
    check(differences == 0, "54,000 steps leave every byte of the fleets as the original does");
    check(settled > 25000 && saved == settled, "idle fleets no longer reach the original");
    check(heavy_a > 1000 && heavy_a == heavy_b, "every fight and every order still does");

    World v(99, 400);
    IdleFleets s;
    s.on = s.verify = true;
    g_original_runs = 0;
    step_all(v, s);
    check(s.settled > 0 && s.mismatches == 0 && g_original_runs == 400, "VERIFY runs the original for all and finds no difference");
    v.none_ptr = v.systems.data(); // settle() now sees another "no system" than the original
    World v2(100, 400);
    g_world = &v2;
    v2.attach(s);
    s.null_system = &v.none_ptr;
    for (size_t i = 0; i < v2.count; ++i) (void)s.handle(v2.fleet(i), original_step);
    check(s.mismatches > 0, "VERIFY reports a difference");
    World v3(100, 400);
    g_world = &v3;
    for (size_t i = 0; i < v3.count; ++i) if (IdleFleets::is_idle(v3.fleet(i))) original_step(v3.fleet(i));
    bool kept = true;
    for (size_t i = 0; i < v3.count; ++i) {
        put(v2.fleet(i) + fleet_at::kCombat, combat_at::kOwner, uint64_t{ 0 });
        put(v3.fleet(i) + fleet_at::kCombat, combat_at::kOwner, uint64_t{ 0 });
        kept = kept && std::memcmp(v2.fleet(i), v3.fleet(i), kSize) == 0;
    }
    check(kept, "and keeps the result of the original");

    World o(5, 50);
    for (size_t i = 0; i < o.count; ++i) put(o.fleet(i) + fleet_at::kCombat, combat_at::kOwner, o.fleet((i + 1) % o.count));
    bool refused = true;
    for (size_t i = 0; i < o.count; ++i) refused = refused && !IdleFleets::is_idle(o.fleet(i));
    check(refused, "a fight that belongs to another fleet is left to the original");

    IdleFleets::request(nullptr);
    IdleFleets::request(reinterpret_cast<const uint8_t*>(~uintptr_t{ 0 } - 0x100u));
    check(true, "a bad address does no harm");

    MtContext ctx{};
    SetEnvironmentVariableW(L"MTS_OPT_IDLE_FLEET_MASK", nullptr);
    check(!idle_fleet::init_opt_idle_fleet(ctx).enabled && !g_idle_fleets.on, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_IDLE_FLEET_MASK", L"1");
    OptModuleResult r = idle_fleet::init_opt_idle_fleet(ctx);
    check(r.enabled && !r.installed && !g_idle_fleets.on, "stays off without the game");
    ctx.exe_base = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x03400000u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    r = idle_fleet::init_opt_idle_fleet(ctx);
    check(ctx.exe_base != 0 && r.enabled && !r.installed && !g_idle_fleets.on, "stays off when the game code differs");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
