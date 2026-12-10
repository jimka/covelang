---
depends-on: [entry-declaration-reliance]
---

# Parallel make test — Implementation Plan

## Overview

`make test` runs [tests/run.sh](tests/run.sh), which today runs its checks one after another: a full run takes 52 to 56 minutes on the 24-CPU, 16 GB development machine. Most checks run one single-threaded `cove` under AddressSanitizer at a time, so the machine sits nearly idle. This plan makes `tests/run.sh` run its checks at the same time, `JOBS` at once, each in a background shell with a directory of its own, and print their results in a fixed order. The run then takes about 17.5 minutes with four checks at once, about three times faster, and its memory peaks at 3.1 GB instead of 1.8 GB, well inside the 16 GB machine's limit (`## Addendum: Measurements`).

The change is one restructuring of `tests/run.sh`. Every loop body of today becomes a check function (`check_run`, `check_error`, `check_diagnostic`, `check_deps`, `check_project`, `check_doc`), and so does each block that runs once (`check_std`, `check_simdutf`, `check_profile`, `check_site`). Two small functions run them: `start_check` starts one in the background once fewer than `JOBS` run, and `print_reports` prints the reports of the checks that ended, in the order they started. The same checks run with the same judgement, and the output keeps today's `FAIL`, `SKIP` and summary lines. Only the order of the blocks changes: std's runs come first, as they are the longest check.[^order] `JOBS` comes from the environment or `make test JOBS=n`, and defaults to the CPU count, at most 4. The Makefile changes only in a comment. `CLAUDE.md`, the README's install block and [.agents/ssot/tests.md](.agents/ssot/tests.md) describe it.

The plan is written against 14b201b3, the tip of the unmerged stack that ends with `entry-declaration-reliance`, whose `tests/run.sh` differs from `main`'s (the bit set's and the run-time SIMD runs); line numbers refer to it.

**Budget (hard):** `tests/run.sh` grows by at most 80 code lines (non-blank lines that are not only a comment), from 286 to at most 366, and its diff adds at most 270 code lines. Most added lines are today's lines moved into a function and re-indented, or with `$TMP` changed to `$work`. The prototype measured +71 code lines (286 to 357) and 248 added. With comments, the file grows by about 110 lines. The Makefile adds no code line. Documents are outside the budget.

---

## Architecture Decisions

### 1. Every check is a function that `start_check` runs in the background, at most `JOBS` at a time

Each check becomes a function whose body is today's loop body or block, with its arguments as parameters. `start_check FUNCTION ARGS...` waits until fewer than `JOBS` background checks run (`jobs -rp` counts them, `wait -n` waits for one to end), then runs the function in a background shell `{ ...; } &`, with its standard output and error going to `$work/report` and its standard input from `/dev/null`. When the function returns, the shell creates `$work/done`.

The precedent is `run_tests` in [src/project/test_runner.cpp:440-499](src/project/test_runner.cpp#L440), how `cove test` runs tests at the same time: it starts a test while fewer than its limit run, writes each test's output to a file of its own and reports a test whole once it ends, then prints the same `<n> passed, <m> failed, <k> skipped` line. Its limit defaults to the CPU count. This plan follows it, with one deviation: reports are printed in the order the checks start, not the order they end, so the output does not depend on timing or on `JOBS` (decision 3).[^no-xargs]

### 2. Each check has a directory of its own, `$work`

`start_check` sets `work="$TMP/check<n>"`, numbered in start order, creates it, and writes the function and its arguments to `$work/check`. A check writes every file of its own under `$work`, where today it writes under `$TMP`:

| Today | After |
|---|---|
| `$TMP/stderr`, `$TMP/out`, `$TMP/actual` | `$work/stderr`, `$work/out`, `$work/actual` |
| `$TMP/std`, `$TMP/std-ubsan`, `$TMP/std-<triple>`, `$TMP/empty*` | `$work/std`, `$work/std-ubsan`, `$work/std-<triple>`, `$work/empty*` |
| `$TMP/simdutf` | `$work/simdutf` |
| `$TMP/project`, reused by every script | `$work/project`, one per script |
| `$TMP/doc-trees/<doc>`, `$TMP/blocks`, `$TMP/block<line>`, `$TMP/doc-project`, `$TMP/doc-c`, `$TMP/doc-exe` | `$work/tree`, `$work/blocks`, `$work/block<line>`, `$work/doc-project`, `$work/doc-c`, `$work/doc-exe` |
| `$TMP/bin`, `$TMP/profile`, `$TMP/site` | `$work/bin`, `$work/profile`, `$work/site` |

Only `$TMP/cache`, the `XDG_CACHE_HOME` that `cove run` keeps its builds under, stays shared. `cove run` keeps one build directory per entry file, named by a digest of its absolute path ([src/main.cpp:815-829](src/main.cpp#L815)), and no two checks run the same entry file.[^shared-state]

A project script that writes beside its copy, `../more` in `test_extract.sh` for one, now writes into its own `$work`, not into the `$TMP` that every script shares today.

### 3. Reports are printed in start order, `PASS` lines left out

A check reports only by printing lines, never by changing a counter, since it runs in a shell of its own. `report_pass NAME` prints `PASS NAME`; `report_failure NAME` prints `FAIL NAME` and then `$work/stderr`, indented by four spaces, as today; `report_skip NAME REASON` prints `SKIP NAME: REASON`, as today.

`print_reports` runs in the main shell. It walks the checks in start order, from the first not yet printed, and stops at the first one without a `done` file. For each report, it counts the lines that start with `PASS `, `FAIL ` or `SKIP `, and prints every line except the `PASS` lines. A failure's indented output starts with four spaces, so it is never counted. `start_check` calls `print_reports` before starting each check, so results appear while the run goes on, and the main shell calls it once more after the last check ends.

| Checks, in start order | How they end | Printed |
|---|---|---|
| `run/a` fails, `errors/b` fails | `errors/b` ends first | `FAIL run/a` and its output, then `FAIL errors/b` and its output |
| `run/a` passes, `run/c` fails | `run/c` ends first | `FAIL run/c` and its output, once `run/a` has ended |
| every check passes | any order | only the summary, `580 passed, 0 failed, 0 skipped` |

The summary line is printed from the counts, as today, and the script exits with status 1 if any check failed, else 0.

### 4. std's runs stay one check, started first

Today's std block, from the copies at [tests/run.sh:172](tests/run.sh#L172) to the end of the run loop at [tests/run.sh:284](tests/run.sh#L284), becomes the function `check_std` unchanged, except for `$work` and `local` declarations. Its runs keep running one after another, in their copies.[^std-one-check] `check_std` is started first and `check_simdutf` second, before every other check. std's runs together take about 17 minutes, longer than the other three slots need for everything else, so the run ends when they do.[^std-first]

`check_simdutf`, today's block at [tests/run.sh:291-313](tests/run.sh#L291), also stays one check, since its release run is judged by the count of its debug run and is not run when the debug run skips.

### 5. `JOBS` sets how many checks run at once; the default is the CPU count, at most 4

`JOBS=${JOBS:-<the smaller of nproc and MAX_DEFAULT_JOBS>}`, with `MAX_DEFAULT_JOBS=4` a named constant. A `JOBS` that is not a positive whole number stops the script before any check, with exit status 2 and the line `tests/run.sh: JOBS must be a positive whole number, not '<value>'` on standard error.

`make test JOBS=8` works without a Makefile change, as make passes a variable set on its command line to the recipe's environment; `JOBS=8 make test` and `JOBS=8 tests/run.sh build/debug_checked/cove` work too. The Makefile's comment above `test:` says so.

The cap of 4 is measured: with four checks, the run peaked at 3.1 GB of memory (proportional set size, PSS) and took 17.5 minutes; more checks at once do not shorten it on this machine, since std's check alone takes about 17 minutes.[^default-jobs]

### 6. A check whose shell ends without a result fails

After the last `start_check`, the main shell runs `wait`, then gives every check without a `done` file the report line `FAIL <its function and arguments>: its shell ended before its result`, and creates its `done`, before the last `print_reports`. A check's shell that is killed, by the kernel's out-of-memory killer for one, then counts as a failure, never as nothing.

### 7. The sanitizer rules are unchanged

`ASAN_OPTIONS` with `abort_on_error=1` and the unset `UBSAN_OPTIONS`, `QEMU_*`, `COVE_PATH`, `COVE_HOME` and `PKG_CONFIG` are set before any check starts, so every check's shell inherits them. Every check keeps its commands and its status tests, `FIRST_SIGNAL_STATUS` included, so a report of cove's AddressSanitizer or UBSan still ends cove by a signal and fails the check, and `fails` of [tests/project/lib.sh](tests/project/lib.sh) is untouched.

---

## Internal Structure

The scheduler, in full apart from comments; the implementer adds the doc comments the conventions ask for.

```sh
started=0    # checks started; check <n> has the directory $TMP/check<n>
printed=0    # checks whose report is printed, the first ones started
pass=0
fail=0
skip=0

start_check() {
    while (($(jobs -rp | wc -l) >= JOBS)); do
        wait -n
    done

    print_reports
    started=$((started + 1))
    work="$TMP/check$started"
    mkdir "$work"
    echo "$*" >"$work/check"
    { "$@" >"$work/report" 2>&1 </dev/null; : >"$work/done"; } &
}

print_reports() {
    local line

    while ((printed < started)) && [ -e "$TMP/check$((printed + 1))/done" ]; do
        printed=$((printed + 1))

        while IFS= read -r line; do
            case $line in
                "PASS "*) pass=$((pass + 1)) ;;
                "FAIL "*) fail=$((fail + 1)) && echo "$line" ;;
                "SKIP "*) skip=$((skip + 1)) && echo "$line" ;;
                *) echo "$line" ;;
            esac
        done <"$TMP/check$printed/report"
    done
}
```

The end of the script:

```sh
wait

for ((n = printed + 1; n <= started; n++)); do
    if ! [ -e "$TMP/check$n/done" ]; then
        echo "FAIL $(cat "$TMP/check$n/check"): its shell ended before its result" >>"$TMP/check$n/report"
        : >"$TMP/check$n/done"
    fi
done

print_reports
echo "$pass passed, $fail failed, $skip skipped"
[ "$fail" -eq 0 ]
```

A check function, for the shape every one takes (today's [tests/run.sh:111-121](tests/run.sh#L111)):

```sh
check_run() {
    local dir=$1 actual
    local name="run/$(basename "$dir")"
    actual=$("$COVE" run "${STRICT_C[@]}" "$dir/main.cove" 2>"$work/stderr")

    if [ $? -eq 0 ] && [ "$actual" == "$(cat "$dir/expected.txt")" ]; then
        report_pass "$name"
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$work/stderr"
        report_failure "$name"
    fi
}
```

`actual` is declared on a line of its own, because `local actual=$(...)` would make `$?` the status of `local`.

---

## Ordered Implementation Steps

1. **`tests/run.sh`: the job count.** After `cd "$(dirname "$0")/.."` ([tests/run.sh:49](tests/run.sh#L49)), add `MAX_DEFAULT_JOBS=4` with a comment saying what it is and why (decision 5's footnote, in two or three lines), `JOBS=${JOBS:-$(($(nproc) < MAX_DEFAULT_JOBS ? $(nproc) : MAX_DEFAULT_JOBS))}`, and the check of decision 5. Check: `JOBS=0 tests/run.sh build/debug_checked/cove; echo $?` prints the error line and `2` at once.

2. **`tests/run.sh`: the report functions.** Remove the counters at [tests/run.sh:57-59](tests/run.sh#L57). Add `report_pass`. Make `report_failure` ([tests/run.sh:72-76](tests/run.sh#L72)) and `report_skip` ([tests/run.sh:79-82](tests/run.sh#L79)) print only, with `$work/stderr` for `$TMP/stderr`. In `extract_whole_files` ([tests/run.sh:87-109](tests/run.sh#L87)), pass `-v tmp="$work"` and update its comment to name `$work/block<line>`.

3. **`tests/run.sh`: the check functions.** Turn each loop body and block into a function, in this order in the file, with `local` for every variable it sets, `$work` for `$TMP` as decision 2's table says, and `report_pass "<name>"` for each `pass=$((pass + 1))`:
    - `check_std` from [tests/run.sh:172-284](tests/run.sh#L172), keeping the comments of the block; `std_tests`, `std_runs`, `wide`, `cross` and the loop variables become `local`.
    - `check_simdutf` from [tests/run.sh:291-313](tests/run.sh#L291).
    - `check_run DIR` from [tests/run.sh:112-120](tests/run.sh#L112), as `## Internal Structure` shows.
    - `check_error DIR` from [tests/run.sh:124-134](tests/run.sh#L124).
    - `check_diagnostic DIR` from [tests/run.sh:138-155](tests/run.sh#L138); the `[ -d "$dir" ] || continue` guard moves to the loop that starts it.
    - `check_deps EXPECTED` from [tests/run.sh:159-165](tests/run.sh#L159).
    - `check_project SCRIPT` from [tests/run.sh:316-325](tests/run.sh#L316), copying the fixture to `$work/project`; the `rm -rf "$TMP/project"` goes, since each check's directory is new.
    - `check_doc DOC` from [tests/run.sh:331-369](tests/run.sh#L331), its tree in `$work/tree`; the `continue` after a failed extraction becomes `return`.
    - `check_profile` from the body of [tests/run.sh:374-430](tests/run.sh#L374), without its `if command -v python3`.
    - `check_site` from the body of [tests/run.sh:434-440](tests/run.sh#L434), without its `if [ -n "${MKDOCS:-}" ]`.

    Check: `grep -nE '\$TMP/(stderr|out|actual|std|simdutf|project|doc-|blocks|block|empty|bin|profile|site)' tests/run.sh` prints nothing.

4. **`tests/run.sh`: the scheduler and the order of checks.** Add the counters, `start_check` and `print_reports` of `## Internal Structure`. Then the top-level code starts the checks in this order: `start_check check_std`, `start_check check_simdutf`, one `start_check check_run "$dir"` per `tests/run/*/`, one `check_error` per `tests/errors/*/`, one `check_diagnostic` per `tests/diagnostics/*/` that is a directory, one `check_deps` per `tests/deps/*.expected`, one `check_project` per `tests/project/test_*.sh`, one `check_doc` per `README.md docs/*.md docs/std/*.md`, then `command -v python3 >/dev/null && start_check check_profile` and `[ -n "${MKDOCS:-}" ] && start_check check_site`. End with the code of decision 6 and the summary, as `## Internal Structure` shows. Check: `bash -n tests/run.sh`.

5. **`tests/run.sh`: the header comment.** In the comment at [tests/run.sh:6-38](tests/run.sh#L6), add a paragraph after the list of checks: the checks run `JOBS` at a time (default: the CPU count, at most 4), each in a background shell with a directory of its own, `$work`; each prints its `PASS`, `FAIL` and `SKIP` lines into a report; the reports are printed in the order the checks start, `PASS` lines left out, so the output is the same for every `JOBS`; std's runs are one check, started first. Check: the three-line license header and the shebang line stay as they are.

6. **`Makefile`: the comment.** Extend the comment above `test:` ([Makefile:114](Makefile#L114)) with one line: `make test JOBS=n` runs `n` of tests/run.sh's checks at once (default: the CPU count, at most 4). Check: `git diff Makefile` shows comment lines only.

7. **Documents.** Make the changes of `## Documentation Impact`.

8. **Run it.** Run `make simdutf` once if `build/simdutf` is missing, then `make` and `make test` through the guard script, and the checks of `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Makefile` (one comment line) |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All need a full `make test` or a run of `tests/run.sh`; none is a unit test.

- Every check passes: the output is the summary line alone, `<n> passed, 0 failed, 0 skipped`, with the `<n>` of the start point's run (580 on this machine with simdutf built and the website venv present), and exit status 0.
- A failing check: its `FAIL <name>` line and its indented output are printed together, with no other check's line between them, at the check's place in start order (decision 3's table).
- Two runs with the same failures, at `JOBS=2` and at the default, print the same standard output, byte for byte.
- `JOBS=0`, `JOBS=-1`, `JOBS=2x` or `JOBS=two`: the error line of decision 5 on standard error, exit status 2, no check run. An unset or empty `JOBS` takes the default, as `${JOBS:-…}` reads both alike.

    | `JOBS` | Checks at once on this 24-CPU machine | On a 2-CPU machine |
    |---|---|---|
    | unset or empty | 4 | 2 |
    | `1` | 1, today's run one check at a time | 1 |
    | `8` | 8 | 8 |
    | `0` | error, exit status 2 | error, exit status 2 |

- A processor without AVX-512: the line `SKIP std -march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq: this processor lacks ...` comes first in the output, before any `run/` line, as std's check is started first. Its text is today's.
- A machine without the AArch64 cross tools: `SKIP std-aarch64-linux-gnu: ...` as today, among std's lines.
- simdutf not built: `SKIP simdutf: ...` as today, right after std's lines.
- A `cove` that ends by a signal in an error test, as an ASan report makes it: `FAIL errors/<name>`, as today.
- A check's shell killed from outside: `FAIL check_run tests/run/<name>/: its shell ended before its result` (manual check, `## Verification`).
- A project script that writes `../<file>` writes it into its own `$work`, and no other script sees it.

---

## Verification

- `bash -n tests/run.sh` succeeds.
- `make` and `make test` through the guard script pass with the start point's count of checks and no `FAIL` line, with the default `JOBS`. Record the wall time and the guard log's lowest MemAvailable in `## Implementation Notes`; the lowest MemAvailable must stay above the guard's 4 GB.
- Deterministic and readable failures: in the worktree, change one line of a `tests/run/*/expected.txt`, of a `tests/errors/*/expect` and of a whole-file `cove` block in `docs/tour.md`; run `make test` through the guard once with the default `JOBS` and once with `JOBS=2`; `diff` the two logs, apart from the guard's own lines, prints nothing, and each `FAIL` block is whole. Undo the three changes.
- A killed shell: start `tests/run.sh build/debug_checked/cove` by hand, and while it runs, `kill -9` the background shell of one `check_run` (its parent is the script's shell, its child a `cove run`); the run ends with `FAIL check_run ...: its shell ended before its result` and one failure more in the summary.
- `JOBS=0 tests/run.sh build/debug_checked/cove` prints the error line and exits with status 2.
- `grep -nE '\$TMP/(stderr|out|actual|std|simdutf|project|doc-|blocks|block|empty|bin|profile|site)' tests/run.sh` prints nothing.
- Size: `git diff <start point> -- tests/run.sh | grep '^+[^+]' | grep -vE '^\+\s*($|#)' | wc -l` prints at most 270, and `grep -vcE '^\s*($|#)' tests/run.sh` at most 366 (286 at the start point). `git diff <start point> -- Makefile | grep '^+[^+]' | grep -vE '^\+\s*($|#)'` prints nothing.

---

## Documentation Impact

- `CLAUDE.md`, the `make test` bullet of "Building and testing": after "`make test` runs `tests/run.sh`", add that it runs its checks `JOBS` at a time (`make test JOBS=n`; default the CPU count, at most 4), each in a directory of its own, and prints their `FAIL` and `SKIP` lines in the order the checks start, std's runs first, so the output does not depend on `JOBS`. The rest of the bullet stays.
- `README.md`, the install block ([README.md:109](README.md#L109)): the comment of `make test` becomes `# runs tests/run.sh, JOBS checks at a time (default 4)`.
- `.agents/ssot/tests.md`: a paragraph under "Plan choices", "From plan `parallel-make-test` (2026-12-09)": the user's decision to make `make test` faster before the next plan series, which runs two or three implement workers at once; then the plan choices: checks as functions in background shells, `JOBS` at once, each in `$TMP/check<n>`; reports printed in start order without `PASS` lines; std's runs one check, started first, and simdutf's one check; `JOBS` from the environment or make's command line, default the CPU count up to 4, measured against the guard's memory limit; a shell that ends without a result is a failure. The measured figures go with it: 52 to 56 minutes before, about 17.5 after, and a peak of 3.1 GB of PSS with four checks against 1.8 GB before.
- `.agents/ssot/tests.md`, "Known gaps": one item: checks share the processors, so a test of a project script that waits a fixed time, such as `test_watch.sh`'s 60-second waits, has less margin while other checks run; the measured runs passed every time.
- `.agents/ssot/README.md`, the Tests line: add "`make test` runs its checks `JOBS` at a time, printed in a fixed order".
- `docs/build.md` needs no change: it says what `make test` runs (lines 141 and 890), not how it runs its checks.

---

## Potential Challenges

- **The EXIT trap in check shells.** Bash resets traps in background shells, so a check's shell does not run `trap 'rm -rf "$TMP"' EXIT` when it ends; do not add a trap inside a check.
- **`local name=$(...)` hides a status.** Declare a variable with `local` on its own line wherever the next line reads `$?` of the assignment, as `check_run` does.
- **`continue` and `return`.** A loop body's `continue` that left today's loop becomes `return` in its function; a `continue` inside a loop of the function (std's `cross` loop, `check_doc`'s `while read`) stays.
- **The project scripts' parent directory.** Each script's copy is now `$work/project`, and `$work` also holds `report`, `check`, `done` and `stderr`; no script writes a file of those names beside its copy (`grep -n '\.\./\(stderr\|report\|check\|done\)' tests/project/*.sh` prints nothing).
- **Timing under load.** Checks now share the processors; the prototype passed every check in five full runs at four and eight checks at once, `test_watch.sh` and `test_cove_test.sh`'s timeouts included.
- **A SIGKILL of the whole run** leaves `$TMP` behind, as today; the guard's kill does that.

---

## Critical Files

- [tests/run.sh](tests/run.sh): the whole file is restructured.
- [src/project/test_runner.cpp:440-499](src/project/test_runner.cpp#L440): `run_tests`, the precedent for a limit, a file per job and the summary line.
- [tests/project/lib.sh](tests/project/lib.sh): `fails`, which must keep working unchanged.
- [Makefile:114-118](Makefile#L114): the `test` target.
- [.agents/ssot/tests.md](.agents/ssot/tests.md): the sanitizer and cross-run decisions this plan keeps.

---

## Non-Goals

- **Running std's runs at the same time.** Each run is its own `cove test`, which runs single-threaded most of the time; splitting them into checks of their own ran the suite in 16.6 minutes at 4.8 GB, and at eight checks at once it reached the guard's limit (`## Addendum: Measurements`). It needs a copy per run and a way for a later run to learn the debug run's count; left for a machine with more memory or a smaller `cove`.
- **A memory-aware scheduler**, weighting checks by size: one count, `JOBS`, is enough at the default.
- **`make -j`**: make's own job count does not reach the recipe in a usable form; `JOBS` is the knob.
- **Faster single checks**, such as a release `cove` for `make test`: the debug_checked build's sanitizers are what make test checks cove with.

---

## Addendum: Measurements

Measured on 2026-12-09 in a prototype worktree at 14b201b3, on the 24-CPU WSL VM with 16 GB, each run through the guard script under `heavy.lock`, one at a time, with simdutf built and the website venv linked, so every check ran: 580 passed, 0 failed, 0 skipped in every complete run. Another worker's `make test` and builds ran on the machine at the same time, so MemAvailable before each run varied from about 10.5 GB down; the PSS column, sampled once a second, is the run's own process tree.

| Run | Design | `JOBS` | Wall time | Peak PSS | Lowest MemAvailable |
|---|---|---|---|---|---|
| B1 | today's `tests/run.sh` | – | 3367 s (56.1 min) | not sampled | 7.7 GB |
| B2 | today's `tests/run.sh` | – | 3110 s (51.8 min) | 1.8 GB | 9.0 GB |
| P1 | std one check, started in today's place | 8 | 1094 s | not sampled | 5.6 GB |
| P2 | every std run a check of its own | 8 | killed at 141 s | 6.4 GB | 3.5 GB |
| P3 | every std run a check of its own | 4 | 997 s | 4.7 GB | 5.1 GB |
| P4 | as P3, default `JOBS` | 4 | 995 s | 4.8 GB | 5.2 GB |
| P5 | std one check, started in today's place | 4 | 1162 s | 3.1 GB | 7.2 GB |
| P6 | std one check, started first (this plan) | 4 | 1048 s (17.5 min) | 3.1 GB | 7.0 GB |

Where the time goes, from B1's per-check times: `tests/run` 362 s, `tests/errors` 98 s, `tests/diagnostics` 145 s, std's 14 runs 1170 s (from 33 to 101 s each), simdutf 39 s, the project scripts 1440 s (`test_vscode.sh` 268 s, `test_cove_test.sh` 204 s, `test_mocks.sh` 144 s, `test_query.sh` 136 s), the documents 203 s, profile and site 2 s.

A std run is a single process most of its time: `cove test` of a copy of `tests/std` took 76 s of wall time and 85 s of processor time in debug, and 79 s and 91 s with `--release --cflag -UNDEBUG`, at 1.2 GB of resident memory. Two at once took 82 s and 87 s. In P2, eight of them ran at once, the machine's MemAvailable fell to 3.5 GB, and the guard killed the run.

---

## Implementation Notes

- **SIGINT in the check shells (deviation).** `start_check` runs a check as `{ trap - INT; "$@" ...; : >"$work/done"; } &`, where `## Internal Structure` has no `trap`. Bash sets SIGINT to ignored in a background shell of a non-interactive script, so on Ctrl-C a check's shell survived the signal that ended its `cove` and the main shell and went on with its next command: a small script showed the shell printing after SIGINT. `check_std` would then start its next `cove test`, and `check_doc` its next block, with `mkdir -p` recreating part of the `$TMP` that the main shell's EXIT trap had just removed. Taking SIGINT's default action back makes Ctrl-C end every check at once; a run started with SIGINT at its default and sent SIGINT left no process of its group. One code line, with a comment line on `start_check`; the ssot paragraph mentions it.
- **`JOBS` with leading zeros.** `JOBS=08` passes the check and is read as 8 (`10#`), not rejected and not read as octal by bash's arithmetic, which would stop the script with an error; `JOBS=00` is zero and rejected. One code line, `JOBS=$((10#$JOBS))`.
- **`plans/in-progress/`** did not exist at the start point, so the in-progress move created it.
- **Final `make test`**, through the guard with the default `JOBS` (4), simdutf built and the website venv linked: `580 passed, 0 failed, 0 skipped`, 1057 s of wall time, the guard's lowest MemAvailable 7287 MB, no kill. Again after the audit's fix, on the branch's final `tests/run.sh`: `580 passed, 0 failed, 0 skipped`, 1043 s, lowest MemAvailable 7387 MB, no kill.
- **Killed shell.** With a fake `cove` that sleeps, `kill -9` of a running `check_run`'s shell gave `FAIL check_run tests/run/attribute_spellings/: its shell ended before its result` among the reports, in its place.
- **Deterministic failures.** With one line changed in `tests/run/auto_deref/expected.txt`, in `tests/errors/alignof_expression/expect` and in the tour's `hello.cove` block, `make test` through the guard printed `FAIL run/auto_deref`, `FAIL errors/alignof_expression` and `FAIL docs/tour.md:11`, each whole with its output, and `577 passed, 3 failed, 0 skipped`, with the default `JOBS` (1049 s) and with `JOBS=2` (1657 s). The two logs differ in one line only: the tour block's path, `$TMP/check485/tree/hello.cove`, where `$TMP` is `mktemp`'s name of each run, as `$TMP/doc-trees` was before; with that name replaced, `diff` prints nothing. The three files were restored.
- **Audit round 1 fix: a failure's output ends with a newline.** Invariant: every result line a check writes, `PASS`, `FAIL` or `SKIP`, starts a line of the report, and `print_reports` reads every line, the last included. `report_failure` copied `$work/stderr` through `sed`, which keeps a missing last newline, so the next result of the same check was glued onto it, neither counted nor recognised, and an unterminated last line of a report was dropped by `read`. `report_failure` now adds the missing newline (`sed -e '$a\'`), and `print_reports` reads a last line without one (`|| [ -n "$line" ]`). `print_reports` is the only reader of the reports; `report_pass` and `report_skip` end with `echo`'s newline. Checked with the two functions alone on a report whose stderr ends without a newline: before, `partial last lineFAIL b` and one failure counted; after, two lines and two failures.
- **Follow-up after the user's answers (2026-12-09).** The user asked for output while the tests run, and for the audit's advisories as recommended. std's report, check 1, is now printed last, after the others' (`print_report` prints one directory's report, `print_reports` the others in start order), and the final wait prints each check's report as it ends, so failures show during the run; on a terminal, `print_reports` rewrites one line on standard error with the counts so far, which a log does not get. Each check's directory is removed once its report is printed. The EXIT trap ends each running check's process tree (`end_tree`, through `pgrep -P`), so a SIGTERM to the run's shell alone leaves no check running: with a stand-in `cove` that sleeps, three sleeping checks were gone after it. A `JOBS` beyond bash's integer range stays unchecked, recorded as a gap in `.agents/ssot/tests.md`. `tests/run.sh` grows past the plan's 366-line cap by these lines, at the user's request.

## Notes

[^order]: Today the std block runs after `tests/deps`. Starting it first lets the longest check, about 17 minutes, start at once instead of after the 420 short checks before it; P5, with std in today's place, took 1162 s, against 1048 s for P6. A `SKIP` line of std's (a missing instruction set or cross tool) therefore comes before the `tests/run` lines, and simdutf's after std's. The lines themselves are today's, and the order is fixed, so logs stay comparable line by line within a block.

[^no-xargs]: `xargs -P` or GNU `parallel` were not used: neither keeps `STRICT_C` and the other arrays, which bash cannot export, and `parallel` is not in the container image. Bash's own background jobs need no new tool and keep each check a shell function of the same script.

[^shared-state]: The search for shared state covered every write of `tests/run.sh`, the project scripts' writes outside their copy (`../`, `TMPDIR`, `XDG_CACHE_HOME`, `HOME`), and the compiler's own: `cove run`'s cache under `XDG_CACHE_HOME`, `mkdtemp` and `mkstemp` names under `TMPDIR` ([src/main.cpp:844](src/main.cpp#L844), [src/backend/cc.cpp:413](src/backend/cc.cpp#L413)), and `cove test`'s lock per build directory. std's tests write `/tmp/cove-io-test-<pid>`, named by the process. The project scripts that copy a `tests/run` program run it from their own copy, so its path, and so its cache directory, differs from `check_run`'s.

[^std-one-check]: std's runs share copies and build directories: the release runs with different flags all build in the `std` copy's `build/release`, and every later run must run as many tests as the debug run, the first. Keeping them in one check keeps both as today with no new rule. Giving each run a check of its own measured faster, 995 s, but at 4.8 GB of PSS against 3.1 GB, because the four checks at once were often four 1.2 GB `cove test` processes; at eight checks the run reached the guard's limit (`## Addendum: Measurements`, P2 to P4). It also needs a copy per run and a later run that waits for the debug run's count.

[^std-first]: With std's check in one of four slots, the other three run the remaining checks, about 2250 s of work one after another, in about 750 s, so std's check, about 1050 s, decides the length of the run. In P5, which started it after the 420 short checks, it started at 145 s and the run took 1162 s.

[^default-jobs]: The debug_checked `cove` runs under AddressSanitizer: a `cove run` of a `tests/run` program has about 0.6 GB resident, and std's `cove test` 1.2 GB. With four checks and std first (P6), the peak was 3.1 GB of PSS and the machine's MemAvailable stayed at 7.0 GB or more, against the guard's 4 GB limit, with another worker's builds running. Eight checks (P1) took 1094 s against P5's 1162 s, both bounded by std's check, at more memory. With std first, more than four checks cannot shorten the run, since three slots already finish the other checks before std's ends. A larger `JOBS` does not shorten the run on this machine, and a smaller one uses less memory for a longer run. On the CI runners, which have four CPUs, the default is 4, and the image's release `cove` is far smaller.
