#include "rawdev/engine/clock.hpp"

#include <chrono>
#include <cstdint>

namespace rawdev::engine {

std::int64_t steady_now_ns() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

}  // namespace rawdev::engine
