find_package(benchmark CONFIG REQUIRED)

add_executable(rawdev_bench engine_bench.cpp)
target_link_libraries(rawdev_bench PRIVATE rawdev::engine rawdev::pipeline rawdev::io rawdev::core rawdev::options
                                            benchmark::benchmark)
