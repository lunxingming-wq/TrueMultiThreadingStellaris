#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

// ============================================================================
// fix_stale_modifier_refs: stop the game writing into memory it no longer owns (default OFF)
// ============================================================================
// Symptom: about one load in eleven crashed 2 to 4 seconds after the save was open, at
// 0x003E6453 or 0x00979E25, because a pointer or vtable had become a small number.
//
// Cause (game code, 4.6.2, not the patch): while the scripts are read at startup,
// CVariableValue::parse (0x003E3EE0) meets "modifier:<name>" for a modifier that is not
// registered yet. It notes the raw address of the value plus its file position and the
// name in a list (global 0x0335A420). When everything is read, the startup function
// (0x001DCBA0, loop at 0x001DD526) writes the modifier number to value+0x1A8 for every
// entry. Values that were moved (0x003E5210, array growth) or destroyed in between are
// still listed under the old address, so the number lands in whatever lives there now.
// The damage sits in script data until the first calculation that uses it, after a load.
//
// Evidence (2026-12-25): the full dumps of runs F21 and F28 hold one damaged script value
// each, with 0xFC39 at +1B0h. 0xFC39 is the number of nomadic_constructor_limit_add: the
// value of 00_ship_of_size_limits.txt line 132 carries it. With the fix on, every load
// (K30 to K36) finds one list entry whose write would hit a value in use at that offset, and
// it is always this modifier, noted at 29_nomads_dlc_ships.txt line 1441.
// 0xFBCC, seen in one older crash, was not traced to a name.
//
// Change: right before that loop the address of every entry is checked. When no script value
// lives there any more, the address is cleared; the game skips cleared entries.
//
// Kept on purpose: some lists are reversed after reading (0x018524F0 swaps the values
// pairwise), so an entry can point to a different, valid value. The game writes there too,
// and the result is often right because both lines name the same modifier. Such entries are
// only counted ("other value"). Changing them would change script results.
//
//   MTS_FIX_STALE_MODIFIER_REFS = 0|1   (default 0)

namespace mts::stale_modifier_refs {

// Called right before the loop (return address 0x001DD526); takes one pointer.
inline constexpr uint32_t kBeforeLoop = 0x0043ce30u;
inline constexpr uint8_t  kBeforeLoopSig[] = {
    0x48, 0x89, 0x5c, 0x24, 0x10, 0x56, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x59, 0x08, 0x48, 0x63, 0x41, 0x14
};
// The loop itself: "mov r13, [list]; test r13, r13" and the write "mov [rax+1A8h], edx".
inline constexpr uint32_t kLoop = 0x001dd526u;
inline constexpr uint8_t  kLoopSig[] = { 0x4c, 0x8b, 0x2d, 0xf3, 0xce, 0x17, 0x03, 0x4d, 0x85, 0xed };
inline constexpr uint32_t kWrite = 0x001dd898u;
inline constexpr uint8_t  kWriteSig[] = { 0x89, 0x90, 0xa8, 0x01, 0x00, 0x00 };

inline constexpr uint32_t kListGlobal = 0x0335a420u; // -> { vtable, Entry** data, int32 capacity, int32 count }
inline constexpr size_t   kListData   = 0x08u;
inline constexpr size_t   kListCount  = 0x14u;

inline constexpr size_t kEntryObject = 0x00u;
inline constexpr size_t kEntryPlace  = 0x08u; // CString: file and line
inline constexpr size_t kEntryName   = 0x38u; // CString: modifier name

inline constexpr size_t   kValueModifier = 0x1a8u;
inline constexpr size_t   kValuePlace    = 0x398u; // CString
inline constexpr size_t   kValueSize     = 0x3d0u;
inline constexpr uint32_t kNoModifier    = 0x7fffffffu;
inline constexpr uint32_t kMaxModifier   = 0x00100000u; // about 65,000 exist with 58 mods

inline constexpr size_t kStringData     = 0x10u; // 16 inline bytes or a pointer
inline constexpr size_t kStringLength   = 0x20u;
inline constexpr size_t kStringCapacity = 0x28u;

enum class Ref : uint8_t {
    Cleared,    // no address, the game skips it
    Live,       // still the noted value
    OtherValue, // another script value lives there now; the game may write, nothing breaks
    Unreadable, // memory is gone
    Reused,     // something that is not a script value lives there
};

Ref inspect(const uint8_t* entry, uintptr_t image_base, size_t image_size) noexcept;

struct Totals {
    uint32_t entries = 0;
    uint32_t live    = 0;
    uint32_t other   = 0;
    uint32_t stale   = 0;
    uint32_t harmful = 0; // stale ones that would have hit a script value in use, see below
};
// "Harmful": values allocated as an array start 8 bytes later than single ones. When a single
// value now lives 8 bytes before the noted address, the number lands in its field at +1B0h.
// All five recorded crashes show exactly this damage. It does not mean that the load would have
// crashed: that also needs the game to use the damaged value. Runs K30 and K31 had one such
// entry each, while only about one load in ten crashed without the fix.
inline constexpr size_t kArrayShift = 0x08u;

// Clears the unreadable and reused entries of one list. log_fn may be null.
Totals clear_stale(uint8_t* list, uintptr_t image_base, size_t image_size, MtLogFn log_fn) noexcept;

OptModuleResult init_fix_stale_modifier_refs(const MtContext& ctx);
void            shutdown_fix_stale_modifier_refs(bool process_terminating);

} // namespace mts::stale_modifier_refs
