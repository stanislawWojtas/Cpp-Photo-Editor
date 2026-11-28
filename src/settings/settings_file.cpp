#include "rawdev/settings/settings_file.hpp"

#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include <nlohmann/json.hpp>

import rawdev.pipeline;

namespace rawdev::settings {

namespace {

using json = nlohmann::json;
using Result = std::expected<pipeline::DevelopSettings, SettingsError>;

[[nodiscard]] std::unexpected<SettingsError> fail(SettingsErrorCode code, std::string message) {
  return std::unexpected<SettingsError>(SettingsError{.code = code, .message = std::move(message)});
}

[[nodiscard]] std::string utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

[[nodiscard]] json white_balance_json(const pipeline::WhiteBalanceSetting& setting) {
  return std::visit(
      [](const auto& wb) -> json {
        using T = std::decay_t<decltype(wb)>;
        if constexpr (std::is_same_v<T, pipeline::AsShotWhiteBalance>) {
          return {{"mode", "as_shot"}};
        } else if constexpr (std::is_same_v<T, pipeline::DaylightWhiteBalance>) {
          return {{"mode", "daylight"}};
        } else if constexpr (std::is_same_v<T, pipeline::ManualWhiteBalance>) {
          return {{"mode", "manual"}, {"red", wb.red}, {"green", wb.green}, {"blue", wb.blue}};
        } else {
          return {{"mode", "temperature"}, {"kelvin", wb.kelvin}, {"tint", wb.tint}};
        }
      },
      setting);
}

/// Reads key into value if present; throws json::type_error on a wrong type.
template <typename T>
void read(const json& object, const char* key, T& value) {
  if (const auto it = object.find(key); it != object.end()) {
    value = it->get<T>();
  }
}

}  // namespace

std::string to_json(const pipeline::DevelopSettings& s) {
  const json document = {{"version", format_version},
                         {"white_balance", white_balance_json(s.white_balance)},
                         {"exposure_ev", s.exposure_ev},
                         {"contrast", s.contrast},
                         {"highlight_recovery", s.highlight_recovery},
                         {"shadows", s.shadows},
                         {"highlights", s.highlights},
                         {"saturation", s.saturation},
                         {"denoise", s.denoise},
                         {"sharpen_amount", s.sharpen_amount},
                         {"sharpen_radius", s.sharpen_radius},
                         {"remove_hot_pixels", s.remove_hot_pixels}};
  return document.dump(2);
}

Result from_json(std::string_view text) {
  const json document = json::parse(text, nullptr, /*allow_exceptions=*/false);
  if (document.is_discarded()) {
    return fail(SettingsErrorCode::Syntax, "not valid JSON");
  }
  if (!document.is_object()) {
    return fail(SettingsErrorCode::InvalidValue, "the settings must be a JSON object");
  }
  pipeline::DevelopSettings s;
  try {
    if (const auto wb = document.find("white_balance"); wb != document.end()) {
      const auto mode = wb->at("mode").get<std::string>();
      if (mode == "as_shot") {
        s.white_balance = pipeline::AsShotWhiteBalance{};
      } else if (mode == "daylight") {
        s.white_balance = pipeline::DaylightWhiteBalance{};
      } else if (mode == "manual") {
        s.white_balance = pipeline::ManualWhiteBalance{.red = wb->at("red").get<float>(),
                                                       .green = wb->at("green").get<float>(),
                                                       .blue = wb->at("blue").get<float>()};
      } else if (mode == "temperature") {
        s.white_balance =
            pipeline::TemperatureWhiteBalance{.kelvin = wb->at("kelvin").get<double>(), .tint = wb->value("tint", 0.0)};
      } else {
        return fail(SettingsErrorCode::InvalidValue, "unknown white balance mode '" + mode + "'");
      }
    }
    read(document, "exposure_ev", s.exposure_ev);
    read(document, "contrast", s.contrast);
    read(document, "highlight_recovery", s.highlight_recovery);
    read(document, "shadows", s.shadows);
    read(document, "highlights", s.highlights);
    read(document, "saturation", s.saturation);
    read(document, "denoise", s.denoise);
    read(document, "sharpen_amount", s.sharpen_amount);
    read(document, "sharpen_radius", s.sharpen_radius);
    read(document, "remove_hot_pixels", s.remove_hot_pixels);
  } catch (const json::exception& error) {
    return fail(SettingsErrorCode::InvalidValue, error.what());
  }
  return Result{std::in_place, s};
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
