// ThreadPool implementation.
//
// One Job object per parallel_for, shared with the workers through a
// shared_ptr. A worker that wakes up late still holds the job it was woken
// for, finds its counter exhausted and goes back to sleep: it can never run
// the task of a parallel_for that has already returned.

#include "rawdev/engine/thread_pool.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace rawdev::engine {

namespace {

using TaskFunction = void (*)(void* context, std::size_t index);

struct Job {
  TaskFunction task = nullptr;
  void* context = nullptr;
  std::size_t count = 0;
  std::stop_token stop;
  std::atomic<std::size_t> next{0};
  std::mutex error_mutex;
  std::exception_ptr error;

  /// Takes tasks until none is left, a stop is requested or a task failed.
  void run() {
    for (;;) {
      if (stop.stop_requested()) {
        next.store(count, std::memory_order_relaxed);  // no thread starts a new task
        return;
      }
      const std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
      if (index >= count) {
        return;
      }
      try {
        task(context, index);
      } catch (...) {
        const std::scoped_lock lock{error_mutex};
        if (!error) {
          error = std::current_exception();
        }
        next.store(count, std::memory_order_relaxed);
        return;
      }
    }
  }
};

}  // namespace

struct ThreadPool::Impl {
  std::mutex mutex;
  std::condition_variable work_ready;
  std::condition_variable work_done;
  std::shared_ptr<Job> job;      // guarded by mutex
  std::uint64_t generation = 0;  // guarded by mutex; bumped for every job
  std::size_t active = 0;        // workers inside Job::run, guarded by mutex
  bool shutting_down = false;    // guarded by mutex
  std::mutex call_mutex;         // serialises parallel_for calls
  std::vector<std::jthread> workers;

  void worker_loop() {
    std::uint64_t seen = 0;
    for (;;) {
      std::shared_ptr<Job> current;
      {
        std::unique_lock lock{mutex};
        // A worker that starts late may see a bumped generation after the job has
        // already finished and been reset: it only wakes for a live job.
        work_ready.wait(lock, [&] { return shutting_down || (job != nullptr && generation != seen); });
        if (shutting_down) {
          return;
        }
        seen = generation;
        current = job;
        ++active;
      }
      current->run();
      {
        const std::scoped_lock lock{mutex};
        --active;
      }
      work_done.notify_all();
    }
  }

  void start(std::size_t threads) {
    shutting_down = false;
    workers.reserve(threads - 1);
    for (std::size_t i = 1; i < threads; ++i) {
      workers.emplace_back([this] { worker_loop(); });
    }
  }

  void stop_workers() {
    {
      const std::scoped_lock lock{mutex};
      shutting_down = true;
    }
    work_ready.notify_all();
    workers.clear();  // joins
  }
};

std::size_t ThreadPool::hardware_threads() noexcept {
  return std::max<std::size_t>(1, std::thread::hardware_concurrency());
}

ThreadPool::ThreadPool(std::size_t threads) : impl_{new Impl{}} {
  impl_->start(std::max<std::size_t>(1, threads));
}

ThreadPool::~ThreadPool() {
  impl_->stop_workers();
  delete impl_;
}

std::size_t ThreadPool::thread_count() const noexcept {
  return impl_->workers.size() + 1;
}

void ThreadPool::set_thread_count(std::size_t threads) {
  const std::scoped_lock call{impl_->call_mutex};
  impl_->stop_workers();
  impl_->start(std::max<std::size_t>(1, threads));
}

bool ThreadPool::run(std::size_t count, TaskFunction task, void* context, std::stop_token stop) {
  if (count == 0) {
    return !stop.stop_requested();
  }
  const std::scoped_lock call{impl_->call_mutex};

  auto job = std::make_shared<Job>();
  job->task = task;
  job->context = context;
  job->count = count;
  job->stop = std::move(stop);
  {
    const std::scoped_lock lock{impl_->mutex};
    impl_->job = job;
    ++impl_->generation;
  }
  impl_->work_ready.notify_all();

  job->run();  // the calling thread works too

  // Nothing new can start now (the counter is exhausted); wait for the
  // workers that are still finishing a task of this job.
  job->next.store(count, std::memory_order_relaxed);
  {
    std::unique_lock lock{impl_->mutex};
    impl_->work_done.wait(lock, [&] { return impl_->active == 0; });
    impl_->job.reset();
  }

  if (job->error) {
    std::rethrow_exception(job->error);
  }
  return !job->stop.stop_requested();
}

}  // namespace rawdev::engine
