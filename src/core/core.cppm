// Primary module interface of rawdev.core.
//
// Stage 1 prototype: proves that C++20 modules build on every supported
// toolchain and that a 2D mdspan view can be exported through a module.
// Image<T, N> and the real buffer types arrive in stage 2.

module;

#include <cstddef>
#include <span>
#include <string_view>

#include "rawdev/core/mdspan.hpp"

export module rawdev.core;

export namespace rawdev::core {

/// Semantic version of the RawDev core library.
[[nodiscard]] constexpr std::string_view version() noexcept {
  return "0.1.0";
}

/// Name of the mdspan implementation selected at build time ("std" or "kokkos").
[[nodiscard]] constexpr std::string_view mdspan_backend() noexcept {
  return rawdev::md::uses_std_mdspan ? "std" : "kokkos";
}

/// Non-owning, row-major 2D view on a single float image plane.
/// Index order is (row, column), i.e. view[y, x] (C++23 multidimensional subscript).
using ImageView = rawdev::md::mdspan<float, rawdev::md::dextents<std::size_t, 2>>;

/// Read-only variant of ImageView.
using ConstImageView = rawdev::md::mdspan<const float, rawdev::md::dextents<std::size_t, 2>>;

/// Wraps a contiguous buffer of height * width floats as a 2D view.
/// Precondition: buffer.size() == height * width.
[[nodiscard]] ImageView make_view(std::span<float> buffer, std::size_t height, std::size_t width);

/// Writes value * (row + column) into every element; handy for tests.
void fill_gradient(ImageView view, float value) noexcept;

/// Sum of all elements of the view.
[[nodiscard]] double sum(ConstImageView view) noexcept;

}  // namespace rawdev::core
