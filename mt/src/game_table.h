#pragma once

#include <cstddef>
#include <cstdint>

// The game keeps its fleets, ships, systems and so on in tables of the same form. The lower 24 bits
// of an id are the place in the table; the object there has the same id, or the id is out of date.

namespace mts::game {

constexpr size_t kTableEntries = 0x18; // 16 bytes for each place, the object in the second half
constexpr size_t kTableCount   = 0x20; // uint32_t

template <class T>
T field(const void* p, size_t at) noexcept { return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(p) + at); }

// Where the table keeps the object of an id; nullptr when there is no such place.
inline const uint8_t* const* place(const uint8_t* table, int32_t id) noexcept {
    const uint32_t number = static_cast<uint32_t>(id) & 0xffffffu;
    if (!table || number >= field<uint32_t>(table, kTableCount)) return nullptr;
    return field<const uint8_t* const*>(table, kTableEntries) + 2u * size_t{ number } + 1u;
}

} // namespace mts::game
