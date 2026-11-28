find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(rawdev_tests core_module_test.cpp mdspan_view_test.cpp cancellable_task_test.cpp)

target_link_libraries(
  rawdev_tests
  PRIVATE rawdev::core
          rawdev::engine
          rawdev::options
          GTest::gtest
          GTest::gtest_main)

gtest_discover_tests(rawdev_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 60)
