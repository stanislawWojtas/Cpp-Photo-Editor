#pragma once

// Locating the RAW samples downloaded by scripts/fetch_test_data.cmake.
//
// Tests that need a sample call RAWDEV_REQUIRE_SAMPLE(path). Locally a missing
// sample skips the test; when the environment variable
// RAWDEV_REQUIRE_TEST_DATA=1 is set (CI), a missing sample fails it instead,
// so the suite can never pass silently without its data.

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace rawdev::test {

[[nodiscard]] inline std::string environment(const char* name) {
#if defined(_MSC_VER)
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return {};
  }
  std::string result{value};
  std::free(value);
  return result;
#else
  const char* value = std::getenv(name);  // NOLINT(concurrency-mt-unsafe): read-only, before threads start
  return value == nullptr ? std::string{} : std::string{value};
#endif
}

[[nodiscard]] inline std::filesystem::path test_data_dir() {
  if (auto dir = environment("RAWDEV_TEST_DATA_DIR"); !dir.empty()) {
    return std::filesystem::path{dir};
  }
  return std::filesystem::path{RAWDEV_DEFAULT_TEST_DATA_DIR};
}

[[nodiscard]] inline bool test_data_required() {
  return environment("RAWDEV_REQUIRE_TEST_DATA") == "1";
}

[[nodiscard]] inline std::filesystem::path sample(std::string_view file_name) {
  return test_data_dir() / file_name;
}

}  // namespace rawdev::test

// Skips (locally) or fails (CI) the current test when the sample is missing.
#define RAWDEV_REQUIRE_SAMPLE(path)                                                                        \
  do {                                                                                                     \
    if (!std::filesystem::exists(path)) {                                                                  \
      if (::rawdev::test::test_data_required()) {                                                          \
        FAIL() << "missing test sample " << (path) << " (run cmake -P scripts/fetch_test_data.cmake)";     \
      }                                                                                                    \
      GTEST_SKIP() << "missing test sample " << (path) << " (run cmake -P scripts/fetch_test_data.cmake)"; \
    }                                                                                                      \
  } while (false)
