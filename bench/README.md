# bench

Benchmarki Google Benchmark. Budowane z opcją `-DRAWDEV_BUILD_BENCHMARKS=ON` (domyślnie włączona, CI ich nie
uruchamia). Wyniki mają sens tylko w buildzie Release:

```bash
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
build/windows-msvc-release/bench/rawdev_bench --benchmark_counters_tabular=true
```

`BM_DevelopTiled/N`: cały potok (czerń, demozaikowanie, operacje punktowe) na syntetycznej klatce 24 Mpx przy N
wątkach puli.
