// Stage 9: settings JSON round trip, batch development with a broken file,
// and a file name with Polish characters.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "support/test_data.hpp"

// These headers import the pipeline modules: after every other #include.
#include "rawdev/batch/batch.hpp"
#include "rawdev/settings/settings_file.hpp"

import rawdev.io;
import rawdev.pipeline;

namespace {

namespace fs = std::filesystem;
namespace pl = rawdev::pipeline;

[[nodiscard]] fs::path fresh_dir(const char* name) {
  const fs::path dir = fs::temp_directory_path() / name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

TEST(SettingsFile, RoundTripsThroughJsonAndRejectsBadFiles) {
  pl::DevelopSettings settings{.white_balance = pl::TemperatureWhiteBalance{.kelvin = 4300.0, .tint = -12.0},
                               .exposure_ev = 0.7,
                               .contrast = 1.25,
                               .highlight_recovery = true,
                               .shadows = 0.4,
                               .highlights = -0.3,
                               .saturation = 1.2,
                               .denoise = 0.5,
                               .sharpen_amount = 0.8,
                               .sharpen_radius = 1.5,
                               .remove_hot_pixels = false};
  const fs::path dir = fresh_dir("rawdev_settings_test");
  const fs::path sidecar = rawdev::settings::sidecar_path(dir / "photo.cr3");
  EXPECT_EQ(sidecar.filename(), "photo.cr3.rawdev.json");
  ASSERT_TRUE(rawdev::settings::save(sidecar, settings).has_value());

  const auto loaded = rawdev::settings::load(sidecar);
  ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
  const auto& wb = std::get<pl::TemperatureWhiteBalance>(loaded->white_balance);
  EXPECT_DOUBLE_EQ(wb.kelvin, 4300.0);
  EXPECT_DOUBLE_EQ(wb.tint, -12.0);
  EXPECT_DOUBLE_EQ(loaded->exposure_ev, 0.7);
  EXPECT_DOUBLE_EQ(loaded->contrast, 1.25);
  EXPECT_TRUE(loaded->highlight_recovery);
  EXPECT_DOUBLE_EQ(loaded->shadows, 0.4);
  EXPECT_DOUBLE_EQ(loaded->highlights, -0.3);
  EXPECT_DOUBLE_EQ(loaded->saturation, 1.2);
  EXPECT_DOUBLE_EQ(loaded->denoise, 0.5);
  EXPECT_DOUBLE_EQ(loaded->sharpen_amount, 0.8);
  EXPECT_DOUBLE_EQ(loaded->sharpen_radius, 1.5);
  EXPECT_FALSE(loaded->remove_hot_pixels);

  // Broken files are errors in std::expected, not crashes.
  EXPECT_EQ(rawdev::settings::from_json("{ not json").error().code, rawdev::settings::SettingsErrorCode::Syntax);
  EXPECT_EQ(rawdev::settings::from_json(R"({"exposure_ev": "bright"})").error().code,
            rawdev::settings::SettingsErrorCode::InvalidValue);
  EXPECT_EQ(rawdev::settings::from_json(R"({"white_balance": {"mode": "magic"}})").error().code,
            rawdev::settings::SettingsErrorCode::InvalidValue);
  EXPECT_EQ(rawdev::settings::load(dir / "missing.json").error().code, rawdev::settings::SettingsErrorCode::Io);
  fs::remove_all(dir);
}

TEST(Presets, SavesListsLoadsAndRemovesNamedPresets) {
  namespace st = rawdev::settings;
  const fs::path root = fresh_dir("rawdev_presets_test");
  const fs::path dir = root / "presets";  // created by the first save
  EXPECT_TRUE(st::list_presets(dir).empty());

  // Names are UTF-8 and may contain spaces and Polish letters.
  const std::string warm = "Ciepły wieczór";
  ASSERT_TRUE(st::save_preset(dir, warm, {.exposure_ev = 0.5}).has_value());
  ASSERT_TRUE(st::save_preset(dir, "B&W", {.saturation = 0.0}).has_value());
  std::ofstream{dir / "notes.txt"} << "not a preset";
  EXPECT_EQ(st::list_presets(dir), (std::vector<std::string>{"B&W", warm}));

  const auto file = st::preset_file(dir, warm);
  ASSERT_TRUE(file.has_value());
  const auto loaded = st::load(*file);
  ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
  EXPECT_DOUBLE_EQ(loaded->exposure_ev, 0.5);

  // Saving under an existing name replaces the preset.
  ASSERT_TRUE(st::save_preset(dir, warm, {.exposure_ev = 1.0}).has_value());
  EXPECT_DOUBLE_EQ(st::load(*file)->exposure_ev, 1.0);

  ASSERT_TRUE(st::remove_preset(dir, "B&W").has_value());
  EXPECT_EQ(st::list_presets(dir), (std::vector<std::string>{warm}));
  EXPECT_EQ(st::remove_preset(dir, "B&W").error().code, st::SettingsErrorCode::Io);

  // A name must not leave the folder.
  for (const std::string_view bad : {"", ".", "..", "../outside", "a/b", "a\\b", "C:x"}) {
    EXPECT_EQ(st::preset_file(dir, bad).error().code, st::SettingsErrorCode::InvalidValue) << bad;
    EXPECT_FALSE(st::save_preset(dir, bad, {}).has_value()) << bad;
  }
  EXPECT_FALSE(fs::exists(root / "outside.json"));
  fs::remove_all(root);
}

TEST(SettingsFile, StoresTheGeometryOnlyWhenItChangesTheImage) {
  namespace st = rawdev::settings;
  const pl::DevelopSettings shaped{.exposure_ev = 0.3,
                                   .quarter_turns = 3,
                                   .straighten_degrees = -2.5,
                                   .crop = {.left = 0.1, .top = 0.2, .right = 0.9, .bottom = 0.7}};
  const auto back = st::from_json(st::to_json(shaped));
  ASSERT_TRUE(back.has_value()) << back.error().message;
  EXPECT_EQ(back->quarter_turns, 3);
  EXPECT_DOUBLE_EQ(back->straighten_degrees, -2.5);
  EXPECT_EQ(back->crop, shaped.crop);

  // No geometry, no "geometry" object: files of older versions look the same.
  EXPECT_EQ(st::to_json({}).find("geometry"), std::string::npos);
  EXPECT_EQ(st::from_json(R"({"exposure_ev": 1.0})")->crop, pl::CropRect{});

  // A preset is a look for any photo: the geometry is left out.
  const fs::path dir = fresh_dir("rawdev_preset_geometry_test");
  ASSERT_TRUE(st::save_preset(dir, "look", shaped).has_value());
  const auto preset = st::load(*st::preset_file(dir, "look"));
  ASSERT_TRUE(preset.has_value()) << preset.error().message;
  EXPECT_DOUBLE_EQ(preset->exposure_ev, 0.3);
  EXPECT_EQ(preset->quarter_turns, 0);
  EXPECT_EQ(preset->crop, pl::CropRect{});
  fs::remove_all(dir);
}

TEST(Batch, SkipsABrokenFileAndExportsTheOthers) {
  const auto sample = rawdev::test::sample("panasonic_dmc-lx7.rw2");
  RAWDEV_REQUIRE_SAMPLE(sample);
  const fs::path dir = fresh_dir("rawdev_batch_test");
  fs::copy_file(sample, dir / "good.rw2");
  std::ofstream{dir / "broken.rw2", std::ios::binary} << "this is not a raw file";

  // A pattern, as the shell does not expand it on Windows.
  const std::vector<std::string> arguments{(dir / "*.RW2").string()};
  const auto inputs = rawdev::batch::collect_inputs(arguments);
  ASSERT_EQ(inputs.files.size(), 2U);

  rawdev::batch::BatchJob job;
  job.files = inputs.files;
  job.out_dir = dir / "out";
  std::vector<std::string> log;
  const auto report = rawdev::batch::run_batch(job, [&log](std::string_view line) { log.emplace_back(line); });
  EXPECT_EQ(report.succeeded, 1U);
  EXPECT_EQ(report.failed, 1U);
  EXPECT_EQ(report.exit_code(), 2);  // partial failure
  EXPECT_TRUE(fs::exists(dir / "out" / "good.jpg"));
  EXPECT_FALSE(fs::exists(dir / "out" / "broken.jpg"));
  EXPECT_TRUE(std::ranges::any_of(log, [](const std::string& line) { return line.starts_with("skipped"); }));
  fs::remove_all(dir);
}

TEST(Batch, SameNameFromTwoFoldersDoesNotOverwrite) {
  const auto sample = rawdev::test::sample("panasonic_dmc-lx7.rw2");
  RAWDEV_REQUIRE_SAMPLE(sample);
  const fs::path dir = fresh_dir("rawdev_batch_names_test");
  fs::create_directories(dir / "a");
  fs::create_directories(dir / "b");
  fs::copy_file(sample, dir / "a" / "photo.rw2");
  fs::copy_file(sample, dir / "b" / "photo.rw2");

  rawdev::batch::BatchJob job;
  job.files = {dir / "a" / "photo.rw2", dir / "b" / "photo.rw2"};
  job.out_dir = dir / "out";
  const auto report = rawdev::batch::run_batch(job, [](std::string_view) {});
  EXPECT_EQ(report.succeeded, 2U);
  EXPECT_TRUE(fs::exists(dir / "out" / "photo.jpg"));
  EXPECT_TRUE(fs::exists(dir / "out" / "photo_2.jpg"));
  fs::remove_all(dir);
}

TEST(Batch, FindsFilesWithPolishCharacters) {
  const fs::path dir = fresh_dir("rawdev_polish_test");
  const fs::path photo = dir / fs::path{u8"zdjęcie_źródłowe.dng"};
  std::ofstream{photo, std::ios::binary} << "x";
  // Arguments reach the program as UTF-8 (wmain converts them on Windows).
  const std::u8string utf8 = photo.u8string();
  const std::vector<std::string> arguments{std::string{utf8.begin(), utf8.end()}};
  const auto inputs = rawdev::batch::collect_inputs(arguments);
  ASSERT_EQ(inputs.files.size(), 1U);
  EXPECT_EQ(inputs.files.front(), photo);
  EXPECT_TRUE(fs::exists(inputs.files.front()));
  EXPECT_TRUE(rawdev::batch::matches_pattern("ZDJĘCIE_1.DNG", "zdj*.dng"));
  fs::remove_all(dir);
}

}  // namespace
