#pragma once

#include "mt_module.h"

namespace mts::fleet_ahead {

// Problem: ten times a day, after the fleets have moved, the main thread checks each of them
// (0x00D980C0) and waits for memory on nearly every field.
//
// Measured: 8.5-10.4 ms per game day for the whole move step without it (runs K58, K59, K62),
// 6.2-8.4 ms with it (K57, K60, K61, K66-K70). About 1% of the time of a day.
//
// Change: the fields are requested four fleets ahead. No calculation and no order changes.
//
// MTS_OPT_FLEET_AHEAD_MASK = 1  (default 0). Works inside opt_s4_micro (S4M1).
//
// Tried the same way and removed, because the gain was not larger than the noise between runs
// (K57-K70): the daily fleet loop (0x002FC6D0), the widget loop (S6R3b) and the fleet list at
// the right edge of the screen (0x0162E2C0). In the first two the samples only moved from the
// reads to the prefetches. Also the ships a country can see (the loop at 0x007BEFD3, commit 32af95c):
// the wait for that step (0x003553B0) took 4.1-4.4 ms per game day with it (H11, H14, H15) and
// 3.7-4.0 ms without it (H12, H13, H16).

OptModuleResult init_opt_fleet_ahead(const MtContext& ctx);
void            shutdown_opt_fleet_ahead(bool process_terminating);
void            append_opt_fleet_ahead_json(char* buf, size_t buf_cap, size_t* pos);

} // namespace mts::fleet_ahead
