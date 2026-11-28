#pragma once

// Single point of truth for the mdspan implementation used by RawDev.
//
// The build system defines RAWDEV_USE_KOKKOS_MDSPAN when the standard library
// does not provide std::mdspan (see cmake/MdspanBackend.cmake). In that case
// the kokkos/mdspan reference implementation is used instead (vcpkg port
// "mdspan" 0.6.x, which places it in std::experimental). The rest of the
// code only ever names rawdev::md::*, so switching back to the standard
// library is a build-system change, not a code change.

#if defined(RAWDEV_USE_KOKKOS_MDSPAN)
#include <experimental/mdspan>
#else
#include <mdspan>
#endif

namespace rawdev::md {

#if defined(RAWDEV_USE_KOKKOS_MDSPAN)
namespace impl = ::std::experimental;
inline constexpr bool uses_std_mdspan = false;
#else
namespace impl = ::std;
inline constexpr bool uses_std_mdspan = true;
#endif

using impl::dextents;
using impl::extents;
using impl::layout_left;
using impl::layout_right;
using impl::layout_stride;
using impl::mdspan;

}  // namespace rawdev::md
