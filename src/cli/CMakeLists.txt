add_library(rawdev_cli STATIC)
add_library(rawdev::cli ALIAS rawdev_cli)

target_sources(
  rawdev_cli
  PUBLIC FILE_SET CXX_MODULES FILES cli.cppm
  PRIVATE cli.cpp)

find_package(boost_program_options CONFIG REQUIRED)

target_compile_features(rawdev_cli PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_cli
  PUBLIC rawdev::io rawdev::pipeline
  PRIVATE Boost::program_options rawdev::options)
