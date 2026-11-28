# x64-linux with LibRaw built as a shared library.
#
# LibRaw is licensed under LGPL-2.1 / CDDL-1.0; linking it dynamically keeps
# the MIT-licensed RawDev free of copyleft obligations for its own code.
# Every other dependency stays static, as in the stock x64-linux triplet.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)

if(PORT STREQUAL "libraw")
  set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
