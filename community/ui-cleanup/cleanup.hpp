// SPDX-License-Identifier: MIT
// An optional, one-pass accelerator for front-search removal from a doubly linked list.
// The host owns all nodes. See README.md for the exclusive access and callback contract.
#pragma once
#include <algorithm>
#include <cstddef>
#include <optional>
#include <type_traits>
#include <unordered_map>

namespace stellaris_lab {
enum class State { skipped, ready, indexed, stopped, invalid };

template<class Registry>
class Cleanup {
    using Node = std::remove_pointer_t<decltype(Registry::first)>;
    using Key = decltype(Node::owner);
    static_assert(std::is_pointer_v<Key> || std::is_integral_v<Key>);
    static_assert(std::is_integral_v<decltype(Registry::count)>);

    struct Entry { Node* node; std::size_t rank; };
    Registry& r;
    std::optional<std::unordered_map<Key, Entry>> index;
    Node* first;
    Node* last;
    std::size_t size, remaining;
    State state_ = State::skipped;
    bool inside = false;
    unsigned misses = 0;
    std::size_t moves_ = 0, steps_ = 0;

    bool consistent() const noexcept {
        return !r.busy && r.count > 0 && static_cast<std::size_t>(r.count) == size
            && r.first == first && r.last == last && first && last
            && !first->prev && !last->next && !first->marked && !last->marked;
    }

    bool build() {
        index.emplace().reserve(size);
        Node* prev = nullptr;
        for (Node* p = r.first; p; p = p->next) {
            if (index->size() >= size || p->prev != prev || p->marked || !p->owner ||
                !index->emplace(p->owner, Entry{p, index->size()}).second) return false;
            prev = p;
        }
        return prev == r.last && index->size() == size;
    }

    // Never chase a pointer from the index. Validate against a bounded walk
    // from the current tail. A deletion cannot increase a survivor's rank.
    Node* probe(Key key, const Entry& e) noexcept {
        const auto budget = (std::min)(size / 3, std::size_t{1024});
        if (e.rank < size - budget) return nullptr;
        Node* next = nullptr;
        Node* p = last;
        for (std::size_t i = 0; p && i < budget; ++i) {
            ++steps_;
            if (p->next != next || p->marked || !p->prev || p->prev->next != p) {
                state_ = State::invalid;
                return nullptr;
            }
            if (p->owner == key || p == e.node) {
                if (p == e.node && p->owner == key && p != first) return p;
                state_ = State::invalid;
                return nullptr;
            }
            next = p;
            p = p->prev;
        }
        return nullptr;
    }

public:
    // Counts bound work and memory, independent of dates, clock speed or core IDs.
    explicit Cleanup(Registry& list, std::size_t pending, bool enabled = false) noexcept
        : r(list), first(r.first), last(r.last), size(static_cast<std::size_t>(r.count)),
          remaining(pending) {
        if (enabled && !r.busy && size >= 1024 && size <= 131072 &&
            pending >= 128 && pending < size) state_ = State::ready;
    }
    Cleanup(const Cleanup&) = delete;
    Cleanup& operator=(const Cleanup&) = delete;
    State state() const noexcept { return state_; }
    std::size_t moves() const noexcept { return moves_; }
    std::size_t steps() const noexcept { return steps_; }
    bool built() const noexcept { return index.has_value(); }

    // remove(key) must search from the head and unlink the first
    // match before observing any other list state. It is always called once.
    template<class Remove>
    void release(Key key, Remove&& remove) {
        static_assert(std::is_void_v<decltype(remove(key))>, "Use a void removal callback");
        if (inside) state_ = State::invalid;
        if (state_ != State::ready && state_ != State::indexed) return remove(key);
        if (!consistent()) {
            state_ = State::invalid;
            return remove(key);
        }
        if (!remaining || size < 1024 || remaining >= size) {
            state_ = State::stopped;
            return remove(key);
        }
        --remaining;
        // Skip index construction entirely for head-first workloads.
        const bool head = key && first->owner == key;
        Node* candidate = nullptr;
        bool hit = head;
        try {
            if (state_ == State::ready && !head) {
                if (remaining + 1 < 128) state_ = State::stopped;
                else state_ = build() ? State::indexed : State::invalid;
            }
            if (state_ == State::indexed) {
                const auto it = index->find(key);
                hit = it != index->end();
                if (hit) {
                    if (head && it->second.node != first) state_ = State::invalid;
                    if (!head) candidate = probe(key, it->second);
                    index->erase(it);
                } else if (head) state_ = State::invalid;
                if (candidate) misses = 0;
                else if (++misses >= 32 && state_ == State::indexed) state_ = State::stopped;
            }
        } catch (...) {
            state_ = State::invalid; // No mutation yet, including on allocation failure.
        }
        if (state_ == State::invalid || state_ == State::stopped) return remove(key);

        Node* expectedFirst = head ? first->next : first;
        Node* expectedLast = candidate == last ? last->prev : last;
        inside = true;
        if (candidate) {
            // No allocation or notification between promotion and original removal.
            candidate->prev->next = candidate->next;
            if (candidate->next) candidate->next->prev = candidate->prev;
            else r.last = candidate->prev;
            candidate->prev = nullptr;
            candidate->next = first;
            first->prev = candidate;
            r.first = candidate;
            ++moves_;
        }
        // Propagate host exceptions. Never retry an operation that may have committed.
        try {
            remove(key);
        } catch (...) {
            inside = false;
            state_ = State::invalid;
            throw;
        }
        inside = false;
        size -= hit ? 1u : 0u;
        first = r.first;
        last = r.last;
        if (first != expectedFirst || last != expectedLast || !consistent() ||
            (state_ == State::indexed && index->size() != size))
            state_ = State::invalid;
    }
};
} // namespace stellaris_lab
