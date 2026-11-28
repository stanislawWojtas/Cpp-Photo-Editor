// RawDev entry point.
//
// Stage 1: prints the build information and exercises the prototype of the
// core module (C++20 module + mdspan) and the engine (jthread cancellation).
// Later stages start the GUI without arguments and the batch CLI with them.

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"

import rawdev.core;

namespace {

void print_help() {
  std::cout << "Usage: rawdev [--help] [--version]\n"
               "\n"
               "RawDev is a RAW photo developer. This early build only reports\n"
               "build information; the GUI and batch mode arrive in later stages.\n"
               "\n"
               "Options:\n"
               "  -h, --help     show this help and exit\n"
               "  -v, --version  show the version and exit\n";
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
    std::cerr << "rawdev: unknown option '" << arg << "' (see --help)\n";
    return EXIT_FAILURE;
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
            << "  jthread cancel : " << (task.finished() ? "ok" : "failed") << '\n';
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
