#pragma once
#include <atomic>
#include <cstdint>
#include <cstddef>

// Private diagnostic experiment. The observer consumes only already-computed
// scalar identifiers, sizes and digests. It never supplies a simulation result.
namespace mts::history_audit {
enum class Result : uint8_t { Same, Different, Cold, Collision, Repeated, Busy, Invalid };
constexpr bool paired(Result r) noexcept { return r == Result::Same || r == Result::Different; }

struct Payload {
    uint64_t h0, h1;
    int32_t ids, vals;
    bool operator==(const Payload&) const noexcept = default;
};
struct Reference {
    uint32_t seq;
    uint64_t observation;
};
struct Entry {
    uintptr_t token;
    uint32_t seq;
    Payload payload;
    uint64_t observation;
};
constexpr size_t kWays = 8;
struct Set {
    std::atomic_flag inUse = ATOMIC_FLAG_INIT;
    unsigned next = 0;
    Entry entries[kWays]{};

    Result observe(uintptr_t key, uint32_t seq, Payload p,
                   uint64_t observation = 0, Reference* prior = nullptr) noexcept {
        if (prior) *prior = {};
        if (!key || !seq || p.ids < 0 || p.vals < 0) return Result::Invalid;
        if (inUse.test_and_set(std::memory_order_acquire)) return Result::Busy;
        Entry* previous = nullptr;
        Entry* empty = nullptr;
        for (Entry& e : entries) {
            if (e.token == key) { previous = &e; break; }
            if (!e.token && !empty) empty = &e;
        }
        Result r;
        if (previous) {
            if (prior) *prior = {previous->seq, previous->observation};
            r = previous->seq == seq ? Result::Repeated :
                (previous->payload == p ? Result::Same : Result::Different);
        } else if (empty) {
            previous = empty;
            r = Result::Cold;
        } else {
            previous = &entries[next];
            next = (next + 1) % kWays;
            r = Result::Collision;
        }
        *previous = Entry{key,seq,p,observation};
        inUse.clear(std::memory_order_release);
        return r;
    }
};
struct Counts {
    uint32_t oldCold, oldCollision, oldBusy, oldRepeat;
    uint32_t same, different, cold, collision, repeated, busy, invalid;
    uint32_t recovered, recoveredDifferent, conflicts;
    uint32_t older, newer, other, olderDiff, newerDiff, otherDiff, identicalDiff;
    void add(Result old, Result fresh, Reference direct = {}, Reference grouped = {}) noexcept {
        oldCold += old == Result::Cold;
        oldCollision += old == Result::Collision;
        oldBusy += old == Result::Busy;
        oldRepeat += old == Result::Repeated;
        same += fresh == Result::Same;
        different += fresh == Result::Different;
        cold += fresh == Result::Cold;
        collision += fresh == Result::Collision;
        repeated += fresh == Result::Repeated;
        busy += fresh == Result::Busy;
        invalid += fresh == Result::Invalid;
        recovered += !paired(old) && paired(fresh);
        recoveredDifferent += !paired(old) && fresh == Result::Different;
        conflicts += paired(old) && paired(fresh) && old != fresh;
        if (!paired(old) || !paired(fresh)) return;
        const bool disagreement = old != fresh;
        if (grouped.seq < direct.seq) { ++older; olderDiff += disagreement; }
        else if (grouped.seq > direct.seq) { ++newer; newerDiff += disagreement; }
        else if (!grouped.observation || grouped.observation != direct.observation) {
            ++other; otherDiff += disagreement;
        } else identicalDiff += disagreement;
    }
};
constexpr uint64_t pack(uint32_t low, uint32_t high) noexcept {
    return low | (static_cast<uint64_t>(high) << 32);
}
} // namespace mts::history_audit
