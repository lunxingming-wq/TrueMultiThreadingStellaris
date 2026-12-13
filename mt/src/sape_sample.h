#pragma once
#include <cstdint>

// No allocations or locks in the hot path. Each block is ten AdvanceTick
// completions, not a guessed calendar date. CPU changes are lower bounds.
namespace mts::sape {
struct Block {
    uint64_t ticks = 0, micro = 0, ai = 0, daily = 0, monthly = 0;
    uint32_t calls = 0, transitions = 0, count = 0;
    uint32_t histogram[64]{};
    uint32_t last = 64;
    void sample(uint32_t cpu) noexcept {
        if (cpu >= 64) return;
        if (last < 64 && cpu != last) ++transitions;
        last = cpu;
        ++histogram[cpu];
        ++count;
    }
    void stage(unsigned id, uint64_t elapsed) noexcept {
        switch (id) {
        case 0: ticks += elapsed; ++calls; break;
        case 1: micro += elapsed; break;
        case 2: ai += elapsed; break;
        case 3: daily += elapsed; break;
        case 4: monthly += elapsed; break;
        }
    }
    void reset() noexcept {
        const auto keep = last;
        *this = {};
        last = keep;
    }
};
} // namespace mts::sape
