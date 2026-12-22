# std's Runs per Test Tier — Implementation Plan

## Overview

`make test` (release cove, about 9 minutes) and `make test-checked` (sanitized `-O1` cove, about 28 minutes) both run std's tests in up to 14 configurations, each a check of [tests/run.sh](tests/run.sh). The user decided on 2026-12-22 that `make test` runs only the four that change how all of std is built: `std debug`, `std --release`, `std --release --cflag -UNDEBUG` and `std-ubsan debug`. The other ten, here called **std's target runs**, change only which target files and `#if` branches std compiles: the x86-64 levels v2, v3 and v4 with their flags, the two `COVE_STD_NO_RUNTIME_SIMD` runs, and the AArch64 and RISC-V 64 runs under QEMU (on an AArch64 host: `-march=armv8-a+crc` and the two RISC-V runs, three in all). `make test-checked` keeps all of them. A worker who changes such code runs them with `make test ONLY='std*'`.

The change lives in `tests/run.sh` and the [Makefile](Makefile#L140): a new script option `STD_TARGETS` (`0` or `1`, default `1`), which `make test` sets to `0` and `make test-checked` to `1`. With `STD_TARGETS=0` and no `ONLY`, `start_std_runs` leaves the target runs out and counts them; the run's first and last lines say so. `ONLY` keeps choosing among every check, the target runs included. The Dockerfile's test stage, which CI runs on every push, keeps every run. The documents that list std's configurations change with it, and the decision goes into [.agents/ssot/tests.md](.agents/ssot/tests.md).

**Budget (hard):** `tests/run.sh` has 730 code lines today (lines that are neither blank nor only a comment). The diff may add at most 24 code lines, so the file ends at no more than 754. The Makefile may grow by at most 3 code lines. The Dockerfile changes one line and its comment and gains no code line. With comments, `tests/run.sh` grows by about 35 lines. Documents are outside the budget.

---

## Architecture Decisions

### 1. The Makefile tells `tests/run.sh` which std runs to start, through `STD_TARGETS`

`tests/run.sh` reads `STD_TARGETS`: `1`, the default when it is unset or empty, starts every std run, as today. `0` leaves out the target runs unless `ONLY` is given. Any other value is an error with status 2, as `FRESH` checks its values ([tests/run.sh:150-156](tests/run.sh#L150)).

The Makefile sets it per target with `override`, beside `TEST_CACHE` ([Makefile:151-152](Makefile#L151)), which is the precedent: `test: override STD_TARGETS := 0` and `test-checked: override STD_TARGETS := 1`. The recipe passes it to `tests/run.sh` as it passes `TEST_CACHE`. A direct `tests/run.sh` call, the Docker test stage's included, runs every std run unless it sets `STD_TARGETS=0`.[^why-flag]

### 2. One flag in the main shell answers "are the target runs left out?"

Right after `STD_TARGETS` is checked, the main shell sets `targets_left_out` once:

```bash
targets_left_out=0    # 1 when std's target runs are not started: STD_TARGETS=0 and no ONLY
((STD_TARGETS)) || [ -n "${ONLY:-}" ] || targets_left_out=1
```

The first line, `start_std_runs` and the last line read `targets_left_out` and nothing else, so the rule has one place.

| `STD_TARGETS` | `ONLY` | target runs | example call |
|---|---|---|---|
| `0` | unset | left out, counted | `make test` |
| `0` | `std*` | the ones `ONLY` matches | `make test ONLY='std*'` |
| `0` | `run/*` | none, as `ONLY` matches none | `make test ONLY='run/*'` |
| `1` | unset | all | `make test-checked`, Docker's `tests/run.sh` |

### 3. `start_std_runs` takes whether its runs are target runs

`start_std_runs` ([tests/run.sh:1086-1095](tests/run.sh#L1086)) gets a first argument, `1` for target runs and `0` for the others. When it is `1` and `targets_left_out` is `1`, the function adds the number of its runs to `left_out_runs` and returns without starting any. Otherwise it starts each run with `start_check`, as today, so `ONLY` and the result cache treat a target run like any other check.

The wider runs move from `std_runs` into a new array, `target_runs` ([tests/run.sh:1062-1065](tests/run.sh#L1062)). The order of starts stays: the four other runs, then the native target runs, then the other checks, then the cross runs alone at the end (`JOBS=1`, [tests/run.sh:1153-1155](tests/run.sh#L1153)).[^order]

### 4. The first and last lines say what was left out

With `targets_left_out` at `1`, the first line ([tests/run.sh:140](tests/run.sh#L140)) adds a part between the compiler's kind and the admission, and the last line (`print_summary`, [tests/run.sh:973-990](tests/run.sh#L973)) adds the count after the cache's parts:

```text
tests/run.sh: <path>/build/release/cove, without sanitizers; std's target runs left out (STD_TARGETS=0; ONLY='std*' runs them); up to 13 checks at once, within <n> MB (MemAvailable less 5120 MB, at most MemFree less 2048 MB under WSL)
...
703 passed, 0 failed, 0 skipped in <time>; std's 10 target runs left out (STD_TARGETS=0)
```

With `targets_left_out` at `0`, both lines are as today.[^two-lines]

### 5. `std/counts` and the result cache need no change

`check_std_counts` ([tests/run.sh:437-459](tests/run.sh#L437)) compares every std run that passed with `std debug`, from the `ok` lines of this run. With four runs it compares three; with `ONLY='std*'` it compares all. The code stays as it is.

The result cache keeps its keys. A std run's key holds its own name and command, which do not depend on which other runs start. `std/counts` is computed in every run from that run's lines, never kept. Only `make test` keeps a cache; `make test-checked` and the Docker test stage keep none. So a cached pass never stands for a run of another set. `STD_TARGETS` joins `VOLATILE` ([tests/run.sh:201](tests/run.sh#L201)), beside `JOBS`, `ONLY`, `FAILURES` and `FRESH`, as an option that chooses which checks run and changes no check's result.[^cache-replace]

### 6. CI keeps every std run

The Dockerfile's test stage runs `STD_TARGETS=1 bash tests/run.sh /usr/local/bin/cove`, so CI keeps all of std's runs on both runners. `STD_TARGETS=1` is written out, though it is the default, so the stage's choice reads at its own line. CI is then the only run per push of std's target runs, and on its Arm runner the only native run of AArch64's target files and of `-march=armv8-a+crc`.[^ci]

### 7. Rules that change, and where they are read

The rule **"`make test` runs std's tests in every configuration"** is read in these places, all of them documents and comments; no code but `start_std_runs` depends on it:

- `tests/run.sh`'s header comment ([tests/run.sh:16-31](tests/run.sh#L16) and [52-56](tests/run.sh#L52));
- the Makefile's comment ([Makefile:140-148](Makefile#L140));
- [CLAUDE.md:17](CLAUDE.md#L17), [tests/CLAUDE.md:7](tests/CLAUDE.md#L7) and its CI paragraph ([tests/CLAUDE.md:15](tests/CLAUDE.md#L15));
- [.agents/ssot/tests.md:3](.agents/ssot/tests.md#L3) and its `cross-arch-std-tests` paragraph ([.agents/ssot/tests.md:39](.agents/ssot/tests.md#L39)), the index line ([.agents/ssot/README.md:81](.agents/ssot/README.md#L81)), [.agents/ssot/simd-in-std.md:3](.agents/ssot/simd-in-std.md#L3) and [45](.agents/ssot/simd-in-std.md#L45), [.agents/ssot/target-files.md:16](.agents/ssot/target-files.md#L16);
- [README.md:132](README.md#L132) and [141](README.md#L141), [docs/build/compiling.md:112-116](docs/build/compiling.md#L112), [docs/build/container-images.md:64-66](docs/build/container-images.md#L64), [ROADMAP.md:262](ROADMAP.md#L262) and [290](ROADMAP.md#L290);
- the cache audit's command in [tests/CLAUDE.md:7](tests/CLAUDE.md#L7), which runs `make test FRESH=1` to cover every check and now needs `ONLY='*'`.

Each changes as `## Documentation Impact` says.

---

## Internal Structure

The new option, after `JOBS`'s check and before the first line ([tests/run.sh:132-140](tests/run.sh#L132)):

```bash
# 1, the default, starts every std run; 0, as `make test` sets it, leaves out std's target runs, those that only change
# which target files and #if branches std compiles, unless ONLY is given (start_std_runs).
STD_TARGETS=${STD_TARGETS:-1}

if [ "$STD_TARGETS" != 0 ] && [ "$STD_TARGETS" != 1 ]; then
    echo "tests/run.sh: STD_TARGETS must be 0 or 1, not '$STD_TARGETS'" >&2
    exit 2
fi

targets_left_out=0    # 1 when std's target runs are not started: STD_TARGETS=0 and no ONLY
((STD_TARGETS)) || [ -n "${ONLY:-}" ] || targets_left_out=1
left_out_runs=0       # how many target runs were left out, for the last line
std_set=""            # what the first line says of std's runs
((targets_left_out)) && std_set="; std's target runs left out (STD_TARGETS=0; ONLY='std*' runs them)"

...
echo "tests/run.sh: $COVE, $kind$std_set; $admission"
```

`start_std_runs`:

```bash
# Starts a std run for each argument after the first, <copy>|<needs>|<options>. $1 is 1 when they are target runs,
# which are left out, and counted for the last line, when targets_left_out is 1.
start_std_runs() {
    local target=$1 entry copy needs options
    shift

    if ((target && targets_left_out)); then
        left_out_runs=$((left_out_runs + $#))
        return
    fi

    for entry; do
        ...    # unchanged
    done
}
```

The starts, replacing [tests/run.sh:1062-1065](tests/run.sh#L1062), [1097](tests/run.sh#L1097) and [1155](tests/run.sh#L1155):

```bash
target_runs=()
for entry in "${wide[@]}"; do
    # The flags are unquoted on purpose: each gets its own --cflag.
    target_runs+=("std|${entry%%|*}|--release --cflag -UNDEBUG$(printf ' --cflag %s' ${entry#*|})")
done
...
start_std_runs 0 "${std_runs[@]}"
start_std_runs 1 "${target_runs[@]}"
...
JOBS=1
start_std_runs 1 "${cross_runs[@]}"
```

`print_summary`, after the `cache_note` line:

```bash
((left_out_runs > 0)) && printf "; std's %d target runs left out (STD_TARGETS=0)" "$left_out_runs"
```

---

## Ordered Implementation Steps

1. **`tests/run.sh`: the option.** Add the block of `## Internal Structure` after `JOBS=$((10#$JOBS))` ([tests/run.sh:132](tests/run.sh#L132)) and before the `admission` lines, and change the first line's `echo` to include `$std_set`. Check: `grep -n 'STD_TARGETS' tests/run.sh` shows the default, the check and the `targets_left_out` line.
2. **`tests/run.sh`: `VOLATILE`.** Add `STD_TARGETS` after `FRESH` in `VOLATILE` ([tests/run.sh:201](tests/run.sh#L201)), and add "which std runs start" to the comment's list of the script's options above it. Check: `grep -c 'FRESH|STD_TARGETS|' tests/run.sh` prints 1.
3. **`tests/run.sh`: the target runs.** Add `target_runs=()` before the `wide` loop, make the loop append to `target_runs`, give `start_std_runs` its first argument as in `## Internal Structure`, and change the two existing calls to `start_std_runs 0 "${std_runs[@]}"` and `start_std_runs 1 "${cross_runs[@]}"`, adding `start_std_runs 1 "${target_runs[@]}"` right after the first. Update the comments at [tests/run.sh:1029-1047](tests/run.sh#L1029) and [1067-1070](tests/run.sh#L1067) to say that the wider runs and the cross runs are std's target runs, left out with `STD_TARGETS=0` unless `ONLY` is given. Check: `grep -n 'start_std_runs ' tests/run.sh` shows three calls, with `0`, `1`, `1`.
4. **`tests/run.sh`: the last line.** Add the `left_out_runs` line to `print_summary` after `printf '%s' "$cache_note"`. Check: `bash -n tests/run.sh`.
5. **`tests/run.sh`: the header comment.** At the end of the `tests/std/` entry ([tests/run.sh:16-29](tests/run.sh#L16)), add: "The runs with wider instruction sets, with COVE_STD_NO_RUNTIME_SIMD and for other architectures are std's target runs: with STD_TARGETS=0, as `make test` sets it, they start only where ONLY is given, and the first and last lines say they were left out." In the paragraph at [tests/run.sh:52](tests/run.sh#L52), after the sentence naming the two tiers, add: "`make test` sets STD_TARGETS=0 and `make test-checked` STD_TARGETS=1, the default." Check: the code-line count of `tests/run.sh` (`grep -cvE '^\s*(#|$)' tests/run.sh`) is at most 754.
6. **Makefile.** Add `test: override STD_TARGETS := 0` and `test-checked: override STD_TARGETS := 1` after the `TEST_CACHE` lines ([Makefile:151-152](Makefile#L151)), and pass `STD_TARGETS=$(STD_TARGETS)` before `TEST_CACHE=$(TEST_CACHE)` in the recipe ([Makefile:155](Makefile#L155)). In the comment above ([Makefile:140-148](Makefile#L140)), add: "`make test` runs std's tests in debug, release, release with asserts and under UBSan only, leaving out its target runs (wider instruction sets, COVE_STD_NO_RUNTIME_SIMD, other architectures) unless ONLY names them; `make test-checked` runs them all." Check: `make -n test | grep -c 'STD_TARGETS=0'` and `make -n test-checked | grep -c 'STD_TARGETS=1'` each print 1 (dry runs, which build and run nothing).
7. **Dockerfile.** Change the last line of the test stage ([Dockerfile:90](Dockerfile#L90)) to `RUN STD_TARGETS=1 bash tests/run.sh /usr/local/bin/cove`, and put above it: "# Every std run, its target runs included (tests/CLAUDE.md, Container image and CI): CI is the only run of them per push, and its Arm runner the only native run of AArch64's target files." Check: `grep -n 'STD_TARGETS=1' Dockerfile`.
8. **Documents.** Make the changes `## Documentation Impact` lists, in that order. Check: `grep -rn 'with the host.s wider instruction sets and under QEMU' CLAUDE.md` finds nothing; `grep -rln "ONLY='std\*'" CLAUDE.md tests/CLAUDE.md .agents/ssot/tests.md docs/build/compiling.md` lists all four.
9. **Verify** as `## Verification` says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Makefile` |
| Modify | `Dockerfile` |
| Modify | `CLAUDE.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/target-files.md` |
| Modify | `README.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/build/container-images.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

Counts are for an x86-64 host whose processor has every wider set and whose machine has the cross tools, as the development machine does; on an AArch64 host the target runs number three. None of these is unit-testable: `tests/run.sh` has no harness of its own, so each is checked by hand as `## Verification` says, as plan `test-tiers` did.

| Call | std runs started | first line adds | last line adds |
|---|---|---|---|
| `make test` | `std debug`, `std --release`, `std --release --cflag -UNDEBUG`, `std-ubsan debug` | `; std's target runs left out (STD_TARGETS=0; ONLY='std*' runs them)` | `; std's 10 target runs left out (STD_TARGETS=0)` |
| `make test ONLY='std*'` | all 14, the cross runs alone at the end | nothing | `; ONLY selected 14 of <n> checks`, `<n>` counting the target runs |
| `make test ONLY='std*x86-64-v3*'` | `std --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul` | nothing | `; ONLY selected 1 of <n> checks` |
| `make test ONLY='run/*'` | none | nothing | `; ONLY selected <k> of <n> checks` |
| `make test-checked` | all 14 | nothing | nothing new |
| `bash tests/run.sh build/release/cove`, as the Docker stage runs it | all 14 | nothing | nothing new |
| `STD_TARGETS=2 tests/run.sh build/release/cove` | none | — | prints `tests/run.sh: STD_TARGETS must be 0 or 1, not '2'` on standard error and exits with status 2 |

`std/counts`:

- `make test`: compares `std --release`, `std --release --cflag -UNDEBUG` and `std-ubsan debug` with `std debug`, and reports `ok std/counts` when they agree.
- A `[[test]]` that only `#ifdef __AVX2__` compiles: `make test` passes `std/counts`, as none of its four runs defines `__AVX2__`; `make test ONLY='std*'` and `make test-checked` fail it, naming the `-march=x86-64-v3` run's count against `std debug`'s.

The result cache, in `make test`:

- After a `make test` that passed, a second `make test` with nothing changed prints the four std runs `(cached)` and still adds the target runs' count to its last line.
- A cached pass of `std debug` from `make test ONLY='std*'` is taken by a later `make test`, as its key is the same.

---

## Verification

Build the release cove in the worktree first (`make PROFILE=release`). Run every `make test` through the memory guard, one at a time, as for any full run.

1. `bash -n tests/run.sh`; `grep -cvE '^\s*(#|$)' tests/run.sh` prints at most 754; the Makefile's code lines grew by at most 3 (`git diff --stat` and a count of its non-comment lines before and after).
2. `make -n test | grep 'STD_TARGETS=0'` and `make -n test-checked | grep 'STD_TARGETS=1'` each find the recipe line.
3. `STD_TARGETS=2 tests/run.sh build/release/cove; echo $?` prints the error line and `2`.
4. `make test ONLY='std?debug'`: the first line has no `left out` part, one std run starts, and the last line ends `; ONLY selected 1 of <n> checks`.
5. `make test FRESH=1`: four std runs, `ok std/counts`, the first and last lines of `## Expected Behaviour`, no failure. Record the time and the lowest MemAvailable in `## Implementation Notes`, beside the 9 min 10 s before.
6. `make test ONLY='std*'`: 14 std runs, the five cross runs last and one at a time, `ok std/counts`. Record the time.
7. `make test` again with nothing changed: the four std runs `(cached)`, the target runs' count in the last line.
8. `make test-checked` is not run on the branch: it runs once on the stack's tip after the restack (user decision, 2026-12-21). The Docker stage is checked by CI after the push.

---

## Documentation Impact

Each item names the text to change; keep the surrounding sentences as they are, and write by [WRITING.md](WRITING.md).

- **[CLAUDE.md:17](CLAUDE.md#L17)** (Building and testing). Replace "and std's tests in debug, release, under UBSan, with the host's wider instruction sets and under QEMU for AArch64 and RISC-V 64" with "and std's tests in debug, `--release`, `--release --cflag -UNDEBUG` and under UBSan". After "every check counts as a failure", add: "It also runs std's target runs, which change only which target files and `#if` branches std compiles: with the host's wider instruction sets, with `COVE_STD_NO_RUNTIME_SIMD`, and under QEMU for AArch64 and RISC-V 64 (user decision, 2026-12-22)." In the `ONLY` sentence, after "such as `run/*` or `project/test_query`", add "chosen among every check, so `make test ONLY='std*'` runs std's target runs too; run it after changing what they test ([tests/CLAUDE.md](tests/CLAUDE.md), Targeted checks)".
- **[tests/CLAUDE.md:7](tests/CLAUDE.md#L7)**.
    - After "exits with status 2 when it selects none.", add: "`make test` sets `STD_TARGETS=0`, which leaves out std's target runs, those with the host's wider instruction sets, with `COVE_STD_NO_RUNTIME_SIMD` and for AArch64 and RISC-V 64 (user decision, 2026-12-22), and says so in its first line and, with their count, in its last; `ONLY` chooses among every check, those runs included, so `make test ONLY='std*'` runs all of std's runs. `make test-checked` sets `STD_TARGETS=1`, and a direct `tests/run.sh` call, the Docker test stage's included, starts them unless `STD_TARGETS=0`; any value but `0` or `1` is an error with status 2."
    - In the cache audit's command, replace `make test FRESH=1` with `make test FRESH=1 ONLY='*'`, and after the command add "(`ONLY='*'` includes std's target runs)".
    - Mark the target runs in the long sentence on `tests/std` as conditional, keeping their list: replace "and again as `--release --cflag -UNDEBUG` with the host's wider instruction sets" with "and, unless `STD_TARGETS=0`, again as `--release --cflag -UNDEBUG` with the host's wider instruction sets"; replace "on x86-64 also once with `-DCOVE_STD_NO_RUNTIME_SIMD`" with "unless `STD_TARGETS=0`, on x86-64 also once with `-DCOVE_STD_NO_RUNTIME_SIMD`"; and replace "and for AArch64 (`aarch64-linux-gnu`:" with "and, unless `STD_TARGETS=0`, for AArch64 (`aarch64-linux-gnu`:".
- **[tests/CLAUDE.md](tests/CLAUDE.md), Targeted checks.** Add a second paragraph: "A change to std's target files (`lib/std/**/*.<arch>.cove`), to an `#if` on an instruction set's macro or on `COVE_STD_NO_RUNTIME_SIMD` in `lib/std` (today also in `bitset.cove`, `string.cove`, `text/utf8.cove` and `hash/crc32/portable.cove`), or to how cove picks target files (`src/modules/module_graph.cpp`) or compiles `[[cpu]]` copies (spec 7.18), runs `make test ONLY='std*'`, as `make test` alone leaves out std's target runs, which test them (user decision, 2026-12-22)."
- **[tests/CLAUDE.md:15](tests/CLAUDE.md#L15)** (Container image and CI). Replace "then running `tests/run.sh` against the installed compiler" with "then running `tests/run.sh` against the installed compiler with `STD_TARGETS=1`, every std run, as CI is the only run of std's target runs per push and its Arm runner the only native run of AArch64's target files,".
- **[.agents/ssot/tests.md](.agents/ssot/tests.md)**.
    - The summary line (line 3): replace "`make test` runs std's tests under UBSan too, and on AArch64 and RISC-V 64 under QEMU" with "`make test` runs std's tests in debug, release, release with asserts and under UBSan; `make test-checked` and CI also run its target runs (wider instruction sets, `COVE_STD_NO_RUNTIME_SIMD`, AArch64 and RISC-V 64 under QEMU), which `make test` runs where `ONLY` names them".
    - After the Result cache paragraph (line 25), add a decision: "std's runs per tier (user decision, 2026-12-22, after the fast run measured each std configuration at 40 to 50 s and the five cross runs, alone at the end, at about 3.6 of its 9 min 10 s): `make test` runs only std's four runs that change how all of std is built, debug, `--release`, `--release --cflag -UNDEBUG` and UBSan; `make test-checked` keeps all; the ten target runs, the x86-64 levels with their flags, the two `COVE_STD_NO_RUNTIME_SIMD` runs and the AArch64 and RISC-V 64 runs, change only which target files and `#if` lines std picks, in about ten files, and a worker who touches such code runs them with `make test ONLY='std*'` ([tests/CLAUDE.md](../../tests/CLAUDE.md), Targeted checks). A follow-up plan is to run them in `make test` on just the tests whose generated C differs from the debug run's, the compiler reporting which modules differ."
    - In the `cross-arch-std-tests` paragraph (line 39), after "std's tests run in `make test`", add "(since 2026-12-22 in `make test-checked`, CI and `make test ONLY=…` only, above)".
    - After the `test-result-cache` plan choices (line 47), add: "From plan `std-fast-matrix` (2026-12-22), plan choices open to change: `tests/run.sh` reads `STD_TARGETS`, `1` by default, `0` leaving the target runs out unless `ONLY` is given, any other value an error with status 2; the Makefile sets it with `override`, `0` for `make test` and `1` for `make test-checked`, so neither takes it from the command line, and `ONLY='*'` or `ONLY='std*'` runs the target runs on the release cove; `start_std_runs` takes whether its runs are target runs; the first line says the target runs were left out and the last line how many; `STD_TARGETS` is in `VOLATILE`, as a std run's key holds its own name and command and `std/counts` is never cached; the Docker test stage sets `STD_TARGETS=1`, so CI keeps every run."
    - Known gaps: add "- std's runs per tier: `make test` without `ONLY` does not build std's target files of other architectures, its `#if` branches for the wider instruction sets or its choices under `COVE_STD_NO_RUNTIME_SIMD`, and `std/counts` compares only its four runs, so a test only a target run compiles is not counted; a change there that skips `make test ONLY='std*'` shows in `make test-checked` on the stack's tip or in CI. The first and last lines of `make test` say the target runs were left out."
- **[.agents/ssot/README.md:81](.agents/ssot/README.md#L81)**. Replace "`make test` runs std's tests under UBSan too, and on AArch64 and RISC-V 64 under QEMU" with "`make test` runs std's tests under UBSan too; `make test-checked` and CI also with wider instruction sets and on AArch64 and RISC-V 64 under QEMU, `make test` where `ONLY` names those runs".
- **[.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)**. Line 3: replace "and `make test` runs std's tests again with the host's wider flags and with the macro" with "and `make test-checked`, CI and `make test ONLY='std*'` run std's tests again with the host's wider flags and with the macro". Line 45: replace "in `make test` where the cross packages are installed" with "in `make test-checked` and `make test ONLY='std*'` where the cross packages are installed".
- **[.agents/ssot/target-files.md:16](.agents/ssot/target-files.md#L16)**. Replace "on an x86-64 host with the cross packages installed it also builds AArch64's" with "on an x86-64 host with the cross packages installed, `make test-checked` and `make test ONLY='std*'` also build AArch64's".
- **[README.md](README.md)**. Line 132: replace the comment "the same on build/debug_checked/cove, under ASan and UBSan" with "the same on build/debug_checked/cove, under ASan and UBSan, and std's tests in every configuration". Line 141: replace "It also runs std's tests for AArch64 and RISC-V 64 under QEMU's user mode" with "`make test-checked` also runs std's tests for AArch64 and RISC-V 64 under QEMU's user mode (`make test` where `ONLY` names those runs)".
- **[docs/build/compiling.md:112-116](docs/build/compiling.md#L112)**. Replace "The repository's `make test` runs std's tests this way" with "The repository's `make test-checked` and its container image's test stage run std's tests this way", and add at the paragraph's end: "`make test` runs these runs, and the runs with wider instruction sets, only where `ONLY` names them, as in `make test ONLY='std*'`."
- **[docs/build/container-images.md:64-66](docs/build/container-images.md#L64)**. Before "The test stage runs std's tests for the architectures other than the host's", add "The test stage runs every configuration of std's tests, those `make test` leaves out included."
- **[ROADMAP.md](ROADMAP.md)**. Line 262: replace "Done: `make test` runs std's tests for AArch64 and RISC-V 64" with "Done: `make test-checked` and CI run std's tests for AArch64 and RISC-V 64". Line 290: replace "and `make test` runs std's tests with `-march=x86-64-v2`" with "and `make test-checked` and CI run std's tests with `-march=x86-64-v2`".

No page of `docs/` is added or renamed, so `mkdocs.yml` does not change.

---

## Potential Challenges

- **A whole `make test` replaces the cache's directory** ([tests/run.sh:1007](tests/run.sh#L1007)), so it drops the target runs' passes that an earlier `make test ONLY='std*'` kept; they run again in the next `ONLY='std*'` only if nothing changed in between, which is rare, as a worker runs them again after changing `lib/`. Keep the rule as it is.[^cache-replace]
- **`ONLY='std-*'` also matches `std-ubsan debug`.** The documents name `std*` for all of std's runs and the cross runs' own names (`std-aarch64-linux-gnu …`) where one target is meant; nothing in the code depends on it.
- **The cross runs' `JOBS=1`** still follows the last other `start_check`; with the target runs left out, `start_std_runs 1 "${cross_runs[@]}"` returns at once and `JOBS=1` has no effect, which is right.

---

## Critical Files

- [tests/run.sh](tests/run.sh): the option checks ([150-156](tests/run.sh#L150)), the first line ([140](tests/run.sh#L140)), `VOLATILE` ([201](tests/run.sh#L201)), `check_std_run` and `check_std_counts` ([384-459](tests/run.sh#L384)), `start_check` and `selected` ([836-936](tests/run.sh#L836)), `print_summary` ([973-990](tests/run.sh#L973)), `keep_passes` ([998-1009](tests/run.sh#L998)), the std tables and starts ([1029-1097](tests/run.sh#L1029), [1153-1155](tests/run.sh#L1153)).
- [Makefile:140-157](Makefile#L140): the test recipe and its per-target `TEST_CACHE`, the precedent for `STD_TARGETS`.
- [Dockerfile:54-90](Dockerfile#L54): the test stage.
- [plans/implemented/test-tiers.md](plans/implemented/test-tiers.md) and [plans/implemented/test-result-cache.md](plans/implemented/test-result-cache.md), with their Implementation Notes: why the cross runs run last, one at a time, and how keys and `VOLATILE` work.
- [.agents/ssot/tests.md](.agents/ssot/tests.md): the decisions this plan adds to.

---

## Non-Goals

- **Running the target runs in `make test` on the tests whose generated C differs from `std debug`'s**, with the compiler reporting which modules differ. That is the follow-up plan the user named; this plan only leaves the target runs out.
- **Changing `make test-checked`.** It keeps all 14 runs.
- **Offering `make test STD_TARGETS=1`.** `ONLY='std*'` or `ONLY='*'` does it; the Makefile's `override` keeps one way.[^why-flag]
- **Changing the cache's keys or its replace rule** (decision 5).

---

## Notes

[^why-flag]: The other way was to derive the set from whether the cove has sanitizers, which `tests/run.sh` already knows. The Docker test stage runs the release cove, so it would have dropped to four runs without a further switch, and the first line would have said "without sanitizers" without saying what that leaves out. A flag set by the Makefile names the choice where it is made, says it in the first line, and keeps the default of a direct call at every run, so no caller loses coverage without asking. `override` follows `TEST_CACHE` and keeps the developer's environment or command line from changing either tier's set; `ONLY` is the one way to choose checks by hand.

[^order]: The native target runs start right after the four other std runs, as the wider runs do today, because they are heavy and long; starting them later would leave them running after the light checks end. The cross runs stay alone at the end, one at a time, for the QEMU core dumps `plans/implemented/test-tiers.md` (Implementation Notes) measured.

[^two-lines]: The first line is required to say what the run runs; it is printed before the std tables are built, so it gives no count. The last line is the one a worker reads and pastes, and `start_std_runs` knows the count by then. A run with `ONLY` already says how many checks it selected, so it adds nothing.

[^cache-replace]: `keep_passes` replaces the run stamp's directory after a whole run without `ONLY`, so that it holds one file per check of that run. Keeping the target runs' files through a `make test` would mean either never pruning within a run stamp or pruning by a list of the checks left out; neither is worth it for a rerun that happens only when nothing changed. The keys need no tier: they already hold each check's name and command, the only tier with a cache is `make test`, and `std/counts` is never cached.

[^ci]: After this change, the target runs run per stack in `make test-checked` on the stack's tip and per push in CI. Dropping them from CI too would leave a regression in an AArch64 or RISC-V target file, or in an x86-64 `#if` branch, unseen until the next stack's tip, and the Arm runner is the only place AArch64's target files run on real hardware. CI's time is nobody's wait at the desk and stays what it is today. This is a proposal in the report, for the user to confirm.

---

## Implementation Notes

- **Measured (Verification 5 to 7), on the 24-CPU, 16 GB WSL machine, release cove, through the guard.** `make test FRESH=1`: `712 passed, 0 failed, 0 skipped in 5 min 28 s; std's 10 target runs left out (STD_TARGETS=0)`, against 9 min 10 s before; four std runs and `ok std/counts`; the lowest MemAvailable the guard sampled 7211 MB, the highest footprint (MemTotal less MemFree) 13254 MB, the guard evicting the page cache at 12 GB as usual. `make test` again with nothing changed: the four std runs `(cached)`, `712 passed, 0 failed, 0 skipped in 9.5 s; 711 passes taken from earlier runs (FRESH=1 runs every check); std's 10 target runs left out (STD_TARGETS=0)`. `make test FRESH=1 ONLY='std*'`: all 14 std runs, the five cross runs last and one at a time, `ok std/counts`, `15 passed, 0 failed, 0 skipped in 7 min 21 s; ONLY selected 14 of 743 checks`; lowest MemAvailable 6979 MB. Its admission had about 2.1 GB of headroom (MemFree less 2048 MB under WSL), two heavy checks' peaks, so the native std runs went about two at a time.
- **Verification 3 and 4.** `STD_TARGETS=2` and `STD_TARGETS=x` print the error line and exit with status 2; `make test ONLY='std?debug'` prints no `left out` part, runs one std run and ends `; ONLY selected 1 of 743 checks`.
- **Two stale lines outside `## Documentation Impact`.** `.agents/ssot/std-math.md`'s gap line said AArch64's correctness runs under QEMU in `make test`; it now names `make test-checked`, CI and `make test ONLY='std*'`. In `.agents/ssot/target-files.md`, the plan's replacement made the verb's subject plural, so "runs them" became "run them".
- **`docs/build/container-images.md`.** The added sentence is followed by "It runs std's tests for the architectures…" rather than a second "The test stage runs…".
- **Comments of `tests/run.sh`.** The comment above the `wide` table, which now starts with "Then std's target runs…", and the cache comment above `VOLATILE` were reflowed to the 120 columns their lines had; no other words changed.
- **Audit round 1 fix: the Targeted checks paragraph of `tests/CLAUDE.md`.** The plan's text named `bitset.cove`, `string.cove`, `text/utf8.cove` and `hash/crc32/portable.cove` as holding `#if` lines on instruction-set macros or `COVE_STD_NO_RUNTIME_SIMD`, but those mention the macro only in doc comments; every such `#if` of `lib/std` is in a target file, and the code only target runs compile is also in nine tests of `tests/std/source` (`#if defined(__x86_64__)`, `__AVX2__`, `__aarch64__` and the like), which it did not name. It also named `[[cpu]]` copies, which neither `lib/std` nor `tests/std` uses and whose tests (`tests/run/cpu_copies`, `tests/diagnostics/cpu_attribute_copies`) `make test` always runs. Invariant restored: the paragraph names exactly what only a target run compiles, the target files, the tests with an `#if` on a predefined `__…__` macro or `COVE_STD_NO_RUNTIME_SIMD` (described by the `grep` that lists them, so the list does not go stale), and target-file selection in `src/modules/module_graph.cpp`; its only reader is a worker deciding whether to run `make test ONLY='std*'`, and no code reads it.

### User review (2026-12-22)

The user accepted the plan's choices and the worker's answers as recommended. Of the advisories, the grep in `tests/CLAUDE.md` that lists `tests/std/source`'s target-dependent tests now matches any `__` macro, so `__riscv` and `__ARM_*` count too; the others stay as they are. std's target runs stay out of `make test`, and the plan for running them on just the tests whose C differs is dropped.
