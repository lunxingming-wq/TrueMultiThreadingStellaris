#pragma once

#include "game_table.h"

#include <cstddef>
#include <cstdint>
#include <xmmintrin.h>

// The five numbers a country keeps about its fleets, added up in one go. No hooks in here, so the
// tests can compare it with a plain copy of what the game does.

namespace mts::fleet_totals {

using game::field;

// Where things are in a fleet.
constexpr size_t kFleetId      = 0x030;  // int32_t
constexpr size_t kPower        = 0x308;  // int64_t, read at 0x00A2AA46
constexpr size_t kPowerOther   = 0x310;  // int64_t, read at 0x00810DBA
constexpr size_t kFleetFlags   = 0x1268; // uint32_t: 0x002 and 0x200 matter here
constexpr size_t kFleetMarks   = 0x1278; // uint8_t: 0x10 = counts for the first number
constexpr size_t kFleetType    = 0x1280; // uint8_t
constexpr size_t kSize         = 0x1288; // int64_t, read at 0x00A2A851
constexpr size_t kSizeOther    = 0x1298; // int64_t, read at 0x00A2AB3E

struct Game {
    using AskFn = bool(__fastcall*)(const uint8_t* fleet);

    const uint8_t* table;      // of all fleets
    const uint8_t* no_fleet;   // stands in for an id that is not used any more
    AskFn          is_first;   // 0x00D8A080: kind 1 of the first ship
    AskFn          is_second;  // 0x00D8A110: kind 2 of the first ship
    AskFn          left_out;   // 0x00F9BED0, only asked for type 10
    bool (*second_is_free)();  // a setting: kind 2 does not count for the first number
};

// Named after the place in the country (0x00810CAE to 0x00810DF7).
struct Totals {
    int64_t at_3420 = 0;
    int64_t at_3428 = 0;
    int64_t at_33f8 = 0;
    int64_t at_3400 = 0;
    int64_t at_3408 = 0;

    bool operator==(const Totals&) const = default;
};

inline const uint8_t* find(const Game& g, int32_t id) noexcept {
    const uint8_t* const* const e = game::place(g.table, id);
    return e && *e && field<int32_t>(*e, kFleetId) == id ? *e : g.no_fleet;
}

// Only two sorts of fleets count at all: type 0, and type 10 with flag 0x200. The game asks about the
// first ship of every fleet before it looks at the type, once for each number.
inline Totals add_up(const Game& g, const int32_t* ids, int count, int* counted = nullptr) noexcept {
    constexpr int kAhead = 6;
    const auto fetch = [](const void* p) { _mm_prefetch(static_cast<const char*>(p), _MM_HINT_T0); };
    Totals t;
    int    n = 0;
    for (int i = 0; i < count; ++i) {
        if (i + 2 * kAhead < count) {
            if (const auto* const e = game::place(g.table, ids[i + 2 * kAhead])) fetch(e);
        }
        if (i + kAhead < count) {
            const auto* const e = game::place(g.table, ids[i + kAhead]);
            if (e && *e) {
                fetch(*e + kFleetId);
                fetch(*e + kFleetFlags);
                fetch(*e + kFleetType);
            }
        }
        const uint8_t* const f       = find(g, ids[i]);
        const uint8_t        type    = f[kFleetType];
        const uint32_t       flags   = field<uint32_t>(f, kFleetFlags);
        const bool           special = type == 10u && (flags & 0x200u) != 0;
        if (type != 0u && !special) continue;
        ++n;
        const int64_t power = special || (flags & 0x2u) == 0 ? field<int64_t>(f, kPower) : 0;
        t.at_33f8 += power;
        const bool first = g.is_first(f), second = g.is_second(f);
        if (!first && !second) {
            t.at_3400 += power;
            t.at_3408 += field<int64_t>(f, kPowerOther);
        }
        if (first || (special && g.left_out(f))) continue;
        if (!second) t.at_3428 += field<int64_t>(f, kSizeOther);
        if ((f[kFleetMarks] & 0x10u) != 0 && !(second && g.second_is_free())) t.at_3420 += field<int64_t>(f, kSize);
    }
    if (counted) *counted = n;
    return t;
}

} // namespace mts::fleet_totals
