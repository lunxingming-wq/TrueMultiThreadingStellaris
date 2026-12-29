// Unit tests for opt_fleet_ahead.
#include "fleet_ahead.h"
#include "opt_fleet_ahead.h"

#include <cstdio>
#include <cstring>
#include <windows.h>

using namespace mts;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

int main() {
    FleetAhead::check_fields(nullptr);
    FleetAhead::check_fields(reinterpret_cast<const uint8_t*>(~uintptr_t{ 0 } - 0x100u));
    check(true, "a bad address does no harm");

    // The code of the check as it is in 4.6.2, at the place where the module looks for it.
    constexpr size_t kCheck = 0x00d980c0u;
    uint8_t* const exe = static_cast<uint8_t*>(VirtualAlloc(nullptr, kCheck + 0x1000u, MEM_RESERVE, PAGE_NOACCESS));
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(exe + (kCheck & ~size_t{ 0xfff }), 0x1000, MEM_COMMIT, PAGE_READWRITE));
    static constexpr uint8_t kCode[] = {
        0x48, 0x83, 0xec, 0x28, 0x8b, 0x81, 0x68, 0x12, 0x00, 0x00, 0xc1, 0xe8, 0x15, 0xa8, 0x01, 0x75, 0x77, 0x8b, 0x81, 0x2c, 0x03, 0x00, 0x00,
        0x85, 0xc0, 0x74, 0x6d, 0x39, 0x81, 0x40, 0x13, 0x00, 0x00, 0x74, 0x65, 0x0f, 0xb6, 0x91, 0x80, 0x12, 0x00, 0x00, 0x8d, 0x42, 0xfb, 0xa8,
        0xfa, 0x75, 0x05, 0x80, 0xfa, 0x0a, 0x75, 0x4b, 0x48, 0x8b, 0x05, 0xeb, 0x20, 0x5c, 0x02, 0x48, 0x85, 0xc0, 0x74, 0x29, 0x8b, 0x91, 0x4c,
        0x04, 0x00, 0x00,
    };
    std::memcpy(code + (kCheck & 0xfffu), kCode, sizeof(kCode));
    MtContext ctx{};
    ctx.exe_base = reinterpret_cast<uintptr_t>(exe);

    SetEnvironmentVariableW(L"MTS_OPT_FLEET_AHEAD_MASK", nullptr);
    check(!fleet_ahead::init_opt_fleet_ahead(ctx).enabled && !g_fleet_ahead.after_move, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_FLEET_AHEAD_MASK", L"1");
    check(fleet_ahead::init_opt_fleet_ahead(ctx).installed && g_fleet_ahead.after_move, "on when the game code is the known one");
    fleet_ahead::shutdown_opt_fleet_ahead(false);
    check(!g_fleet_ahead.after_move, "off again after the shutdown");
    code[(kCheck & 0xfffu) + 6u] ^= 1u;
    const OptModuleResult refused = fleet_ahead::init_opt_fleet_ahead(ctx);
    check(refused.enabled && !refused.installed && !g_fleet_ahead.after_move, "stays off when the code differs");
    ctx.exe_base = 0;
    check(!fleet_ahead::init_opt_fleet_ahead(ctx).installed, "and without the game");

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
