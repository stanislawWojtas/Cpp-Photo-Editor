// JSON form of the settings (nlohmann/json), in a translation unit that
// imports no module.

#include <expected>
#include <string>
#include <string_view>
#include <utility>

#include "rawdev/settings/settings_data.hpp"

#include <nlohmann/json.hpp>

namespace rawdev::settings {

namespace {

using json = nlohmann::json;

/// Reads key into value if present; throws json::type_error on a wrong type.
template <typename T>
void read(const json& object, const char* key, T& value) {
  if (const auto it = object.find(key); it != object.end()) {
    value = it->get<T>();
  }
}

}  // namespace

std::string data_to_json(const SettingsData& d) {
  json white_balance = {{"mode", d.white_balance_mode}};
  if (d.white_balance_mode == "manual") {
    white_balance["red"] = d.red;
    white_balance["green"] = d.green;
    white_balance["blue"] = d.blue;
  } else if (d.white_balance_mode == "temperature") {
    white_balance["kelvin"] = d.kelvin;
    white_balance["tint"] = d.tint;
  }
  json document = {{"version", format_version},
                   {"white_balance", white_balance},
                   {"exposure_ev", d.exposure_ev},
                   {"contrast", d.contrast},
                   {"highlight_recovery", d.highlight_recovery},
                   {"shadows", d.shadows},
                   {"highlights", d.highlights},
                   {"saturation", d.saturation},
                   {"denoise", d.denoise},
                   {"sharpen_amount", d.sharpen_amount},
                   {"sharpen_radius", d.sharpen_radius},
                   {"remove_hot_pixels", d.remove_hot_pixels}};
  const bool has_geometry = d.quarter_turns % 4 != 0 || d.straighten_degrees != 0.0 || d.crop_left != 0.0 ||
                            d.crop_top != 0.0 || d.crop_right != 1.0 || d.crop_bottom != 1.0;
  if (has_geometry) {
    document["geometry"] = {
        {"quarter_turns", d.quarter_turns},
        {"straighten_degrees", d.straighten_degrees},
        {"crop", {{"left", d.crop_left}, {"top", d.crop_top}, {"right", d.crop_right}, {"bottom", d.crop_bottom}}}};
  }
  return document.dump(2);
}

std::expected<SettingsData, SettingsError> data_from_json(std::string_view text) {
  const json document = json::parse(text, nullptr, /*allow_exceptions=*/false);
  if (document.is_discarded()) {
    return std::unexpected<SettingsError>(
        SettingsError{.code = SettingsErrorCode::Syntax, .message = "not valid JSON"});
  }
  if (!document.is_object()) {
    return std::unexpected<SettingsError>(
        SettingsError{.code = SettingsErrorCode::InvalidValue, .message = "the settings must be a JSON object"});
  }
  SettingsData d;
  try {
    if (const auto wb = document.find("white_balance"); wb != document.end()) {
      d.white_balance_mode = wb->at("mode").get<std::string>();
      if (d.white_balance_mode == "manual") {
        d.red = wb->at("red").get<double>();
        d.green = wb->at("green").get<double>();
        d.blue = wb->at("blue").get<double>();
      } else if (d.white_balance_mode == "temperature") {
        d.kelvin = wb->at("kelvin").get<double>();
        read(*wb, "tint", d.tint);
      } else if (d.white_balance_mode != "as_shot" && d.white_balance_mode != "daylight") {
        return std::unexpected<SettingsError>(
            SettingsError{.code = SettingsErrorCode::InvalidValue,
                          .message = "unknown white balance mode '" + d.white_balance_mode + "'"});
      }
    }
    read(document, "exposure_ev", d.exposure_ev);
    read(document, "contrast", d.contrast);
    read(document, "highlight_recovery", d.highlight_recovery);
    read(document, "shadows", d.shadows);
    read(document, "highlights", d.highlights);
    read(document, "saturation", d.saturation);
    read(document, "denoise", d.denoise);
    read(document, "sharpen_amount", d.sharpen_amount);
    read(document, "sharpen_radius", d.sharpen_radius);
    read(document, "remove_hot_pixels", d.remove_hot_pixels);
    if (const auto geometry = document.find("geometry"); geometry != document.end()) {
      read(*geometry, "quarter_turns", d.quarter_turns);
      read(*geometry, "straighten_degrees", d.straighten_degrees);
      if (const auto crop = geometry->find("crop"); crop != geometry->end()) {
        read(*crop, "left", d.crop_left);
        read(*crop, "top", d.crop_top);
        read(*crop, "right", d.crop_right);
        read(*crop, "bottom", d.crop_bottom);
      }
    }
  } catch (const json::exception& error) {
    return std::unexpected<SettingsError>(
        SettingsError{.code = SettingsErrorCode::InvalidValue, .message = error.what()});
  }
  return d;
}

}  // namespace rawdev::settings
