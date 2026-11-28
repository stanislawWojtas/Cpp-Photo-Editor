add_library(rawdev_engine STATIC)
add_library(rawdev::engine ALIAS rawdev_engine)

target_sources(
  rawdev_engine
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/engine/cancellable_task.hpp include/rawdev/engine/engine.hpp
        include/rawdev/engine/thread_pool.hpp
        include/rawdev/engine/clock.hpp include/rawdev/engine/invalidation_signal.hpp
  PRIVATE cancellable_task.cpp thread_pool.cpp clock.cpp invalidation_signal.cpp engine.cpp)

find_package(Threads REQUIRED)
# Boost.Signals2 is header-only; it is used in invalidation_signal.cpp only.
find_package(boost_signals2 CONFIG REQUIRED)

target_compile_features(rawdev_engine PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_engine
  PUBLIC Threads::Threads rawdev::core rawdev::io rawdev::pipeline
  PRIVATE Boost::signals2 rawdev::options)
