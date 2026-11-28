# Command line batch development (inputs, presets/sidecars, parallel export).
add_library(rawdev_batch STATIC)
add_library(rawdev::batch ALIAS rawdev_batch)
target_sources(
  rawdev_batch
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/batch/batch.hpp
  PRIVATE batch.cpp)
target_compile_features(rawdev_batch PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_batch
  PUBLIC rawdev::io rawdev::pipeline
  PRIVATE rawdev::engine rawdev::settings rawdev::options)
