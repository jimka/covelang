# Check speed: where each check's time goes, and how to make each one faster

Date: 2026-12-22. Scope: research on making each check of `make test` faster without running fewer of them. Section 1
says how the numbers were taken. Sections 2 to 5 split the time of each kind of check into its parts. Section 6 covers
the process and cache overheads behind them. Section 7 estimates what each candidate fix saves, and section 8 ranks
the fixes. The scripts and raw data are in the session's scratchpad, `check-speed/`, which a reboot may clear.

## Summary

- **libclang, not Cove's own front end, is the time.** A cold `cove run` of a `tests/run` program importing `std::io`
  takes 1.40 s. Cove spends 1.22 s before the first C compile, and 81 % of its CPU time there is inside libclang. Cove's
  own lexing, parsing, resolution, type checking and C generation take about 70 ms. Compiling and linking take about
  120 ms.
- **std's cold `cove test` is mostly libclang.** Of the 40 to 48 s of a native std run, 26 to 28 s is cove before
  its first compile, and 87 % of that CPU time is in libclang. The same run with warm caches spends 0.9 s there. libclang makes 407 calls:
  50 macro probe parses of 0.3 to 2.6 MB take 9.8 s, question preambles and reparses 8.1 s, and the other parses
  4.1 s.
- **Every check reads the C headers cold, and it never has to.** The header cache lives in each build's own directory,
  and every check gets a new one. Two programs' caches of the same std module are byte-identical once the path of the
  directory is masked, with or without the strict `-W` flags. Sharing them within a run would save about 1.2 s on each
  of the roughly 300 calls that read std's headers cold: 6 to 8 minutes of the 27 minutes of check time.
- **QEMU's core dumps serialize the cross runs.** An aborting test under QEMU costs 340 ms with the core limit cove sets,
  0. With a limit of 1, which the kernel honours as "no dump" for a pipe `core_pattern`, it costs 12 ms. The 63 tests per run
  that expect an abort make an AArch64 rerun take 25.3 s instead of 10.2 s. The five cross runs are the last 3.6
  minutes of a 9.2-minute run, one at a time, only because of these dumps.
- **cove starts each test with `fork` from a 560 MB process.** Each fork takes about 11 ms, against 0.5 ms for
  `posix_spawn`. Starts are serial, so the 633 tests of a std run need about 6.5 s even when they finish in
  milliseconds.
- **Persistent build directories alone save little after a `src/` change.** The header cache is keyed on the digest of
  the cove executable, so a new cove reads every header again. The generated C did not change, so nothing was compiled
  again: std's debug run went from 40.4 to 36.5 s, its release run from 47.9 to 38.4 s, and the 106 `tests/run`
  programs from 144 to 128 s. After a change to `lib/` only, the header caches stay valid, and the saving is large.
- **Ranked by saving on `make test`:**

    1. a run-wide shared header cache (b);
    2. the core limit of 1 (e1);
    3. faster cold header reading (e3);
    4. persistent build directories (a);
    5. `posix_spawn` (e2);
    6. in-process clang (d) and a cached std front end (c), which save under half a minute each.

    (b), (e1), (e2) and (a) together would take a full run from about 9 to about 5 minutes of wall time, and from 27
    to 15 to 17 minutes of check time, by the estimates of sections 7 and 8.

## 1. Method

- **Compiler.** The release cove of `main` at 265c251d, built at 10:22. Some rows use `build/debug_checked/cove`
  (sanitized, `-O1`) for comparison.
- **Environment.** Each check ran as `tests/run.sh` runs it: the same command and flags (`STRICT_C`), the variables
  `run.sh` unsets, a fresh copy of the project and a fresh `XDG_CACHE_HOME`.
- **Wall time.** A Python harness timed each command with the monotonic clock, as WSL steps the real-time clock back by
  a second at times. It also recorded the children's CPU time and peak memory.
- **Process timeline.** `perf record -e cpu-clock:u` followed every child process. Its task events give when cove, each
  clang, `ld` and each test started and ended.
- **Stages inside cove.** `perf record --call-graph dwarf` sampled the cove process alone at 1,000 to 2,000 Hz, with
  `LIBCLANG_NOTHREADS=1` so that libclang's work stays on the main thread's stack. Each sample counts toward the
  innermost stage function on its stack (`CReader::read`, `check_types`, `emit_program`, …), split by whether it was
  in libclang. About 7 % of samples, all in libclang, have stacks too deep to reach a cove frame.
- **libclang calls.** A preloaded shim timed every `clang_parseTranslationUnit2` and `clang_reparseTranslationUnit`
  call, with the size of its in-memory file.
- **Logged suite subsets.** `tests/run.sh` ran with `ONLY` on a wrapper of cove that logged each call's time and
  arguments: the light checks one at a time (659 checks, 5 min 12 s), and the project scripts four at a time. Three
  project scripts failed on the wrapper and are counted only up to their failure.
- **Load.** Heavy jobs ran under `heavy.lock`, one at a time. Other sessions' light work ran meanwhile. The load
  average was 1.1 to 4.3 on 24 threads, except during the cache variants of section 2, at about 5.
- **Suite totals.** The per-check times of a whole run come from the log of a full release run of 2026-12-22,
  `final-fast.log`: 713 results in 9 min 10 s, 27.0 minutes of check time.

## 2. A `tests/run` program

Three programs, `cove run` with the strict flags, cold:

- `reexports`: no std, 4 modules.
- `auto_deref`: imports `std::io`, 20 modules, the median of `tests/run`.
- `type_argument_inference`: 28 modules, the largest.

### 2.1 Phases

Wall time of each phase, from the process timeline:

| Phase | `reexports` | `auto_deref` | `type_argument_inference` |
|---|---|---|---|
| cove until its first compile | 68 ms | 1,224 ms | 1,381 ms |
| C compiles (parallel) | 25 ms (4 files) | 74 ms (10 files) | 101 ms (13 files) |
| cove between the compiles and the link | 23 ms | 32 ms | 35 ms |
| link (clang driver and `ld`) | 13 ms | 16 ms | 17 ms |
| the program itself | under 10 ms | under 10 ms | under 10 ms |
| total | 136 ms | 1,355 ms | 1,544 ms |

The C compiles cost 0.31 s of CPU for `auto_deref`, spread over 10 processes.

### 2.2 Inside cove

CPU time of the cove process before compiling, by what its samples were doing:

| Part | `reexports` | `auto_deref` | `type_argument_inference` |
|---|---|---|---|
| libclang, reading headers (`CReader::read`, `#if` decisions, target) | 16 ms | 430 ms | 498 ms |
| libclang, answering questions (C names, enums, macro calls) | 3 ms | 327 ms | 350 ms |
| libclang, other or with a truncated stack | 5 ms | 188 ms | 232 ms |
| Cove, turning libclang's results into records | 11 ms | 143 ms | 199 ms |
| Cove, front end: lex, parse, collect, resolve, check, startup | 11 ms | 68 ms | 91 ms |
| Cove, C generation | 0 ms | 6 ms | 10 ms |
| total | 45 ms | 1,164 ms | 1,379 ms |

With every cache warm, the same `auto_deref` call spends 74 ms in cove, and none of it in libclang.

### 2.3 Cache states

Each state ran three times, alone; the table gives the median. "Headers kept" removes the objects and the executable
but keeps the header caches. It stands for a header cache shared within a run, filled by the same cove. "Changed cove"
runs a copy of cove with one byte appended, so its digest differs. It stands for kept build directories after a `src/`
change that leaves the generated C as it was.

| State | `reexports` | `auto_deref` | `type_argument_inference` | 106 programs, summed |
|---|---|---|---|---|
| cold | 0.14 s | 1.46 s | 1.53 s | 144.4 s |
| headers kept | 0.11 s | 0.22 s | 0.24 s | 23.3 s |
| changed cove, directory kept | 0.07 s | 1.24 s | 1.39 s | 128.2 s |
| same cove, directory kept | 0.04 s | 0.12 s | 0.12 s | 10.7 s |
| cold, debug_checked cove | 0.70 s | 3.37 s | 3.79 s | 348.8 s |

100 of the 106 programs import std. Their cold calls take 1.40 s at the median, and 0.23 s with the headers kept.

## 3. std's runs

`cove test -Werror` with the strict flags in a fresh copy of `tests/std`, as `check_std_run` runs it.

### 3.1 Phases

| Phase | debug | `--release --cflag -UNDEBUG` |
|---|---|---|
| cove until its first compile | 25.8 s | 28.0 s |
| 78 C compiles | 1.6 s wall, 6.7 s CPU | 1.9 s wall, 12.1 s CPU |
| link | 0.07 s | 7.7 s, link-time optimization on one core |
| 633 tests in 668 processes | 8.4 s | 8.0 s |
| total in the timeline run | 36.0 s | 45.8 s |
| total, timed alone | 40.4 s | 47.9 s |

### 3.2 Inside cove

CPU time of cove's front end, cold against warm, debug:

| Part | Cold | Warm |
|---|---|---|
| libclang, reading headers | 9.6 s | 0 |
| libclang, answering questions | 5.6 s | 0 |
| libclang, other or with a truncated stack | 8.0 s | 0 |
| Cove, turning libclang's results into records, or loading the cache | 2.2 s | 0.32 s |
| Cove, front end and the rest | 1.1 s | 0.35 s |
| Cove, C generation | 0.31 s | 0.22 s |
| total | 26.8 s | 0.89 s |

The shim counted libclang's calls in the cold run:

| Call | Count | Time | In-memory source |
|---|---|---|---|
| header parse, under 2 KB of include lines | 108 | 3.0 s | 0.1 MB |
| parse of 2 to 300 KB | 62 | 1.0 s | 5.3 MB |
| macro probe parse, over 300 KB | 50 | 9.8 s | 47 MB |
| question preamble (one per C file) | 78 | 3.2 s | 0.3 MB |
| question reparse | 109 | 4.9 s | 0.4 MB |
| total | 407 | 22.0 s | |

The macro probe parses (`read_macros`) each parse the C file's headers again with a probe declaration per macro after
them. Twelve of them, for the C files that include `immintrin.h`, are 2.3 to 2.6 MB and take about 0.7 s each. Each
question preamble parses the same headers that the header parse read.

### 3.3 Cache states

| State | debug | release with asserts | AArch64 debug, QEMU | AArch64 release with asserts |
|---|---|---|---|---|
| cold | 40.4 s | 47.9 s | 39.7 s | 48.3 s |
| changed cove, directory kept | 36.5 s | 38.4 s | | |
| same cove, nothing changed | 9.4 s | 9.7 s | 25.6 s | 25.3 s |
| cold, debug_checked cove | 81.7 s | | | |
| nothing changed, debug_checked cove | 29.2 s | | | |

The changed cove compiled and linked nothing: its generated C was the same, so every object and the test executable
were up to date. Its front end still took the full cold 25.6 s, as the header cache is keyed on cove's digest.

The AArch64 front end is lighter than the native one. A build that runs a single test took 15.6 s, against 39.7 s for
the whole cold run, so its tests take about 24 s under QEMU.

### 3.4 Starting the tests

The test runner (`run_tests`, `src/project/test_runner.cpp`) starts each test with `start_process`, which forks cove.
By then cove holds about 560 MB. In the timeline, the forks came at a median of 8.4 ms apart, with 5.3 ms from fork to
exec. The 633 tests then ran on about two cores on average, though the median test lasts 6 ms. A Python process of
560 MB measured the cost directly:

| Start of `/bin/true` | Small process | 560 MB resident |
|---|---|---|
| `fork` and `exec` | 1.0 ms | 11.1 ms |
| `posix_spawn` | 0.5 ms | 0.5 ms |

### 3.5 Aborting tests and core dumps

63 of std's tests end by an expected abort. cove sets each test's core limit to 0 (`execute`, `src/backend/cc.cpp`).
With a pipe `core_pattern`, as WSL's `wsl-capture-crash`, a limit of 0 still runs the pipe; only a limit of 1 stops it.
One aborting program, timed ten times:

| Aborting program | Core limit 0 | Core limit 1 |
|---|---|---|
| native | 21.8 ms | 1.3 ms |
| AArch64 under QEMU | 340 ms | 11.8 ms |

std's runs with nothing to build, with a shim that turns cove's limit of 0 into 1:

| Run | Limit 0 | Limit 1 |
|---|---|---|
| native debug | 8.1 s | 7.4 to 7.7 s |
| AArch64 debug, QEMU | 25.3 s | 10.2 s |

With the limit of 1, QEMU writes a one-byte `qemu_<program>_<time>.core` for each abort into the test's working
directory, the project. The run left 63 of them per run.

## 4. `test_vscode.sh`

Alone, with the release cove, the script took 69 s and made 283 calls of cove:

| Call | Count | Time | Median |
|---|---|---|---|
| `check --tests --index --unsaved` | 67 | 41.8 s | 0.13 s |
| `check --index` | 89 | 27.5 s | 0.04 s |
| `check --tests --index` | 7 | 5.6 s | 1.18 s |
| `check --index --unsaved` | 104 | 4.8 s | 0.04 s |
| `check --extract --unsaved` | 8 | 1.5 s | 0.08 s |
| others: build, fmt, run, check | 8 | 1.5 s | |

Three kinds of call make up most of it:

- **One idle call.** A `check --tests --index --unsaved` in a project named `lib` lived 30.4 s, the script's whole
  first half, waiting on its standard input. It used no CPU and holds nothing up.
- **The doc-comment check.** `check --index` of the `everything` project, which imports every std module, took 16.2 s
  cold and 0.77 s warm. Cold, libclang is 87 % of its 15.5 s of CPU; warm, writing the index is 45 % of 0.6 s.
- **About 15 calls that import `std::test`.** Each takes 1.1 to 1.2 s cold and 0.12 s warm. Cold, libclang is about
  78 % of each.

The other 260 calls take 40 to 130 ms each, mostly in projects without std.

## 5. The other kinds of check

From the logged light checks, run one at a time:

| Kind | Calls | Time | Median | Calls over 0.6 s |
|---|---|---|---|---|
| `tests/run`, importing std | 96 | 138.3 s | 1.41 s | 92 |
| documents, `cove build` | 55 | 60.9 s | 1.34 s | |
| documents, `cove emit` and `check --tests` | 38 | 11.0 s | 0.05 s | |
| `tests/diagnostics`, importing std | 46 | 39.1 s | 0.32 s | 17 |
| `tests/diagnostics`, without std | 124 | 6.8 s | 0.05 s | 0 |
| `tests/errors` | 233 | 13.4 s | 0.04 s | 4 |

An error test stops before the headers are read, so it takes 40 ms. A call that reads std's headers cold takes 1.1 to
1.5 s.

Within one document, the blocks share one output directory. A block built with the strict flags and one only emitted
have different cache keys, so each switch between them reads the headers again.

The project scripts made 1,260 calls taking 356 s of the 7.1 minutes their checks took. 145 of these calls took over
0.6 s, mostly `cove test` (51 of 67) and `cove run` and `cove build` of programs importing std.

## 6. Process and cache overheads

### 6.1 Fixed costs

| Cost | release | debug_checked |
|---|---|---|
| `cove help`: start, with libclang and libLLVM loaded | 15 ms | 34 ms |
| `cove emit` of an empty program, cold | 46 ms | 496 ms |
| the same, warm | 35 ms | |
| `clang --version` | 19 ms | |
| `clang -c` of a one-line file | 22 ms | |
| `fork` and `exec` from a 560 MB process | 11 ms | |

### 6.2 The header cache

- **Where.** Three files in the directory of the generated C: `cove-c-headers.cache` (what each C file's headers
  declare), `cove-c-macros.cache` (libclang's answers to questions) and `cove-c-kept.cache` (which lines `#if` keeps).
  `cove run` on a file uses `$XDG_CACHE_HOME/cove/run/<digest of the path>/c`, a project `build/<profile>/c`, and
  `emit` and `build` the `-d` directory.
- **Size.** 3.4 MB for a program importing `std::io`, with 18 sections, one per C file, and 108 header files. 29 MB
  for every std module: 55 sections and 284 header files.
- **Key.** `HeaderReader::cache_key` hashes `reader_identity` (libclang's version and the digest of
  `/proc/self/exe`) with libclang's flags. Those are the C compiler's flags without `-g…`, `-Werror…`, `-w`,
  `-pedantic-errors` and the macro flags, with the generated C's own `-I` blanked. Each section is then found by the
  digest of its C file's text, and holds only while every header it lists has the digest it read.

### 6.3 Why checks cannot share it

- **One file per output directory.** Every check starts with a new directory, so it starts with no cache, whatever the
  key.
- **The program's own `-I`.** The key holds `-I tests/run/<name>`, so two programs never share it, even for std's
  sections.
- **The `-W` flags.** The key holds `-Wall`, `-Wextra` and the other strict flags, so a strict build and a plain emit
  of the same program do not share it.
- **The cove executable.** A new build of cove drops every cache. In the merges since 2026-11-20, 117 of the 149 that
  changed `src/` changed a file compiled into the header reader or the objects it calls, so a narrower identity would
  keep the cache in about one `src/` change in five.

The sections themselves would share. The caches of `auto_deref` and `type_argument_inference` have 17 C files in
common, and all 17 sections are byte-identical once the generated C's directory is masked: it appears as the path of
the in-memory file. A strict and a plain emit of `auto_deref` give 18 identical sections the same way. The header
parse does run with the `-W` flags, as it replaces `-w` with `-Wsystem-headers -Wenum-too-large`. It reads only errors
and `-Wenum-too-large`, though, and the questions run with `-Wno-everything`.

### 6.4 An exact shadowing check

Sharing a section between programs is exact only if no header it read would be found first in a directory the other
program adds. A `-I` directory is searched before the system directories, for `<…>` as well as `"…"`, so a
`stdio.h` in a program's source root replaces the system one.

The check would record, for each header of a section, the name it was included by and the search directory it was
found in. It then tests that no directory the new program places before that one holds the same name. The same holds
for each name a `__has_include` probed. For all of std:

- 284 header files, which makes 300 to 600 `stat` calls for one or two added directories, under a millisecond;
- one `__has_include`, `<linux/close_range.h>` in `bits/unistd_ext.h`;
- no computed `#include`. One would make its section unshareable, unless the added directories hold no header at all.

The code would record the spellings at write time, from the inclusion stack `clang_getInclusions` gives. It would also
filter the positive `-W` flags out of the key, mask the C directory's path, and store one section per file in a shared
directory with atomic writes. A rough estimate is 150 to 250 lines in `src/sema/c_headers.cpp`, unmeasured.

## 7. Candidate fixes

Savings are for `make test` with the release cove after a `src/` change, which runs every check cold: 9.2 minutes of
wall time and 27.0 minutes of check time. For wall time, the run's parallel part averages 4.2 checks at once, bounded
by memory admission of the heavy checks. The serial tail of cross runs counts in full. Each estimate is labelled as
measured or estimated.

### (a) Persistent build directories per check

Keep each check's `XDG_CACHE_HOME`, `-d` directory and std copy's `build/` between runs, keyed by the check's name.
cove's incremental build then compiles only C that changed, which is sound by cove's own rules.

- **After a `src/` change, measured.** Compiles and links are skipped, but every header is read again. std debug saves
  3.9 s, std release with asserts 9.5 s (mostly the link-time optimization), the 106 programs 16 s together.
- **On `make test`, estimated.** About 2.5 minutes of check time: 10 release std runs at about 9 s, 4 debug ones at
  about 3 s, and about 0.5 minute in the light checks. About 1 minute of wall time, half of it from the cross runs'
  release links in the tail.
- **After a change to `lib/` only, estimated.** 30 % of branches change `lib/` but not `src/`. The header caches then
  stay valid, so a std run takes about its rerun time, 9 to 10 s natively, plus recompiles and a relink. A program
  takes 0.1 to 0.3 s. That saves on the order of 10 minutes of check time.
- **For a user's `cove run`.** Nothing new: it already keeps its build directory under `XDG_CACHE_HOME`.

### (b) A shared header cache with an exact shadowing check

One cache directory for the whole run, one file per C file's section, keyed without the program's `-I` and the
positive `-W` flags, and checked for shadowing as section 6.4 describes.

- **Per call, measured.** A program importing `std::io` goes from 1.40 to about 0.23 s; a project's
  `check --tests --index` from 1.2 to 0.12 s; `everything` from 16.2 to about 0.8 s.
- **On `make test`, estimated from the logged calls.** Each call over 0.6 s is counted at 0.25 s instead:

    | Kind | Saved |
    |---|---|
    | `tests/run` | 2.0 min |
    | documents | 1.1 min |
    | project scripts, `test_vscode.sh` included | 2 to 3.5 min |
    | `tests/diagnostics` and `tests/errors` | 0.5 min |
    | `fmt/std` and the API checks | 0.5 to 1 min |
    | total | 6 to 8 min of check time, 1.5 to 2 min of wall time |

    std's own runs gain little, as each uses flags no other check uses.
- **For a user's `cove run`.** The cache would live in `XDG_CACHE_HOME`. The first build of a new program or script
  that imports `std::io` would then take about 0.25 s instead of 1.4 s, and the first check of a new project about
  0.12 s.

### (c) Not reading std again on every call

A persistent or cached front end for std's modules.

- **Measured.** Once (b) is in place, what remains of std in a call is Cove's own work: about 70 ms for a program
  importing `std::io`, and 0.9 s for all of std, of which 0.32 s loads the header cache.
- **On `make test`, estimated.** Under 0.5 minute of check time. A daemon, or a cache of annotated ASTs, would cost
  far more code than that is worth: the incremental-checks report puts module caching at 800 to 1,500 lines.

### (d) In-process clang

- **Measured.** A clang launch costs about 19 ms before it compiles anything.
- **On `make test`, estimated.** Builds compile in parallel, so a launch adds 20 to 40 ms to a build's wall time. Over
  the 200 or so builds and 14 std runs of a run, that is about 0.2 to 0.5 minute of check time.
- **For a user's `cove run`.** 20 to 40 ms per build. The in-process-clang report reached the same conclusion.

### (e) Other fixes the profile shows

**(e1) A core limit of 1 for tests.** One constant in `execute`, plus running tests in a scratch working directory,
or removing QEMU's one-byte cores after each test.

- **Measured.** 15 s off each cross run, and 0.5 s off each native one.
- **On `make test`, estimated.** 1.4 minutes of check time. The tail of five serial cross runs shrinks from 3.6 to
  about 2.3 minutes. With no dumps to queue, the cross runs need not run one at a time. Started with the other heavy
  checks, they would add about 1 minute to the parallel part and remove the tail: 2 to 2.5 minutes of wall time.

**(e2) `posix_spawn` in `start_process`.** It replaces `fork` with `vfork` semantics, so a start costs the same 0.5 ms
whatever cove's size. The child's setup (output files, alarm, core limit) would move to spawn attributes, or to a small
helper.

- **On `make test`, estimated.** A native std run's tests would take about 2 s instead of 6.5 s. Over 9 native runs
  that is 0.7 minute. The cross runs save about 6 s each, in the tail, and every build saves about 10 ms per compile
  started: about 1.3 minutes of check time and 0.5 minute of wall time.
- **For a user's `cove test`.** About 10 ms less per test on a project of std's size.

**(e3) Reading headers faster when cold.** Section 3.2 shows where std's 26 s go:

- the macro probe parses, 9.8 s, which parse each C file's headers again with thousands of probes, and repeat the
  same macros of `immintrin.h` in twelve C files;
- the question preambles, 3.2 s, which parse the headers a third time;
- the reparses, 4.9 s.

One parse per C file, reused by the probes and the questions, and macro results shared between C files that include
the same headers, could remove a third to a half of it. That estimate is unmeasured and needs a prototype.

- **On `make test`, estimated.** 8 to 13 s per std run, 2 to 3 minutes of check time over 14 runs, and about 0.7
  minute of wall time, as std's runs hold the heavy slots.
- **For a user.** Every cold build gains: a new cove, new flags, a new target.

**(e4) The release link.** Each release std run spends 7.7 s in a full link-time optimization on one core, 1.3
minutes of check time over 10 runs. ThinLTO would spread it over the cores, but it changes the code under test. It is
listed only, not recommended.

**(e5) Building the cross runs before the tail.** Without (e1), the cross runs could still build in parallel and run
only their tests one at a time. A `cove test --filter` that names one test builds everything and runs that one: 15.6 s
for AArch64 debug, after which the full run took 25.2 s instead of 39.7 s. That moves about 1.5 minutes out of the
tail, with no change to cove. (e1) makes it unnecessary.

### The sanitized compiler

`make test-checked` uses the debug_checked cove. Cold, it is 2.0 times slower on std's debug run (81.7 s) and 2.4
times on the `tests/run` programs (349 s), because libclang, which is not sanitized, dominates both. Warm, the factor
grows to 3.1 on std's rerun and 11 on an empty emit. Every fix above applies to it, and (b) and (e3) save it the most,
in proportion.

## 8. Ranking

| Fix | Check time saved | Wall time saved | User's `cove run` | Size |
|---|---|---|---|---|
| (b) shared header cache, exact | 6 to 8 min | 1.5 to 2 min | first build 1.4 to 0.25 s | 150 to 250 lines, estimated |
| (e1) core limit 1, cross runs in parallel | 1.4 min | 2 to 2.5 min | QEMU abort 340 to 12 ms | a constant, a working directory, `run.sh` scheduling |
| (e3) faster cold header reading | 2 to 3 min | about 0.7 min | every cold build | a prototype first |
| (a) persistent build directories | 2.5 min after `src/`, about 10 min after `lib/` only | about 1 min | none | `run.sh` only |
| (e2) `posix_spawn` | 1.3 min | 0.5 min | 10 ms per test | `start_process` |
| (d) in-process clang | 0.2 to 0.5 min | little | 20 to 40 ms | large, unstable C++ API |
| (c) cached std front end | under 0.5 min | little | 70 ms | 800 lines or more |

The savings overlap, so they do not add up exactly. With (b), (e1), (e2) and (a) together, a full run after a `src/`
change would take about 15 to 17 minutes of check time. The heavy checks would then need about 2.5 minutes of slots,
and the whole run about 5 minutes of wall time, by the admission model of section 7. (e3) would take that lower again.

These estimates assume today's matrix of 14 std runs. The plan `plans/std-fast-matrix.md` would take 10 of them out of
`make test`. The fixes above make those 10 cheap enough to keep, and they apply unchanged to `make test-checked`.
