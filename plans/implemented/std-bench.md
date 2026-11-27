# Benchmarks — Implementation Plan

## Overview

A benchmark is a function marked `[[bench]]` in a test file, under `[[test]]`'s rules. `cove test --bench` runs the benchmarks instead of the tests: in the release profile, one at a time, with no timeout, and it prints what each one prints. A new module, `std::bench` (`lib/std/bench.cove`), does the measuring. It calibrates an iteration count, takes 21 samples, and prints one line per variant with the median time per iteration and its spread. It can also compare two variants with their samples interleaved. Its `keep` stops the optimizer from removing the measured work (user decisions, 2026-11-26).

The compiler side reuses `cove test` whole. `[[bench]]` functions go into the same list and the same generated table as tests ([src/sema/tests.cpp:91](../src/sema/tests.cpp#L91), [src/backend/emit_c.cpp:941](../src/backend/emit_c.cpp#L941)). The runner chooses which kind to run ([src/project/test_runner.cpp:169](../src/project/test_runner.cpp#L169)). `--bench` sets the release profile, one job, no timeout, and shows the output of benchmarks that pass ([src/main.cpp:509](../src/main.cpp#L509)). The generated C, the generated `main` and `std::test` do not change.

**Budget: at most 30 lines of code in `src/`**, not counting blank lines and comments (about 50 lines in total), **and at most 105 lines of code in `lib/std/bench.cove`** (about 170 in total). A prototype of the module came to 88 lines of code and gave stable numbers on gcc 13 and clang 18.[^prototype] The report's estimate was 60 to 100 lines in `src/` and 150 to 250 in Cove. This plan stays below both because it adds no new file kind, no list of its own and no runner of its own.

---

## Architecture Decisions

### `[[bench]]` follows `[[test]]` everywhere

The precedent is `[[test]]` itself: `collect_tests` checks the attribute and records the function ([src/sema/tests.cpp:91](../src/sema/tests.cpp#L91)), `emit_test_main` lists it ([src/backend/emit_c.cpp:953](../src/backend/emit_c.cpp#L953)), and `select_tests` and `run_tests` run it ([src/project/test_runner.cpp:169](../src/project/test_runner.cpp#L169)). `[[bench]]` takes the same path with three small changes:

- `check_symbol` accepts either attribute and reports the one it found by name.
- Benchmarks join `Program::tests`, so the generated table lists them and an executable runs either kind by name.
- `select_tests` takes a flag that picks one kind. `is_bench(sym)` reads the attribute again to tell the two kinds apart.[^one-list]

A function marked both `[[test]]` and `[[bench]]` is a benchmark only.[^both]

### A benchmark is `void name()`, and it writes its own loop

A benchmark has a test's shape, with no parameters. The benchmark writes the timed loop itself, around calls of `Bench::next()`:

```cove
bench::Bench b = bench::start("find 4 KiB");

for (size_t n = b.next(); n > 0; n = b.next()) {
    for (size_t i = 0; i < n; i++) {
        bench::keep(text);
        size_t at = find::find_byte(text, sizeof(text), 'x');
        bench::keep(&at);
    }
}
```

`next()` ends the sample that is running, if one is, and starts the next one. It returns how many iterations to run, or 0 when it has printed the result. The measured code sits in the caller's own loop, so the C compiler can inline it.[^loop-shape]

### Two variants are compared in one loop, sample by sample

`bench::compare("portable", "sse2")` makes a `Bench` with two variants. `next()` switches between them on every sample, and `b.variant()` says which one the next sample is for (0 or 1). The benchmark branches once per sample, outside the inner loop. Both variants use the same iteration count, so the two medians compare directly.[^interleave]

### Calibration doubles the count until one sample takes 10 ms

The count starts at 1 and doubles after every sample until a sample takes at least `SAMPLE_NS` (10 ms). That count is then kept. Those calibration samples are thrown away, which also warms up the caches and the CPU's clock speed. Then 21 samples are measured per variant. In a comparison, the first variant to reach 10 ms fixes the count, so the faster variant takes shorter samples.[^first-wins]

| Time per iteration | Calibration | Count kept | One sample |
|---|---|---|---|
| 38 ns | 1, 2, 4, … 262144 (9.96 ms, short of 10 ms), 524288 | 524288 | about 19.9 ms |
| 2 ms | 1, 2, 4 (8 ms), 8 | 8 | about 16 ms |
| 50 ms | 1 | 1 | about 50 ms |
| work removed by the optimizer | doubles up to 2^40, the cap | 2^40 | about 0 |

If the count reaches 2^40 (`ITERATION_BITS`), calibration stops. A real loop cannot run that many iterations in 10 ms, so `std::bench` prints a "no time" line in place of the numbers.[^cap]

### The result is the median, with half the interquartile range as its spread

Each variant's 21 per-iteration times are sorted. The median is the middle one, `s[10]`. The spread is half the distance between the first and third quartiles, `s[5]` and `s[15]`, as a percentage of the median. A single outlier moves neither value.[^spread]

| Sorted samples (ns) | Median | Spread |
|---|---|---|
| `s[5]` = 36.9, `s[10]` = 37.2, `s[15]` = 37.8, `s[20]` = 55.0 (one slow sample) | 37.2 | (37.8 − 36.9) / 2 / 37.2 = `±1.2%` |

### One line per variant

```text
fnv 64                          37.23 ns/op  ±1.3%
fnv                             36.23 ns/op  ±1.0%
sum                              5.90 ns/op  ±1.1%  0.163x fnv
removed                  no time: the compiler removed the work; pass its inputs and results to bench::keep
```

- A measured variant prints `printf("%-24s %12.2f ns/op  ±%.1f%%", name, median, spread)`.
- The second variant of a comparison adds `printf("  %.3gx %s", median / first_median, first_name)`, its median as a multiple of the first variant's: 5.90 / 36.23 = 0.163.
- A variant whose count reached the cap prints the "no time" line.
- Times are always in nanoseconds.

### `keep` is a store to a `volatile` pointer, then a signal fence

`keep(p)` stores `p` in the exported `const void *volatile sink`, then calls `__atomic_signal_fence(__ATOMIC_SEQ_CST)`. After that call the compiler must assume that whatever `p` points to was both read and changed. So `keep(&result)` keeps the work that produced `result`, and `keep(input)` stops the compiler from computing the work once and reusing it. `keep` is `inline`. A test file's call therefore costs one store and emits no instruction for the fence.[^keep]

### The clock is C11's `timespec_get` with `TIME_UTC`

`now_ns()` reads `timespec_get(&t, TIME_UTC)` through `std::libc::time`, which gives nanoseconds. Under `-std=c2x`, glibc hides `clock_gettime` and `CLOCK_MONOTONIC`, and a std module cannot define the feature macro that would show them.[^clock]

### `--bench` sets the release profile in the option parser

`--bench` sets `Options::bench` and also `Options::release`. So `selected_profile`, the `build/release-test` directory, its lock and `mocks.hooks = !opts.release` all follow without other changes. `--release --bench` means the same as `--bench`. A benchmark that calls `test::mock` is therefore skipped, as every mock is under `--release`.[^release]

### The runner: one job, no timeout, output shown

`test_project` passes `run_tests` a job count of 1 under `--bench`. Its timeout is `--timeout` when given, else `std::numeric_limits<unsigned>::max()`. A new flag `show_output` makes `report_test` print the output of a benchmark that passed too. `-j N` still sets how many C files compile at once.[^runner]

### What stays as it is

- Plain `cove test` builds the benchmarks, so they must compile, but it does not run them. A project whose test files hold only benchmarks gets `no [[test]] functions found` from plain `cove test`, as it does today.
- `--filter` selects among the benchmarks by the same rule as among tests.
- Benchmarks are code of the test file, so the test files' `-Wconversion` rule applies to them (spec 7.8).
- The warning "this test file has no [[test]] function" is not given for a file that holds only benchmarks, since they are in `Program::tests`. Its text does not change.

---

## Public API

### Command line

```text
cove test [--release] [--bench] [--filter TEXT] [--timeout N] [-j N] [--cc CMD] [--cflag FLAG] [--c-visibility V] [-Werror]
  --bench           test: run the [[bench]] functions instead, release profile, one at a time, no timeout
```

### Attribute

```cove
[[bench]] void name() { … }   // in a *_test.cove file, at file scope, exported, with a body, no type parameters
```

### `std::bench` (`lib/std/bench.cove`)

```cove
export import std::libc::stddef { size_t };

/** A measurement of one variant, or a comparison of two; made by start or compare. */
struct Bench {
    const char *_names[VARIANTS_MAX];
    int _variants;              // 1 or 2
    int _variant;               // the variant of the running sample; -1 before the first
    bool _calibrating;
    int _taken;                 // samples measured so far, of SAMPLES * _variants
    size_t _n;                  // iterations per sample
    int64_t _start;             // when the running sample started, in ns
    double _times[VARIANTS_MAX][SAMPLES];   // ns per iteration of each measured sample
}

Bench start(const char *name);
Bench compare(const char *first, const char *second);

impl Bench {
    [[gnu::noinline]] size_t next();
    int variant() const;
}

inline void keep(const void *p);

/** Where keep stores its pointer; exported only for keep's inline copy. */
const void *volatile sink;
```

`std::bench` imports `std::libc::io` (`printf`), `std::libc::stdlib` (`qsort`), `std::libc::time` (`timespec_get`, `TIME_UTC`) and `std::libc::stdint` (`int64_t`), and passes on `size_t` alone, as `std::test` does.

---

## Internal Structure

The constants, each with a comment that says why it has its value:

```cove
enum {
    SAMPLES = 21,               // measured samples per variant: odd, so the median is one sample; quartiles at 5 and 15
    VARIANTS_MAX = 2,           // compare takes two
    SAMPLE_NS = 10000000,       // 10 ms: far above the clock's resolution, and a comparison still takes about 0.5 s
    ITERATION_BITS = 40,        // calibration stops at 2^40 iterations, which no real loop runs in 10 ms
};
```

Write the enum in place of `constexpr`: clang 18 does not accept `constexpr` in C, and an exported `constexpr` object does not compile.[^prototype] `start` and `compare` return a compound literal with `._calibrating = true`, `._n = 1` and `._variant = -1`.

`next()` is the only method with logic:

```cove
[[gnu::noinline]] size_t next() {
    int64_t end = now_ns();
    int total = SAMPLES * self._variants;

    if (self._taken == total) {
        return 0;    // printed already: a call after the end does nothing
    }

    if (self._variant >= 0) {
        int64_t elapsed = end - self._start;

        if (!self._calibrating) {
            self._times[self._variant][self._taken / self._variants] = (double)elapsed / (double)self._n;
            self._taken++;
        } else if (elapsed >= SAMPLE_NS || self._n >> ITERATION_BITS != 0) {
            self._calibrating = false;
        } else {
            self._n *= 2;
        }
    }

    if (self._taken == total) {
        print_result(self);

        return 0;
    }

    self._variant = (self._variant + 1) % self._variants;
    self._start = now_ns();

    return self._n;
}
```

The variants take turns from the first sample on, through calibration and measuring alike. So the measured samples alternate strictly, and `_taken / _variants` gives each variant exactly `SAMPLES` slots, whichever variant measures first. For example, if measuring starts with variant 1, `_taken` 0 fills slot 0 of variant 1, `_taken` 1 fills slot 0 of variant 0, and `_taken` 41 fills slot 20 of variant 0.

The static helpers:

- `int64_t now_ns()`: `timespec_get(&t, TIME_UTC)`, cast to `(void)`, then `(int64_t)t.tv_sec * 1000000000 + t.tv_nsec`.
- `int by_value(const void *a, const void *b)`: the `qsort` compare of two `double`s, `(x > y) - (x < y)`.
- `(double, double) median_and_spread(double *times)`: sorts `times` with `qsort`, then returns `times[SAMPLES / 2]` and `median > 0 ? (times[3 * SAMPLES / 4] - times[SAMPLES / 4]) / 2 / median * 100 : 0`.
- `void print_result(Bench *b)`: one line per variant, as "One line per variant" above specifies. When `b._n >> ITERATION_BITS != 0`, every variant prints the "no time" line.

`keep`:

```cove
inline void keep(const void *p) {
    sink = p;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}
```

---

## Ordered Implementation Steps

1. **Attribute.** In [src/parse/ast.cpp:37](../src/parse/ast.cpp#L37), add `attr.name == "bench"` to `is_cove_attribute`, so the attribute never reaches the C. Check: `grep -n '"bench"' src/parse/ast.cpp` shows one match.

2. **Collection.** In [src/sema/tests.cpp](../src/sema/tests.cpp):
    - `test_attribute(const Symbol &sym)` (line 22) becomes `test_attribute(const Symbol &sym, std::string_view name)` and looks up `name` in place of `"test"`. Update its doc comment.
    - In `check_symbol` (line 91), look up `"test"`, then `"bench"` when there is no `[[test]]`. The error at line 100 begins `"[[" + attr->name + "]] marks an exported function …"`, with the rest of the text unchanged.
    - Add `bool is_bench(const Symbol &sym)` after `test_name` (line 171): `return test_attribute(sym, "bench") != nullptr;`.
    - In [src/sema/tests.h](../src/sema/tests.h), declare `is_bench` with the doc comment `/** Whether a function of `Program::tests` is a benchmark: it has `[[bench]]` (spec 7.8). */`, and change `collect_tests`' comment to say that `program.tests` holds the benchmarks too.

    Check: `make` builds, and `grep -n 'test_attribute(sym)' src/sema/tests.cpp` shows no match.

3. **Selection and output.** In [src/project/test_runner.cpp](../src/project/test_runner.cpp) and [src/project/test_runner.h](../src/project/test_runner.h):
    - `select_tests(program, filter)` (line 169) gets a third parameter, `bool benches`. Its loop first skips each symbol with `is_bench(*test) != benches`, before the exact-name test. Its doc comment says that it selects among the benchmarks when `benches` is set.
    - `run_tests(exe, tests, jobs, timeout)` (line 187) gets a fifth parameter, `bool show_output`, and passes it to `report_test` (line 230). `report_test` (line 84) gets it too, and line 103 becomes `if ((!passed || show_output) && !output.empty())`. Update both doc comments.

    Check: `make` builds once step 4 updates the callers.

4. **Driver.** In [src/main.cpp](../src/main.cpp):
    - `Options` (line 112): add `bool bench = false;` beside `filter` and `timeout`, and extend their comment to "`cove test`'s --bench, --filter, and its --timeout …".
    - `parse_options` (line 212): beside `--release`, `else if (arg == "--bench") { opts.bench = true; opts.release = true; }`, with one comment line saying that benchmarks run optimized.
    - `check_mode_options` (line 240): the condition adds `|| opts.bench`. The message becomes `'--filter', '--timeout' and '--bench' belong to 'cove test'`.
    - `test_project` (line 509):
        - Call `cove::select_tests(program, opts.filter, opts.bench)`.
        - When the selection is empty, let `kind` be `opts.bench ? "bench" : "test"`. With no function of that kind at all, which `cove::select_tests(program, "", opts.bench).empty()` tells, report `no [[<kind>]] functions found`. Otherwise report `no <kind> matches '<filter>'`.
        - The timeout is `opts.timeout != 0 ? opts.timeout : opts.bench ? std::numeric_limits<unsigned>::max() : cove::DEFAULT_TEST_TIMEOUT`. Add a comment saying that the largest value means no limit and that `run_tests` keeps the child's alarm from wrapping.
        - Call `cove::run_tests(exe, tests, opts.bench ? 1 : opts.jobs, timeout, opts.bench)`.
    - `USAGE` (line 33): add `[--bench]` after `[--release]` in the `cove test` line, and the option line from Public API after `--timeout N`.

    Check: `make` builds and clang-tidy passes. Count the change: `git diff --stat src/` and the code lines in it must stay within 30.

5. **`std::bench`.** Create `lib/std/bench.cove` with the license header, then a header comment: `// std::bench: measuring the time of code in a [[bench]] function, which cove test --bench runs; see the standard library reference, docs/std/bench.md in the Cove repository.` Then add the Public API and the Internal Structure above. Give every function a doc comment. Check: `grep -cv '^\s*$\|^\s*//' lib/std/bench.cove` prints at most 105.

6. **std's tests.** Create `tests/std/source/bench_test.cove` and add one benchmark to `tests/std/source/text/utf8_test.cove`. The tests are listed under Expected Behaviour (B1 to B3). Check: `cd tests/std && ../../build/debug_checked/cove test --filter bench_test` gives `2 passed, 0 failed, 0 skipped`, and `cove test --bench` in `tests/std` prints a `validate 4 KiB ascii` line.

7. **Project test.** Create `tests/project/test_bench.sh` (Expected Behaviour, R1 to R11). Check: `make test` passes.

8. **Documents.** Make every change listed under Documentation Impact. Check: `make test` (the `cove` blocks of `docs/std/bench.md` compile) and `make docs` (the new nav entry and the links).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/sema/tests.h` |
| Modify | `src/project/test_runner.cpp` |
| Modify | `src/project/test_runner.h` |
| Modify | `src/main.cpp` |
| Create | `lib/std/bench.cove` |
| Create | `tests/std/source/bench_test.cove` |
| Modify | `tests/std/source/text/utf8_test.cove` |
| Create | `tests/project/test_bench.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Create | `docs/std/bench.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/test.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

### `std::bench` (tests/std, unit-testable)

`tests/std/source/bench_test.cove` imports `std::bench` and `std::test`. Each measured loop body is `for (size_t i = 0; i < n; i++) { bench::keep(&i); }`.

- **B1 `start_measures_to_the_end`.** A `start("empty")` loop ends. At least 21 of the counts `next()` returned are equal to the last one, since the measured samples share the calibrated count. After the loop, `b.next()` returns 0 again: `test::equal<size_t>(b.next(), 0)`.
- **B2 `compare_alternates`.** In a `compare("a", "b")` loop, `b.variant()` is 0, 1, 0, 1, … from the first sample to the last, with no repeat.
- **B3 the seed benchmark.** In `utf8_test.cove`, `[[bench]] void validates_4_kib_of_ascii()` fills a `static char text[4096]` with `'a'`, then measures `start("validate 4 KiB ascii")` with `bench::keep(text); _, bool ok = utf8::validate((Str){ text, sizeof(text) }); bench::keep(&ok);` per iteration. Plain `cove test` builds it in all three runs of `tests/run.sh` but does not count or run it, so each run still runs as many tests as the debug run.

### Runner (tests/project/test_bench.sh, unit-testable)

The script writes `source/sum.cove`, `uint64_t sum(const uint8_t *p, size_t n)`, the sum of the bytes, and `source/sum_test.cove`, which holds a `static uint8_t data[64]` and, in this order:

- `[[test]] void sums()`, which checks `sum::sum(data, 0) == 0`;
- `[[bench]] void sum_64()`, `start("sum 64")` over `sum::sum(data, 64)`, with `keep` on the input and the result;
- `[[bench]] void sum_against_xor()`, `compare("sum", "xor")`, the second a byte-wise xor written in the test file;
- `[[bench]] void removed()`, `start("removed")` with an empty inner loop;
- `[[bench]] void mocks()`, which calls `test::mock(sum::sum, fake)` first.

| Case | Command | Result |
|---|---|---|
| R1 | `cove test --bench` with the strict flags, for gcc and clang where they accept C23 | in source order: `ok   sum_test::sum_64 (<n> ms)`, then a line matching `^sum 64 +[0-9]+\.[0-9]{2} ns/op  ±[0-9]+\.[0-9]%$`; `ok   sum_test::sum_against_xor …`, then a `sum` line and a `xor` line ending `x sum`; `ok   sum_test::removed …`, then `removed` followed by `no time: the compiler removed the work`; `skip sum_test::mocks`; last line `3 passed, 0 failed, 1 skipped`; `build/release-test/` exists |
| R2 | `cove test` | last line `1 passed, 0 failed, 0 skipped`, and no `ns/op` in the output |
| R3 | `cove test --bench --filter xor` | only `sum_test::sum_against_xor` runs: `1 passed, 0 failed, 0 skipped` |
| R4 | `cove test --release --bench --filter sum_test::sum_64` | the exact name alone: `1 passed, 0 failed, 0 skipped` |
| R5 | `build/debug-test/app sum_test::sum_64`, after R2 | exit status 0, prints a `sum 64` line (unoptimized numbers) |
| R6 | `cove test --bench --filter nothing` | fails: `no bench matches 'nothing'` |
| R7 | `cove build --bench` | fails: `'--filter', '--timeout' and '--bench' belong to 'cove test'` |
| R8 | a project whose only test file holds `[[test]] void t() {}` | `cove test --bench` fails: `no [[bench]] functions found` |
| R9 | a project whose only test file holds `[[test]] [[bench]] void both() {}` | `cove test -Werror` fails with `no [[test]] functions found` and no "has no [[test]] function" warning; `cove test --bench` gives `1 passed, 0 failed, 0 skipped` |
| R10 | `[[bench]] void b(int x) { (void)x; }` in a test file; `[[bench]] void b() {}` in a plain file given to `cove emit` | both fail: `[[bench]] marks an exported function` |
| R11 | then `source/slow_test.cove` with a benchmark that loops forever, calling `bench::keep` | `cove test --bench --filter slow_test --timeout 1` prints `timed out after 1 s` and fails |

### Manual checks

- **M1 no default timeout.** A benchmark that runs 12 s passes under `cove test --bench`. It is too slow for `make test`. The code path is the `std::numeric_limits<unsigned>::max()` default, and the existing test of `--timeout 4294967292` covers the alarm.
- **M2 stable numbers.** Run the `docs/std/bench.md` example three times with gcc and clang. Each median should stay within a few percent from run to run, as the prototype's did (36.6 to 37.5 ns for FNV-1a over 64 bytes).[^prototype]

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`: all existing tests, B1 to B3, R1 to R11, the `cove` blocks of the documents, and `mkdocs build --strict` when MkDocs is installed.
- Plain `cove test` behaves as before: `tests/project/test_cove_test.sh` and `test_mocks.sh` pass unchanged, with the same totals.
- Budget: `git diff main --numstat -- src/` minus blank and comment lines is at most 30. `lib/std/bench.cove` has at most 105 lines of code.
- `grep -rn 'no \[\[test\]\] functions found' src/` shows no match: the message is now built from `kind`.
- M1 and M2 by hand.

---

## Documentation Impact

- **`docs/spec.md`, 7.8 Tests** (line 822):
    - After the first bullet, add: "A benchmark is a function marked `[[bench]]`, under `[[test]]`'s rules. A test build holds both; `cove test` runs the tests, and `cove test --bench` the benchmarks ([Building Cove programs](build.md#benchmarks)). A function marked both is a benchmark."
    - The second bullet becomes "`[[test]]` and `[[bench]]` are consumed by Cove and change nothing about the function."
- **`docs/build.md`:**
    - Commands table (line 120): add a row `| cove test --bench | build the tests of source/ in release and run their benchmarks | error |`.
    - Options table (after line 137): add `| --bench | cove test only: run the [[bench]] functions instead of the tests, with the release profile, one at a time, with no timeout unless --timeout gives one, and print what each prints |`.
    - New section `## Benchmarks` after Testing (before line 212). It says:
        - which build `--bench` uses (`build/release-test/`, mocks skipped, `asserts` off);
        - that the benchmarks run one at a time in source order, each in its own process, as `ok   <name> (<ms> ms)` followed by its lines;
        - that there is no default timeout;
        - that `-j N` sets only the C compile;
        - that `--filter` selects as for tests;
        - that a debug or release executable runs one benchmark by name;
        - to run on a quiet machine, and to set `-march` flags in the profile's `cflags` when comparing instruction sets.

        It links [std::bench](std/bench.md).
- **`docs/std/bench.md`** (new):
    - a short intro;
    - the `find.cove` and `find_test.cove` whole-file example (`find_byte` against `memchr` in a comparison, plus a `[[test]]`), and a `console` block of its output from one machine;
    - a table of `start`, `compare`, `next`, `variant` and `keep`;
    - "How it measures": calibration, 21 samples, the median and spread, interleaving and the clock;
    - "Writing a benchmark": keep inputs and results; put setup before the loop; anything between two `next()` calls is timed;
    - Limits: the wall clock is `TIME_UTC`; two variants at most; no significance test; nanoseconds per iteration only; a call after the end returns 0;
    - a note that `sink` is exported only for `keep`'s inline copy.
- **`docs/std/README.md`**: after the `std::test` line, add "- [`std::bench`](bench.md), measuring for `[[bench]]` functions, which `cove test --bench` runs: calibration, the median of 21 samples and its spread, two variants compared sample by sample, and `keep`."
- **`docs/std/test.md`**: in the intro, add "A `[[bench]]` function in the same files is a benchmark, which `cove test --bench` runs with [`std::bench`](bench.md)."
- **`mkdocs.yml`**: add `- std/bench.md` after `- std/test.md` (line 75).
- **`README.md`** line 74: after "run by `cove test`", add ", and benchmarks beside them, run by `cove test --bench`". Line 75: add `std::bench` before `std::test`.
- **`docs/rationale.md`**: add a section `## Benchmarks` between Mocks and The standard library (line 789), with the usual parts:
    - What: `[[bench]]` in test files, run by `cove test --bench`.
    - Cove beside its generated C: the loop, `std__bench__Bench__next(&b)` and `std__bench__keep__inline__(&at)`, and `keep`'s copy from `std__bench.cove.h`.
    - Why: the tool std's performance decisions rest on; the measured code inlines; drift hits both variants alike.
    - Cost: nothing in other builds; a store per `keep`; about 0.25 s per variant.
    - Not chosen: a `cove bench` command with `*_bench.cove` files; a convention on plain `cove test`; a function-pointer body; an `asm` barrier.

    Line 791's list of std modules gets `std::bench`.
- **`docs/tour.md`** after line 770: one paragraph saying that a `[[bench]]` function in the same file is a benchmark, run by `cove test --bench`, with a link to [std::bench](std/bench.md).
- **`docs/from-c.md`** C-patterns table, after the Mocks row (line 175): `| A timing loop with clock_gettime, best-of-N repetitions and a volatile sink | [[bench]] with std::bench, run by cove test --bench | [Benchmarks](rationale.md#benchmarks) |`.
- **`CLAUDE.md`**:
    - Architecture item 8 gets a sentence: `[[bench]]` follows `[[test]]`'s checks and shares `Program::tests` (`is_bench`); `cove test --bench` sets `Options::release`, selects benchmarks (`select_tests`' `benches`), runs them one at a time with no timeout and shows their output (`run_tests`' `show_output`); `std::bench` is `lib/std/bench.cove`.
    - A Decisions entry "Benchmarks (user decisions, 2026-11-26)" with the user's choices, then "Plan choices, not the user's and open to change":
        - the `next()` loop;
        - 21 samples of at least 10 ms and the 2^40 cap;
        - the interquartile spread;
        - the first variant to 10 ms fixing the count;
        - `TIME_UTC`;
        - `keep(const void *)` with `__atomic_signal_fence`;
        - both attributes meaning a benchmark;
        - only-benchmark projects failing plain `cove test`.
- **`NOTES.md`**: a Status table row after the mocks row (line 40): `| Benchmarks: [[bench]], std::bench, cove test --bench | [std-bench.md](plans/implemented/std-bench.md) | feature/std-bench |`.
- **`ROADMAP.md`** line 168: "A benchmark harness, …" gets "Done: `std::bench` and `cove test --bench` (`plans/implemented/std-bench.md`)."

---

## Potential Challenges

- **LTO inlines `next()` into the timed loop.** The release profile links with `-flto=auto`. `[[gnu::noinline]]` keeps `next()` out of line, so its code does not change how the measured loop is laid out.
- **`[[bench]]` printed into the C.** If step 1 is missed, gcc warns about an unknown attribute and `-Werror` fails every build. R1 catches it.
- **A body with state that grows**, such as pushes into one `Vec` across samples, measures more than it intends. `docs/std/bench.md` says that the code between two `next()` calls is timed, and that setup goes before the loop.
- **tests/std takes longer.** B1 and B2 run about 0.25 s and 0.5 s per run of the three. That is acceptable beside the existing suite.
- **The main tree's uncommitted edits.** Today's `CLAUDE.md` ("SIMD in std") and `ROADMAP.md` edits are not on `main`. Commit them before branching, or merge their lines by hand when editing those files.

---

## Critical Files

- [src/sema/tests.cpp](../src/sema/tests.cpp): `test_attribute`, `check_symbol` and `collect_tests`, the precedent for the attribute.
- [src/project/test_runner.cpp](../src/project/test_runner.cpp): `select_tests`, `run_tests` and `report_test`.
- [src/main.cpp](../src/main.cpp): `Options`, `parse_options`, `check_mode_options` and `test_project`.
- [lib/std/test.cove](../lib/std/test.cove): the style of a std module that test files call, and `run`, which runs a benchmark exactly like a test.
- [tests/project/test_cove_test.sh](../tests/project/test_cove_test.sh): the compiler loop, the strict flags and the `case_fails` helper that `test_bench.sh` copies.
- [docs/std/test.md](../docs/std/test.md) and [docs/build.md](../docs/build.md) (Testing): the shape of the new page and section.

---

## Non-Goals

- **More than two variants in one comparison.** The user asked for two. Three implementations can be compared in pairs.
- **A significance test** (Mann-Whitney, bootstrap intervals) or a comparison against a saved earlier run. The spread lets a reader judge, and benchstat-style tools can come later.
- **Throughput units, CPU counters, warnings about frequency scaling, CPU pinning.** The result is nanoseconds per iteration. A benchmark divides by its own byte count if it wants a rate.
- **Settable sample counts or times.** The constants are fixed until a benchmark needs otherwise.
- **Running benchmarks once under plain `cove test` as a smoke test.** They are compiled there, which catches breakage. Running them would cost each test run about 0.25 s per variant.
- **A monotonic clock.** See the clock decision above.
- **std's own benchmarks for the SIMD pass.** That pass adds them to `tests/std`. This plan adds only the seed benchmark of B3.

---

## Notes

[^prototype]: The prototype was `bench.cove`, built as a local module and as a copy of `lib/` with `std/bench.cove` added (`COVE_HOME`). It ran under the strict flags of `tests/run.sh` with gcc 13.3 and clang 18.1.3 on `main` at `c65c208`. FNV-1a over 64 bytes measured 36.6 to 37.5 ns over three runs with each compiler, and the comparison with a byte sum gave 0.16 to 0.18 each time. The research report measured 38.6 ns for the same loop. An empty loop hit the cap and printed the "no time" line. A `[[test]]` that used the module compiled under the test files' `-Wconversion` rule. The prototype also showed that `constexpr` fails twice in a std module: clang 18 rejects `constexpr` in C, and Cove declares an exported `constexpr` object `extern const` in the header, which gcc reports as a conflict. Hence the `enum`. The prototype files are in the session scratchpad and were not kept.

[^one-list]: A separate `Program::benches` list would need its own sorting, its own table rows in `emit_test_main` and its own check in the "no [[test]] function" warning. With one list, the table, the sorting and the warning stay as they are, and the generated executable runs a benchmark by name for a debugger with no change. Reading the attribute again in `is_bench` costs two lookups per selected function, which is nothing.

[^both]: With one list, a function with both attributes is recorded once, and `is_bench` is true for it, so this rule costs no code. Rejecting it would need a condition and a message for a case that no one writes on purpose.

[^loop-shape]: This is the shape of Go 1.24's `for b.Loop() {}`, which runs setup once, except that `next()` is called once per sample rather than once per iteration. So the inner loop is a plain counted loop with no call. Two alternatives were rejected. A function-pointer body, called by `std::bench` per iteration, costs an indirect call of 1 to 2 ns and blocks inlining, so a body of a few nanoseconds would mostly measure the call; Cove has no closures to avoid that. Go's older `b.N` scheme, where the runner calls the benchmark function again with a growing `N`, would need the generated `main` to pass `N` in, and so a benchmark signature different from a test's, and a compiler check for it.

[^interleave]: Two variants measured one after the other see different machine states: turbo budget, temperature, other processes. nanobench added interleaving after two identical workloads measured 38% apart on CI (research report, section 4.1). Switching every sample gives both variants the same drift. One count for both keeps the bookkeeping to one `_n`.

[^first-wins]: Calibrating until both variants reach 10 ms would make the slower variant's samples as long as the ratio between them. At a ratio of 100 that is 1 s per sample and 21 s per comparison. With the first variant to 10 ms fixing the count, the faster variant's samples are shorter, 0.1 ms at a ratio of 100. That is still 100,000 times the clock's resolution, and the median and spread absorb or show the extra noise.

[^cap]: Without a cap, a loop that the optimizer removed would never reach 10 ms, and the count would double until `size_t` wrapped. At 2^40 iterations a sample under 10 ms means under 0.00001 ns per iteration, which no real code reaches. The most common benchmarking mistake is a missing `keep`, so the line names the fix.

[^spread]: The interquartile range ignores the slowest and fastest quarters, where interrupts and page faults land. A standard deviation would let one 55 ns sample triple the reported spread. Half the range, as a percentage of the median, reads as a "±" figure. The prototype gave 1 to 3% for steady loops and showed 6% on a run disturbed by other work. 21 samples make the median and both quartiles single samples, `s[10]`, `s[5]` and `s[15]`.

[^keep]: The research report (section 4.2) measured this form against an `asm volatile` barrier. They were within 1.5% on gcc and clang, and without a barrier clang removed the loop. The fence tells the compiler that a signal handler might run at that point and read or change memory that `sink` lets it reach. That is why the work producing `*p` must be done and `*p` read again afterwards. `__atomic_signal_fence` is a gcc and clang built-in, used directly as `std::string` uses `__builtin_expect`. The other option was `atomic_signal_fence` from `stdatomic.h`, which no `std::libc` topic imports, and the topics are a user decision. `sink` is exported, not static, because an exported `inline` function cannot use a `static` name of its module (spec 7.5). A generic `keep<T>(T value)` was not chosen: it would make each call name a type, `keep<size_t>(at)`, and would only use the value, not mark it as changed.

[^clock]: `clock_gettime` and `CLOCK_MONOTONIC` are declared only under `_POSIX_C_SOURCE`, which `-std=c2x` leaves undefined. The prototype's first attempt failed with "implicit declaration of function 'clock_gettime'". A module cannot define a macro before its headers (NOTES.md, "Macros a header needs first"), and `cove test` adds no flags of its own. C23's `TIME_MONOTONIC` for `timespec_get` is missing from glibc 2.39. `timespec_get(TIME_UTC)` is glibc's `clock_gettime(CLOCK_REALTIME)` through the vDSO, with nanosecond resolution and the same cost. A realtime clock can be adjusted while a benchmark runs: in steady state by a few parts per million, which is far below the spread, and after a large correction by a step or a fast slew, which lands in a few samples that the median ignores and the spread shows. Declaring `clock_gettime` in Cove with Linux's value of `CLOCK_MONOTONIC` was rejected as unportable.

[^release]: `selected_profile`, `test_project`'s directory and the mock switch all read `opts.release`. Setting it once in the parser is one line, where carrying a separate "release or bench" value would touch each reader. `check_mode_options` tests `--bench` with `--filter` and `--timeout`, before the `--release` test, so `cove build --bench` gets the "belong to 'cove test'" message.

[^runner]: Running each benchmark in its own process reuses the runner as it is, and gives every benchmark a fresh process: no heap, cache or allocator state left by an earlier one. One job at a time keeps benchmarks from sharing cores and memory bandwidth. The largest `unsigned` already works as a timeout: `run_tests` takes `std::max(timeout, timeout + ALARM_GRACE)` for the child's alarm, and `test_cove_test.sh` runs `--timeout 4294967292`. `--timeout` still applies under `--bench`, so a benchmark that hangs can be stopped in CI.

---

## Implementation Notes

- **Size of the `src/` change.** Counted without blank and comment lines, the diff adds 42 lines and removes 22, 20 more in all. The plan's 30 was meant as the added count; most of the 43 replace a line they edit (the signatures of `select_tests`, `run_tests`, `report_test` and `test_attribute`, the error texts), and wrapping to 120 columns adds the rest: the second lines of the `run_tests` signatures, and the empty-selection message over three lines. Lines the plan did not list: `#include <climits>` for the timeout's `UINT_MAX`, a local `int jobs = opts.bench ? 1 : opts.jobs;`, so that the `return` stays within 120 columns, and, after the audit, the choice in `check_symbol` that checks a `[[bench(x)]]` beside a `[[test]]`.
- **Size of `lib/std/bench.cove`.** Step 5's check, `grep -cv '^\s*$\|^\s*//'`, also counts the `/** … */` doc comments and prints 115. Without blank and comment lines, the budget's measure, the module has 94 lines of code, 150 in total. After the audit, a variant whose median sample took under 1 µs (`REMOVED_NS`) prints the "no time" line on its own, so a comparison where the compiler removed only one variant's work no longer prints `0.00 ns/op` and an infinite multiple; that check covers the cap too, which replaced the cap's own branch in `print_result`.
- **R1's output** has one line more than the plan lists: `skipped: mocks are off under --release` after `skip sum_test::mocks`, since the runner has always shown a skipped test's output. `test_bench.sh` matches every line of R1's output in order, that one included.
- **R8 to R10's projects** are made by a helper `in_case`, which writes a project whose only test file holds the given text, in place of copying `case_fails` from `test_cove_test.sh`: R9 needs a passing `cove test --bench` in the same project, which `case_fails` cannot run, and `case_fails` copies `limits.cove`, which this script does not have.
- **M1 and M2, by hand.** M1: a benchmark that sleeps 12 s passed under `cove test --bench` (12050 ms). M2: the `docs/std/bench.md` example, run three times per compiler while other builds shared the machine, gave `find_byte` 1628 to 1728 ns and `memchr` 20.3 to 21.3 ns with gcc 13, and 540 to 654 ns and 20.8 to 21.8 ns with clang 18; the clang runs were the noisiest, with spreads up to ±11%.
