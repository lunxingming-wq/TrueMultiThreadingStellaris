#include "opt_idle_fleet.h"

#include "game_code.h"
#include "idle_fleet.h"

#include <cstdio>

namespace mts::idle_fleet {
namespace {

constexpr uint32_t kSystems    = 0x0335a398u; // CEntityPool of the systems, read at 0x00E9B2A5
constexpr uint32_t kNullSystem = 0x03359b80u; // read at 0x00E9B2E6

// The code an idle fleet passes through.
constexpr game::Code kCode[] = {
    { 0x00d7eaf0u, 0x00d7eb5du, 0xbdfb5d8813df2cb8ull }, // the step itself
    { 0x00d9d190u, 0x00d9d1b2u, 0x048d00fe39e37ee5ull }, // can it do without a fight: no fight, no
    { 0x00d9d1fdu, 0x00d9d205u, 0x3a204deb2602980cull },
    { 0x00e9540fu, 0x00e9542au, 0x91575fab8ceb8406ull }, // combat step, leaves when there is no fight
    { 0x00e95b98u, 0x00e95bbau, 0x407333dba7d3ba7dull },
    { 0x00e9afc0u, 0x00e9affdu, 0x5ac99735c466cb3full }, // position and system
    { 0x00e9b269u, 0x00e9b33fu, 0x342586785796c887ull },
    { 0x003aa73fu, 0x003aa8e0u, 0x67901597fda63501ull }, // fixed point division
    { 0x001c7060u, 0x001c7074u, 0xc7fe20df69ef9fa7ull }, // empties the finished orders
    { 0x001c70b9u, 0x001c70c7u, 0xf3ca3015ed80ea3full },
};

} // namespace

OptModuleResult init_opt_idle_fleet(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_idle_fleet";
    if ((mts_env_int(L"MTS_OPT_IDLE_FLEET_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_IDLE_FLEET_MASK=0)");
        return res;
    }
    res.enabled = true;
    if (ctx.exe_base == 0u || !game::same_code(ctx.exe_base, kCode)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    IdleFleets& s = g_idle_fleets;
    s.log         = ctx.log_fn;
    s.verify      = mts_env_bool(L"MTS_OPT_IDLE_FLEET_VERIFY", false);
    s.systems     = reinterpret_cast<const uint8_t* const*>(ctx.exe_base + kSystems);
    s.null_system = reinterpret_cast<const uint8_t* const*>(ctx.exe_base + kNullSystem);
    s.on          = true;
    res.installed = true;
    std::snprintf(res.summary, sizeof(res.summary), "ACTIVE verify=%d", s.verify ? 1 : 0);
    return res;
}

void shutdown_opt_idle_fleet(bool process_terminating) {
    (void)process_terminating;
    if (g_idle_fleets.on) g_idle_fleets.report();
    g_idle_fleets.on = false;
}

void append_opt_idle_fleet_json(char* buf, size_t buf_cap, size_t* pos) {
    const IdleFleets& s = g_idle_fleets;
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"passes\": %llu, \"fleets\": %llu, \"settled\": %llu, \"mismatches\": %llu}",
                     static_cast<unsigned long long>(s.passes), static_cast<unsigned long long>(s.fleets),
                     static_cast<unsigned long long>(s.settled), static_cast<unsigned long long>(s.mismatches));
}

} // namespace mts::idle_fleet
