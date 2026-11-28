// Checks cancellation of rawdev::engine::CancellableTask (std::jthread + std::stop_token).

#include "rawdev/engine/cancellable_task.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <thread>

namespace {

using namespace std::chrono_literals;
using rawdev::engine::CancellableTask;

TEST(CancellableTask, RunsWorkToCompletion) {
  std::atomic<int> value{0};
  CancellableTask task{[&value](std::stop_token) { value.store(42); }};

  task.wait();

  EXPECT_TRUE(task.finished());
  EXPECT_FALSE(task.stop_requested());
  EXPECT_EQ(value.load(), 42);
}

TEST(CancellableTask, StopsPollingLoopOnRequest) {
  std::atomic<bool> started{false};
  std::atomic<long long> iterations{0};
  CancellableTask task{[&](std::stop_token token) {
    started.store(true);
    while (!token.stop_requested()) {
      iterations.fetch_add(1, std::memory_order_relaxed);
      std::this_thread::yield();
    }
  }};

  while (!started.load()) {
    std::this_thread::yield();
  }
  EXPECT_FALSE(task.finished());

  EXPECT_TRUE(task.request_stop());
  task.wait();

  EXPECT_TRUE(task.stop_requested());
  EXPECT_TRUE(task.finished());
  EXPECT_GT(iterations.load(), 0);
}

TEST(CancellableTask, WakesBlockingWaitOnStop) {
  std::mutex mutex;
  std::condition_variable_any cv;
  std::atomic<bool> woke_by_stop{false};

  CancellableTask task{[&](std::stop_token token) {
    std::unique_lock lock{mutex};
    // Never notified explicitly: only the stop request can end this wait.
    const bool predicate = cv.wait(lock, token, [] { return false; });
    woke_by_stop.store(!predicate && token.stop_requested());
  }};

  std::this_thread::sleep_for(10ms);
  EXPECT_FALSE(task.finished());

  task.request_stop();
  task.wait();

  EXPECT_TRUE(woke_by_stop.load());
}

TEST(CancellableTask, StopCallbackRunsOnRequest) {
  std::atomic<bool> callback_ran{false};
  CancellableTask task{[&](std::stop_token token) {
    const std::stop_callback on_stop{token, [&callback_ran] { callback_ran.store(true); }};
    while (!token.stop_requested()) {
      std::this_thread::yield();
    }
  }};

  task.request_stop();
  task.wait();

  EXPECT_TRUE(callback_ran.load());
}

TEST(CancellableTask, SecondStopRequestReturnsFalse) {
  CancellableTask task{[](std::stop_token token) {
    while (!token.stop_requested()) {
      std::this_thread::yield();
    }
  }};

  EXPECT_TRUE(task.request_stop());
  EXPECT_FALSE(task.request_stop());
  task.wait();
}

TEST(CancellableTask, DestructorStopsAndJoins) {
  std::atomic<bool> exited{false};
  {
    const CancellableTask task{[&exited](std::stop_token token) {
      while (!token.stop_requested()) {
        std::this_thread::yield();
      }
      exited.store(true);
    }};
  }
  EXPECT_TRUE(exited.load());
}

}  // namespace
