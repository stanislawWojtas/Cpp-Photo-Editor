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

// ---------------------------------------------------------------------------
// Crop tool (coordinates are fractions of the uncropped image, as CropRect)
// ---------------------------------------------------------------------------

/// What the mouse grabs in the crop tool.
enum class CropHandle : std::uint8_t {
  None,
  Move,
  Left,
  Right,
  Top,
  Bottom,
  TopLeft,
  TopRight,
  BottomLeft,
  BottomRight
};

/// Smallest crop side, as a fraction of the image side.
inline constexpr double min_crop_side = 0.02;

/// The handle at point (x, y): a corner or an edge within the tolerances
/// (fractions of the image width and height), else Move inside the crop,
/// else None. Corners win over edges.
[[nodiscard]] CropHandle crop_handle_at(const pipeline::CropRect& crop, double x, double y, double tolerance_x,
                                        double tolerance_y) noexcept;

/// The crop after dragging `handle` of `start` by (dx, dy). It stays inside
/// the image and at least min_crop_side wide and tall. With aspect > 0 the
/// crop keeps that width / height ratio in pixels; image_aspect is the
/// image's width / height in pixels (the fractions are not square).
[[nodiscard]] pipeline::CropRect drag_crop(const pipeline::CropRect& start, CropHandle handle, double dx, double dy,
                                           double aspect, double image_aspect) noexcept;

/// The largest crop with the pixel ratio `aspect` inside `crop`, centred on it.
[[nodiscard]] pipeline::CropRect fit_crop_aspect(const pipeline::CropRect& crop, double aspect,
                                                 double image_aspect) noexcept;

/// The same part of the photo after it was turned by quarter_turns x 90
/// degrees clockwise (negative: anticlockwise).
[[nodiscard]] pipeline::CropRect turn_crop(const pipeline::CropRect& crop, int quarter_turns) noexcept;

// ---------------------------------------------------------------------------
// Preview zoom and pan
// ---------------------------------------------------------------------------

/// How the preview shows the image: zoom 1 fits the whole image in the area;
/// the centre is the point of the image (fractions) in the middle of the area.
struct PreviewView {
  double zoom = 1.0;
  double center_x = 0.5;
  double center_y = 0.5;
  friend bool operator==(const PreviewView&, const PreviewView&) = default;
};

/// Size of the shown image (any unit, only its aspect matters) and of the
/// screen area in pixels.
struct ViewArea {
  double image_width = 1.0;
  double image_height = 1.0;
  double area_width = 1.0;
  double area_height = 1.0;
};

/// A rectangle in pixels, relative to the area's top-left corner.
struct ScreenRect {
  double x = 0.0;
  double y = 0.0;
  double width = 0.0;
  double height = 0.0;
};

/// Where the image is drawn for this view.
[[nodiscard]] ScreenRect image_rect(const PreviewView& view, const ViewArea& area) noexcept;

/// Zoom kept in [1, max_zoom]; the centre kept so the image covers the area
/// along every side where it is larger than the area (no empty margin
/// opens while zoomed), and centred along the others.
[[nodiscard]] PreviewView clamp_view(PreviewView view, const ViewArea& area, double max_zoom) noexcept;

/// Zooms by `factor` keeping the image point under (anchor_x, anchor_y)
/// (area pixels, e.g. the mouse) where it is.
[[nodiscard]] PreviewView zoom_view(const PreviewView& view, const ViewArea& area, double factor, double anchor_x,
                                    double anchor_y, double max_zoom) noexcept;

/// Moves the image by (dx, dy) screen pixels, as when it is dragged.
[[nodiscard]] PreviewView pan_view(const PreviewView& view, const ViewArea& area, double dx, double dy,
                                   double max_zoom) noexcept;

/// The zoom at which one pixel of the full photo (photo_width pixels wide,
/// same aspect as the image) takes one screen pixel: "100 %". At least 1.
[[nodiscard]] double actual_pixels_zoom(const ViewArea& area, double photo_width) noexcept;

/// Small image for the live preview: the mosaic is binned into one RGB pixel
/// per 2x2 Bayer tile or per 3x3 block of the X-Trans tile (each holds every
/// colour, so no demosaicing is needed), then box-averaged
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
