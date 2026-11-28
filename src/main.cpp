// RawDev entry point.
//
// Without arguments: prints the build information and exercises the core
// module (C++20 module + mdspan) and the engine (jthread cancellation).
// With a file argument: loads the RAW file and prints its metadata.
// Later stages start the GUI without arguments and the batch CLI with them.

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"

import rawdev.core;
import rawdev.io;

namespace {

void print_help() {
  std::cout << "Usage: rawdev [--help] [--version] [FILE]\n"
               "\n"
               "RawDev is a RAW photo developer. This early build reports build\n"
               "information, or loads FILE and prints its RAW metadata; the GUI\n"
               "and batch mode arrive in later stages.\n"
               "\n"
               "Options:\n"
               "  -h, --help     show this help and exit\n"
               "  -v, --version  show the version and exit\n";
}

int print_raw_info(const std::filesystem::path& path) {
  const auto image = rawdev::io::load_raw(path);
  if (!image) {
    std::cerr << "rawdev: " << image.error().message << '\n';
    return EXIT_FAILURE;
  }
  const auto& meta = image->metadata;
  std::cout << "camera      : " << meta.camera.normalized_make << ' ' << meta.camera.normalized_model << '\n'
            << "size        : " << meta.size.width << " x " << meta.size.height << " (sensor " << meta.size.raw_width
            << " x " << meta.size.raw_height << ")\n"
            << "data        : ";
  if (const auto* bayer = std::get_if<rawdev::io::BayerData>(&image->data)) {
    std::cout << "Bayer " << bayer->cfa.name() << '\n';
  } else {
    std::cout << "linear RGB (already demosaiced, e.g. Apple ProRAW)\n";
  }
  const auto& black = meta.black;
  std::cout << "black/white : " << black.common << " + [" << black.per_channel[0] << ' ' << black.per_channel[1] << ' '
            << black.per_channel[2] << ' ' << black.per_channel[3] << "] / " << meta.white_level << '\n';
  if (meta.white_balance.as_shot) {
    const auto& wb = *meta.white_balance.as_shot;
    std::cout << "as-shot WB  : " << std::fixed << std::setprecision(3) << wb[0] << ' ' << wb[1] << ' ' << wb[2]
              << '\n';
  }
  std::cout << "orientation : EXIF " << static_cast<int>(meta.orientation) << '\n'
            << "ISO         : " << meta.shot.iso << '\n';
  return EXIT_SUCCESS;
}

int run(std::span<char* const> args) {
  if (args.size() > 1) {
    const std::string_view arg{args[1]};
    if (arg == "-h" || arg == "--help") {
      print_help();
      return EXIT_SUCCESS;
    }
    if (arg == "-v" || arg == "--version") {
      std::cout << "rawdev " << rawdev::core::version() << '\n';
      return EXIT_SUCCESS;
    }
    if (arg.starts_with('-')) {
      std::cerr << "rawdev: unknown option '" << arg << "' (see --help)\n";
      return EXIT_FAILURE;
    }
    return print_raw_info(std::filesystem::path{args[1]});
  }

  constexpr std::size_t height = 4;
  constexpr std::size_t width = 6;
  std::vector<float> pixels(height * width);
  const auto view = rawdev::core::make_view(pixels, height, width);
  rawdev::core::fill_gradient(view, 0.5F);

  rawdev::engine::CancellableTask task{[](std::stop_token token) {
    while (!token.stop_requested()) {
      std::this_thread::yield();
    }
  }};
  task.request_stop();
  task.wait();

  std::cout << "rawdev " << rawdev::core::version() << '\n'
            << "  mdspan backend : " << rawdev::core::mdspan_backend() << '\n'
            << "  gradient sum   : " << rawdev::core::sum(view) << '\n'
            << "  jthread cancel : " << (task.finished() ? "ok" : "failed") << '\n'
            << "  LibRaw         : " << rawdev::io::libraw_version() << '\n';
  return EXIT_SUCCESS;
}

}  // namespace

int main(int argc, char* argv[]) {
  try {
    return run(std::span<char* const>{argv, static_cast<std::size_t>(argc)});
  } catch (const std::exception& error) {
    std::cerr << "rawdev: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
