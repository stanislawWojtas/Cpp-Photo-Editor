// Test of the GUI logic (rawdev.ui, no ImGui needed): slider mapping,
// undo/redo, preview texture.

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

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
