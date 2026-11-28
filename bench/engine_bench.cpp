// Render throughput of the tiled engine for 1..N threads (Google Benchmark).
//
// Synthetic 24 Mpx Bayer frame (6000 x 4000) with realistic metadata, so the
// benchmark needs no sample files. Each iteration runs the whole pipeline:
// black level, bilinear demosaicing, fused point operations.
//
//   build/<preset>/bench/rawdev_bench --benchmark_counters_tabular=true

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <thread>
#include <utility>

#include "rawdev/engine/thread_pool.hpp"

// engine.hpp imports the pipeline modules: it comes after every other
// #include (GCC 14 cannot merge headers included after an import).
#include "rawdev/engine/engine.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

[[nodiscard]] rawdev::io::RawImage make_raw(std::size_t width, std::size_t height) {
  rawdev::io::RawImage raw;
  raw.metadata.white_level = 16383;
  raw.metadata.black.common = 512;
  raw.metadata.white_balance.as_shot = std::array<float, 4>{2.1F, 1.0F, 1.6F, 1.0F};
  raw.metadata.color.xyz_to_camera = {
      {{0.6722, -0.0635, -0.0963}, {-0.4287, 1.2460, 0.2028}, {-0.0908, 0.2162, 0.5668}}};
  rawdev::io::BayerData bayer{
      .mosaic = rawdev::core::Image<std::uint16_t, 1>(width, height),
      .cfa = rawdev::io::CfaPattern{{rawdev::io::CfaColor::Red, rawdev::io::CfaColor::Green,
                                     rawdev::io::CfaColor::Green2, rawdev::io::CfaColor::Blue}}};
  std::mt19937 rng{1};
  std::uniform_int_distribution<int> value{512, 16383};
  for (auto& v : bayer.mosaic.data()) {
    v = static_cast<std::uint16_t>(value(rng));
  }
  raw.data = std::move(bayer);
  return raw;
}

const rawdev::io::RawImage& frame_24mpx() {
  static const rawdev::io::RawImage raw = make_raw(6000, 4000);
  return raw;
}

void BM_DevelopTiled(benchmark::State& state) {
  const auto& raw = frame_24mpx();
  rawdev::engine::ThreadPool pool{static_cast<std::size_t>(state.range(0))};
  for (auto _ : state) {
    auto image = rawdev::engine::develop_tiled(raw, {}, pool);
    benchmark::DoNotOptimize(image);
  }
  state.counters["Mpx/s"] =
      benchmark::Counter(24.0 * static_cast<double>(state.iterations()), benchmark::Counter::kIsRate);
}

void thread_counts(benchmark::Benchmark* bench) {
  const auto hardware = static_cast<std::int64_t>(std::max(1U, std::thread::hardware_concurrency()));
  for (std::int64_t threads = 1; threads < hardware; threads *= 2) {
    bench->Arg(threads);
  }
  bench->Arg(hardware);
}

BENCHMARK(BM_DevelopTiled)->Apply(thread_counts)->Unit(benchmark::kMillisecond)->UseRealTime()->MinTime(2.0);

}  // namespace

BENCHMARK_MAIN();
