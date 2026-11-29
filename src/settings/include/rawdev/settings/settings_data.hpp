#pragma once

// Plain mirror of pipeline::DevelopSettings and its JSON form. Kept free of
// module imports, so the JSON code (nlohmann/json) compiles in a plain
// translation unit without any module (simplest for GCC 14,
// docs/OGRANICZENIA.md #15 and #16).

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace rawdev::settings {

enum class SettingsErrorCode : std::uint8_t {
  /// The file cannot be read or written.
  Io,
  /// The text is not valid JSON.
  Syntax,
  /// Valid JSON with a missing or wrong-typed value, or an unknown mode.
  InvalidValue,
};

struct SettingsError {
  SettingsErrorCode code{};
  std::string message;
};

/// Format version written to every file.
inline constexpr int format_version = 1;

struct SettingsData {
  /// "as_shot", "daylight", "manual" or "temperature".
  std::string white_balance_mode = "as_shot";
  double red = 1.0;
  double green = 1.0;
  double blue = 1.0;
  double kelvin = 6504.0;
  double tint = 0.0;
  double exposure_ev = 0.0;
  double contrast = 1.0;
  bool highlight_recovery = false;
  double shadows = 0.0;
  double highlights = 0.0;
  double saturation = 1.0;
  double denoise = 0.0;
  double sharpen_amount = 0.0;
  double sharpen_radius = 1.0;
  bool remove_hot_pixels = true;
  // Geometry, the "geometry" object (written only when it changes the image).
  int quarter_turns = 0;
  double straighten_degrees = 0.0;
  double crop_left = 0.0;
  double crop_top = 0.0;
  double crop_right = 1.0;
  double crop_bottom = 1.0;
};

[[nodiscard]] std::string data_to_json(const SettingsData& data);

/// Missing keys keep their defaults, so older files still load.
[[nodiscard]] std::expected<SettingsData, SettingsError> data_from_json(std::string_view text);

}  // namespace rawdev::settings
