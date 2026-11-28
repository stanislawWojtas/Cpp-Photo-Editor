#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "rawdev/engine/thread_pool.hpp"

// These headers import the pipeline modules: they come after every other
// #include, and the standard headers they use are included above
// (docs/OGRANICZENIA.md #15).
#include "rawdev/batch/batch.hpp"
#include "rawdev/engine/engine.hpp"
#include "rawdev/settings/settings_file.hpp"

import rawdev.io;
import rawdev.pipeline;

namespace rawdev::batch {

namespace fs = std::filesystem;

namespace {

[[nodiscard]] std::string utf8(const fs::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

[[nodiscard]] fs::path from_utf8(std::string_view text) {
  return fs::path{std::u8string{text.begin(), text.end()}};
}

[[nodiscard]] char lower(char c) noexcept {
  return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

[[nodiscard]] std::string_view extension_of(io::ImageFormat format) noexcept {
  switch (format) {
    case io::ImageFormat::Jpeg:
      return ".jpg";
    case io::ImageFormat::Png16:
      return ".png";
    case io::ImageFormat::Tiff16:
      return ".tif";
  }
  return ".jpg";
}

/// <out>/<stem>.<ext>, or <stem>_2.<ext>, <stem>_3.<ext>... when an earlier
/// input of the batch already produced that name.
[[nodiscard]] fs::path output_name(const BatchJob& job, const fs::path& input, std::set<std::string>& used) {
  const std::string stem = utf8(input.stem());
  const std::string extension{extension_of(job.export_options.format)};
  std::string name = stem + extension;
  for (int n = 2;; ++n) {
    std::string key = name;
    std::ranges::transform(key, key.begin(), lower);
    if (used.insert(key).second) {
      break;
    }
    name = stem + "_" + std::to_string(n) + extension;
  }
  return job.out_dir / from_utf8(name);
}

}  // namespace

bool matches_pattern(std::string_view name, std::string_view pattern) {
  // Iterative wildcard matching with backtracking to the last '*'.
  std::size_t n = 0;
  std::size_t p = 0;
  std::size_t star = std::string_view::npos;
  std::size_t resume = 0;
  while (n < name.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || lower(pattern[p]) == lower(name[n]))) {
      ++n;
      ++p;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      resume = n;
    } else if (star != std::string_view::npos) {
      p = star + 1;
      n = ++resume;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') {
    ++p;
  }
  return p == pattern.size();
}

bool is_raw_extension(const fs::path& path) {
  static constexpr std::array<std::string_view, 12> extensions{".dng", ".cr2", ".cr3", ".nef", ".nrw", ".arw",
                                                               ".rw2", ".orf", ".raf", ".pef", ".srw", ".raw"};
  std::string extension = utf8(path.extension());
  std::ranges::transform(extension, extension.begin(), lower);
  return std::ranges::find(extensions, extension) != extensions.end();
}

InputList collect_inputs(std::span<const std::string> arguments) {
  InputList list;
  std::error_code ec;
  for (const std::string& argument : arguments) {
    const fs::path path = from_utf8(argument);
    const std::string name = utf8(path.filename());
    const bool pattern = name.find_first_of("*?") != std::string::npos;

    if (pattern || fs::is_directory(path, ec)) {
      const fs::path folder = pattern ? (path.has_parent_path() ? path.parent_path() : fs::path{"."}) : path;
      if (!fs::is_directory(folder, ec)) {
        list.errors.push_back(argument + ": folder not found");
        continue;
      }
      // Regular files of the folder, filtered with std::ranges views.
      auto matching = fs::directory_iterator{folder, ec} |
                      std::views::filter([](const fs::directory_entry& e) { return e.is_regular_file(); }) |
                      std::views::transform([](const fs::directory_entry& e) { return e.path(); }) |
                      std::views::filter([&](const fs::path& file) {
                        return pattern ? matches_pattern(utf8(file.filename()), name) : is_raw_extension(file);
                      });
      const auto before = list.files.size();
      std::ranges::copy(matching, std::back_inserter(list.files));
      if (list.files.size() == before) {
        list.errors.push_back(argument + ": no matching RAW files");
      }
    } else {
      list.files.push_back(path);  // a missing file is reported when it is loaded
    }
  }
  std::ranges::sort(list.files);
  const auto duplicates = std::ranges::unique(list.files);
  list.files.erase(duplicates.begin(), duplicates.end());
  return list;
}

BatchReport run_batch(const BatchJob& job, const std::function<void(std::string_view)>& log) {
  BatchReport report;
  engine::ThreadPool pool{job.threads == 0 ? engine::ThreadPool::hardware_threads() : job.threads};

  // The export of the previous file (encode + write) runs on this thread
  // while the next file is developed.
  struct Export {
    std::jthread thread;
    std::shared_ptr<std::string> error = std::make_shared<std::string>();
    std::string target;
  };
  std::optional<Export> pending;
  const auto finish_pending = [&] {
    if (!pending) {
      return;
    }
    pending->thread.join();
    if (pending->error->empty()) {
      ++report.succeeded;
      log("saved " + pending->target);
    } else {
      ++report.failed;
      log("skipped: " + *pending->error);
    }
    pending.reset();
  };

  // Output names already given out in this batch (lower case), so that
  // a/photo.cr3 and b/photo.cr3 become photo.jpg and photo_2.jpg.
  std::set<std::string> used_names;
  std::error_code ec;
  if (!job.single_output) {
    fs::create_directories(job.out_dir, ec);
  }

  for (const fs::path& file : job.files) {
    const std::string name = utf8(file);
    auto raw = io::load_raw(file);
    if (!raw) {
      ++report.failed;
      log("skipped: " + raw.error().message);
      continue;
    }

    pipeline::DevelopSettings settings;
    if (job.preset) {
      settings = *job.preset;
    } else if (const fs::path sidecar = settings::sidecar_path(file); fs::exists(sidecar, ec)) {
      if (auto loaded = settings::load(sidecar)) {
        settings = *loaded;
      } else {
        log("warning: " + loaded.error().message + ", using defaults");
      }
    }
    if (job.white_balance) {
      settings.white_balance = *job.white_balance;
    }

    auto image = engine::develop_tiled(*raw, settings, pool);
    if (!image) {
      ++report.failed;
      log("skipped: " + name + ": " + image.error().message);
      continue;
    }

    fs::path target = job.single_output ? *job.single_output : output_name(job, file, used_names);

    finish_pending();  // at most one export in flight
    pending.emplace();
    pending->target = utf8(target);
    pending->thread =
        std::jthread{[image = std::move(*image), target, options = job.export_options, error = pending->error] {
          if (const auto written = io::export_image(image, target, options); !written) {
            *error = written.error().message;
          }
        }};
  }
  finish_pending();
  return report;
}

}  // namespace rawdev::batch
