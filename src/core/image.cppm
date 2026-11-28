// Module partition rawdev.core:image.
//
// Image<T, Channels> is the owning pixel buffer used by every stage of the
// pipeline. Pixels are stored planar (structure of arrays): all values of
// channel 0, then all values of channel 1, and so on. Each plane is a
// row-major height x width block, exposed as a 2D mdspan view without copying.

module;

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "rawdev/core/mdspan.hpp"

export module rawdev.core:image;

export namespace rawdev::core {

/// Types allowed as a single pixel component: 16-bit unsigned for raw sensor
/// data and float as the working type of the pipeline.
template <typename T>
concept PixelComponent = std::same_as<T, std::uint16_t> || std::same_as<T, float>;

/// Reasons why an image buffer cannot be created.
enum class ImageError : std::uint8_t {
  /// width * height * channels does not fit in std::size_t (or in the allocator).
  SizeOverflow,
};

[[nodiscard]] constexpr std::string_view to_string(ImageError error) noexcept {
  switch (error) {
    case ImageError::SizeOverflow:
      return "image dimensions overflow the addressable size";
  }
  return "unknown image error";
}

/// Number of elements of a width x height x channels buffer, or an error if
/// the product does not fit in std::size_t. Sizes often come straight from RAW
/// file headers, so the multiplication must never wrap around silently.
[[nodiscard]] constexpr std::expected<std::size_t, ImageError> checked_element_count(std::size_t width,
                                                                                     std::size_t height,
                                                                                     std::size_t channels) noexcept {
  constexpr std::size_t max = std::numeric_limits<std::size_t>::max();
  if (width != 0 && height > max / width) {
    return std::unexpected<ImageError>(ImageError::SizeOverflow);
  }
  const std::size_t plane = width * height;
  if (channels != 0 && plane > max / channels) {
    return std::unexpected<ImageError>(ImageError::SizeOverflow);
  }
  // in_place: MSVC 14.44 fails on the converting constructor of std::expected
  // when the specialisation is used from another module (see OGRANICZENIA.md).
  return std::expected<std::size_t, ImageError>{std::in_place, plane * channels};
}

/// Owning planar image with Channels planes of T.
///
/// Index order of the plane views is (row, column): plane(c)[y, x].
template <PixelComponent T, std::size_t Channels>
  requires(Channels >= 1 && Channels <= 4)
class Image {
 public:
  using value_type = T;
  using PlaneView = rawdev::md::mdspan<T, rawdev::md::dextents<std::size_t, 2>>;
  using ConstPlaneView = rawdev::md::mdspan<const T, rawdev::md::dextents<std::size_t, 2>>;

  static constexpr std::size_t channels = Channels;

  /// Empty 0 x 0 image.
  Image() = default;

  /// Allocates a width x height image with every component set to fill.
  /// Throws std::length_error if the size overflows; prefer create() for
  /// sizes that come from untrusted input.
  Image(std::size_t width, std::size_t height, T fill = T{})
      : width_{width}, height_{height}, pixels_(element_count_or_throw(width, height), fill) {}

  /// Non-throwing factory for sizes read from files.
  [[nodiscard]] static std::expected<Image, ImageError> create(std::size_t width, std::size_t height, T fill = T{}) {
    const auto count = checked_element_count(width, height, Channels);
    if (!count || *count > max_elements()) {
      // Explicit <ImageError>: GCC 14 fails CTAD of std::unexpected when this
      // template is instantiated in a TU that imports the module.
      return std::unexpected<ImageError>(ImageError::SizeOverflow);
    }
    return std::expected<Image, ImageError>{std::in_place, width, height, fill};
  }

  [[nodiscard]] std::size_t width() const noexcept { return width_; }
  [[nodiscard]] std::size_t height() const noexcept { return height_; }
  [[nodiscard]] bool empty() const noexcept { return pixels_.empty(); }

  /// Number of values in one plane (width * height).
  [[nodiscard]] std::size_t plane_size() const noexcept { return width_ * height_; }

  /// Contiguous values of plane c. Throws std::out_of_range for c >= Channels.
  [[nodiscard]] std::span<T> plane_data(std::size_t c) {
    check_channel(c);
    return std::span<T>{pixels_}.subspan(c * plane_size(), plane_size());
  }
  [[nodiscard]] std::span<const T> plane_data(std::size_t c) const {
    check_channel(c);
    return std::span<const T>{pixels_}.subspan(c * plane_size(), plane_size());
  }

  /// 2D view on plane c; shares the storage of the image (no copy).
  [[nodiscard]] PlaneView plane(std::size_t c) { return PlaneView{plane_data(c).data(), height_, width_}; }
  [[nodiscard]] ConstPlaneView plane(std::size_t c) const {
    return ConstPlaneView{plane_data(c).data(), height_, width_};
  }

  /// All planes back to back.
  [[nodiscard]] std::span<T> data() noexcept { return pixels_; }
  [[nodiscard]] std::span<const T> data() const noexcept { return pixels_; }

 private:
  [[nodiscard]] static std::size_t max_elements() noexcept { return std::vector<T>{}.max_size(); }

  [[nodiscard]] static std::size_t element_count_or_throw(std::size_t width, std::size_t height) {
    const auto count = checked_element_count(width, height, Channels);
    if (!count || *count > max_elements()) {
      throw std::length_error("Image: width * height * channels overflows");
    }
    return *count;
  }

  static void check_channel(std::size_t c) {
    if (c >= Channels) {
      throw std::out_of_range("Image: channel index out of range");
    }
  }

  std::size_t width_ = 0;
  std::size_t height_ = 0;
  std::vector<T> pixels_;
};

}  // namespace rawdev::core
