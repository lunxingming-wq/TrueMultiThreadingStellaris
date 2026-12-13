#pragma once
#include <cstddef>
#include <cstdint>

// Tuning for the existing S5 daily queue, not a new simulation path.
// All fields read by workers stay immutable from dispatch through join.
namespace mts::grain {
struct Budget {
    double recent_ms = 0.0;
    bool busy = false;
    void observe(double ms) noexcept {
        recent_ms = recent_ms == 0.0 ? ms : recent_ms * .75 + ms * .25;
        if (recent_ms > 2.0) busy = true;
        else if (recent_ms < .8) busy = false;
    }
};
struct Plan {
    std::size_t heavy, medium_end, count, workers;
    bool busy;
    // The caller consumes the return value with one atomic fetch_add. A competing
    // claimant can advance the cursor; only the returned starting index owns work.
    std::size_t width(std::size_t cursor) const noexcept {
        if (cursor < heavy || cursor >= count) return 1;
        const auto left = count - cursor;
        if (left <= workers * 2) return 1;
        if (cursor < medium_end) return busy ? 2 : 4;
        if (left <= workers * 8) return busy ? 2 : 4;
        return busy ? 8 : 16;
    }
};
} // namespace mts::grain
