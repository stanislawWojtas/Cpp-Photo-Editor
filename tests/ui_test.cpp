// Test of the GUI logic (rawdev.ui, no ImGui needed): slider mapping,
// undo/redo, preview texture.

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

// Imports rawdev.io: after every other #include.
#include "support/xtrans.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;
import rawdev.ui;

namespace {

namespace pl = rawdev::pipeline;
using rawdev::ui::SliderState;
using rawdev::ui::to_settings;

TEST(SliderMapping, MapsSlidersToDevelopSettings) {
  // Defaults: camera white balance, no exposure change, neutral contrast.
  const auto neutral = to_settings(SliderState{});
  EXPECT_TRUE(std::holds_alternative<pl::AsShotWhiteBalance>(neutral.white_balance));
  EXPECT_DOUBLE_EQ(neutral.exposure_ev, 0.0);
  EXPECT_DOUBLE_EQ(neutral.contrast, 1.0);

  // Temperature/tint, exposure and contrast pass through in their units.
  const auto custom = to_settings({.exposure_ev = 1.5F,
                                   .camera_white_balance = false,
                                   .temperature_k = 3200.0F,
                                   .tint = 20.0F,
                                   .contrast = 100.0F});
  const auto& wb = std::get<pl::TemperatureWhiteBalance>(custom.white_balance);
  EXPECT_DOUBLE_EQ(wb.kelvin, 3200.0);
  EXPECT_DOUBLE_EQ(wb.tint, 20.0);
  EXPECT_DOUBLE_EQ(custom.exposure_ev, 1.5);
  EXPECT_DOUBLE_EQ(custom.contrast, 2.0);
  EXPECT_DOUBLE_EQ(to_settings({.contrast = -100.0F}).contrast, 0.5);

  // Out-of-range values are clamped to the slider limits.
  const auto clamped = to_settings({.exposure_ev = 99.0F,
                                    .camera_white_balance = false,
                                    .temperature_k = 100.0F,
                                    .tint = -500.0F,
                                    .contrast = 900.0F});
  EXPECT_DOUBLE_EQ(clamped.exposure_ev, 5.0);
  EXPECT_DOUBLE_EQ(std::get<pl::TemperatureWhiteBalance>(clamped.white_balance).kelvin, 2000.0);
  EXPECT_DOUBLE_EQ(std::get<pl::TemperatureWhiteBalance>(clamped.white_balance).tint, -100.0);
  EXPECT_DOUBLE_EQ(clamped.contrast, 2.0);
}

}  // namespace

namespace {

TEST(History, UndoAndRedoParameterGroups) {
  using rawdev::ui::History;
  SliderState state;
  History history;

  SliderState brighter = state;
  brighter.exposure_ev = 1.0F;
  history.record(state, brighter);
  SliderState warmer = brighter;
  warmer.camera_white_balance = false;
  warmer.temperature_k = 3400.0F;
  history.record(brighter, warmer);

  SliderState current = warmer;
  ASSERT_TRUE(history.undo(current));  // white balance back
  EXPECT_TRUE(current == brighter);
  ASSERT_TRUE(history.undo(current));  // exposure back
  EXPECT_TRUE(current == state);
  EXPECT_FALSE(history.undo(current));

  ASSERT_TRUE(history.redo(current));
  EXPECT_FLOAT_EQ(current.exposure_ev, 1.0F);
  EXPECT_TRUE(current.camera_white_balance);

  // A new change drops the redo branch.
  SliderState contrast = current;
  contrast.contrast = 40.0F;
  history.record(current, contrast);
  EXPECT_FALSE(history.can_redo());

  // Loading settings maps back to the same sliders.
  EXPECT_TRUE(rawdev::ui::from_settings(rawdev::ui::to_settings(warmer)) == warmer);
}

}  // namespace

namespace {

TEST(PreviewTexture, MarksClippedPixelsOnlyWhenAsked) {
  // Pixel 0: red channel at white. Pixel 1: black. Pixel 2: mid grey.
  rawdev::pipeline::RgbImage image(3, 1, 0.5F);
  image.plane_data(0)[0] = 1.0F;
  for (std::size_t c = 0; c < 3; ++c) {
    image.plane_data(c)[1] = 0.0F;
  }

  const std::vector<std::uint8_t> plain = rawdev::ui::to_rgba8(image, false);
  EXPECT_EQ(plain, (std::vector<std::uint8_t>{255, 128, 128, 255, 0, 0, 0, 255, 128, 128, 128, 255}));

  // Clipped highlights turn red, clipped shadows blue, the rest stays.
  const std::vector<std::uint8_t> marked = rawdev::ui::to_rgba8(image, true);
  EXPECT_EQ(marked, (std::vector<std::uint8_t>{255, 0, 0, 255, 0, 0, 255, 255, 128, 128, 128, 255}));
}

TEST(PreviewTexture, OneDarkChannelIsNotClipping) {
  // A saturated red has no green or blue; it must not be marked as shadows.
  rawdev::pipeline::RgbImage image(1, 1, 0.0F);
  image.plane_data(0)[0] = 0.6F;
  EXPECT_EQ(rawdev::ui::to_rgba8(image, true), (std::vector<std::uint8_t>{153, 0, 0, 255}));
}

}  // namespace

namespace {

using rawdev::ui::SliderState;

TEST(GeometrySliders, MapToTheDevelopSettings) {
  const SliderState s{.quarter_turns = 5, .straighten = -60.0F, .crop = {.left = 0.1, .right = 0.6}};
  const auto settings = rawdev::ui::to_settings(s);
  EXPECT_EQ(settings.quarter_turns, 1);                  // 5 turns = 1 turn
  EXPECT_DOUBLE_EQ(settings.straighten_degrees, -45.0);  // clamped to the slider
  EXPECT_DOUBLE_EQ(settings.crop.right, 0.6);
  EXPECT_EQ(rawdev::ui::to_settings({.quarter_turns = -1}).quarter_turns, 3);

  const SliderState shaped{.quarter_turns = 2, .straighten = 3.5F, .crop = {.top = 0.25}};
  EXPECT_TRUE(rawdev::ui::from_settings(rawdev::ui::to_settings(shaped)) == shaped);
}

TEST(GeometrySliders, PresetsAndPastedSettingsKeepTheCropOfThePhoto) {
  const SliderState photo{.exposure_ev = 1.0F, .quarter_turns = 1, .straighten = 2.0F, .crop = {.left = 0.3}};
  const SliderState look{.exposure_ev = -0.5F, .saturation = 40.0F};
  const SliderState result = rawdev::ui::with_look(photo, look);
  EXPECT_FLOAT_EQ(result.exposure_ev, -0.5F);
  EXPECT_FLOAT_EQ(result.saturation, 40.0F);
  EXPECT_EQ(result.quarter_turns, 1);
  EXPECT_FLOAT_EQ(result.straighten, 2.0F);
  EXPECT_DOUBLE_EQ(result.crop.left, 0.3);
}

TEST(GeometrySliders, UndoRestoresTheCropAndTurns) {
  rawdev::ui::History history;
  const SliderState before;
  const SliderState after{.quarter_turns = 1, .crop = {.left = 0.2, .top = 0.1, .right = 0.8, .bottom = 0.9}};
  history.record(before, after);
  SliderState state = after;
  ASSERT_TRUE(history.undo(state));
  EXPECT_TRUE(state == before);
  ASSERT_TRUE(history.redo(state));
  EXPECT_TRUE(state == after);
}

}  // namespace

namespace {

using rawdev::pipeline::CropRect;
using rawdev::ui::CropHandle;

void expect_crop(const CropRect& actual, const CropRect& expected) {
  EXPECT_NEAR(actual.left, expected.left, 1e-9);
  EXPECT_NEAR(actual.top, expected.top, 1e-9);
  EXPECT_NEAR(actual.right, expected.right, 1e-9);
  EXPECT_NEAR(actual.bottom, expected.bottom, 1e-9);
}

/// Width / height in pixels of a crop on an image with this aspect ratio.
[[nodiscard]] double pixel_ratio(const CropRect& c, double image_aspect) {
  return (c.right - c.left) / (c.bottom - c.top) * image_aspect;
}

TEST(CropTool, FindsTheHandleUnderTheMouse) {
  const CropRect c{.left = 0.2, .top = 0.2, .right = 0.8, .bottom = 0.6};
  using rawdev::ui::crop_handle_at;
  EXPECT_EQ(crop_handle_at(c, 0.21, 0.19, 0.02, 0.02), CropHandle::TopLeft);
  EXPECT_EQ(crop_handle_at(c, 0.79, 0.61, 0.02, 0.02), CropHandle::BottomRight);
  EXPECT_EQ(crop_handle_at(c, 0.5, 0.2, 0.02, 0.02), CropHandle::Top);
  EXPECT_EQ(crop_handle_at(c, 0.81, 0.4, 0.02, 0.02), CropHandle::Right);
  EXPECT_EQ(crop_handle_at(c, 0.5, 0.4, 0.02, 0.02), CropHandle::Move);
  EXPECT_EQ(crop_handle_at(c, 0.1, 0.4, 0.02, 0.02), CropHandle::None);
}

TEST(CropTool, FreeDragStaysInsideTheImage) {
  using rawdev::ui::drag_crop;
  const CropRect c{.left = 0.2, .top = 0.2, .right = 0.8, .bottom = 0.6};
  expect_crop(drag_crop(c, CropHandle::Right, 0.5, 0.0, 0.0, 1.5),
              {.left = 0.2, .top = 0.2, .right = 1.0, .bottom = 0.6});
  expect_crop(drag_crop(c, CropHandle::TopLeft, -0.1, 0.1, 0.0, 1.5),
              {.left = 0.1, .top = 0.3, .right = 0.8, .bottom = 0.6});
  // Moving keeps the size and stops at the border.
  expect_crop(drag_crop(c, CropHandle::Move, -0.5, 0.7, 0.0, 1.5),
              {.left = 0.0, .top = 0.6, .right = 0.6, .bottom = 1.0});
  // An edge cannot pass the opposite one.
  const CropRect thin = drag_crop(c, CropHandle::Left, 0.9, 0.0, 0.0, 1.5);
  EXPECT_NEAR(thin.right - thin.left, rawdev::ui::min_crop_side, 1e-9);
}

TEST(CropTool, FixedAspectKeepsThePixelRatio) {
  using rawdev::ui::drag_crop;
  const double image_aspect = 1.5;  // 3:2 photo
  const CropRect square = rawdev::ui::fit_crop_aspect({}, 1.0, image_aspect);
  // 1:1 on a 3:2 photo is 2/3 of the width, full height, centred.
  expect_crop(square, {.left = 1.0 / 6.0, .top = 0.0, .right = 5.0 / 6.0, .bottom = 1.0});
  EXPECT_NEAR(pixel_ratio(square, image_aspect), 1.0, 1e-9);

  const CropRect small{.left = 0.3, .top = 0.3, .right = 0.5, .bottom = 0.6};
  for (const CropHandle handle : {CropHandle::TopLeft, CropHandle::BottomRight, CropHandle::Left, CropHandle::Bottom}) {
    const CropRect dragged = drag_crop(small, handle, 0.07, -0.04, 16.0 / 9.0, image_aspect);
    EXPECT_NEAR(pixel_ratio(dragged, image_aspect), 16.0 / 9.0, 1e-9) << static_cast<int>(handle);
    EXPECT_GE(dragged.left, 0.0);
    EXPECT_LE(dragged.right, 1.0);
    EXPECT_GE(dragged.top, 0.0);
    EXPECT_LE(dragged.bottom, 1.0);
  }
  // Pulled far out, the corner stops at the border with the ratio kept.
  const CropRect big = drag_crop(small, CropHandle::BottomRight, 5.0, 5.0, 1.0, image_aspect);
  EXPECT_LE(big.right, 1.0 + 1e-12);
  EXPECT_LE(big.bottom, 1.0 + 1e-12);
  EXPECT_NEAR(pixel_ratio(big, image_aspect), 1.0, 1e-9);
}

TEST(CropTool, TurningThePhotoTurnsTheCrop) {
  const CropRect c{.left = 0.1, .top = 0.2, .right = 0.4, .bottom = 0.9};
  // Clockwise: (x, y) -> (1 - y, x).
  expect_crop(rawdev::ui::turn_crop(c, 1), {.left = 0.1, .top = 0.1, .right = 0.8, .bottom = 0.4});
  expect_crop(rawdev::ui::turn_crop(c, 4), c);
  expect_crop(rawdev::ui::turn_crop(rawdev::ui::turn_crop(c, 1), -1), c);
}

}  // namespace

namespace {

using rawdev::ui::PreviewView;
using rawdev::ui::ViewArea;

// A 3:2 preview (1500 x 1000) in an 800 x 600 area: it fits at 800 x 533.
constexpr ViewArea area{.image_width = 1500, .image_height = 1000, .area_width = 800, .area_height = 600};
constexpr double max_zoom = 16.0;

TEST(PreviewZoom, FitsAndCentresTheImageAtZoomOne) {
  const auto r = rawdev::ui::image_rect({}, area);
  EXPECT_NEAR(r.width, 800.0, 1e-9);
  EXPECT_NEAR(r.height, 800.0 / 1.5, 1e-9);
  EXPECT_NEAR(r.x, 0.0, 1e-9);
  EXPECT_NEAR(r.y, (600.0 - (800.0 / 1.5)) / 2.0, 1e-9);
}

TEST(PreviewZoom, KeepsThePointUnderTheMouse) {
  // Zoom in 4x at (200, 150): the image point there stays at (200, 150).
  const PreviewView start{};
  const auto before = rawdev::ui::image_rect(start, area);
  const double px = (200.0 - before.x) / before.width;
  const double py = (150.0 - before.y) / before.height;
  const PreviewView zoomed = rawdev::ui::zoom_view(start, area, 4.0, 200.0, 150.0, max_zoom);
  EXPECT_DOUBLE_EQ(zoomed.zoom, 4.0);
  const auto after = rawdev::ui::image_rect(zoomed, area);
  EXPECT_NEAR(after.x + (px * after.width), 200.0, 1e-6);
  EXPECT_NEAR(after.y + (py * after.height), 150.0, 1e-6);
}

TEST(PreviewZoom, NeverShowsAnEmptyMarginWhenZoomedIn) {
  // Dragging far right at 2x stops with the left edge of the image at the
  // left of the area.
  const PreviewView zoomed = rawdev::ui::zoom_view({}, area, 2.0, 400.0, 300.0, max_zoom);
  const PreviewView panned = rawdev::ui::pan_view(zoomed, area, 5000.0, 0.0, max_zoom);
  EXPECT_NEAR(rawdev::ui::image_rect(panned, area).x, 0.0, 1e-6);
  // Zoom stays between "fit" and the maximum.
  EXPECT_DOUBLE_EQ(rawdev::ui::zoom_view({}, area, 0.1, 0.0, 0.0, max_zoom).zoom, 1.0);
  EXPECT_DOUBLE_EQ(rawdev::ui::zoom_view({}, area, 100.0, 0.0, 0.0, max_zoom).zoom, max_zoom);
}

TEST(PreviewZoom, HundredPercentIsOnePhotoPixelPerScreenPixel) {
  // A 6000-pixel-wide photo shown 800 pixels wide at fit: 100 % = 7.5x.
  EXPECT_NEAR(rawdev::ui::actual_pixels_zoom(area, 6000.0), 7.5, 1e-9);
  // A photo smaller than the area is never shown below "fit".
  EXPECT_DOUBLE_EQ(rawdev::ui::actual_pixels_zoom(area, 400.0), 1.0);
}

}  // namespace

namespace {

/// A mosaic where every photosite of colour c reads values[c].
[[nodiscard]] rawdev::io::RawImage flat_mosaic(const rawdev::io::CfaPattern& cfa, std::size_t width,
                                               std::size_t height) {
  constexpr std::array<std::uint16_t, 4> values{1000, 2000, 3000, 2000};  // R, G, B, G2
  rawdev::io::BayerData mosaic{.mosaic = rawdev::core::Image<std::uint16_t, 1>(width, height), .cfa = cfa};
  auto plane = mosaic.mosaic.plane(0);
  for (std::size_t y = 0; y < height; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      plane[y, x] = values[static_cast<std::size_t>(cfa.at(y, x))];
    }
  }
  return {.metadata = {}, .data = std::move(mosaic)};
}

void expect_flat_rgb(const rawdev::io::RawImage& preview, std::size_t width, std::size_t height) {
  const auto& pixels = std::get<rawdev::io::LinearRgbData>(preview.data).pixels;
  ASSERT_EQ(pixels.width(), width);
  ASSERT_EQ(pixels.height(), height);
  for (std::size_t c = 0; c < 3; ++c) {
    for (const std::uint16_t v : pixels.plane_data(c)) {
      EXPECT_EQ(v, (c + 1) * 1000) << "channel " << c;
    }
  }
}

TEST(Preview, BinsEveryBlockThatHoldsAllColours) {
  using rawdev::io::CfaColor;
  // Bayer: one RGB pixel per 2 x 2 tile.
  const rawdev::io::CfaPattern rggb{{CfaColor::Red, CfaColor::Green, CfaColor::Green2, CfaColor::Blue}};
  expect_flat_rgb(rawdev::ui::make_preview(flat_mosaic(rggb, 8, 6), 1000), 4, 3);
  // X-Trans: one RGB pixel per aligned 3 x 3 block (2 R, 5 G, 2 B).
  expect_flat_rgb(rawdev::ui::make_preview(flat_mosaic(rawdev::test::xtrans_pattern(), 12, 6), 1000), 4, 2);
}

}  // namespace
