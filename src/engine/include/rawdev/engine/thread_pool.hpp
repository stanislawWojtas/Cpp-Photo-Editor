#pragma once

// Fixed set of worker threads that run "task i for i in [0, count)" with
// dynamic scheduling: every thread takes the next index from a shared atomic
// counter when it is done with the previous one. On a hybrid CPU (fast P
// cores and slower E cores, e.g. i7-1260P) fast threads simply take more
// tiles instead of waiting for a static share.
//
// A plain, deliberately light header: it is included in the global module
// fragment of rawdev.engine, and GCC 14 writes an unreadable module file
// when that fragment includes <memory>, <functional>, <thread> or other
// headers that pull in <format> (docs/OGRANICZENIA.md #15). The task is
// therefore passed as a function pointer + context, wrapped by a template.

#include <cstddef>
#include <stop_token>
#include <type_traits>

namespace rawdev::engine {

class ThreadPool {
 public:
  /// Number of hardware threads (at least 1).
  [[nodiscard]] static std::size_t hardware_threads() noexcept;

  /// threads = total number of threads working on a parallel_for, including
  /// the calling thread; clamped to at least 1.
  explicit ThreadPool(std::size_t threads = hardware_threads());
  ~ThreadPool();

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  ThreadPool(ThreadPool&&) = delete;
  ThreadPool& operator=(ThreadPool&&) = delete;

  [[nodiscard]] std::size_t thread_count() const noexcept;

  /// Changes the number of threads (joins and restarts the workers). Must not
  /// be called while a parallel_for is running.
  void set_thread_count(std::size_t threads);

  /// Runs task(i) for every i in [0, count) on the workers and the calling
  /// thread. Between tasks every thread checks `stop`; once a stop is
  /// requested no new task starts and the call returns false. If a task
  /// throws, no new task starts and the first exception is rethrown here
  /// after every running task has finished. Returns true when all tasks ran.
  /// Calls from several threads are serialised.
  template <typename Task>
    requires std::is_invocable_v<Task&, std::size_t>
  bool parallel_for(std::size_t count, Task&& task, std::stop_token stop = {}) {
    void* context = const_cast<void*>(static_cast<const void*>(&task));
    return run(
        count, [](void* c, std::size_t index) { (*static_cast<std::remove_reference_t<Task>*>(c))(index); }, context,
        static_cast<std::stop_token&&>(stop));
  }

 private:
  using TaskFunction = void (*)(void* context, std::size_t index);
  bool run(std::size_t count, TaskFunction task, void* context, std::stop_token stop);

  struct Impl;
  Impl* impl_;  // owned; a raw pointer keeps <memory> out of this header
};

}  // namespace rawdev::engine
