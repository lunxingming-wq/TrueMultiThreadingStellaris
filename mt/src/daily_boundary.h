#pragma once

#include <cstdint>

namespace mts {

// Private timing landmarks only. Never part of the MEDG nesting stack.
enum class DailyBoundary : uint16_t { Pass4 = 11, Focus = 14 };
class DailyBoundaryTimer final {
public:
    explicit DailyBoundaryTimer(DailyBoundary label) noexcept;
    ~DailyBoundaryTimer() noexcept;
    DailyBoundaryTimer(const DailyBoundaryTimer&) = delete;
    DailyBoundaryTimer& operator=(const DailyBoundaryTimer&) = delete;
private:
    uint64_t start_;
    DailyBoundary label_;
};

} // namespace mts
