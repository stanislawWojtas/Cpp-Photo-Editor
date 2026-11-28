// Module rawdev.cli: minimal command line parser for stage 3.
//
//   rawdev                          the GUI
//   rawdev --build-info             build information
//   rawdev FILE                     RAW metadata
//   rawdev FILE -o OUT [options]    develop FILE and export OUT (.jpg, .png, .tif)
//
// The full batch CLI (Boost.Program_options) replaces this in a later stage.
// Definitions live in cli.cpp and the interface does not include
// <filesystem> (paths are plain strings): GCC 14 writes an unreadable module
// file when an interface includes <filesystem> and also imports a module
// that included it (see OGRANICZENIA.md #12).

module;

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module rawdev.cli;

import rawdev.io;
import rawdev.pipeline;

export namespace rawdev::cli {

enum class Mode : std::uint8_t { Gui, BuildInfo, Help, Version, Info, Develop };

struct Options {
  Mode mode = Mode::Gui;
  /// Paths as given on the command line.
  std::string input;
  std::string output;
  io::ExportOptions export_options;
  pipeline::WhiteBalanceSetting white_balance = pipeline::AsShotWhiteBalance{};
};

/// Help text printed by --help.
[[nodiscard]] std::string_view usage() noexcept;

/// Parses a --wb value: camera, daylight, R,G,B or <kelvin>K[:tint].
[[nodiscard]] std::expected<pipeline::WhiteBalanceSetting, std::string> parse_white_balance(std::string_view text);

/// Parses argv without the program name.
[[nodiscard]] std::expected<Options, std::string> parse_arguments(std::span<const std::string_view> args);

}  // namespace rawdev::cli
