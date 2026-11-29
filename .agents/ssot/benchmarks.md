# Benchmarks

`[[bench]]` in test files, run by `cove test --bench` in the release profile through `std::bench`.

## Decisions

Benchmarks (user decisions, 2026-11-26): a benchmark is a `[[bench]]` function in a test file, under `[[test]]`'s rules; `cove test --bench` runs the benchmarks instead of the tests, in the release profile, one at a time, with no timeout, and prints what each prints; `std::bench` (`lib/std/bench.cove`) calibrates an iteration count, takes 21 samples and prints one line per variant with the median time per iteration and its spread, compares two variants with their samples interleaved, and its `keep` stops the optimizer from removing the measured work.

## Plan choices

Plan choices, not the user's and open to change: the benchmark writes its timed loop around `Bench::next()`, which returns each sample's count and 0 at the end; 21 samples of at least 10 ms, with calibration capped at 2^40 iterations, and a "no time" line for a variant whose median sample took under 1 µs; the spread as half the interquartile range; in a comparison, the first variant to reach 10 ms fixing the count; the clock `timespec_get` with `TIME_UTC`; `keep(const void *)` as a store to an exported `volatile` sink and `__atomic_signal_fence`; a function marked both `[[test]]` and `[[bench]]` being a benchmark; a project whose test files hold only benchmarks failing plain `cove test` with `no [[test]] functions found`.
