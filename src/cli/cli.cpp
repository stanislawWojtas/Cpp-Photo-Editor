// Implementation unit of rawdev.cli.

module;

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/program_options.hpp>

module rawdev.cli;

import rawdev.io;
import rawdev.pipeline;

namespace rawdev::cli {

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
namespace {

namespace po = boost::program_options;

[[nodiscard]] po::options_description visible_options() {
  po::options_description options{"Options"};
  // clang-format off
  options.add_options()
      ("help,h", "show this help and exit")
      ("version,v", "show the version and exit")
      ("build-info", "show build information and exit")
      ("info", po::value<std::string>(), "print the RAW metadata of a file and exit")
      ("gui", po::value<std::string>(), "open the window with this RAW file")
      ("output,o", po::value<std::string>(), "output file (one input only); format from its extension")
      ("out", po::value<std::string>(), "output folder for the developed files (default: current folder)")
      ("format", po::value<std::string>(), "jpg (default), png or tif")
      ("preset", po::value<std::string>(), "settings JSON applied to every input (otherwise the\nphoto's own .rawdev.json, if any)")
      ("quality,q", po::value<int>(), "JPEG quality 1-100 (default 92)")
      ("wb", po::value<std::string>(), "white balance: camera, daylight, R,G,B or 5500K[:tint]")
      ("threads", po::value<int>(), "worker threads (default: all)");
  // clang-format on
  return options;
}

[[nodiscard]] std::unexpected<std::string> fail(std::string message) {
  return std::unexpected<std::string>(std::move(message));
}

}  // namespace

std::string usage() {
  std::ostringstream text;
  text << "Usage: rawdev [options] [INPUT...]\n"
          "\n"
          "Without arguments opens the window. INPUT can be RAW files, folders (all RAW\n"
          "files inside) or patterns such as photos/*.dng; each is developed and saved as\n"
          "<out>/<name>.<format>. Files that cannot be developed are skipped; the exit\n"
          "code is 0 when all succeed, 2 when some fail, 1 when none succeed.\n"
          "\n"
          "Example: rawdev --preset look.json --out ./jpg ./photos/*.dng\n"
          "\n"
       << visible_options();
  return text.str();
}

std::expected<Options, std::string> parse_arguments(std::span<const std::string> args) {
  using Result = std::expected<Options, std::string>;
  Options options;
  if (args.empty()) {
    return Result{std::in_place, std::move(options)};
  }

  auto all = visible_options();
  all.add_options()("input", po::value<std::vector<std::string>>(), "input files");
  po::positional_options_description positional;
  positional.add("input", -1);
  // count() instead of contains(): variables_map is exported from the Boost
  // DLL on Windows and its C++20 contains() is not.
  po::variables_map values;
  try {
    const std::vector<std::string> arguments(args.begin(), args.end());
    po::store(po::command_line_parser(arguments).options(all).positional(positional).run(), values);
    po::notify(values);
  } catch (const po::error& error) {
    return fail(std::string{error.what()} + " (see --help)");
  }

  if ((values.count("help") != 0)) {
    options.mode = Mode::Help;
    return Result{std::in_place, std::move(options)};
  }
  if ((values.count("version") != 0)) {
    options.mode = Mode::Version;
    return Result{std::in_place, std::move(options)};
  }
  if ((values.count("build-info") != 0)) {
    options.mode = Mode::BuildInfo;
    return Result{std::in_place, std::move(options)};
  }
  if ((values.count("gui") != 0)) {
    options.mode = Mode::Gui;
    options.inputs = {values["gui"].as<std::string>()};
    return Result{std::in_place, std::move(options)};
  }
  if ((values.count("info") != 0)) {
    options.mode = Mode::Info;
    options.inputs = {values["info"].as<std::string>()};
    return Result{std::in_place, std::move(options)};
  }

  if ((values.count("input") != 0)) {
    options.inputs = values["input"].as<std::vector<std::string>>();
  }
  if (options.inputs.empty()) {
    return fail("no input files (see --help)");
  }
  options.mode = Mode::Batch;

  if ((values.count("quality") != 0)) {
    const int quality = values["quality"].as<int>();
    if (quality < 1 || quality > 100) {
      return fail("--quality must be between 1 and 100");
    }
    options.export_options.jpeg_quality = quality;
  }
  if ((values.count("threads") != 0)) {
    const int threads = values["threads"].as<int>();
    if (threads < 1) {
      return fail("--threads must be at least 1");
    }
    options.threads = static_cast<std::size_t>(threads);
  }
  if ((values.count("wb") != 0)) {
    auto wb = parse_white_balance(values["wb"].as<std::string>());
    if (!wb) {
      return fail(wb.error());
    }
    options.white_balance = *wb;
  }
  if ((values.count("preset") != 0)) {
    options.preset = values["preset"].as<std::string>();
  }
  if ((values.count("out") != 0)) {
    options.out_dir = values["out"].as<std::string>();
  }

  std::string format_name = "jpg";
  if ((values.count("output") != 0)) {
    if (options.inputs.size() != 1) {
      return fail("-o needs exactly one input file (use --out for several)");
    }
    options.output = values["output"].as<std::string>();
    const std::filesystem::path output{std::u8string{options.output.begin(), options.output.end()}};
    const auto format = io::format_from_extension(output);
    if (!format) {
      return fail("unknown output format '" + options.output + "' (use .jpg, .png or .tif)");
    }
    options.export_options.format = *format;
    return Result{std::in_place, std::move(options)};
  }
  if ((values.count("format") != 0)) {
    format_name = values["format"].as<std::string>();
  }
  const auto format = io::format_from_extension(std::filesystem::path{"x." + format_name});
  if (!format) {
    return fail("unknown --format '" + format_name + "' (use jpg, png or tif)");
  }
  options.export_options.format = *format;
  return Result{std::in_place, std::move(options)};
}

}  // namespace rawdev::cli
