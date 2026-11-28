# arm64-osx with LibRaw built as a shared library (see x64-linux-rawdev.cmake).
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)

if(PORT STREQUAL "libraw")
  set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
