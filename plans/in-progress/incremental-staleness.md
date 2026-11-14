# Incremental Staleness — Implementation Plan

## Overview

`tests/project/test_incremental.sh` fails about once in 25 runs on this machine, at different lines (20, 23, 24, 30, 43, 67). The cause is the system clock, not timestamp granularity alone. Under WSL2, Hyper-V time sync steps the wall clock back by 0.65 to 0.75 s every 31.5 s. A file written just after a step gets an older modification time than a file written just before it. Every staleness decision in the incremental build compares modification times: `object_is_stale` ([src/backend/cc.cpp:95](src/backend/cc.cpp#L95)) asks whether an input is newer than its object, and `needs_link` ([src/backend/cc.cpp:121](src/backend/cc.cpp#L121)) asks whether an object is newer than the executable. After a step, an edit made within 0.65 s of the previous compile looks older than the object, and `cove build` silently keeps the stale object.[^repro] The test has the same flaw in its own checks (`touch marker` then `find -newer marker`).

Users can hit this, so the tool is fixed, not just the test.[^user-reachable] An object becomes out of date when the **content** of its inputs changes, not when their times compare a certain way. After each successful compile, cove writes `obj/<module>.sum`: a digest of the path and content of every file the compiler's `.d` dependency file lists. A later build recomputes the digest and compiles the object again when it differs. The executable is linked when an object was compiled or it is missing, and it is removed before any compile, so an interrupted build still links next time. No timestamp is compared anywhere in `src/backend/cc.cpp` afterwards. The test switches from "newer than a marker" to "modification time changed", and gains a regression case that dates an object and the executable in the future, which reproduces a clock step deterministically.

**Size budget (hard): at most 45 added lines of code in `src/`, at most 80 insertions in all (comments and blank lines included), and `src/` grows by at most 40 lines net**, measured with `git diff --shortstat main -- src`. The estimate is about 70 insertions and 40 deletions, all in `src/backend/cc.cpp`, `src/backend/cc.h` and one comment in `src/support/source.cpp`. Tests and docs are not counted.

---

## Architecture Decisions

### Staleness is decided by a content digest of the `.d` inputs

A new `input_digest` reads `obj/<module>.d` and walks its prerequisites exactly as `object_is_stale` does today (text after the first `:`, split on whitespace, skip lone `\`, stop at a `header:` rule that `-MP` adds). For each prerequisite it appends the path, the content length and the content to one string, and the digest is `std::to_string(std::hash<std::string>{}(that string))`. The object is compiled again when the object, the `.d` file or the `.sum` file is missing, when a listed file cannot be read, or when the digest differs from the text of `obj/<module>.sum`.[^digest]

| State before the build | Compile `net__greet.o`? |
|---|---|
| `greet.cove` edited, so `c/net__greet.c` has new content (any modification time, even one older than the object) | yes |
| `c/main.c` touched but not changed | no |
| `obj/net__greet.sum` missing (first build after this change, or its last compile did not finish) | yes |
| `obj/net__greet.o` dated an hour in the future, inputs unchanged | no |
| a header listed in `obj/net__greet.d` deleted | yes |

This reverses the earlier choice of timestamps over content hashes in `plans/implemented/incremental-builds.md`.[^reversal]

### The `.sum` record follows the `command` stamp's lifecycle

The precedent is the `command` stamp in `compile_incrementally` ([src/backend/cc.cpp:274-289](src/backend/cc.cpp#L274-L289)): removed before compiling, written only after every compile succeeds. Each `.sum` file of an object about to be compiled is removed before `run_parallel` starts, and written after `run_parallel` returns 0, from the `.d` file the compile just produced.[^sum-lifecycle]

### The executable is linked when an object was compiled or it is missing

Before `run_parallel` starts, when there is at least one compile, `compile_incrementally` removes the executable. After the compiles, it links when `compiles` is not empty or the executable does not exist. `needs_link` is deleted.[^link]

This is a visible change: a build that fails while compiling leaves no executable, where it used to leave the previous one. `docs/build.md` says so.

### The test compares modification times for equality

The test's helper `rebuilt` records each object's modification time before the command and prints the objects whose time changed. A clock step can make a later time smaller, but a rewritten file never keeps exactly its old nanosecond time, so "changed" is reliable where "newer than marker" is not.[^equality] The checks that a build wrote nothing (old lines 15–17 and 36–39) compare full listings of names and times before and after.

---

## Internal Structure

`input_digest` takes over the `.d` reading from `object_is_stale`; the loop body is the only new logic:

```cpp
/** A digest of the path and content of each file `depfile` lists, or "" if it or one of those files cannot be read. */
std::string input_digest(const std::string &depfile) {
    std::unique_ptr<SourceFile> deps = load_source(depfile);
    size_t colon = deps == nullptr ? std::string::npos : deps->text.find(':');

    if (colon == std::string::npos) {
        return "";
    }

    std::string inputs;

    // The rule's prerequisites follow its first `:`, separated by whitespace and `\` line continuations.
    for (const std::string &input : split_command(deps->text.substr(colon + 1))) {
        // A `header:` rule that -MP adds after the first rule ends the list.
        if (input.ends_with(':')) {
            break;
        }

        if (input == "\\") {
            continue;
        }

        std::unique_ptr<SourceFile> file = load_source(input);

        if (file == nullptr) {
            return "";
        }

        // The length ends each file's text, so two different lists never give the same string.
        inputs += input + "\n" + std::to_string(file->text.size()) + "\n" + file->text;
    }

    return std::to_string(std::hash<std::string>{}(inputs));
}

/** True if `<base>.o` or `<base>.sum` is missing, or the files `<base>.d` lists no longer match `<base>.sum`. */
bool object_is_stale(const std::string &base) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(base + ".sum");
    std::string digest = input_digest(base + ".d");

    return !fs::exists(base + ".o", ec) || recorded == nullptr || digest.empty() || recorded->text != digest;
}
```

The `digest.empty()` test matters: a `.sum` written as `""` (a listed file vanished between the compile and the digest) must never match a later `""`.

`compile_incrementally` after the change, from the stamp removal on:

```cpp
    // Until every compile succeeds, no stamp: the next build, whatever its commands, then compiles every object again.
    if (commands_changed) {
        fs::remove(obj_dir + "/command", ec);
    }

    // Likewise an object being compiled has no record and the executable is gone until the build succeeds, so a failed
    // or interrupted build is compiled and linked again by the next one.
    for (const CompileJob &job : compiles) {
        fs::remove(job.base + ".sum", ec);
    }

    if (!compiles.empty()) {
        fs::remove(exe, ec);
    }

    // … hardware_concurrency, run_parallel, failure report, command stamp write: unchanged …

    for (const CompileJob &job : compiles) {
        if (!write_file(job.base + ".sum", input_digest(job.base + ".d"))) {
            return false;
        }
    }

    CcCommand link{.cc = cmd.cc, .cflags = {}, .ldflags = cmd.ldflags};

    return (compiles.empty() && fs::exists(exe, ec)) || compile_and_link(link, objects, exe);
```

---

## Ordered Implementation Steps

1. **`src/backend/cc.cpp`, `CompileJob`** ([line 86](src/backend/cc.cpp#L86)): add a field between `argv` and `log`:
   ```cpp
   /** The object's path without its extension: the compile writes `<base>.o` and `<base>.d`, and `<base>.sum` records its inputs. */
   std::string base;
   ```
   In `stale_compiles` ([line 204](src/backend/cc.cpp#L204)) build the job as `CompileJob{.argv = cmd.cc, .base = base, .log = base + ".log"}` (designators in field order).

2. **`src/backend/cc.cpp`, staleness**: replace `object_is_stale(object, depfile)` ([lines 94–118](src/backend/cc.cpp#L94-L118)) with `input_digest(depfile)` and `object_is_stale(base)` as in _Internal Structure_. Change the call in `stale_compiles` to `object_is_stale(base)`. Add `#include <functional>` for `std::hash`, in alphabetical order after `<filesystem>`.
   Check: `grep -n 'last_write_time' src/backend/cc.cpp` still shows only `needs_link` (removed next).

3. **`src/backend/cc.cpp`, link**: delete `needs_link` ([lines 120–128](src/backend/cc.cpp#L120-L128)). In `compile_incrementally` add the `.sum` removal loop and the executable removal right after the command stamp removal ([line 277](src/backend/cc.cpp#L277)), the `.sum` write loop right after the command stamp write ([line 289](src/backend/cc.cpp#L289)), and the new `return`, all as in _Internal Structure_.
   Check: `grep -n 'last_write_time\|needs_link' src/backend/cc.cpp` prints nothing.

4. **`src/backend/cc.h`**, doc comment of `compile_incrementally` ([lines 43–52](src/backend/cc.h#L43-L52)): replace the first two paragraphs with:
   ```
    * Compile each of `c_files` into `obj_dir/<stem>.o` when it is out of date, at most `jobs` at once (0: one per core),
    * then link `exe` if an object was compiled or `exe` is missing.
    *
    * An object is out of date when it, its `.d` file from the compiler's `-MD` or its `.sum` file is missing, when a file
    * the `.d` lists cannot be read or the paths and contents of those files no longer match the digest in `.sum`, or
    * when the commands differ from those stored in `obj_dir/command`. `exe` is removed before anything is compiled, and
    * each `.sum` is written once every compile has succeeded.
   ```
   Keep the `@returns` paragraph.

5. **`src/support/source.cpp`** ([line 72](src/support/source.cpp#L72)): the comment becomes `// An unchanged file is left alone, so it keeps its timestamp and the tools that compare times see no edit.`

6. **`make`** in the worktree: the clang-tidy gate must pass. Then `git diff --shortstat main -- src` must stay within the budget.

7. **`tests/project/test_incremental.sh`**: rewrite the time checks as in _Test changes_ below, and add the two new cases. Run the test once.

8. **`docs/build.md`**, section "Incremental builds" ([lines 116–124](docs/build.md#L116-L124)): apply the text in _Documentation Impact_.

9. **`NOTES.md`**, "Lessons and fixes worth remembering": add the bullet in _Documentation Impact_.

10. **Verification** as listed below, including the 300-run loop.

### Test changes

Line numbers refer to `tests/project/test_incremental.sh` on `main`, before any of these edits. Replace lines 3–8 (the `rebuilt` helper) with:

```bash
# stamps DIR: print each file under DIR with its modification time, sorted; a file that was written shows a new time.
stamps() {
    find "$1" -type f -printf '%P %T@\n' 2>/dev/null | sort
}

# rebuilt CMD...: run CMD, which must succeed, and print the debug objects it compiled, sorted, one per line.
rebuilt() {
    local before
    before=$(stamps build/debug/obj)
    "$@" >/dev/null
    comm -13 <(echo "$before") <(stamps build/debug/obj) | sed -n 's/\.o .*/.o/p'
}
```

Line 13's expected listing becomes `printf 'command\nmain.d\nmain.o\nmain.sum\nnet__greet.d\nnet__greet.o\nnet__greet.sum'`.

Lines 15–17 become:

```bash
before=$(stamps build/debug)
test -z "$(rebuilt "$COVE" build)"
test "$(stamps build/debug)" = "$before"

# Only content counts: an input touched without a change compiles nothing.
touch build/debug/c/main.c
test -z "$(rebuilt "$COVE" build)"
```

Lines 19–21 become (the edit and its checks are unchanged, the `touch` line and comment are new):

```bash
# Times do not count either: an object and an executable dated in the future, as after the clock steps back, are rebuilt.
touch -d '+1 hour' build/debug/obj/net__greet.o build/debug/app
sed -i 's/from greet/from edited/' source/net/greet.cove
test "$(rebuilt "$COVE" build)" = net__greet.o
prints "hello from edited" "$COVE" run
```

Lines 36–39 become:

```bash
before=$(stamps build/debug/obj)
"$COVE" build --release
test -f build/release/obj/main.o
test "$(stamps build/debug/obj)" = "$before"
```

No other line changes. `marker` no longer appears in the file.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/support/source.cpp` |
| Modify | `tests/project/test_incremental.sh` |
| Modify | `docs/build.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All are automated in `tests/project/test_incremental.sh` (T) unless marked manual (M).

1. T First build compiles both objects and leaves `command`, `main.d`, `main.o`, `main.sum`, `net__greet.d`, `net__greet.o`, `net__greet.sum` in `build/debug/obj`.
2. T A second build compiles nothing and writes no file anywhere under `build/debug`.
3. T `touch build/debug/c/main.c` (no content change), then build: nothing compiled.
4. T `net__greet.o` and `app` dated an hour in the future, then `greet.cove` edited: the build compiles `net__greet.o` only, relinks, and `cove run` prints the new text. With today's code this compiles nothing and runs the old program.
5. T Changed compile flags, changed `libs`: both objects compiled (unchanged rule, via `obj/command`).
6. T `rm build/debug/app`: nothing compiled, `app` linked again.
7. T `rm build/debug/obj/main.d`: only `main.o` compiled.
8. T A release build writes nothing under `build/debug/obj`.
9. T A `#error` in `greet.cove`: the build fails, no `app` exists afterwards, no `.log` is left; after removing the line the build succeeds.
10. T A failed build with new flags (`-DBREAK`), then a build with the old flags: both objects compiled.
11. T `-MP`: a second build with the same flags compiles nothing.
12. M Interrupt a build (Ctrl-C) while it compiles after an edit; the next build compiles the interrupted modules again and links.
13. M A build whose compile fails after an earlier successful one leaves no executable (`ls build/debug/app` fails), and the next successful build links it.

---

## Verification

- `make` passes (clang-tidy is an error gate) and `make test` passes.
- `grep -n 'last_write_time\|needs_link' src/backend/cc.cpp` prints nothing; `grep -n marker tests/project/test_incremental.sh` prints nothing.
- Budget: `git diff --shortstat main -- src` shows at most 80 insertions and at most 40 more insertions than deletions.
- Regression proof before the fix: step 7's test, run against the old `src/` (`git stash` the `src/` changes, `make`, run the single test), fails at the new future-dated case; with the fix it passes.
- Reliability: run the single test 300 times in a row in fresh fixture copies, with `build/debug_checked/cove`, and require 0 failures. At about 1.3 s per run this covers about 12 clock steps on this machine; before the fix, 180 runs gave 7 failures, each within 0.1 s after a step. A script for this, saved in the scratchpad (not committed):
  ```bash
  W=<worktree>; S=<scratch dir>; fail=0
  for i in $(seq 300); do
      rm -rf "$S/proj"; cp -r "$W/tests/project/fixture" "$S/proj"
      (cd "$S/proj" && COVE="$W/build/debug_checked/cove" bash -e "$W/tests/project/test_incremental.sh") >/dev/null 2>&1 || fail=$((fail + 1))
  done
  echo "failed $fail of 300"
  ```
  Run it with `COVE_PATH` and `COVE_HOME` unset, as `tests/run.sh` does.
- Manual cases 12 and 13 of _Expected Behaviour_ on the fixture.

---

## Documentation Impact

`docs/build.md`, "Incremental builds": the bullet list and the two paragraphs after it become:

> Every project build runs the whole Cove frontend, but compiles only the objects that are out of date, up to `-j N` at once. An object is compiled again when:
>
> - it, its dependency file `obj/<module>.d`, which the C compiler writes with `-MD`, or its record `obj/<module>.sum` is missing;
> - a file the dependency file lists, such as the module's C file, a generated header or a C header it includes, is missing or its content changed: the record holds a digest of the paths and contents of those files, taken when the object was compiled. Modification times are not compared, so touching a file without changing it compiles nothing, and a clock that steps back cannot hide an edit;
> - the compile or link command changed: `obj/command` holds both, and when they differ from the current ones every object is compiled again.
>
> Until every compile of a build succeeds, `obj/command` (after a change of commands) and the records of the objects being compiled are removed, so a build that fails or is interrupted is followed by compiling those objects again.
>
> Generated C files are rewritten only when their content changes, so editing a function body recompiles only its module, while changing a type in `cove_types.h`, which every C file includes, recompiles them all. The executable is removed before anything is compiled and linked again when an object was compiled or it is missing, so a build that fails while compiling leaves no executable. The compiler output of each object is printed when its compile finishes, so the messages of parallel compiles do not interleave. After a failed compile no new compile starts and nothing is linked.
>
> Limits: paths with spaces in a dependency file are not supported; a C header edited while a module that includes it is compiling may be missed; objects of deleted modules stay in `obj/` but are not linked. `cove clean` forces a full build.

`NOTES.md`, "Lessons and fixes worth remembering", new bullet:

> - **Modification times are not monotonic under WSL2.** Hyper-V time sync steps the wall clock back by about 0.65 s roughly every 32 s, so a file written just after a step looks older than one written just before. The timestamp rule of incremental builds missed edits that way, and `test_incremental.sh` failed about once in 25 runs. Objects are now kept or compiled by a digest of their inputs' contents (`obj/<module>.sum`), and the test compares times only for equality.

`CLAUDE.md` needs no change: architecture item 5 says only "compiled in parallel and only when out of date".

---

## Potential Challenges

- Reading every listed header on each build costs about 0.7 ms per module that includes `std::libc`.[^cost] If a large project shows it, a per-build cache of digests by path is the fix, not a return to timestamps.
- `std::hash` may differ between standard libraries, so a `cove` built against another library sees every `.sum` as different once and recompiles everything; that is harmless.
- `comm` needs both inputs sorted the same way: `stamps` sorts with `sort` in the same locale `comm` runs in, so this holds.
- `touch -d '+1 hour'` is GNU `touch` syntax; the project tests already rely on GNU `find -printf`.

---

## Critical Files

- [src/backend/cc.cpp](src/backend/cc.cpp): `object_is_stale`, `needs_link`, `stale_compiles`, `compile_incrementally`, and the `command` stamp handling that the `.sum` lifecycle copies.
- [src/backend/cc.h](src/backend/cc.h): the `compile_incrementally` contract.
- [src/support/source.cpp](src/support/source.cpp): `load_source`, `write_file`.
- [tests/project/test_incremental.sh](tests/project/test_incremental.sh) and [tests/project/lib.sh](tests/project/lib.sh).
- [plans/implemented/incremental-builds.md](plans/implemented/incremental-builds.md): the original rules, and why the stamp is removed before compiling (its _Implementation Notes_).

---

## Non-Goals

- Detecting an edit to a header made while a module that includes it is compiling. The digest is taken after the compile; make and ninja have the same window. Documented as a limit.
- A per-build cache of header digests shared between modules. Not needed at today's sizes (see _Potential Challenges_).
- Folding the compile command into each `.sum` and dropping `obj/command`. The stamp works and is not part of the bug.
- Keeping the previous executable after a failed build. It would need the timestamp check back or another record.
- Removing objects or records of deleted modules; `cove clean` still does that.

---

## Addendum: Reproduction

Machine: WSL2, Linux 5.15.167.4, `CONFIG_HZ=100` (file times advance in 10 ms ticks), the repo and `/tmp` both on ext4 (`/dev/sdc`), Hyper-V time sync active (`/dev/ptp_hyperv`; `dmesg` shows journald's "Time jumped backwards" repeatedly).

1. A probe that reads `CLOCK_REALTIME` in a tight loop and reports every decrease found steps back of 637 to 736 ms, one every 31.5 s: two in a first 60 s run, eight in a second 260 s run (07:07:42.37, 07:08:13.95, 07:08:45.53, 07:09:17.02, 07:09:48.59, 07:10:20.11, 07:10:51.66, 07:11:23.21).
2. During the second probe run, `test_incremental.sh` ran 180 times in fresh fixture copies with `build/debug_checked/cove` (about 1.3 s per run). Seven runs failed, at lines 67, 20, 20, 20, 24, 23 and 30. Each failed run ended 0.03 to 0.10 s after a step (07:08:14.05, 07:08:45.59, 07:09:48.65, 07:10:20.14, 07:10:51.70, 07:11:23.26, and 07:11:54.98, the step after the probe stopped). No run failed away from a step, and 7 of the 9 steps in that window caused a failure.
3. The failures map onto the rule as follows.
   - Lines 23, 24, 30 and 67 are test-side failures. At 23 and 24 every object is compiled (the commands changed), but an object written after the step looks older than `marker`, so `find -newer marker` misses it. At 30 and 67 the objects were compiled before the step and `touch marker` ran after it, so `find` lists objects that were not compiled.
   - Line 20 can be either side: `c/net__greet.c` written after the step looks older than `net__greet.o` compiled about 0.2 s earlier, so `object_is_stale` keeps the object; or the object is compiled but looks older than the marker.
   - Line 43 (reported, not seen in this loop) is a tool-side failure: `net__greet.o` was last compiled at line 27, a few hundred milliseconds before; after a step, the rewritten `net__greet.c` with `#error` looks older, so nothing is compiled and the build succeeds.
4. Deterministic tool-side reproduction without waiting for a step, run on `main`: in a fixture copy, `cove build`, then `touch -d '+1 hour' build/debug/obj/net__greet.o`, `sed -i 's/from greet/from edited/' source/net/greet.cove`, `cove build`: the build succeeds, `build/debug/c/net__greet.c` contains `edited`, and `cove run` still prints `hello from greet`.[^det]

---

## Notes

[^repro]: Reproduced by running the single test in a loop while logging clock steps; all seven failures in 180 runs landed within 0.1 s after a step. Details in _Addendum: Reproduction_.

[^user-reachable]: A user hits it when an edit lands within about 0.65 s after the previous build's compile and a step falls between them: a script that edits and rebuilds, a `git checkout` or `git stash` right after a build, an editor that formats on save and a watcher that rebuilds. The result is a silent stale executable. The same rule also misses edits on filesystems with one-second times (the limit `docs/build.md` lists today), and any edit after a manual or NTP clock correction. A test-only workaround such as sleeping would leave all of these.

[^digest]: Hashing contents is what makes the rule independent of the clock and of timestamp granularity. The path is part of the digest so that an include resolving to a different file with the same content still counts as a change. The length after the path keeps file boundaries unambiguous. `std::hash<std::string>` gives 64 bits on this platform, so an accidental match between two different input sets is not a practical concern, and it needs no hash code in the repo. Two alternatives were rejected: treating "same time" as out of date (`>=`) only fixes equal ticks, not a 0.65 s step back; recording each input's modification time and comparing for equality would survive steps but keeps the one-second-filesystem limit, for the same amount of code.

[^reversal]: `plans/implemented/incremental-builds.md` (`[^timestamps]`) records that a content-hash implementation of ~1,100 lines was discarded and the user chose timestamps. That choice was about size. This design hashes the inputs the compiler already lists in its `.d` file, so it adds about 30 lines net and no new data structures. The user should confirm the reversal; see the report.

[^sum-lifecycle]: Removing the record first matters. Without it: object A compiles from new content in a build where another compile fails, so A's old record survives; the user then reverts the edit, the old record matches again, and A's object, built from the reverted-away content, is kept. The `command` stamp had the same bug, found in the incremental-builds audit, and the same fix.

[^link]: `needs_link` compared the executable's time with the objects' times and fails after a step the same way. Linking whenever something was compiled fixes that. Removing the executable before compiling covers the cases the timestamp check used to cover: a build interrupted after its compiles but before the link, and a failed link by a linker that keeps the old output (lld writes to a temporary file). In both cases the next build finds no executable and links. The `compiles.empty() &&` in the return also covers a removal that failed.

[^equality]: A file's time is the coarse clock at the moment of the write; a recompile happens at least one full cove run (tens of milliseconds, several 10 ms ticks) after the previous one, and after a step its time would have to equal the old one to the nanosecond. GNU `find`'s `%T@` prints the time with its fractional part.

[^cost]: Measured on a project of eight modules that each import `std::libc`: each `.d` lists about 69 files of about 400 KB, 3.3 MB in all. Reading and hashing them, as `input_digest` does, took 5.5 ms in a standalone `-O2` program, about 0.7 ms per module. A no-op `cove build` of that project takes 82 ms with `build/debug_checked/cove`. Every build already runs the whole frontend, which reads each module's C headers through libclang, so the digest adds a small fraction of that.

[^det]: Dating the object in the future has the same effect as a backward clock step after it was written: every input written afterwards looks older. The new test case 4 in _Expected Behaviour_ uses this.

## Implementation Notes

- **Decision made by the user: the content digest.** The user chose the digest, reversing the timestamp decision recorded in `plans/implemented/incremental-builds.md` (`[^timestamps]`), and accepted its side effects: a build that fails while compiling leaves no executable, `touch` alone no longer compiles anything, and the first build after upgrading cove compiles every object again, because no `.sum` exists yet.
- **`CompileJob` comments.** The plan's one-line comment for `base` is 134 characters wide, past the 120 columns `cc.cpp` keeps, so it is a block comment, which also names `<base>.log` since the `log` field is gone (see the last note). The struct's summary is "its command and its object".
- **Size.** `git diff --shortstat main -- src`: 59 insertions, 27 deletions (net +32), of which 35 added lines are code; within the budget of 80, +40 and 45.
- **Regression proof.** Run against the old `src/`, the rewritten test stops first at the listing of `build/debug/obj` (no `.sum` files). With that line removed it stops at the `touch build/debug/c/main.c` case, which the old rule answers by compiling `main.o`; with the touch case removed as well it stops at the future-dated case, where the old rule compiles nothing. With the fix it passes.
- **Two test changes beyond _Test changes_**, from the audit: the plan kept `rm build/debug/app` before the `#error` build, so `test ! -e build/debug/app` after it proved nothing about the removal of the executable; that line is gone, which automates case 13. A new case edits `greet.cove`, fails the build with `#error` in `main.cove` (`-j 2`, so `net__greet.o` is still compiled), reverts both and checks that `cove run` prints the old text, which pins the removal of `.sum` before compiling (`[^sum-lifecycle]`). Each case fails with its removal deleted from `cc.cpp`.
- **Reliability.** The plan's loop of 300 runs of `test_incremental.sh` with `build/debug_checked/cove` gave 0 failures in 612 s, about 19 clock steps on this machine.
- **Manual cases 12 and 13** were run on a copy of the fixture. Case 13: after a successful build, `#error broken` in `greet.cove` made the build fail, `build/debug/app` was gone and `net__greet.sum` was missing; removing the line, the next build linked `app`. Case 12: with a `--cc` wrapper that sleeps 2 s before calling `cc`, a build after an edit was stopped with `timeout -s INT 1`; it left no `net__greet.sum` and no `app`, and the next build compiled only `net__greet.o`, linked, and `cove run` printed the edit. That interrupt also leaves `obj/net__greet.log` behind, as it did before this change.
- **Advisories fixed after the audit**, at the coordinator's request. `CompileJob::log` was always `base + ".log"`, so the field is gone and `run_parallel` derives the log from `base`. `object_is_stale` checks the record and the object before reading the headers, and an empty record replaces the plan's `digest.empty()` test: it is what a compile whose listed file vanished writes, and a later empty digest can only match it. The test also checks that the `touch` case writes nothing, the executable included, and that a file the `.d` lists going missing compiles the object again. `docs/build.md` lists `.sum` and `command` in the `obj/` layout and gives the content digest as the reason an edit recompiles only its module.
