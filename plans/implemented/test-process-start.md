---
depends-on: [std-fast-matrix]
---

# Test Process Start — Implementation Plan

## Overview

`cove test` starts each test's process with `fork` and `exec` in `start_process` ([src/backend/cc.cpp:524](src/backend/cc.cpp#L524)). Two costs come with that, both measured on 2026-12-22 ([research/check-speed.md](research/check-speed.md), sections 3.4 and 3.5, and `## Addendum: Measurements`):

- **Starts.** A `fork` from cove, which holds about 560 MB by then, takes about 11 ms; `posix_spawn` takes 0.5 ms. The runner starts tests one after another, so the 633 tests of a std run spend about 6.5 s just starting.
- **Core dumps.** The child sets a soft `RLIMIT_CORE` of 0 before `exec` (`execute`, [src/backend/cc.cpp:350](src/backend/cc.cpp#L350)). Where the kernel's `core_pattern` is a pipe (WSL's crash capture, Ubuntu's apport, systemd-coredump), the kernel ignores a limit of 0 and dumps anyway. Under QEMU each of std's 63 expected aborts then costs about 330 ms, and the machine writes the dumps one at a time. That is why std's five cross runs run last and one at a time in `tests/run.sh`.

This plan makes every start a `posix_spawn` and makes a test's process dump no core of any kind. The per-test setup that `posix_spawn` cannot do moves into the test process itself: `std::test::run`, the generated main's work ([lib/std/test.cove:751](lib/std/test.cove#L751)), sets the alarm the runner asks for with a new `--alarm <seconds>` argument, keeps the soft core limit of 0, and marks the process not dumpable. With the dumps gone, the cross runs go back among std's other target runs in `tests/run.sh`'s parallel phase. Results stay exact: the same tests run, judged the same way.

**Budget (hard).** Code lines are lines that are neither blank nor only a comment (`## Verification` gives the counts). `src/` ends with no more code lines than it has today (expected about 20 fewer), and the diff adds at most 60 code lines to it. `lib/std/test.cove` gains at most 16 code lines. `tests/run.sh` gains no code line (expected 3 fewer). Tests and documents are outside the budget.

---

## Architecture Decisions

### 1. `start_process` starts every child with `posix_spawn`, as `std::os::spawn` does

`start_process` keeps its job and its callers: compiles and links ([src/backend/cc.cpp:271](src/backend/cc.cpp#L271), `run_and_wait`), the watcher ([src/project/watch.cpp:111](src/project/watch.cpp#L111)) and the test runner. It finds the file to run with `find_on_path` ([src/backend/cc.cpp:94](src/backend/cc.cpp#L94)), as `execvp` would, and starts that file with `posix_spawn`. The output files are opened in the parent, as today, and passed as file actions. The precedent is `std::os::spawn` ([lib/std/os.cove:621-699](lib/std/os.cove#L621), [docs/rationale/processes.md](docs/rationale/processes.md)): a search in the parent, then `posix_spawn` with `dup2` file actions.[^find-on-path]

glibc's `posix_spawn` returns the `exec`'s error itself, so the close-on-exec pipe that carried `errno` back goes, with `execute`, `exec_failure`, `redirect_output` and `EXEC_FAILED_STATUS`. `start_failure` keeps its texts, `MISSING_LOADER` included.

What the child does today between `fork` and `exec`, and where each step goes:

| Child step today | Code | With `posix_spawn` |
|---|---|---|
| point stdout at `output` | `redirect_output`, `dup2` | `posix_spawn_file_actions_adddup2(…, files[0], STDOUT_FILENO)` |
| point stderr at `errors`, else at `output` | `redirect_output`, `dup2` | `adddup2` of `files[1]`, else `files[0]`, to `STDERR_FILENO` |
| close the pipe's read end | `close` | gone with the pipe |
| a test: stdin from `/dev/null` | `execute`, `open` and `dup2` | `posix_spawn_file_actions_addopen(…, STDIN_FILENO, input, O_RDONLY, 0)`, by a new `input` parameter |
| a test: `alarm(timeout + 5)` | `execute` | no attribute exists; `std::test::run` sets it (Decision 2) |
| a test: soft `RLIMIT_CORE` of 0 | `execute` | no attribute exists; `std::test::run` sets it (Decision 2) |
| `execvp`, searching `PATH` | `execute` | `find_on_path` in the parent, then `posix_spawn` of that file |
| on failure, write `errno` to the pipe, `_exit(127)` | `start_process` | `posix_spawn`'s result |
| environment | inherited | `environ` passed, the same |
| signal mask and dispositions | inherited, handlers reset by `exec` | the same: no `POSIX_SPAWN_SETSIGMASK` or `SETSIGDEF` |
| process group | not changed | not changed |
| other descriptors | inherited unless close-on-exec | the same |

`std::fflush(nullptr)` stays before the spawn, so cove's buffered output comes before the child's on a shared stream.[^no-vfork]

### 2. A test's process sets up itself under the runner

The runner starts a test as `<exe> <module::name> --results <file> --alarm <seconds>`. `std::test::run` already treats `--results` as "under cove's runner" ([lib/std/test.cove:757](lib/std/test.cove#L757)). It now also:

- calls a new static `leave_no_core()` in the `--results` branch, which keeps the soft `RLIMIT_CORE` at 0 (the hard limit as it is) and calls `prctl(PR_SET_DUMPABLE, 0)`;
- calls `alarm(<seconds>)` when `argv[4]` is `--alarm`, before the test's function runs.

A direct run, as under a debugger, gives neither argument, so its process keeps the user's limit and may dump, as [docs/build/testing.md:69](docs/build/testing.md#L69) says today. The runner computes the seconds as today: `std::max(timeout, timeout + ALARM_GRACE)` ([src/project/test_runner.cpp:459-461](src/project/test_runner.cpp#L459)).[^test-side]

### 3. Not dumpable, with the soft limit kept at 0

The kernel checks whether a process is dumpable before it looks at `core_pattern`, so a process marked not dumpable is never dumped: no file, no pipe, no socket. The soft limit of 0 stays for two readers: QEMU's user mode, which writes its own core of the emulated program by that limit, and programs the test starts with `exec`, which are dumpable again after their `exec` and inherit the limit.

| A test's process ends by `SIGABRT` | Today (limit 0) | After (limit 0, not dumpable) |
|---|---|---|
| native, file `core_pattern` | no dump | no dump |
| native, pipe `core_pattern` | dumped, 5 to 22 ms | no dump, 1.2 to 1.8 ms |
| AArch64 under QEMU, pipe `core_pattern` | QEMU dumped, 325 ms, one at a time machine-wide | no dump, no file, 11 to 12 ms |
| a program the test ran with `exec`, pipe `core_pattern` | dumped | dumped, as today |

A soft limit of 1, which the research proposed, stops a pipe's dump too, but QEMU 8.2 then writes a one-byte `qemu_<program>_<time>_<pid>.core` into the test's working directory for every abort, and tests run in the project directory ([docs/build/testing.md:76](docs/build/testing.md#L76)). Not dumpable with a limit of 0 leaves no file anywhere, measured natively and under QEMU.[^limit-one]

### 4. `std::test` imports the three headers privately

`std::test` adds `import c "sys/resource.h";`, `import c "sys/prctl.h";` and `import c "linux/prctl.h";`. `PR_SET_DUMPABLE` is declared in `linux/prctl.h`, which `sys/prctl.h` includes without making visible (spec 2.4). The precedent is a std module importing a header privately for its own use, as [lib/std/hash/crc32.aarch64.cove:17](lib/std/hash/crc32.aarch64.cove#L17) imports `arm_acle.h`. `alarm` comes from `std::posix::unistd` and `strtoul` from `std::libc::stdlib`, which `std::test` already imports.[^private-import]

### 5. The cross runs join std's other target runs

`tests/run.sh` drops `cross_runs`, the `JOBS=1` line and the last `start_std_runs` call ([tests/run.sh:1182-1184](tests/run.sh#L1182)). The cross loop ([tests/run.sh:1092-1102](tests/run.sh#L1092)) appends to `target_runs` after the wider runs, so `start_std_runs 1 "${target_runs[@]}"` starts them with the other heavy checks, under the same memory admission. `--timeout 60` for an emulated test stays.[^order]

The rule "the cross runs run alone, last, one at a time" was the orchestrator's recommendation, which the user accepted only because of the dumps (`plans/implemented/test-tiers.md`, Implementation Notes). It is read in these places, all of which change:

- `tests/run.sh`: `check_std_run`'s comment ([tests/run.sh:424-431](tests/run.sh#L424)), the order comment ([tests/run.sh:1048-1049](tests/run.sh#L1048)), the cross comment ([tests/run.sh:1088-1091](tests/run.sh#L1088)), and the three lines above;
- [tests/CLAUDE.md:7](tests/CLAUDE.md#L7): "started once every other check has ended, one at a time, as each test that aborts under QEMU costs a core dump …";
- [.agents/ssot/tests.md](.agents/ssot/tests.md): the `test-tiers` plan choice (line 47) and the known gap (line 66).

---

## Public API

```cpp
// src/backend/cc.h — the parameter time_limit goes; input is new. EXEC_FAILED_STATUS is removed.
pid_t start_process(const std::vector<std::string> &argv, const std::string &output, const std::string &errors = "",
                    const std::string &input = "");
```

The test executable's command line under the runner, which only cove's runner and `std::test::run` read:

```text
<exe> <module::name> --results <file> --alarm <seconds>
```

`std::test::run`'s signature does not change.

---

## Internal Structure

A helper in `cc.cpp`'s anonymous namespace replaces `redirect_output`, `execute` and `exec_failure`:

```cpp
/**
 * Start `file`, the program find_on_path gave for `argv[0]`, through posix_spawn: stdout at `files[0]`, stderr at
 * `files[1]`, else at `files[0]` (-1: inherited), and stdin at the file `input` unless it is empty. Writes the child's
 * pid into `pid`; returns 0, or the error posix_spawn or a file action gave.
 */
int spawn_child(const std::string &file, const std::vector<std::string> &argv, std::array<int, 2> files,
                const std::string &input, pid_t &pid) {
    std::vector<char *> args = c_argv(argv);
    posix_spawn_file_actions_t actions;
    int failed = posix_spawn_file_actions_init(&actions);

    if (failed != 0) {
        return failed;
    }

    int errors = files[1] >= 0 ? files[1] : files[0];

    if (files[0] >= 0) {
        failed = posix_spawn_file_actions_adddup2(&actions, files[0], STDOUT_FILENO);
    }

    if (failed == 0 && errors >= 0) {
        failed = posix_spawn_file_actions_adddup2(&actions, errors, STDERR_FILENO);
    }

    if (failed == 0 && !input.empty()) {
        failed = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, input.c_str(), O_RDONLY, 0);
    }

    if (failed == 0) {
        std::fflush(nullptr);    // cove's buffered output comes before the child's on a shared stream
        failed = posix_spawn(&pid, file.c_str(), &actions, nullptr, args.data(), environ);
    }

    posix_spawn_file_actions_destroy(&actions);

    return failed;
}
```

`start_process` then reads:

```cpp
pid_t start_process(const std::vector<std::string> &argv, const std::string &output, const std::string &errors,
                    const std::string &input) {
    std::array<int, 2> files = {open_output(output), open_output(errors)};
    bool opened = (output.empty() || files[0] >= 0) && (errors.empty() || files[1] >= 0);
    std::string file = argv.empty() ? "" : find_on_path(argv[0]);
    pid_t pid = -1;
    int failure = !opened ? errno : file.empty() ? ENOENT : spawn_child(file, argv, files, input, pid);
    // … close files[0] and files[1] when open; then, as today, when opened && failure != 0:
    //   g_start_failure = ENOENT for a file that exists (access F_OK) ? MISSING_LOADER : std::strerror(failure);
    // errno = failure; return failure == 0 ? pid : -1;
}
```

`errno` must be read for `!opened` before anything else can change it, as the line above does. `find_on_path` returns `""` for a name it does not find, which becomes `ENOENT` without a spawn; for a name with a `/` it returns the name, and `posix_spawn` reports what is wrong with that file.

In `lib/std/test.cove`, beside `run`:

```cove
/**
 * Makes sure that a test cove's runner started dumps no core, nor does a process it forks: the soft `RLIMIT_CORE`
 * goes to 0, which a file `core_pattern` and QEMU's user mode follow, and the process is marked not dumpable, which
 * the kernel follows for every `core_pattern`, a pipe such as WSL's crash capture or apport included. An expected abort
 * then costs no dump.
 *
 * Cost:
 * Three system calls: `getrlimit`, `setrlimit` and `prctl`.
 */
static void leave_no_core() {
    struct rlimit core = {};
    getrlimit(RLIMIT_CORE, &core);
    core.rlim_cur = 0;
    setrlimit(RLIMIT_CORE, &core);
    prctl(PR_SET_DUMPABLE, 0UL, 0UL, 0UL, 0UL);    // glibc's prctl reads four unsigned longs after the option
}
```

and in `run`, inside the matched test's branch:

```cove
        // Under cove's runner, argv is: the program, the test, --results, its file, --alarm, its seconds.
        if (argc > 3 && strcmp(argv[2], "--results") == 0) {
            // … fopen, its error and setvbuf as today …
            leave_no_core();
        }

        if (argc > 5 && strcmp(argv[4], "--alarm") == 0) {
            alarm((unsigned)strtoul(argv[5], nullptr, 10));
        }
```

This code compiled and ran as a single file with `-Werror` and `tests/run.sh`'s `STRICT_C` flags on 2026-12-22: the program aborted without a dump under the pipe `core_pattern` with an unlimited soft limit.

---

## Ordered Implementation Steps

1. **`src/backend/cc.cpp`: `posix_spawn`.** Add `#include <spawn.h>`; remove `#include <sys/resource.h>` (only `execute` uses it: `grep -n 'rlimit' src/backend/cc.cpp` finds nothing afterwards). Delete `redirect_output` (lines 69-78), `execute` (lines 345-363) and `exec_failure` (lines 365-381). Add `spawn_child` and rewrite `start_process` as `## Internal Structure` shows. In `run_and_wait` (line 119), call `start_process(argv, output, errors)`. Check: `grep -nE 'fork\(|execvp|pipe2|exec_report|EXEC_FAILED_STATUS' src/backend/cc.cpp` prints nothing; `fexecve` in `exec_program` stays.

2. **`src/backend/cc.h`.** Remove `EXEC_FAILED_STATUS` (lines 15-16). Give `start_process` the signature of `## Public API`. Its doc comment: `@param argv` "program name, found on PATH as execvp would (find_on_path in cc.cpp), followed by its arguments"; drop `@param time_limit`; add `@param input - if not empty, the file the program reads as stdin`; `@returns` "… or posix_spawn failed", and say that the child is started with `posix_spawn`, whose cost does not grow with cove's memory. In `start_failure`'s comment (lines 72-76), "the reason execvp, fork or pipe2 gave" becomes "the reason posix_spawn or a file action gave". Check: `grep -rn 'EXEC_FAILED_STATUS\|time_limit' src/` prints nothing.

3. **`src/project/test_runner.cpp`.** In `run_tests` (lines 459-461), start each test with
    `start_process({exe, test.name, "--results", test.results, "--alarm", std::to_string(std::max(timeout, timeout + ALARM_GRACE))}, test.log, "", "/dev/null")`,
    keeping the comment on the larger of the two. `ALARM_GRACE`'s comment (lines 63-67) says the alarm is the one `std::test::run` sets from `--alarm`. In [src/project/test_runner.h:48](src/project/test_runner.h#L48), the command becomes `<exe> <module::name> --results <file> --alarm <seconds>`, and the comment adds that the test's process sets that alarm, timeout plus 5 s, and dumps no core (`std::test::run`). Check: `grep -rn 'start_process' src/` shows the four callers, none with a number as its third argument.

4. **`lib/std/test.cove`.** After the imports (lines 28-37), add the three `import c` lines of Decision 4, with a trailing comment naming what each gives (`getrlimit`, `setrlimit`, `RLIMIT_CORE`; `prctl`; `PR_SET_DUMPABLE`). Add `leave_no_core` before `run`, and the two branches in `run`, as `## Internal Structure` shows. Update `run`'s doc comment: `argv` "then `--results <file> --alarm <seconds>` under cove's runner"; `Cost:` adds, under cove's runner, `leave_no_core`'s three system calls, a `strtoul` and an `alarm`. Check: build a test project (step 7) and `grep -c 'linux/prctl.h' build/debug-test/c/std__test.types.cove.h` gives 1 (the path under `c/` may differ; find it with `grep -rl`).

5. **`tests/run.sh`.** In the cross loop (lines 1092-1102), delete `cross_runs=()` and append to `target_runs` instead of `cross_runs`. Delete lines 1182-1184 (the comment, `JOBS=1`, `start_std_runs 1 "${cross_runs[@]}"`). In `check_std_run`'s comment (lines 424-431), keep the sentences up to "so it gets 60 s rather than cove's default 10." and delete the rest. In the order comment (lines 1048-1049), delete "; std's cross runs alone at the end (check_std_run says why)". In the cross comment (lines 1088-1091), "started last, also target runs" becomes "also target runs, started with the others". Check: `bash -n tests/run.sh`; `grep -n 'cross_runs\|JOBS=1' tests/run.sh` prints nothing; `grep -cvE '^\s*(#|$)' tests/run.sh` prints at most 748.

6. **Documents** (`## Documentation Impact`): `ARCHITECTURE.md`, `docs/build/testing.md`, `tests/CLAUDE.md`, `.agents/ssot/tests.md`. Then `make PROFILE=release` and `make PROFILE=release api-docs`, as step 4 changed a doc comment and moved lines of `lib/`.

7. **Tests.** In [tests/project/test_cove_test.sh](tests/project/test_cove_test.sh), after the `slow_test` block (line 410), add the block of `## Expected Behaviour`, table 3. The existing start-failure tests stay as they are and must pass unchanged: `test_scripts.sh` lines 190-199 (a missing loader, for `cove run` and for a test's start), `test_incremental.sh` line 69 (an output file that cannot be written), `test_cove_test.sh`'s `reads_empty_stdin`, timeouts and `--timeout 4294967292`.

8. **Size check** (`## Verification`, item 2), then the measured runs of `## Verification`, items 5 to 8, and an `## Implementation Notes` section in this plan with their numbers.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/project/test_runner.cpp` |
| Modify | `src/project/test_runner.h` |
| Modify | `lib/std/test.cove` |
| Modify | `docs/api/std/test.md` (written by `make api-docs`) |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/CLAUDE.md` |
| Modify | `docs/build/testing.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/tests.md` |

---

## Expected Behaviour

**1. The test's process, by how it runs** (table 3 tests the first two rows; `test_cove_test.sh`'s `reads_empty_stdin` the stdin):

| How the test executable runs | Pending alarm at the test's start | Soft `RLIMIT_CORE` | Dumpable | stdin |
|---|---|---|---|---|
| `cove test --timeout 7` | 12 s | 0 | no | `/dev/null` |
| `cove test --timeout 4294967292` | 4294967292 s, the timeout alone, as the sum would wrap | 0 | no | `/dev/null` |
| `build/debug-test/app <name>`, a direct run | none | the user's | yes | inherited |

**2. `start_process`** (existing tests, which must pass unchanged):

| Call | Result |
|---|---|
| `clang` on `PATH` | a pid; the file that runs is `find_on_path("clang")`, the one `compiler_identity` digests |
| a name on no `PATH` entry | -1; `start_failure()` is `No such file or directory` |
| an executable whose dynamic loader is missing | -1; `its dynamic loader or interpreter does not exist` (`test_scripts.sh`) |
| an `output` path that cannot be written | -1, no child; `cannot write '<path>': Permission denied` (`test_incremental.sh`) |
| `input` `/dev/null` | the child reads end of file at once (`reads_empty_stdin`) |

**3. The new block of `test_cove_test.sh`** (after `slow_test`), unit-testable:

```bash
# Under the runner a test's process has its alarm, the timeout plus 5 s, a soft core limit of 0 and is not dumpable,
# so an abort leaves no core file even where the user's limit allows one; a direct run sets up none of it.
cat >source/process_test.cove <<'COVE'
import std::test;
import std::libc::stdlib;
import c "unistd.h";
import c "sys/resource.h";
import c "sys/prctl.h";
import c "linux/prctl.h";

[[test]] void runs_under_the_runner() {
    unsigned left = alarm(0);
    struct rlimit core = {};
    test::check(left > 7 && left <= 12);
    test::check(getrlimit(RLIMIT_CORE, &core) == 0 && core.rlim_cur == 0);
    test::check(prctl(PR_GET_DUMPABLE, 0UL, 0UL, 0UL, 0UL) == 0);
}

[[test]] void aborts_without_a_core() {
    test::expect_abort("");
    abort();
}
COVE
(ulimit -c "$(ulimit -Hc)" && "$COVE" test --timeout 7 --filter process_test) | grep -q '^2 passed, 0 failed, 0 skipped$'
test -z "$(find . -maxdepth 1 \( -name 'core*' -o -name 'qemu_*.core' \))"
fails "check failed" build/debug-test/app process_test::runs_under_the_runner
rm source/process_test.cove
```

The subshell raises the soft limit to the hard one, so the test shows that the runner's setup, not the script's `ulimit -c 0` at line 6, keeps the core away. The direct run of the last line fails, since it has no alarm.

**4. `tests/run.sh`'s std runs** (manual, `## Verification`):

| Command | std runs | Order |
|---|---|---|
| `make test` | 4 | as today; the target runs left out, counted in the last line |
| `make test ONLY='std*'` | 14 on x86-64 | the 4, the 5 wider x86-64 runs, the 5 cross runs, all started as heavy checks with admission; `std/counts` last |
| `make test-checked` | all 14 | the same order, among the other checks; no check waits for the cross runs at the end |

---

## Verification

Build in the worktree first: `make PROFILE=release`, `make`, `make lint`. Run every `make test` through the memory guard of the user's notes, one heavy run at a time, and nothing else heavy meanwhile.

1. **Static checks.** The greps of steps 1, 2, 3 and 5. `bash -n tests/run.sh`.
2. **Size.** Code lines, with `C='^\s*(//|/\*|\*|$)'`:
    - `src/`: `git diff -U0 feature/std-fast-matrix -- src | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE "$C"` prints at most 60, and the same with `^-[^-]` and `s/^-//` prints at least as many (no net growth);
    - `lib/std/test.cove`: `grep -cvE "$C"` prints at most 338 (322 today);
    - `tests/run.sh`: `grep -cvE '^\s*(#|$)'` prints at most 748 (748 today).
3. **Targeted tests.** `make test ONLY='project/test_cove_test project/test_scripts project/test_incremental project/test_mocks project/test_bench project/test_watch'`.
4. **API reference.** `make PROFILE=release api-docs`; `git status docs/api` shows `docs/api/std/test.md` changed; `make test ONLY='api-docs api/examples'` passes.
5. **One QEMU run, timed.** `cat /proc/sys/kernel/core_pattern` (record it; on this machine `|/wsl-capture-crash …`). In a scratch copy of `tests/std` with `--target=aarch64-linux-gnu` in `[build]`'s `cflags` and `ldflags`, as `check_std_run` makes it, run `env QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max build/release/cove test --timeout 60` twice; record the second run's time, with nothing to build. Before this plan it took 25.3 s (research, section 3.5). Expect under 8 s. Then `find <copy> -name 'qemu_*.core' -o -name 'core*'` prints nothing. Do the same natively in debug (8.1 s before; expect under 5 s).
6. **`make test ONLY='std*'`**, release: 14 std runs and `std/counts` pass; the cross runs' `ok` lines come among the native runs' lines, not after them; `grep -c 'timed out' <log>` is 0. Record the run's time (before: about 5 minutes with the cross runs last, estimated from the research's 3.6-minute tail).
7. **`make test-checked ONLY='std*'`**: the same on the debug_checked cove. Record the time.
8. **`make test`**, whole: passes; record the time and the lowest MemAvailable against the last measured run (5 min 28 s, `plans/implemented/std-fast-matrix.md`).
9. **No files left.** After items 6 to 8, `find /home/jika/cpp/covelang/.worktrees/test-process-start -name 'qemu_*.core'` prints nothing.

---

## Documentation Impact

- **`docs/build/testing.md`.** Line 33: "Each test runs as `<exe> <module::name> --results <file> --alarm <seconds>`". Lines 69-70: "… a test that `cove test` runs writes none: under the runner, `std::test` sets its soft `RLIMIT_CORE` to 0 and marks the process not dumpable, so no `core_pattern`, a pipe to a crash reporter included, dumps it." Add after it, or in the "Limits:" bullet (line 105): a program a test runs with `exec` is dumpable again and keeps the limit of 0, so a pipe `core_pattern` may dump it.
- **`ARCHITECTURE.md`.** Stage 5 (line 9): `start_process` "finds the file as `execvp` would (`find_on_path`), the file `compiler_identity` digests, and starts it with `posix_spawn`, the output files and an optional input file as file actions, so a start costs the same whatever cove's size; `posix_spawn` returns the `exec`'s error, so the parent returns -1 rather than reading exit status 127 …; `start_failure` then says why, … else `posix_spawn`'s reason …". Stage 8 (line 13): each test runs "as `<exe> <name> --results <exe>.<n>.results --alarm <s>` with `start_process`, stdin at `/dev/null`; under the runner `std::test::run` sets the alarm of `--alarm`, `--timeout` plus 5 s or `--timeout` alone where the sum would wrap, a soft `RLIMIT_CORE` of 0 and the process not dumpable (`leave_no_core`)".
- **`tests/CLAUDE.md:7`.** Delete "started once every other check has ended, one at a time, as each test that aborts under QEMU costs a core dump of QEMU that a pipe `core_pattern`, such as WSL's crash capture, writes one at a time machine-wide,".
- **`.agents/ssot/tests.md`.**
    - New decision paragraph after "std's runs per tier" (line 27): "Test process start (2026-12-22, user decision behind it: make the checks themselves faster, not run fewer of them; results stay exact): tests start through `posix_spawn`; a test's process under the runner sets its own alarm and dumps no core, so std's cross runs run with the other target runs. Their earlier place, alone at the end and one at a time, was the orchestrator's recommendation, which the user accepted only because of QEMU's core dumps (plan `test-tiers`); it is withdrawn now that those dumps are gone (plan `test-process-start`)."
    - Trustworthy test results (line 9): after "a test's process runs with a soft `RLIMIT_CORE` of 0" add "(set by `std::test::run` under the runner since 2026-12-22, which also marks the process not dumpable)".
    - Plan choices (line 31): "a process per test started by exec" becomes "started by `posix_spawn`"; "`UBSAN_OPTIONS` and `RLIMIT_CORE` set by the runner" becomes "`UBSAN_OPTIONS` set by the runner; the alarm, the soft `RLIMIT_CORE` of 0 and the not-dumpable mark set by `std::test::run` from `--alarm` and `--results`".
    - `test-tiers` plan choices (line 47): replace "the cross runs started once every other check has ended, one at a time (`JOBS` set to 1), as … past their time limits when three cross runs ran beside the native ones;" with "the cross runs started once every other check had ended, one at a time, because of QEMU's core dumps (replaced on 2026-12-22 by plan `test-process-start`, which ends the dumps; they start with the other target runs);".
    - New plan choices paragraph, "From plan `test-process-start` (2026-12-22), plan choices open to change": `posix_spawn` of `find_on_path`'s file, as `std::os` does; the runner's `--alarm <seconds>` after `--results <file>`, read by `std::test::run`; not dumpable together with the soft limit of 0, rather than a limit of 1, which leaves QEMU's one-byte cores in the project directory; `std::test`'s private imports of `sys/resource.h`, `sys/prctl.h` and `linux/prctl.h`; the cross runs appended to `target_runs`.
    - Known gaps: delete the "Test tiers: where the kernel pipes core dumps …" bullet (line 66). Add: "Test process start: a program a test runs with `exec` is dumpable again, so a pipe `core_pattern` still dumps it when it crashes, as std's `kill -ABRT $$` test shows once per run; QEMU still prints `core dumped` for an aborting emulated test, which it did not dump; the alarm starts when `std::test::run` starts, after the loader, QEMU's start and C's constructors, so a test that hangs before `main` ends only by the runner's `SIGKILL`, not if cove is gone."
- **No user-facing feature changes**, so the spec, tour, rationale, `docs/from-c.md` and the README stay. `docs/std/test.md` does not describe the runner's arguments. `research/check-speed.md` is a report and stays as written.

---

## Potential Challenges

- **`errno` after a failed open.** `open_output` sets `g_start_failure`, then later code may change `errno`; read it first, as `## Internal Structure` does.
- **QEMU's message.** Every aborting emulated test still prints `qemu: uncaught target signal 6 (Aborted) - core dumped` into its log, as today; `expect_abort` matches the text after its call, so nothing changes.
- **A different QEMU.** A QEMU whose own core writer ignored the soft limit would write the emulated program's core into the project directory; QEMU 8.2 follows it, measured. The test of table 3 runs natively only, so the QEMU check is Verification item 5, by hand.
- **The `-UNDEBUG` x86-64 runs' timeouts** that the test-tiers notes recorded came from QEMU's dumps queued machine-wide; with none left, item 6 must show no `timed out` line. If one appears, record it and its test, and do not move the cross runs back without the user.
- **Memory with the cross runs in the parallel phase.** They are heavy checks, so admission counts them; item 8's lowest MemAvailable shows the margin.

---

## Critical Files

- [src/backend/cc.cpp:47-126](src/backend/cc.cpp#L47) and [:345-575](src/backend/cc.cpp#L345): `MISSING_LOADER`, `open_output`, `redirect_output`, `find_on_path`, `run_and_wait`, `execute`, `exec_failure`, `start_process`, `start_failure`.
- [lib/std/os.cove:605-710](lib/std/os.cove#L605): `add_file_actions` and `spawn`, the precedent for `posix_spawn` with file actions; [docs/rationale/processes.md](docs/rationale/processes.md) for why.
- [src/project/test_runner.cpp:441-500](src/project/test_runner.cpp#L441): `run_tests`.
- [lib/std/test.cove:730-794](lib/std/test.cove#L730): `run`.
- [tests/run.sh:402-446](tests/run.sh#L402) and [:1045-1190](tests/run.sh#L1045): `check_std_run` and the order of starts.
- [plans/implemented/test-tiers.md](plans/implemented/test-tiers.md), Implementation Notes, "The cross runs take turns, last".
- [research/check-speed.md](research/check-speed.md), sections 3.4, 3.5 and 7 (e1), (e2).

---

## Non-Goals

- **The query builds' `fork`** ([src/main.cpp:1496](src/main.cpp#L1496)): those children run cove's own code without `exec`, so `posix_spawn` cannot replace them.
- **Closing other descriptors in the child**, as `std::os::spawn` does: cove's children inherit what they inherit today.
- **Dumps of programs a test starts with `exec`**: they are dumpable again; a known gap, as today.
- **Running std's target runs in `make test` again**: the user's decision of 2026-12-22 stands; see the report's question.
- **Faster header reading and a shared header cache** (research, (b) and (e3)): their own plans.

---

## Addendum: Measurements

Measured on 2026-12-22 on the 24-thread, 16 GB WSL machine, `core_pattern` `|/wsl-capture-crash %t %E %p %s`, QEMU 8.2.2, glibc 2.39: a C program that sets up as asked and calls `abort()`, built natively and with `--target=aarch64-linux-gnu`, started from Python with the given soft limit, the median of 5 to 7 runs, cores found in the working directory counted and removed.

| Program | Parent's soft limit | Set in the program | Median | Files left |
|---|---|---|---|---|
| native | 0 | nothing | 5.3 ms | none (piped) |
| native | 1 | nothing | 1.7 ms | none |
| native | 0 | not dumpable | 1.8 ms | none |
| native | unlimited | limit 0, not dumpable | 1.2 to 1.3 ms | none |
| AArch64, QEMU | 0 | nothing | 324.7 ms | none (piped) |
| AArch64, QEMU | 1 | nothing | 12.8 ms | one 1-byte `qemu_*.core` per run |
| AArch64, QEMU | 0 | not dumpable | 12.3 ms | none |
| AArch64, QEMU | 1 | not dumpable | 11.3 ms | one 1-byte `qemu_*.core` per run |
| AArch64, QEMU | 0 | limit 1 | 11.7 ms | one 1-byte `qemu_*.core` per run |
| AArch64, QEMU | unlimited | limit 0, not dumpable | 11.0 to 11.9 ms | none |

The last row is this plan's setup with a user's unlimited limit, as a CI container may have. The program's own `setrlimit` and `prctl` reach QEMU's process, which emulates the program in the same process.

Expected savings, from these numbers and the research's (estimates, which Verification items 5 to 8 replace with measurements):

| Run | Check time saved | Wall time saved |
|---|---|---|
| one native std run | about 5 s: 4.5 s of starts, 0.5 s of dumps | the same, as starts are serial |
| one cross run | about 20 s: 15 s of dumps, 6 s of starts | the same |
| `make test` (4 std runs) | about 25 s: std's starts and dumps, about 6 s of compile starts | about 10 s |
| `make test ONLY='std*'` (14 runs) | about 2.5 min | about 3 min: the 3.6-minute serial tail goes |
| `make test-checked` | about 2.5 min plus compile starts | about 3 min of about 19: the serial tail (7.5 min at `-O0`, not measured at `-O1`) joins the parallel phase |

---

## Notes

[^find-on-path]: Searching in the parent, then `posix_spawn` of the file found, as `std::os` does, makes the file that runs the one `compiler_identity` digests ([src/backend/cc.cpp:514-522](src/backend/cc.cpp#L514)). `posix_spawnp` would search in the child, and the parent could not tell which file ran. Two differences from `execvp`: a `PATH` name whose only match is not executable gives `ENOENT`, as `find_on_path` skips it, where `execvp` gave `EACCES`; and glibc's `posix_spawn` does not run a file without a `#!` line through `/bin/sh` on `ENOEXEC`, as `execvp` does, so such a compiler wrapper fails with `Exec format error`, which says what is wrong.

[^no-vfork]: `vfork`, or a `clone` with `CLONE_VM | CLONE_VFORK` written by hand, would keep the child's setup in cove. The Clang Static Analyzer, which `make lint` runs as an error gate, flags `vfork` (`security.insecureAPI.vfork`). A hand-written `clone` child shares cove's memory and would call libc functions, under ASan's interceptors in the debug_checked build, before `exec`; glibc's `posix_spawn` exists to do that part safely.

[^test-side]: `posix_spawn` has no attribute for an alarm, a resource limit or the dumpable flag. The dumpable flag is reset by every `exec`, so only the test's process can set it. The alarm must be set in the child so that it ends the test when cove is gone, which is why it exists. A parent-side `setrlimit` around each spawn would change cove's own limit, so a crash of cove while tests run would lose its core. `std::test::run` already decides "under cove's runner" by `--results`, so the setup has one place.

[^limit-one]: For a file `core_pattern`, the kernel writes nothing when the limit is below the binary format's minimum, a page for ELF (`min_coredump` in `fs/coredump.c`), so a limit of 1 writes no file natively; for a pipe it treats 1 as "do not dump", a guard against recursive dumps, and logs a line for each refusal. QEMU's user mode writes its own core of the emulated program by the soft limit: at 0 it writes none, at 1 it writes one byte and then fails, which leaves the host limit at 1, so the kernel skips QEMU's own dump. Measured in `## Addendum: Measurements`.

[^private-import]: A `std::posix` module for each header would have to document every name the header declares, as `std::posix`'s modules do and `test_vscode.sh` checks (`.agents/ssot/c-standard-library.md`), for three names `std::test` uses internally. A private `import c` passes nothing on (spec 2.2); the generated C includes the headers in `std__test.types.cove.h`, which every test module's C includes, as for any module's `import c`.

[^order]: Appending the cross runs to `target_runs` keeps `start_std_runs`' rule that `STD_TARGETS=0` leaves out every target run, with one call. They start right after the wider x86-64 runs, before `fmt/std` and the light checks; a cross run takes about as long as a native one cold (39.7 s against 40.4 s for debug), so the order among them changes little.

---

## Implementation Notes

- **`errno` read before `find_on_path`.** `## Internal Structure` computes `file = find_on_path(argv[0])` before the line that reads `errno` for `!opened`, but `find_on_path` calls `access`, which can change `errno`. `start_process` reads `errno` into `failure` right after the opens, then calls `find_on_path`, then spawns only when the files opened, so a failed open reports its own reason, as the plan's Potential Challenges require.
- **`run`'s `Cost:` names the calls, not `leave_no_core`.** Step 4 asked the doc comment to name `leave_no_core`'s three system calls; `make api-docs` rejects a public doc comment that names an internal declaration (`run: names 'leave_no_core', an internal declaration`), so it names `getrlimit`, `setrlimit` and `prctl` instead.
- **The runner's local is `seconds`.** `run_tests` builds the alarm's text in a local `seconds`, not `alarm`, which would shadow `unistd.h`'s `alarm`.
- **Size** (`## Verification`, item 2, against 28c95571): `src/` adds 43 code lines and removes 64 (net 21 fewer; budget at most 60 added, no net growth); `lib/std/test.cove` has 338 code lines (322 before, budget 338); `tests/run.sh` has 745 (748 before, budget 748).
- **Static checks.** `grep -nE 'fork\(|execvp|pipe2|exec_report|EXEC_FAILED_STATUS' src/backend/cc.cpp` prints only `find_on_path`'s two comments, which say it searches as `execvp` would; `grep -rn 'EXEC_FAILED_STATUS\|time_limit' src/` and `grep -n 'cross_runs\|JOBS=1' tests/run.sh` print nothing; `bash -n tests/run.sh` passes; `std__test.types.cove.h` includes `linux/prctl.h` once. `make PROFILE=release`, `make` and `make lint` pass.
- **Test first.** The new block of `test_cove_test.sh` failed on the base's cove at its `2 passed` line (the process was dumpable) and passes after the change; `make test ONLY='project/test_cove_test project/test_scripts project/test_incremental project/test_mocks project/test_bench project/test_watch'` passed, as did `api-docs api/examples api/posix-gnu project/test_vscode tools fmt/std docs/build/testing.md`.
- **Measured** on 2026-12-22, the 24-thread, 16 GB WSL machine, `core_pattern` `|/wsl-capture-crash %t %E %p %s`, every run through the memory guard under the heavy lock. Final tip (after both fixes):
    - Item 5, a copy of `tests/std` for AArch64 under QEMU, `cove test --timeout 60`, second run, nothing to build: 6.47 s (25.3 s before); with `ulimit -c unlimited`, 6.60 s. Natively in debug: 2.75 s (8.1 s before), 2.80 s with `ulimit -c unlimited`. No `core*` or `qemu_*.core` file in either copy. (Between the two fixes the AArch64 copy took 13.1 s, which found fix 2.)
    - Item 6, `make test ONLY='std*' FRESH=1`, release cove: 15 passed (14 std runs and `std/counts`) in 7 min 45 s, no `timed out` line, lowest MemAvailable 7782 MB. Admission started within 1427 MB (MemFree less 2 GB under WSL bound it), so the runs went nearly one at a time: their check times add up to about 7.8 min. Each cross run took 11 to 29 s (about 45 s each before, `plans/implemented/test-tiers.md`). The same command on round 1's tree, with admission within 2764 MB, took 4 min 13 s, its cross runs' lines among the native target runs'. The wall time of this command follows the memory free at its start more than this plan.
    - Item 7, `make test-checked ONLY='std*'`, debug_checked cove, run once on round 1's tree (every test not dumpable; the final tip marks the same expected aborts, through `expect_abort`): 15 passed in 12 min 19 s; no `timed out` line; lowest MemAvailable 6864 MB. Admission let about one sanitized std run go at a time (`within 2573 MB`, 1500 MB per heavy check).
    - Item 8, `make test FRESH=1`, final tip: 712 passed, 0 failed, 0 skipped in 5 min 9 s (5 min 28 s before, `plans/implemented/std-fast-matrix.md`; 5 min 13 s on round 1's tree); lowest MemAvailable 7109 MB, highest footprint 13255 MB.
    - Item 9: no `qemu_*.core` under the worktree.
- **Audit round 1 fix: the not-dumpable mark moved into `expect_abort`.** The round found that Decision 3's mark, set for every test in `run`, changes what a test may do: the kernel gives a process that is not dumpable its own `/proc/self` files' ownership to root, so a test cannot read its `/proc/self/environ`, `auxv` or `mem` nor write its `comm` or `oom_score_adj`, and a debugger cannot attach to a hung test; a test that opened `/proc/self/environ` failed under `cove test` and passed on a direct run. Invariant restored: a test's process under the runner behaves as on a direct run, apart from the alarm, the soft `RLIMIT_CORE` of 0 and stdin, until it declares an abort; only then, in `expect_abort` under the runner (every process of the test, a forked child's included, as `results` is inherited), is it marked not dumpable, so the expected aborts, the ones that cost the dumps (63 per std run), still cost none. Readers of the mark: the kernel's core dump path and `/proc` ownership, `test_cove_test.sh`'s process block (now checking that a test is dumpable and opens `/proc/self/environ`, and that it is not dumpable after `expect_abort`), `docs/build/testing.md`, `ARCHITECTURE.md` stage 8, `test_runner.h` and `.agents/ssot/tests.md`; none needs the mark before `expect_abort`. A test that crashes without expecting an abort is dumped by a pipe `core_pattern`, as before this plan; that costs time only in a failing run (known gap). `lib/std/test.cove` ends at 338 code lines, the budget.
- **Fix 2, after audit round 2: a forked child that aborts on purpose calls `expect_abort` too.** Re-measuring after round 1's fix, the AArch64 copy took 13.1 s against 6.2 s: `math_test`'s `every_array_that_is_too_short_aborts` forks 26 children that abort on purpose and judges their signal itself, without `expect_abort`, so they were dumpable again and each cost a dump of QEMU (round 1's shape had marked them through `run`, which a fork inherits). Invariant: an expected abort costs no dump wherever it happens, as the process that aborts declares it with `expect_abort`, the one place that sets the mark. `expect_abort` already marks a forked child under the runner and records nothing for it (it returns before the `getpid() != main_process` work), so the fix documents that use in its doc comment and in `docs/build/testing.md`, has the math test's children call it, and pins it with `marks_a_forked_child` in `test_cove_test.sh`'s process block. Readers: the kernel's dump path, the two docs, the ssot's plan choice; a direct run is unchanged, as `expect_abort` in a child then only sets that child's `expecting`. No code line changed in `lib/` or `src/`.
- pending user review: should every test under the runner be marked not dumpable (the plan's Decision 3), or only once it calls `expect_abort`? — chose `expect_abort`, as audit round 1 recommends, because the mark takes a test's own `/proc/self` files and a debugger's attach away, which made a test's result differ between `cove test` and a direct run, while the dumps it saves are those of expected aborts.
- pending user review: should `std::test` import `sys/resource.h`, `sys/prctl.h` and `linux/prctl.h` privately, or get `std::posix` modules for them? — chose the private imports, as the plan recommends, because a `std::posix` module must document every name of its header for three names `std::test` uses internally.
- pending user review: where does the runner pass the alarm? — chose `--alarm <seconds>` after `--results <file>`, as the plan recommends, because `std::test::run` already reads `--results` as "under cove's runner", so the setup has one place.
- pending user review: programs a test starts with `exec` are dumpable again, so a pipe `core_pattern` may still dump them — chose to record it as a known gap (`.agents/ssot/tests.md`), as the plan recommends, because only the program itself can mark itself not dumpable after its `exec`.
- pending user review: the alarm starts when `std::test::run` starts, after the loader and C's constructors — chose to record it as a known gap, as the plan recommends, because `posix_spawn` has no attribute for an alarm and the runner's `SIGKILL` still ends such a test while cove runs.
- pending user review: should std's ten target runs come back into `make test`? — chose to leave them out, as the user decided on 2026-12-22, and record the time: `make test ONLY='std*'` took 4 min 13 s to 7 min 45 s with all 14 runs, by the memory free at its start, against 5 min 9 s for the whole `make test` with its 4; the ten target runs' check times add up to about 5.3 min.

### User review (2026-12-22)

The user accepted every choice marked pending user review as the worker made it: the not-dumpable mark set by `expect_abort` (also in forked children that abort on purpose), not by every test; the private imports of `sys/resource.h`, `sys/prctl.h` and `linux/prctl.h`; `--alarm <seconds>` after `--results <file>`; programs a test starts with `exec` staying dumpable, and the alarm starting in `std::test::run`, both as known gaps; std's target runs staying out of `make test`. Of the round-1 advisories, `find_on_path` now searches `/bin:/usr/bin` when `PATH` is unset, as glibc's `execvp` does; the other four stay as they are.
