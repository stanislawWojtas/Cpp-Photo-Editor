add_library(rawdev_engine STATIC)
add_library(rawdev::engine ALIAS rawdev_engine)

target_sources(
  rawdev_engine
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/engine/cancellable_task.hpp
  PRIVATE cancellable_task.cpp)

find_package(Threads REQUIRED)

target_compile_features(rawdev_engine PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_engine
  PUBLIC Threads::Threads
  PRIVATE rawdev::options)
