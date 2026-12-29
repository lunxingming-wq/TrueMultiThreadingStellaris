#pragma once

#include "mt_module.h"

#include <cstdint>
#include <cstring>

namespace mts {

// Replaces one 7-byte instruction in the middle of a function of the game by a call of `stub`, a piece
// of machine code that has to do the work of that instruction too. mts_uninstall_all_detours() takes
// it back. False, and nothing is changed, when the bytes at `at` are not `before`.
template <size_t N>
bool install_stub_call(const char* name, uintptr_t at, const uint8_t (&before)[7], const uint8_t (&stub)[N]) {
    void* const to = mts_alloc_near_exec(at, N);
    if (!to) return false;
    std::memcpy(to, stub, N);
    FlushInstructionCache(GetCurrentProcess(), to, N);
    const int64_t distance = reinterpret_cast<intptr_t>(to) - static_cast<int64_t>(at + 5u);
    const int32_t near_by  = static_cast<int32_t>(distance);
    if (near_by != distance) return false;
    uint8_t call[7] = { 0xe8, 0, 0, 0, 0, 0x66, 0x90 }; // call stub; 2-byte nop
    std::memcpy(call + 1, &near_by, sizeof(near_by));
    return mts_apply_code_patch(name, at, before, call, sizeof(call));
}

} // namespace mts
