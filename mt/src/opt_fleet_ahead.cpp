#include "opt_fleet_ahead.h"

#include "fleet_ahead.h"

#include <cstdio>
#include <cstring>

namespace mts::fleet_ahead {
namespace {

// Instructions of the check that read the offsets used in fleet_ahead.h.
struct Site {
    uint32_t at;
    uint8_t  code[6];
};
constexpr Site kSites[] = {
    { 0x00d980c4u, { 0x8b, 0x81, 0x68, 0x12, 0x00, 0x00 } },
    { 0x00d980d1u, { 0x8b, 0x81, 0x2c, 0x03, 0x00, 0x00 } },
    { 0x00d980dbu, { 0x39, 0x81, 0x40, 0x13, 0x00, 0x00 } },
    { 0x00d98102u, { 0x8b, 0x91, 0x4c, 0x04, 0x00, 0x00 } },
};

} // namespace

OptModuleResult init_opt_fleet_ahead(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_fleet_ahead";
    if ((mts_env_int(L"MTS_OPT_FLEET_AHEAD_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_FLEET_AHEAD_MASK=0)");
        return res;
    }
    res.enabled = true;
    bool known = ctx.exe_base != 0u;
    for (const Site& s : kSites) {
        known = known && std::memcmp(reinterpret_cast<const void*>(ctx.exe_base + s.at), s.code, sizeof(s.code)) == 0;
    }
    if (!known) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    g_fleet_ahead.after_move = true;
    res.installed            = true;
    std::snprintf(res.summary, sizeof(res.summary), "ACTIVE after_move=1");
    return res;
}

void shutdown_opt_fleet_ahead(bool process_terminating) {
    (void)process_terminating;
    g_fleet_ahead.after_move = false;
}

void append_opt_fleet_ahead_json(char* buf, size_t buf_cap, size_t* pos) {
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"after_move\": %s}", g_fleet_ahead.after_move ? "true" : "false");
}

} // namespace mts::fleet_ahead
