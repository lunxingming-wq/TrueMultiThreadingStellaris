// Unit tests for opt_fleet_totals: made-up fleets, compared with a plain copy of the five loops of the game.
#include "fleet_totals.h"
#include "opt_fleet_totals.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#include <windows.h>

using namespace mts;
using namespace mts::fleet_totals;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

// The answers of the game about a fleet, kept in places the sums do not use.
constexpr size_t kFirst = 0x100, kSecond = 0x101, kLeft = 0x102;
static int  g_asked = 0;
static bool g_free  = false;
static bool __fastcall is_first(const uint8_t* f) { return ++g_asked, f[kFirst] != 0; }
static bool __fastcall is_second(const uint8_t* f) { return ++g_asked, f[kSecond] != 0; }
static bool __fastcall left_out(const uint8_t* f) { return f[kLeft] != 0; }
static bool second_is_free() { return g_free; }

template <class T>
static void put(uint8_t* p, size_t at, T v) { std::memcpy(p + at, &v, sizeof(v)); }

struct Galaxy {
    static constexpr size_t kBytes = 0x12a0;
    std::vector<uint8_t>        bytes;
    std::vector<const uint8_t*> entries;
    uint8_t                     table[0x40] = {};
    std::vector<int32_t>        ids;
    Game                        game{};

    Galaxy(std::mt19937_64& rng, int fleets) : bytes(kBytes * (fleets + 1)), entries(2u * fleets) {
        constexpr uint8_t kTypes[] = { 0, 0, 1, 4, 7, 10, 10 };
        for (int i = 0; i <= fleets; ++i) { // the last one is the stand-in
            uint8_t* const f  = &bytes[kBytes * i];
            const int32_t  id = static_cast<int32_t>((rng() % 3u) << 24 | static_cast<uint32_t>(i));
            put(f, kFleetId, id);
            for (const size_t at : { kPower, kPowerOther, kSize, kSizeOther }) put(f, at, static_cast<int64_t>(rng() % 2000000000000ull) - 500000000000ll);
            put(f, kFleetFlags, static_cast<uint32_t>(rng()));
            f[kFleetMarks] = static_cast<uint8_t>(rng());
            f[kFleetType]  = kTypes[rng() % std::size(kTypes)];
            f[kFirst]      = rng() % 4u == 0u;
            f[kSecond]     = f[kFirst] == 0 && rng() % 4u == 0u;
            f[kLeft]       = rng() % 2u;
            if (i == fleets) break;
            if (rng() % 16u) entries[2u * i + 1u] = f; // some places are empty
            const auto lot = rng() % 16u;
            ids.push_back(lot == 0u ? id ^ 0x01000000 : lot == 1u ? -1 : id); // some ids are out of date
        }
        put(table, game::kTableEntries, entries.data());
        put(table, game::kTableCount, static_cast<uint32_t>(fleets));
        game = { table, &bytes[kBytes * fleets], &is_first, &is_second, &left_out, &second_is_free };
    }
};

// 0x00A2A750, 0x00A2AA90, 0x00A2A890, 0x00A2A960 and 0x00810D30, instruction by instruction.
static Totals as_the_game(const Game& g, const std::vector<int32_t>& ids) {
    const auto type  = [](const uint8_t* f) { return f[kFleetType]; };
    const auto flag  = [](const uint8_t* f, int bit) { return (field<uint32_t>(f, kFleetFlags) >> bit & 1u) != 0; };
    const auto power = [&](const uint8_t* f) -> int64_t {
        if (!flag(f, 1)) return type(f) == 4 ? 0 : field<int64_t>(f, kPower);
        return type(f) == 10 && flag(f, 9) ? field<int64_t>(f, kPower) : 0;
    };
    Totals t;
    for (const int32_t id : ids) {
        const uint8_t* const f = find(g, id);
        const bool yes    = type(f) == 0 || (type(f) == 10 && flag(f, 9) && !g.left_out(f));
        const bool second = g.is_second(f) && g.second_is_free();
        const bool no     = g.is_first(f) || second;
        if (yes && (f[kFleetMarks] >> 4 & 1) && !no) t.at_3420 += field<int64_t>(f, kSize);
    }
    for (const int32_t id : ids) {
        const uint8_t* const f = find(g, id);
        if (type(f) != 0) {
            if (type(f) != 10 || !flag(f, 9)) continue;
            if (g.left_out(f)) continue;
        }
        if (!g.is_first(f) && !g.is_second(f)) t.at_3428 += field<int64_t>(f, kSizeOther);
    }
    for (const int32_t id : ids) {
        const uint8_t* const f = find(g, id);
        if (type(f) == 10 ? flag(f, 9) : type(f) == 0) t.at_33f8 += power(f);
    }
    for (const int32_t id : ids) {
        const uint8_t* const f = find(g, id);
        const bool first = g.is_first(f), second = g.is_second(f);
        if (!(type(f) == 10 && flag(f, 9)) && type(f) != 0) continue;
        if (!first && !second) t.at_3400 += power(f);
    }
    for (const int32_t id : ids) {
        const uint8_t* const f = find(g, id);
        const bool first = g.is_first(f), second = g.is_second(f);
        if (!(type(f) == 10 && flag(f, 9)) && type(f) != 0) continue;
        if (!first && !second) t.at_3408 += field<int64_t>(f, kPowerOther);
    }
    return t;
}

static void test_sums() {
    std::mt19937_64 rng(11);
    bool same = true, some = true;
    int  asked_new = 0, asked_game = 0;
    for (int turn = 0; turn < 3000; ++turn) {
        const Galaxy x(rng, 1 + static_cast<int>(rng() % 60u));
        g_free = turn % 2 != 0;
        int counted = -1;
        g_asked = 0;
        const Totals t = add_up(x.game, x.ids.data(), static_cast<int>(x.ids.size()), &counted);
        asked_new += g_asked;
        g_asked = 0;
        same = same && t == as_the_game(x.game, x.ids);
        asked_game += g_asked;
        some = some && counted >= 0 && counted <= static_cast<int>(x.ids.size());
    }
    check(same, "all five totals are those of the game, for 3000 made-up countries");
    check(some, "the number of fleets that count is plausible");
    check(asked_new * 4 < asked_game, "the first ship is looked up less than a quarter as often");

    // Each condition matters: flip one thing at a time and the copy of the game must follow.
    bool follows = true;
    int  changed = 0;
    for (int turn = 0; turn < 20000; ++turn) {
        Galaxy         x(rng, 1);
        uint8_t* const f = x.bytes.data();
        x.entries[1] = f;
        x.ids[0]     = field<int32_t>(f, kFleetId);
        const Totals before = add_up(x.game, x.ids.data(), 1);
        switch (rng() % 6u) {
        case 0: f[kFleetType] = static_cast<uint8_t>(rng() % 12u); break;
        case 1: put(f, kFleetFlags, field<uint32_t>(f, kFleetFlags) ^ (rng() % 2u ? 0x2u : 0x200u)); break;
        case 2: f[kFleetMarks] ^= 0x10u; break;
        case 3: f[kFirst] ^= 1u; break;
        case 4: f[kSecond] ^= 1u; break;
        default: f[kLeft] ^= 1u; break;
        }
        const Totals after = add_up(x.game, x.ids.data(), 1);
        changed += after == before ? 0 : 1;
        follows = follows && after == as_the_game(x.game, x.ids);
    }
    check(follows && changed > 4000, "every condition is looked at");

    const Game none{ nullptr, nullptr, &is_first, &is_second, &left_out, &second_is_free };
    check(add_up(none, nullptr, 0) == Totals{}, "a country without fleets");
}

static uint8_t* g_seen = nullptr;
static int64_t __fastcall work(uint8_t* country) {
    g_seen = country;
    return 0x123456789all;
}

// A function like the one of the game: the country in rbp, the result in rbx.
static void test_patch() {
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    const uint8_t head[] = { 0x55, 0x53, 0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0xe9 }; // push rbp; push rbx; sub rsp, 28h; mov rbp, rcx
    const uint8_t tail[] = { 0x48, 0x8b, 0xc3, 0x48, 0x83, 0xc4, 0x28, 0x5b, 0x5d, 0xc3 }; // mov rax, rbx; add rsp, 28h; pop rbx; pop rbp; ret
    constexpr int32_t kSkip = 40;
    std::memset(mem, 0xcc, 4096);
    std::memcpy(mem, head, sizeof(head));
    std::memcpy(mem + sizeof(head) + kPatch + kSkip, tail, sizeof(tail));
    uint8_t before[kPatch], other[kPatch] = {};
    std::memcpy(before, mem + sizeof(head), sizeof(before));
    const uintptr_t at = reinterpret_cast<uintptr_t>(mem) + sizeof(head);
    check(!replace_by_call(at, other, kSkip, &work) && mem[sizeof(head)] == 0xcc, "other code is left alone");
    check(replace_by_call(at, before, kSkip, &work), "the sums are replaced");
    uint8_t country = 0;
    check(reinterpret_cast<int64_t(__fastcall*)(uint8_t*)>(mem)(&country) == 0x123456789all && g_seen == &country, "the country goes in, the last sum comes out");
    mts_uninstall_all_detours();
    check(std::memcmp(mem + sizeof(head), before, sizeof(before)) == 0, "taken back on unload");
    VirtualFree(mem, 0, MEM_RELEASE);
}

static void test_init() {
    MtContext ctx;
    SetEnvironmentVariableW(L"MTS_OPT_FLEET_TOTALS_MASK", nullptr);
    auto r = init_opt_fleet_totals(ctx);
    check(!r.enabled && !r.installed, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_FLEET_TOTALS_MASK", L"1");
    r = init_opt_fleet_totals(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "stays off without the game");
    void* const fake = VirtualAlloc(nullptr, 0x00d8b000u, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    ctx.exe_base = reinterpret_cast<uintptr_t>(fake);
    r = init_opt_fleet_totals(ctx);
    check(fake && !r.installed, "stays off when the game code differs");
    VirtualFree(fake, 0, MEM_RELEASE);
}

int main() {
    test_sums();
    test_patch();
    test_init();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
