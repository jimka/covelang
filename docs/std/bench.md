# std::bench

[The standard library](README.md)

`std::bench` measures how long code takes. A benchmark is an exported `void name()` marked `[[bench]]` in a
`*_test.cove` file, under the rules of a test (spec 7.8), and [`cove test --bench`](../build.md#benchmarks) runs each
optimized, one at a time. The benchmark writes the timed loop itself; `std::bench` chooses how many times it runs,
times it and prints the result.

```cove
// find.cove
import std::libc::stddef;

/** The index of the first byte c in p[0..n], or n if p holds none. */
size_t find_byte(const char *p, size_t n, char c) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] == c) {
            return i;
        }
    }

    return n;
}
```

```cove
// find_test.cove
import find;
import std::bench;
import std::test;
import std::libc::string as cstring;

static char text[4096];    // 4 KiB, a page: long enough that the search outweighs the call

[[test]] void finds_the_first() {
    test::equal<size_t>(find::find_byte("abcb", 4, 'b'), 1);
}

[[bench]] void find_against_memchr() {
    memset(text, 'a', sizeof(text));    // setup, before the loop: not timed
    bench::Bench b = bench::compare("find_byte 4 KiB", "memchr 4 KiB");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        if (b.variant() == 0) {
            for (size_t i = 0; i < n; i++) {
                bench::keep(text);
                size_t at = find::find_byte(text, sizeof(text), 'x');
                bench::keep(&at);
            }
        } else {
            for (size_t i = 0; i < n; i++) {
                bench::keep(text);
                const void *at = memchr(text, 'x', sizeof(text));
                bench::keep(&at);
            }
        }
    }
}
```

`cove test` runs `finds_the_first` and only compiles the benchmark; `cove test --bench` runs the benchmark. When
plan `std-bench` was implemented (2026-11-27), with gcc 13, it printed:

```console
$ cove test --bench
ok   find_test::find_against_memchr (634 ms)
find_byte 4 KiB               1651.95 ns/op  ±1.7%
memchr 4 KiB                    20.10 ns/op  ±4.5%  0.0122x find_byte 4 KiB
1 passed, 0 failed, 0 skipped
```

Each line gives the median time of one iteration of the inner loop, in nanoseconds, and its spread. The second variant
of a comparison adds its median as a multiple of the first's: here `memchr` takes 0.0122 times as long as `find_byte`.

`import std::bench;` gives these names as `bench::name`, and passes on `size_t` unqualified and as `bench::size_t`
(spec 2.2).

| Name | Does |
| --- | --- |
| `start(name)` | a `Bench` that measures one variant, printed as `name` |
| `compare(first, second)` | a `Bench` that measures two variants in turns, sample by sample, the second printed as a multiple of the first |
| `b.next()` | ends the running sample, if one is, and starts the next; returns how many iterations to run, or 0 once it has printed the result |
| `b.variant()` | which variant the next sample is for: 0, or 1 for the second of a comparison |
| `keep(p)` | makes the compiler assume that what `p` points to is read and changed here; inline, one store |

## How it measures

- **Calibration.** Each variant calibrates its own count. Its first sample runs one iteration, and the count doubles
  after every sample until one takes at least 10 ms. Those samples are thrown away, which also warms up the caches and
  the processor's clock; the count is then fixed. A body of 38 ns ends at 524,288 iterations, about 20 ms per sample;
  one of 50 ms stays at one. In a comparison the first variant calibrates, then the second.
- **Samples.** Then 21 samples are taken per variant, each running the fixed count. A variant's result is the median
  of its 21 times per iteration, and its spread half the distance between the first and third quartiles as a
  percentage of the median. A single slow sample, from an interrupt or a page fault, moves neither.
- **Comparisons.** Once both variants are calibrated, they take turns, sample by sample, so drift in the machine's
  speed reaches both alike, each running its own count: a variant 10^6 times faster than the other still takes samples
  of 10 ms.
- **Work the compiler removed.** Calibration stops at 2^40 iterations. A variant whose count reaches it without a
  sample of 10 ms has a loop whose time does not grow with its count, and prints `no time: 2^40 iterations took under
  10 ms, so the compiler removed the work or the loop ignores n; pass its inputs and results to bench::keep` in place
  of its numbers.
- **Samples too short to time.** A variant whose median sample took under 1 µs, though a calibration sample of the
  same count took 10 ms or more, times the clock rather than its loop, and prints `too short to time: a median sample
  of count <n> took <t> ns, though a calibration sample of that count took 10 ms or more`. A slow first iteration does
  that: its one-iteration sample ends calibration at a count of 1.
- In a comparison whose first variant has no time or is too short to time, the second prints no multiple of it.
- **The clock** is C11's `timespec_get` with `TIME_UTC`, which has nanosecond resolution. Under `-std=c2x` glibc
  hides `clock_gettime` and `CLOCK_MONOTONIC`.

## Writing a benchmark

- Pass the inputs and the result of each iteration to `keep`: `keep(text)` stops the compiler from searching once and
  reusing the answer, and `keep(&at)` from dropping a search whose answer nothing reads. `keep` takes a pointer, so
  keep a value by its address.
- Put the setup before the loop. Everything between two calls of `next()` is timed, the inner loop's own counting
  included.
- Branch on `variant()` once per sample, outside the inner loop, as above, so the branch is not timed.
- Keep each iteration the same work: a body that pushes into one `List` across samples measures a longer list each
  time.
- Run on a quiet machine, and set `-march` flags in the release profile's `cflags` to compare instruction sets
  ([Benchmarks](../build.md#benchmarks)).

Limits: the clock is the wall clock, which an adjustment can step during a run; the median ignores a step in a few
samples, and the spread shows it. A comparison takes two variants; compare three in pairs. There is no significance
test, and times are nanoseconds per iteration only: divide by a byte count for a rate. A call of `next()` after the
end returns 0 again.

`sink`, the `const void *volatile` that `keep` stores to, is exported only because `keep`'s inline copy in a test file
names it (spec 7.5); nothing else uses it.
