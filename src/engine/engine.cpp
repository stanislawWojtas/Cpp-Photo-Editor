// Tiled execution of pipeline stages, develop_tiled() and the
// DevelopSession cache. Boost.Signals2 sits behind invalidation_signal.hpp.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <new>
#include <ranges>
#include <stop_token>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "rawdev/engine/clock.hpp"
#include "rawdev/engine/invalidation_signal.hpp"
#include "rawdev/engine/thread_pool.hpp"

// engine.hpp imports the pipeline modules: it comes after every other
// #include (GCC 14 cannot merge headers included after an import).
#include "rawdev/engine/engine.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace rawdev::engine {

std::vector<core::Region> tiles(const TileGrid& grid) {
  return std::views::iota(std::size_t{0}, grid.count()) |
         std::views::transform([&grid](std::size_t index) { return grid.tile(index); }) |
         std::ranges::to<std::vector>();
}

namespace detail {

/// Runs a tileable stage over its whole output, one tile per task. Every
/// tile writes a disjoint region of `out`, so tiles need no locking. Returns
/// false if the stop was requested before all tiles ran.
template <pipeline::TileableStage Stage>
bool run_tiled(const Stage& stage, const typename Stage::Input& in, typename Stage::Output& out,
               const typename Stage::Params& params, ThreadPool& pool, std::size_t tile_size, std::stop_token stop,
               std::size_t& tiles) {
  stage.prepare(in, out, params);
  const auto regions = engine::tiles(TileGrid{stage.output_region(in, params), tile_size});
  tiles = regions.size();
  return pool.parallel_for(
      regions.size(), [&](std::size_t index) { stage.process_region(in, out, params, regions[index]); },
      std::move(stop));
}

/// Runs the optional denoise and sharpen stages of `plan` on `image`.
bool run_filters(const pipeline::FilterPlan& plan, pipeline::RgbImage& image, ThreadPool& pool, std::size_t tile_size,
                 const std::stop_token& stop) {
  std::size_t tiles = 0;
  if (plan.denoise) {
    pipeline::RgbImage out;
    if (!run_tiled(pipeline::BilateralStage{}, image, out, *plan.denoise, pool, tile_size, stop, tiles)) {
      return false;
    }
    image = std::move(out);
  }
  if (plan.sharpen) {
    pipeline::RgbImage out;
    if (!run_tiled(pipeline::UnsharpMaskStage{}, image, out, *plan.sharpen, pool, tile_size, stop, tiles)) {
      return false;
    }
    image = std::move(out);
  }
  return true;
}

/// Runs the geometry stages of `plan` (orientation, straighten, crop) from
/// `in` into `out`; `plan` must not be empty. Returns false if cancelled.
bool run_geometry(const pipeline::GeometryPlan& plan, const pipeline::RgbImage& in, pipeline::RgbImage& out,
                  ThreadPool& pool, std::size_t tile_size, const std::stop_token& stop, std::size_t& tiles) {
  const pipeline::RgbImage* current = &in;  // the first stage reads `in`, the next ones `out`
  const auto step = [&](const auto& stage, const auto& params) {
    pipeline::RgbImage next;
    std::size_t count = 0;
    if (!run_tiled(stage, *current, next, params, pool, tile_size, stop, count)) {
      return false;
    }
    tiles += count;
    out = std::move(next);
    current = &out;
    return true;
  };
  if (plan.orientation != io::Orientation::Normal &&
      !step(pipeline::OrientationStage{}, pipeline::OrientationParams{.orientation = plan.orientation})) {
    return false;
  }
  if (plan.straighten && !step(pipeline::StraightenStage{}, *plan.straighten)) {
    return false;
  }
  return !plan.crop || step(pipeline::CropStage{}, *plan.crop);
}

}  // namespace detail

std::expected<pipeline::RgbImage, RenderError> develop_tiled(const io::RawImage& raw,
                                                             const pipeline::DevelopSettings& settings,
                                                             ThreadPool& pool, const RenderOptions& options,
                                                             std::stop_token stop) {
  using Result = std::expected<pipeline::RgbImage, RenderError>;
  const auto pipeline_error = [](const pipeline::PipelineError& error) {
    return std::unexpected<RenderError>(RenderError{.code = RenderErrorCode::Pipeline, .message = error.message});
  };
  const auto cancelled = [] {
    return std::unexpected<RenderError>(RenderError{.code = RenderErrorCode::Cancelled, .message = "render cancelled"});
  };

  const auto levels = pipeline::black_level_params(raw.metadata);
  if (!levels) {
    return pipeline_error(levels.error());
  }
  const auto points = pipeline::point_params(raw.metadata, settings);
  if (!points) {
    return pipeline_error(points.error());
  }

  try {
    std::size_t tiles = 0;
    pipeline::SensorFrame frame;
    if (!detail::run_tiled(pipeline::BlackLevelStage{}, raw.data, frame, *levels, pool, options.tile_size, stop,
                           tiles)) {
      return cancelled();
    }
    if (settings.remove_hot_pixels) {
      pipeline::SensorFrame cleaned;
      if (!detail::run_tiled(pipeline::HotPixelStage{}, frame, cleaned, {}, pool, options.tile_size, stop, tiles)) {
        return cancelled();
      }
      frame = std::move(cleaned);
    }
    pipeline::RgbImage rgb;
    if (!detail::run_tiled(pipeline::BilinearDemosaicStage{}, frame, rgb, {}, pool, options.tile_size, stop, tiles)) {
      return cancelled();
    }
    frame = pipeline::SensorFrame{};
    if (!detail::run_tiled(pipeline::FusedPointStage{}, rgb, rgb, *points, pool, options.tile_size, stop, tiles)) {
      return cancelled();
    }
    if (!detail::run_filters(pipeline::filter_plan(settings), rgb, pool, options.tile_size, stop)) {
      return cancelled();
    }
    const pipeline::GeometryPlan geometry = pipeline::geometry_plan(raw.metadata, settings);
    if (geometry.empty()) {
      return Result{std::in_place, std::move(rgb)};
    }
    pipeline::RgbImage shaped;
    if (!detail::run_geometry(geometry, rgb, shaped, pool, options.tile_size, stop, tiles)) {
      return cancelled();
    }
    return Result{std::in_place, std::move(shaped)};
  } catch (const std::bad_alloc&) {
    return std::unexpected<RenderError>(
        RenderError{.code = RenderErrorCode::Pipeline, .message = "not enough memory to develop the image"});
  }
}

// ---------------------------------------------------------------------------
// DevelopSession
// ---------------------------------------------------------------------------

struct DevelopSession::Impl {
  io::RawImage raw;
  pipeline::DevelopSettings settings;
  ThreadPool pool;
  std::size_t tile_size = default_tile_size;

  // Cached stage results; empty means "must be recomputed".
  std::unique_ptr<pipeline::SensorFrame> normalised;
  std::unique_ptr<pipeline::RgbImage> demosaiced;
  std::shared_ptr<const pipeline::RgbImage> developed;  // after the fused point stage
  std::shared_ptr<const pipeline::RgbImage> output;     // after orientation

  Statistics statistics;
  StageProfiler profiler;

  /// Emitted by every setter with the first stage its parameter affects
  /// (Boost.Signals2 behind InvalidationSignal).
  InvalidationSignal parameter_changed;

  Impl(io::RawImage image, std::size_t threads) : raw{std::move(image)}, pool{threads} {
    // The cache is a slot of the parameter signal: a setter only announces
    // which stage it affects, the cache drops that stage and the later ones.
    parameter_changed.connect([this](int first) { invalidate_from(static_cast<StageId>(first)); });
  }

  void invalidate_from(StageId first) {
    switch (first) {
      case StageId::BlackLevel:
        normalised.reset();
        [[fallthrough]];
      case StageId::Demosaic:
        demosaiced.reset();
        [[fallthrough]];
      case StageId::PointOps:
        developed.reset();
        [[fallthrough]];
      case StageId::Orientation:
        output.reset();
    }
  }
};

DevelopSession::DevelopSession(io::RawImage raw, std::size_t threads)
    : impl_{std::make_unique<Impl>(std::move(raw), threads)} {}

DevelopSession::~DevelopSession() = default;

void DevelopSession::set_white_balance(const pipeline::WhiteBalanceSetting& setting) {
  impl_->settings.white_balance = setting;
  impl_->parameter_changed.emit(static_cast<int>(StageId::PointOps));
}

void DevelopSession::set_exposure(double ev) {
  impl_->settings.exposure_ev = ev;
  impl_->parameter_changed.emit(static_cast<int>(StageId::PointOps));
}

void DevelopSession::set_settings(const pipeline::DevelopSettings& settings) {
  // Hot-pixel removal runs before demosaicing, the geometry after the point
  // stage; turning or cropping alone keeps the developed pixels.
  if (settings == impl_->settings) {
    return;
  }
  const bool mosaic_changed = settings.remove_hot_pixels != impl_->settings.remove_hot_pixels;
  const bool look_changed = !pipeline::same_look(settings, impl_->settings);
  impl_->settings = settings;
  const StageId first = mosaic_changed ? StageId::BlackLevel : look_changed ? StageId::PointOps : StageId::Orientation;
  impl_->parameter_changed.emit(static_cast<int>(first));
}

void DevelopSession::set_contrast(double contrast) {
  impl_->settings.contrast = contrast;
  impl_->parameter_changed.emit(static_cast<int>(StageId::PointOps));
}

const pipeline::DevelopSettings& DevelopSession::settings() const noexcept {
  return impl_->settings;
}

void DevelopSession::set_thread_count(std::size_t threads) {
  impl_->pool.set_thread_count(threads);
}

std::size_t DevelopSession::thread_count() const noexcept {
  return impl_->pool.thread_count();
}

void DevelopSession::set_tile_size(std::size_t tile_size) noexcept {
  impl_->tile_size = std::max<std::size_t>(tile_size, 1);
}

DevelopSession::Statistics DevelopSession::statistics() const noexcept {
  return impl_->statistics;
}

const std::vector<StageTiming>& DevelopSession::last_profile() const noexcept {
  return impl_->profiler.timings();
}

std::expected<std::shared_ptr<const pipeline::RgbImage>, RenderError> DevelopSession::render(std::stop_token stop) {
  using Result = std::expected<std::shared_ptr<const pipeline::RgbImage>, RenderError>;
  auto& s = *impl_;
  s.profiler.clear();
  const auto cancelled = [] {
    return std::unexpected<RenderError>(RenderError{.code = RenderErrorCode::Cancelled, .message = "render cancelled"});
  };
  const auto pipeline_error = [](const pipeline::PipelineError& error) {
    return std::unexpected<RenderError>(RenderError{.code = RenderErrorCode::Pipeline, .message = error.message});
  };
  const auto cached = [&s](const char* stage) { s.profiler.record(StageTiming{.stage = stage, .cached = true}); };

  try {
    // 1. Black level (once per file).
    if (s.normalised == nullptr) {
      const auto levels = pipeline::black_level_params(s.raw.metadata);
      if (!levels) {
        return pipeline_error(levels.error());
      }
      auto frame = std::make_unique<pipeline::SensorFrame>();
      StageProfiler::Scope timer{s.profiler, "black level"};
      std::size_t tiles = 0;
      if (!detail::run_tiled(pipeline::BlackLevelStage{}, s.raw.data, *frame, *levels, s.pool, s.tile_size, stop,
                             tiles)) {
        return cancelled();
      }
      if (s.settings.remove_hot_pixels) {
        auto cleaned = std::make_unique<pipeline::SensorFrame>();
        if (!detail::run_tiled(pipeline::HotPixelStage{}, *frame, *cleaned, {}, s.pool, s.tile_size, stop, tiles)) {
          return cancelled();
        }
        frame = std::move(cleaned);
      }
      timer.stop(tiles);
      s.normalised = std::move(frame);
      ++s.statistics.black_level_runs;
    } else {
      cached("black level");
    }

    // 2. Demosaicing (once per file: nothing before it depends on settings).
    if (s.demosaiced == nullptr) {
      auto rgb = std::make_unique<pipeline::RgbImage>();
      StageProfiler::Scope timer{s.profiler, "demosaic"};
      std::size_t tiles = 0;
      if (!detail::run_tiled(pipeline::BilinearDemosaicStage{}, *s.normalised, *rgb, {}, s.pool, s.tile_size, stop,
                             tiles)) {
        return cancelled();
      }
      timer.stop(tiles);
      s.demosaiced = std::move(rgb);
      ++s.statistics.demosaic_runs;
    } else {
      cached("demosaic");
    }

    // 3. Fused point operations (white balance, exposure, colour, gamma).
    if (s.developed == nullptr) {
      const auto points = pipeline::point_params(s.raw.metadata, s.settings);
      if (!points) {
        return pipeline_error(points.error());
      }
      auto rgb = std::make_shared<pipeline::RgbImage>();
      StageProfiler::Scope timer{s.profiler, "point ops"};
      std::size_t tiles = 0;
      if (!detail::run_tiled(pipeline::FusedPointStage{}, *s.demosaiced, *rgb, *points, s.pool, s.tile_size, stop,
                             tiles)) {
        return cancelled();
      }
      // Denoise and sharpen run on the point-stage result and are cached with it.
      if (!detail::run_filters(pipeline::filter_plan(s.settings), *rgb, s.pool, s.tile_size, stop)) {
        return cancelled();
      }
      timer.stop(tiles);
      s.developed = std::move(rgb);
      ++s.statistics.point_runs;
    } else {
      cached("point ops");
    }

    // 4. Geometry: orientation (camera + user turns), straightening, crop.
    if (s.output == nullptr) {
      const pipeline::GeometryPlan geometry = pipeline::geometry_plan(s.raw.metadata, s.settings);
      if (geometry.empty()) {
        s.output = s.developed;
      } else {
        auto shaped = std::make_shared<pipeline::RgbImage>();
        StageProfiler::Scope timer{s.profiler, "geometry"};
        std::size_t tiles = 0;
        if (!detail::run_geometry(geometry, *s.developed, *shaped, s.pool, s.tile_size, stop, tiles)) {
          return cancelled();
        }
        timer.stop(tiles);
        s.output = std::move(shaped);
      }
      ++s.statistics.orientation_runs;
    } else {
      cached("geometry");
    }
    return Result{std::in_place, s.output};
  } catch (const std::bad_alloc&) {
    return std::unexpected<RenderError>(
        RenderError{.code = RenderErrorCode::Pipeline, .message = "not enough memory to develop the image"});
  }
}

}  // namespace rawdev::engine
