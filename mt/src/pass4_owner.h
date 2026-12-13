#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// Stellaris 4.6.2, S5E3. The index exists only while the producer builds
// the immutable snapshot. No game pointers or relation answers survive into
// the next job. A saturated bucket always means "call through", never alias.
namespace mts::pass4 {

using Slot = uint16_t;
inline constexpr Slot uncached = 0xffffu;
inline constexpr size_t capacity = 1024;
static_assert(capacity < uncached && (capacity & (capacity - 1)) == 0);

class OwnerIndex {
    std::array<const void*, capacity> keys_{};
public:
    Slot intern(const void* key) noexcept {
        if (!key) return uncached;
        size_t idx = (reinterpret_cast<uintptr_t>(key) * 11400714819323198485ull) >> 54;
        for (unsigned n = 0; n < 16; ++n, idx = (idx + 1) & (capacity - 1)) {
            if (keys_[idx] == key) return static_cast<Slot>(idx);
            if (!keys_[idx]) {
                keys_[idx] = key;
                return static_cast<Slot>(idx);
            }
        }
        return uncached;
    }
};

// Local to one viewer on one worker. Zero is "unknown". The calls are
// directional. Only the tested predicate of relation_type (==3) is cached.
// Access rights have six bits, including the valid all-zero mask.
class Viewer {
    struct Entry { uint8_t flags, access; };
    std::array<Entry, capacity> data_{};
    template<unsigned Shift, class Fn>
    bool predicate(Slot slot, Fn query) noexcept {
        if (slot >= capacity) return query();
        auto& flags = data_[slot].flags;
        if (flags & (1u << Shift)) {
            ++hits;
            return (flags & (2u << Shift)) != 0;
        }
        const bool answer = query();
        flags |= static_cast<uint8_t>((answer ? 3u : 1u) << Shift);
        return answer;
    }
public:
    uint64_t hits = 0;
    template<class Fn> bool hostile(Slot slot, Fn query) noexcept {
        return predicate<0>(slot, query);
    }
    template<class Fn> bool relation3(Slot slot, Fn query) noexcept {
        return predicate<2>(slot, query);
    }
    template<class Fn> uint8_t access(Slot slot, Fn query) noexcept {
        if (slot >= capacity) return query();
        auto& value = data_[slot].access;
        if (!(value & 0x80u)) value = static_cast<uint8_t>(query() | 0x80u);
        return static_cast<uint8_t>(value & 63u);
    }
};

} // namespace mts::pass4
