#pragma once

#include <cstdint>

namespace mts {

// A stretch of code on one thread that only reads the game state, such as one sort of a list.
//
// Outside UpdateAI, opt_ai has to check a country's whole gateway and wormhole list on every
// distance query, because it cannot know whether the list changed. Inside a scope it checks
// once per country and keeps the answer until the scope ends.
//
// Header only on purpose: opt_ai and the module that opens scopes do not link to each other.
struct CountryReadScope {
    struct Memo {
        const void* country     = nullptr;
        const void* snapshot    = nullptr;
        uint64_t    graph_epoch = 0;
    };

    uint32_t depth      = 0;
    bool     verify     = false; // check the kept answer again on every query and count differences
    uint64_t reused     = 0;
    uint64_t mismatches = 0;
    Memo     memo[2];            // [0] usable gateways only, [1] with the always open ones

    void enter() noexcept {
        if (depth++ == 0u) forget();
    }
    void leave() noexcept {
        if (--depth == 0u) forget();
    }
    const void* find(const void* country, uint64_t graph_epoch, bool always) const noexcept {
        const Memo& m = memo[always ? 1 : 0];
        return depth != 0u && m.country == country && m.graph_epoch == graph_epoch ? m.snapshot : nullptr;
    }
    void keep(const void* country, uint64_t graph_epoch, bool always, const void* snapshot) noexcept {
        if (depth != 0u) memo[always ? 1 : 0] = { country, snapshot, graph_epoch };
    }

private:
    void forget() noexcept { memo[0] = memo[1] = {}; }
};

inline thread_local CountryReadScope t_country_read_scope;

} // namespace mts
