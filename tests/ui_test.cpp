// Test of the GUI slider mapping (rawdev.ui, no ImGui needed).

#include <gtest/gtest.h>

#include <variant>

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
