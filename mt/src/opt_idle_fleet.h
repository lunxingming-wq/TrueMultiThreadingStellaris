#pragma once

#include "mt_module.h"

namespace mts::idle_fleet {

// Problem: ten times a day the main thread runs the combat and order step for every fleet. In a
// late save nearly all of them have neither a fight nor an order, but each still passes through
// five functions, takes and gives back the lock of opt_s9a_phase4_fleet and waits for memory.
//
// Measured: 4.3 ms per game day in micro_phase4_fast without it (runs K93, K94, K97, G23, G24),
// 2.1 ms with it (G22, G25). A day takes about 130 ms. VERIFY over 120 months (G21): 215,159,575
// fleets settled, 0 differences.
//
// Change: micro_phase4_fast does the little that is left to do for such a fleet itself and
// requests the next fleets early. The order stays the same. See idle_fleet.h.
//
// MTS_OPT_IDLE_FLEET_MASK   = 1  (default 0) turns it on
// MTS_OPT_IDLE_FLEET_VERIFY = 1  (default 0) runs the original too and compares the whole fleet
//
// Works inside opt_micro (M4); without it the module changes nothing.
//
// Tried and removed: requesting all that the walk over strike craft and missiles reads
// (micro_phase9_fast), 1.20 ms per day without and 1.07 with it, less than the runs differ.

OptModuleResult init_opt_idle_fleet(const MtContext& ctx);
void            shutdown_opt_idle_fleet(bool process_terminating);
void            append_opt_idle_fleet_json(char* buf, size_t buf_cap, size_t* pos);

} // namespace mts::idle_fleet
