#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <xmmintrin.h>

namespace mts {

// Fields of a fleet (CFleet) and the list of all fleets, for the modules that walk that list.

namespace fleet_at {
inline constexpr size_t kHandle       = 0x30;
inline constexpr size_t kShips        = 0x32c;
inline constexpr size_t kState        = 0x690;  // 0, 1, 4 and 5 never fight
inline constexpr size_t kCombat       = 0x798;  // CFleetCombat inside the fleet
inline constexpr size_t kFlags        = 0x1268; // bit 21: gone, bit 10: can fight
inline constexpr size_t kKind         = 0x1280; // 0Ch never fights
inline constexpr size_t kLostShips    = 0x1340;
inline constexpr size_t kHiddenShips  = 0x134c;
} // namespace fleet_at
namespace combat_at {
inline constexpr size_t kFights       = 0x1c;   // fights that go on from earlier passes
inline constexpr size_t kTargets      = 0x154;  // found by pass 1
inline constexpr size_t kContacts     = 0x16c;  // found by pass 1
inline constexpr size_t kSighted      = 0x170;  // set by pass 1
} // namespace combat_at

template <class T>
T fleet_field(const uint8_t* p, size_t at) noexcept {
    T v;
    std::memcpy(&v, p + at, sizeof(T));
    return v;
}

struct FleetList {
    const uint32_t* handles    = nullptr;
    const uint8_t*  pool       = nullptr; // CEntityPool<CFleet>: +18h slots, +20h slot count
    uint8_t*        null_fleet = nullptr;

    uint8_t* slot(int64_t i) const noexcept {
        const uint32_t index = handles[i] & 0xffffffu;
        if (!pool || index >= fleet_field<uint32_t>(pool, 0x20)) return nullptr;
        return fleet_field<uint8_t* const*>(pool, 0x18)[static_cast<size_t>(index) * 2u + 1u];
    }
    uint8_t* at(int64_t i) const noexcept {
        uint8_t* const f = slot(i);
        return f && fleet_field<uint32_t>(f, fleet_at::kHandle) == handles[i] ? f : null_fleet;
    }
    template <size_t N>
    void prefetch(int64_t i, const size_t (&offsets)[N]) const noexcept {
        const uint8_t* const f = slot(i);
        if (!f) return;
        for (const size_t at : offsets) _mm_prefetch(reinterpret_cast<const char*>(f + at), _MM_HINT_T0);
    }
};

} // namespace mts
