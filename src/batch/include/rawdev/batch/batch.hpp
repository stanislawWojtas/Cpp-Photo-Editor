#pragma once

// Batch development for the command line: expand the inputs (files, folders,
// *.dng patterns) and develop each file, skipping files that fail.
//
// A plain header + .cpp library that imports the pipeline modules: include
// it after every other #include (docs/OGRANICZENIA.md #15).

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import rawdev.io;
import rawdev.pipeline;

namespace rawdev::batch {

/// Case-insensitive match of a file name against a pattern with * and ?.
[[nodiscard]] bool matches_pattern(std::string_view name, std::string_view pattern);

/// File extensions treated as RAW (lower case): folders on the command line,
/// the filter of the open dialog in the window.
inline constexpr std::array<std::string_view, 12> raw_extensions{".dng", ".cr2", ".cr3", ".nef", ".nrw", ".arw",
                                                                 ".rw2", ".orf", ".raf", ".pef", ".srw", ".raw"};

/// Whether the extension (any case) is one of raw_extensions.
[[nodiscard]] bool is_raw_extension(const std::filesystem::path& path);

struct InputList {
  std::vector<std::filesystem::path> files;
  /// Arguments that matched nothing.
  std::vector<std::string> errors;
};

/// Expands UTF-8 arguments: a folder gives its RAW files, a name with * or ?
/// the matching files of its folder (Windows shells do not expand patterns),
/// anything else is taken as a file. Sorted, without duplicates.
[[nodiscard]] InputList collect_inputs(std::span<const std::string> arguments);

struct BatchJob {
  std::vector<std::filesystem::path> files;
  /// Output folder; ignored when single_output is set.
  std::filesystem::path out_dir = ".";
  std::optional<std::filesystem::path> single_output;
  io::ExportOptions export_options;
  /// Applied to every file; otherwise each file's sidecar, otherwise defaults.
  std::optional<pipeline::DevelopSettings> preset;
  std::optional<pipeline::WhiteBalanceSetting> white_balance;
  /// 0 = all hardware threads.
  std::size_t threads = 0;
};

struct BatchReport {
  std::size_t succeeded = 0;
  std::size_t failed = 0;
  /// 0: all files done, 2: some failed, 1: none done.
  [[nodiscard]] int exit_code() const noexcept {
    if (failed == 0) {
      return 0;
    }
    return succeeded == 0 ? 1 : 2;
  }
};

/// Develops every file of the job into <out_dir>/<name>.<ext>; inputs with
/// the same name from different folders get _2, _3... appended instead of
/// overwriting each other. While one file is encoded and written on
/// a background thread, the next one is already being developed. A file
/// that cannot be loaded, developed or written is reported through `log`
/// and skipped.
[[nodiscard]] BatchReport run_batch(const BatchJob& job, const std::function<void(std::string_view)>& log);

}  // namespace rawdev::batch
