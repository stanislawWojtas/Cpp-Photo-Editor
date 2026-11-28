// Module rawdev.cli: command line options (Boost.Program_options, used only
// in cli.cpp).
//
//   rawdev                          the GUI
//   rawdev --build-info             build information
//   rawdev --info FILE              RAW metadata
//   rawdev [options] INPUT...       develop files, folders or *.dng patterns
//   rawdev FILE -o OUT [options]    develop one file to OUT
// Definitions live in cli.cpp and the interface does not include
// <filesystem> (paths are plain strings): GCC 14 writes an unreadable module
// file when an interface includes <filesystem> and also imports a module
// that included it (see OGRANICZENIA.md #12).

module;

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module rawdev.cli;

import rawdev.io;
import rawdev.pipeline;

export namespace rawdev::cli {

enum class Mode : std::uint8_t { Gui, BuildInfo, Help, Version, Info, Batch };

struct Options {
  Mode mode = Mode::Gui;
  /// Inputs as given (UTF-8): files, folders or patterns with * and ?.
  std::vector<std::string> inputs;
  /// -o: output file for a single input.
  std::string output;
  /// --out: output folder for a batch (default: current folder).
  std::string out_dir;
  /// --preset: settings JSON applied to every input.
  std::string preset;
  /// Format (--format or the -o extension) and JPEG quality.
  io::ExportOptions export_options;
  /// --wb: white balance overriding the preset or sidecar.
  std::optional<pipeline::WhiteBalanceSetting> white_balance;
  /// --threads: 0 = all hardware threads.
  std::size_t threads = 0;
};

/// Help text printed by --help.
[[nodiscard]] std::string usage();

/// Parses a --wb value: camera, daylight, R,G,B or <kelvin>K[:tint].
[[nodiscard]] std::expected<pipeline::WhiteBalanceSetting, std::string> parse_white_balance(std::string_view text);

/// Parses the UTF-8 arguments without the program name.
[[nodiscard]] std::expected<Options, std::string> parse_arguments(std::span<const std::string> args);

}  // namespace rawdev::cli
