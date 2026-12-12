# Benchmarks

A `[[bench]]` function in a test file is a benchmark, which `cove test --bench` runs in the release profile, one at a time, with `std::bench` measuring it. Rules: [spec 7.8](../spec/7-8-tests.md).

```cove
[[bench]] void find_4_kib() {
    bench::Bench b = bench::start("find 4 KiB");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(text);
            size_t at = find::find_byte(text, sizeof(text), 'x');
            bench::keep(&at);
        }
    }
}
```
```c
// generated C, abridged
void find_test__find_4_kib(void) {
    struct std__bench__Bench b = std__bench__start("find 4 KiB");
    for (size_t n = std__bench__Bench__next(&b); n > 0; n = std__bench__Bench__next(&b)) {
        for (size_t i = 0; i < n; i++) {
            std__bench__keep__inline__(find_test__text);
            size_t at = find__find_byte(find_test__text, sizeof (find_test__text), 'x');
            std__bench__keep__inline__(&at);
        }
    }
}
// std__bench.cove.h
[[maybe_unused]] static inline void std__bench__keep__inline__(const void *p) {
    std__bench___sink = p;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}
```

**Why.** std's performance decisions rest on measurements. A benchmark written by hand in C repeats the same timing loop, repetition count and `volatile` sink each time, often with the mistakes that make its numbers meaningless. The benchmark writes its own inner loop, so the measured code inlines into it as it would in a program. The benchmark calls `next()` once per sample, not per iteration. `keep` is a store and a compiler fence, so the work behind its pointer is neither removed nor computed once. Two variants take turns sample by sample, so drift in the machine's speed reaches both alike.

**Cost.** None in other builds. Only `cove test` reads test files and `std::bench`, and it compiles the benchmarks without running them. In a benchmark, each `keep` is one store, and the fence emits no instruction. A variant takes about 0.25 s: 21 samples of at least 10 ms, after the calibration.

**Not chosen.**

- A `cove bench` command with `*_bench.cove` files: a second kind of file, list and runner, where the test files' rules, table and runner serve as they are.
- A convention on plain `cove test`, such as running benchmarks once as tests: each test run would pay about 0.25 s per variant.
- A body passed as a function pointer and called per iteration: an indirect call that blocks inlining, so a body of a few nanoseconds would mostly measure the call.
- An `asm` barrier in `keep`: Cove does not parse `asm`. A signal fence measured within 1.5% of it, with gcc and clang, in the research behind plan `std-bench` (2026-11-27).
