# Std Benchmark Comparisons — Implementation Plan

## Overview

This plan adds benchmarks that compare std with standard C, C++ and Rust implementations doing the same work: 13 works, 54 comparisons, each printed in nanoseconds per operation in one Markdown table. They live in `bench/compare/`, a Cove project of its own, beside a C++ file and a Rust crate that hold the C++ and Rust contenders. `make bench-compare` runs them through `bench/compare/run.py`. It is opt-in, never part of `make test`, and works offline. The results, with the date, commit, machine, tool versions and flags they were measured with, go on a new page, `docs/performance.md`, which the std index, `docs/build.md`'s Benchmarks section and the README link to.

`std::bench` times every contender, std's and the others alike. Each contender is one loop function with the same C signature, written in its own language, that runs the work `n` times; std's loops and the C library's are Cove functions. Cove makes the inputs once and hands them to every loop by pointer, so all sides read the same bytes. `[[test]]` functions check that every contender of a work computes the same answer. Nothing in `lib/std`, `src/` or `tests/` changes.

**Budget:** at most **1,300 lines** by the formula in `## Verification` (non-blank lines that are not comment-only, the `[[test]]` functions left out, Python docstrings counted), estimated at 1,206 ([Addendum: Size estimate](#addendum-size-estimate)). With comments and blank lines, about 1,870. The vendored `rapidhash.h` (568 lines, third-party) is outside it.

---

## Architecture Decisions

### Decisions made by the user (2026-12-05)

- Compare std's speed with standard C/C++ implementations and with Rust's; write this plan after the tier 1 run.
- Vendor the reference `rapidhash.h`, pinned to commit `1ae7842f59f25929a338e5a76e3fa350673e48e1` of github.com/Nicoshev/rapidhash, the commit std's port names ([lib/std/hash.cove:122](../lib/std/hash.cove#L122)), with its MIT notice kept.
- Add Abseil's `absl::flat_hash_map` as a contender; the user installed `libabsl-dev` (20220623.1, Ubuntu's).
- Accept the stand-ins: `zlib-rs` for zlib-ng, `zmij` for `ryu`, and Rust's `Debug` for doubles.
- Add a column with std built at `-O3`, beside the release profile's `-O2`, so the table also compares std at the optimization level of Rust's release profile (`opt-level = 3`); LTO stays on in both. If `-O3` measures clearly better across the table, that is evidence for a later change of the release profile's default, which this plan does not make.
- Add two columns that separate LLVM 20 from LLVM 22, to give concrete data on what the LLVM version alone changes: std compiles with clang 20 and Rust 1.97 with LLVM 22. One column has the Rust contenders built by rustc 1.89.0, whose LLVM is 20.1.7; the other has std compiled by clang 22.1.8 instead of clang 20. The user installed both: the rustup toolchain `1.89`, and clang 22 from apt.llvm.org (`llvm.sh 22`, with `llvm-22-dev` and `LLVMgold.so`).

### A Cove project of its own, timed by `std::bench`

`bench/compare/` is a Cove project with `[[bench]]` functions in `*_test.cove` files, run by `cove test --bench`, like `tests/simdutf`, a project kept apart so that `tests/std` never needs its packages ([tests/simdutf/cove.project:1](../tests/simdutf/cove.project#L1), [tests/run.sh:213](../tests/run.sh#L213)). The benchmarks take the shape of std's own ([tests/std/source/sort_test.cove:328](../tests/std/source/sort_test.cove#L328), [tests/std/source/fmt_test.cove:1151](../tests/std/source/fmt_test.cove#L1151), [tests/std/source/map_test.cove:690](../tests/std/source/map_test.cove#L690)), with the same inputs where those exist. One measuring method times every language.[^one-clock]

### Every contender is a loop function

Every contender is a function `void name(Inputs *in, size_t n)` that runs `n` iterations of its work and writes its last answer into `in`. `foreign.h` declares the type as `Loop`. The function is written in the contender's language:

- std's loops and the C library's are Cove functions in the test files;
- C++'s are `extern "C"` functions in `bench/compare/cxx/compare.cpp`;
- Rust's are `#[no_mangle] extern "C"` functions in `bench/compare/rust/src/lib.rs`.

One driver, `harness::measure(first, std_loop, second, other)`, compares two loops with `bench::compare` and calls the right one once per sample with the sample's count. The call through a function pointer then happens once per sample of 10 ms or more, never per iteration, and the work inlines into its loop in its own language.[^loop-per-call] The prototype checked this design: a Cove function passes as a `Loop`, `in.result` works through the pointer, and the Rust and C++ archives link into `cove test --bench` ([Addendum: Prototype](#addendum-prototype)).

### Pairs, std against each contender

Each comparison is std against one contender, with their samples interleaved. A work with four contenders makes four pairs, and std is measured anew in each one. `std::bench` compares two variants at a time, and its documentation says to compare more in pairs ([docs/std/bench.md](../docs/std/bench.md), Limits).[^pairs]

### Inputs made once in Cove and shared by pointer

`harness::prepare()` fills static arrays from fixed generators and points the fields of one `Inputs` struct, declared in `foreign.h`, at them. Every loop reads its inputs through that struct, so all sides read the same bytes. A benchmark sets the struct's *case fields* before each comparison: which 64 KiB text, which needle, hits or misses, how many bytes to hash, and the contender's built map. Each benchmark runs in its own process, so `prepare()` runs once per process, and its generators give the same inputs on every run.

### Every loop keeps its values the way `std::bench::keep` does

Every loop passes its inputs and its result to a `keep` that does what `bench::keep` does ([lib/std/bench.cove:166](../lib/std/bench.cove#L166)): it stores the pointer to a `volatile` sink, then puts a signal fence. In C++ that is `sink = p; std::atomic_signal_fence(std::memory_order_seq_cst);`. In Rust it is `ptr::write_volatile(&raw mut SINK, p); compiler_fence(SeqCst)`. Each language's loop then pays the same cost per iteration.[^keep-same] Rust loops read the harness's arrays with `get_unchecked`, since Cove and C++ do no bounds checks on them either. The contenders' own code keeps whatever checks it has.

### Same answers, checked by tests

Every loop writes the answer of its last iteration into `in->result` (a `uint64_t`), or a formatted text into `in->out` and its length into `in->out_len`. The `[[test]]` functions run every contender of a work on the same case and require the same answer, as `## Expected Behaviour` lists. `run.py` runs `cove test` before any benchmark, so a contender that does other work stops the run. Of the hash rows, std's rapidhash and the reference `rapidhash.h` must agree; the others compare different functions, so they get no common answer. Two more tests compare `sizeof(Inputs)` with what the C++ and Rust sides return, since Rust repeats the struct by hand.

### Each language at its release settings, in two flag sets

- **Cove:** the release profile: `-O2`, LTO, no asserts ([docs/build.md](../docs/build.md), Profiles).
- **C++:** the `clang++` of the LLVM 20 that cove's `clang` comes from (`$(LLVM_BINDIR)/clang++`, the Makefile's `LLVM_BINDIR`), `-std=c++20 -O2 -Wall -Wextra -Werror`, archived into `libcompare_cxx.a`.
- **Rust:** cargo's release profile with `opt-level = 3`, `lto = "fat"`, `codegen-units = 1` and `panic = "abort"`, as a `staticlib`.[^rust-profile]

Each run measures every comparison twice:

- **default:** no target flags.
- **x86-64-v3:** `-march=x86-64-v3 -mpclmul` for Cove (as `--cflag`s) and for C++, and `RUSTFLAGS="-C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq"` for Rust. These are the flags of `make test`'s widest x86-64 run ([tests/run.sh:164](../tests/run.sh#L164)), whose list of `/proc/cpuinfo` flags `run.py` copies.

Within each set, std is measured twice: as the release profile builds it, at `-O2`, and with `--cflag -O3` added, which clang takes over the profile's `-O2` since the last `-O` option wins; LTO stays on in both. The C++ and Rust archives are built once per set and are the same in both runs, and the C++ contenders stay at `-O2`. Each run is its own `cove test --bench`, so every pair is measured anew in it, std's samples interleaved with the contender's.

Two more runs per set separate LLVM 20 from LLVM 22 (user decision):

- **Rust on LLVM 20.** The Rust archive is built again by the rustup toolchain `1.89` (`cargo +1.89`, rustc 1.89.0 on LLVM 20.1.7), with the same `Cargo.lock`, profile and `RUSTFLAGS`, into `build/rust-<set>-llvm20`, and std is measured as built against it. Only the Rust pairs' contender figure and ratio are kept from this run; the other rows show `–` in those two columns. `run.py` may pass `--filter` to run only the Rust pairs if their names allow it. The crates are the same source on both toolchains, since every pinned crate's `rust-version` is 1.85 or lower (checked 2026-12-05). The standard library's code is each release's own: `sort_unstable`, `HashMap` (the hashbrown each release carries, built with its nightly-only `likely` hints, which the hashbrown crate on stable lacks, so the standard library's `HashMap` stays the contender rather than the crate), `core`'s float formatting and parsing, and `from_utf8`. rustc's own front end differs between the releases too. Step 10 diffs those sources between the two releases' `rust-src`, and `docs/performance.md` says per Rust row whether its library source changed, so the reader can tell which differences come from the compiler, LLVM included, on unchanged source.
- **std on clang 22.** A second release `cove` of the same checkout is built by `make` in `build/compare-clang22` with `LLVM_BINDIR` set to LLVM 22's `bin` directory, so its fixed `COVE_CLANG` is clang 22 and `-flto=auto` links through LLVM 22's `LLVMgold.so`. libclang stays LLVM 20's: only the C compiler is in question. That build's `lib/cove` link points at the wrong place, since `ROOT_BUILDDIR` is nested under `build/`, so `run.py` runs this cove with `COVE_HOME` set to the checkout's `lib/`. Its `cove test --bench` measures std on clang 22 against every contender; the C++ contenders stay on clang 20. If clang 22 rejects the generated C or warns where clang 20 does not, that is a finding for the page and for the report, not something to work around in std or in cove. Cove's own builds stay pinned to clang 20 ([C compiler](../.agents/ssot/c-compiler.md)): this compiler exists only in the benchmark's build directory, and nothing installs it or runs it outside `make bench-compare`.

The second set runs only on x86-64, and only when `/proc/cpuinfo` has every flag in that list. Otherwise the header line says `x86-64-v3: not run, this processor lacks <flags>` (or `not run on <machine>`), and the table has no v3 columns.

Precompiled code gets none of these flags: glibc, zlib, libdeflate, simdutf, libstdc++'s floating-point `to_chars` and `from_chars`, Abseil's hash and table support libraries (`flat_hash_map` itself is a header template, compiled with the run's flags), and the non-generic functions of Rust's standard library. Several of those choose instructions at run time. `docs/performance.md` says, for each contender, where its code comes from and whether it chooses at run time, since std chooses at compile time only.[^dispatch]

### Offline dependencies, all required, checked before anything builds

The contenders come only from what is installed or in cargo's cache, and cargo runs with `--offline --locked` ([Addendum: Dependencies](#addendum-dependencies)). `run.py` checks eight things before it builds anything and stops at the first one missing, with a line naming it and the fix:

- the `clang++` it was given;
- `cargo`;
- the rustup toolchain `1.89` (`cargo +1.89 --version` succeeds); the fix is `rustup toolchain install 1.89`;
- the clang 22 `cove` it was given, built by the make target; the target itself stops before building it when `llvm-config-22` is missing, with a line naming it and apt.llvm.org's `llvm.sh 22` as the fix;
- `pkg-config --exists zlib libdeflate`;
- `pkg-config --exists absl_flat_hash_map`;
- `pkg-config --atleast-version=9.5 simdutf`;
- that `bench/compare/source/third_party/rapidhash.h` is the vendored file: its SHA-256 is `de0a6acd5e7901470f348c6de4634be076f39c4dc190e02e724eaff52040baac`, the file at commit `1ae7842f` as downloaded on 2026-12-05.

The `make` target puts `build/simdutf/lib/pkgconfig` first on `PKG_CONFIG_PATH` once `make simdutf` has run, as `make test` does ([Makefile:113](../Makefile#L113)). Abseil comes through pkg-config: the C++ build adds `pkg-config --cflags absl_flat_hash_map`, and `foreign.cove`'s import line names the package (`pkg "absl_flat_hash_map"`), so cove links its libraries after the archives that need them; the prototype linked it this way. The simdutf contender uses `std::text::simdutf`, the binding a Cove program uses, so the Cove side links simdutf as that binding already does.[^simdutf-side]

### Contenders: the proposal, trimmed to what runs offline and does the same work

| std | C | C++ | Rust |
| --- | --- | --- | --- |
| `sort::sort<int>` | `qsort` | `std::sort` | `slice::sort_unstable` |
| `Map<Str, uint32_t>::get` hit and miss; `Map<uint64_t, uint64_t>::put` | | `std::unordered_map`, `absl::flat_hash_map` (with `absl::Hash`) | `HashMap` with SipHash-1-3 (std's `RandomState`) and with foldhash (`foldhash::fast::FixedState`) |
| `fmt::format_int` | `snprintf("%lld")` | `std::to_chars` | `itoa`, `Display` |
| `fmt::format_double` | `snprintf("%.17g")` | `std::to_chars` (shortest) | `zmij`, `Debug` |
| `fmt::parse_int`, `fmt::parse_double` | `strtoll`, `strtod` | `std::from_chars` | `str::parse` |
| `hash::rapidhash` | reference `rapidhash.h` (`rapidhash_withSeed`), vendored | `std::hash<std::string_view>` | `foldhash` (its `Hasher::write`, then `finish`) |
| `hash::siphash13` | | | `DefaultHasher` (SipHash-1-3) |
| `crc32::update` | zlib's `crc32`, `libdeflate_crc32` | | `crc32fast`, `zlib_rs::crc32::crc32` |
| `utf8::validate`, `utf8::count` | | simdutf, through `std::text::simdutf` | `str::from_utf8`, `chars().count()` |
| `Str::find` | `memmem` | `std::string_view::find` | `memchr::memmem::find`, `str::find` |

Changes from the proposal: C zlib-ng and `ryu` are not available offline, so `zlib-rs`, the Rust port of zlib-ng, stands in for zlib-ng's CRC-32, and `zmij`, the Rust port of the algorithm `fmt::format_double` ports, takes `ryu`'s place. Rust's `Debug` replaces `Display` for doubles. The user accepted all three. The `rapidhash` crate is not cached and is left out, since the vendored reference header is the original it ports. `Set` and C++ UTF-8 validation are out as well.[^contender-changes]

### The reference rapidhash, vendored as C beside the Cove sources

`bench/compare/source/third_party/rapidhash.h` is the file of commit `1ae7842f`, unchanged, its MIT notice included. `hash_test.cove` imports it with `import c "third_party/rapidhash.h";`, so cove's build compiles the reference as C with the same clang and flags as std's port, and the only difference between the two rows is the code.[^vendor-place]

### Run by `make bench-compare`, reported as one table

`make bench-compare` builds the clang 22 `cove`, then runs `python3 bench/compare/run.py <cove> <clang++> <clang 22 cove>`. In order, the script:

1. checks the dependencies;
2. builds the C++ and Rust archives for the default set and runs `cove test` (the same-answer tests);
3. for each flag set, builds the archives, then four times removes the test executable and runs `cove test --bench`: as built, with `--cflag -O3`, against the Rust archive of toolchain `1.89`, and with the clang 22 `cove`;
4. prints a header and one table per flag set on standard output.

Removing the executable makes cove link it again, because cove does not track a library's contents.[^relink] Python carries the precedent of the repo's other tools (`tools/perf2cpuprofile.py`, `tools/vscode/package_vsix.py`).

Each flag set has a table of its own, under a `default` or `x86-64-v3` line, with one row per pair and the columns `Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20`. `std`, `Contender` and `Ratio` come from the `-O2` run; `std -O3` and `Ratio -O3`, the contender's time ÷ std's at `-O3`, come from the `-O3` run's own pair; `std clang 22` and `Ratio clang 22` from the clang 22 run's pair, the same way; `Rust LLVM 20` is the Rust contender built by rustc 1.89, and `Ratio Rust LLVM 20` its time ÷ std's in that run's pair, both `–` on rows whose contender is not Rust's. A figure is std::bench's median in ns/op with its spread, written `1372383.62 ±0.7%`. The ratio is std::bench's printed multiple, the contender's time divided by std's, so a ratio above 1 means std is faster. `run.py` parses std::bench's lines and stops with the line it cannot read, such as a `no time` or `too short to time` line, rather than leave a row out.

### Results on a page of their own, pasted whole from a run

The output of one `make bench-compare`, header included, goes into `docs/performance.md` as it was printed, so every figure carries how and where it was measured. The module pages do not repeat these figures. The std index, `docs/build.md`'s Benchmarks section and the README's table of reader goals link to the page. Refreshing means running `make bench-compare` again and replacing the block. The page says which commit the figures are of, so a stale block shows its age.[^docs-page]

---

## Internal Structure

### `foreign.h`: the inputs and the foreign loops

```c
#pragma once                          // cove's generated headers include it more than once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** What every loop reads, filled once by harness::prepare, then the case fields and the answer of the last iteration. */
typedef struct Inputs {
    const int *ints;                  // sort: int_count random ints
    int *sorted;                      // sort: where each loop sorts its copy
    size_t int_count;
    const int64_t *integers;          // fmt: number_count integers of every length from 1 to 19 digits
    const double *doubles;            // fmt: number_count finite random doubles
    size_t number_count;
    const char *integer_texts;        // parse: format_int's text of integers[i] at i * text_stride, null-terminated
    const size_t *integer_lengths;
    const char *double_texts;         // parse: format_double's text of doubles[i], likewise
    const size_t *double_lengths;
    size_t text_stride;
    const char *const *keys;          // map: 2 * key_count identifiers; the first key_count are in the maps
    const size_t *key_lengths;
    size_t key_count;
    const uint64_t *numbers;          // map: key_count distinct random keys for put
    const unsigned char *bytes;       // hashes and crc32: 4 KiB of random bytes
    // The case fields, set by a benchmark before each comparison.
    size_t byte_count;                // 16 or 4096
    const char *text;                 // a 64 KiB text: ASCII, Cyrillic or words
    size_t text_len;
    const char *needle;
    size_t needle_len;
    size_t key_base;                  // 0 for hits, key_count for misses
    void *map;                        // the contender's map, built before its comparison
    // The answer of each loop's last iteration.
    uint64_t result;
    char out[32];                     // fmt::BUFFER_SIZE: a formatting loop's last text
    size_t out_len;
} Inputs;

/** A contender: runs n iterations of its work on in, then writes its last answer into in. */
typedef void (*Loop)(Inputs *in, size_t n);

void cxx_sort(Inputs *in, size_t n);
// ... one line per loop of the table in step 4, then:
void *cxx_map_new(const Inputs *in);
void cxx_map_free(void *map);
void *cxx_absl_map_new(const Inputs *in);
void cxx_absl_map_free(void *map);
void *rust_map_new_sip(const Inputs *in);
void *rust_map_new_fold(const Inputs *in);
void rust_map_free_sip(void *map);
void rust_map_free_fold(void *map);
size_t cxx_inputs_size(void);
size_t rust_inputs_size(void);

#ifdef __cplusplus
}
#endif
```

### One work in three languages: `crc32` over 4 KiB

```cove
/** crc32::update over in.byte_count bytes, n times. */
static void std_crc32(Inputs *in, size_t n) {
    uint32_t crc = 0;

    for (size_t i = 0; i < n; i++) {
        bench::keep(in.bytes);
        crc = crc32::update(0, in.bytes, in.byte_count);
        bench::keep(&crc);
    }

    in.result = crc;
}

[[bench]] void checksums_4_kib() {
    harness::prepare();
    harness::inputs.byte_count = 4096;    // 4 KiB, as std's own crc32 benchmark
    harness::measure("crc32::update 4 KiB", std_crc32, "zlib crc32 (C)", c_crc32_zlib);
    harness::measure("crc32::update 4 KiB", std_crc32, "libdeflate (C)", c_crc32_libdeflate);
    harness::measure("crc32::update 4 KiB", std_crc32, "crc32fast (Rust)", rust_crc32fast);
    harness::measure("crc32::update 4 KiB", std_crc32, "zlib-rs (Rust)", rust_crc32_zlib_rs);
}
```

```rust
#[no_mangle]
pub unsafe extern "C" fn rust_crc32fast(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let bytes = std::slice::from_raw_parts(inp.bytes, inp.byte_count);
    let mut crc = 0u32;

    for _ in 0..n {
        keep(bytes.as_ptr());
        crc = crc32fast::hash(bytes);
        keep(&crc);
    }

    inp.result = crc as u64;
}
```

`harness::measure` is the whole driver:

```cove
/** Compares std_loop, printed as first, with other, printed as second, their samples interleaved. */
void measure(const char *first, Loop std_loop, const char *second, Loop other) {
    bench::Bench b = bench::compare(first, second);

    for (size_t n = b.next(); n > 0; n = b.next()) {
        (b.variant() == 0 ? std_loop : other)(&inputs, n);
    }
}
```

A map comparison builds the contender's map into `inputs.map` first, then frees it:

```cove
inputs.map = cxx_map_new(&inputs);
harness::measure("Map get, hit", std_get, "unordered_map (C++)", cxx_map_get);
cxx_map_free(inputs.map);
```

### `run.py`'s output, in the form `docs/performance.md` holds it

```text
- Measured 2026-12-05 at commit e56616d2 on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
- Cove: release profile (-O2, LTO, no asserts), and again with -O3 (the std -O3 columns), Ubuntu clang version 20.1.x;
  and compiled by Ubuntu clang version 22.1.8 (the std clang 22 columns). C++: clang++ 20, -std=c++20 -O2, libstdc++ 13.
  Rust: rustc 1.97.1 (LLVM 22.1.6), and rustc 1.89.0 (LLVM 20.1.7) for the Rust LLVM 20 columns; opt-level 3, fat LTO,
  one codegen unit.
- Libraries: glibc 2.39, zlib 1.3, libdeflate 1.19, simdutf 9.5.1, Abseil 20220623, rapidhash.h at 1ae7842f; crates
  crc32fast 1.5.2, foldhash 0.2.0, itoa 1.0.18, memchr 2.8.3, zlib-rs 0.6.8, zmij 1.0.23.
- default: no target flags. x86-64-v3: -march=x86-64-v3 -mpclmul (Cove, C++), -C target-cpu=x86-64-v3
  -C target-feature=+pclmulqdq (Rust).
- Each figure: ns per operation, std::bench's median of 21 samples ± half the interquartile range. std is measured anew
  in each pair, its samples interleaved with the contender's. Ratio: the contender's time ÷ std's; above 1, std is
  faster.

default

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| sort::sort 100000 ints | std::sort (C++) | 1372383.62 ±0.7% | … | … | 3546320.50 ±1.4% | – | 2.58 | … | … | – |
| sort::sort 100000 ints | sort_unstable (Rust) | … | … | … | … | … | 0.65 | … | … | … |

x86-64-v3

(the same columns)
```

(The figures in this example are the prototype's, as an illustration of the format; the page gets a real run's.)

---

## Ordered Implementation Steps

Wrap every build, benchmark and test run in the machine's heavy-job lock, as the implementing session's instructions name it (`flock <lock> <command>`).

1. **Ignore the build directory.** Add `/bench/compare/build/` to [.gitignore](../.gitignore) after `/tests/simdutf/build/` (line 7). Check: `git check-ignore bench/compare/build/x` prints the path.

2. **Vendor the reference rapidhash.** Download `https://raw.githubusercontent.com/Nicoshev/rapidhash/1ae7842f59f25929a338e5a76e3fa350673e48e1/rapidhash.h` into `bench/compare/source/third_party/rapidhash.h`, unchanged; this is the plan's only network access. Its first 25 lines are the MIT notice, which stays. Check: `sha256sum` prints `de0a6acd5e7901470f348c6de4634be076f39c4dc190e02e724eaff52040baac`, and `grep -c 'Permission is hereby granted' bench/compare/source/third_party/rapidhash.h` prints 1.

3. **The project and its binding.** Create:
    - `bench/compare/cove.project`: a comment line in the style of [tests/std/cove.project](../tests/std/cove.project) (`# Benchmarks comparing std with C, C++ and Rust (docs/performance.md), which make bench-compare runs.`), then `[project]` with `name = "compare"`, then `[build]` with `ldflags = ["-Lbuild/foreign"]`.
    - `bench/compare/source/foreign.h`, as in `## Internal Structure`, with the license header as a C comment and one prototype per foreign loop of step 4's table.
    - `bench/compare/source/foreign.cove`: the license header, a comment line, then the binding module of spec 2.2, two lines:

      ```cove
      import c "foreign.h" link "compare_cxx", "compare_rust", "stdc++", "gcc_s", "util", "rt", "pthread", "m", "dl" pkg "absl_flat_hash_map";
      export c "foreign.h";
      ```

      After the two archives, `stdc++` serves the C++ archive, and the rest is what `cargo rustc -- --print native-static-libs` prints for the Rust archive, minus `-lc`. The package's libraries come after all of these, since an import's libraries come before its packages (spec 2.4), so the C++ archive's references to Abseil resolve.

    Check: none yet; step 7 builds it.

4. **The harness and the loop list.** Create `bench/compare/source/harness.cove`, which imports `foreign`, `std::bench`, `std::fmt`, `std::string { Str }`, `std::text::utf8` and `std::types`. It holds:
    - the constants, each with its reason: `INT_COUNT = 100000` (as `tests/std`'s `LARGE`), `NUMBER_COUNT = 1024` (as `fmt_test`'s arrays), `KEY_COUNT = 10000` and `IDENTIFIER_MAX = 16` (as `map_test`'s), `BYTE_COUNT = 4096`, and `TEXT_SIZE = 65536` (as `utf8_test`'s `BENCH_SIZE`);
    - `random_bits(i)`, splitmix64 as [tests/std/source/fmt_test.cove:251](../tests/std/source/fmt_test.cove#L251) writes it, and an xorshift64 `next()` as [tests/std/source/sort_test.cove:41](../tests/std/source/sort_test.cove#L41);
    - the static arrays, every one exported that a test file reads:
        - `ints[INT_COUNT]` (`(int)(uint32_t)next()`) and `sorted[INT_COUNT]`;
        - `integers[i] = (int64_t)(random_bits(i) >> (i % 64))`, negated for odd `i`, as `fmt_test`'s;
        - `doubles[i]`, the bits of the first `random_bits(j)` for `j = i, i + NUMBER_COUNT, i + 2 * NUMBER_COUNT, …` whose exponent field is not all ones, so every value is finite;
        - `integer_texts` and `double_texts` as `char [NUMBER_COUNT][fmt::BUFFER_SIZE]` with their lengths, written by `fmt::format_int` and `fmt::format_double`. The arrays are static, so zeroed, and every text ends in a null byte for `strtoll` and `strtod`;
        - `identifiers[2 * KEY_COUNT]` (`Str`), with `key_data` and `key_lengths` beside them, made as [tests/std/source/map_test.cove:664](../tests/std/source/map_test.cove#L664) makes them;
        - `numbers[KEY_COUNT]` from `next()`, distinct because xorshift64 does not repeat within its period;
        - `bytes[BYTE_COUNT]` from `next()`;
        - `ascii` and `cyrillic` of `TEXT_SIZE` bytes: random code points from U+0020 to U+007E, and from U+0400 to U+04FF, through `utf8::encode`;
        - `words` of `TEXT_SIZE` bytes, filled as `fill_words(…, false)` at [tests/std/source/string_test.cove:193](../tests/std/source/string_test.cove#L193), which has no `z`;
    - `Inputs inputs;`, exported;
    - `void prepare()`, which fills every array above and points `inputs`' fields at them;
    - `void measure(…)`, as in `## Internal Structure`.

    Every comparison, by test file and `[[bench]]` function. A contender's loop is named after its language and work, as the table shows. A `c_` or `simdutf_` loop is a Cove function in that test file (`c_rapidhash` calls the vendored header); a `cxx_` loop is in `compare.cpp` and a `rust_` loop in `lib.rs`:

    | File | `[[bench]]` | Case fields | std label and loop | Contender labels and loops |
    | --- | --- | --- | --- | --- |
    | `sort_test.cove` | `sorts_100000_ints` | | `sort::sort 100000 ints`, `std_sort` | `qsort (C)` `c_qsort`; `std::sort (C++)` `cxx_sort`; `sort_unstable (Rust)` `rust_sort` |
    | `map_test.cove` | `gets_10000_hits` | `key_base = 0` | `Map get, hit`, `std_get` | `unordered_map (C++)` `cxx_map_get`; `flat_hash_map (C++)` `cxx_absl_map_get`; `HashMap SipHash (Rust)` `rust_map_get_sip`; `HashMap foldhash (Rust)` `rust_map_get_fold` |
    | | `gets_10000_misses` | `key_base = KEY_COUNT` | `Map get, miss`, `std_get` | the same four |
    | | `puts_10000_keys` | | `Map put 10000 u64`, `std_put` | `unordered_map (C++)` `cxx_map_put`; `flat_hash_map (C++)` `cxx_absl_map_put`; `HashMap SipHash (Rust)` `rust_map_put_sip`; `HashMap foldhash (Rust)` `rust_map_put_fold` |
    | `fmt_test.cove` | `formats_integers` | | `format_int`, `std_format_int` | `snprintf %lld (C)` `c_format_int`; `to_chars (C++)` `cxx_format_int`; `itoa (Rust)` `rust_format_int_itoa`; `Display (Rust)` `rust_format_int_display` |
    | | `formats_doubles` | | `format_double`, `std_format_double` | `snprintf %.17g (C)` `c_format_double`; `to_chars (C++)` `cxx_format_double`; `zmij (Rust)` `rust_format_double_zmij`; `Debug (Rust)` `rust_format_double_debug` |
    | | `parses_integers` | | `parse_int`, `std_parse_int` | `strtoll (C)` `c_parse_int`; `from_chars (C++)` `cxx_parse_int`; `str::parse (Rust)` `rust_parse_int` |
    | | `parses_doubles` | | `parse_double`, `std_parse_double` | `strtod (C)` `c_parse_double`; `from_chars (C++)` `cxx_parse_double`; `str::parse (Rust)` `rust_parse_double` |
    | `hash_test.cove` | `hashes_16_bytes` | `byte_count = 16` | `rapidhash 16 bytes`, `std_rapidhash` | `rapidhash.h (C)` `c_rapidhash`; `std::hash (C++)` `cxx_hash`; `foldhash (Rust)` `rust_hash_fold` |
    | | `hashes_4_kib` | `byte_count = 4096` | `rapidhash 4 KiB`, `std_rapidhash` | the same three |
    | | `siphashes_16_bytes` | `byte_count = 16` | `siphash13 16 bytes`, `std_siphash13` | `DefaultHasher (Rust)` `rust_hash_sip` |
    | | `checksums_4_kib` | `byte_count = 4096` | `crc32::update 4 KiB`, `std_crc32` | `zlib crc32 (C)` `c_crc32_zlib`; `libdeflate (C)` `c_crc32_libdeflate`; `crc32fast (Rust)` `rust_crc32fast`; `zlib-rs (Rust)` `rust_crc32_zlib_rs` |
    | `text_test.cove` | `validates_64_kib_of_ascii` | `text = ascii` | `validate 64 KiB ASCII`, `std_validate` | `simdutf (C++)` `simdutf_validate`; `str::from_utf8 (Rust)` `rust_validate` |
    | | `validates_64_kib_of_cyrillic` | `text = cyrillic` | `validate 64 KiB Cyrillic`, `std_validate` | the same two |
    | | `counts_64_kib_of_cyrillic` | `text = cyrillic` | `count 64 KiB Cyrillic`, `std_count` | `simdutf (C++)` `simdutf_count`; `chars().count() (Rust)` `rust_count` |
    | | `finds_the_zebra` | `text = words`, needle `the zebra` | `find "the zebra" 64 KiB`, `std_find` | `memmem (C)` `c_memmem`; `string_view::find (C++)` `cxx_find`; `memchr::memmem (Rust)` `rust_find_memmem`; `str::find (Rust)` `rust_find_str` |
    | | `finds_zebra` | `text = words`, needle `zebra` | `find "zebra" 64 KiB`, `std_find` | the same four |

    The answer each loop writes after its last iteration:
    - **sort:** the sorted copy, left in `in->sorted`.
    - **map get:** the value found, or `UINT64_MAX` for none.
    - **map put:** the map's length after the 10,000 puts. Each iteration builds a new map of `numbers[k] → k` and frees it, with no reserve, so growth is measured.
    - **format:** the text in `in->out`, and its length in `in->out_len`.
    - **parse:** the value: the `int64_t` as `uint64_t`, or the double's bits.
    - **hash and crc32:** the hash.
    - **validate:** 1 for valid, 0 for not.
    - **count:** the count.
    - **find:** the index, or `UINT64_MAX` for none (std's `string::NOT_FOUND`, C++'s `npos`, `memmem`'s null pointer, Rust's `None`).

    Iteration `i` of a numbers loop reads item `i % number_count`, and of a map get loop key `key_base + i % key_count`, as `tests/std`'s benchmarks do. Check: `grep -c '^void\|^size_t' bench/compare/source/foreign.h` matches the number of foreign functions.

5. **The C++ contenders.** Create `bench/compare/cxx/compare.cpp`, with the license header in `//` comments. It includes `foreign.h` (as `"../source/foreign.h"`), `<algorithm>`, `<atomic>`, `<charconv>`, `<cstring>`, `<string_view>`, `<unordered_map>`, `<vector>` and `"absl/container/flat_hash_map.h"`. It defines `keep` as in the decision above, then every `cxx_` function of step 4:
    - `cxx_map_new` returns a `new CxxMap`, a struct of a `std::vector<std::string_view>` holding all `2 * key_count` keys and a `std::unordered_map<std::string_view, uint32_t>` holding the first `key_count`, key `i` mapped to `i`. `cxx_map_free` deletes it.
    - `cxx_absl_map_new` and `cxx_absl_map_free` do the same with `absl::flat_hash_map<std::string_view, uint32_t>` and its default hash, `absl::Hash`, in a struct `AbslMap`; `cxx_absl_map_get` is `cxx_map_get` over it.
    - `cxx_map_put` builds a `std::unordered_map<uint64_t, uint64_t>`, and `cxx_absl_map_put` an `absl::flat_hash_map<uint64_t, uint64_t>`.
    - `cxx_format_double` calls `std::to_chars(first, last, value)` with no format, which is the shortest round-trip text; `cxx_parse_double` calls `std::from_chars` with the default `chars_format::general`.
    - `cxx_hash` is `std::hash<std::string_view>{}(std::string_view((const char *)in->bytes, in->byte_count))`.
    - `cxx_inputs_size` returns `sizeof(Inputs)`.

    Check: `$(llvm-config-20 --bindir)/clang++ -std=c++20 -O2 -Wall -Wextra -Werror $(pkg-config --cflags absl_flat_hash_map) -c bench/compare/cxx/compare.cpp -o /dev/null` succeeds.

6. **The Rust contenders.** Create:
    - `bench/compare/rust/Cargo.toml`: a comment line naming the page and the script, package `compare_rust`, edition 2021, `publish = false`; `[lib] crate-type = ["staticlib"]`; the dependencies pinned to the cached versions, `crc32fast = "=1.5.2"`, `foldhash = "=0.2.0"`, `itoa = "=1.0.18"`, `memchr = "=2.8.3"`, `zlib-rs = "=0.6.8"` (default features, which include run-time CPU detection) and `zmij = "=1.0.23"`; `[profile.release]` as in the decision above.
    - `bench/compare/rust/src/lib.rs`, with the license header in `//` comments:
        - `#[repr(C)] pub struct Inputs` with the fields of `foreign.h` in the same order and types (`*const i32`, `*mut i32`, `usize`, `*const *const u8`, `*mut c_void`, `[u8; 32]` and so on);
        - `keep`;
        - every `rust_` function of step 4, its parameter named `inp`, since `in` is a Rust keyword;
        - `rust_inputs_size`.

      The map functions keep a `struct RustMap<S> { keys: Vec<&'static [u8]>, map: HashMap<&'static [u8], u32, S> }`, generic over `S = std::hash::RandomState` (SipHash-1-3) or `foldhash::fast::FixedState`, behind `Box::into_raw` and `Box::from_raw`. The other loops:
        - `rust_format_int_display` and `rust_format_double_debug` write with `write!` into `&mut inp.out[..]`;
        - `rust_parse_*` and `rust_find_str` view their bytes with `str::from_utf8_unchecked`, which is sound since every text is ASCII;
        - `rust_count` views the Cyrillic text the same way, which is sound since it is valid UTF-8;
        - `rust_hash_fold` and `rust_hash_sip` build a hasher (`FixedState::default().build_hasher()`, `DefaultHasher::new()`), call `write(bytes)` once, then `finish()`, so neither hashes a length prefix.
    - `bench/compare/rust/Cargo.lock`, written by `cargo generate-lockfile --offline` in `bench/compare/rust/`.

    Check: `CARGO_TARGET_DIR=/tmp/… cargo build --offline --locked --release` in `bench/compare/rust/` succeeds with no warning.

7. **The test files.** Create the five test files of step 4's table in `bench/compare/source/`, each with the license header and a comment line saying what it compares. Each file holds:
    - its std and C loops: a `c_` loop calls the C function from Cove, through `import c "zlib.h" link "z";`, `import c "libdeflate.h" link "deflate";`, `std::libc::stdio`, `std::libc::stdlib` and `std::libc::string`; the `simdutf_` loops call `simdutf::validate` and `simdutf::count` through `import std::text::simdutf;`; `c_rapidhash` calls `rapidhash_withSeed(in.bytes, in.byte_count, 0)` (seed 0, as `std_rapidhash` passes) through `import c "third_party/rapidhash.h";`, above which a comment names step 2's URL and commit;
    - its `[[bench]]` functions, each calling `harness::prepare()`, setting the case fields, then calling `harness::measure` once per contender, in the table's order;
    - its `[[test]]` functions, as `## Expected Behaviour` lists.

    In `map_test.cove`, `std_get` reads a static `Map<Str, uint32_t>`. `gets_10000_hits` and `gets_10000_misses` fill it with the first `KEY_COUNT` identifiers before their comparisons and free it after. Check: once step 8's script exists, its first `cove test` passes, which needs the archives that only the script builds.

8. **The script.** Create `bench/compare/run.py` (shebang, license header, `#` comments, docstrings and type annotations as the conventions ask), taking `cove`, `clang++` and the clang 22 `cove` as its three arguments:
    - `check_dependencies(cxx, cove22)`: the eight checks of the dependencies decision. The vendored file's SHA-256 and commit are two module constants, `RAPIDHASH_SHA256` and `RAPIDHASH_COMMIT`; a mismatch prints `bench-compare: source/third_party/rapidhash.h is not the file of rapidhash commit 1ae7842f; download it again (docs/performance.md, Running it)`. Each failure prints `bench-compare: <what> not found; <fix>`, such as `bench-compare: simdutf 9.5 or later not found by pkg-config; run make simdutf (SIMDUTF_REPO=<local clone> builds it without the network)`, and exits with status 1.
    - `flag_sets()`: the default set, plus x86-64-v3 when `platform.machine()` is `x86_64` and `/proc/cpuinfo`'s `flags` line holds `cx16 lahf_lm popcnt pni sse4_1 sse4_2 ssse3 avx avx2 bmi1 bmi2 f16c fma abm movbe xsave pclmulqdq`, the list of `tests/run.sh:170-173`. Otherwise it returns the reason the header prints.
    - `build_foreign(flags, cxx)`:
        - compiles `cxx/compare.cpp` with the C++ flags of step 5, `pkg-config --cflags absl_flat_hash_map` and the set's flags into `build/foreign/compare_cxx.o`, then `ar rcs build/foreign/libcompare_cxx.a`;
        - runs `cargo build --offline --locked --release` in `rust/` with `CARGO_TARGET_DIR=build/rust-<set>` and the set's `RUSTFLAGS`, then copies `libcompare_rust.a` into `build/foreign/`;
        - with `toolchain="1.89"`, runs `cargo +1.89` instead, into `build/rust-<set>-llvm20`, and copies that archive into `build/foreign/` in place of the other.
    - `run_cove(cove, args, env)`: removes `build/debug-test/compare` and `build/release-test/compare`, runs cove in `bench/compare/`, and returns its standard output. On a failure it prints what cove printed and exits with cove's status.
    - `parse_pairs(output)`: reads std::bench's lines with `^(.+?)\s+(\d+\.\d+) ns/op  ±(\d+\.\d+)%(?:  ([0-9.e+-]+)x (.+))?$` and skips the `ok   ` and summary lines. A measured line that does not match, or a second line whose `x <first>` does not name the line before it, stops the script with that line.
    - `describe_setup(cxx, sets)`: the header bullets of `## Internal Structure`. The values come from:
        - `datetime.date.today()`;
        - `git rev-parse --short HEAD`, adding ` (with uncommitted changes)` when `git diff --quiet HEAD` fails;
        - `/proc/cpuinfo`'s first `model name` and `platform.release()`;
        - the first line of `<cxx> --version`, and the GCC major version from `<cxx> -v`'s `Selected GCC installation:` line;
        - `rustc -vV`'s and `rustc +1.89 -vV`'s `release:` and `LLVM version:`;
        - the first line of `--version` of the clang 22 cove's C compiler, `clang` beside `llvm-config-22 --bindir`;
        - `os.confstr("CS_GNU_LIBC_VERSION")`;
        - `pkg-config --modversion zlib libdeflate simdutf absl_flat_hash_map`, and the first 8 characters of `RAPIDHASH_COMMIT`;
        - the `name`/`version` pairs of `rust/Cargo.lock`, except `compare_rust` and `cfg-if`.
    - `format_table(results)`: one table per set, one row per pair in the default `-O2` run's order, with the `-O3` and clang 22 runs' std figures and ratios, and the Rust LLVM 20 run's Rust contender figures and ratios, beside the `-O2` run's. When another run gives its rows in a different order or with other labels, the script stops and says so.
    - `main()`:
        1. check the dependencies;
        2. build the default archives;
        3. run `cove test`;
        4. for each set, build its archives and run `cove test --bench`, adding `--cflag` per flag, then again with `--cflag -O3` after them, then with the Rust archive of toolchain `1.89` in place (restoring the 1.97 archive after), then with the clang 22 cove and `COVE_HOME`;
        5. print the header and the table.

    Build steps and cove's progress go to standard error, and the Markdown alone to standard output. Check: `python3 -m py_compile bench/compare/run.py`.

9. **The make target.** In the [Makefile](../Makefile), after the `simdutf` target (line 162), add a comment line and a target:

    ```make
    # Compares std with C, C++ and Rust (docs/performance.md); needs clang++, cargo with its crates cached, the rustup
    # toolchain 1.89 (LLVM 20), clang 22 (LLVM22_CONFIG), zlib, libdeflate, Abseil (libabsl-dev) and simdutf (make simdutf).
    # std is also measured as compiled by clang 22, through a second cove built in build/compare-clang22. Never part of make test.
    LLVM22_CONFIG ?= llvm-config-22
    bench-compare: $(TARGET)
    	$(Q)command -v $(LLVM22_CONFIG) >/dev/null || { echo "bench-compare: $(LLVM22_CONFIG) not found; install clang 22 (apt.llvm.org's llvm.sh 22)"; exit 1; }
    	$(Q)$(MAKE) PROFILE=release ROOT_BUILDDIR=$(ROOT_BUILDDIR)/compare-clang22 LLVM_BINDIR=$$($(LLVM22_CONFIG) --bindir)
    	$(Q)PKG_CONFIG_PATH=$(if $(wildcard $(SIMDUTF_STAMP)),$(SIMDUTF_PREFIX)/lib/pkgconfig$${PKG_CONFIG_PATH:+:$$PKG_CONFIG_PATH},$$PKG_CONFIG_PATH) \
    		python3 bench/compare/run.py $(abspath $(TARGET)) $(LLVM_BINDIR)/clang++ $(abspath $(ROOT_BUILDDIR)/compare-clang22/release/cove)
    ```

    The exact recipe is the worker's to settle (the variable override must reach `COVE_CLANG` and nothing else that matters); what is fixed is that the second cove is built from the same sources with only its C compiler changed.

    Add `bench-compare` to `.PHONY` (line 174). Check: `make -n bench-compare` prints the command.

10. **Run it.** If simdutf is missing, run `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` first, which needs no network. Then run `make PROFILE=release bench-compare > /tmp/…/results.md` under the lock, on an otherwise quiet machine. Check:
    - 54 rows;
    - two tables on this Zen 4 processor, each with all eleven columns filled, `–` only in the two Rust LLVM 20 columns of rows whose contender is not Rust's;
    - the header naming clang 22.1.8 and rustc 1.89.0 (LLVM 20.1.7);
    - no `no time` stop.

    Then diff the standard-library sources the Rust rows use between the two toolchains' `rust-src` (`$(rustc +1.89 --print sysroot)/lib/rustlib/src/rust/library` against the stable toolchain's): `core/src/slice/sort/`, the `hashbrown` version in `library/Cargo.lock`, `core/src/num/flt2dec/` and `dec2flt/`, and `core/src/str/validations.rs`, and note per Rust row whether its source changed. If toolchain 1.89 has no `rust-src` component, stop and report it: the user installs it with `rustup component add rust-src --toolchain 1.89`.

    Then check where Rust's precompiled functions get their code, for the page's table of contenders: disassemble `rust_validate` in `build/rust-x86-64-v3/release/libcompare_rust.a` (`objdump -d --no-show-raw-insn`, following its call into `core::str::from_utf8`) and note whether `ymm` registers appear. Write what the disassembly shows, not what is expected.

11. **The documentation.** Write the documents of `## Documentation Impact`, pasting step 10's standard output into `docs/performance.md` unchanged.

12. **The rules and decisions.**
    - In [CLAUDE.md](../CLAUDE.md), add `bench/compare/source/`, `bench/compare/cxx/`, `bench/compare/rust/src/` and `bench/compare/run.py` to the license-header list (line 10), and say there that `bench/compare/source/third_party/` holds vendored files, which keep their own notices and carry no Cove header. After the `make vscode` bullet (line 20), add one for `make bench-compare` that names what it runs, that it needs the network for nothing, its dependencies (Abseil, simdutf, the rustup toolchain `1.89` and clang 22 among them), that it builds a second cove with clang 22 as its C compiler in `build/compare-clang22` for the benchmark alone, and that it is not part of `make test`.
    - In [.agents/ssot/benchmarks.md](../.agents/ssot/benchmarks.md), add to Decisions the user decisions of 2026-12-05: compare std's speed with standard C/C++ implementations and with Rust's; vendor the reference `rapidhash.h` at commit `1ae7842f`; add `absl::flat_hash_map`; accept `zlib-rs`, `zmij` and Rust's `Debug` as stand-ins; a `std -O3` column; the `std clang 22` and `Rust LLVM 20` columns, separating LLVM 20 from 22, with clang 22 used only by the benchmark's own second cove and Cove's builds still pinned to clang 20. Add to Plan choices this plan's choices: the project in `bench/compare/`, loop functions timed by `std::bench` in pairs, `keep` the same in every language, the two flag sets, offline dependencies required and checked first, same-answer tests run first, and results pasted whole into `docs/performance.md`.
    - Extend the Benchmarks line of [.agents/ssot/README.md:65](../.agents/ssot/README.md#L65) with `; comparisons with C, C++ and Rust in bench/compare, run by make bench-compare`.

    Check: `grep -n bench-compare CLAUDE.md .agents/ssot/README.md .agents/ssot/benchmarks.md` finds each.

13. **Verify.** Run `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `.gitignore` |
| Create | `bench/compare/cove.project` |
| Create | `bench/compare/source/third_party/rapidhash.h` (vendored, unchanged) |
| Create | `bench/compare/source/foreign.h` |
| Create | `bench/compare/source/foreign.cove` |
| Create | `bench/compare/source/harness.cove` |
| Create | `bench/compare/source/sort_test.cove` |
| Create | `bench/compare/source/map_test.cove` |
| Create | `bench/compare/source/fmt_test.cove` |
| Create | `bench/compare/source/hash_test.cove` |
| Create | `bench/compare/source/text_test.cove` |
| Create | `bench/compare/cxx/compare.cpp` |
| Create | `bench/compare/rust/Cargo.toml` |
| Create | `bench/compare/rust/Cargo.lock` |
| Create | `bench/compare/rust/src/lib.rs` |
| Create | `bench/compare/run.py` |
| Modify | `Makefile` |
| Create | `docs/performance.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/benchmarks.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The same-answer tests run with `cove test` in `bench/compare/`, all unit-testable. Each runs std's loop and every contender's on the same case, then compares what they wrote into `inputs`. "n = k" means the loop is called with `n = k`, so its answer is that of item `(k - 1) % count`.

| Test (file) | Case | Every contender must give |
| --- | --- | --- |
| `sorts_alike` (sort) | n = 1 | `sorted` equal to std's, element by element |
| `gets_alike` (map) | `key_base` 0, n = 1 and n = 10000; `key_base` 10000, n = 1 | value 0, value 9999; `UINT64_MAX` |
| `puts_alike` (map) | n = 1 | 10000 |
| `formats_integers_alike` (fmt) | n = 1, 2, 64, 1024 | the same text and length as std's: all four write plain decimal |
| `formats_doubles_alike` (fmt) | n = 1, 2, 64, 1024 | a text that `strtod` reads back to the bits of `doubles[n - 1]` (the texts differ in form: `%.17g` is not shortest, and Rust's `Debug` writes `1e16` where `format_double` writes `1e+16`) |
| `parses_alike` (fmt) | integers and doubles, n = 1, 2, 64, 1024 | the same value as std's, the bits of `doubles[n - 1]` for doubles |
| `rapidhash_matches_its_reference` (hash) | every length from 0 to 300 of `bytes`, seed 0; then the loops with `byte_count` 16 and 4096, n = 1 | `hash::rapidhash` equal to `rapidhash_withSeed` at every length; `std_rapidhash` and `c_rapidhash` the same result |
| `checksums_alike` (hash) | `byte_count` 4096, n = 1 | the same CRC-32 as std's, for all four contenders |
| `validates_alike` (text) | ASCII, Cyrillic; then a copy of the Cyrillic text with byte 1000 set to `0xFF` | 1, 1; 0 |
| `counts_alike` (text) | Cyrillic, n = 1 | std's count, which is `TEXT_SIZE / 2` (every code point takes 2 bytes) |
| `finds_alike` (text) | needles `the zebra` and `zebra`; then the 9 bytes of `words` at offset 30000 | `UINT64_MAX` for both; for the third needle, the index std finds, at most 30000 |
| `inputs_have_one_layout` (sort) | | `cxx_inputs_size()` and `rust_inputs_size()` both equal `sizeof(Inputs)` |

The script's behaviour needs a manual check:

| Situation | Outcome |
| --- | --- |
| Everything present, on this machine | Standard output is the header bullets and a 54-row table with both flag sets; exit status 0 |
| `pkg-config` finds no Abseil | `bench-compare: Abseil not found by pkg-config (absl_flat_hash_map); install libabsl-dev` before any build; status 1 |
| `third_party/rapidhash.h` edited or replaced | the `is not the file of rapidhash commit 1ae7842f` line before any build; status 1 |
| `pkg-config` finds no simdutf | `bench-compare: simdutf 9.5 or later not found by pkg-config; run make simdutf (…)` before any build; status 1 |
| A crate missing from cargo's cache | cargo's own offline error, then status 1; nothing is measured |
| A processor without AVX2 or PCLMULQDQ | A header line `x86-64-v3: not run, this processor lacks <flags>`; only the default table |
| The rustup toolchain `1.89` missing | `bench-compare: Rust toolchain 1.89 not found; rustup toolchain install 1.89` before any build; status 1 |
| `llvm-config-22` missing | the make target's `bench-compare: llvm-config-22 not found; install clang 22 (…)` line; status 1, nothing built |
| A same-answer test fails | cove's test output, then cove's status; no benchmark runs |
| A loop the compiler removed (`no time` line) | `bench-compare: cannot read std::bench's line: <line>`; status 1 |
| A second run after editing `lib.rs` | The new archive is linked: the executable was removed before cove ran |

---

## Verification

- **Size:** from the main tree, count with

    ```sh
    files="bench/compare/cove.project bench/compare/source/*.h bench/compare/source/*.cove bench/compare/cxx/compare.cpp bench/compare/rust/Cargo.toml bench/compare/rust/src/lib.rs bench/compare/run.py"
    code=$(cat $files | grep -cvE '^\s*($|//|#|/\*|\*)')
    tests=$(awk '/^\[\[test\]\]/{t=1} t && !/^\s*($|\/\/)/{n++} t && /^}/{t=0} END{print n+0}' bench/compare/source/*_test.cove)
    echo $((code - tests + 6))    # 6: the Makefile's target, .PHONY change and .gitignore line
    ```

    The glob `source/*.h` leaves out `source/third_party/`, the vendored header. The result must be at most 1,300.
- **Tests:** `cove test` in `bench/compare/` (after step 8's archives exist) passes every test of `## Expected Behaviour`.
- **The run:** `make PROFILE=release bench-compare`, under the lock, prints 54 rows with both flag sets on this machine. Its output is in `docs/performance.md` unchanged.
- **The script's failures:** run once with `PKG_CONFIG_PATH=/nonexistent` and with simdutf's stamp absent, which must print the simdutf line and exit 1, and once with `bench/compare/rust/Cargo.lock` naming a version that is not cached (on a scratch copy), which must stop on cargo's error.
- **The repo's checks:** `make test` under the lock passes, which also builds the website with `--strict` when MkDocs is installed, and checks that every fence of `docs/performance.md` names its language; `make docs` succeeds. `make lint` is unaffected (no `src/` change).
- **Headers:** `head -3` of every new source file shows the license header (`run.py` after its shebang), except the vendored `rapidhash.h`, whose MIT notice stays as it came.

---

## Documentation Impact

- **`docs/performance.md`** (new), titled `How std compares`. Its sections:
    1. A summary of what is compared.
    2. **Results:** step 10's output, unchanged.
    3. **Contenders:** a table with columns Contender, Version, Where its code comes from, Chooses instructions at run time. Where its code comes from is a header or crate compiled with the run's flags, or a precompiled library. The table states that crc32fast picks AVX-512 VPCLMULQDQ, PCLMULQDQ or a table at run time, that libdeflate and zlib-rs (with its default `std` feature) detect at run time, that simdutf dispatches at run time, that glibc's `memmem`, `strtod` and `snprintf` are precompiled, that `absl::flat_hash_map` is a header template compiled with the run's flags over Ubuntu's precompiled Abseil 20220623 libraries, and that `rapidhash.h` is commit `1ae7842f`, compiled as C by cove's build. It notes that the reference's functions are always inlined, so in a loop over one fixed length the compiler can hoist the length tests out of the loop, while std's `rapidhash` is an ordinary function: the 16-byte row measures that difference too. For Rust's precompiled functions it gives what step 10's disassembly showed.
    4. **How it measures:** the decisions above, in reader terms: one clock (std::bench) for every language, loops written in each language, the same inputs, `keep` the same everywhere, pairs interleaved, same-answer tests first, the two flag sets.
    5. **LLVM 20 against LLVM 22:** what the `std clang 22` and `Rust LLVM 20` columns show, written from the measured figures and not from expectation: per kind of work, how std's time moves from clang 20 to 22 and Rust's from LLVM 22 to 20, and, from step 10's diff, which Rust rows ran unchanged library source on both toolchains (only those isolate the compiler). It says that the two figures of a column come from separate runs, not one interleaved pair, so differences within the ± spread are noise.
    6. **Running it:** a `console` block with `make bench-compare` and its dependencies, the `make simdutf SIMDUTF_REPO=…` line among them, and the URL of step 2 for fetching `rapidhash.h` again.
    7. **Limits:** the non-goals that touch the figures (no C zlib-ng or `ryu`, only their stand-ins; x86-64 only for the second set; WSL2 timing), and that the figures are of one machine and one commit.

    Fences: `console` and `text` only; every list has a blank line before it (the site's parser, CLAUDE.md).
- **`mkdocs.yml`:** in the nav, under `The standard library`, add `- How std compares: performance.md` after `- std/bench.md` (line 82).
- **`README.md`:** in the table of reader goals, after the profiling row (line 98), add `| See how std's speed compares with C, C++ and Rust | [How std compares](docs/performance.md) |`.
- **`docs/std/README.md`:** after the module list (the `std::bench` line, 37), add a paragraph: `[How std compares](../performance.md) measures std against C, C++ and Rust doing the same work.`
- **`docs/build.md`:** at the end of the Benchmarks section (before `## Instruction sets`, line 811), add one sentence: `make bench-compare` measures std against C, C++ and Rust ([How std compares](performance.md)).
- No spec, tour, rationale or `docs/from-c.md` change: no language feature or std API changes.

---

## Potential Challenges

- **Rust's `Inputs` drifts from `foreign.h`.** If one gains a field the other lacks, Rust reads the wrong offsets. `inputs_have_one_layout` and the same-answer tests catch it before any benchmark runs.
- **Including `foreign.h` twice.** Cove's generated headers include it more than once, so without `#pragma once` the build fails on a redefined `Inputs`, as the prototype showed.
- **The link order of `foreign.cove`'s libraries.** The archives must come before `stdc++` and the libraries rustc names; the import line lists them in that order, and cove keeps it.
- **Abseil's link.** Ubuntu's Abseil is a set of shared libraries that pkg-config lists in order. Naming the package on `foreign.cove`'s import line puts them after the archives; linking them by hand in `ldflags` would put them before the archives and fail.
- **A stale executable.** cove does not link again when only an archive changed; `run_cove` removes the executable first.
- **WSL2 timing noise.** Runs under the shared lock, so nothing else of ours runs; the ± spread column shows the noise that remains.
- **Text the loops share.** A formatting loop leaves its last text in `inputs.out`; each same-answer test copies what it compares before the next loop runs.

---

## Critical Files

- [lib/std/bench.cove](../lib/std/bench.cove) and [docs/std/bench.md](../docs/std/bench.md): the clock, `compare`, `keep` and the output format `run.py` parses.
- [tests/std/source/fmt_test.cove:1151](../tests/std/source/fmt_test.cove#L1151), [tests/std/source/sort_test.cove:328](../tests/std/source/sort_test.cove#L328), [tests/std/source/map_test.cove:664](../tests/std/source/map_test.cove#L664), [tests/std/source/hash/crc32_test.cove:125](../tests/std/source/hash/crc32_test.cove#L125), [tests/std/source/string_test.cove:193](../tests/std/source/string_test.cove#L193), [tests/std/source/text/utf8_test.cove:235](../tests/std/source/text/utf8_test.cove#L235): the precedent benchmarks whose inputs and loops this plan repeats.
- [tests/simdutf/cove.project](../tests/simdutf/cove.project): the precedent for a project of its own.
- [tests/run.sh:164](../tests/run.sh#L164): the x86-64-v3 flag list.
- [Makefile:113](../Makefile#L113) and [Makefile:162](../Makefile#L162): `PKG_CONFIG_PATH` for simdutf, and where the new target goes.
- [lib/std/text/simdutf.cove](../lib/std/text/simdutf.cove): `validate` and `count`.
- [docs/build.md:784](../docs/build.md#L784): the Benchmarks section, and the paragraph on profile `cflags`.

---

## Non-Goals

- **Part of `make test`, a compile check included.** The user ruled it out; a broken comparison shows as cove's error when it is run, never as a wrong figure.
- **The `rapidhash` crate.** Not in cargo's cache; the vendored reference header is the original it ports.
- **C zlib-ng and `ryu`.** Not available offline; `zlib-rs` and `zmij` stand in, as the user accepted.
- **`Set`.** It is the same table as `Map`, so it would repeat the map's rows.
- **C++ UTF-8 validation.** The C++ standard has none (`codecvt` is deprecated); simdutf is a C++ library and stands in.
- **A second flag set on AArch64.** The user's machine is x86-64. The first set runs anywhere `run.py` finds its dependencies.
- **Writing the results into the page automatically.** The output is pasted whole; a script that edits documents would be one more thing to keep working.
- **Changes to `std::bench`**, such as a comparison of more than two variants: pairs carry the comparison, and std's documentation already prescribes them.

---

## Addendum: Prototype

Measured on 2026-12-05 in a scratch copy of the design, small and not the plan's code. The setup:

- **Compiler and build:** cove of main at e56616d2 (`build/release/cove`), `cove test --bench` in the release profile.
- **C++:** `clang++-20 -O2`, libstdc++ 13.
- **Rust:** rustc 1.97.1, opt-level 3, one codegen unit, `panic = "abort"`, *without* fat LTO.
- **Machine:** AMD Ryzen 9 7900 (Zen 4), WSL2, under the shared lock.

Each figure is std::bench's median, as std::bench printed it, in ns/op. The ratio is the contender's time divided by std's. The doubles of the formatting rows had bit 62 cleared, so all lay below 2 in magnitude, unlike the plan's inputs.

| Work | std | Contender | Contender ns/op | Ratio |
| --- | --- | --- | --- | --- |
| sort 100,000 random ints | 1,372,383.62 | `std::sort` (C++) | 3,546,320.50 | 2.58 |
| | 1,384,163.62 | `sort_unstable` (Rust) | 896,436.25 | 0.648 |
| `Map<Str, uint32_t>` get, 10,000 hits | 8.05 | `unordered_map` (C++) | 19.03 | 2.36 |
| | 8.39 | `HashMap` SipHash (Rust) | 19.89 | 2.37 |
| | 8.30 | `HashMap` foldhash (Rust) | 7.03 | 0.847 |
| the same, misses | 5.25 | `unordered_map` (C++) | 21.88 | 4.16 |
| | 4.90 | `HashMap` SipHash (Rust) | 15.06 | 3.07 |
| | 4.67 | `HashMap` foldhash (Rust) | 3.23 | 0.691 |
| `format_double` | 15.31 | `std::to_chars` (C++) | 24.50 | 1.6 |
| | 15.14 | `zmij` (Rust) | 15.36 | 1.01 |
| crc32 4 KiB, default flags | 1,588.46 | zlib `crc32` | 800.03 | 0.504 |
| | 1,590.91 | `libdeflate_crc32` | 226.39 | 0.142 |
| | 1,616.34 | `crc32fast` (Rust) | 77.38 | 0.0479 |
| crc32 4 KiB, Cove at `-march=x86-64-v3 -mpclmul` only | 228.77 | zlib `crc32` | 814.24 | 3.56 |
| | 228.76 | `libdeflate_crc32` | 224.97 | 0.983 |
| | 227.81 | `crc32fast` (Rust) | 77.81 | 0.342 |
| | 226.22 | `zlib-rs` (Rust, default features) | 234.34 | 1.04 |

A second run came after the user's decisions, with the same setup. Abseil 20220623 was compiled with `$(pkg-config --cflags absl_flat_hash_map)` and linked through `pkg "absl_flat_hash_map"`, and `rapidhash.h` at `1ae7842f` was imported by the Cove test file. std's own figures moved between the two runs (Map hits 8.05, then 7.01), which is this machine's noise from run to run; each ratio comes from one interleaved pair.

| Work | std | Contender | Contender ns/op | Ratio |
| --- | --- | --- | --- | --- |
| `Map<Str, uint32_t>` get, 10,000 hits | 7.01 | `unordered_map` (C++) | 16.51 | 2.36 |
| | 7.44 | `flat_hash_map` (C++) | 12.46 | 1.68 |
| | 6.71 | `HashMap` SipHash (Rust) | 17.61 | 2.63 |
| | 6.66 | `HashMap` foldhash (Rust) | 6.25 | 0.939 |
| the same, misses | 4.52 | `unordered_map` (C++) | 19.12 | 4.23 |
| | 4.62 | `flat_hash_map` (C++) | 8.36 | 1.81 |
| | 4.48 | `HashMap` SipHash (Rust) | 12.58 | 2.81 |
| | 4.53 | `HashMap` foldhash (Rust) | 3.15 | 0.696 |
| rapidhash 16 bytes | 2.11 | `rapidhash.h` (C) | 1.00 | 0.473 |
| rapidhash 4 KiB | 114.48 | `rapidhash.h` (C) | 115.75 | 1.01 |

A test in the prototype found `hash::rapidhash` equal to `rapidhash_withSeed` at seed 0 for every length from 0 to 300 bytes.

A Rust `Display` formatter writing into a 32-byte slice measured 56.97 ns against std's 15.37. That figure is not valid: `Display` never writes an exponent, so most values overflowed the slice. That is why the plan uses `Debug`.

---

## Addendum: Dependencies

Surveyed on 2026-12-05:

- **Cached crates.** `~/.cargo/registry/cache` holds `crc32fast` (1.5.0 to 1.5.2), `foldhash` (0.1.5, 0.2.0), `hashbrown` (0.12.3 to 0.17.1), `rustc-hash` 2.1.3, `itoa` 1.0.18, `memchr` 2.8.3, `zmij` 1.0.23, `zlib-rs` (0.6.6 to 0.6.8) and `dtoa` 1.0.11. It does not hold `ryu`, `rapidhash`, `simdutf8`, `criterion` or `lexical`.
- **`cargo --offline`.** It builds the plan's pinned set (`crc32fast`, `foldhash`, `itoa`, `memchr`, `zlib-rs`, `zmij`) from the cache, with `cfg-if` as the only transitive dependency, as a staticlib with fat LTO.
- **C and C++.** zlib1g-dev 1.3 and libdeflate-dev 1.19 are installed, and libabsl-dev 20220623.1 since the user installed it. pkg-config knows `absl_flat_hash_map`, `absl_hash` and `absl_raw_hash_set`. `absl_flat_hash_map`'s `--libs` lists every library the table needs (`-labsl_hash`, `-labsl_raw_hash_set`, `-labsl_city`, `-labsl_low_level_hash` and the rest), and its only compile flag is `-DNOMINMAX`. No zlib-ng or Boost is installed. `rapidhash.h` at commit `1ae7842f` was downloaded from its raw URL into scratch only: 568 lines, MIT, SHA-256 `de0a6acd…40baac`. libstdc++ 13 has floating-point `to_chars` and `from_chars`. `/usr/lib/llvm-20/bin/clang++` is LLVM 20's.
- **simdutf.** Not built yet (`build/simdutf` is absent and pkg-config finds none). A local clone is at `~/cpp/external_repos/simdutf`, so `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` builds it offline.

---

## Addendum: Size estimate

Lines by the formula of `## Verification`, `[[test]]` functions excluded:

| File | Lines |
| --- | --- |
| `cove.project`, `foreign.cove`, Makefile and `.gitignore` | 23 |
| `foreign.h` | 67 |
| `harness.cove` | 125 |
| `sort_test.cove` | 30 |
| `map_test.cove` | 70 |
| `fmt_test.cove` | 100 |
| `hash_test.cove` | 66 |
| `text_test.cove` | 70 |
| `compare.cpp` | 140 |
| `lib.rs` | 230 |
| `Cargo.toml` | 20 |
| `run.py`, docstrings included | 265 |
| Total | 1,206 |

The `[[test]]` functions add about 120 lines, and the vendored header 568; both are outside the budget.

---

## Implementation Notes

- **`std -O3` from a project copy, not `--cflag -O3`.** The plan called for `--cflag -O3` added to the release run. With `-flto=auto`, the code is generated at link time, and clang passes the optimisation level to LLVMgold (`-plugin-opt=O<n>`) only from an `-O` on the link command itself; without one, LLVMgold generates at its default, O2. A `--cflag` reaches cove's compile commands only, so that run would have measured `-O2` code under the `-O3` heading. `run.py`'s `o3_project()` instead copies `source/` to `build/o3/` with a `cove.project` whose `[profile.release]` sets `cflags` and `ldflags` to `-O3`, so both the compile and the LTO link run at `-O3`; LTO stays on, and the C++ and Rust archives are the same as in the `-O2` run.
- **`memmem` declared in `harness.cove`.** glibc declares `memmem` only under `_GNU_SOURCE`, which cove's `-std=c2x` leaves off, and a test file can take no `[[export]]`. `harness.cove` declares it as `[[export("memmem")]] void *memmem(…)`, and `text_test.cove`'s `c_memmem` calls `harness::memmem`.
- **The run order needs no restored archive.** The plan ran the Rust LLVM 20 run third and restored the 1.97 archive after it. `run.py` runs `-O2`, `-O3`, clang 22, then Rust LLVM 20 last in each set, and the next set builds its own archives, so nothing has to be restored. The table is the same.
- **Nine dependency checks.** `pkg-config` itself is checked before the three package checks, so a missing `pkg-config` is named as such rather than reported as missing zlib.
- **`LLVM22_CONFIG` reaches `run.py`.** The make target passes it in the environment, so the header's clang 22 version comes from the same `llvm-config` the target built the second cove with.
- **Standard error for everything but the Markdown.** The plan's recipe left the sub-make's `Entering directory` lines and the missing-`llvm-config-22` line on standard output, against step 8's rule that the Markdown alone goes there; both go to standard error.
- **`format_table` per set.** `main()` calls it once per flag set with that set's four runs, rather than once with every result.
- **One extra test.** `hash_test.cove`'s `siphash13_matches_default_hasher` checks that `std_siphash13` (zero key) and `rust_hash_sip` (`DefaultHasher::new()`, whose keys are zero) give the same hash of the 16-byte case, so the SipHash row compares the same function.
- **Size.** 1,331 by `## Verification`'s formula (1,519 lines less 194 of `[[test]]` functions, plus its 6 for the Makefile and `.gitignore`), 31 over the budget, all of it from the audit's fixes: 20 lines are the conventions' docstring form in `run.py` (the opening and closing `"""` each on its own line, which the formula counts), and the rest are `harness::run`, `measure` and the scoped dirty check of the fixes below. Before the audit the count was 1,300. Counted exactly, the Makefile adds 8 lines and `.gitignore` 2, which makes 1,335; the formula also drops every line that starts with `#`, so Rust's attributes and C's `#include`s go uncounted, as the plan's estimate did. Reaching the budget before the audit meant writing the same-answer tests as tables of cases, with their helpers inlined, and writing the C++ formatting and parsing loops and the Rust parsing loops as one generic each.
- **The final run** was made with the code commit checked out, so its header names a commit of the branch that the later folding of documentation fixes does not rewrite; it took 367 seconds.
- **Checks of the script's failures**, run by hand: `PKG_CONFIG_PATH=/nonexistent` prints the simdutf line and exits 1; an edited `rapidhash.h` prints the commit line and exits 1; a missing clang 22 cove prints its line; `LLVM22_CONFIG=llvm-config-99` prints the target's line and builds nothing; a scratch copy whose `Cargo.toml` and `Cargo.lock` pin `itoa` 1.0.99, not cached, stops on cargo's `failed to select a version` error with status 101, which `run.py`'s `run()` turns into a stop.
- **Rust's standard library is compiled with the run's flags.** The plan counted the standard library's non-generic functions as precompiled code that gets none of a set's flags. The toolchain's `libcore` and `libstd` rlibs carry their bitcode (an `.llvmbc` section), and each archive holds a single fat-LTO object with `core::str::converts::from_utf8` and `core::fmt::write` inside it beside the crates' code, so fat LTO compiles them again with the run's `RUSTFLAGS`. `docs/performance.md`'s table of contenders says so; `from_utf8` is still scalar in the `x86-64-v3` archive, as its source is.
- **std's own figure moves between runs.** Code layout changes with each build, and std's figure for one work moved between the four runs of a set by more than its spread (ASCII validation at default flags: 1,736 ns in the trial's `-O2` run and about 3,460 in its Rust LLVM 20 run, 1,734 and about 3,390 in the final run's, so that build's layout, not noise). Each ratio is still one interleaved pair, but a ratio column of another run mixes the contender's change with std's; `docs/performance.md` says to compare the contender figures directly.
- **Audit round 1 fixes**, each with the rule it restores:
    - *Every loop reads its inputs in every iteration.* The Rust loops built their slices once, before the loop, so LLVM could move the length tests of a 16-byte hash out of the loop, which the Cove and C++ loops, reloading `in`'s fields after each `keep`, never allowed. Each Rust loop now builds its slices inside the loop, after `keep(inp.<field>)`; every loop of the three languages reads `Inputs` the same way, and no other reader depends on where the slice is made. `docs/performance.md` no longer says the reference rapidhash hoists its length tests: its loop has no call, while std's calls `hash::rapidhash`.
    - *Every figure comes from a build whose answers were checked.* The plan ran the same-answer tests once, in the debug build with the default archives. `run.py` now runs `cove test --release` with the variant's flags, project and archives before each `cove test --bench`, so the `x86-64-v3`, `-O3`, clang 22 and Rust 1.89 builds are checked too, and the single debug run is gone. The tests stored `harness::UNSET` in `inputs.result` before a loop, a value no loop answers (round 2 made this complete).
    - *The header names the tree that was measured.* `describe_setup` runs first, before any build, and `git status --porcelain` decides `(with uncommitted changes)`, so an untracked file in `source/`, which cove compiles, counts. `bench/compare/__pycache__/` is ignored and its committed `.pyc` removed, since a rewritten `.pyc` made a clean tree look changed.
    - *The page says which contenders move with std.* The C library's loops and `rapidhash.h` are Cove's build, so the `-O3` and clang 22 runs compile them as they compile std; `docs/performance.md` says so where it describes those runs. `foreign.cove`'s comment gives the link order as it is: `std::text::simdutf::raw` puts `stdc++` before the archives, which works because libstdc++ is shared.
    - Neither the trial run's log nor the final run's holds a compiler warning: clang 22 compiled the generated C as clang 20 does.
- **Audit round 2 fixes:**
    - *A same-answer test sees only the answer of the loop it ran.* Round 1 set `UNSET` at six call sites by hand and missed others (`c_rapidhash`, `rust_hash_sip`, the formatting loops' `out_len`). Every test now runs a loop through `harness::run(loop, n)`, which stores `UNSET` in `result` and zeros in `out`, `out_len` and `sorted` before calling it (`out` after round 3, the audit's last, found it left out); the per-test sentinels (`2`, `~expected`, the `memset` of `sorted`) are gone. Checked by mutation in a scratch copy: a `c_rapidhash` that writes no result and a `c_format_int` that writes no length both fail.
    - *The dirty check covers what the build reads.* `git status --porcelain :/bench/compare :/lib :/src :/Makefile`, so an untracked file elsewhere in the checkout (the main tree's `llvm.sh`) no longer marks a clean build as changed, while an untracked file in `source/` still does.
    - `measure(cove, flags, project, env)` is a module-level function, with the blank line before its `return`; `docs/performance.md` and the ssot's plan-choice line place simdutf's loops in Cove with the C libraries', say that each run's ratio is its own pair, and say that the tests clear each loop's answer; `foreign.cove`'s comment gives the link line's real order.
- **The budget (user decision, 2026-12-06).** The user accepted the overrun: 1,331 lines against the plan's 1,300.
- **Review fixes (2026-12-06)**, one line each, folded into the code commit; with them the count is 1,339, the 8 lines above the accepted 1,331 being the docstring's `Args:` and `Returns:` sections the user asked for and one line of the dirty check:
    - *`measure`'s docstring* has `Args:` and `Returns:` sections, as the conventions ask when the parameters and the return value say more than the signature.
    - *The dirty check's path list:* `describe_setup` asks git for a change to any tracked file, wherever it is, and for untracked files only in `bench/compare`, `lib` and `src`, where cove and make take every file, so a new directory the build reads needs no list entry unless its untracked files count; an untracked file elsewhere, as the main tree's `llvm.sh`, still leaves a clean build clean.

---

## Notes

[^one-clock]: A separate timing harness in each language, such as criterion for Rust and Google Benchmark for C++, was rejected. Their methods differ in calibration, statistics and what they count, so their figures could not stand side by side in one table. Neither tool is installed or cached either: criterion is not in cargo's cache, and Google Benchmark is not installed.

[^loop-per-call]: A foreign function called once per iteration would add a call the work cannot inline into, about 1 ns, which would be 20% of `format_int`'s 5 ns. Called once per sample, the call costs nothing measurable. Putting the C library's loops in Cove gives the same code as putting them in C, since the call into the library is the same, and it keeps zlib and libdeflate out of the C++ archive.

[^pairs]: A comparison of more than two variants in `std::bench` would change std and its documented contract. Pairs also give the figure that matters most, std's time beside one contender's measured in turns, sample by sample, so drift in the machine's speed reaches both alike.

[^keep-same]: Rust's `std::hint::black_box` and Google Benchmark's `DoNotOptimize` are close to `bench::keep`, but not the same instructions. Using one definition everywhere removes that difference from the ratios.

[^rust-profile]: `opt-level = 3` is cargo's release default and the level the user named. Fat LTO matches Cove's release LTO, letting crate code inline across crates as Cove's does across modules. One codegen unit stops LLVM from splitting the crate, and `panic = "abort"` removes unwinding paths, which a panic through `extern "C"` would abort anyway. C++ uses `-O2`, the level of Cove's release profile, since both go through the same clang.

[^dispatch]: The prototype shows why this matters. At default flags, std's `crc32::update` is the portable table at 1,588 ns, while `crc32fast` picks AVX-512 VPCLMULQDQ at run time on this Zen 4 and takes 77 ns. With `-march=x86-64-v3 -mpclmul`, std takes 229 ns, level with libdeflate and zlib-rs and still 3 times slower than crc32fast. Without the second set and the column, the default figures would mislead.

[^simdutf-side]: A C++ loop calling simdutf directly would need simdutf's flags in the C++ build, and `-lstdc++` after `-lsimdutf` in the link, which `std::text::simdutf::raw` already arranges ([.agents/ssot/std-simdutf.md](../.agents/ssot/std-simdutf.md)). The binding's `validate` and `count` are inline wrappers of one call each, which costs nothing measurable at 64 KiB.

[^contender-changes]: zlib-ng is not installed; zlib-rs, cached, is its Rust port, with run-time detection in its default features. `ryu` and `rapidhash` are not in cargo's cache. `zmij` is cached and is the Rust port of Żmij, which `fmt::format_double` ports. Rust's `Display` for `f64` never writes an exponent, so `1e300` prints 301 digits and is other work than `format_double`'s. `Debug` writes the shortest digits and switches to an exponent below 1e-4 and from 1e16, the thresholds `format_double` uses ([.agents/ssot/std-fmt.md](../.agents/ssot/std-fmt.md)). `Set<K>` is `Map`'s table ([.agents/ssot/maps.md](../.agents/ssot/maps.md)). hashbrown is cached but not needed, since `std::collections::HashMap` is hashbrown. `rustc-hash` is left out because foldhash is hashbrown's default fast hasher and one fast hasher shows where std stands.

[^vendor-place]: `-I source` is on every compile and on libclang's reads ([docs/build.md](../docs/build.md), the compile command), so `import c "third_party/rapidhash.h"` finds the file with no flag of its own. The reference then goes through the same build as std's port: one clang, the release profile, LTO, and the second set's `--cflag`s. In C, the header declares its functions `static` and always inlined, so each module that imports it gets its own copy. A C++ loop in `compare.cpp` was rejected: it would compile the reference as C++ with other flags, and the row would then compare compilers as well as code. The SHA-256 check in `run.py` keeps the printed commit true of the file that was measured.

[^relink]: cove links again when the commands change, an object was compiled, or the executable is missing ([docs/build.md](../docs/build.md), Incremental builds). An archive's contents are none of those. Removing the executable is one line and exact; `cove clean` would also drop the header cache and force every compile.

[^docs-page]: `docs/std/` holds one page per module and an index (CLAUDE.md), so a page about several modules goes in `docs/` beside `profiling.md`, with its nav entry in the standard library's section, where readers look. Module pages that already state figures against the C library (from `tests/std`'s own benchmarks) keep them; they are a different measurement and stay true.
