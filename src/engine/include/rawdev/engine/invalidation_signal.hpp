#pragma once

// Signal "parameters of stage N changed" for the DevelopSession cache,
// implemented with Boost.Signals2 in invalidation_signal.cpp. A thin wrapper
// keeps Boost out of the rawdev.engine module units (GCC 14,
// docs/OGRANICZENIA.md #15).

#include <functional>
#include <memory>

namespace rawdev::engine {

class InvalidationSignal {
 public:
  using Slot = std::function<void(int first_stage)>;

  InvalidationSignal();
  ~InvalidationSignal();
  InvalidationSignal(const InvalidationSignal&) = delete;
  InvalidationSignal& operator=(const InvalidationSignal&) = delete;
  InvalidationSignal(InvalidationSignal&&) = delete;
  InvalidationSignal& operator=(InvalidationSignal&&) = delete;

  /// Slots run in connection order.
  void connect(Slot slot);
  void emit(int first_stage);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace rawdev::engine
