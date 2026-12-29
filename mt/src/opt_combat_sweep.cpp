#include "opt_combat_sweep.h"

#include "combat_sweep.h"

#include <cstdio>

namespace mts::combat_sweep {

OptModuleResult init_opt_combat_sweep(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_combat_sweep";
    if ((mts_env_int(L"MTS_OPT_COMBAT_SWEEP_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_COMBAT_SWEEP_MASK=0)");
        return res;
    }
    // No hooks of its own: opt_s4_micro has already checked and hooked both passes.
    CombatSweep& s = g_combat_sweep;
    s.log       = ctx.log_fn;
    s.verify    = mts_env_bool(L"MTS_OPT_COMBAT_SWEEP_VERIFY", false);
    s.on        = true;
    res.enabled = res.installed = true;
    std::snprintf(res.summary, sizeof(res.summary), "ACTIVE verify=%d", s.verify ? 1 : 0);
    return res;
}

void shutdown_opt_combat_sweep(bool process_terminating) {
    (void)process_terminating;
    if (g_combat_sweep.on) g_combat_sweep.report();
    g_combat_sweep.on = false;
}

void append_opt_combat_sweep_json(char* buf, size_t buf_cap, size_t* pos) {
    const CombatSweep& s = g_combat_sweep;
    mts_json_appendf(buf, buf_cap, pos,
                     "{\"enabled\": true, \"passes\": %llu, \"idle\": %llu, \"fleets\": %llu, \"skipped\": %llu, "
                     "\"handled\": %llu, \"mismatches\": %llu}",
                     static_cast<unsigned long long>(s.passes), static_cast<unsigned long long>(s.idle),
                     static_cast<unsigned long long>(s.fleets), static_cast<unsigned long long>(s.skipped),
                     static_cast<unsigned long long>(s.handled), static_cast<unsigned long long>(s.mismatches));
}

} // namespace mts::combat_sweep
