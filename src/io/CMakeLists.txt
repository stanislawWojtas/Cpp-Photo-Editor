add_library(rawdev_io STATIC)
add_library(rawdev::io ALIAS rawdev_io)

target_sources(
  rawdev_io
  PUBLIC FILE_SET CXX_MODULES FILES io.cppm
  PRIVATE raw_loader.cpp tiff_scan.cpp export.cpp icc.cpp)

# LibRaw is LGPL-2.1 / CDDL-1.0, so it is always linked as a shared library:
# x64-windows builds DLLs, and the overlay triplets in cmake/triplets build
# only LibRaw as a shared library on Linux and macOS. The thread-safe variant
# (raw_r) is used because the render engine decodes on worker threads.
find_package(libraw CONFIG REQUIRED)

# Export encoders.
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(TIFF REQUIRED)

target_compile_features(rawdev_io PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_io
  PUBLIC rawdev::core
  PRIVATE libraw::raw_r JPEG::JPEG PNG::PNG TIFF::TIFF rawdev::options)
