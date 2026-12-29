#include "opt_fleet_totals.h"

#include "fleet_totals.h"
#include "game_code.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace mts::fleet_totals {
namespace {

constexpr uint32_t kFrom = 0x00810c98u; // the first of the five sums; rbp is the country
constexpr uint32_t kTo   = 0x00810de0u; // behind the last one, which is in rbx
constexpr uint8_t  kBefore[kPatch] = {
    0x48, 0x8d, 0x8d, 0x48, 0x31, 0x00, 0x00, // lea  rcx, [rbp + 3148h]
    0xe8, 0xac, 0x9a, 0x21, 0x00,             // call 0x00A2A750
    0x48, 0x8d, 0x8d, 0x48, 0x31, 0x00, 0x00, // lea  rcx, [rbp + 3148h]
    0x48, 0x8b, 0x10, 0x48,                   // mov  rdx, [rax]; first byte of the next one
};

constexpr uint32_t kTable    = 0x03357ba0u; // -> table of all fleets
constexpr uint32_t kNoFleet  = 0x03358130u; // -> fleet
constexpr uint32_t kSettings = 0x03359b98u; // -> settings, read at 0x00A2A804
constexpr uint32_t kIsFirst  = 0x00d8a080u;
constexpr uint32_t kIsSecond = 0x00d8a110u;
constexpr uint32_t kLeftOut  = 0x00f9bed0u;

constexpr size_t kList         = 0x3148; // object with the ids of the fleets
constexpr size_t kFleetIds     = 0x3160; // int32_t*
constexpr size_t kFleetCount   = 0x316c; // int
constexpr size_t kRules        = 0x550;  // inside the settings
constexpr size_t kSecondLimit  = 0x178;  // int, -1 = no limit of its own

constexpr uint64_t kLogEvery = 16384u; // countries

constexpr game::Code kCodes[] = {
    { 0x00810be0u, 0x00810e20u, 0x67ffd3c94dc01c14ull },
    { 0x00a2a750u, 0x00a2a884u, 0xaf6f472264fe167bull }, // 0x3420
    { 0x00a2aa90u, 0x00a2ab7au, 0x216b1707fc9edf57ull }, // 0x3428
    { 0x00a2a890u, 0x00a2a957u, 0xb6b63d955b1808e4ull }, // 0x33F8
    { 0x00a2a960u, 0x00a2aa86u, 0x7a4a038b5c070514ull }, // 0x3400
    { kIsFirst, 0x00d8a101u, 0x7dbb50b0da9f447dull },
    { kIsSecond, 0x00d8a19fu, 0x74c4ca725d821803ull },
};

uintptr_t g_exe    = 0;
bool      g_verify = false;
MtLogFn   g_log    = nullptr;

std::atomic<uint64_t> g_countries{ 0 }, g_fleets{ 0 }, g_counted{ 0 }, g_differ{ 0 };
std::atomic<int>      g_largest{ 0 }, g_largest_counted{ 0 };

void report() noexcept {
    if (!g_log) return;
    g_log("FLEETTOTALS countries=%llu fleets=%llu counted=%llu largest=%d largest_counted=%d verify=%d differ=%llu",
          static_cast<unsigned long long>(g_countries.load()), static_cast<unsigned long long>(g_fleets.load()),
          static_cast<unsigned long long>(g_counted.load()), g_largest.load(), g_largest_counted.load(), g_verify ? 1 : 0,
          static_cast<unsigned long long>(g_differ.load()));
}

// VERIFY: the four functions of the game, and its last loop (0x00810D30).
Totals as_the_game(const Game& g, uint8_t* country) {
    const auto sum = [country](uint32_t at) {
        int64_t out = 0;
        return *reinterpret_cast<int64_t*(__fastcall*)(uint8_t*, int64_t*)>(g_exe + at)(country + kList, &out);
    };
    Totals t;
    t.at_3420 = sum(0x00a2a750u);
    t.at_3428 = sum(0x00a2aa90u);
    t.at_33f8 = sum(0x00a2a890u);
    t.at_3400 = sum(0x00a2a960u);
    const auto* const ids = field<const int32_t*>(country, kFleetIds);
    for (int i = 0; i < field<int>(country, kFleetCount); ++i) {
        const uint8_t* const f       = find(g, ids[i]);
        const bool           special = f[kFleetType] == 10u && (field<uint32_t>(f, kFleetFlags) & 0x200u) != 0;
        if ((special || f[kFleetType] == 0u) && !g.is_first(f) && !g.is_second(f)) t.at_3408 += field<int64_t>(f, kPowerOther);
    }
    return t;
}

const uint8_t* at(uint32_t rva) noexcept { return *reinterpret_cast<const uint8_t* const*>(g_exe + rva); }

bool second_is_free() { return field<int>(field<const uint8_t*>(at(kSettings), kRules), kSecondLimit) != -1; }

int64_t __fastcall hk_totals(uint8_t* country) {
    const Game g{ at(kTable), at(kNoFleet), reinterpret_cast<Game::AskFn>(g_exe + kIsFirst), reinterpret_cast<Game::AskFn>(g_exe + kIsSecond),
                  reinterpret_cast<Game::AskFn>(g_exe + kLeftOut), &second_is_free };
    const int    count = field<int>(country, kFleetCount);
    int          counted = 0;
    const Totals t = add_up(g, field<const int32_t*>(country, kFleetIds), count, &counted);
    if (g_verify && !(t == as_the_game(g, country))) g_differ.fetch_add(1u, std::memory_order_relaxed);

    *reinterpret_cast<int64_t*>(country + 0x3420) = t.at_3420;
    *reinterpret_cast<int64_t*>(country + 0x3428) = t.at_3428;
    *reinterpret_cast<int64_t*>(country + 0x33f8) = t.at_33f8;
    *reinterpret_cast<int64_t*>(country + 0x3400) = t.at_3400;

    g_fleets.fetch_add(static_cast<uint64_t>(std::max(count, 0)), std::memory_order_relaxed);
    g_counted.fetch_add(static_cast<uint64_t>(counted), std::memory_order_relaxed);
    if (count > g_largest.load(std::memory_order_relaxed)) { // two at once: one is lost until tomorrow
        g_largest.store(count, std::memory_order_relaxed);
        g_largest_counted.store(counted, std::memory_order_relaxed);
    }
    if (g_countries.fetch_add(1u, std::memory_order_relaxed) % kLogEvery == kLogEvery - 1u) report();
    return t.at_3408; // the game puts this one in its place
}

} // namespace

bool replace_by_call(uintptr_t at, const uint8_t (&before)[kPatch], int32_t skip, int64_t(__fastcall* work)(uint8_t*)) {
    uint8_t code[kPatch] = {
        0x48, 0x89, 0xe9,                   // mov  rcx, rbp
        0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, // mov  rax, work
        0xff, 0xd0,                         // call rax
        0x48, 0x89, 0xc3,                   // mov  rbx, rax
        0xe9, 0, 0, 0, 0,                   // jmp  skip
    };
    std::memcpy(code + 5, &work, sizeof(work));
    std::memcpy(code + 19, &skip, sizeof(skip));
    return mts_apply_code_patch("fleet_totals", at, before, code, sizeof(code));
}

OptModuleResult init_opt_fleet_totals(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_fleet_totals";
    if ((mts_env_int(L"MTS_OPT_FLEET_TOTALS_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_FLEET_TOTALS_MASK=0)");
        return res;
    }
    res.enabled = true;
    const uintptr_t exe = ctx.exe_base;
    if (!exe || !game::same_code(exe, kCodes)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    g_exe         = exe;
    g_log         = ctx.log_fn;
    g_verify      = mts_env_bool(L"MTS_OPT_FLEET_TOTALS_VERIFY", false);
    res.installed = replace_by_call(exe + kFrom, kBefore, static_cast<int32_t>(kTo - kFrom - kPatch), &hk_totals);
    res.hooks_ok     = res.installed ? 1u : 0u;
    res.hooks_failed = res.installed ? 0u : 1u;
    std::snprintf(res.summary, sizeof(res.summary), "%s verify=%d", res.installed ? "ACTIVE" : "INCOMPLETE", g_verify ? 1 : 0);
    return res;
}

void shutdown_opt_fleet_totals(bool process_terminating) {
    (void)process_terminating; // The patch is taken back centrally by mts_uninstall_all_detours().
    report();
}

void append_opt_fleet_totals_json(char* buf, size_t buf_cap, size_t* pos) {
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"countries\": %llu, \"fleets\": %llu, \"counted\": %llu, \"largest\": %d, \"differ\": %llu}",
                     static_cast<unsigned long long>(g_countries.load()), static_cast<unsigned long long>(g_fleets.load()),
                     static_cast<unsigned long long>(g_counted.load()), g_largest.load(), static_cast<unsigned long long>(g_differ.load()));
}

} // namespace mts::fleet_totals
