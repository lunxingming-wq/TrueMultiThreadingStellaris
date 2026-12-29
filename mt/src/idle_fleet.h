#pragma once

#include "fleet_list.h"

#include <cstdint>
#include <cstring>

namespace mts {

// The step of a fleet after the search for enemies (0x00D7EAF0), for a fleet that has none.
//
// Without a fight, without finished orders and without a current order, the original does this:
//   0x00E9AFC0 divides the fight's position by 1, which leaves it as it is, stores the system the
//              fleet is in, and clears two fields;
//   0x001C7060 empties a list that is already empty.
// Everything else needs a fight or an order. settle() does the same in place.
//
// Header only on purpose: opt_micro owns the loop and opt_idle_fleet owns the switches.

namespace fleet_at {
inline constexpr size_t kPlace        = 0x38;   // object that knows where the fleet is
inline constexpr size_t kPlaceSystem  = 0x5a8;  // its system, only for the prefetch
inline constexpr size_t kOrders       = 0x1224; // count
inline constexpr size_t kDoneOrders   = 0x123c; // count
} // namespace fleet_at
namespace combat_at {
inline constexpr size_t kCleared      = 0x60;   // 8 bytes, 0 without a fight
inline constexpr size_t kSystem       = 0x68;
inline constexpr size_t kClearedFlags = 0x6c;   // 2 bytes, 0 without a fight
inline constexpr size_t kOwner        = 0x78;
} // namespace combat_at

struct IdleFleets {
    static constexpr int64_t  kAhead     = 6;      // fleets between the prefetch and the use
    static constexpr size_t   kFleetSize = 0x1350; // compared by VERIFY
    static constexpr uint64_t kLogEvery  = 1024u;

    bool on     = false;
    bool verify = false;
    void (*log)(const char* fmt, ...) = nullptr;

    const uint8_t* const* systems     = nullptr; // -> CEntityPool of the systems: +18h slots, +20h slot count
    const uint8_t* const* null_system = nullptr;

    uint64_t passes     = 0;
    uint64_t fleets     = 0;
    uint64_t settled    = 0;
    uint64_t mismatches = 0;

    static void request(const uint8_t* fleet) noexcept {
        using namespace fleet_at;
        static constexpr size_t kLines[] = { 0x18, kPlace, kPlaceSystem, kCombat + combat_at::kFights, kCombat + combat_at::kSystem,
                                             kOrders, kDoneOrders, kFlags };
        for (const size_t at : kLines) {
            _mm_prefetch(reinterpret_cast<const char*>(fleet + at), _MM_HINT_T0);
        }
    }

    // True when the original would do nothing but what settle() does. Such a fleet also never
    // gets a list of targets (0x002EFC48): that needs a fight and a fleet without bit 5.
    static bool is_idle(const uint8_t* fleet) noexcept {
        using namespace fleet_at;
        if (fleet_field<const uint8_t*>(fleet, kCombat + combat_at::kOwner) != fleet) return false;
        if (fleet_field<uint32_t>(fleet, kFlags) >> 5 & 1u) return true;
        return fleet_field<int32_t>(fleet, kCombat + combat_at::kFights) == 0 && fleet_field<int32_t>(fleet, kDoneOrders) == 0 &&
               fleet_field<int32_t>(fleet, kOrders) == 0;
    }

    void settle(uint8_t* fleet) const noexcept {
        const uint32_t flags = fleet_field<uint32_t>(fleet, fleet_at::kFlags);
        if ((flags >> 5 & 1u) || (flags >> 21 & 1u)) return;
        uint8_t* const combat = fleet + fleet_at::kCombat;
        // Stores only what changes, so that an idle fleet stays clean in the cache.
        const uint32_t system = system_of(fleet);
        if (fleet_field<uint32_t>(combat, combat_at::kSystem) != system) std::memcpy(combat + combat_at::kSystem, &system, 4);
        if (fleet_field<uint64_t>(combat, combat_at::kCleared) != 0u) std::memset(combat + combat_at::kCleared, 0, 8);
        if (fleet_field<uint16_t>(combat, combat_at::kClearedFlags) != 0u) std::memset(combat + combat_at::kClearedFlags, 0, 2);
    }

    // Does the step for an idle fleet; false: the caller has to run the original.
    template <class Original>
    bool handle(uint8_t* fleet, Original original) noexcept {
        if (!on || !is_idle(fleet)) return false;
        ++settled;
        if (verify) {
            compare(fleet, original);
        } else {
            settle(fleet);
        }
        return true;
    }

    // Runs both and keeps the result of the original.
    template <class Original>
    __declspec(noinline) void compare(uint8_t* fleet, Original original) noexcept {
        alignas(16) uint8_t before[kFleetSize], after[kFleetSize];
        std::memcpy(before, fleet, kFleetSize);
        original(fleet);
        std::memcpy(after, fleet, kFleetSize);
        std::memcpy(fleet, before, kFleetSize);
        settle(fleet);
        if (std::memcmp(fleet, after, kFleetSize) != 0) {
            ++mismatches;
            std::memcpy(fleet, after, kFleetSize);
        }
    }

    void pass_done(int64_t count) noexcept {
        if (!on) return;
        ++passes;
        fleets += static_cast<uint64_t>(count);
        if (passes == 1u || passes % kLogEvery == 0u) report();
    }

    void report() const {
        if (!log) return;
        log("IDLEFLEET passes=%llu fleets=%llu settled=%llu verify=%d mismatches=%llu", static_cast<unsigned long long>(passes),
            static_cast<unsigned long long>(fleets), static_cast<unsigned long long>(settled), verify ? 1 : 0,
            static_cast<unsigned long long>(mismatches));
    }

private:
    // As at 0x00E9B294: the handle, checked against the list of systems.
    uint32_t system_of(uint8_t* fleet) const noexcept {
        using PlaceFn = const uint8_t*(__fastcall*)(void* self);
        void* const place    = fleet + fleet_at::kPlace;
        const uint32_t handle = fleet_field<uint32_t>((*static_cast<PlaceFn* const*>(place))[1](place), 0x20);
        const uint8_t* const pool = *systems;
        const uint8_t* system = nullptr;
        if (pool) {
            const uint32_t index = handle & 0xffffffu;
            if (index < fleet_field<uint32_t>(pool, 0x20)) {
                system = fleet_field<const uint8_t* const*>(pool, 0x18)[static_cast<size_t>(index) * 2u + 1u];
            }
        }
        if (system && fleet_field<uint32_t>(system, 8) == handle) return handle;
        const uint8_t* const none = *null_system;
        return none ? fleet_field<uint32_t>(none, 8) : 0xffffffffu;
    }
};
inline IdleFleets g_idle_fleets;

} // namespace mts
