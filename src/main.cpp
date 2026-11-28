// RawDev entry point.
//
// Without arguments: prints the build information and exercises the core
// module (C++20 module + mdspan) and the engine (jthread cancellation).
// With a file argument: prints its RAW metadata; with -o it develops the file
// and exports the result (see rawdev::cli::usage()).
// Later stages start the GUI without arguments and the batch CLI with them.

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"
#include "rawdev/engine/thread_pool.hpp"
#include "rawdev/ui/app.hpp"

// engine.hpp imports the pipeline modules: it comes after every other
// #include (GCC 14 cannot merge headers included after an import).
#include "rawdev/engine/engine.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;
import rawdev.cli;

namespace {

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

int develop(const rawdev::cli::Options& options) {
  const auto raw = rawdev::io::load_raw(std::filesystem::path{options.input});
  if (!raw) {
    std::cerr << "rawdev: " << raw.error().message << '\n';
    return EXIT_FAILURE;
  }
  rawdev::engine::ThreadPool pool;
  const auto image = rawdev::engine::develop_tiled(*raw, {.white_balance = options.white_balance}, pool);
  if (!image) {
    std::cerr << "rawdev: " << image.error().message << '\n';
    return EXIT_FAILURE;
  }
  if (const auto written =
          rawdev::io::export_image(*image, std::filesystem::path{options.output}, options.export_options);
      !written) {
    std::cerr << "rawdev: " << written.error().message << '\n';
    return EXIT_FAILURE;
  }
  std::cout << "wrote " << options.output << " (" << image->width() << " x " << image->height() << ")\n";
  return EXIT_SUCCESS;
}

int print_build_info();

int run(std::span<char* const> argv) {
  std::vector<std::string_view> args;
  for (std::size_t i = 1; i < argv.size(); ++i) {
    args.emplace_back(argv[i]);
  }
  const auto options = rawdev::cli::parse_arguments(args);
  if (!options) {
    std::cerr << "rawdev: " << options.error() << '\n';
    return EXIT_FAILURE;
  }
  switch (options->mode) {
    case rawdev::cli::Mode::Help:
      std::cout << rawdev::cli::usage();
      return EXIT_SUCCESS;
    case rawdev::cli::Mode::Version:
      std::cout << "rawdev " << rawdev::core::version() << '\n';
      return EXIT_SUCCESS;
    case rawdev::cli::Mode::Info:
      return print_raw_info(std::filesystem::path{options->input});
    case rawdev::cli::Mode::Develop:
      return develop(*options);
    case rawdev::cli::Mode::BuildInfo:
      return print_build_info();
    case rawdev::cli::Mode::Gui:
      break;
  }
  return rawdev::ui::run_gui();
}

int print_build_info() {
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
            << "  threads        : " << rawdev::engine::ThreadPool::hardware_threads() << '\n'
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
