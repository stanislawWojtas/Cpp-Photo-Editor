// Module partition rawdev.core:region.
//
// A rectangular part of an image. Stages that can work on tiles process one
// Region at a time; the engine cuts the image into regions and runs them in
// parallel.

module;

#include <algorithm>
#include <cstddef>

export module rawdev.core:region;

export namespace rawdev::core {

struct Region {
  std::size_t x = 0;
  std::size_t y = 0;
  std::size_t width = 0;
  std::size_t height = 0;

  [[nodiscard]] constexpr std::size_t right() const noexcept { return x + width; }
  [[nodiscard]] constexpr std::size_t bottom() const noexcept { return y + height; }
  [[nodiscard]] constexpr std::size_t area() const noexcept { return width * height; }
  [[nodiscard]] constexpr bool empty() const noexcept { return width == 0 || height == 0; }

  /// The region grown by margin pixels on every side, clipped to an image of
  /// image_width x image_height (the halo a filter of that radius reads).
  [[nodiscard]] constexpr Region expanded(std::size_t margin, std::size_t image_width,
                                          std::size_t image_height) const noexcept {
    const std::size_t left = x > margin ? x - margin : 0;
    const std::size_t top = y > margin ? y - margin : 0;
    return Region{.x = left,
                  .y = top,
                  .width = std::min(right() + margin, image_width) - left,
                  .height = std::min(bottom() + margin, image_height) - top};
  }

  friend constexpr bool operator==(const Region&, const Region&) = default;
};

/// The whole image as one region.
[[nodiscard]] constexpr Region full_region(std::size_t width, std::size_t height) noexcept {
  return Region{.x = 0, .y = 0, .width = width, .height = height};
}

}  // namespace rawdev::core
