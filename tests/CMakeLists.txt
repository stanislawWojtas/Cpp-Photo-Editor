find_package(GTest CONFIG REQUIRED)
find_package(libraw CONFIG REQUIRED)
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(TIFF REQUIRED)
include(GoogleTest)

add_executable(
  rawdev_tests
  core_module_test.cpp
  mdspan_view_test.cpp
  image_test.cpp
  matrix_test.cpp
  cancellable_task_test.cpp
  tiff_scan_test.cpp
  raw_loader_test.cpp
  pipeline_test.cpp
  export_test.cpp
  cli_test.cpp
  develop_reference_test.cpp
  engine_test.cpp
  ui_test.cpp
  tone_filters_test.cpp
  highlight_sample_test.cpp
  settings_batch_test.cpp
  geometry_test.cpp)

# RAW samples from scripts/fetch_test_data.cmake; RAWDEV_TEST_DATA_DIR in the
# environment overrides this location at run time.
target_compile_definitions(rawdev_tests PRIVATE RAWDEV_DEFAULT_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/testdata/raw")
target_include_directories(rawdev_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# LibRaw and the image libraries are linked here as well: the tests compare
# RawDev's results with LibRaw (metadata, dcraw_process) and decode exported
# files with libjpeg, libpng and libtiff.
target_link_libraries(
  rawdev_tests
  PRIVATE rawdev::core
          rawdev::engine
          rawdev::io
          rawdev::pipeline
          rawdev::cli
          rawdev::ui
          rawdev::batch
          rawdev::settings
          rawdev::options
          libraw::raw_r
          JPEG::JPEG
          PNG::PNG
          TIFF::TIFF
          GTest::gtest
          GTest::gtest_main)

gtest_discover_tests(rawdev_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 600)
