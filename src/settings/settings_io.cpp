// Settings <-> JSON files. The JSON text itself is produced and parsed in
// settings_json.cpp, which imports no module.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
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
  d.quarter_turns = s.quarter_turns;
  d.straighten_degrees = s.straighten_degrees;
  d.crop_left = s.crop.left;
  d.crop_top = s.crop.top;
  d.crop_right = s.crop.right;
  d.crop_bottom = s.crop.bottom;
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
  s.quarter_turns = d.quarter_turns;
  s.straighten_degrees = d.straighten_degrees;
  s.crop = {.left = d.crop_left, .top = d.crop_top, .right = d.crop_right, .bottom = d.crop_bottom};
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

// ---------------------------------------------------------------------------
// Named presets
// ---------------------------------------------------------------------------

std::filesystem::path default_preset_dir() {
#if defined(_WIN32)
  // The wide variant: the ANSI one cannot hold every user name.
  wchar_t* appdata = nullptr;
  std::size_t length = 0;
  if (_wdupenv_s(&appdata, &length, L"APPDATA") != 0 || appdata == nullptr) {
    return {};
  }
  const std::filesystem::path base{appdata};
  std::free(appdata);
  return base / "RawDev" / "presets";
#elif defined(__APPLE__)
  const char* home = std::getenv("HOME");  // NOLINT(concurrency-mt-unsafe): read-only
  return home == nullptr ? std::filesystem::path{}
                         : std::filesystem::path{home} / "Library" / "Application Support" / "RawDev" / "presets";
#else
  const char* config = std::getenv("XDG_CONFIG_HOME");  // NOLINT(concurrency-mt-unsafe): read-only
  if (config != nullptr && *config != '\0') {
    return std::filesystem::path{config} / "rawdev" / "presets";
  }
  const char* home = std::getenv("HOME");  // NOLINT(concurrency-mt-unsafe): read-only
  return home == nullptr ? std::filesystem::path{} : std::filesystem::path{home} / ".config" / "rawdev" / "presets";
#endif
}

std::vector<std::string> list_presets(const std::filesystem::path& dir) {
  std::vector<std::string> names;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator{dir, error}) {
    if (entry.is_regular_file(error) && entry.path().extension() == ".json") {
      names.push_back(utf8(entry.path().stem()));
    }
  }
  std::ranges::sort(names);
  return names;
}

std::expected<std::filesystem::path, SettingsError> preset_file(const std::filesystem::path& dir,
                                                                std::string_view name) {
  if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string_view::npos) {
    return fail(SettingsErrorCode::InvalidValue, "invalid preset name: '" + std::string{name} + "'");
  }
  const std::u8string text(name.begin(), name.end());
  return dir / std::filesystem::path{text + u8".json"};
}

std::expected<void, SettingsError> save_preset(const std::filesystem::path& dir, std::string_view name,
                                               const pipeline::DevelopSettings& settings) {
  const auto file = preset_file(dir, name);
  if (!file) {
    return std::unexpected<SettingsError>(file.error());
  }
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  if (error) {
    return fail(SettingsErrorCode::Io, "cannot create " + utf8(dir));
  }
  // A preset is a look for any photo: the turns, straightening and crop of
  // the photo it was made on are not stored.
  pipeline::DevelopSettings look = settings;
  look.quarter_turns = 0;
  look.straighten_degrees = 0.0;
  look.crop = {};
  return save(*file, look);
}

std::expected<void, SettingsError> remove_preset(const std::filesystem::path& dir, std::string_view name) {
  const auto file = preset_file(dir, name);
  if (!file) {
    return std::unexpected<SettingsError>(file.error());
  }
  std::error_code error;
  if (!std::filesystem::remove(*file, error)) {
    return fail(SettingsErrorCode::Io, "cannot delete " + utf8(*file));
  }
  return {};
}

}  // namespace rawdev::settings
