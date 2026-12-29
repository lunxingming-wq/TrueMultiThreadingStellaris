#pragma once

#include "mt_module.h"
#include <cstddef>
#include <cstdint>

// ============================================================================
// diag_heap_guard: page guard for large game heap blocks (diagnostic, default OFF)
// ============================================================================
// Purpose: name the instruction behind the intermittent stray 4-byte heap write that
// crashes about 9% of late-game loads (0x003E6453 / 0x00979E25).
//
// Every block of MTS_DIAG_HEAP_GUARD_MIN bytes or more gets its own pages, ends right
// before an inaccessible page, and keeps its addresses retired after free. An overrun or
// a use after free therefore faults on the exact instruction. The fault is logged with
// the current, allocating and freeing stacks, then the page is opened so the game goes on.
//
//   MTS_DIAG_HEAP_GUARD       = 0|1    master switch (default 0)
//   MTS_DIAG_HEAP_GUARD_MIN   = bytes  smallest guarded block (default 65536)
//   MTS_DIAG_HEAP_GUARD_REALLOC_MIN = bytes  same for realloc (default 256). The game uses
//                                      realloc almost only to grow entity pool tables.
//   MTS_DIAG_HEAP_GUARD_QUARANTINE_MB = n  also check small freed blocks for late writes
//                                      (default 0 = off, see heap_quarantine.h)
//   MTS_DIAG_HEAP_GUARD_VA_GB = n      reserved address space (default 64, commits nothing)
//
// Never use for timing runs or normal play. Mutually exclusive with MTS_OPT_ALLOCATOR=1.

namespace mts::heap_guard {

inline constexpr size_t kMaxFrames = 12;

enum class FaultKind : uint32_t { overrun = 0, use_after_free = 1, underrun = 2, double_free = 3 };

struct FaultReport {
    FaultKind kind        = FaultKind::overrun;
    bool      is_write    = false;
    uint32_t  tid         = 0;
    uintptr_t address     = 0;
    uintptr_t block       = 0;
    size_t    block_size  = 0;
    uintptr_t rip         = 0;
};

struct Stats {
    uint64_t allocs      = 0;
    uint64_t frees       = 0;
    uint64_t reallocs    = 0;
    uint64_t exhausted   = 0; // Requests passed to the game heap because the arena was full
    uint32_t faults      = 0;
    uint32_t write_faults = 0;
    uint64_t live_bytes  = 0;
    uint64_t va_used     = 0;
};

// Arena core. Also driven directly by test_diag_heap_guard.cpp.
bool   arena_init(size_t va_bytes, size_t min_block, MtLogFn log_fn, uintptr_t exe_base) noexcept;
void   arena_shutdown() noexcept;
bool   arena_owns(const void* p) noexcept;
void*  arena_alloc(size_t size) noexcept;           // Zero-filled. nullptr when full.
void   arena_free(void* p) noexcept;
size_t arena_block_size(const void* p) noexcept;    // 0 when p is not a live block start
Stats  arena_stats() noexcept;
bool   last_fault(FaultReport* out) noexcept;

OptModuleResult init_diag_heap_guard(const MtContext& ctx);
void            shutdown_diag_heap_guard(bool process_terminating);

} // namespace mts::heap_guard
