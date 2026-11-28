#pragma once

// Monotonic clock for the stage profiler. Declared in a plain header and
// defined in clock.cpp so that <chrono> stays out of the rawdev.engine module
// units (GCC 14, docs/OGRANICZENIA.md #15).

#include <cstdint>

namespace rawdev::engine {

/// Monotonic clock reading in nanoseconds (std::chrono::steady_clock).
[[nodiscard]] std::int64_t steady_now_ns() noexcept;

}  // namespace rawdev::engine
