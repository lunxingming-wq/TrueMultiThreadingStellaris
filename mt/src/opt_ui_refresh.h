#pragma once

#include "mt_module.h"

namespace mts::ui_refresh {

// Problem: while the game runs at full speed, two parts of the interface are worked out again and
// again although nobody touches them.
//   - The list on the right edge (fleets, planets, ...; 0x01405C60) is rebuilt every 0.1 s, about
//     10 ms each time.
//   - Buttons that mods add to the interface: in every frame the game goes through all of them
//     (0x003D0546), looks whether they can be seen and evaluates their conditions (0x0102B760).
//     The brother's mods bring 1297 of them.
//
// Measured, share of the main thread: list 7.7-9.2% and buttons 2.3-3.3% in runs G22-G25; with the
// list and the conditions of the buttons already refreshed less often, going through the buttons
// still took 2.4% (G28, G31, G32, G36, G37, G40).
//
// Change: the list and the buttons are refreshed less often while the player leaves them alone. The
// original pace returns for the list as soon as the cursor is in the right part of the window, for
// both during and 0.5 s after a click or a key, and for the buttons when a new one is created. Only
// what is shown can be late, by at most the times below. The game already ties both to the frame
// rate, so its own rules cannot depend on them.
//
// Tried and removed: leaving the row of icons in the top bar (0x01191B80) as it is when the same ones
// are wanted again (commit 5b5ac23). It saved 0.3 of 14 ms per frame (H11-H16), and in 14 of 1616
// frames a part of an icon was shown that the game would have hidden (F54).
//
// MTS_OPT_UI_REFRESH_MASK      = 3    (default 0) 1 = list, 2 = buttons
// MTS_OPT_UI_REFRESH_LIST_MS   = 300  time between two refreshes of the list, 100-1000
// MTS_OPT_UI_REFRESH_BUTTON_MS = 250  the same for the buttons, 0-1000
// MTS_OPT_UI_REFRESH_VERIFY    = 1    (default 0) leaves no button out and counts the ones that would
//                                     have been late
//
// Memory dumps of two runs: the rows of the list hold no addresses of fleets, planets or other game
// objects (three kinds of rows were filled), so a row may outlive its object as it does today.

OptModuleResult init_opt_ui_refresh(const MtContext& ctx);
void            shutdown_opt_ui_refresh(bool process_terminating);
void            append_opt_ui_refresh_json(char* buf, size_t buf_cap, size_t* pos);

// Replaces the 7 bytes `movsxd r15, [address]` at `at` by a call that puts count() into r15. Only
// for places where no other register that a function may change is in use. Public for the tests.
bool ask_for_count(uintptr_t at, const uint8_t (&before)[7], int(__fastcall* count)());

} // namespace mts::ui_refresh
