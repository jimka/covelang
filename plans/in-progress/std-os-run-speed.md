---
depends-on: [std-os]
---

# os::run against Rust's Command::status — Implementation Plan

## Overview

`os::run` of `/bin/true` takes 1.01 to 1.03 times as long as Rust's `Command::status` (`Ratio` 0.970 to 0.991 in [docs/performance/results.md:213](docs/performance/results.md#L213) and [:474](docs/performance/results.md#L474)). This plan finds where that time goes and writes the answer down. It measures each step that `os::spawn` ([lib/std/os.cove:655](lib/std/os.cove#L655)) adds to a bare `posix_spawn`. The measurement runs in a scratch copy of `bench/compare` with two temporary C loops.

The planner's measurements already split the gap. The `stat` and `access` that check the program's file ([lib/std/os.cove:474](lib/std/os.cove#L474)) cost about 1 to 2 % of a spawn. The child's closing of descriptors from 3 up ([lib/std/os.cove:616](lib/std/os.cove#L616)) costs about 0.4 %. The argument copy and the `fflush` cost nothing measurable.[^planner-measure] The check keeps `ENOENT` and `EACCES` exact under QEMU's user mode. The closing is the user's no-stray-descriptor guarantee. Removing either one changes a result or the guarantee, so this plan trims nothing. It records the figures in [docs/performance/limits.md](docs/performance/limits.md), the rationale's Cost paragraph and the area file. The question of trimming the check goes to the user (Addendum: Options for the user).

**Budget: 0 lines of code** in `lib/`, `src/` and the committed `bench/compare`. About 12 changed lines of prose in three documents. The temporary C loops live only in a scratch copy and are never committed.

---

## Architecture Decisions

### Measure in the benchmark's own harness, in a scratch copy

Step 2 adds two C loops to a scratch copy of `bench/compare/source/os_test.cove` and runs `run.py` on that copy. The first loop is `posix_spawn` with std's file action. The second loop adds the path's `stat` and `access` on top. The precedent is the std-os plan's measurement: `run.py` on a scratch copy of `bench/compare` holding only `os_test.cove` ([plans/implemented/std-os.md:740](plans/implemented/std-os.md#L740)). Each loop is paired with `os::run` through `harness::measure` ([bench/compare/source/harness.cove:371](bench/compare/source/harness.cove#L371)), so each ratio has the same clock and the same interleaving as the published rows.[^scratch]

### The path check stays, for every name

`check_program`'s `stat` and `access` still run before every spawn, for a name with a `/` too. On Linux, glibc's `posix_spawn` already reports `ENOENT` and `EACCES` itself, so the check repeats that answer. Under QEMU's user mode, though, `posix_spawn` returns success for an `exec` that fails, and the child exits with 127. In that mode the check is the only source of `spawn`'s exact `ENOENT` and `EACCES`, and `make test` runs `os_test` there.[^qemu-check] Every cheaper form of the check that was tried either gives a different answer under QEMU or costs more.[^cheaper-checks]

### The closing of descriptors stays

`addclosefrom_np(3)` stays. It is the guarantee that a child inherits only descriptors 0, 1 and 2 (rule 6 of [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md)). It costs about 2 µs of a 470 µs spawn, about 0.4 %.[^closefrom-cost]

### The argument copy and the flush stay

`c_strings` ([lib/std/os.cove:361](lib/std/os.cove#L361)) and the `fflush` ([lib/std/os.cove:684](lib/std/os.cove#L684)) stay as they are. Their cost could not be told apart from noise.[^planner-measure] Rust also copies every argument.[^rust-spawn]

### Record the remaining gap as a limit

The figures from step 2 go in three places, each following its precedent:

- a bullet in [docs/performance/limits.md](docs/performance/limits.md), shaped like the `List` `extend` and `OrderedMap` bullets there;
- the rationale's Cost paragraph ([docs/rationale/processes.md:32](docs/rationale/processes.md#L32)), whose figure, "about a microsecond against the spawn's 440", is too low between spawns;[^one-microsecond]
- the two plan-choice lines of [.agents/ssot/std-os.md:15](.agents/ssot/std-os.md#L15).

### Stop rule

When step 2's figures do not account for the gap, as the table in step 3 defines, the implementer stops. They write the figures in `## Implementation Notes`, change no document, and report the unexplained part as a question. They invent no trim.

---

## Ordered Implementation Steps

1. **Syscalls per run.** Build the worktree's release compiler (`make PROFILE=release`). In the scratchpad, write `runs.cove`: a `main` that calls `os::run` on `Str args[] = { "/bin/true" };` three times and calls `abort()` when the run fails or the child does not succeed. Build it with `<worktree>/build/release/cove build runs.cove` and run `strace -f ./runs`. Check: between one `wait4` and the next `clone3`, the parent makes exactly `newfstatat(AT_FDCWD, "/bin/true", …)`, `access("/bin/true", X_OK)` and the `rt_sigprocmask` pair that `posix_spawn` itself makes. Before its `execve`, the child makes `close_range(3, 4294967295, 0)`. Write the lines in `## Implementation Notes`. Any other call, or one of these missing, is a finding for the stop rule.

2. **Decomposition in the harness (scratch only).** Copy `bench/compare` to `<scratchpad>/compare`. Delete every `source/*_test.cove` in the copy except `os_test.cove`. In the copy's `os_test.cove`:
    - add `import std::posix::stat;` and `import std::posix::unistd;`;
    - add the loop below, after `c_posix_spawn`, and two loops of the harness's `Loop` shape that call it, `c_closefrom` (`spawn_loop(in, n, false)`) and `c_std_steps` (`spawn_loop(in, n, true)`);
    - in `starts_and_waits`, after the `c_posix_spawn` line, add `harness::measure("os::run, /bin/true", std_run, "posix_spawn closing from 3 (C)", c_closefrom);` and `harness::measure("os::run, /bin/true", std_run, "stat, access, posix_spawn closing from 3 (C)", c_std_steps);`;
    - add both loops to `processes_work_alike`'s `names` and `loops`.

    ```cove
    /** posix_spawn of /bin/true with std's file action, closing every descriptor from 3 up, after std's check of
     *  the path when check is true; then waitpid. The children that exited with 0. */
    static void spawn_loop(Inputs *in, size_t n, bool check) {
        static char program[] = "/bin/true";
        char *argv[] = { program, nullptr };
        uint64_t succeeded = 0;

        for (size_t i = 0; i < n; i++) {
            struct stat info = {};

            if (check && (stat::stat(program, &info) != 0 || unistd::access(program, X_OK) != 0)) {
                ensure((os::Error){ errno, error::ERRNO }, "check /bin/true");
            }

            posix_spawn_file_actions_t actions = {};
            (void)spawn::posix_spawn_file_actions_init(&actions);
            (void)spawn::posix_spawn_file_actions_addclosefrom_np(&actions, 3);
            pid_t pid = 0;
            int failed = spawn::posix_spawn(&pid, program, &actions, nullptr, argv, os::_environ);
            (void)spawn::posix_spawn_file_actions_destroy(&actions);
            int status = 0;

            if (failed != 0 || wait::waitpid(pid, &status, 0) != pid) {
                ensure((os::Error){ failed != 0 ? failed : errno, error::ERRNO }, "run /bin/true");
            }

            succeeded += WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }

        in.result = succeeded;
    }
    ```

    Build the clang 22 cove as the Makefile's `bench-compare` recipe does: `make PROFILE=release ROOT_BUILDDIR=build/compare-clang22 LLVM_BINDIR=$(llvm-config-22 --bindir)`. Run `make simdutf SIMDUTF_REPO=$HOME/cpp/external_repos/simdutf` once, if `build/simdutf` is missing. Then, from the worktree's root, alone on a quiet machine as the run's rules for benchmarks say:

    ```sh
    LLVM22_CONFIG=llvm-config-22 ZIG=/opt/zig/build/stage3/bin/zig \
    PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH} \
    python3 <scratchpad>/compare/run.py $PWD/build/release/cove $(llvm-config-20 --bindir)/clang++ \
        $PWD/build/compare-clang22/release/cove > <scratchpad>/os-split.md
    ```

    Check: the same-answer test passes, and `os-split.md` has six `os::run` rows per flag set. Copy the default-flags rows into `## Implementation Notes` as printed.

3. **Judge the split.** Take the three std columns of the default-flags table (`std`, `-O3`, clang 22). In each cell, *within the spread* means that `|ratio − 1|` is at most the larger of the cell's two `±` figures. Work out:
    - `T`: std's median for the `c_std_steps` row, in µs, rounded to 10;
    - `S`: the `c_std_steps` median minus the `c_closefrom` median, in µs, rounded to 1 (the check);
    - `C`: the `c_closefrom` median minus the `c_posix_spawn` median, in µs, rounded to 1 (the closing).

    Give `S` and `C` as a range over the three columns when they differ.

    The first row that applies, from the top, decides:

    | Figures at default flags | Action |
    |---|---|
    | Rust's ratio above 1.0 beyond its spread in all three columns | no gap left to explain: write that in `## Implementation Notes`, skip step 4, report it |
    | `c_std_steps` within the spread in at least two of the three columns | the split accounts for the gap: go to step 4 |
    | anything else | something else in `os::run` costs, or the run is too noisy: stop (stop rule) |

    The planner's figures predict the first row: `c_std_steps` at 0.99 to 1.0, `S` about 5 to 9, `C` about 2, `T` about 460 to 540.[^planner-measure]

4. **Record the figures.** Fill `{S}`, `{C}` and `{T}` from step 3. Write the prose by [WRITING.md](WRITING.md).
    - [docs/performance/limits.md:48](docs/performance/limits.md#L48): before the `- The machine is WSL2 …` bullet, insert:

      > - `os::run` of `/bin/true` took 1.01 to 1.03 times the time of Rust's `Command::status` (`Ratio` 0.970 to 0.991). Rust's child runs the `exec` alone. std's `spawn` first checks the program's file with a `stat` and an `access`, about {S} µs of the {T}, and its child closes every descriptor from 3 up, about {C} µs. A C loop doing those steps on `posix_spawn` took as long as `os::run`, within the spread. The check keeps a missing or forbidden program's `ENOENT` and `EACCES` exact under QEMU's user mode, where `posix_spawn` reports a failed `exec` as success. The closing keeps a descriptor that C code opened without close-on-exec out of the child ([Processes](../rationale/processes.md)). Plan `std-os-run-speed` measured both and kept both.

    - [docs/rationale/processes.md:32](docs/rationale/processes.md#L32): replace the sentence "A spawn costs the search, a `stat` and an `access` per `PATH` candidate, about a microsecond against the spawn's 440." with "A spawn checks each `PATH` candidate, or the file a name with a `/` gives, with a `stat` and an `access`: about {S} µs for the file it runs, against the {T} µs of starting `/bin/true` and waiting for it, most of what `os::run` takes beyond Rust's `Command::status` ([Limits](../performance/limits.md))." In the next sentence, replace "and `posix_spawn`." with "and `posix_spawn`, whose child's closing of descriptors from 3 up adds about {C} µs."
    - [.agents/ssot/std-os.md:15](.agents/ssot/std-os.md#L15): append to the search line "; the check runs for a name with a `/` too, which costs about {S} µs of a {T} µs spawn of `/bin/true` and keeps `ENOENT` and `EACCES` exact under QEMU's user mode (measured by plan std-os-run-speed)". Append to the next line ("Each spawn: …") "; the closing costs about {C} µs".

    Check: `grep -n 'about a microsecond' docs/rationale/processes.md` finds nothing; `grep -c 'std-os-run-speed' docs/performance/limits.md .agents/ssot/std-os.md` gives 1 for each file.

5. **Check the documents.** Run `python3 tools/docs/prose_check.py docs/performance/limits.md docs/rationale/processes.md`. None of the changed paragraphs may pass 150 words. Run `make docs`, which builds the site with `--strict`, so the two new links must resolve. When `build/docs-venv` is missing and there is no network, run `make test` through the guard instead; its website check builds the site the same way. Check: `git -C <worktree> diff --stat` names only the three files of step 4, besides the plan.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `docs/performance/limits.md` |
| Modify | `docs/rationale/processes.md` |
| Modify | `.agents/ssot/std-os.md` |

The scratch copy `<scratchpad>/compare`, `runs.cove` and `os-split.md` are not part of the repository.

---

## Verification

- **Size:** `git -C <worktree> diff --stat -- lib src bench Makefile` prints nothing: 0 lines of code, within the budget of 0.
- **Measurement:** steps 1 to 3's figures, as printed, are in `## Implementation Notes`, with the step 3 row that applied.
- **Documents:** step 5's `prose_check.py` and `make docs`.
- **No behaviour change:** no file under `lib/` changes, so `os_test` and `docs/api/` stay as they are, and `make test` needs no rerun for them.

---

## Documentation Impact

No public API changes. `docs/performance/limits.md` gets the new limit, `docs/rationale/processes.md` gets the corrected cost, and `.agents/ssot/std-os.md` gets the cost behind two plan choices. `docs/performance/results.md` stays as printed: this plan adds no permanent row.

---

## Potential Challenges

- **Noise on WSL2:** the spread is ±1 to 2 %, about the size of the effect. Run alone, with no other agent's build or test running, and judge by step 3's table, not by one cell.
- **Contender builds take minutes:** `run.py` builds the C++, Rust and Zig sides even for one test file. Start it once, in the background, and wait for it to finish.
- **Placeholders left in:** step 4's check greps for the old sentence. Also grep the three files for `{S}`, `{C}` and `{T}`, which should find nothing.

---

## Critical Files

- [lib/std/os.cove:474](lib/std/os.cove#L474) (`check_program`), [:525](lib/std/os.cove#L525) (`program_path`), [:616](lib/std/os.cove#L616) (`add_file_actions`), [:655](lib/std/os.cove#L655) (`spawn`): the steps being measured.
- [bench/compare/source/os_test.cove:45](bench/compare/source/os_test.cove#L45) (`c_posix_spawn`): the shape of the temporary loops. [:65](bench/compare/source/os_test.cove#L65) (`starts_and_waits`): where they are measured.
- [plans/implemented/std-os.md:740](plans/implemented/std-os.md#L740): the earlier figures and the scratch-copy method this plan follows.
- [docs/performance/limits.md](docs/performance/limits.md): the bullet precedent.
- `~/.rustup/toolchains/1.89-x86_64-unknown-linux-gnu/lib/rustlib/src/rust/library/std/src/sys/process/unix/unix.rs`, lines 443 to 800: Rust's `posix_spawn` path.

---

## Non-Goals

- **Skipping the check for a name with a `/`:** this gives parity with Rust. Under QEMU's user mode, though, a missing or forbidden program named by its path would then read as an exit with 127. That changes `spawn`'s results, so it is a question for the user (Addendum: Options for the user).
- **Dropping or narrowing `addclosefrom_np`:** that is the no-stray-descriptor guarantee, and its 0.4 % is not the gap.
- **Searching in the child with `posix_spawnp`, as Rust does:** it has the QEMU problem of the item above. It also breaks the single answer that `find_program` and `spawn` share, for a `PATH` longer than glibc's 4,095 bytes or a name longer than 255 bytes.[^rust-spawn]
- **Permanent decomposition rows in `bench/compare`:** the limits bullet records the figures. Rows would lengthen every run to restate it.

---

## Addendum: Planner's measurements

All runs: WSL2, AMD Ryzen 9 7900, glibc 2.39, clang 20 `-O2`, starting `/bin/true` and waiting for it. Each figure is a median over 31 rounds of 150 to 250 spawns per variant, with the variants interleaved spawn by spawn.

A C program, each variant on bare `posix_spawn`:

| Variant | Median ns | Against bare |
|---|---|---|
| bare `posix_spawn` (the C row's loop) | 526,033 | 1.000 |
| + `addclosefrom_np(3)` | 530,279 | 1.008 |
| + `stat` and `access` of the path | 534,822 | 1.017 |
| + argument block and `fflush(NULL)` | 526,050 | 1.000 |
| all of std's steps | 537,154 | 1.021 |
| Rust's: empty file actions, `POSIX_SPAWN_SETSIGDEF` for `SIGPIPE` | 529,521 | 1.007 |

A Cove program built by the std-os worktree's compiler, with `os::run` itself:

| Variant | Median ns | Against `os::run` |
|---|---|---|
| `os::run` | 535,144 | 1.000 |
| bare `posix_spawn` | 525,736 | 0.982 |
| + `addclosefrom_np(3)` | 527,566 | 0.986 |
| + `stat`, `access` and `addclosefrom_np(3)` | 533,082 | 0.996 |

In a loop of their own, `stat` and `access` of `/bin/true` take 1.5 and 1.3 µs. Between spawns they cost 5 to 9 µs together, perhaps because the parent wakes from `waitpid` with cold caches. An A/A run of bare `posix_spawn` against itself, with samples alternating as `std::bench` alternates them, read 0.997 to 1.011, so the harness has no order bias of that size.

## Addendum: Options for the user

The check is about 1 to 2 % of a spawn of `/bin/true`, so 5 to 9 µs. For a program like Cove's compiler, which runs clang for tens of milliseconds, that is about 0.02 %.

1. **Keep the check** (this plan, recommended). Errors stay exact under QEMU's user mode, and `find_program` and `spawn` keep one answer. `os::run` stays 1 to 3 % behind Rust's `Command::status` on `/bin/true`.
2. **Skip the check for a name with a `/`.** This gives parity with Rust on Linux, the benchmark's case. Under QEMU's user mode, `spawn` of a missing file, a file without execute permission, or a directory named by its path would succeed, and the child would exit with 127. Three checks of `spawn_reports_missing_and_forbidden_programs` (`e2`, `e3`, `e4`) would then fail under QEMU, and the known gap in `.agents/ssot/std-os.md` would grow.
3. **Ask once per process whether `posix_spawn` reports a failed `exec`**, by spawning `""` at first use, and skip the check when it does. This is exact everywhere. The probe costs about 135 µs, the savings of 15 to 27 spawns, so a process that starts one program pays about 25 % more for it. Under QEMU it makes one extra child, which a `wait_any` on another thread could receive.

## Notes

[^planner-measure]: See Addendum: Planner's measurements. `strace -f` of `os::run` showed, per run, `newfstatat` and `access` in the parent and `close_range(3, ~0U, 0)` in the child, beyond what the C row's loop makes. The argument block's `malloc` and `free` and `fflush(NULL)`, about 9 ns in a loop of its own, read 1.000 against bare `posix_spawn`.

[^scratch]: A scratch copy keeps `bench/compare` and `docs/performance/results.md` as they are. The published table stays one run of one commit, and the measurement adds nothing that every later run would repeat. A stand-alone C program, which the planner used, does not share `std::bench`'s sampling with the published rows, so step 2 repeats the split in the harness.

[^qemu-check]: plans/implemented/std-os.md, footnote `qemu`: under `qemu-aarch64` and `qemu-riscv64` 8.2.2, `posix_spawn` of `/nonexistent/prog` and of a file without execute permission returned 0, and `waitpid` gave 127. QEMU's user mode turns `CLONE_VM | CLONE_VFORK` into a `fork`, so the child's error never reaches the parent's memory. `make test` runs `tests/std` for AArch64 and RISC-V 64 under QEMU, and [tests/std/source/os_test.cove:251](tests/std/source/os_test.cove#L251) checks `ENOENT` for `/nonexistent/x` and `EACCES` for a file without execute permission and for `/`.

[^cheaper-checks]: Measured or worked through by the planner, and rejected. `access` alone takes 1.3 µs where `stat` and `access` take 2.7, but it passes a directory, which would then read as exit 127 under QEMU, and it would pick a directory as a `PATH` candidate. One lookup through `open(O_PATH)`, `fstat`, `faccessat(AT_EMPTY_PATH)` and `close` took 4.0 µs, slower than the two calls. Working out execute permission from `stat`'s mode bits misses ACLs and root's override, so it is not exact. Checking after a successful `posix_spawn` instead of before cannot tell a deleted file from a failed `exec` without waiting for the child. A per-process probe is option 3 of the Addendum: Options for the user.

[^closefrom-cost]: In the Cove program, 527,566 against 525,736 ns. In the C program, 530,279 against 526,033. The `close_range` runs in the child while the parent waits, under `CLONE_VFORK`. Rust's child spends about as much resetting `SIGPIPE` (1.007 in the C program).

[^rust-spawn]: Rust 1.89, `library/std/src/sys/process/unix/unix.rs`. On glibc 2.24 and later, `Command::spawn` takes `posix_spawn` when nothing needs `fork` (line 443). It makes file actions with an `adddup2` only for redirected streams and none for inherited ones (lines 692 to 711). It sets `POSIX_SPAWN_SETSIGDEF` for `SIGPIPE` (line 737). It calls `posix_spawnp` with the program as given (line 751), so a name with a `/` goes straight to `execve` and a bare name is searched in the child. It adds no `closefrom` and checks no file in the parent. Its `Command` keeps each argument as a `CString`, allocated when the argument is added, so it copies the arguments too. glibc's search in the child reads at most 4,095 bytes of `PATH` and refuses a name of 256 bytes or more with `ENAMETOOLONG`, where std's search reads all of `PATH`.

[^one-microsecond]: The std-os plan measured the two calls in a loop of their own. Between spawns they took 5 to 9 µs in the planner's runs (Addendum: Planner's measurements), so "about a microsecond" understates them, and the accurate-information rule asks for the measured figure.
