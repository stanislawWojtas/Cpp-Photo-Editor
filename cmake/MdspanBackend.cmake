# Chooses the mdspan implementation used behind rawdev::core::ImageView.
#
# Preferred: std::mdspan from the standard library (C++23).
# Fallback ("plan B"): kokkos/mdspan from vcpkg, the reference implementation
# of P0009, used where the standard library does not ship <mdspan> yet
# (for example libstdc++ before GCC 15).
#
# Result: the interface target rawdev::mdspan and the variable
# RAWDEV_MDSPAN_BACKEND ("std" or "kokkos").

include(CheckCXXSourceCompiles)

# try_compile honours CMAKE_CXX_STANDARD (policy CMP0067), so the check runs in C++23 mode.
set(CMAKE_REQUIRED_QUIET ON)

check_cxx_source_compiles(
  [=[
  #include <version>
  #if !defined(__cpp_lib_mdspan) || __cpp_lib_mdspan < 202207L
  #error "std::mdspan is not available"
  #endif
  #include <mdspan>
  int main() {
    float data[6] = {};
    std::mdspan<float, std::dextents<int, 2>> view(data, 2, 3);
    return static_cast<int>(view.extent(1)) - 3;
  }
  ]=]
  RAWDEV_HAS_STD_MDSPAN)

add_library(rawdev_mdspan INTERFACE)
add_library(rawdev::mdspan ALIAS rawdev_mdspan)

if(RAWDEV_HAS_STD_MDSPAN AND NOT RAWDEV_FORCE_KOKKOS_MDSPAN)
  set(RAWDEV_MDSPAN_BACKEND "std")
else()
  find_package(mdspan CONFIG REQUIRED)
  target_link_libraries(rawdev_mdspan INTERFACE std::mdspan)
  target_compile_definitions(rawdev_mdspan INTERFACE RAWDEV_USE_KOKKOS_MDSPAN=1)
  set(RAWDEV_MDSPAN_BACKEND "kokkos")
endif()

message(STATUS "RawDev: mdspan backend = ${RAWDEV_MDSPAN_BACKEND}")
