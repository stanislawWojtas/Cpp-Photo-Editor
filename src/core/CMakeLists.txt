add_library(rawdev_core STATIC)
add_library(rawdev::core ALIAS rawdev_core)

target_sources(
  rawdev_core
  PUBLIC FILE_SET CXX_MODULES FILES core.cppm image.cppm matrix.cppm region.cppm
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/core/mdspan.hpp
  PRIVATE core.cpp)

target_compile_features(rawdev_core PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_core
  PUBLIC rawdev::mdspan
  PRIVATE rawdev::options)
