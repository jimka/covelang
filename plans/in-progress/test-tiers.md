# Test Tiers — Implementation Plan

## Overview

`make test` today runs every check of [tests/run.sh](tests/run.sh) on `build/debug_checked/cove`. That build has no optimization and runs under ASan and UBSan, so it is 3 to 11 times slower than the release build. `check_std` ([tests/run.sh:211](tests/run.sh#L211)) also runs std's 13 configurations one after another as a single check of about 29.5 minutes, which sets the length of the whole run. A full run takes about 32 minutes (`research/test-time.md`, sections 2.1 to 2.3).

This plan, the first of three, makes four changes, all in `tests/run.sh` and the [Makefile](Makefile):

- **Two tiers.** `make test` runs the suite on `build/release/cove`. A new target, `make test-checked`, runs the same suite on `build/debug_checked/cove`, where an ASan or UBSan report still fails a check. Each target builds its own compiler first.
- **std's runs as separate checks.** Each std configuration becomes its own check, in its own copy. A last result, `std/counts`, keeps today's rule that every run runs as many tests as the debug run. Copies of `tests/std` and `tests/simdutf` leave out their ignored `build/` directories.
- **Memory decides how many checks run.** A check starts only when its expected peak fits in the memory that is available, instead of at most 4 checks at a time. `JOBS` stays as an upper bound.
- **A filter for targeted runs.** `make test ONLY='run/* project/test_query'` runs only the checks whose names match.

The documents that describe `make test` and its rules change with the code. The user's decisions of 2026-12-21 go into [.agents/ssot/tests.md](.agents/ssot/tests.md): `make test` on release, the sanitized run once per stack on its tip, and at most one full run after a restack.

**Budget (hard):** `tests/run.sh` has 540 code lines today, counting non-blank lines that are not only a comment. It may grow to at most 610. The diff may add at most 200 code lines; most of them are `check_std`'s 80 lines, split and moved. The Makefile may grow by at most 6 code lines. With comments, `tests/run.sh` grows by about 120 lines. Documents are outside the budget.

---

## Architecture Decisions

### 1. The Makefile picks the compiler; `tests/run.sh` keeps taking it as its argument

`tests/run.sh` already takes the compiler as `$1`, and every check already reads it through `$COVE`. The project scripts get it as `$COVE`, and `gen_api.py` as an argument. No check names `build/debug_checked` itself.[^no-hardcoded] So the tier is only a question of which compiler the Makefile passes.

`test` and `test-checked` share one recipe, with a target-specific `TEST_PROFILE`. The recipe first runs a sub-make with `PROFILE=$(TEST_PROFILE)` to build that profile's `cove`, then runs `tests/run.sh $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove`. The `PROFILE` given to the outer make no longer affects which compiler the tests use. The precedent is `bench-compare` ([Makefile:246](Makefile#L246)), which builds a second compiler through `$(MAKE) PROFILE=release …`.

### 2. `tests/run.sh` asks the compiler whether it has sanitizers

The expected memory peaks depend on the compiler (decision 4). `tests/run.sh` learns whether the compiler has sanitizers by asking the sanitizer runtime itself: `ASAN_OPTIONS=help=1 "$COVE" help`. A cove built with ASan prints `Available flags for AddressSanitizer:` on standard error before its help text. A cove without ASan prints nothing there.[^probe]

The run's first line names the compiler and its kind, so every log says which tier ran (`## Expected Behaviour`).

### 3. Every std configuration is a check of its own, judged by itself and then by a last comparison of counts

`check_std` is replaced by `check_std_run`. Each call tests one configuration in its own copy:

1. If its instruction sets are missing from `/proc/cpuinfo`, it reports a `SKIP`.
2. For a cross target, it first builds and runs the empty program. On failure it reports a `SKIP` or a `FAIL`, by today's rule.
3. It copies `tests/std`, adds the copy's `cove.project` lines (UBSan or `--target`), and runs `cove test`.
4. It passes when the last line is `<p> passed, 0 failed, <s> skipped`, `p` is above 0, and `s` is above 0 exactly for plain `--release`. A passing run appends `<name>\t<p + s>` to `$TMP/std-counts`.

After every check has ended, the main shell runs `check_std_counts` once. It compares every count with `std debug`'s and reports `std/counts`. It runs only when a run other than `std debug` passed. If `std debug` has no count there, because it failed or `ONLY` left it out, it reports a `SKIP` that says so.[^counts-step]

The list of std runs is built in the main shell from today's `wide` and `cross` tables, which do not change. Each run is started with `start_check`. A missing instruction set or cross tool now gives one `SKIP` line per run that needs it, under that run's name.[^skip-per-run]

### 4. A check starts when its expected peak fits in the memory available

Each check has a class, `heavy` or `light`. Each class has an expected peak in MB, and the peaks depend on whether the compiler has sanitizers:

| Class | Checks | Release cove | Sanitized cove |
|---|---|---|---|
| `heavy` | every `cove test` of a project (std's runs, `simdutf`); every check that reads all of std (`fmt/std`, `api-docs`, `api/posix-gnu`, `api/examples`); `project/test_vscode` | 1000 | 1500 |
| `light` | every other check | 300 | 700 |

The numbers come from report section 2.8 and the `parallel-make-test` measurements.[^peaks] At the start of the run, `tests/run.sh` sets `memory_budget` to MemAvailable minus `MEMORY_RESERVE_MB=5120`.[^reserve] `start_check` starts a check of class `k` when either of these holds:

- No check is running. This keeps the run moving on a small machine.
- Fewer than `JOBS` checks are running, **and** the peaks of the running checks plus `k`'s peak fit in `memory_budget`, **and** MemAvailable now is at least `MEMORY_RESERVE_MB` plus `k`'s peak.

Otherwise it waits for a check to end (`wait -n`) and tries again. The first test plans for every running check reaching its peak. The second adapts when other programs on the machine take memory during the run. The scheduler reads only `/proc/meminfo` and does not depend on the guard script outside the repo.

`JOBS` becomes an upper bound. Its default is `nproc / 2 + 1`, the Makefile's own default for builds ([Makefile:22](Makefile#L22)), and `JOBS=n` replaces it.[^jobs-bound] No precedent in the repo schedules work by memory; the search for `MemAvailable` and `meminfo` found only the guard, which is outside the repo. This decision therefore adds a new pattern. It extends `start_check`, the precedent for starting checks, rather than adding a second scheduler.

### 5. One name per check, which `ONLY` matches

`start_check` takes the check's class and name before the function: `start_check <class> <name> <function> <args…>`. It sets `$check` to that name for the check's shell. Every check with a single result reports under `$check` instead of building its name again. A check with several results, such as `check_doc`, `check_simdutf` or `check_profile`, keeps naming its own results.

`ONLY` holds patterns separated by spaces. Each pattern is a bash glob matched against the whole name with `[[ $check == $pattern ]]`, where `*` also matches `/` and spaces, and `?` matches one character. The patterns are read once with `read -ra`, so the shell never expands them against files. A check whose name matches no pattern is left out and counted. `std/counts` is not a check `ONLY` selects: it follows the std runs that ran (decision 3).

| Check | Name |
|---|---|
| a std run | `std debug`, `std --release`, `std-ubsan debug`, `std-aarch64-linux-gnu --release --cflag -UNDEBUG`, … (today's result names) |
| the others of one piece | `fmt/std`, `simdutf`, `api-docs`, `api/posix-gnu`, `api/examples`, `tools` (today's `check_profile`), `site` |
| per directory or file | `run/<name>`, `errors/<name>`, `diagnostics/<name>`, `format/<name>`, `deps/<name>`, `project/test_<name>`, and a document's path such as `docs/tour.md` |

The last line of the run reports the selection, for example `; ONLY selected 3 of 724 checks`. When `ONLY` selects no check, `tests/run.sh` says so and exits with status 2, so a typo never looks like a passing run.

### 6. Copies hold a project's `cove.project` and `source/` only

A new helper, `copy_project <dir> <dest>`, copies `cove.project` and `source/`, which make up a project. It is used for every copy of `tests/std` (`check_std_run`, `check_fmt_std`) and of `tests/simdutf` (`check_simdutf`). The ignored `build/` directory, which holds 61 MB of header caches in the main tree and a worker's objects in worktrees, is left out. Each run then starts from the same files (report section 2.11).[^copy-shape]

### 7. Rules that change, and where they are read

- **"Every check runs on debug_checked, so a sanitizer report of cove fails `make test`."** It is read in `tests/run.sh`'s header comment (lines 56–58), [CLAUDE.md:17](CLAUDE.md#L17), [tests/CLAUDE.md:7](tests/CLAUDE.md#L7), [.agents/ssot/tests.md:21](.agents/ssot/tests.md#L21) and the ssot index line ([.agents/ssot/README.md:81](.agents/ssot/README.md#L81)). The rule now holds for `make test-checked`. `abort_on_error=1` stays in `tests/run.sh` for both tiers, and it is harmless for a cove without ASan.
- **"Checks run `JOBS` at a time, at most 4."** It is read in `tests/run.sh` (lines 48 and 71–75), the Makefile's comment (line 139), [CLAUDE.md:17](CLAUDE.md#L17), [tests/CLAUDE.md:7](tests/CLAUDE.md#L7), [README.md:130](README.md#L130) and the ssot index line. Decision 4 replaces it everywhere.
- **"std's runs are one check, judged by the debug run's count."** It is read in `check_std`, the ssot's `parallel-make-test` paragraph, and `tests/CLAUDE.md`. Decision 3 replaces it with `std/counts`.
- **"One `SKIP std-<triple>` line per missing target."** It is read in [docs/build/compiling.md:115](docs/build/compiling.md#L115), [docs/build/container-images.md:66](docs/build/container-images.md#L66), [Dockerfile:59](Dockerfile#L59) and `tests/CLAUDE.md`. Each now says there is one line per run.

---

## Internal Structure

The sanitizer probe, the peaks and the budget, placed after `COVE` is set and the shell has moved to the repository root ([tests/run.sh:68-69](tests/run.sh#L68)):

```sh
# A cove built with ASan prints its runtime's flags when ASAN_OPTIONS asks (decision 2); `help` builds nothing.
if ASAN_OPTIONS=help=1 "$COVE" help 2>&1 >/dev/null | grep -q '^Available flags for AddressSanitizer:'; then
    kind="with sanitizers"; declare -A PEAK_MB=([heavy]=1500 [light]=700)
else
    kind="without sanitizers"; declare -A PEAK_MB=([heavy]=1000 [light]=300)
fi
MEMORY_RESERVE_MB=5120
mem_available() { awk '/^MemAvailable:/ { print int($2 / 1024) }' /proc/meminfo; }
memory_budget=$(($(mem_available) - MEMORY_RESERVE_MB))
```

`start_check` with the filter and the admission rule. `peak_of` maps each running check's shell (`$!`) to its peak, and `claimed_mb` adds up the peaks of the shells that `jobs -rp` still lists:

```sh
start_check() {
    local class=$1 peak=${PEAK_MB[$1]} running
    check=$2
    shift 2
    considered=$((considered + 1))
    selected "$check" || return 0

    while running=$(jobs -rp | wc -l); ((running > 0)) && ((running >= JOBS ||
        $(claimed_mb) + peak > memory_budget || $(mem_available) < MEMORY_RESERVE_MB + peak)); do
        wait -n
    done

    print_results
    started=$((started + 1))
    work="$TMP/check$started"
    mkdir "$work"
    echo "$check" >"$work.running"
    { trap - INT; mark=$(clock); "$@" >>"$TMP/results" 2>&1 </dev/null; rm "$work.running"; rm -rf "$work"; } &
    peak_of[$!]=$peak
}
```

The std runs in the main shell, replacing `start_check check_std`. The comments of today's `wide` and `cross` tables move with them unchanged:

```sh
std_runs=("std||" "std||--release" "std||--release --cflag -UNDEBUG" "std-ubsan||")    # <copy>|<needs>|<options>
for entry in "${wide[@]}"; do      # today's entries: <needs>|<flags>
    std_runs+=("std|${entry%%|*}|--release --cflag -UNDEBUG$(printf ' --cflag %s' ${entry#*|})")
done
for entry in "${cross[@]}"; do     # today's entries: <triple>|<wider flags>
    ...                            # host's own architecture skipped as today; two or three runs per triple
done
for entry in "${std_runs[@]}"; do
    IFS='|' read -r copy needs options <<<"$entry"
    start_check heavy "$copy ${options:-debug}" check_std_run "$copy" "$needs" $options
done
```

The last comparison, after the final `wait` and the check for shells that ended early, run in the main shell with a directory of its own:

```sh
if [ -s "$TMP/std-counts" ] && grep -qv $'^std debug\t' "$TMP/std-counts"; then
    work="$TMP/std-counts.d" && mkdir "$work" && mark=$(clock) && check_std_counts >>"$TMP/results"
fi
```

The Makefile, replacing [Makefile:138-144](Makefile#L138):

```make
test: TEST_PROFILE := release
test-checked: TEST_PROFILE := debug_checked
test test-checked:
	$(Q)$(MAKE) --no-print-directory PROFILE=$(TEST_PROFILE) $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove
	$(Q)MKDOCS=… PKG_CONFIG_PATH=… ./tests/run.sh $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove
```

`ONLY`, `JOBS` and `FAILURES` reach `tests/run.sh` the way `JOBS` does today: make passes the variables of its command line into the environment of its recipes.

---

## Ordered Implementation Steps

1. **Makefile.** Replace the `test` rule and its comment ([Makefile:138-144](Makefile#L138)) with the shared rule of `## Internal Structure`. Keep the `MKDOCS` and `PKG_CONFIG_PATH` lines of today's recipe. The comment says that `make test` runs on the release cove and `make test-checked` on the debug_checked cove, whatever `PROFILE` says, that each builds its cove first, and what `JOBS`, `ONLY` and `FAILURES` do. Add `test-checked` to `.PHONY` ([Makefile:259](Makefile#L259)). Check: `make -n test | grep 'tests/run.sh build/release/cove'` and `make -n test-checked | grep 'build/debug_checked/cove'` each print one line.
2. **`tests/run.sh`: the sanitizer probe, the peaks and the budget.** After line 69, add the block of `## Internal Structure`. Replace `MAX_DEFAULT_JOBS` and its comment (lines 71–75) with the default `JOBS=${JOBS:-$(($(nproc) / 2 + 1))}`, and keep its check (lines 78–83). Then print the run's first line (`## Expected Behaviour`, first table). Use the `one check at a time` form when `memory_budget` is below `PEAK_MB[light]`. Check: `bash -n tests/run.sh`.
3. **`tests/run.sh`: `copy_project`.** Add `copy_project() { mkdir "$2" && cp -r "$1/cove.project" "$1/source" "$2/"; }`, with a comment that the ignored `build/` stays behind. Use it in `check_simdutf` (line 346) and `check_fmt_std` (line 448). Check: `grep -n 'cp -r tests/std\|cp -r tests/simdutf' tests/run.sh` prints nothing once step 4 is done.
4. **`tests/run.sh`: `check_std_run` and `check_std_counts`.** Replace `check_std` (lines 209–336) with `check_std_run <copy> <needs> [options…]` as decision 3 describes. Keep the probe of a cross target, its `SKIP` and `FAIL` texts, `hint`, the `QEMU_*` variables, `--timeout 60` and the `cove.project` lines of `std-ubsan` and `std-<triple>`. Add `check_std_counts`. It starts with `: >"$work/stderr"`. It reads `std debug`'s count from `$TMP/std-counts`. If that count is missing, it reports `SKIP std/counts: std debug did not pass or was not selected, so the other runs' test counts are not compared`. Otherwise it writes `<name> ran <n> tests, std debug <m>` for each run whose count differs, and reports `FAIL std/counts` if it wrote any line and `ok std/counts` if it wrote none. Move the `wide` and `cross` tables, with their comments, to the main shell's std list (step 6). Check: `grep -n 'std_tests\|check_std\b' tests/run.sh` prints nothing.
5. **`tests/run.sh`: `start_check`, `selected`, `claimed_mb`.** Rewrite `start_check` (lines 709–725) as shown in `## Internal Structure`, and update its comment. Add `declare -a peak_of`, `considered=0`, `read -ra only_patterns <<<"${ONLY:-}"`, `selected` (true when `only_patterns` is empty or a pattern matches `$1`) and `claimed_mb`. In every check with a single result (`check_run`, `check_error`, `check_diagnostic`, `check_format`, `check_deps`, `check_project`, `check_fmt_std`, `check_api_docs`, `check_api_posix_gnu`, `check_api_examples`, `check_site`), drop the `local name=…` line or the literal name and report `"$check"`. The orphan line (line 846) prints `$(cat "$running")`, which is now the check's name. Check: `grep -c 'local name=' tests/run.sh` prints 0.
6. **`tests/run.sh`: the start list.** Rewrite lines 793–832 so that each `start_check` call gives a class and a name (decision 5's table). `project/test_vscode` is `heavy`; for that, the project loop keeps a one-element list `HEAVY_SCRIPTS=(test_vscode)` with a comment citing report section 2.9. The order stays: std's runs, `fmt/std`, `simdutf`, the API checks, then the rest as today. After the last `start_check`, when `ONLY` is set and `started` is 0, print `tests/run.sh: ONLY='<value>' selects none of the <n> checks`, set `finished=1` and exit with status 2. After the orphan loop (lines 844–848), add the `std/counts` block of `## Internal Structure`. Check: `make test ONLY=nothing` exits with status 2 and prints that line.
7. **`tests/run.sh`: the summary and the header comment.** In `print_summary` (lines 762–774), when `ONLY` is set, add `; ONLY selected <started> of <considered> checks` before the early-end note. Rewrite the header comment (lines 6–58). The tests/std entry says that each configuration is a check of its own and that `std/counts` compares their counts. The paragraph at lines 48–54 describes the two tiers, the memory rule, `JOBS` as a bound, and `ONLY`. Lines 56–58 say that a report ends a sanitized cove by a signal, which every check counts as a failure; a cove without sanitizers has no reports to give. Check: `grep -n 'at most 4\|MAX_DEFAULT_JOBS' tests/run.sh Makefile` prints nothing.
8. **Documents.** Make the edits of `## Documentation Impact`. Check: `grep -rn 'at most 4' CLAUDE.md README.md tests/CLAUDE.md` prints nothing, and `grep -rn 'SKIP std-<triple>' docs tests/CLAUDE.md` prints nothing.
9. **Verify** as `## Verification` lists, and record the measured times and lowest MemAvailable of both tiers in the plan's `## Implementation Notes`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Makefile` |
| Modify | `CLAUDE.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/build/container-images.md` |
| Modify | `Dockerfile` (comment only) |

---

## Expected Behaviour

**The first line of a run** (manual check):

| Command | First line |
|---|---|
| `make test` | `tests/run.sh: /…/build/release/cove, without sanitizers; up to 13 checks at once, within 5180 MB (MemAvailable 10300 MB less a 5120 MB reserve)` |
| `make test-checked` | `tests/run.sh: /…/build/debug_checked/cove, with sanitizers; up to 13 checks at once, within …` |
| either, with MemAvailable 5000 MB | `…; one check at a time: MemAvailable 5000 MB leaves less than a light check's peak above the 5120 MB reserve` |
| `bash tests/run.sh /usr/local/bin/cove` in the image's test stage, 4 CPUs | `…, without sanitizers; up to 3 checks at once, …` |

**Admission** (manual check: the guard's per-second record shows the number of running checks). The examples assume the release peaks, `memory_budget` 5180 MB and `JOBS` 13:

| Running (claimed MB) | MemAvailable now | Next check | Starts? | Why |
|---|---|---|---|---|
| 4 heavy (4000) | 8000 | heavy | yes | 4000 + 1000 ≤ 5180, and 8000 ≥ 5120 + 1000 |
| 5 heavy (5000) | 7000 | heavy | no, waits | 5000 + 1000 > 5180 |
| 5 heavy (5000) | 7000 | light | no, waits | 5000 + 300 > 5180 |
| 3 heavy, 2 light (3600) | 5300 | light | no, waits | 5300 < 5120 + 300: another program took memory |
| none | 3000 | heavy | yes | nothing runs, so it starts anyway |
| 13 light (3900) | 9000 | light | no, waits | `JOBS` is 13 |

**`ONLY`** (manual check):

| `ONLY` | Checks run | Last line ends |
|---|---|---|
| `run/auto_deref errors/alignof_expression` | those two | `; ONLY selected 2 of <n> checks` |
| `project/test_query std?debug std*-UNDEBUG` | `test_query.sh`, `std debug`, and the runs whose names end in `-UNDEBUG` (`std --release --cflag -UNDEBUG` and the two cross ones); then `std/counts` | `; ONLY selected <k> of <n> checks` |
| `docs/tour.md` | the tour's whole-file blocks | as above |
| `std-ubsan*` | `std-ubsan debug`; then `SKIP std/counts`, as `std debug` was not selected | as above |
| `nothing` | none; exit status 2 | `tests/run.sh: ONLY='nothing' selects none of the <n> checks` |
| unset | every check | no `ONLY` part |

**`std/counts`** (manual check, step 9):

| Counts in `$TMP/std-counts` | Result |
|---|---|
| `std debug 1210`, `std --release 1210`, `std-ubsan debug 1210` | `ok   std/counts` |
| `std debug 1210`, `std --release --cflag -UNDEBUG 1211` | `FAIL std/counts`, output `std --release --cflag -UNDEBUG ran 1211 tests, std debug 1210` |
| `std --release 1210` only (debug failed or not selected) | `SKIP std/counts: std debug did not pass or was not selected, so …` |
| `std debug 1210` only | no line |

**One run's own judgement** is today's, minus the count. `std --release` must skip some tests and pass the rest. Every other run must skip none. Each run must pass at least one test.

**`SKIP` lines per run.** On an x86-64 machine without AVX-512, the line is `SKIP std --release --cflag -UNDEBUG --cflag -march=x86-64-v4 --cflag -mvpclmulqdq --cflag -mavx512vpopcntdq (0.0 s): this processor lacks …`. Without AArch64's cross tools there are three lines: `SKIP std-aarch64-linux-gnu debug`, `… --release --cflag -UNDEBUG` and `… --cflag -march=armv8-a+crc`, each with today's reason.

**Tiers.** `make test` runs no ASan or UBSan of cove. Under `make test-checked`, a report of cove ends a check as a failure, as today.

---

## Verification

Run every full run through the guard, one heavy job at a time, as the user's rules require. Do not run two at once.

1. `bash -n tests/run.sh`, and the step checks above.
2. Code size: `grep -cvE '^\s*(#.*)?$' tests/run.sh` prints at most 610. `git diff main -- tests/run.sh | grep '^+[^+]' | grep -vcE '^\+\s*(#.*)?$'` prints at most 200.
3. The probe: `ASAN_OPTIONS=help=1 build/debug_checked/cove help 2>&1 >/dev/null | head -n 1` prints `Available flags for AddressSanitizer:`. The same with `build/release/cove` prints nothing. Run the debug_checked one alone; it takes about 0.8 s and 0.6 GB.
4. Light, on release: `make test ONLY='run/auto_deref errors/alignof_expression format/*'` passes. The first line says `without sanitizers`, and the last ends with `ONLY selected`.
5. `make test ONLY=nothing` exits with 2 and prints the `selects none` line.
6. Counts, through the guard: temporarily add a `[[test]]` inside `#ifdef __OPTIMIZE__` to a test file of `tests/std`. Then `make test ONLY='std?debug std?--release?--cflag?-UNDEBUG'` prints `ok` for both runs and `FAIL std/counts` naming the `-UNDEBUG` run. Remove the test, run again, and `std/counts` is `ok`.
7. Full `make test` through the guard: every check passes, simdutf built and the website venv linked. The guard's record shows the lowest MemAvailable at or above 4.5 GB. If it is lower, raise the peak of the class that ran at that moment and run again.
8. Full `make test-checked` through the guard, once: every check passes, with the same memory bound.
9. The Dockerfile's test stage is not built locally; CI builds it on push. Read [Dockerfile:89](Dockerfile#L89) and check that `bash tests/run.sh /usr/local/bin/cove` needs nothing this plan adds. `awk` and `nproc` come from the image's base.
10. `make docs` passes (the website's strict build).

---

## Documentation Impact

- **`CLAUDE.md`, Building and testing** ([CLAUDE.md:17](CLAUDE.md#L17)). Rewrite the `make test` bullet:
    - `make test` runs `tests/run.sh` on `build/release/cove`, which it builds first, whatever `PROFILE` says. `make test-checked` runs the same suite on `build/debug_checked/cove`, where an ASan or UBSan report of cove ends it by a signal, which every check counts as a failure.
    - Checks start while memory allows: decision 4's rule in one sentence, at most `JOBS` at once (default `nproc / 2 + 1`).
    - `make test ONLY='<pattern> …'` runs only the checks whose names match.
    - The process rule: run `make test` while working and before calling a branch done. Run `make test-checked` once per stack, on its tip after the restack. After a restack, run no other full test (user decisions, 2026-12-21).
- **`tests/CLAUDE.md`** ([tests/CLAUDE.md:7](tests/CLAUDE.md#L7)). In the long paragraph, replace the opening clause about `JOBS` with the two tiers, the memory rule, `JOBS` as a bound and `ONLY` with decision 5's names. Change the std part: each run is a check of its own in a copy of `cove.project` and `source/`, judged by itself, and `std/counts` compares every run's count with `std debug`'s. Replace "a `SKIP std-<triple>` line" with "a `SKIP` line for each of that target's runs". Scope the last sentence, about ASan and UBSan reports, to `make test-checked`.
- **`README.md`** ([README.md:130](README.md#L130)). Replace the `make test` line with two lines: `make test  # runs tests/run.sh on build/release/cove, as many checks at once as memory allows`, and `make test-checked  # the same on build/debug_checked/cove, under ASan and UBSan`.
- **`.agents/ssot/tests.md`**:
    - Add a decision paragraph, "Test tiers (user decisions, 2026-12-21, `research/test-time.md`)". It records the four decisions of this plan's brief in the user's terms: `make test` on release; `make test-checked` on debug_checked once per stack, on its tip after the restack, never per branch, with sanitizer reports still failures there; at most one full run after a restack, on the tip; checks admitted by available memory instead of a cap of 4; caches across runs allowed where they make sense, for later plans.
    - Add a plan-choices paragraph, "From plan `test-tiers`". It lists the peaks and the reserve, the probe, `JOBS` defaulting to `nproc / 2 + 1`, `std/counts`, `SKIP` lines per run, `copy_project`, `ONLY`'s globs, and the run's first line.
    - In the `parallel-make-test` paragraph, add after "std's runs stay one check": "(replaced on 2026-12-21 by plan `test-tiers`)".
    - Update the summary line at the top.
    - Add the gaps listed under `## Potential Challenges` that remain: the fixed peak per class, and head-of-line waiting.
    - In the sanitizer-reports gap, say that `make test` runs no sanitized cove.
- **`.agents/ssot/README.md`** ([.agents/ssot/README.md:81](.agents/ssot/README.md#L81)). In the Tests line, replace "`make test` runs its checks `JOBS` at a time" with "`make test` runs on the release cove and `make test-checked` on debug_checked, checks admitted by available memory, `ONLY` for targeted runs". Change "an ASan or UBSan report of cove ends it by a signal there" to "… in `make test-checked`".
- **`docs/build/compiling.md`** ([docs/build/compiling.md:115](docs/build/compiling.md#L115)). Change "a `SKIP std-<triple>` line" to "a `SKIP` line for each of that target's runs".
- **`docs/build/container-images.md`** ([docs/build/container-images.md:66](docs/build/container-images.md#L66)). Change "a `SKIP` line for each" to "a `SKIP` line for each of their runs".
- **`Dockerfile`** ([Dockerfile:59](Dockerfile#L59)). Change "a SKIP line per target" to "a SKIP line per run of each target".

---

## Potential Challenges

- **A check passes on debug_checked and fails on release, or the other way round.** A project script may depend on cove's speed, for example `test_watch.sh`'s fixed waits. Steps 7 and 8 run both tiers in full. Fix a script that fails on one tier only in this change, and record the cause in `## Implementation Notes`.
- **Peaks that are too low.** A check above its class's peak can push MemAvailable toward the reserve, since admission trusts the peaks. The reserve leaves 1 GB above the guard's 4 GB line, and verification step 7 checks the lowest point. Record the fixed peak per class as a known gap in `.agents/ssot/tests.md`.
- **Head-of-line waiting.** Checks start in list order, so a heavy check that does not fit holds back the light ones behind it. With the heavy checks listed first, this only delays the light checks until the heavy ones have started. Record it as a plan choice, not a gap.
- **More checks at once on fewer CPUs.** `test_cove_test.sh`'s 6-second timeout failed once when the machine had 10 CPUs and 4 checks ran. `JOBS`' default of `nproc / 2 + 1` keeps the number of checks at about one per core. If the timeout flakes, run that script alone to confirm the cause before changing anything.
- **`wait -n` and memory taken by other programs.** When MemAvailable stays low because of other programs, `start_check` waits for its own checks to end, then starts the next check alone. The run never stalls.

---

## Critical Files

- [tests/run.sh](tests/run.sh): `check_std` (lines 209–336), `start_check` (709–725), `print_summary` (762–774) and the start list (793–852).
- [Makefile](Makefile): the `test` rule (138–144), `bench-compare`'s sub-make (246), the job default (22).
- [research/test-time.md](research/test-time.md): sections 2.2, 2.3, 2.6, 2.8, 2.11, 3.1–3.3, 3.7 and 3.9.
- [plans/implemented/parallel-make-test.md](plans/implemented/parallel-make-test.md): `## Addendum: Measurements`, the memory of std's runs as separate checks under debug_checked.
- [.agents/ssot/tests.md](.agents/ssot/tests.md): the decisions this plan amends.
- [tests/CLAUDE.md](tests/CLAUDE.md): what every check requires.

---

## Non-Goals

- **A result cache keyed on each check's inputs** (plan 2 of this chain). `start_check`'s name and the check's function with its arguments are the seam where a key will go.
- **Seeding the C header cache once per run, and keeping the build directories of std's copies between runs** (plan 3). `copy_project` is the place that will keep a `build/` when that plan allows it.
- **Selecting checks by which parts of `src/` they cover.** The report rejected it (section 3.6).
- **A sanitized `-O1` build of cove.** Measuring it is the user's open question 5 in the report.
- **Splitting `test_vscode.sh` or other slow scripts.** On the release cove they take about a minute (report section 3.8).
- **The guard script and the worker skills,** which live outside the repository. The process rules are recorded in `CLAUDE.md` and `.agents/ssot/tests.md`; the skills and the guard follow them separately.

---

## Notes

[^no-hardcoded]: `grep -rn debug_checked tests tools editors Dockerfile` finds only comments: `tests/run.sh`'s header and `tests/project/lib.sh`'s comment on `fails`, both of which describe sanitizer reports, and a description string in `editors/vscode/package.json`. The `build/debug` and `build/release` paths in the project scripts are the fixture's own build directories, not cove's.

[^probe]: The runtime's flag parser prints `Available flags for <tool>:` when `help=1` is set (compiler-rt, `FlagParser::PrintFlagDescriptions`). It runs before cove's `main`, so the answer comes from the binary itself. On 2026-12-21, `ASAN_OPTIONS=help=1 build/release/cove help` printed nothing on standard error and exited 0. `help` is used because bare `cove` would build any `cove.project` found at the repository root. Two other ways were considered and rejected. A `--checked` option to `tests/run.sh` would be a second copy of a fact the binary holds, and could disagree with it. Grepping the binary for a symbol depends on how it was linked.

[^counts-step]: A run's count can only be compared once `std debug` has ended, and with split checks nothing fixes that order. Making each run wait for the debug run's count file would hold a slot and its memory while it waits. It would also never end when `ONLY` leaves the debug run out. One comparison after all checks keeps the rule exact, names every run that differs, and says plainly when it cannot compare. The comparison runs only when at least one run other than `std debug` passed, so a result line never stands for a comparison that compared nothing.

[^skip-per-run]: Today one check probes once per target and prints one `SKIP std-<triple>` line. With each run a check of its own, a shared probe would need an order between checks. Each run probes for itself instead. The probe builds the empty program in about 0.05 s on release and 0.8 s on debug_checked. The SKIP line then names the run that was skipped, which is also what `ONLY` selects. A machine without either cross toolchain prints 5 `SKIP` lines instead of 2.

[^peaks]: Report section 2.8: a debug_checked cove takes 615 MB for an empty program and 1.5 GB for std's tests, and the API checks' indexes 0.8 to 1.0 GB. A release cove takes 90 MB and 770 MB for the same, and at most 608 MB in `test_vscode.sh`. `parallel-make-test`'s Addendum measured a std run at 1.2 GB resident under debug_checked, and runs P2 to P4 (std's runs as separate checks) at about 1.2 GB per check. The peaks add margin for the C compiler processes that `cove test` and `cove run` start. Light checks under debug_checked are mostly one `cove` at 0.6 GB plus a `clang`.

[^reserve]: The guard script that runs full test runs on the development machine kills a run below 4 GB of MemAvailable. The reserve keeps 1 GB above that line, and leaves memory for editors and other sessions, which the guard counts too. On an idle 16 GB machine, MemAvailable is about 10.3 GB (report section 2.8), so the budget is about 5.2 GB. On CI's 16 GB runners, the container sees the host's MemAvailable.

[^jobs-bound]: The user's decision replaces the fixed cap of 4 with memory. A bound by CPUs remains, because a check is mostly one process and timing-sensitive scripts need a core each. `nproc / 2 + 1` is one per physical core plus one on a machine with two threads per core, the same rule the Makefile uses for builds (user decision, 2026-12-13). That gives 13 on the 24-thread development machine and 3 on CI's 4-CPU runners. With the release peaks, memory allows about 17 light checks, so on the development machine the CPU bound is the one that usually applies to light checks, and memory the one that applies to heavy ones.

[^copy-shape]: A project is its `cove.project` and its source root, `source/` (spec 7.8). Copying those two names needs no exclusion list and works in the Docker test stage, which has no `.git` directory, so `git ls-files` is not available there. `cp -r` of the directory followed by `rm -r build` would still read the 61 MB.

---

## Implementation Notes

- **Tests of a shell script.** The suite has no harness that runs `tests/run.sh` against itself, so the step checks and the tables of `## Expected Behaviour` served as the tests, each run by hand as `## Verification` lists, before and after the code they pin; the results are below.
- **The cross probe** is a function of its own, `probe_cross_target`, called from `check_std_run`'s `std-*-linux-gnu` branch, which keeps that branch short; its text, `SKIP` and `FAIL` rules are today's.
- **`selected` without an empty check.** `read -ra only_patterns <<<"${ONLY:-*}"` makes the pattern `*` when `ONLY` is unset or empty, so `selected` needs no separate case for an empty list; it kept the file within its 610-line budget.
- **Head-of-line waiting** is recorded as a plan choice in `.agents/ssot/tests.md`, as `## Potential Challenges` says, and only the fixed peak per class as a gap.
- **The sub-make's jobs.** Make 4.3 shows `-j` in `MAKEFLAGS` only to recipes, so the sub-make that builds the tier's cove read `MAKEFLAGS` without it, added its own `-j13` and printed `warning: -j13 forced in makefile: resetting jobserver mode` on every `make test`, as `bench-compare`'s sub-make already did. The Makefile's job default now applies only at `MAKELEVEL` 0, so a sub-make shares its parent's jobs (one line changed, its comment extended; the Makefile grows by 3 code lines, within the 6 allowed). Pending user review: this line diverges from `~/cpp/_helper/Makefile`, which has the same default — chose to fix it here because the plan's sub-make made the warning appear on every `make test`; the template may want the same change.
- **The cross runs take turns, last.** The first full `make test` failed 4 of 712: every `expect_abort` test of `std --release --cflag -UNDEBUG --cflag -march=x86-64-v2 --cflag -mpclmul --cflag -DCOVE_STD_NO_RUNTIME_SIMD` timed out at 10 s, and `math_test::every_array_that_is_too_short_aborts` (25 aborts) at 60 s in the three AArch64 runs. Cause, measured: this WSL machine's `core_pattern` is `|/wsl-capture-crash …`, and the kernel ignores a soft `RLIMIT_CORE` of 0 for a pipe, so every aborting test's process is dumped although cove's runner sets 0 (`execute` in `src/backend/cc.cpp`). A native dump takes about 3 ms, but QEMU ends itself by the guest's signal after setting its own limit to 0, and its dump takes about 0.33 s; six at once took 1.74 s, so the machine writes them one at a time. With three cross runs beside the native ones, the queue of QEMU's dumps passed the native runs' 10 s. The plan kept today's order, which in the old single check ran the cross runs after the native ones and never beside them. Now the cross runs start once every other check has ended, one at a time: after the last other `start_check`, the main shell sets `JOBS=1` and starts them, so each waits until no check runs, and their dumps meet no other check's aborts; `start_check`'s wait prints the results that end meanwhile. Audit round 1 fix: the first version started them after every other check had started and serialized them with a lock, which left aborting checks still running beside them, such as `test_cove_test.sh`'s `bad_test` cases with `--timeout 1`. Invariant: a std run under QEMU runs with no other check at all; read by `start_check`'s admission (`running >= JOBS`) and nothing else; `JOBS` is read only there after the first line is printed. Pending user review: the machine-wide fix is to stop WSL's crash capture from taking expected aborts (for example `kernel.core_pattern=core` through `/etc/wsl.conf`'s `[boot] command`, after which a limit of 0 stops every dump); chose the in-repo ordering because the suite must pass on machines with a pipe `core_pattern`, which no setting of cove's can change for QEMU, and it costs about the cross runs' own time, about 45 s each, at the end of the run.
- **Budget.** `tests/run.sh` has 618 code lines (budget 610) and the diff adds 207 (budget 200): the 8 lines over are `start_std_runs`, which the cross runs' later start needs so that the two lists share one loop, `cross_runs=()`, `JOBS=1`, and `print_results` in `start_check`'s wait.
- **Measured runs** (guard on the 24-thread, 16 GB machine, `make test` on release, simdutf linked):
    - Verification steps 4 to 6, on release: `ONLY='run/auto_deref errors/alignof_expression format/*'` passed 9 of 9 with the `without sanitizers` first line and `; ONLY selected 9 of 737 checks`; `make test ONLY=nothing` exited 2 with the `selects none` line; with a `[[test]]` inside `#ifdef __OPTIMIZE__` in `tests/std/source/bench_test.cove`, `ONLY='std?debug std?--release?--cflag?-UNDEBUG'` gave `ok` for both runs and `FAIL std/counts` with `std --release --cflag -UNDEBUG ran 634 tests, std debug 633`, and without it `ok std/counts`. The probe printed `Available flags for AddressSanitizer:` for debug_checked and nothing for release.
    - First full run: 708 passed, 4 failed in 6 min 39 s, lowest MemAvailable 7153 MB; the failures were the QEMU dumps above.
    - Second full run, the cross runs serialized but still beside other checks: 712 passed, 0 failed, 0 skipped in 6 min 55 s, lowest MemAvailable 6392 MB, `site` included.
    - Third full run, after audit round 1's fix, the cross runs alone at the end: 712 passed, 0 failed, 0 skipped in 8 min 17 s, lowest MemAvailable 6963 MB; the five cross runs took 32 to 50 s each.
    - `make test-checked`, once, on the final tip after the audit (also the rebase-clean checkpoint's run): 712 passed, 0 failed, 0 skipped in 33 min 15 s, lowest MemAvailable 5315 MB, first line `with sanitizers; up to 13 checks at once, within 5125 MB`. With the sanitized heavy peak of 1500 MB, three heavy checks ran at once; each std run took about 2 min 25 s, `test_vscode.sh` 8 min 44 s, and the five cross runs alone at the end about 7.5 min, so the sanitized tier is about as long as the old single-tier run (32 minutes).
- **The user's answers (2026-12-22).**
    - The size overrun of `tests/run.sh` is accepted.
    - The cross runs stay last and one at a time. The user set `kernel.core_pattern` in `/etc/wsl.conf`, which takes effect at WSL's next restart; the order stays anyway, as other machines, CI's among them, may pipe dumps to a crash handler too.
    - The `MAKELEVEL` guard needs no change in `~/cpp/_helper/Makefile`: the template has no `-j` default at all.
    - The sanitized tier's length: the debug_checked cove builds at `-O1` (branch `sanitized-o1`), as measured, 18 min 53 s against 33 min 15 s at `-O0`.
    - Memory admission under WSL: a `make test-checked` run was killed by the guard at 15.2 GB of MemTotal less MemFree with 5.8 GB of MemAvailable, as the page cache is the Windows host's memory. The user chose to count it as taken under WSL: the headroom is at most MemFree less 2 GB besides MemAvailable less 5 GB, folded into this branch's code commit. On the stack's tip, `make test FRESH=1` then took 9 min 10 s (13.6 GB at most) and `make test-checked` 28 min 24 s (14.5 GB at most), 713 passed each.
