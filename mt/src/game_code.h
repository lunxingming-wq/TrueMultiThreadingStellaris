#pragma once

#include <cstddef>
#include <cstdint>

// Is the code of the game what the modules were written for? Compares pieces of it by their hash.

namespace mts::game {

struct Code {
    uint32_t from;
    uint32_t to;
    uint64_t hash; // FNV-1a of the bytes in 4.6.2
};

inline bool same_code(uintptr_t exe_base, const Code& c) noexcept {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t at = c.from; at < c.to; ++at) h = (h ^ *reinterpret_cast<const uint8_t*>(exe_base + at)) * 0x100000001b3ull;
    return h == c.hash;
}

template <size_t N>
bool same_code(uintptr_t exe_base, const Code (&codes)[N]) noexcept {
    for (const Code& c : codes) {
        if (!same_code(exe_base, c)) return false;
    }
    return true;
}

} // namespace mts::game
