// Module rawdev.cli: minimal command line parser for stage 3.
//
//   rawdev                          build information
//   rawdev FILE                     RAW metadata
//   rawdev FILE -o OUT [options]    develop FILE and export OUT (.jpg, .png, .tif)
//
// The full batch CLI (Boost.Program_options) replaces this in a later stage.
// Definitions live in cli.cpp, so the module interface stays small (GCC 14
// failed to read a larger rawdev.cli module file, see OGRANICZENIA.md).

module;

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module rawdev.cli;

import rawdev.io;
import rawdev.pipeline;

export namespace rawdev::cli {

enum class Mode : std::uint8_t { BuildInfo, Help, Version, Info, Develop };

struct Options {
  Mode mode = Mode::BuildInfo;
  std::filesystem::path input;
  std::filesystem::path output;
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
