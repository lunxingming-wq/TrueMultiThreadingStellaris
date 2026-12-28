// SPDX-License-Identifier: MIT
#include "cleanup.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <numeric>
#include <random>
#include <vector>

using stellaris_lab::Cleanup;
using stellaris_lab::State;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::abort(); } } while (0)

template<class K>
struct List {
    // Deliberately different layout from the original host.
    struct Node { Node* next{}; bool marked{}; K owner{}; Node* prev{}; };
    std::vector<std::unique_ptr<Node>> nodes;
    Node* last{};
    Node* first{};
    std::size_t count{}, visits{}, calls{};
    bool busy{};

    explicit List(std::size_t n) : count(n) {
        for (std::size_t i = 0; i < n; ++i) {
            auto p = std::make_unique<Node>();
            if constexpr (std::is_pointer_v<K>) p->owner = p.get();
            else p->owner = static_cast<K>(i + 1);
            p->prev = last;
            if (last) last->next = p.get();
            else first = p.get();
            last = p.get();
            nodes.push_back(std::move(p));
        }
    }
    // The host always performs its usual front search, unlink and destruction.
    void erase(K k) noexcept {
        ++calls;
        for (auto p = first; p; p = p->next) {
            ++visits;
            if (p->owner != k) continue;
            if (p->prev) p->prev->next = p->next;
            else first = p->next;
            if (p->next) p->next->prev = p->prev;
            else last = p->prev;
            --count;
            if constexpr (std::is_integral_v<K>) nodes[static_cast<std::size_t>(k) - 1].reset();
            return;
        }
    }
    void check(const std::vector<K>& expected) const {
        CHECK(count == expected.size());
        auto p = first;
        Node* prev = nullptr;
        for (K key : expected) {
            CHECK(p && p->owner == key && p->prev == prev);
            prev = p;
            p = p->next;
        }
        CHECK(!p && prev == last);
    }
};
using Registry = List<unsigned>;

static std::size_t checked = 0;
template<class K>
static void trial(std::size_t n, std::size_t q, int pattern, unsigned seed) {
    List<K> r(n);
    std::vector<K> model;
    for (auto& p : r.nodes) model.push_back(p->owner);
    auto queue = model;
    if (pattern == 1) std::reverse(queue.begin(), queue.end());
    if (pattern == 2) std::shuffle(queue.begin(), queue.end(), std::mt19937(seed));
    if (pattern == 3) {
        std::reverse(queue.begin(), queue.end());
        std::shuffle(queue.begin(), queue.begin()+static_cast<std::ptrdiff_t>(q/2), std::mt19937(seed));
    }
    Cleanup pass(r,q,true);
    std::size_t baseline = 0;
    for (std::size_t i = 0; i < q; ++i) {
        auto key = queue[i % n];
        if (pattern == 2 && i % 13 == 0) key = K{};
        const auto it = std::find(model.begin(), model.end(), key);
        baseline += static_cast<std::size_t>(it - model.begin()) + (it != model.end() ? 1u : 0u);
        if (it != model.end()) model.erase(it);
        const auto old = pass.steps();
        pass.release(key, [&](K value) noexcept { r.erase(value); });
        CHECK(pass.steps() - old <= 1024 && r.calls == i + 1 && pass.state() != State::invalid);
        r.check(model);
        ++checked;
    }
    if (pattern == 0 || n < 1024 || q < 128 || q >= n)
        CHECK(!pass.built() && pass.moves() == 0 && !pass.steps());
    if (n == 6416 && q == 1174 && pattern == 1) {
        CHECK(pass.moves() == q && r.visits == q && pass.steps() == q);
        std::printf("Synthetic tail-only: scans=%zu, indexed=%zu, probes=%zu, host=%zu\n",
                    baseline,n,pass.steps(),r.visits);
    }
}

static void guards() {
    for (int failure = 0; failure < 10; ++failure) {
        Registry r(1500);
        Cleanup pass(r,128,true);
        switch (failure) {
        case 0: r.busy = true; break;
        case 1: r.nodes[50]->marked = true; break;
        case 2: r.nodes[50]->owner = 1; break;
        case 3: r.nodes[50]->owner = 0; break;
        case 4: r.nodes[50]->prev = nullptr; break;
        case 5: r.nodes[50]->next = r.nodes[25].get(); break;
        case 6: --r.count; break;
        case 7: r.last = nullptr; break;
        case 8: r.first->prev = r.last; break;
        case 9: r.nodes[50]->next = nullptr; break;
        }
        int calls = 0;
        // Malformed fixtures only use a counting callback.
        pass.release(1500,[&](unsigned) noexcept { ++calls; });
        CHECK(calls == 1 && pass.state() == State::invalid && pass.moves() == 0);
    }
    Registry r(4096);
    auto remove = [&](unsigned k) noexcept { r.erase(k); };
    Cleanup off(r,128);
    off.release(4096,remove);
    CHECK(off.state() == State::skipped && off.moves() == 0 && r.calls == 1);
    Cleanup changed(r,128,true);
    changed.release(4095,remove);
    CHECK(changed.moves() == 1);
    r.erase(4094);
    changed.release(4093,remove);
    CHECK(changed.moves() == 1 && changed.state() == State::invalid && r.calls == 4);
    Cleanup cold(r,128,true);
    for (unsigned i = 0; i < 32; ++i) cold.release(10000+i,remove);
    CHECK(cold.state() == State::stopped && !cold.steps());
    Cleanup mismatch(r,128,true);
    mismatch.release(1,[](unsigned) noexcept {});
    CHECK(mismatch.state() == State::invalid);
    Cleanup nested(r,128,true);
    nested.release(4092,[&](unsigned k) noexcept {
        r.erase(k);
        nested.release(2,remove);
    });
    CHECK(nested.state() == State::invalid && r.calls == 38);
    Cleanup unwound(r,128,true);
    try {
        unwound.release(4091,[&](unsigned k) { r.erase(k); throw 9; });
        CHECK(false);
    } catch (int error) { CHECK(error == 9); }
    CHECK(unwound.state() == State::invalid && r.calls == 39 && r.last->owner == 4090);
    Cleanup stale(r,128,true);
    stale.release(4090,remove);
    r.last->owner = 9000;
    stale.release(4089,remove);
    CHECK(stale.state() == State::invalid && stale.moves() == 1 && r.calls == 41);
    Registry large(1);
    large.count = 131073;
    CHECK(Cleanup(large,128,true).state() == State::skipped);
}

static void bounds() {
    Registry r(4096);
    auto remove = [&](unsigned k) noexcept { r.erase(k); };
    Cleanup pass(r,128,true);
    pass.release(3072,remove); // just beyond the 1024-step budget
    CHECK(pass.built() && pass.moves() == 0 && pass.steps() == 0);
    pass.release(3073,remove);
    CHECK(pass.moves() == 1 && pass.steps() == 1024);
    pass.release(3073,remove); // already removed
    CHECK(r.count == 4094 && pass.moves() == 1 && r.calls == 3);
    for (unsigned k = 4096; k > 3971; --k) pass.release(k,remove);
    CHECK(pass.moves() == 126 && r.calls == 128);
    pass.release(3971,remove); // exhausted the declared batch size
    CHECK(pass.moves() == 126 && r.calls == 129 && pass.state() == State::stopped);
    Cleanup busy(r,128,true);
    busy.release(3970,remove);
    r.busy = true;
    busy.release(3969,remove);
    CHECK(busy.state() == State::invalid && busy.moves() == 1);
    Registry smaller(1200);
    Cleanup shortBudget(smaller,128,true);
    shortBudget.release(801,[&](unsigned k) { smaller.erase(k); });
    CHECK(shortBudget.steps() == 400 && shortBudget.moves() == 1);
}

int main() {
    guards();
    bounds();
    for (int p = 0; p != 4; ++p) {
        trial<unsigned>(6416,1174,p,867);
        trial<const void*>(1800,256,p,51);
        trial<unsigned>(1023,128,p,1);
        trial<unsigned>(1024,127,p,1);
        trial<unsigned>(1024,128,p,1);
        trial<unsigned>(1100,1100,p,1);
        trial<unsigned>(1100,1120,p,1);
    }
    for (unsigned seed = 1; seed <= 60; ++seed)
        trial<unsigned>(1337 + 29*seed,130 + 7*seed,2,seed);
    for (unsigned seed = 1; seed <= 8; ++seed)
        trial<unsigned>(16480,1174,3,seed);
    std::printf("PASS: %zu requests checked against reference order and links\n",checked);
}
