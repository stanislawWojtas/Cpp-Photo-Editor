// Module rawdev.cli: minimal command line parser for stage 3.
//
//   rawdev                          build information
//   rawdev FILE                     RAW metadata
//   rawdev FILE -o OUT [options]    develop FILE and export OUT (.jpg, .png, .tif)
//
// The full batch CLI (Boost.Program_options) replaces this in a later stage.

module;

#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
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
[[nodiscard]] std::string_view usage() noexcept {
  return "Usage: rawdev [--help] [--version] [FILE [-o OUTPUT] [--quality N] [--wb MODE]]\n"
         "\n"
         "Without arguments prints build information. With FILE alone prints the RAW\n"
         "metadata. With -o develops FILE and writes OUTPUT; the format follows the\n"
         "extension: .jpg/.jpeg (8-bit JPEG), .png (16-bit PNG), .tif/.tiff (16-bit TIFF).\n"
         "\n"
         "Options:\n"
         "  -h, --help         show this help and exit\n"
         "  -v, --version      show the version and exit\n"
         "  -o, --output FILE  develop the RAW file and export it to FILE\n"
         "  -q, --quality N    JPEG quality 1-100 (default 92)\n"
         "  --wb MODE          white balance: camera (default), daylight,\n"
         "                     R,G,B multipliers (e.g. 2.1,1,1.6) or\n"
         "                     temperature in kelvin with optional tint (5500K, 5500K:+10)\n";
}

namespace detail {

[[nodiscard]] std::optional<double> parse_number(std::string_view text) {
  double value = 0.0;
  if (!text.empty() && text.front() == '+') {
    text.remove_prefix(1);
  }
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

}  // namespace detail

[[nodiscard]] std::expected<pipeline::WhiteBalanceSetting, std::string> parse_white_balance(std::string_view text) {
  using Result = std::expected<pipeline::WhiteBalanceSetting, std::string>;
  const auto bad = [&text] { return std::unexpected<std::string>("invalid --wb value '" + std::string{text} + "'"); };
  if (text == "camera" || text == "as-shot") {
    return Result{std::in_place, pipeline::AsShotWhiteBalance{}};
  }
  if (text == "daylight") {
    return Result{std::in_place, pipeline::DaylightWhiteBalance{}};
  }
  if (const auto k = text.find_first_of("kK"); k != std::string_view::npos) {
    const auto kelvin = detail::parse_number(text.substr(0, k));
    double tint = 0.0;
    const std::string_view rest = text.substr(k + 1);
    if (!rest.empty()) {
      if (rest.front() != ':') {
        return bad();
      }
      const auto parsed = detail::parse_number(rest.substr(1));
      if (!parsed) {
        return bad();
      }
      tint = *parsed;
    }
    if (!kelvin) {
      return bad();
    }
    return Result{std::in_place, pipeline::TemperatureWhiteBalance{.kelvin = *kelvin, .tint = tint}};
  }
  // R,G,B
  std::vector<double> values;
  std::size_t start = 0;
  while (start <= text.size()) {
    const auto comma = text.find(',', start);
    const auto part = text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
    const auto value = detail::parse_number(part);
    if (!value) {
      return bad();
    }
    values.push_back(*value);
    if (comma == std::string_view::npos) {
      break;
    }
    start = comma + 1;
  }
  if (values.size() != 3) {
    return bad();
  }
  return Result{std::in_place, pipeline::ManualWhiteBalance{.red = static_cast<float>(values[0]),
                                                            .green = static_cast<float>(values[1]),
                                                            .blue = static_cast<float>(values[2])}};
}

/// Parses argv without the program name.
[[nodiscard]] std::expected<Options, std::string> parse_arguments(std::span<const std::string_view> args) {
  Options options;
  const auto fail = [](std::string message) { return std::unexpected<std::string>(std::move(message)); };

  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view arg = args[i];
    const auto value = [&]() -> std::optional<std::string_view> {
      if (i + 1 >= args.size()) {
        return std::nullopt;
      }
      return args[++i];
    };

    if (arg == "-h" || arg == "--help") {
      options.mode = Mode::Help;
      return std::expected<Options, std::string>{std::in_place, std::move(options)};
    }
    if (arg == "-v" || arg == "--version") {
      options.mode = Mode::Version;
      return std::expected<Options, std::string>{std::in_place, std::move(options)};
    }
    if (arg == "-o" || arg == "--output") {
      const auto path = value();
      if (!path) {
        return fail("missing file after " + std::string{arg});
      }
      options.output = std::filesystem::path{*path};
    } else if (arg == "-q" || arg == "--quality") {
      const auto text = value();
      const auto number = text ? detail::parse_number(*text) : std::nullopt;
      if (!number || *number < 1 || *number > 100 || *number != static_cast<int>(*number)) {
        return fail("--quality needs a whole number between 1 and 100");
      }
      options.export_options.jpeg_quality = static_cast<int>(*number);
    } else if (arg == "--wb") {
      const auto text = value();
      if (!text) {
        return fail("missing value after --wb");
      }
      auto wb = parse_white_balance(*text);
      if (!wb) {
        return fail(wb.error());
      }
      options.white_balance = *wb;
    } else if (arg.starts_with('-') && arg.size() > 1) {
      return fail("unknown option '" + std::string{arg} + "' (see --help)");
    } else if (options.input.empty()) {
      options.input = std::filesystem::path{arg};
    } else {
      return fail("more than one input file given");
    }
  }

  if (!options.output.empty()) {
    if (options.input.empty()) {
      return fail("-o needs an input RAW file");
    }
    const auto format = io::format_from_extension(options.output);
    if (!format) {
      return fail("unknown output format '" + options.output.extension().string() + "' (use .jpg, .png or .tif)");
    }
    options.export_options.format = *format;
    options.mode = Mode::Develop;
  } else if (!options.input.empty()) {
    options.mode = Mode::Info;
  }
  return std::expected<Options, std::string>{std::in_place, std::move(options)};
}

}  // namespace rawdev::cli
