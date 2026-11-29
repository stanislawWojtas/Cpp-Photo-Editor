// Implementation unit of rawdev.ui.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

module rawdev.ui;

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace rawdev::ui {

pipeline::DevelopSettings to_settings(const SliderState& sliders) {
  pipeline::DevelopSettings settings;
  settings.exposure_ev = std::clamp(sliders.exposure_ev, exposure_min, exposure_max);
  if (sliders.camera_white_balance) {
    settings.white_balance = pipeline::AsShotWhiteBalance{};
  } else {
    settings.white_balance =
        pipeline::TemperatureWhiteBalance{.kelvin = std::clamp(sliders.temperature_k, temperature_min, temperature_max),
                                          .tint = std::clamp(sliders.tint, -tint_limit, tint_limit)};
  }
  const float contrast = std::clamp(sliders.contrast, -contrast_limit, contrast_limit);
  settings.contrast = std::exp2(static_cast<double>(contrast) / 100.0);
  settings.highlight_recovery = sliders.highlight_recovery;
  settings.shadows = std::clamp(sliders.shadows, -tone_limit, tone_limit) / 100.0;
  settings.highlights = std::clamp(sliders.highlights, -tone_limit, tone_limit) / 100.0;
  settings.saturation = 1.0 + (std::clamp(sliders.saturation, -tone_limit, tone_limit) / 100.0);
  settings.denoise = std::clamp(sliders.denoise, 0.0F, 100.0F) / 100.0;
  settings.sharpen_amount = std::clamp(sliders.sharpen, 0.0F, 100.0F) / 50.0;
  settings.sharpen_radius = std::clamp(sliders.sharpen_radius, sharpen_radius_min, sharpen_radius_max);
  settings.quarter_turns = ((sliders.quarter_turns % 4) + 4) % 4;
  settings.straighten_degrees = std::clamp(sliders.straighten, -straighten_limit, straighten_limit);
  settings.crop = sliders.crop;
  return settings;
}

SliderState with_look(const SliderState& photo, const SliderState& look) {
  SliderState result = look;
  result.quarter_turns = photo.quarter_turns;
  result.straighten = photo.straighten;
  result.crop = photo.crop;
  return result;
}

SliderState from_settings(const pipeline::DevelopSettings& settings) {
  SliderState s;
  s.exposure_ev = static_cast<float>(settings.exposure_ev);
  if (const auto* t = std::get_if<pipeline::TemperatureWhiteBalance>(&settings.white_balance)) {
    s.camera_white_balance = false;
    s.temperature_k = static_cast<float>(t->kelvin);
    s.tint = static_cast<float>(t->tint);
  }
  s.contrast = static_cast<float>(std::log2(std::max(settings.contrast, 1e-6)) * 100.0);
  s.highlight_recovery = settings.highlight_recovery;
  s.shadows = static_cast<float>(settings.shadows * 100.0);
  s.highlights = static_cast<float>(settings.highlights * 100.0);
  s.saturation = static_cast<float>((settings.saturation - 1.0) * 100.0);
  s.denoise = static_cast<float>(settings.denoise * 100.0);
  s.sharpen = static_cast<float>(settings.sharpen_amount * 50.0);
  s.sharpen_radius = static_cast<float>(settings.sharpen_radius);
  s.quarter_turns = ((settings.quarter_turns % 4) + 4) % 4;
  s.straighten = static_cast<float>(settings.straighten_degrees);
  s.crop = settings.crop;
  return s;
}

// ---------------------------------------------------------------------------
// Undo / redo
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] ExposureGroup exposure_of(const SliderState& s) {
  return {.exposure_ev = s.exposure_ev};
}
[[nodiscard]] WhiteBalanceGroup white_balance_of(const SliderState& s) {
  return {.camera_white_balance = s.camera_white_balance, .temperature_k = s.temperature_k, .tint = s.tint};
}
[[nodiscard]] ToneGroup tone_of(const SliderState& s) {
  return {.contrast = s.contrast,
          .highlight_recovery = s.highlight_recovery,
          .shadows = s.shadows,
          .highlights = s.highlights,
          .saturation = s.saturation};
}
[[nodiscard]] DetailGroup detail_of(const SliderState& s) {
  return {.denoise = s.denoise, .sharpen = s.sharpen, .sharpen_radius = s.sharpen_radius};
}
[[nodiscard]] GeometryGroup geometry_of(const SliderState& s) {
  return {.quarter_turns = s.quarter_turns, .straighten = s.straighten, .crop = s.crop};
}

void apply(SliderState& s, const ExposureGroup& g) {
  s.exposure_ev = g.exposure_ev;
}
void apply(SliderState& s, const WhiteBalanceGroup& g) {
  s.camera_white_balance = g.camera_white_balance;
  s.temperature_k = g.temperature_k;
  s.tint = g.tint;
}
void apply(SliderState& s, const ToneGroup& g) {
  s.contrast = g.contrast;
  s.highlight_recovery = g.highlight_recovery;
  s.shadows = g.shadows;
  s.highlights = g.highlights;
  s.saturation = g.saturation;
}
void apply(SliderState& s, const DetailGroup& g) {
  s.denoise = g.denoise;
  s.sharpen = g.sharpen;
  s.sharpen_radius = g.sharpen_radius;
}
void apply(SliderState& s, const GeometryGroup& g) {
  s.quarter_turns = g.quarter_turns;
  s.straighten = g.straighten;
  s.crop = g.crop;
}

template <typename Group>
void add_if_changed(std::vector<Edit>& step, const Group& before, const Group& after) {
  if (!(before == after)) {
    step.emplace_back(Change<Group>{.before = before, .after = after});
  }
}

}  // namespace

void History::record(const SliderState& before, const SliderState& after) {
  std::vector<Edit> step;
  add_if_changed(step, exposure_of(before), exposure_of(after));
  add_if_changed(step, white_balance_of(before), white_balance_of(after));
  add_if_changed(step, tone_of(before), tone_of(after));
  add_if_changed(step, detail_of(before), detail_of(after));
  add_if_changed(step, geometry_of(before), geometry_of(after));
  if (step.empty()) {
    return;
  }
  undo_.push_back(std::move(step));
  redo_.clear();
}

bool History::undo(SliderState& state) {
  if (undo_.empty()) {
    return false;
  }
  for (const Edit& edit : undo_.back()) {
    std::visit([&state](const auto& change) { apply(state, change.before); }, edit);
  }
  redo_.push_back(std::move(undo_.back()));
  undo_.pop_back();
  return true;
}

bool History::redo(SliderState& state) {
  if (redo_.empty()) {
    return false;
  }
  for (const Edit& edit : redo_.back()) {
    std::visit([&state](const auto& change) { apply(state, change.after); }, edit);
  }
  undo_.push_back(std::move(redo_.back()));
  redo_.pop_back();
  return true;
}

void History::clear() noexcept {
  undo_.clear();
  redo_.clear();
}

// ---------------------------------------------------------------------------
// Crop tool
// ---------------------------------------------------------------------------

namespace {

/// The crop with left < right and top < bottom.
[[nodiscard]] pipeline::CropRect ordered(const pipeline::CropRect& c) noexcept {
  return {.left = std::min(c.left, c.right),
          .top = std::min(c.top, c.bottom),
          .right = std::max(c.left, c.right),
          .bottom = std::max(c.top, c.bottom)};
}

[[nodiscard]] bool moves_left(CropHandle h) noexcept {
  return h == CropHandle::Left || h == CropHandle::TopLeft || h == CropHandle::BottomLeft;
}
[[nodiscard]] bool moves_right(CropHandle h) noexcept {
  return h == CropHandle::Right || h == CropHandle::TopRight || h == CropHandle::BottomRight;
}
[[nodiscard]] bool moves_top(CropHandle h) noexcept {
  return h == CropHandle::Top || h == CropHandle::TopLeft || h == CropHandle::TopRight;
}
[[nodiscard]] bool moves_bottom(CropHandle h) noexcept {
  return h == CropHandle::Bottom || h == CropHandle::BottomLeft || h == CropHandle::BottomRight;
}

/// Free drag: every moved edge on its own, inside the image, min size kept.
[[nodiscard]] pipeline::CropRect drag_free(pipeline::CropRect c, CropHandle handle, double dx, double dy) noexcept {
  if (handle == CropHandle::Move) {
    const double w = c.right - c.left;
    const double h = c.bottom - c.top;
    c.left = std::clamp(c.left + dx, 0.0, 1.0 - w);
    c.top = std::clamp(c.top + dy, 0.0, 1.0 - h);
    return {.left = c.left, .top = c.top, .right = c.left + w, .bottom = c.top + h};
  }
  if (moves_left(handle)) {
    c.left = std::clamp(c.left + dx, 0.0, c.right - min_crop_side);
  }
  if (moves_right(handle)) {
    c.right = std::clamp(c.right + dx, c.left + min_crop_side, 1.0);
  }
  if (moves_top(handle)) {
    c.top = std::clamp(c.top + dy, 0.0, c.bottom - min_crop_side);
  }
  if (moves_bottom(handle)) {
    c.bottom = std::clamp(c.bottom + dy, c.top + min_crop_side, 1.0);
  }
  return c;
}

/// Width and height (fractions) with w / h = ratio, as close to (w, h) as
/// the larger change allows, within (max_w, max_h) and at least the min side.
[[nodiscard]] std::array<double, 2> fit_ratio(double w, double h, double ratio, double max_w, double max_h) noexcept {
  if (w / ratio >= h) {
    h = w / ratio;
  } else {
    w = h * ratio;
  }
  const double smallest_w = std::max(min_crop_side, min_crop_side * ratio);
  if (w < smallest_w) {
    w = smallest_w;
    h = w / ratio;
  }
  if (w > max_w) {
    w = max_w;
    h = w / ratio;
  }
  if (h > max_h) {
    h = max_h;
    w = h * ratio;
  }
  return {w, h};
}

/// Drag with a fixed ratio (width / height in fractions). A corner keeps the
/// opposite corner; an edge keeps the opposite edge and the centre across.
[[nodiscard]] pipeline::CropRect drag_ratio(const pipeline::CropRect& c, CropHandle handle, double dx, double dy,
                                            double ratio) noexcept {
  const bool corner = (moves_left(handle) || moves_right(handle)) && (moves_top(handle) || moves_bottom(handle));
  if (corner) {
    const double ax = moves_left(handle) ? c.right : c.left;  // the corner that stays
    const double ay = moves_top(handle) ? c.bottom : c.top;
    const double mx = (moves_left(handle) ? c.left : c.right) + dx;
    const double my = (moves_top(handle) ? c.top : c.bottom) + dy;
    const double sx = moves_left(handle) ? -1.0 : 1.0;
    const double sy = moves_top(handle) ? -1.0 : 1.0;
    const auto [w, h] = fit_ratio(std::max(sx * (mx - ax), 0.0), std::max(sy * (my - ay), 0.0), ratio,
                                  sx > 0 ? 1.0 - ax : ax, sy > 0 ? 1.0 - ay : ay);
    return ordered({.left = ax, .top = ay, .right = ax + (sx * w), .bottom = ay + (sy * h)});
  }
  if (moves_left(handle) || moves_right(handle)) {
    const double anchor = moves_left(handle) ? c.right : c.left;
    const double sx = moves_left(handle) ? -1.0 : 1.0;
    const double cy = (c.top + c.bottom) / 2.0;
    const double edge = (moves_left(handle) ? c.left : c.right) + dx;
    const auto [w, h] = fit_ratio(std::max(sx * (edge - anchor), 0.0), 0.0, ratio, sx > 0 ? 1.0 - anchor : anchor,
                                  2.0 * std::min(cy, 1.0 - cy));
    return ordered({.left = anchor, .top = cy - (h / 2.0), .right = anchor + (sx * w), .bottom = cy + (h / 2.0)});
  }
  const double anchor = moves_top(handle) ? c.bottom : c.top;
  const double sy = moves_top(handle) ? -1.0 : 1.0;
  const double cx = (c.left + c.right) / 2.0;
  const double edge = (moves_top(handle) ? c.top : c.bottom) + dy;
  // Height drives the size here: start from w = 0 so the height wins.
  const auto [w, h] = fit_ratio(0.0, std::max(sy * (edge - anchor), 0.0), ratio, 2.0 * std::min(cx, 1.0 - cx),
                                sy > 0 ? 1.0 - anchor : anchor);
  return ordered({.left = cx - (w / 2.0), .top = anchor, .right = cx + (w / 2.0), .bottom = anchor + (sy * h)});
}

}  // namespace

CropHandle crop_handle_at(const pipeline::CropRect& crop, double x, double y, double tolerance_x,
                          double tolerance_y) noexcept {
  const pipeline::CropRect c = ordered(crop);
  if (x < c.left - tolerance_x || x > c.right + tolerance_x || y < c.top - tolerance_y || y > c.bottom + tolerance_y) {
    return CropHandle::None;
  }
  const double to_left = std::abs(x - c.left);
  const double to_right = std::abs(x - c.right);
  const double to_top = std::abs(y - c.top);
  const double to_bottom = std::abs(y - c.bottom);
  // 0 = none, -1 = left/top, 1 = right/bottom; the nearer edge of a tiny crop wins.
  const int horizontal = std::min(to_left, to_right) > tolerance_x ? 0 : (to_left <= to_right ? -1 : 1);
  const int vertical = std::min(to_top, to_bottom) > tolerance_y ? 0 : (to_top <= to_bottom ? -1 : 1);
  if (horizontal != 0 && vertical != 0) {
    return horizontal < 0 ? (vertical < 0 ? CropHandle::TopLeft : CropHandle::BottomLeft)
                          : (vertical < 0 ? CropHandle::TopRight : CropHandle::BottomRight);
  }
  if (horizontal != 0) {
    return horizontal < 0 ? CropHandle::Left : CropHandle::Right;
  }
  if (vertical != 0) {
    return vertical < 0 ? CropHandle::Top : CropHandle::Bottom;
  }
  return CropHandle::Move;
}

pipeline::CropRect drag_crop(const pipeline::CropRect& start, CropHandle handle, double dx, double dy, double aspect,
                             double image_aspect) noexcept {
  const pipeline::CropRect c = ordered(start);
  if (handle == CropHandle::None) {
    return c;
  }
  if (aspect <= 0.0 || image_aspect <= 0.0 || handle == CropHandle::Move) {
    return drag_free(c, handle, dx, dy);
  }
  return drag_ratio(c, handle, dx, dy, aspect / image_aspect);
}

pipeline::CropRect fit_crop_aspect(const pipeline::CropRect& crop, double aspect, double image_aspect) noexcept {
  const pipeline::CropRect c = ordered(crop);
  if (aspect <= 0.0 || image_aspect <= 0.0) {
    return c;
  }
  const double ratio = aspect / image_aspect;
  double w = c.right - c.left;
  double h = c.bottom - c.top;
  if (w / h > ratio) {
    w = h * ratio;
  } else {
    h = w / ratio;
  }
  const double cx = (c.left + c.right) / 2.0;
  const double cy = (c.top + c.bottom) / 2.0;
  return {.left = cx - (w / 2.0), .top = cy - (h / 2.0), .right = cx + (w / 2.0), .bottom = cy + (h / 2.0)};
}

pipeline::CropRect turn_crop(const pipeline::CropRect& crop, int quarter_turns) noexcept {
  pipeline::CropRect c = ordered(crop);
  const int turns = ((quarter_turns % 4) + 4) % 4;
  for (int i = 0; i < turns; ++i) {
    // A clockwise turn moves the point (x, y) to (1 - y, x).
    c = {.left = 1.0 - c.bottom, .top = c.left, .right = 1.0 - c.top, .bottom = c.right};
  }
  return c;
}

// ---------------------------------------------------------------------------
// Preview zoom and pan
// ---------------------------------------------------------------------------

namespace {

/// Screen pixels per image unit at zoom 1 (the image fits the area).
[[nodiscard]] double fit_scale(const ViewArea& a) noexcept {
  return std::min(a.area_width / a.image_width, a.area_height / a.image_height);
}

/// The centre along one axis: the half of the area the image covers on each
/// side of it must stay inside the image.
[[nodiscard]] double clamp_center(double center, double area, double shown) noexcept {
  const double visible = area / shown;  // fraction of the image in the area
  return visible >= 1.0 ? 0.5 : std::clamp(center, visible / 2.0, 1.0 - (visible / 2.0));
}

}  // namespace

ScreenRect image_rect(const PreviewView& view, const ViewArea& area) noexcept {
  const double scale = fit_scale(area) * view.zoom;
  const double width = area.image_width * scale;
  const double height = area.image_height * scale;
  return {.x = (area.area_width / 2.0) - (view.center_x * width),
          .y = (area.area_height / 2.0) - (view.center_y * height),
          .width = width,
          .height = height};
}

PreviewView clamp_view(PreviewView view, const ViewArea& area, double max_zoom) noexcept {
  view.zoom = std::clamp(view.zoom, 1.0, std::max(max_zoom, 1.0));
  const ScreenRect shown = image_rect(view, area);
  view.center_x = clamp_center(view.center_x, area.area_width, shown.width);
  view.center_y = clamp_center(view.center_y, area.area_height, shown.height);
  return view;
}

PreviewView zoom_view(const PreviewView& view, const ViewArea& area, double factor, double anchor_x, double anchor_y,
                      double max_zoom) noexcept {
  const ScreenRect before = image_rect(view, area);
  const double point_x = (anchor_x - before.x) / before.width;  // image point under the anchor
  const double point_y = (anchor_y - before.y) / before.height;
  PreviewView next = view;
  next.zoom = std::clamp(view.zoom * factor, 1.0, std::max(max_zoom, 1.0));
  const double applied = next.zoom / view.zoom;
  // The point stays at the same distance from the area centre on screen.
  next.center_x = point_x - ((point_x - view.center_x) / applied);
  next.center_y = point_y - ((point_y - view.center_y) / applied);
  return clamp_view(next, area, max_zoom);
}

PreviewView pan_view(const PreviewView& view, const ViewArea& area, double dx, double dy, double max_zoom) noexcept {
  const ScreenRect shown = image_rect(view, area);
  PreviewView next = view;
  next.center_x -= dx / shown.width;
  next.center_y -= dy / shown.height;
  return clamp_view(next, area, max_zoom);
}

double actual_pixels_zoom(const ViewArea& area, double photo_width) noexcept {
  const double shown_width_at_fit = area.image_width * fit_scale(area);
  return std::max(1.0, photo_width / shown_width_at_fit);
}

namespace {

/// Box average of `factor` x `factor` blocks of every plane.
[[nodiscard]] core::Image<std::uint16_t, 3> box_downscale(const core::Image<std::uint16_t, 3>& in, std::size_t factor) {
  if (factor <= 1) {
    return in;
  }
  const std::size_t width = in.width() / factor;
  const std::size_t height = in.height() / factor;
  core::Image<std::uint16_t, 3> out(width, height);
  for (std::size_t c = 0; c < 3; ++c) {
    const auto source = in.plane(c);
    auto target = out.plane(c);
    for (std::size_t y = 0; y < height; ++y) {
      for (std::size_t x = 0; x < width; ++x) {
        std::uint64_t sum = 0;
        for (std::size_t dy = 0; dy < factor; ++dy) {
          for (std::size_t dx = 0; dx < factor; ++dx) {
            sum += source[(y * factor) + dy, (x * factor) + dx];
          }
        }
        target[y, x] = static_cast<std::uint16_t>(sum / (factor * factor));
      }
    }
  }
  return out;
}

/// One RGB pixel per block of the mosaic that holds every colour: the 2x2
/// Bayer tile (R, mean of the two greens, B) or an aligned 3x3 block of the
/// X-Trans tile (mean of its 2 reds, 5 greens, 2 blues).
[[nodiscard]] core::Image<std::uint16_t, 3> bin_bayer(const io::BayerData& bayer) {
  const std::size_t block = bayer.cfa.is_bayer() ? 2 : 3;
  const std::size_t width = bayer.mosaic.width() / block;
  const std::size_t height = bayer.mosaic.height() / block;
  core::Image<std::uint16_t, 3> out(width, height);
  const auto mosaic = bayer.mosaic.plane(0);
  for (std::size_t y = 0; y < height; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      std::array<std::uint32_t, 3> sum{};
      std::array<std::uint32_t, 3> count{};
      for (std::size_t dy = 0; dy < block; ++dy) {
        for (std::size_t dx = 0; dx < block; ++dx) {
          const std::size_t row = (block * y) + dy;
          const std::size_t col = (block * x) + dx;
          const auto color = bayer.cfa.at(row, col);
          const std::size_t c = color == io::CfaColor::Green2 ? 1 : static_cast<std::size_t>(color);
          sum[c] += mosaic[row, col];
          ++count[c];
        }
      }
      for (std::size_t c = 0; c < 3; ++c) {
        out.plane(c)[y, x] = static_cast<std::uint16_t>(count[c] > 0 ? sum[c] / count[c] : 0);
      }
    }
  }
  return out;
}

}  // namespace

io::RawImage make_preview(const io::RawImage& raw, std::size_t max_side) {
  core::Image<std::uint16_t, 3> rgb = std::holds_alternative<io::BayerData>(raw.data)
                                          ? bin_bayer(std::get<io::BayerData>(raw.data))
                                          : std::get<io::LinearRgbData>(raw.data).pixels;
  const std::size_t longest = std::max(rgb.width(), rgb.height());
  const std::size_t factor = max_side == 0 ? 1 : std::max<std::size_t>(1, (longest + max_side - 1) / max_side);
  io::RawImage preview{.metadata = raw.metadata, .data = io::LinearRgbData{.pixels = box_downscale(rgb, factor)}};
  // The binned pixels no longer sit on a CFA tile: a black pattern would be
  // indexed with the wrong period, so its mean is folded into the common level.
  auto& black = preview.metadata.black;
  if (!black.pattern.empty()) {
    std::uint64_t sum = 0;
    for (const unsigned v : black.pattern) {
      sum += v;
    }
    black.common += static_cast<unsigned>(sum / black.pattern.size());
    black.pattern.clear();
    black.pattern_rows = 0;
    black.pattern_cols = 0;
  }
  return preview;
}

Histogram histogram(const pipeline::RgbImage& image) {
  Histogram bins{};
  for (std::size_t c = 0; c < 3; ++c) {
    for (const float v : image.plane_data(c)) {
      const auto index = static_cast<std::size_t>(std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F);
      bins[c][index] += 1.0F;
    }
  }
  float highest = 0.0F;
  for (const auto& channel : bins) {
    highest = std::max(highest, *std::ranges::max_element(channel));
  }
  if (highest > 0.0F) {
    for (auto& channel : bins) {
      for (float& bin : channel) {
        bin /= highest;
      }
    }
  }
  return bins;
}

std::vector<std::uint8_t> to_rgba8(const pipeline::RgbImage& image, bool show_clipping) {
  const std::size_t count = image.width() * image.height();
  const std::array planes{image.plane_data(0), image.plane_data(1), image.plane_data(2)};
  std::vector<std::uint8_t> rgba(count * 4);
  for (std::size_t i = 0; i < count; ++i) {
    std::array<std::uint8_t, 3> rgb{};
    for (std::size_t c = 0; c < 3; ++c) {
      rgb[c] = static_cast<std::uint8_t>(std::clamp(planes[c][i], 0.0F, 1.0F) * 255.0F + 0.5F);
    }
    if (show_clipping) {
      if (std::ranges::any_of(rgb, [](std::uint8_t v) { return v == 255; })) {
        rgb = {255, 0, 0};
      } else if (std::ranges::all_of(rgb, [](std::uint8_t v) { return v == 0; })) {
        rgb = {0, 0, 255};
      }
    }
    for (std::size_t c = 0; c < 3; ++c) {
      rgba[(i * 4) + c] = rgb[c];
    }
    rgba[(i * 4) + 3] = 255;
  }
  return rgba;
}

}  // namespace rawdev::ui
