# Project-wide compiler settings, exposed as the interface target rawdev::options.
# Every first-party target links it; third-party code is not affected.

add_library(rawdev_options INTERFACE)
add_library(rawdev::options ALIAS rawdev_options)

if(MSVC)
  target_compile_options(
    rawdev_options
    INTERFACE /W4
              /permissive-
              /utf-8
              /Zc:__cplusplus
              /Zc:preprocessor
              /external:anglebrackets
              /external:W0)
  if(RAWDEV_WARNINGS_AS_ERRORS)
    target_compile_options(rawdev_options INTERFACE /WX)
  endif()
else()
  target_compile_options(
    rawdev_options
    INTERFACE -Wall
              -Wextra
              -Wpedantic
              -Wshadow
              -Wconversion
              -Wsign-conversion
              -Wnon-virtual-dtor
              -Wold-style-cast)
  if(RAWDEV_WARNINGS_AS_ERRORS)
    target_compile_options(rawdev_options INTERFACE -Werror)
  endif()
endif()

# The sRGB gamma table and colour matrices are computed at compile time;
# raise the constant-evaluation budget above the compilers' defaults.
if(MSVC)
  target_compile_options(rawdev_options INTERFACE /constexpr:steps10000000)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(rawdev_options INTERFACE -fconstexpr-steps=10000000)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # Importing several RAWDev modules exhausts GCC 14's source-location space
  # ("unable to represent further imported source locations", then an
  # internal compiler error); larger location maps avoid it.
  target_compile_options(rawdev_options INTERFACE -flarge-source-files)
endif()

# AVX2 only makes sense on x86-64; Apple Silicon and other ARM targets skip it.
set(RAWDEV_IS_X86_64 OFF)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|x64)$")
  set(RAWDEV_IS_X86_64 ON)
endif()

if(RAWDEV_ENABLE_AVX2 AND RAWDEV_IS_X86_64)
  if(MSVC)
    target_compile_options(rawdev_options INTERFACE /arch:AVX2)
  else()
    target_compile_options(rawdev_options INTERFACE -mavx2 -mfma)
  endif()
  message(STATUS "RawDev: AVX2 enabled")
else()
  message(STATUS "RawDev: AVX2 disabled (processor: ${CMAKE_SYSTEM_PROCESSOR})")
endif()

if(RAWDEV_ENABLE_SANITIZERS)
  if(MSVC)
    message(FATAL_ERROR "RAWDEV_ENABLE_SANITIZERS is supported with GCC/Clang only")
  endif()
  set(_rawdev_sanitizer_flags -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  target_compile_options(rawdev_options INTERFACE ${_rawdev_sanitizer_flags})
  target_link_options(rawdev_options INTERFACE ${_rawdev_sanitizer_flags})
  message(STATUS "RawDev: ASan + UBSan enabled")
endif()
