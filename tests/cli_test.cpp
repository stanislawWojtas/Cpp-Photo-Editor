// Tests of the minimal command line parser (rawdev.cli).

#include <gtest/gtest.h>

#include <string_view>
#include <variant>
#include <vector>

import rawdev.io;
import rawdev.pipeline;
import rawdev.cli;

namespace {

using rawdev::cli::Mode;

[[nodiscard]] auto parse(std::vector<std::string_view> args) {
  return rawdev::cli::parse_arguments(args);
}

TEST(Cli, NoArgumentsOpensTheGui) {
  const auto options = parse({});
  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->mode, Mode::Gui);
  EXPECT_EQ(parse({"--build-info"})->mode, Mode::BuildInfo);
}

TEST(Cli, FileAloneShowsMetadata) {
  const auto options = parse({"photo.cr3"});
  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->mode, Mode::Info);
  EXPECT_EQ(options->input, "photo.cr3");
}

TEST(Cli, OutputSelectsDevelopModeAndFormat) {
  const auto options = parse({"in.dng", "-o", "out.TIF", "--quality", "80"});
  ASSERT_TRUE(options.has_value()) << options.error();
  EXPECT_EQ(options->mode, Mode::Develop);
  EXPECT_EQ(options->output, "out.TIF");
  EXPECT_EQ(options->export_options.format, rawdev::io::ImageFormat::Tiff16);
  EXPECT_EQ(options->export_options.jpeg_quality, 80);
}

TEST(Cli, OptionsMayComeBeforeTheInput) {
  const auto options = parse({"--output", "x.png", "in.nef"});
  ASSERT_TRUE(options.has_value()) << options.error();
  EXPECT_EQ(options->export_options.format, rawdev::io::ImageFormat::Png16);
}

TEST(Cli, HelpAndVersion) {
  EXPECT_EQ(parse({"--help"})->mode, Mode::Help);
  EXPECT_EQ(parse({"-v"})->mode, Mode::Version);
  EXPECT_FALSE(rawdev::cli::usage().empty());
}

TEST(Cli, RejectsBadInput) {
  EXPECT_FALSE(parse({"in.dng", "-o"}).has_value());
  EXPECT_FALSE(parse({"in.dng", "-o", "out.bmp"}).has_value());
  EXPECT_FALSE(parse({"-o", "out.jpg"}).has_value());
  EXPECT_FALSE(parse({"a.dng", "b.dng"}).has_value());
  EXPECT_FALSE(parse({"a.dng", "--quality", "101", "-o", "x.jpg"}).has_value());
  EXPECT_FALSE(parse({"a.dng", "--frobnicate"}).has_value());
}

TEST(Cli, WhiteBalanceModes) {
  namespace pl = rawdev::pipeline;
  EXPECT_TRUE(std::holds_alternative<pl::AsShotWhiteBalance>(*rawdev::cli::parse_white_balance("camera")));
  EXPECT_TRUE(std::holds_alternative<pl::DaylightWhiteBalance>(*rawdev::cli::parse_white_balance("daylight")));

  const auto manual = rawdev::cli::parse_white_balance("2.1,1,1.6");
  ASSERT_TRUE(manual.has_value());
  const auto& m = std::get<pl::ManualWhiteBalance>(*manual);
  EXPECT_FLOAT_EQ(m.red, 2.1F);
  EXPECT_FLOAT_EQ(m.blue, 1.6F);

  const auto temperature = rawdev::cli::parse_white_balance("5500K:+10");
  ASSERT_TRUE(temperature.has_value());
  const auto& t = std::get<pl::TemperatureWhiteBalance>(*temperature);
  EXPECT_DOUBLE_EQ(t.kelvin, 5500.0);
  EXPECT_DOUBLE_EQ(t.tint, 10.0);

  EXPECT_FALSE(rawdev::cli::parse_white_balance("warm").has_value());
  EXPECT_FALSE(rawdev::cli::parse_white_balance("1,2").has_value());
  EXPECT_FALSE(rawdev::cli::parse_white_balance("5500K:abc").has_value());
}

}  // namespace
