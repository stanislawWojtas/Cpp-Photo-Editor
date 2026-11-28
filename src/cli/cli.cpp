// Implementation unit of rawdev.cli.

module;

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module rawdev.cli;

import rawdev.io;
import rawdev.pipeline;

namespace rawdev::cli {

/// Help text printed by --help.
[[nodiscard]] std::string_view usage() noexcept {
  return "Usage: rawdev [--help] [--version] [--build-info] [FILE [-o OUTPUT] [--quality N] [--wb MODE]]\n"
         "\n"
         "Without arguments opens the window. With FILE alone prints the RAW\n"
         "metadata. With -o develops FILE and writes OUTPUT; the format follows the\n"
         "extension: .jpg/.jpeg (8-bit JPEG), .png (16-bit PNG), .tif/.tiff (16-bit TIFF).\n"
         "\n"
         "Options:\n"
         "  -h, --help         show this help and exit\n"
         "  -v, --version      show the version and exit\n"
         "  --build-info       show build information (compilers, libraries) and exit\n"
         "  -o, --output FILE  develop the RAW file and export it to FILE\n"
         "  -q, --quality N    JPEG quality 1-100 (default 92)\n"
         "  --wb MODE          white balance: camera (default), daylight,\n"
         "                     R,G,B multipliers (e.g. 2.1,1,1.6) or\n"
         "                     temperature in kelvin with optional tint (5500K, 5500K:+10)\n";
}

namespace {

/// Decimal number such as "5500", "+10", "-2.5" or "1.6".
/// std::from_chars for double is unavailable before macOS 26 in libc++, and
/// strtod depends on the locale, so the few formats needed are parsed here.
[[nodiscard]] std::optional<double> parse_number(std::string_view text) {
  bool negative = false;
  if (!text.empty() && (text.front() == '+' || text.front() == '-')) {
    negative = text.front() == '-';
    text.remove_prefix(1);
  }
  double value = 0.0;
  double scale = 0.0;  // 0 before the decimal point, then 0.1, 0.01, ...
  bool digits = false;
  for (const char c : text) {
    if (c >= '0' && c <= '9') {
      const double digit = c - '0';
      if (scale == 0.0) {
        value = (value * 10.0) + digit;
      } else {
        value += digit * scale;
        scale /= 10.0;
      }
      digits = true;
    } else if (c == '.' && scale == 0.0) {
      scale = 0.1;
    } else {
      return std::nullopt;
    }
  }
  if (!digits) {
    return std::nullopt;
  }
  return negative ? -value : value;
}

}  // namespace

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
    const auto kelvin = parse_number(text.substr(0, k));
    double tint = 0.0;
    const std::string_view rest = text.substr(k + 1);
    if (!rest.empty()) {
      if (rest.front() != ':') {
        return bad();
      }
      const auto parsed = parse_number(rest.substr(1));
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
    const auto value = parse_number(part);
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
    if (arg == "--build-info") {
      options.mode = Mode::BuildInfo;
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
      options.output = std::string{*path};
    } else if (arg == "-q" || arg == "--quality") {
      const auto text = value();
      const auto number = text ? parse_number(*text) : std::nullopt;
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
      options.input = std::string{arg};
    } else {
      return fail("more than one input file given");
    }
  }

  if (!options.output.empty()) {
    if (options.input.empty()) {
      return fail("-o needs an input RAW file");
    }
    const std::filesystem::path output{options.output};
    const auto format = io::format_from_extension(output);
    if (!format) {
      return fail("unknown output format '" + output.extension().string() + "' (use .jpg, .png or .tif)");
    }
    options.export_options.format = *format;
    options.mode = Mode::Develop;
  } else if (!options.input.empty()) {
    options.mode = Mode::Info;
  }
  return std::expected<Options, std::string>{std::in_place, std::move(options)};
}

}  // namespace rawdev::cli
