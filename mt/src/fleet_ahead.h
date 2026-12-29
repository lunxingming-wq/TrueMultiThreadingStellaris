#pragma once

#include <cstdint>
#include <xmmintrin.h>

namespace mts {

// Requests what the check at 0x00D980C0 reads of a fleet, a few fleets before its turn.
//
// Only prefetches, which never fault and change nothing.
// Header only on purpose: opt_s4_micro owns the loop, opt_fleet_ahead owns the switch.
struct FleetAhead {
    static constexpr uint16_t kFields[] = { 0x32c, 0x44c, 0x1268, 0x1280, 0x1340 };

    bool after_move = false;

    static void check_fields(const uint8_t* fleet) noexcept {
        for (const uint16_t at : kFields) _mm_prefetch(reinterpret_cast<const char*>(fleet + at), _MM_HINT_T0);
    }
};
inline FleetAhead g_fleet_ahead;

} // namespace mts
