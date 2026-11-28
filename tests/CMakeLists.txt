find_package(GTest CONFIG REQUIRED)
find_package(libraw CONFIG REQUIRED)
include(GoogleTest)

add_executable(
  rawdev_tests
  core_module_test.cpp
  mdspan_view_test.cpp
  image_test.cpp
  matrix_test.cpp
  cancellable_task_test.cpp
  tiff_scan_test.cpp
  raw_loader_test.cpp)

# RAW samples from scripts/fetch_test_data.cmake; RAWDEV_TEST_DATA_DIR in the
# environment overrides this location at run time.
target_compile_definitions(rawdev_tests PRIVATE RAWDEV_DEFAULT_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/testdata/raw")
target_include_directories(rawdev_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# LibRaw is linked here as well: the loader tests compare RawDev's results
# with what LibRaw reports for the same file.
target_link_libraries(
  rawdev_tests
  PRIVATE rawdev::core
          rawdev::engine
          rawdev::io
          rawdev::options
          libraw::raw_r
          GTest::gtest
          GTest::gtest_main)

gtest_discover_tests(rawdev_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 120)
