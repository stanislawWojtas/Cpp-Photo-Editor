#include "rawdev/engine/cancellable_task.hpp"

#include <exception>
#include <utility>

namespace rawdev::engine {

CancellableTask::CancellableTask(Work work)
    : thread_{[this, work = std::move(work)](std::stop_token token) {
        try {
          work(std::move(token));
        } catch (...) {
          error_ = std::current_exception();
        }
        finished_.store(true, std::memory_order_release);
      }} {}

bool CancellableTask::request_stop() noexcept {
  return thread_.request_stop();
}

void CancellableTask::wait() {
  if (thread_.joinable()) {
    thread_.join();
  }
}

bool CancellableTask::stop_requested() const noexcept {
  return thread_.get_stop_token().stop_requested();
}

bool CancellableTask::finished() const noexcept {
  return finished_.load(std::memory_order_acquire);
}

std::exception_ptr CancellableTask::error() const noexcept {
  return finished() ? error_ : nullptr;
}

void CancellableTask::rethrow_if_failed() {
  wait();
  if (error_) {
    std::rethrow_exception(error_);
  }
}

}  // namespace rawdev::engine
