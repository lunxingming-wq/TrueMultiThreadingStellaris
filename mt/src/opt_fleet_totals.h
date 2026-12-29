#pragma once

#include "mt_module.h"

#include <cstdint>

namespace mts::fleet_totals {

// Problem: once a day every country adds up its fleets (0x00810BE0): five numbers, each with its own
// way through all fleets, and for each fleet the data of its first ship is looked up before the type
// says that the fleet does not count. The countries are spread over the worker threads, but one of
// them owns so many fleets that everybody else waits for it.
//
// Measured: in run H02 a worker was inside 0x00810BE0 in 16 of 838 samples (1.9%), and in 11 of them
// the main thread was waiting for just that. The wait (0x00363190) takes 2.2% of the main thread in
// runs G28, G31, G32, G36, G37 and G40; 0.3% more is the main thread adding up by itself.
//
// Change: one way through the fleets, the type is looked at first, and the fleets are requested from
// memory a few places ahead. All five are sums of whole numbers, so the order does not matter and the
// results are the same.
//
//   MTS_OPT_FLEET_TOTALS_MASK   = 1  (default 0)
//   MTS_OPT_FLEET_TOTALS_VERIFY = 1  also does it the way of the game and counts differences

OptModuleResult init_opt_fleet_totals(const MtContext& ctx);
void            shutdown_opt_fleet_totals(bool process_terminating);
void            append_opt_fleet_totals_json(char* buf, size_t buf_cap, size_t* pos);

// Replaces the 23 bytes at `at` by: rbx = work(rbp), then go on `skip` bytes behind them.
// Public for the tests.
constexpr size_t kPatch = 23;
bool replace_by_call(uintptr_t at, const uint8_t (&before)[kPatch], int32_t skip, int64_t(__fastcall* work)(uint8_t*));

} // namespace mts::fleet_totals
