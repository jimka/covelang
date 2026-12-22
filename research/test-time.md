# Test time per feature: selection, caching and a faster suite

Date: 2026-12-21. Scope: research on how to cut the time that `make test` costs each developed feature. The user's own
example was to test only what the new code touches. Section 1 states the question. Section 2 gives the measurements and
how each was taken. Section 3 weighs each option: its saving in minutes, its cost and risk, and what it can miss.
Section 4 looks briefly at prior art. Section 5 ranks the options and shows their effect on the most common case.
Section 6 lists what is the user's to decide. The scripts, profiles and logs behind the numbers were in the session's
scratchpad and were not kept; section 2 describes each well enough to repeat it.

## Summary

- **std's 13 runs are one serial check of 29.5 minutes, and they set the run's end.** A full run takes 28 to 32 minutes
  and about 104 to 112 minutes of check time. A scheduling model built from the logged times reproduces the measured run
  within 0.1 minute. More jobs cannot help while std's runs stay one check.
- **The debug_checked compiler costs most of the time.** It is built at `-O0` with ASan and UBSan. Measured alone, it is
  slower than the release build by these factors:

    - 11.5 on the error tests, 5.1 on the diagnostics and 4.0 on the `tests/run` programs;
    - 2.9 on std's debug run;
    - about 7.5 on `test_vscode.sh`, 66 s against 8.3 to 9.3 minutes.
- **Selecting checks by what a `src/` change touches saves almost nothing.** Per-check coverage of `src/` was recorded
  for 577 checks. Over the 36 of main's last 60 merges that changed `src/`, the checks that ran a changed function hold
  a median of 97 % of the check time. That is an optimistic bound. 71 % of `src/` branches also change a header that 41
  or more of the 50 objects include.
- **std's other 12 runs exercise no compiler code that its debug run misses.** The x86-64-v4 and AArch64 runs execute
  about 1,480 functions of `cove`, and only one of them, an option parser, is not among the debug run's. Their value is
  std's C under other flags and targets, which a release `cove` tests just as well.
- **A release `cove` for every check but std's debug run would bring a run to about 8 minutes** at 4 jobs, and about 6
  at 6 jobs, by the model. The sanitizers would then check `cove` only in that run, unless a second tier keeps them.
- **Caching results helps only when the compiler does not change.** 57 % of the 255 branches merged since 2026-11-20
  changed `src/`, and such a change invalidates every check. A docs-only or tests-only rerun, such as a fix after
  review, would take 1 to 2 minutes instead of 30.
- **Recommended, in order:**

    1. Split std's runs into separate checks. Run 12 of them, the API checks, the documents' blocks and fmt/std on a
       release `cove`.
    2. Let more checks run at once by memory, not by a fixed count.
    3. Add a fast tier for iterating, with the full sanitized suite once per branch.
    4. Cache results keyed on their inputs.

    For the most common case, a branch touching `src/`, docs and a few tests, these cut the suite's time per feature
    from about 120 minutes to about 34. If every branch of a restack keeps the full suite, it is about 47 (section 5).
- **std's runs do not start from empty copies today.** `check_std` copies `tests/std` with its ignored `build/`
  directory, holding whatever an earlier `cove test` or query left. That is 61 MB of header caches in the main tree, and
  a worker's objects and test executable in worktrees. Excluding `build/` from the copy makes the runs repeatable.
- **Five of these are the user's to decide** (section 6): where the sanitizers must run, the per-branch rule of stacks,
  the cap of 4 jobs, reuse of caches across runs, and a sanitized `-O1` build to measure.

## 1. The question

Two agents measured the cost earlier. In one run of four plans and a restack, the full suite ran 17 times, about 8.5
hours out of 13.3 worker hours. About 60 % of all implement time went to waiting on builds and tests. Workers run the
full suite after implementing, after each review round, after docs-only fixes, and once per branch on a restack. The
user's rule requires every branch of a stack to pass on its own (`merge.sh`). Every full run takes the shared
`heavy.lock`, so parallel workers queue behind each other.

The saved logs show how often that happens. Between 2026-12-15 and 2026-12-21, workers ran the full suite 15 to 19 times
a day, 113 runs in all. At about 30 minutes each, the lock is held about 9 hours a day.

The project's first principle shapes every answer. Cove's test results must be exact, or say plainly that they cannot
tell (CLAUDE.md). A scheme that skips a check must therefore be sound, or fall back to running it.

## 2. Measurements

### 2.1 Where the time goes

Each result line of `make test` carries the time of its check, measured inside the check. These are the means of the
last 8 full runs in the saved logs, 708 to 719 results each:

| Category | Results | Check time | Share |
|---|---|---|---|
| project scripts | 59 | 41.2 min | 40 % |
| std's runs | 13 | 29.5 min | 28 % |
| `tests/run` programs | 105 | 10.6 min | 10 % |
| documents' code blocks | 100 | 7.5 min | 7 % |
| API reference | 4 | 5.4 min | 5 % |
| `tests/diagnostics` | 169 | 4.4 min | 4 % |
| `tests/errors` | 234 | 3.3 min | 3 % |
| formatter | 8 | 1.4 min | 1 % |
| simdutf | 2 | 0.8 min | 1 % |

The slowest single checks are `test_vscode.sh` (8.3 to 9.3 minutes when it passes), `test_query.sh` and
`test_cove_test.sh` (about 4.9 each), `test_mocks.sh` (3.6) and `api/examples` (2.7). Each of std's 13 runs takes 1.2 to
2.5 minutes.

### 2.2 The critical path

`check_std` in `tests/run.sh` runs std's configurations one after another, as one check. They share copies, and each
later run must run as many tests as the debug run. Its pieces add up to 29.5 minutes, about the length of the run.

A model replays the logged check times in `run.sh`'s start order on N slots, each check taking the first free slot. On
the log of 2026-12-21 20:41 it predicts 31.9 minutes against the measured 31 minutes 56 seconds.

| Change | 4 jobs | 6 jobs | 8 jobs |
|---|---|---|---|
| none | 31.9 min | 31.9 min | 31.9 min |
| std's runs as 13 checks | 32.1 min | 23.6 min | 19.5 min |

With std as one check, more jobs change nothing. Split, std's runs fill the slots instead. At 4 jobs the run is then
bound by its total work, 112 minutes over 4 slots, plus the tail of its last checks.

### 2.3 The two compilers

The Makefile builds debug_checked with ASan and UBSan and no `-O` flag, so at `-O0`. Each pair below was timed alone,
under `heavy.lock`, with no other build or test running:

| Work | debug_checked | release | Ratio |
|---|---|---|---|
| `cove emit` of every `tests/errors` program | 182.7 s | 15.9 s | 11.5 |
| `cove emit` of every `tests/diagnostics` program | 252.4 s | 49.7 s | 5.1 |
| `cove run` of the 32 `tests/run` programs `a*` to `c*` | 172.6 s | 43.4 s | 4.0 |
| `cove test` of `tests/std`, debug | 112.0 s | 38.4 s | 2.9 |
| the same again, nothing changed | 48.6 s | 6.6 s | 7.4 |
| `test_vscode.sh` | 8.3 to 9.3 min, in the suite | 66 s | about 7.5 |
| `cove emit` of an empty program | 0.76 s | 0.05 s | 15 |

The same checks take 8 to 23 % longer in the suite, so contention between 4 checks adds little. The rerun of std's tests
shows the compiler's own share: with nothing to compile, debug_checked still spends 42 s more than release. An empty
program costs debug_checked 0.76 s and 615 MB, so every one of its many calls pays a fixed price.

An incremental release build after the day's merges took 17 s at the Makefile's 13 jobs. That is the extra cost of
keeping a release build beside the debug one.

### 2.4 What branches change

The 255 branches merged into main since 2026-11-20 were classified by the paths each merge changed:

| What the branch changed | Branches | Share |
|---|---|---|
| `src/` | 145 | 57 % |
| `lib/` but not `src/` | 76 | 30 % |
| neither `src/` nor `lib/` | 34 | 13 % |
| only documents and notes | 13 | 5 % |
| a target file, `*.<arch>.cove` | 23 | 9 % |
| `src/backend/` | 79 | 31 % |

A `src/` branch changes about 10 files. 103 of the 145 change one of ten headers that 41 or more of the 50 objects
include. The Makefile's `.d` files give these: `source.h`, `diag.h`, `lexer.h`, `ast.h`, `imports.h`, `types.h`,
`symbols.h`, `impls.h`, `c_headers.h` and `program.h`. 120 of them change `src/sema/`.

### 2.5 Which compiler code each check runs

A copy of the compiler was built in the scratchpad with clang's source-based coverage:

```sh
make -j8 PROFILE=release ROOT_BUILDDIR=$scratch/cov OPTFLAGS="-O1 -fprofile-instr-generate -fcoverage-mapping" \
    LDFLAGS="-fprofile-instr-generate"
```

Each check ran alone with `LLVM_PROFILE_FILE` naming a profile per process, merged per check with `llvm-profdata-20
merge -sparse`. A single file's `cove run` replaces its own process with the program, which would lose the profile, so a
preloaded shim wrote it before `fexecve`. The checks covered were every `tests/errors`, `tests/diagnostics`,
`tests/format` and `tests/run` program, every project script, std's debug run, fmt/std and api-docs: 577 checks, 88 % of
the suite's check time. All passed. The documents' blocks, simdutf and two API checks were not covered.

The compiler has 2,155 instrumented functions. All 577 checks together run 2,130 of them, and std's debug run alone runs
1,483.

Among main's last 60 merges, 36 changed `src/`. For each, the lines its diff changed were mapped to functions of the
current sources. A line alignment of the merge's version of each file with the current one did the mapping. Comment
lines were left out. A check is selected when it ran a changed function. The share of the suite's check time selected
uses the debug_checked times of section 2.1, std's debug run standing for all 13:

| Selected | Branches |
|---|---|
| under 50 % of the check time | 4 |
| 50 to 90 % | 2 |
| over 90 % | 30 |

The median selects 69 % of the checks and 97 % of the check time. Three of the four light branches changed only hover
and query code, which only the editor scripts run. The fourth, `fmt-lowercase-keywords`, changed one line outside any
function, and the mapping selected nothing for it: the unsound case of section 3.6. The estimate is optimistic, as 31 of
the 36 branches changed code outside any function body, such as a struct's fields, a table or a constant, which this
mapping cannot attribute.

### 2.6 std's other configurations

Two more of std's configurations ran under the coverage build, each twice in one copy:

| Configuration | First run | Second run | Functions of `cove` | Not in std's debug run |
|---|---|---|---|---|
| debug | 37.3 s | | 1,483 | |
| `--release -UNDEBUG -march=x86-64-v4 …` | 44.1 s | 8.9 s | 1,480 | 1 |
| AArch64 debug, under QEMU | 39.9 s | 23.9 s | 1,484 | 1 |

The one extra function is `take_option_value`, which reads the options. In the suite with debug_checked, these runs take
148 s and 106 s. The second runs show what `cove test`'s own incremental build saves when nothing changed: it compiles
nothing again, so only the front end and the tests run.

Further, std's debug run, api-docs and fmt/std run no function of `cove` that the compiler tests and project scripts do
not also run.

### 2.7 The header cache

`cove` keeps its cache of C headers in a build's output directory, `cove-c-headers.cache`, 3.4 MB for a program
importing `std::io`. `tests/run.sh` gives every check a fresh directory, and every `cove run` a fresh `XDG_CACHE_HOME`,
so every check reads its C headers cold. `cove emit` of `tests/run/auto_deref/main.cove`:

| Compiler | Cold | Seeded with another program's cache |
|---|---|---|
| debug_checked | 5.72 s | 2.91 s |
| release | 1.32 s | 1.32 s |

The release pair shows no gain because the seed came from debug_checked, and a cache from another executable is read
again from the headers (`.agents/ssot/c-headers.md`). A warm release emit of a smaller program took 0.09 s against 1.33
s cold. 154 of the 508 compiler test programs import std, by `cove deps`, as do most of the 100 documents' blocks and
many project script calls.

### 2.8 Memory

The guard's per-second records of the last three full runs show MemAvailable at 10.3 GB before the run and 6.2 to 6.4 GB
at its lowest. The guard kills a run below 4 GB. The lowest points come in the first two minutes, when std's `cove test`
(1.4 GB resident under ASan) runs beside the API checks' indexes of every module (0.8 to 1.0 GB each). For the rest of
the run MemAvailable stays between 7.1 and 8.7 GB.

A debug_checked `cove` takes 615 MB even for an empty program and 1.5 GB for std's tests. A release one takes 90 MB and
770 MB for the same, and 608 MB at most in `test_vscode.sh`.

### 2.9 The slowest scripts

A wrapper around `cove` logged each call of `test_vscode.sh` with the release compiler. It makes 283 calls: 74 of `cove
check --tests` (56 s), 193 of `cove check --index` (30 s), eight extractions and a few others. One call indexes every
std module for the doc-comment check, 18 s alone. `tools/docs/gen_api.py` makes the same index for api-docs. The node
script runs as one serial check.

The other slow scripts are dominated by `cove` too. With the coverage build, at release speed: `test_cove_test.sh` 50 s,
`test_mocks.sh` 44 s, `test_cpu_gain.sh` 31 s, `test_query.sh` 17 s and `test_c_header_cache.sh` 17 s, against 293, 217,
127, 294 and 115 s with debug_checked in the suite. The fixed waits found in them, such as `test_cove_test.sh`'s tests
that sleep or time out after 1 or 2 seconds, are small beside that.

### 2.10 What the sanitizers found

None of the 113 full runs of the last week failed on a sanitizer report from `cove`. No commit to `src/` since
2026-11-01 names one as its cause. Workers and reviewers do use debug_checked during development: one review's notes
record a UBSan report in `c_printer.cpp`, reproduced with `build/debug_checked/cove emit`. The suite's sanitized runs
are therefore insurance rather than a frequent finder, which the logs cannot price.

### 2.11 std's copies are not empty

`check_std` copies `tests/std` with `cp -r`, its ignored `build/` directory included. In the main tree that directory
holds three header caches of 2026-12-04, 61 MB, which `cove check --tests` queries on `tests/std` leave. In three
worktrees it holds `build/debug-test/` with a worker's objects and test executable. std's debug run in the suite then
starts from those files. `cove` reads a header cache of another executable again and compiles only C that changed, so
the results should not differ. Still, a run's time and the code paths it takes depend on what the checkout held, and
`fmt/std` copies the same 61 MB. Copying without `build/` fixes it.

## 3. Options

Savings below are per feature for the most common case of section 5: four full runs today, about 120 minutes.

### 3.1 Split std's runs and schedule by memory

Make each of std's configurations its own check, in its own copy. The debug run writes its test count to a file, and a
last step compares every run's count with it, so the judging rule stays as it is.

- **Saving.** None at 4 jobs (32.1 minutes). With 6 jobs, 8.3 minutes per run, about 33 per feature; with 8 jobs, 12.4
  per run.
- **Cost.** About 40 lines of `tests/run.sh`. The sources of `tests/std` are 764 KB a copy, once `build/` is left out
  (section 2.11).
- **Risk.** Memory. Several of std's runs at once each start clang on every core. Section 3.7 covers the limit.
- **Soundness.** Nothing is skipped.

### 3.2 A release compiler where the sanitizers add nothing

Run std's 12 other configurations, the three API checks, the documents' blocks, fmt/std and simdutf with
`build/release/cove`. Keep debug_checked for the compiler tests, the project scripts and std's debug run.

- **Saving.** With 3.1, the model gives 26.0 minutes at 4 jobs and 19.5 at 6, against 31.9: 6 to 12 minutes per run, 24
  to 50 per feature. The std chain alone drops from 29.5 to about 11 minutes.
- **Cost.** `run.sh` takes a second compiler, and `make test` depends on both builds: 17 s more after a typical change
  (section 2.3). Each check's function says which compiler it uses.
- **Risk.** A memory error in `cove` that only those inputs trigger goes unreported, for example one that only std's
  `#if` lines for x86-64-v4 reach. Coverage shows the same functions run under ASan in std's debug run (section 2.6),
  but ASan's findings depend on data, not only on which functions run.
- **Soundness.** For std and its C, complete as long as `cove` has no undefined behaviour: both compilers are built from
  the same sources, so they print the same C, and the same tests run on it. The documents' blocks were not covered; they
  compile small programs like `tests/run`'s, which stay on debug_checked.

### 3.3 Two tiers

A fast tier runs every check with the release compiler, except std's debug run. The full tier is today's suite, or 3.1
with 3.2. Workers run the fast tier while iterating and the full tier once per branch before merging, and on the stack's
tip.

- **Saving.** The fast tier takes 8.1 minutes at 4 jobs and 5.8 at 6, by the model; its work is 30 minutes. The model
  scales each category by the ratios measured alone, so contention could add a few minutes: read 6 to 12. Per feature,
  three fast runs and one full run take about 38 minutes at 6 jobs and 50 at 4, against 120. That holds if the restack
  runs the fast tier on lower branches.
- **Cost.** A `make test-fast` target or a `TIER` variable, about 30 lines. A filter such as `make test ONLY='run/*
  project/test_query'` serves targeted runs, about 20 lines more.
- **Risk.** A sanitizer report first shows at the end of a branch. The two builds differ only in optimization and the
  sanitizers: the Makefile defines no `NDEBUG`, and `src/` has no `assert`. Undefined behaviour in `cove` can still make
  them behave differently, which is what the full tier is for.
- **Soundness.** The full tier runs before every merge, so nothing reaches main untested.

### 3.4 Caching results by their inputs

Skip a check whose inputs are the same as when it last passed, as Bazel caches a test whose inputs did not change. The
key of a check would hash:

- the compiler: the tree of `src/` and the Makefile (`git rev-parse HEAD:src` plus any uncommitted diff), not the
  binary, which embeds its worktree's paths;
- the toolchain: `clang --version`, the libclang it links, and the versions of the C library, QEMU and Python;
- the check's own files: its test directory, script, fixture or document;
- the files of `lib/` it reads: by `cove deps` for a program, all of `lib/` and `tests/std` for std's runs;
- for project scripts and tool checks, everything they may read: `lib/`, `tools/`, `editors/`, `tests/project/` and
  `src/lex/lexer.cpp`, which `test_vscode.sh` reads;
- `tests/run.sh` itself and the options of the run.

- **Saving.** A run after a change to documents only reruns that document's blocks, the site and, if it is in
  `docs/api/`, api-docs: 1 to 2 minutes instead of 30. A run after a new test reruns that test. A change to `lib/` alone
  skips the compiler programs that do not read the changed module. 354 of the 508 import no std module at all. That is
  about 15 of 104 minutes of check time, but std's runs still bound the run. A change to `src/` skips nothing. Under
  today's process, a feature saves about 28 minutes when one of its four runs follows a docs-only fix. With the tiers of
  3.3 it saves less, about 4 minutes, as a result cached on one compiler does not stand for the other.
- **Cost.** About 150 to 250 lines in `run.sh` or a Python helper, and a cache directory under `build/`.
- **Risk.** A missing input gives a stale pass. A project script that reads a file outside its key is the likely case.
  Recording each check's reads once under `strace -f -e trace=openat` would check the keys.
- **Soundness.** Sound for the inputs in the key. A flaky check passes once and stays cached until an input changes. The
  full tier on the stack's tip, run without the cache, bounds what a missed input can hide.

### 3.5 Reusing `cove`'s own caches

Two caches of `cove` start empty in every check:

- **The header cache.** A first step builds one cache from a program importing every std module, then copies it into
  each check's output directory. It saves about 2.8 s per call that imports std under debug_checked, and about 1.2 s
  under release, by the single program of section 2.7. Over 154 programs and up to 100 documents' blocks, that is at
  most about 12 minutes of check time per run under debug_checked, about 3 of wall time at 4 jobs. It costs about 15
  lines.
- **The build directories of std's copies.** Kept between runs, `cove test`'s incremental build compiles only the C that
  changed: a rerun took 8.9 s against 44.1 s natively, 23.9 s against 39.9 s under QEMU. A key on the test executable's
  hash would go further and skip running a binary that already passed.

Both are sound by `cove`'s own rules: the header cache reads a context again when a header, the executable, libclang or
the flags change, and the incremental build compares the generated C and the command. Both make the suite trust those
rules, which `test_c_header_cache.sh` and `test_incremental.sh` test. The cold paths would then run only in those
scripts and in a run without the caches, such as the full tier on the stack's tip.

### 3.6 Selecting checks by the change

Three ways to map a diff to checks:

- **By directory.** Documents map to their own blocks, the site and api-docs; a test directory to itself; `lib/` to the
  checks that read the module. This is what the result cache of 3.4 already does, and it is sound.
- **By object file, through the Makefile's `.d` files.** A header that 41 of the 50 objects include maps to nearly
  everything. 71 % of `src/` branches change such a header, so this selects nearly every check.
- **By coverage of functions.** Section 2.5 measured it: a median of 97 % of the check time is selected. Recording
  coverage costs a third build and a full run per refresh.

Coverage-based selection is also unsound in ways that matter in C++. A change outside a function body, such as a
struct's new field, an enumerator or a constant, changes code that the diff does not touch. An overload or a template
specialization added in a header changes which function an unchanged caller calls. The exact form compares the compiled
code of each function between two builds, with each relocation resolved to its target, as Ekstazi checks class files
without their debug information. That tool would take about 300 to 400 lines and a second build per comparison, to save
a median of 3 %.

- **Saving.** About 1 minute per run for a `src/` change.
- **Verdict.** Not worth it here. The compiler's test suite runs most of the compiler on every check, which is why it
  finds what it finds.

### 3.7 More checks at once, by memory

`run.sh` caps `JOBS` at 4. The plan `parallel-make-test` chose 4 against the guard's limit, at a peak of 3.1 GB. The
guard kills a run below 4 GB of MemAvailable, and the idle machine has about 10.3 GB, so a run may use about 6 GB.
Today's runs use 2 to 4 GB.

A scheduler can admit a check only while MemAvailable stays above a reserve after its expected peak. Each check would
carry a class: heavy (std's runs, the API checks, `test_vscode.sh`: 1 to 1.5 GB under debug_checked) or light (0.6 GB
under debug_checked, under 0.2 GB under release for most).

- **Saving.** With 3.1 alone, 6 jobs save 8.3 minutes per run. With 3.2, 6 jobs save 6.5 more.
- **Cost.** About 30 lines in `start_check`.
- **Risk.** The guard measures the whole machine, and other sessions' editors and agents move the baseline. A scheduler
  that reads MemAvailable adapts to that; a fixed count does not.
- **Soundness.** Nothing is skipped. Checks with fixed waits, such as `test_watch.sh`, have less margin on a busier
  machine (`.agents/ssot/tests.md`).

### 3.8 The slowest scripts

- **`test_vscode.sh`.** Under debug_checked it is the longest single check once std's runs are split. Its node script
  could run as three or four checks, each with its own copy of the fixture, if its sections are independent. Its index
  of every std module, 18 s under release, could be shared with api-docs. Under the release compiler the script takes 66
  s, and neither change matters.
- **`test_query.sh`, `test_cove_test.sh`, `test_mocks.sh`.** They spend their time in `cove`, at 5 to 17 times the
  release time. A faster compiler is the change that counts; splitting them would help only the full tier.

### 3.9 Process

- **Targeted checks while iterating.** A worker changing the formatter runs the formatter's checks, a document's author
  that document's blocks. A filter in `run.sh` (3.3) makes that a one-line command.
- **No full run after a docs-only fix.** Without the cache of 3.4, the document's blocks, the site and, for `docs/api/`,
  api-docs cover it. With the cache it happens by itself.
- **The per-branch rule of stacks.** Today each branch of a stack runs the full suite after a restack: 5 runs in the
  measured series, about 2.5 hours. Running the fast tier on lower branches and the full tier on the tip would save
  about 22 minutes per lower branch, 66 for a stack of four. The trade-off: a lower branch's merge on main could fail a
  check that only the sanitizers catch, which only the tip's run would see. `merge.sh` merges a whole stack in one run,
  so main ends at the tested tip. The untested state shows only to a bisect over main's merges, or when `merge.sh` stops
  partway. This is the user's call.
- **Reviewers.** Review agents already run only targeted checks under the lock. They need no full runs.

## 4. Prior art

- **Bazel, Buck and Pants** cache a test's result under a hash of all its inputs, the test binary included, and rerun
  only tests whose inputs changed. Pants adds `--changed-since` with transitive dependents. Their soundness rests on
  declared inputs and sandboxing, which this repository's shell checks lack; 3.4's key stands in for both.
- **nx and Turborepo** hash each task's inputs and replay a cached output, the same idea for JavaScript monorepos.
- **Google's TAP** selects tests by the build graph and batches changes. Its tests are small units, so the graph is
  fine-grained. Here one compiler binary feeds every check, so the graph has one node that everything depends on.
- **Ekstazi** (Gligoric, Eloussi and Marinov, ISSTA 2015) records which files each test reads and checksums compiled
  classes without their debug information. It is safe for the dependencies it tracks. 3.6's binary comparison is its C++
  analogue, and section 2.5 shows what it would select here.
- **Meta's predictive test selection** (Machalica and others, ICSE-SEIP 2019) learns which tests a change is likely to
  fail. It halved testing cost while still reporting over 99.9 % of faulty changes. It is not exact by design, so it
  conflicts with this project's first principle.
- **LLVM's lit** takes `--filter` for targeted runs, and LLVM's pre-merge testing picks the projects to test from the
  directories a change touches. That is 3.6's selection by directory, at the level of whole projects.

The common thread: selection pays where tests are many and each covers little. Caching pays where most changes leave
most inputs alone. This suite is the opposite case for `src/`: one binary, and checks that each run most of it.

## 5. Ranking and the most common case

The most common case is a branch that changes `src/`, its documents and a few tests: 57 % of branches change `src/`, and
a feature change updates the spec and its pages in the same change. Today it costs about four full runs: after
implementing, after a review round, after a docs fix, and once on the restack. That is about 120 minutes, plus the wait
for the lock.

| Rank | Option | A full run | Per feature | Effort |
|---|---|---|---|---|
| 1 | 3.1 and 3.2: std split, and the checks of 3.2 on release | 26.0 min | 104 min | about 60 lines |
| 2 | 3.7: jobs admitted by memory, 6 at once | 19.5 min | 78 min | about 30 lines |
| 3 | 3.3: a fast tier while iterating, the full tier once per branch | fast: about 6 min | 38 min | about 50 lines |
| 4 | 3.4: results cached by their inputs | about 2 min after a docs or test fix | 34 min | 150 to 250 lines |
| 5 | 3.5: the header cache seeded per run | about 2 min less, full tier | a few minutes less | about 15 lines |
| — | 3.6: selection by coverage of `src/` | about 1 min less | about 4 min less | 300 to 400 lines, a build |

Each row includes the rows above it. Row 3 is a fast run after implementing, one after the review fixes, the full tier
before merging, and a fast run on the restack. Row 4 assumes that one of the four runs follows a fix to documents or
tests only, as workers' runs after docs-only fixes do today. If the user keeps the full suite on every branch of a
restack, rows 3 and 4 rise by about 13 minutes, to 51 and 47.

Without the tiers, rows 1, 2 and 4 give about 60 minutes per feature: three full runs and one cached run.

Three steps come first, as they cost little and change no rule: copying `tests/std` without `build/` (2.11), splitting
std's runs (3.1), and measuring a header cache seeded per run (3.5) on one full run. Using the seed for good needs the
user's agreement on reusing caches (section 6).

A sanitized compiler built at `-O1` may change the ranking. ASan's documentation gives a typical slowdown of 2 and
recommends `-O1` or higher; UBSan adds its own cost. The 3 to 11 measured here compare `-O0` with `-O2` as well. If a
sanitized `-O1` build came near 2, the full tier would come near the fast tier, and 3.3 would matter less. It was not
built here, as the brief ruled out sanitized builds of `cove` for their memory. It takes about 15 s to build in a
scratch directory and one guarded run to measure.

## 6. Decisions for the user

These recommendations change a user rule or decision, or need one:

1. **Where the sanitizers must run.** `make test` today runs every check on debug_checked. `tests/CLAUDE.md` counts its
   ASan and UBSan reports as failures in every check. 3.2 moves some checks to the release compiler, and 3.3 runs a
   whole tier on it. Is a sanitized run once per branch, and of the compiler tests in every full run, enough?
2. **The per-branch rule of stacks** (`merge.sh`, the merge-layout rule). Must every branch of a restacked stack pass
   the full suite, or may lower branches pass the fast tier while the tip passes the full one (3.9)?
3. **The cap of 4 jobs.** `CLAUDE.md` states it, and it was set after WSL crashed from memory. May `run.sh` admit checks
   by MemAvailable instead, up to 6 or 8 (3.7)?
4. **Reusing caches across runs.** Each check now starts in a fresh directory. May the suite reuse `cove`'s header cache
   and build directories (3.5), and a result cache keyed on inputs (3.4), with a clean run on the stack's tip?
5. **A sanitized `-O1` build.** May a worker build one in a scratch directory to measure it (section 5)? If it is fast
   enough, should it replace debug_checked's `-O0` in `make test`?
