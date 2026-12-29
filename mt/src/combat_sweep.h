#pragma once

#include "fleet_list.h"

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <windows.h>

namespace mts {

// The two combat passes over all fleets, ten times a day (CGameState::MicroUpdate).
//
// Pass 1 (0x003486A0, parallel) lets every fleet look for enemies in its system.
// Pass 2 (0x002EF97F, serial) starts and ends fights, in list order.
//
// Header only on purpose: opt_s4_micro owns the hooks and opt_combat_sweep owns the switches;
// they do not link to each other.

inline bool fleet_gone(const uint8_t* fleet) noexcept {
    return (fleet_field<uint32_t>(fleet, fleet_at::kFlags) >> 21 & 1u) != 0u;
}
inline bool fleet_never_fights(const uint8_t* fleet) noexcept {
    const uint32_t s = fleet_field<uint32_t>(fleet, fleet_at::kState);
    return s == 0u || s == 1u || s == 4u || s == 5u;
}
// Without any of these, pass 2 leaves the fleet as it is.
inline bool combat_has_work(const uint8_t* combat) noexcept {
    return fleet_field<int32_t>(combat, combat_at::kFights) != 0 || fleet_field<int32_t>(combat, combat_at::kContacts) != 0 ||
           combat[combat_at::kSighted] != 0 || fleet_field<int32_t>(combat, combat_at::kTargets) > 0;
}

struct CombatSweep {
    static constexpr int64_t kNoWork   = INT64_MAX;
    static constexpr int64_t kChunk    = 32;
    static constexpr int64_t kAhead    = 6;   // fleets between the prefetch and the use
    static constexpr int32_t kMaxTids  = 16;
    static constexpr uint64_t kLogEvery = 1024u;

    bool on     = false;
    bool verify = false;
    void (*log)(const char* fmt, ...) = nullptr;

    // Left by pass 1 for the pass 2 that follows it.
    int64_t first_work = 0;
    int64_t counted    = -1;

    uint64_t passes     = 0;
    uint64_t idle       = 0; // passes where pass 2 had nothing to do at all
    uint64_t fleets     = 0;
    uint64_t skipped    = 0; // fleets pass 2 did not have to look at
    uint64_t handled    = 0;
    uint64_t mismatches = 0; // VERIFY: fleets with work before first_work

    void report() const {
        if (!log) return;
        log("COMBATSWEEP passes=%llu idle=%llu fleets=%llu skipped=%llu handled=%llu verify=%d mismatches=%llu",
            static_cast<unsigned long long>(passes), static_cast<unsigned long long>(idle),
            static_cast<unsigned long long>(fleets), static_cast<unsigned long long>(skipped),
            static_cast<unsigned long long>(handled), verify ? 1 : 0, static_cast<unsigned long long>(mismatches));
    }
};
inline CombatSweep g_combat_sweep;

#pragma warning(push)
#pragma warning(disable : 4324) // padding between the threads is intended
// Pass 1. The threads take the fleets in chunks, as the original loop does.
struct CombatSearch {
    using Body = void(__fastcall*)(uint8_t* combat);
    struct alignas(64) PerThread {
        int64_t  first_work = CombatSweep::kNoWork;
        uint64_t ran        = 0;
    };

    FleetList        list;
    int64_t          count = 0;
    Body             body  = nullptr;
    alignas(64) volatile LONG64 next = 0;
    PerThread        out[CombatSweep::kMaxTids];

    static void worker(uint32_t tid, uint32_t /*nthreads*/, void* ctx) {
        auto& job = *static_cast<CombatSearch*>(ctx);
        job.run(job.out[tid]);
    }

    void run(PerThread& mine) noexcept {
        using namespace fleet_at;
        static constexpr size_t kLines[] = { kHandle, kShips, kState, kCombat + 0x78, kCombat + combat_at::kFights,
                                             kCombat + combat_at::kTargets, kCombat + combat_at::kContacts, kFlags,
                                             kKind, kLostShips };
        for (;;) {
            const int64_t begin = InterlockedExchangeAdd64(&next, CombatSweep::kChunk);
            if (begin >= count) return;
            const int64_t end = begin + CombatSweep::kChunk < count ? begin + CombatSweep::kChunk : count;
            for (int64_t i = begin; i < begin + CombatSweep::kAhead && i < end; ++i) list.prefetch(i, kLines);
            for (int64_t i = begin; i < end; ++i) {
                if (i + CombatSweep::kAhead < end) list.prefetch(i + CombatSweep::kAhead, kLines);
                uint8_t* const fleet = list.at(i);
                if (fleet_gone(fleet)) continue;
                uint8_t* const combat   = fleet + kCombat;
                const bool     never    = fleet_never_fights(fleet);
                const bool     can_fight = (fleet_field<uint32_t>(fleet, kFlags) >> 10 & 1u) != 0u && fleet[kKind] != 0x0cu;
                if (never || !can_fight) {
                    clear_results(combat); // all the original body does for such a fleet
                } else {
                    body(combat);
                    ++mine.ran;
                }
                // A fleet that can no longer fight may still have to leave its old fights.
                if (!never && i < mine.first_work && combat_has_work(combat)) mine.first_work = i;
            }
        }
    }

    // Stores only when something is there, so that idle fleets stay clean in the cache.
    static void clear_results(uint8_t* combat) noexcept {
        for (const size_t at : { combat_at::kTargets, combat_at::kContacts }) {
            if (fleet_field<uint32_t>(combat, at) != 0u) std::memset(combat + at, 0, 4);
        }
        if (combat[combat_at::kSighted] != 0) combat[combat_at::kSighted] = 0;
    }

    void finish(CombatSweep& sweep) const noexcept {
        sweep.first_work = CombatSweep::kNoWork;
        for (const PerThread& t : out) {
            if (t.first_work < sweep.first_work) sweep.first_work = t.first_work;
        }
        sweep.counted = count;
    }
};
#pragma warning(pop)

// Pass 2. Nothing runs between the passes that touches a fleet, and handling a fleet is the only
// thing that can give work to a later one. So everything before the first fleet with work can be
// skipped; from there on each fleet is checked as before.
template <class IsValid, class Handle>
void combat_resolve(CombatSweep& sweep, const FleetList& list, int64_t count, IsValid is_valid, Handle handle) {
    using namespace fleet_at;
    static constexpr size_t kLines[] = { kHandle, kCombat + combat_at::kFights, kCombat + combat_at::kTargets,
                                         kCombat + combat_at::kContacts };
    int64_t first = sweep.counted == count ? sweep.first_work : 0;
    sweep.counted = -1;
    if (first > count) first = count;

    ++sweep.passes;
    sweep.idle += first == count;
    sweep.fleets += static_cast<uint64_t>(count);
    sweep.skipped += static_cast<uint64_t>(first);

    for (int64_t i = sweep.verify ? 0 : first; i < count; ++i) {
        if (i + CombatSweep::kAhead < count) list.prefetch(i + CombatSweep::kAhead, kLines);
        uint8_t* const fleet  = list.at(i);
        uint8_t* const combat = fleet + kCombat;
        if (!combat_has_work(combat) || !is_valid(fleet) || fleet_gone(fleet)) continue;
        const int32_t ships = fleet_field<int32_t>(fleet, kShips);
        if (ships != 0) {
            const int32_t hidden = fleet_field<int32_t>(fleet, kHiddenShips);
            if (hidden > 0 && hidden >= ships - fleet_field<int32_t>(fleet, kLostShips)) continue;
        }
        if (fleet_never_fights(fleet)) continue;
        if (i < first) ++sweep.mismatches;
        handle(combat);
        ++sweep.handled;
    }

    if (sweep.passes == 1u || sweep.passes % CombatSweep::kLogEvery == 0u) sweep.report();
}

} // namespace mts
