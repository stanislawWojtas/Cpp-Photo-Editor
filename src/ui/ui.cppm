// Module rawdev.ui: the GUI logic that does not need ImGui or OpenGL, so it
// can be unit tested: slider values -> develop settings, the downscaled
// preview frame and the RGB histogram. The window itself is in app.cpp.
//
// Only declarations here, definitions in ui.cpp (GCC 14, docs/OGRANICZENIA.md
// #12 and #15).

module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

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
  /// Rebuild clipped highlights and roll them off (stage 6).
  bool highlight_recovery = true;
  /// Tone curve: -100 (darker) .. +100 (brighter) for shadows and highlights.
  float shadows = 0.0F;
  float highlights = 0.0F;
  /// -100 (grey) .. +100 (double saturation).
  float saturation = 0.0F;
  /// Noise reduction 0 .. 100.
  float denoise = 0.0F;
  /// Sharpening amount 0 .. 100 and radius in pixels.
  float sharpen = 0.0F;
  float sharpen_radius = 1.0F;

  // Geometry of this photo (not part of a preset or pasted settings).
  /// Clockwise 90-degree turns, 0 .. 3.
  int quarter_turns = 0;
  /// Straightening in degrees, -45 .. 45, positive = clockwise.
  float straighten = 0.0F;
  /// Crop of the turned and straightened image, fractions.
  pipeline::CropRect crop{};

  friend bool operator==(const SliderState&, const SliderState&) = default;
};

/// The look of `look` (every slider and checkbox) with the geometry of
/// `photo`: what a preset or pasted settings do to the open photo.
[[nodiscard]] SliderState with_look(const SliderState& photo, const SliderState& look);

/// Slider ranges, shared by the GUI and the mapping.
inline constexpr float exposure_min = -5.0F;
inline constexpr float exposure_max = 5.0F;
inline constexpr float temperature_min = 2000.0F;
inline constexpr float temperature_max = 12000.0F;
inline constexpr float tint_limit = 100.0F;
inline constexpr float contrast_limit = 100.0F;
inline constexpr float tone_limit = 100.0F;
inline constexpr float sharpen_radius_min = 0.5F;
inline constexpr float sharpen_radius_max = 3.0F;
inline constexpr float straighten_limit = 45.0F;

/// Slider values -> pipeline settings. Out-of-range values are clamped.
/// Contrast maps to the exponent 2^(contrast / 100): -100 -> 0.5, 0 -> 1, +100 -> 2.
/// Shadows/highlights /100 -> -1 .. 1, saturation -> 1 + s/100 (0 .. 2),
/// denoise /100 -> 0 .. 1, sharpen /50 -> amount 0 .. 2.
[[nodiscard]] pipeline::DevelopSettings to_settings(const SliderState& sliders);

/// Settings -> slider values (inverse of to_settings, used when settings are
/// loaded from a sidecar or preset). Manual RGB white balance has no slider
/// and becomes "as shot".
[[nodiscard]] SliderState from_settings(const pipeline::DevelopSettings& settings);

// ---------------------------------------------------------------------------
// Undo / redo
// ---------------------------------------------------------------------------

/// Slider groups that change together; one Edit records one group.
struct ExposureGroup {
  float exposure_ev = 0.0F;
  friend bool operator==(const ExposureGroup&, const ExposureGroup&) = default;
};
struct WhiteBalanceGroup {
  bool camera_white_balance = true;
  float temperature_k = 5500.0F;
  float tint = 0.0F;
  friend bool operator==(const WhiteBalanceGroup&, const WhiteBalanceGroup&) = default;
};
struct ToneGroup {
  float contrast = 0.0F;
  bool highlight_recovery = true;
  float shadows = 0.0F;
  float highlights = 0.0F;
  float saturation = 0.0F;
  friend bool operator==(const ToneGroup&, const ToneGroup&) = default;
};
struct DetailGroup {
  float denoise = 0.0F;
  float sharpen = 0.0F;
  float sharpen_radius = 1.0F;
  friend bool operator==(const DetailGroup&, const DetailGroup&) = default;
};
struct GeometryGroup {
  int quarter_turns = 0;
  float straighten = 0.0F;
  pipeline::CropRect crop{};
  friend bool operator==(const GeometryGroup&, const GeometryGroup&) = default;
};

template <typename Group>
struct Change {
  Group before;
  Group after;
};

/// One recorded change of one parameter group.
using Edit = std::variant<Change<ExposureGroup>, Change<WhiteBalanceGroup>, Change<ToneGroup>, Change<DetailGroup>,
                          Change<GeometryGroup>>;

/// Undo/redo history. A step is the list of groups that changed between two
/// committed slider states (normally one group: the slider just released).
class History {
 public:
  /// Records the change from before to after (nothing if they are equal) and
  /// drops the redo branch.
  void record(const SliderState& before, const SliderState& after);
  /// Restores the state before the last step; false if there is none.
  bool undo(SliderState& state);
  /// Re-applies the last undone step; false if there is none.
  bool redo(SliderState& state);
  [[nodiscard]] bool can_undo() const noexcept { return !undo_.empty(); }
  [[nodiscard]] bool can_redo() const noexcept { return !redo_.empty(); }
  void clear() noexcept;

 private:
  std::vector<std::vector<Edit>> undo_;
  std::vector<std::vector<Edit>> redo_;
};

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

/// 8-bit RGBA pixels of a gamma-encoded image in [0, 1], for the preview
/// texture. With show_clipping, a pixel with any channel at 255 turns red
/// (highlight detail lost) and a pixel with all channels at 0 turns blue
/// (shadow detail lost). One dark channel alone is not marked: saturated
/// colours have it all the time.
[[nodiscard]] std::vector<std::uint8_t> to_rgba8(const pipeline::RgbImage& image, bool show_clipping);

}  // namespace rawdev::ui
