#include "file_dialog.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <portable-file-dialogs.h>

// Imports the pipeline modules: after every other #include (docs/OGRANICZENIA.md #15).
#include "rawdev/batch/batch.hpp"

namespace rawdev::ui {

namespace {

[[nodiscard]] std::string utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

/// "*.dng *.DNG *.cr2 *.CR2 ...": both cases, the Linux helpers match case-sensitively.
[[nodiscard]] std::string raw_patterns() {
  std::string patterns;
  for (const std::string_view extension : batch::raw_extensions) {
    std::string upper{extension};
    std::ranges::transform(upper, upper.begin(),
                           [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
    patterns += (patterns.empty() ? "*" : " *") + std::string{extension} + " *" + upper;
  }
  return patterns;
}

}  // namespace

std::optional<std::filesystem::path> choose_raw_file(const std::filesystem::path& start_dir) {
  std::vector<std::string> filters{"RAW photos", raw_patterns()};
#if !defined(__APPLE__)
  // On macOS a "*" filter turns all filtering off, so it is only offered elsewhere.
  filters.insert(filters.end(), {"All files", "*"});
#endif
  const std::vector<std::string> chosen = pfd::open_file("Open a RAW photo", utf8(start_dir), filters).result();
  if (chosen.empty()) {
    return std::nullopt;
  }
  const std::filesystem::path path{std::u8string{chosen.front().begin(), chosen.front().end()}};
  std::error_code error;
  // Without a dialog helper (Linux) the library returns text that is no file.
  if (!std::filesystem::is_regular_file(path, error)) {
    return std::nullopt;
  }
  return path;
}

}  // namespace rawdev::ui
