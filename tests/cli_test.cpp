// Tests of the command line options (rawdev.cli, Boost.Program_options).

#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

import rawdev.io;
import rawdev.pipeline;
import rawdev.cli;

namespace {

using rawdev::cli::Mode;

[[nodiscard]] auto parse(std::vector<std::string> args) {
  return rawdev::cli::parse_arguments(args);
}

TEST(Cli, ParsesBatchOptions) {
  EXPECT_EQ(parse({})->mode, Mode::Gui);
  EXPECT_EQ(parse({"--help"})->mode, Mode::Help);
  EXPECT_EQ(parse({"--build-info"})->mode, Mode::BuildInfo);
  EXPECT_EQ(parse({"--info", "a.nef"})->inputs.front(), "a.nef");

  const auto options = parse(
      {"--preset", "look.json", "--out", "jpg", "--format", "tif", "--threads", "4", "photos/*.dng", "extra.cr3"});
  ASSERT_TRUE(options.has_value()) << options.error();
  EXPECT_EQ(options->mode, Mode::Batch);
  EXPECT_EQ(options->preset, "look.json");
  EXPECT_EQ(options->out_dir, "jpg");
  EXPECT_EQ(options->export_options.format, rawdev::io::ImageFormat::Tiff16);
  EXPECT_EQ(options->threads, 4U);
  EXPECT_EQ(options->inputs, (std::vector<std::string>{"photos/*.dng", "extra.cr3"}));

  const auto single = parse({"in.dng", "-o", "out.png", "--wb", "5500K"});
  ASSERT_TRUE(single.has_value()) << single.error();
  EXPECT_EQ(single->export_options.format, rawdev::io::ImageFormat::Png16);
  EXPECT_TRUE(std::holds_alternative<rawdev::pipeline::TemperatureWhiteBalance>(*single->white_balance));

  EXPECT_FALSE(parse({"--format", "bmp", "a.dng"}).has_value());
  EXPECT_FALSE(parse({"--threads", "0", "a.dng"}).has_value());
  EXPECT_FALSE(parse({"a.dng", "b.dng", "-o", "x.jpg"}).has_value());
  EXPECT_FALSE(parse({"--frobnicate"}).has_value());
  EXPECT_FALSE(rawdev::cli::usage().empty());
}

TEST(Cli, WhiteBalanceModes) {
  namespace pl = rawdev::pipeline;
  EXPECT_TRUE(std::holds_alternative<pl::AsShotWhiteBalance>(*rawdev::cli::parse_white_balance("camera")));
  const auto manual = rawdev::cli::parse_white_balance("2.1,1,1.6");
  ASSERT_TRUE(manual.has_value());
  EXPECT_FLOAT_EQ(std::get<pl::ManualWhiteBalance>(*manual).red, 2.1F);
  const auto temperature = rawdev::cli::parse_white_balance("5500K:+10");
  ASSERT_TRUE(temperature.has_value());
  EXPECT_DOUBLE_EQ(std::get<pl::TemperatureWhiteBalance>(*temperature).tint, 10.0);
  EXPECT_FALSE(rawdev::cli::parse_white_balance("warm").has_value());
}

}  // namespace
