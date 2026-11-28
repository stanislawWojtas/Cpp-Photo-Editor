add_library(rawdev_pipeline STATIC)
add_library(rawdev::pipeline ALIAS rawdev_pipeline)

target_sources(
  rawdev_pipeline
  PUBLIC FILE_SET CXX_MODULES FILES pipeline.cppm color.cppm gamma.cppm
  PRIVATE stages.cpp develop.cpp tone.cpp filters.cpp geometry.cpp)

target_compile_features(rawdev_pipeline PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_pipeline
  PUBLIC rawdev::core rawdev::io
  PRIVATE rawdev::options)
