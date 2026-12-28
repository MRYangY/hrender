#pragma once

#include <chrono>
#include <utility>

namespace hrender {

using MonotonicClock = std::chrono::steady_clock;

inline double elapsedMilliseconds(MonotonicClock::time_point start) noexcept {
    return std::chrono::duration<double, std::milli>(MonotonicClock::now() - start).count();
}

template<class Function>
auto measureCpu(Function&& work, double* milliseconds) {
    if (!milliseconds) return std::forward<Function>(work)();
    const auto start = MonotonicClock::now();
    auto result = std::forward<Function>(work)();
    *milliseconds = elapsedMilliseconds(start);
    return result;
}

} // namespace hrender
