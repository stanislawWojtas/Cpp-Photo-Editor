// RawDev entry point.
//
// Without arguments: the window. With arguments: the command line (see
// rawdev::cli::usage()): --info, --build-info, or batch development of
// files, folders and *.dng patterns.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"
#include "rawdev/engine/thread_pool.hpp"
#include "rawdev/ui/app.hpp"

// These headers import the pipeline modules: they come after every other
// #include, and the standard headers they use are included above (GCC 14
// cannot merge headers first included after an import).
#include "rawdev/batch/batch.hpp"
#include "rawdev/engine/engine.hpp"
#include "rawdev/settings/settings_file.hpp"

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
    std::cout << (bayer->cfa.is_bayer() ? "Bayer " : "colour filter mosaic ") << bayer->cfa.name() << '\n';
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

[[nodiscard]] std::filesystem::path from_utf8(const std::string& text) {
  return std::filesystem::path{std::u8string{text.begin(), text.end()}};
}

int run_batch(const rawdev::cli::Options& options) {
  const auto inputs = rawdev::batch::collect_inputs(options.inputs);
  for (const auto& error : inputs.errors) {
    std::cerr << "rawdev: " << error << '\n';
  }
  rawdev::batch::BatchJob job;
  job.files = inputs.files;
  job.export_options = options.export_options;
  job.white_balance = options.white_balance;
  job.threads = options.threads;
  if (!options.out_dir.empty()) {
    job.out_dir = from_utf8(options.out_dir);
  }
  if (!options.output.empty()) {
    job.single_output = from_utf8(options.output);
  }
  if (!options.preset.empty()) {
    auto preset = rawdev::settings::load(from_utf8(options.preset));
    if (!preset) {
      std::cerr << "rawdev: " << preset.error().message << '\n';
      return EXIT_FAILURE;
    }
    job.preset = *preset;
  }
  const auto report = rawdev::batch::run_batch(job, [](std::string_view line) { std::cout << line << '\n'; });
  const std::size_t failed = report.failed + inputs.errors.size();
  std::cout << report.succeeded << " developed, " << failed << " failed\n";
  if (failed == 0) {
    return EXIT_SUCCESS;
  }
  return report.succeeded == 0 ? EXIT_FAILURE : 2;
}

int print_build_info();

/// Arguments as UTF-8 strings (without the program name).
int run(const std::vector<std::string>& args) {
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
      return print_raw_info(from_utf8(options->inputs.front()));
    case rawdev::cli::Mode::Batch:
      return run_batch(*options);
    case rawdev::cli::Mode::BuildInfo:
      return print_build_info();
    case rawdev::cli::Mode::Gui:
      break;
  }
  return rawdev::ui::run_gui(options->inputs.empty() ? std::string{} : options->inputs.front());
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

#if defined(_WIN32)
// Windows passes arguments in the ANSI code page to main(); wmain() gets
// them as UTF-16, so file names with Polish (or any) characters survive.
int wmain(int argc, wchar_t* argv[]) {
  try {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
      const std::u8string text = std::filesystem::path{argv[i]}.u8string();
      args.emplace_back(text.begin(), text.end());
    }
    return run(args);
  } catch (const std::exception& error) {
    std::cerr << "rawdev: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
#else
int main(int argc, char* argv[]) {
  try {
    // Arguments are UTF-8 on Linux and macOS.
    const std::vector<std::string> args(argv + 1, argv + argc);
    return run(args);
  } catch (const std::exception& error) {
    std::cerr << "rawdev: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
#endif
