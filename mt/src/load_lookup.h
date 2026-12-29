#pragma once

#include "game_table.h"

#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

// Remembers what is in two long lists of the game, so that they need not be searched from one end to
// the other each time. Used by opt_load_lookup.cpp.

namespace mts::load_lookup {

// A list of the game without its table of functions.
struct List {
    const uint8_t* entries;
    int32_t        room;
    int32_t        count;
};

// Where a key is in the list of all modifiers. The list grows at its end. Whoever writes an entry
// that is already there has to call written().
class FirstPlace {
public:
    static constexpr size_t kEntry = 0xb0, kKey = 0x90;

    static uint32_t key_at(const List& l, int32_t place) noexcept { return game::field<uint32_t>(l.entries, static_cast<size_t>(place) * kEntry + kKey); }

    // What the game does.
    static int32_t search(const List& l, uint32_t key) noexcept {
        for (int32_t i = 0; i < l.count; ++i) {
            if (key_at(l, i) == key) return i;
        }
        return -1;
    }

    // The first place with this key, or -1.
    int32_t find(const List& l, uint32_t key) {
        {
            const std::shared_lock<std::shared_mutex> g(lock_);
            if (known_ == l.count) {
                const int32_t i = look(key);
                if (i < 0 || key_at(l, i) == key) return i;
            }
        }
        const std::unique_lock<std::shared_mutex> g(lock_);
        if (known_ > l.count) forget();
        learn(l);
        int32_t i = look(key);
        if (i >= 0 && key_at(l, i) != key) { // somebody did not call written()
            forget();
            learn(l);
            i = look(key);
        }
        return i;
    }

    void written(int32_t place) {
        const std::unique_lock<std::shared_mutex> g(lock_);
        if (place < known_) forget();
    }

private:
    int32_t look(uint32_t key) const {
        const auto it = first_.find(key);
        return it == first_.end() ? -1 : it->second;
    }
    void learn(const List& l) {
        for (; known_ < l.count; ++known_) first_.try_emplace(key_at(l, known_), known_);
    }
    void forget() {
        first_.clear();
        known_ = 0;
    }

    std::shared_mutex                     lock_;
    std::unordered_map<uint32_t, int32_t> first_;
    int32_t                               known_ = 0; // so many entries are in first_
};

// How many entries each object has in the list of things to do after loading. For one thread only.
// Only the end of loading empties the list without telling; the number of entries shows that.
class Owners {
public:
    static constexpr size_t kEntry = 0xa8, kOwner = 0x60;

    static const void* owner_of(const uint8_t* entry) noexcept { return game::field<const void*>(entry, kOwner); }

    bool has(const List& l, const void* owner) {
        if (l.count == 0) return false;
        if (stale_ || l.count != total_) count_again(l);
        return of_.contains(owner);
    }

    // Around the call that adds an entry. The game may do the thing at once instead, and that may
    // add or remove other entries.
    bool before_adding(const List& l) const noexcept { return !stale_ && l.count == total_; }
    void added(const List& l, const void* owner, bool in_step) {
        if (in_step && l.count == total_ + 1) {
            ++of_[owner];
            ++total_;
        } else if (!in_step || l.count != total_) {
            stale_ = true;
        }
    }

    // After the game has removed all entries of `owner`.
    void removed(const List& l, const void* owner) {
        if (const auto it = of_.find(owner); it != of_.end()) {
            total_ -= it->second;
            of_.erase(it);
        }
        if (l.count != total_) stale_ = true;
    }

    uint64_t recounts() const noexcept { return recounts_; }

private:
    void count_again(const List& l) {
        of_.clear();
        stale_ = true; // stays so when there is no memory
        for (int32_t i = 0; i < l.count; ++i) ++of_[owner_of(l.entries + static_cast<size_t>(i) * kEntry)];
        total_ = l.count;
        stale_ = false;
        ++recounts_;
    }

    std::unordered_map<const void*, int32_t> of_;
    int32_t                                  total_    = 0;
    bool                                     stale_    = false;
    uint64_t                                 recounts_ = 0;
};

} // namespace mts::load_lookup
