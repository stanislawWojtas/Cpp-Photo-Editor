#include "rawdev/engine/cancellable_task.hpp"

#include <utility>

namespace rawdev::engine {

CancellableTask::CancellableTask(Work work)
    : thread_{[this, work = std::move(work)](std::stop_token token) {
        work(std::move(token));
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

}  // namespace rawdev::engine
