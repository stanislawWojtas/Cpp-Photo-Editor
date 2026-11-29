// Tests of rawdev.engine: tiled results equal untiled ones, and a render can
// be cancelled.

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"
#include "rawdev/engine/thread_pool.hpp"

#include "support/test_data.hpp"

// engine.hpp imports the pipeline modules: it comes after every other
// #include (GCC 14 cannot merge headers included after an import).
#include "rawdev/engine/engine.hpp"

#include "support/xtrans.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

namespace en = rawdev::engine;
namespace pl = rawdev::pipeline;

TEST(CancellableTask, StoresTheExceptionInsteadOfTerminating) {
  rawdev::engine::CancellableTask task{[](std::stop_token) { throw std::runtime_error("render failed"); }};
  EXPECT_THROW(task.rethrow_if_failed(), std::runtime_error);
  EXPECT_TRUE(task.finished());
  EXPECT_NE(task.error(), nullptr);
}

// ---------------------------------------------------------------------------
// Tiled == untiled
// ---------------------------------------------------------------------------

/// Random Bayer data with realistic metadata, odd dimensions.
[[nodiscard]] rawdev::io::RawImage synthetic_raw(std::size_t width, std::size_t height,
                                                 rawdev::io::Orientation orientation) {
  rawdev::io::RawImage raw;
  raw.metadata.white_level = 16383;
  raw.metadata.black.common = 512;
  raw.metadata.black.per_channel = {3, 0, 5, 0};
  raw.metadata.white_balance.as_shot = std::array<float, 4>{2.1F, 1.0F, 1.6F, 1.0F};
  raw.metadata.color.xyz_to_camera = {
      {{0.6722, -0.0635, -0.0963}, {-0.4287, 1.2460, 0.2028}, {-0.0908, 0.2162, 0.5668}}};
  raw.metadata.orientation = orientation;

  rawdev::io::BayerData bayer{
      .mosaic = rawdev::core::Image<std::uint16_t, 1>(width, height),
      .cfa = rawdev::io::CfaPattern{{rawdev::io::CfaColor::Green, rawdev::io::CfaColor::Red, rawdev::io::CfaColor::Blue,
                                     rawdev::io::CfaColor::Green2}}};
  std::mt19937 rng{7};
  std::uniform_int_distribution<int> value{400, 16383};
  for (auto& v : bayer.mosaic.data()) {
    v = static_cast<std::uint16_t>(value(rng));
  }
  raw.data = std::move(bayer);
  return raw;
}

void expect_identical(const pl::RgbImage& a, const pl::RgbImage& b) {
  ASSERT_EQ(a.width(), b.width());
  ASSERT_EQ(a.height(), b.height());
  for (std::size_t i = 0; i < a.data().size(); ++i) {
    ASSERT_EQ(a.data()[i], b.data()[i]) << "element " << i;  // bit-identical floats
  }
}

struct TilingCase {
  std::size_t tile_size;
  std::size_t threads;
  rawdev::io::Orientation orientation;
};

class TiledRenderTest : public ::testing::TestWithParam<TilingCase> {};

TEST_P(TiledRenderTest, MatchesTheUntiledPipelineBitForBit) {
  // 211 x 97: neither dimension is a multiple of any tile size used.
  const auto raw = synthetic_raw(211, 97, GetParam().orientation);
  const auto untiled = pl::develop(raw);
  ASSERT_TRUE(untiled.has_value()) << untiled.error().message;

  en::ThreadPool pool{GetParam().threads};
  const auto tiled = en::develop_tiled(raw, {}, pool, {.tile_size = GetParam().tile_size});
  ASSERT_TRUE(tiled.has_value()) << tiled.error().message;
  expect_identical(*tiled, *untiled);
}

INSTANTIATE_TEST_SUITE_P(Tiles, TiledRenderTest,
                         ::testing::Values(TilingCase{1, 3, rawdev::io::Orientation::Normal},
                                           TilingCase{7, 4, rawdev::io::Orientation::Normal},
                                           TilingCase{16, 16, rawdev::io::Orientation::Rotate90CW},
                                           TilingCase{64, 2, rawdev::io::Orientation::Transverse},
                                           TilingCase{256, 8, rawdev::io::Orientation::Rotate180},
                                           TilingCase{1000, 1, rawdev::io::Orientation::Normal}),
                         [](const auto& test) {
                           return "tile" + std::to_string(test.param.tile_size) + "_threads" +
                                  std::to_string(test.param.threads) + "_exif" +
                                  std::to_string(static_cast<int>(test.param.orientation));
                         });

TEST(TiledRender, FiltersHaveNoSeamsBetweenTiles) {
  // Every stage 6 setting on: hot pixels, recovery, curve, saturation,
  // bilateral and unsharp mask all read across tile borders.
  const auto raw = synthetic_raw(211, 97, rawdev::io::Orientation::Normal);
  const pl::DevelopSettings settings{.contrast = 1.3,
                                     .highlight_recovery = true,
                                     .shadows = 0.5,
                                     .highlights = -0.5,
                                     .saturation = 1.4,
                                     .denoise = 0.6,
                                     .sharpen_amount = 1.0,
                                     .sharpen_radius = 1.5};
  const auto untiled = pl::develop(raw, settings);
  ASSERT_TRUE(untiled.has_value()) << untiled.error().message;
  en::ThreadPool pool{4};
  const auto tiled = en::develop_tiled(raw, settings, pool, {.tile_size = 16});
  ASSERT_TRUE(tiled.has_value()) << tiled.error().message;
  expect_identical(*tiled, *untiled);
}

TEST(TiledRender, XTransMatchesTheUntiledPipelineBitForBit) {
  // 16-pixel tiles cut the 6 x 6 X-Trans tile anywhere: black level, hot
  // pixels and demosaicing must not depend on where a tile starts.
  auto raw = synthetic_raw(211, 97, rawdev::io::Orientation::Normal);
  std::get<rawdev::io::BayerData>(raw.data).cfa = rawdev::test::xtrans_pattern();
  const pl::DevelopSettings settings{.denoise = 0.4, .sharpen_amount = 0.8};
  const auto untiled = pl::develop(raw, settings);
  ASSERT_TRUE(untiled.has_value()) << untiled.error().message;
  en::ThreadPool pool{4};
  const auto tiled = en::develop_tiled(raw, settings, pool, {.tile_size = 16});
  ASSERT_TRUE(tiled.has_value()) << tiled.error().message;
  expect_identical(*tiled, *untiled);
}

TEST(TiledRender, RealSampleMatchesUntiled) {
  const auto path = rawdev::test::sample("sony_ilce-7s.arw");
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto raw = rawdev::io::load_raw(path);
  ASSERT_TRUE(raw.has_value()) << raw.error().message;
  const auto untiled = pl::develop(*raw);
  en::ThreadPool pool;
  const auto tiled = en::develop_tiled(*raw, {}, pool);
  ASSERT_TRUE(untiled && tiled);
  expect_identical(*tiled, *untiled);
}

// ---------------------------------------------------------------------------
// Cancellation
// ---------------------------------------------------------------------------

TEST(DevelopSession, CancelledRenderReturnsCancelledAndCanResume) {
  en::DevelopSession session{synthetic_raw(512, 512, rawdev::io::Orientation::Normal), 2};
  session.set_tile_size(16);

  std::stop_source source;
  source.request_stop();  // cancelled before the first tile
  const auto cancelled = session.render(source.get_token());
  ASSERT_FALSE(cancelled.has_value());
  EXPECT_EQ(cancelled.error().code, en::RenderErrorCode::Cancelled);

  const auto finished = session.render();
  ASSERT_TRUE(finished.has_value()) << finished.error().message;
  EXPECT_EQ((*finished)->width(), 512U);
}

TEST(DevelopSession, RenderOnAJthreadStopsWhenRequested) {
  en::DevelopSession session{synthetic_raw(1500, 1000, rawdev::io::Orientation::Normal), 1};
  session.set_tile_size(8);  // many small tiles: the stop is checked often
  std::atomic<bool> was_cancelled{false};
  {
    rawdev::engine::CancellableTask task{[&](std::stop_token token) {
      const auto result = session.render(token);
      was_cancelled = !result.has_value() && result.error().code == en::RenderErrorCode::Cancelled;
    }};
    task.request_stop();
    task.rethrow_if_failed();
  }
  EXPECT_TRUE(was_cancelled.load());
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

const pl::DevelopSettings turned_straightened_cropped{
    .quarter_turns = 3, .straighten_degrees = -6.5, .crop = {.left = 0.1, .top = 0.2, .right = 0.85, .bottom = 0.9}};

TEST(TiledRender, GeometryMatchesTheUntiledPipelineBitForBit) {
  const auto raw = synthetic_raw(211, 97, rawdev::io::Orientation::Rotate90CW);
  const auto untiled = pl::develop(raw, turned_straightened_cropped);
  ASSERT_TRUE(untiled.has_value()) << untiled.error().message;
  en::ThreadPool pool{4};
  const auto tiled = en::develop_tiled(raw, turned_straightened_cropped, pool, {.tile_size = 16});
  ASSERT_TRUE(tiled.has_value()) << tiled.error().message;
  expect_identical(*tiled, *untiled);
}

TEST(DevelopSession, GeometryAloneDoesNotRedoTheDevelopedPixels) {
  en::DevelopSession session{synthetic_raw(211, 97, rawdev::io::Orientation::Normal), 2};
  ASSERT_TRUE(session.render().has_value());
  const auto before = session.statistics();

  session.set_settings(turned_straightened_cropped);
  const auto shaped = session.render();
  ASSERT_TRUE(shaped.has_value()) << shaped.error().message;
  const auto after = session.statistics();
  EXPECT_EQ(after.point_runs, before.point_runs);  // exposure, colour and filters kept
  EXPECT_EQ(after.orientation_runs, before.orientation_runs + 1);

  // The result equals a full develop with the same settings.
  const auto expected =
      pl::develop(synthetic_raw(211, 97, rawdev::io::Orientation::Normal), turned_straightened_cropped);
  ASSERT_TRUE(expected.has_value());
  expect_identical(**shaped, *expected);

  // A change of the look still redoes the point stage.
  auto brighter = turned_straightened_cropped;
  brighter.exposure_ev = 1.0;
  session.set_settings(brighter);
  ASSERT_TRUE(session.render().has_value());
  EXPECT_EQ(session.statistics().point_runs, after.point_runs + 1);
}

}  // namespace
