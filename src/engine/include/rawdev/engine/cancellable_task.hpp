#pragma once

#include <atomic>
#include <exception>
#include <functional>
#include <stop_token>
#include <thread>

namespace rawdev::engine {

/// Runs a unit of work on its own std::jthread and lets the owner cancel it.
///
/// The work receives a std::stop_token and is expected to poll it (or wait on
/// it) and return early once a stop is requested. This is the prototype of the
/// render cancellation used later by the engine: a new slider value requests a
/// stop of the outdated render instead of waiting for it.
///
/// An exception thrown by the work does not escape the thread function (that
/// would call std::terminate): it is caught, stored as a std::exception_ptr
/// and rethrown by rethrow_if_failed() on the owner's thread.
///
/// Destroying the task requests a stop and joins the thread (RAII, CP.25).
class CancellableTask {
 public:
  using Work = std::function<void(std::stop_token)>;

  explicit CancellableTask(Work work);

  CancellableTask(const CancellableTask&) = delete;
  CancellableTask& operator=(const CancellableTask&) = delete;
  CancellableTask(CancellableTask&&) = delete;
  CancellableTask& operator=(CancellableTask&&) = delete;
  ~CancellableTask() = default;

  /// Asks the work to stop. Returns false if a stop had already been requested.
  bool request_stop() noexcept;

  /// Blocks until the work has returned. Safe to call more than once.
  void wait();

  /// True once a stop has been requested.
  [[nodiscard]] bool stop_requested() const noexcept;

  /// True once the work has returned, whether cancelled or not.
  [[nodiscard]] bool finished() const noexcept;

  /// The exception thrown by the work, if any. Valid once finished() is true.
  [[nodiscard]] std::exception_ptr error() const noexcept;

  /// Waits for the work and rethrows its exception, if it threw one.
  void rethrow_if_failed();

 private:
  std::exception_ptr error_;  // written by the worker before finished_ is released
  std::atomic<bool> finished_{false};
  // Declared last: the thread starts after, and is joined before, every other member.
  std::jthread thread_;
};

}  // namespace rawdev::engine
