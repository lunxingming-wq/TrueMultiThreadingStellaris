#pragma once

#include "mt_module.h"

namespace mts::distance_sort {

// Problem: a list in the interface is sorted by distance from the player's capital while the
// game runs. Every comparison (0x0160F520) asks for two distances, and outside UpdateAI each
// query checks the country's whole gateway list again (compute_country_bypass_hash).
//
// Measured: run K27, 2857.02 to 2858.02, 10,001 samples of the main thread: 213 (2.1%) inside
// this sort, 200 of them in that check.
//
// Result: 51.05 and 51.26 s for 360 days instead of 52.93 and 53.28 s (K32 K35 against K31 K34).
// VERIFY run K30: 644,581 kept answers in 512 sorts, no difference.
//
// Change: the sort only reads the game state, so the check is done once per sort.
// The order of the list stays the same.
//
// MTS_OPT_DISTANCE_SORT_MASK   = 1  (default 0) turns it on
// MTS_OPT_DISTANCE_SORT_VERIFY = 1  (default 0) checks on every query and counts differences
//
// Needs opt_ai; without it the module changes nothing.

// Sort(list, const int* order): the only way into the merge sort at 0x01285C20.
inline constexpr uint32_t kSort = 0x012858f0u;
inline constexpr uint8_t  kSortSig[] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18,
    0x48, 0x89, 0x7c, 0x24, 0x20, 0x41, 0x56, 0xb8, 0x40, 0x10, 0x00, 0x00
};
// The distance comparison: "mov [rsp+10h], rbx; mov [rsp+8], rcx; push rbp; push rsi; push rdi".
inline constexpr uint32_t kCompare = 0x0160f520u;
inline constexpr uint8_t  kCompareSig[] = {
    0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x56, 0x57, 0x48, 0x83, 0xec, 0x30
};

OptModuleResult init_opt_distance_sort(const MtContext& ctx);
void            shutdown_opt_distance_sort(bool process_terminating);
void            append_opt_distance_sort_json(char* buf, size_t buf_cap, size_t* pos);

} // namespace mts::distance_sort
