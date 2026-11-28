#pragma once

// Development settings as JSON (nlohmann/json, used only in settings_json.cpp):
// the sidecar next to a photo ("photo.cr3.rawdev.json") that brings the
// settings back when the photo is opened again, and presets, which are the
// same JSON read from any other file.
//
// A plain header + .cpp library like the engine: it imports the pipeline
// module, so include it after every other #include (docs/OGRANICZENIA.md #15).

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "rawdev/settings/settings_data.hpp"

import rawdev.pipeline;

namespace rawdev::settings {

/// Settings -> JSON text. filter_scale (a preview detail) is not stored.
[[nodiscard]] std::string to_json(const pipeline::DevelopSettings& settings);

/// JSON text -> settings. Missing keys keep their defaults, so older files
/// still load; wrong types and unknown white balance modes are errors.
[[nodiscard]] std::expected<pipeline::DevelopSettings, SettingsError> from_json(std::string_view text);

/// "photo.cr3" -> "photo.cr3.rawdev.json".
[[nodiscard]] std::filesystem::path sidecar_path(const std::filesystem::path& photo);

[[nodiscard]] std::expected<void, SettingsError> save(const std::filesystem::path& file,
                                                      const pipeline::DevelopSettings& settings);

/// Reads a sidecar or a preset.
[[nodiscard]] std::expected<pipeline::DevelopSettings, SettingsError> load(const std::filesystem::path& file);

// ---------------------------------------------------------------------------
// Named presets of the GUI: "<name>.json" files in one folder
// ---------------------------------------------------------------------------

/// %APPDATA%\RawDev\presets on Windows, ~/Library/Application Support/RawDev/presets
/// on macOS, $XDG_CONFIG_HOME/rawdev/presets (default ~/.config) elsewhere.
/// Empty when the variable it is built from is not set.
[[nodiscard]] std::filesystem::path default_preset_dir();

/// Names (UTF-8) of the presets in dir, sorted; empty if dir does not exist.
[[nodiscard]] std::vector<std::string> list_presets(const std::filesystem::path& dir);

/// The file of preset `name` (UTF-8) in dir. A name that is empty or could
/// leave the folder ("/", "\", ":", "." or "..") is an InvalidValue error.
[[nodiscard]] std::expected<std::filesystem::path, SettingsError> preset_file(const std::filesystem::path& dir,
                                                                              std::string_view name);

/// Saves settings as preset `name`, creating dir if needed. An existing
/// preset of that name is replaced. The geometry (turns, straightening,
/// crop) belongs to one photo and is left out.
[[nodiscard]] std::expected<void, SettingsError> save_preset(const std::filesystem::path& dir, std::string_view name,
                                                             const pipeline::DevelopSettings& settings);

/// Deletes preset `name`; an error if it does not exist.
[[nodiscard]] std::expected<void, SettingsError> remove_preset(const std::filesystem::path& dir, std::string_view name);

}  // namespace rawdev::settings
