cmake_minimum_required(VERSION 3.28)

project(
  RawDev
  VERSION 0.1.0
  DESCRIPTION "RAW photo developer written in modern C++"
  LANGUAGES CXX)

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not allowed. Use a preset, e.g. `cmake --preset windows-msvc-debug`.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RAWDEV_BUILD_TESTS "Build the GoogleTest suite" ON)
option(RAWDEV_BUILD_BENCHMARKS "Build the Google Benchmark suite" ON)
option(RAWDEV_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(RAWDEV_ENABLE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer (GCC/Clang)" OFF)
option(RAWDEV_ENABLE_AVX2 "Enable AVX2 code generation on x86-64" ON)
option(RAWDEV_FORCE_KOKKOS_MDSPAN "Use kokkos/mdspan even if the standard library provides std::mdspan" OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(MdspanBackend)

add_subdirectory(src)

if(RAWDEV_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(RAWDEV_BUILD_BENCHMARKS)
  add_subdirectory(bench)
endif()
