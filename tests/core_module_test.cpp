// Checks that the rawdev.core C++20 module can be imported from a test.

#include <gtest/gtest.h>

#include <string_view>

import rawdev.core;

namespace {

TEST(CoreModule, ReportsVersion) {
  EXPECT_EQ(rawdev::core::version(), std::string_view{"0.1.0"});
}

TEST(CoreModule, VersionIsUsableAtCompileTime) {
  static_assert(!rawdev::core::version().empty());
  SUCCEED();
}

TEST(CoreModule, ReportsKnownMdspanBackend) {
  const std::string_view backend = rawdev::core::mdspan_backend();
  EXPECT_TRUE(backend == "std" || backend == "kokkos") << "unexpected backend: " << backend;
}

}  // namespace
