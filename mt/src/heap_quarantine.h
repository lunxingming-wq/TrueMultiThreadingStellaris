#pragma once

#include "mt_module.h"
#include <cstddef>
#include <cstdint>

// ============================================================================
// heap_quarantine: delayed, checked free for small blocks (part of diag_heap_guard)
// ============================================================================
// Freed blocks are filled with a pattern and parked in a FIFO per size class. When a
// block leaves the FIFO the pattern is checked, so a write through a stale pointer is
// found even when it would have been harmless. The report shows what was written, where,
// the block's first word before the free (usually its vtable) and the freeing stack.

namespace mts::heap_quarantine {

inline constexpr size_t   kMinSize  = 32;
inline constexpr size_t   kMaxSize  = 32768;
inline constexpr size_t   kFrames   = 5;
inline constexpr uint64_t kPattern  = 0xDDDDDDDDDDDDDDDDull;

using ReleaseFn = void (__cdecl*)(void*);

struct Hit {
    uintptr_t block  = 0;
    uint32_t  size   = 0;
    uint32_t  offset = 0;   // First changed byte
    uint64_t  value  = 0;   // The 8 bytes now at offset & ~7
    uint64_t  first  = 0;   // First word of the block before it was freed
};

struct Stats {
    uint64_t parked  = 0;
    uint64_t checked = 0;
    uint32_t hits    = 0;
};

bool  init(size_t budget_bytes, ReleaseFn release, MtLogFn log_fn, uintptr_t exe_base) noexcept;
bool  active() noexcept;
bool  put(void* p, size_t size) noexcept;   // Takes the block over, or returns false and leaves it alone
void  check_all() noexcept;                 // Checks parked blocks without releasing them
void  shutdown() noexcept;                  // Tests only: checks and releases everything
Stats stats() noexcept;
bool  last_hit(Hit* out) noexcept;

} // namespace mts::heap_quarantine
