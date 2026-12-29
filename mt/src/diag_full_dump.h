#pragma once

#include "mt_module.h"

#include <cstddef>
#include <cstdint>

// ============================================================================
// diag_full_dump: ask the game's own crash reporter for a full memory dump (default OFF)
// ============================================================================
// Purpose: the intermittent load crash (0x003E6453 / 0x00979E25) is a 4-byte write that
// lands in an object long before the crash. The small dump the game writes (about 55 MB)
// shows the damaged object but not who still holds a pointer to that address. A full dump
// does, and it can be searched afterwards.
//
// The game's dump writer 0x01E742F0(path, exception, thread, full) already knows a full
// mode (type 0x2FBB77 instead of 0x1865), but nothing in 4.6.2 switches it on. This module
// forces that argument. Nothing changes until the game has already crashed: no allocation
// is moved, so the heap layout that produces the crash stays the same.
//
//   MTS_DIAG_FULL_DUMP = 0|1   master switch (default 0)
//
// The file is as large as the game's memory (about 6 GB) and contains everything in it.
// Keep it on the test machine and delete it after the analysis.

namespace mts::full_dump {

inline constexpr uint32_t kWriteMiniDump = 0x01e742f0u; // bool(const char* path, void* exception, uint32_t tid, bool full)
inline constexpr uint8_t  kWriteMiniDumpSig[] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7c, 0x24, 0x18
};

OptModuleResult init_diag_full_dump(const MtContext& ctx);
void            shutdown_diag_full_dump(bool process_terminating);

} // namespace mts::full_dump
