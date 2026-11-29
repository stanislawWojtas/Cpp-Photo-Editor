#pragma once

// Render engine on top of rawdev.pipeline (stage 4):
//   - tiles processed in parallel by a thread pool with dynamic scheduling,
//     cancellable between tiles via std::stop_token;
//   - the per-pixel work after demosaicing fused into one pass
//     (pipeline::FusedPointStage);
//   - a DevelopSession that caches every stage's result and invalidates a
//     stage and the ones after it when a parameter changes (Boost.Signals2,
//     behind invalidation_signal.hpp); demosaicing runs once per file;
//   - a profiler of stage times.
//
// The engine is a plain header + .cpp library (not a module): GCC 14
// cannot write a usable module file that imports the pipeline modules and
// includes <stop_token>, <memory> or other headers that pull in <format>
// (docs/OGRANICZENIA.md #15). The header imports the modules it needs,
// like any translation unit may.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rawdev/engine/clock.hpp"
#include "rawdev/engine/thread_pool.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace rawdev::engine {

inline constexpr std::size_t default_tile_size = 256;

class TileGrid {
 public:
  /// Grid over a region (usually the whole image) with square tiles.
  constexpr TileGrid(core::Region area, std::size_t tile_size) noexcept
      : area_{area}, tile_size_{std::max<std::size_t>(tile_size, 1)} {}

  [[nodiscard]] constexpr std::size_t columns() const noexcept { return ceil_div(area_.width); }
  [[nodiscard]] constexpr std::size_t rows() const noexcept { return ceil_div(area_.height); }
  [[nodiscard]] constexpr std::size_t count() const noexcept { return area_.empty() ? 0 : columns() * rows(); }
  [[nodiscard]] constexpr std::size_t tile_size() const noexcept { return tile_size_; }
  [[nodiscard]] constexpr core::Region area() const noexcept { return area_; }

  /// Tile number index, row by row.
  [[nodiscard]] constexpr core::Region tile(std::size_t index) const noexcept {
    const std::size_t column = index % columns();
    const std::size_t row = index / columns();
    const std::size_t x = area_.x + (column * tile_size_);
    const std::size_t y = area_.y + (row * tile_size_);
    return core::Region{.x = x,
                        .y = y,
                        .width = std::min(tile_size_, area_.right() - x),
                        .height = std::min(tile_size_, area_.bottom() - y)};
  }

 private:
  [[nodiscard]] constexpr std::size_t ceil_div(std::size_t length) const noexcept {
    return (length + tile_size_ - 1) / tile_size_;
  }

  core::Region area_;
  std::size_t tile_size_;
};

/// Every tile of the grid, row by row. Built with std::views in engine.cpp:
/// MSVC 19.44 cannot import range adaptor types from a module interface
/// (docs/OGRANICZENIA.md #15).
[[nodiscard]] std::vector<core::Region> tiles(const TileGrid& grid);

struct StageTiming {
  std::string stage;
  double milliseconds = 0.0;
  /// Tiles processed (0 for a stage served from the cache).
  std::size_t tiles = 0;
  bool cached = false;
};

class StageProfiler {
 public:
  void clear() noexcept { timings_.clear(); }
  void record(StageTiming timing) { timings_.push_back(std::move(timing)); }

  [[nodiscard]] const std::vector<StageTiming>& timings() const noexcept { return timings_; }

  [[nodiscard]] double total_milliseconds() const noexcept {
    double total = 0.0;
    for (const auto& t : timings_) {
      total += t.milliseconds;
    }
    return total;
  }

  /// Measures from construction to stop() and records the result.
  class Scope {
   public:
    Scope(StageProfiler& profiler, std::string_view stage)
        : profiler_{profiler}, stage_{stage}, start_{steady_now_ns()} {}

    void stop(std::size_t tiles) {
      const auto elapsed = static_cast<double>(steady_now_ns() - start_) / 1.0e6;
      profiler_.record(StageTiming{.stage = std::move(stage_), .milliseconds = elapsed, .tiles = tiles});
    }

   private:
    StageProfiler& profiler_;
    std::string stage_;
    std::int64_t start_;
  };

 private:
  std::vector<StageTiming> timings_;
};

enum class RenderErrorCode : std::uint8_t {
  /// A stop was requested; stages finished before the stop stay cached.
  Cancelled,
  /// The pipeline rejected the file or a setting.
  Pipeline,
};

struct RenderError {
  RenderErrorCode code{};
  std::string message;
};

struct RenderOptions {
  std::size_t tile_size = default_tile_size;
};

/// Stateless tiled develop: the same result as pipeline::develop(), computed
/// tile by tile on the pool. Used by the CLI, tests and benchmarks.
[[nodiscard]] std::expected<pipeline::RgbImage, RenderError> develop_tiled(const io::RawImage& raw,
                                                                           const pipeline::DevelopSettings& settings,
                                                                           ThreadPool& pool,
                                                                           const RenderOptions& options = {},
                                                                           std::stop_token stop = {});

/// Stages of a session, in pipeline order. Orientation is the geometry stage:
/// camera orientation and user turns, straightening and crop.
enum class StageId : std::uint8_t { BlackLevel, Demosaic, PointOps, Orientation };

/// One open RAW file with its settings and cached stage results.
///
/// Changing a setting emits a signal that invalidates the stage the setting
/// belongs to and every later stage; render() then recomputes only those.
/// A session is used from one thread at a time (the GUI thread or its render
/// thread); render() can be cancelled through its stop token.
class DevelopSession {
 public:
  explicit DevelopSession(io::RawImage raw, std::size_t threads = ThreadPool::hardware_threads());
  ~DevelopSession();

  DevelopSession(const DevelopSession&) = delete;
  DevelopSession& operator=(const DevelopSession&) = delete;
  DevelopSession(DevelopSession&&) = delete;
  DevelopSession& operator=(DevelopSession&&) = delete;

  void set_white_balance(const pipeline::WhiteBalanceSetting& setting);
  void set_exposure(double ev);
  void set_contrast(double contrast);
  /// Replaces every setting at once (one invalidation).
  void set_settings(const pipeline::DevelopSettings& settings);
  [[nodiscard]] const pipeline::DevelopSettings& settings() const noexcept;

  void set_thread_count(std::size_t threads);
  [[nodiscard]] std::size_t thread_count() const noexcept;
  void set_tile_size(std::size_t tile_size) noexcept;

  /// Renders (or returns the cached result). The image is shared with the
  /// cache and stays valid after later renders.
  [[nodiscard]] std::expected<std::shared_ptr<const pipeline::RgbImage>, RenderError> render(std::stop_token stop = {});

  /// How many times each stage has been computed (for tests and the GUI).
  struct Statistics {
    std::size_t black_level_runs = 0;
    std::size_t demosaic_runs = 0;
    std::size_t point_runs = 0;
    std::size_t orientation_runs = 0;  // the geometry stage
  };
  [[nodiscard]] Statistics statistics() const noexcept;

  /// Stage times of the last render() call.
  [[nodiscard]] const std::vector<StageTiming>& last_profile() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace rawdev::engine
