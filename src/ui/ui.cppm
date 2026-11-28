// Module rawdev.ui: the GUI logic that does not need ImGui or OpenGL, so it
// can be unit tested: slider values -> develop settings, the downscaled
// preview frame and the RGB histogram. The window itself is in app.cpp.
//
// Only declarations here, definitions in ui.cpp (GCC 14, docs/OGRANICZENIA.md
// #12 and #15).

module;

#include <array>
#include <cstddef>

export module rawdev.ui;

import rawdev.io;
import rawdev.pipeline;

export namespace rawdev::ui {

/// Values of the GUI sliders, in the units shown to the user.
struct SliderState {
  /// Exposure correction in EV.
  float exposure_ev = 0.0F;
  /// Use the camera's white balance; otherwise temperature and tint.
  bool camera_white_balance = true;
  float temperature_k = 5500.0F;
  /// -100 (green) .. +100 (magenta).
  float tint = 0.0F;
  /// -100 (flat) .. +100 (punchy).
  float contrast = 0.0F;

  friend bool operator==(const SliderState&, const SliderState&) = default;
};

/// Slider ranges, shared by the GUI and the mapping.
inline constexpr float exposure_min = -5.0F;
inline constexpr float exposure_max = 5.0F;
inline constexpr float temperature_min = 2000.0F;
inline constexpr float temperature_max = 12000.0F;
inline constexpr float tint_limit = 100.0F;
inline constexpr float contrast_limit = 100.0F;

/// Slider values -> pipeline settings. Out-of-range values are clamped.
/// Contrast maps to the exponent 2^(contrast / 100): -100 -> 0.5, 0 -> 1, +100 -> 2.
[[nodiscard]] pipeline::DevelopSettings to_settings(const SliderState& sliders);

/// Small image for the live preview: the Bayer mosaic is binned 2x2 into
/// one RGB pixel per CFA tile (no demosaicing needed), then box-averaged
/// until the longer side is at most max_side. Linear RGB data (ProRAW) is
/// only box-averaged. The metadata (levels, white balance, matrix,
/// orientation) stays valid for the result.
[[nodiscard]] io::RawImage make_preview(const io::RawImage& raw, std::size_t max_side);

/// 256-bin histogram of each channel of a gamma-encoded image in [0, 1],
/// scaled so that the highest bin of all three channels is 1.
using Histogram = std::array<std::array<float, 256>, 3>;
[[nodiscard]] Histogram histogram(const pipeline::RgbImage& image);

}  // namespace rawdev::ui
