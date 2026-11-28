// Settings <-> JSON files. The JSON text itself is produced and parsed in
// settings_json.cpp, which imports no module.

#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "rawdev/settings/settings_data.hpp"

// Imports the pipeline module: after every other #include. (This file is not
// called settings_file.cpp so that clang-format does not move this header to
// the top as the "main" include, docs/OGRANICZENIA.md #16.)
#include "rawdev/settings/settings_file.hpp"

import rawdev.pipeline;

namespace rawdev::settings {

namespace {

using Result = std::expected<pipeline::DevelopSettings, SettingsError>;

[[nodiscard]] std::unexpected<SettingsError> fail(SettingsErrorCode code, std::string message) {
  return std::unexpected<SettingsError>(SettingsError{.code = code, .message = std::move(message)});
}

[[nodiscard]] std::string utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

[[nodiscard]] SettingsData to_data(const pipeline::DevelopSettings& s) {
  SettingsData d;
  std::visit(
      [&d](const auto& wb) {
        using T = std::decay_t<decltype(wb)>;
        if constexpr (std::is_same_v<T, pipeline::AsShotWhiteBalance>) {
          d.white_balance_mode = "as_shot";
        } else if constexpr (std::is_same_v<T, pipeline::DaylightWhiteBalance>) {
          d.white_balance_mode = "daylight";
        } else if constexpr (std::is_same_v<T, pipeline::ManualWhiteBalance>) {
          d.white_balance_mode = "manual";
          d.red = wb.red;
          d.green = wb.green;
          d.blue = wb.blue;
        } else {
          d.white_balance_mode = "temperature";
          d.kelvin = wb.kelvin;
          d.tint = wb.tint;
        }
      },
      s.white_balance);
  d.exposure_ev = s.exposure_ev;
  d.contrast = s.contrast;
  d.highlight_recovery = s.highlight_recovery;
  d.shadows = s.shadows;
  d.highlights = s.highlights;
  d.saturation = s.saturation;
  d.denoise = s.denoise;
  d.sharpen_amount = s.sharpen_amount;
  d.sharpen_radius = s.sharpen_radius;
  d.remove_hot_pixels = s.remove_hot_pixels;
  return d;
}

[[nodiscard]] pipeline::DevelopSettings from_data(const SettingsData& d) {
  pipeline::DevelopSettings s;
  if (d.white_balance_mode == "daylight") {
    s.white_balance = pipeline::DaylightWhiteBalance{};
  } else if (d.white_balance_mode == "manual") {
    s.white_balance = pipeline::ManualWhiteBalance{
        .red = static_cast<float>(d.red), .green = static_cast<float>(d.green), .blue = static_cast<float>(d.blue)};
  } else if (d.white_balance_mode == "temperature") {
    s.white_balance = pipeline::TemperatureWhiteBalance{.kelvin = d.kelvin, .tint = d.tint};
  }
  s.exposure_ev = d.exposure_ev;
  s.contrast = d.contrast;
  s.highlight_recovery = d.highlight_recovery;
  s.shadows = d.shadows;
  s.highlights = d.highlights;
  s.saturation = d.saturation;
  s.denoise = d.denoise;
  s.sharpen_amount = d.sharpen_amount;
  s.sharpen_radius = d.sharpen_radius;
  s.remove_hot_pixels = d.remove_hot_pixels;
  return s;
}

}  // namespace

std::string to_json(const pipeline::DevelopSettings& settings) {
  return data_to_json(to_data(settings));
}

Result from_json(std::string_view text) {
  const auto data = data_from_json(text);
  if (!data) {
    return std::unexpected<SettingsError>(data.error());
  }
  return Result{std::in_place, from_data(*data)};
}

std::filesystem::path sidecar_path(const std::filesystem::path& photo) {
  auto path = photo;
  path += ".rawdev.json";
  return path;
}

std::expected<void, SettingsError> save(const std::filesystem::path& file, const pipeline::DevelopSettings& settings) {
  std::ofstream out{file, std::ios::binary | std::ios::trunc};
  out << to_json(settings) << '\n';
  out.close();
  if (!out) {
    return fail(SettingsErrorCode::Io, "cannot write " + utf8(file));
  }
  return {};
}

Result load(const std::filesystem::path& file) {
  std::ifstream in{file, std::ios::binary};
  if (!in) {
    return fail(SettingsErrorCode::Io, "cannot read " + utf8(file));
  }
  const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
  auto settings = from_json(text);
  if (!settings) {
    settings.error().message = utf8(file) + ": " + settings.error().message;
  }
  return settings;
}

}  // namespace rawdev::settings
