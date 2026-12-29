#pragma once

#include "mt_module.h"

namespace mts::combat_sweep {

// Problem: ten times a day the main thread walks all fleets twice on its own, once to pick and
// sort the fleets for the parallel search for enemies, once to start and end fights. In a late
// save almost every fleet passes the first check (5,978 of 5,980, most of them a single
// station), so picking gains nothing, and almost none has anything to do in the second walk.
// Most of the time is spent waiting for memory.
//
// Measured: run K27, 10,001 samples of the main thread: 244 in detour_combat_par_dispatch, 28 in
// its sort, 208 in micro_s4_phase3_combat_serial (4.8% together, part of it waiting for threads).
//
// Change: the threads check the fleets themselves, as the original game does, and note the first
// fleet with work. The second walk starts there, or is skipped when there is none.
// The fleets handled and their order stay the same. See combat_sweep.h.
//
// MTS_OPT_COMBAT_SWEEP_MASK   = 1  (default 0) turns it on
// MTS_OPT_COMBAT_SWEEP_VERIFY = 1  (default 0) still walks all fleets and counts missed ones
//
// Works inside opt_s4_micro (S4M5); without it the module changes nothing.

OptModuleResult init_opt_combat_sweep(const MtContext& ctx);
void            shutdown_opt_combat_sweep(bool process_terminating);
void            append_opt_combat_sweep_json(char* buf, size_t buf_cap, size_t* pos);

} // namespace mts::combat_sweep
