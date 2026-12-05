---
depends-on: [str-empty-null]
---

# std's tests under UndefinedBehaviorSanitizer in make test — Implementation Plan

## Overview

`make test` gets one more run of std's behaviour tests: `cove test` in a copy of `tests/std` whose generated C is compiled and linked with `-fsanitize=undefined`. Any undefined behaviour that UndefinedBehaviorSanitizer (UBSan, clang's run-time checker for undefined behaviour in C) finds while std's tests run then fails that test, so it fails `make test`, with the test's name and the `.cove` line of the report. The user decided this on 2026-12-05, after plan `str-empty-null` found `memcmp`, `memchr` and `memcpy` calls with a null `Str` data pointer that only UBSan shows.

The run is a fourth entry of the std loop in [tests/run.sh:151-172](tests/run.sh#L151), named `std-ubsan debug`, judged by the same rules as the debug run. `tests/run.sh` also unsets the developer's `UBSAN_OPTIONS`, so that no option of theirs can turn a report into a pass. The Docker runtime stage already installs clang 20's sanitizer runtime for users' `-fsanitize` builds, and the test stage, built `FROM runtime`, inherits it, so the image needs no change. `CLAUDE.md`, the README's build requirements, the header comment of `tests/run.sh` and [.agents/ssot/tests.md](.agents/ssot/tests.md) record it. No compiler or `lib/std` code changes. This plan goes after `str-empty-null`: that plan's new zero-`Str` tests reach undefined behaviour until its fix is in, and once both are merged this run keeps them guarded. Today's tests give no report (Addendum).

**Budget (hard):** 10 added lines of code in `tests/run.sh` (diff lines starting with `+` that are neither blank nor only a comment). The estimate is 7 (the second `cp`, the `printf` and the `read` line are new; the `unset` line, the `for` line, the `name` line and the `if` line holding the `cd` replace old ones). With comments, about 16 added lines. Documents are outside the budget. The run adds about 11 s to `make test`, under 1%.[^cost]

---

## Architecture Decisions

### 1. A fourth entry of the existing std loop, in a copy of its own

The std loop at [tests/run.sh:156](tests/run.sh#L156) already judges each run by its last line, by the count of the debug run and by whether it may skip. The UBSan run becomes a fourth entry of that loop, so the judging stays in one place.[^one-judge] Each entry now names the copy it runs in, then its options: `"std"`, `"std --release"`, `"std --release --cflag -UNDEBUG"` and `"std-ubsan"`. The loop splits an entry with `read -r dir options`, and the run's name becomes `"$dir ${options:-debug}"`, so the existing names stay `std debug`, `std --release` and `std --release --cflag -UNDEBUG`, and the new one is `std-ubsan debug`.

The copy `$TMP/std-ubsan` is made beside `$TMP/std`, and `tests/run.sh` appends a `[build]` table to its `cove.project` with `printf`. The precedents for writing a test project's `cove.project` with `printf` are [tests/run.sh:238](tests/run.sh#L238) and [tests/project/test_cove_test.sh:584](tests/project/test_cove_test.sh#L584), the runner's own UBSan test.

The flags go into `cove.project`, not `--cflag`, because in a project a `--cflag` reaches only the compile commands, and UBSan's runtime must also be linked.[^link-flags]

### 2. Flags: `-fsanitize=undefined` in `cflags` and `ldflags`, nothing else

The appended table is exactly:

```toml
[build]
cflags = ["-fsanitize=undefined"]
ldflags = ["-fsanitize=undefined"]
```

`-fsanitize=undefined` is clang's group of checks for behaviour that C23 leaves undefined: among them `alignment`, `nonnull-attribute`, `pointer-overflow`, `null`, `bounds`, `shift`, `signed-integer-overflow`, `integer-divide-by-zero`, `float-cast-overflow`, `bool`, `enum`, `builtin` and `function`. No check outside the group is added, and none inside it is removed.[^checks] No `-fno-sanitize-recover`: `cove test` already runs every test with `UBSAN_OPTIONS` starting with `halt_on_error=1`, so UBSan's first report ends the test with exit status 1, which fails it ([docs/build.md:721-725](docs/build.md#L721)).[^halt]

### 3. The developer's `UBSAN_OPTIONS` are unset

[tests/run.sh:27-28](tests/run.sh#L27) unsets the developer's settings that must not change the results. `UBSAN_OPTIONS` joins that line: `unset COVE_PATH COVE_HOME PKG_CONFIG UBSAN_OPTIONS`. Without it, an exported `halt_on_error=0` (which the runner lets win, as documented) or a `suppressions=` file would let a test with a report pass.[^unset]

### 4. Debug only

The run uses the debug profile, as the first std run does: `-O0`, asserts on. There is no release or `-UNDEBUG` variant under UBSan.[^debug-only]

### 5. Counted as the debug run

`std-ubsan debug` must run as many tests as `std debug` (`ran == std_tests`) and skip none, as the debug run must. The loop's existing condition does this unchanged, since the entry has no `--release` and so `release=0`.

| Entry | Name | Must skip | Tests run |
| --- | --- | --- | --- |
| `std` | `std debug` | none | sets `std_tests` |
| `std --release` | `std --release` | some | `std_tests` |
| `std --release --cflag -UNDEBUG` | `std --release --cflag -UNDEBUG` | none | `std_tests` |
| `std-ubsan` | `std-ubsan debug` | none | `std_tests` |

### 6. Required, with no SKIP; the Docker test stage inherits the runtime

The run needs clang 20's sanitizer runtime (Debian and Ubuntu package `libclang-rt-20-dev`). Where it is missing, the link fails, and `make test` prints `FAIL std-ubsan debug` with clang's error naming `libclang_rt.ubsan_standalone`. `tests/run.sh` does not test for the runtime or print a `SKIP` line.[^required]

The Docker runtime stage installs `libclang-rt-20-dev` for users' `-fsanitize` builds ([Dockerfile:41-44](Dockerfile#L41)), and the test stage, which runs `tests/run.sh`, is built `FROM runtime` ([Dockerfile:52](Dockerfile#L52)), so it inherits the runtime. The `Dockerfile` does not change.

### 7. `tests/simdutf` gets no UBSan run

The two simdutf runs stay as they are.[^simdutf]

### 8. No `cove test --sanitize`

Project flags are the interface, as `docs/build.md` already documents for a project's tests. A `--sanitize` option is a non-goal.[^no-option]

---

## Implementation

The std block of `tests/run.sh` after the change (lines 151-172 today); `…` is the loop body's unchanged lines:

```sh
# Copies, so cove test writes its build directory and its tests their files outside the tree. -UNDEBUG: optimized code
# with the asserts that release leaves out. std-ubsan compiles and links every module, std's included, with
# UndefinedBehaviorSanitizer, so that its first report fails the test (docs/build.md, Testing); the flags go in
# cove.project, as a project's --cflag does not reach the link.
cp -r tests/std "$TMP/std"
cp -r tests/std "$TMP/std-ubsan"
printf '\n[build]\ncflags = ["-fsanitize=undefined"]\nldflags = ["-fsanitize=undefined"]\n' >>"$TMP/std-ubsan/cove.project"
std_tests=""    # how many tests the debug run, the first, ran; each later run must run as many

for run in "std" "std --release" "std --release --cflag -UNDEBUG" "std-ubsan"; do
    read -r dir options <<<"$run"    # the copy to test in, then zero or more options
    name="$dir ${options:-debug}"
    …
    if (cd "$TMP/$dir" && "$COVE" test $options -Werror "${STRICT_C[@]}") </dev/null >"$TMP/stderr" 2>&1 &&
    …
done
```

What a failure prints, with a std test whose `int` addition overflows (the inner lines are `cove test`'s log, which `report_failure` indents):

```text
FAIL std-ubsan debug
    ok   arena_only::… (3 ms)
    …
    FAIL types_test::overflows (2 ms): exit status 1 before the test returned
    <path>/types_test.cove:12:28: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'
    …
    170 passed, 1 failed, 0 skipped
```

---

## Ordered Implementation Steps

1. **`tests/run.sh`, line 27-28.** Change the comment to "The developer's own module search path, pkg-config program and UBSan options must not change the results." and the command to `unset COVE_PATH COVE_HOME PKG_CONFIG UBSAN_OPTIONS`. Check: `grep -n '^unset .*UBSAN_OPTIONS' tests/run.sh` prints line 28.

2. **`tests/run.sh`, the std block (lines 151-172).** Make it as `## Implementation` shows: the four-line comment, the second `cp`, the `printf`, the `for` over the four entries, the `read` line, the new `name` line, and `"$TMP/$dir"` in the `cd`. Keep the `release` lines, the comment above them, the regular expression, the counting and the `report_failure` call as they are. Check: `bash -n tests/run.sh`; `grep -c 'std-ubsan' tests/run.sh` prints at least 3.

3. **`tests/run.sh`, header comment (lines 12-13).** Replace the `tests/std/` entry with:

    ```text
    #   tests/std/    std's behaviour tests; `cove test` must pass in debug, in release and in release with asserts, each
    #                 running every test, and only release, which has no asserts, skipping some; and in debug once more
    #                 in a copy built with UndefinedBehaviorSanitizer (std-ubsan), which needs clang's sanitizer runtime
    ```

4. **`CLAUDE.md`.**
    - Line 17, the `make test` item: after "of which only `--release`, which has no asserts, skips some and passes the rest;" insert "and once more in debug, in a copy whose `cove.project` adds `-fsanitize=undefined` to `[build]`'s `cflags` and `ldflags`, running as many tests and skipping none, so that undefined behaviour UBSan finds in `lib/std` fails it as `FAIL std-ubsan debug`, which needs clang 20's sanitizer runtime (`libclang-rt-20-dev`) and runs with the developer's `UBSAN_OPTIONS` unset;".
    - Line 21, the `Dockerfile` item: after "`python3` also serving the converter's test, the table check of `std::fmt`, cove-mcp's test and `test_vscode.sh`" add "and the sanitizer runtimes serving the UBSan run of `tests/std`".

    Check: `grep -c 'std-ubsan' CLAUDE.md` prints 1.

5. **`README.md`, line 116.** After the first sentence ("Building needs … clang 20 (`clang-20`).") add: "`make test` also needs clang 20's sanitizer runtime (`libclang-rt-20-dev`), as it runs std's tests under UndefinedBehaviorSanitizer."

6. **`.agents/ssot/tests.md`.**
    - Line 3, the summary: append "; `make test` runs std's tests under UBSan too".
    - Decisions, a new last paragraph before `## Plan choices`: "UBSan run of std's tests (user decision, 2026-12-05, after plan `str-empty-null` found null `Str` data reaching `memcmp`, `memchr` and `memcpy`, which only UBSan shows): `make test` also runs `tests/std` through `cove test` with the generated C built under UndefinedBehaviorSanitizer, so that undefined behaviour in `lib/std` fails the suite."
    - Plan choices, a new last paragraph: "From plan `std-ubsan-tests` (2026-12-05): the run is the fourth entry of `tests/run.sh`'s std loop, `std-ubsan debug`, in a copy of `tests/std` whose `cove.project` gets `[build]` `cflags` and `ldflags` of `-fsanitize=undefined` and nothing else (`float-divide-by-zero`, `unsigned-integer-overflow`, `implicit-conversion`, `local-bounds` and the nullability checks stay off), relying on the runner's `halt_on_error=1` rather than `-fno-sanitize-recover`; debug only; judged as the debug run, as many tests and none skipped; `tests/run.sh` unsets `UBSAN_OPTIONS`; required, with no `SKIP` line, so `make test` needs clang 20's sanitizer runtime (`libclang-rt-20-dev`), which the Docker runtime stage installs for users' `-fsanitize` builds and the test stage inherits; no such run of `tests/simdutf`; no `cove test --sanitize`, as project flags do it."
    - Known gaps, a new last bullet: "- The UBSan run of std's tests: clang 20's UBSan does not report null + 0 pointer arithmetic in C, so such a case shows only on reading; simdutf, the C library and other C code std calls are not built with the sanitizer, so nothing inside them is checked, only the `nonnull` declarations at the call (glibc's `memcmp`, `memchr`, `memcpy` and the like); a std path that no test in `tests/std` runs is not checked."

7. **`.agents/ssot/README.md`, line 62.** Append to the Tests line: "; `make test` runs std's tests under UBSan too".

8. **Verification.** Run everything in `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tests/run.sh` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

| Situation | `make test` prints |
| --- | --- |
| `tests/std` as `str-empty-null` leaves it, with no undefined behaviour | no line for `std-ubsan debug`; the last line counts one more pass than before the change |
| a std test whose `int` addition overflows (`test::opaque<int>(INT_MAX) + 1`) | `FAIL std-ubsan debug`, then the log with `FAIL <module>::<test> (… ms): exit status 1 before the test returned` and a `runtime error: signed integer overflow` line naming the `.cove` file and line |
| one of `str-empty-null`'s length tests removed again, so `Str::equals` passes null to `memcmp` | `FAIL std-ubsan debug`, with `FAIL string_test::<the zero-Str test> …` and `runtime error: null pointer passed as argument 1, which is declared to never be null` at `string.cove`'s `memcmp` line |
| either case above, with `UBSAN_OPTIONS=halt_on_error=0` exported in the developer's shell | the same failure: `tests/run.sh` unsets the variable |
| no clang 20 sanitizer runtime installed | `FAIL std-ubsan debug`, with the linker's error naming `libclang_rt.ubsan_standalone` |
| a test that `std debug` ran is skipped or missing in `std-ubsan debug` | `FAIL std-ubsan debug`, by the count and skip rule |
| `std debug` itself failing | `FAIL std debug` as today; `std-ubsan debug` is judged on its own |

All of these come from `tests/run.sh` itself. Only the first is part of `make test` after the change; the others are manual checks (Verification) and are not added as tests: the runner's UBSan handling is already tested by [tests/project/test_cove_test.sh:580-598](tests/project/test_cove_test.sh#L580).

---

## Verification

- `bash -n tests/run.sh`.
- **The run on its own, before the full suite.** Before it, run `pgrep -af "make|cove |clang|run.sh"` and read `MemAvailable` in `/proc/meminfo`; wait while anything heavy runs. Then in a scratch directory:
    - copy `tests/std` to `std-ubsan`, append the same text as the `printf` in `tests/run.sh`, and run `cove test -Werror` with the strict flags of `STRICT_C` there, with `XDG_CACHE_HOME` pointing into the scratch directory. It passes, with as many tests as `cove test` in a plain copy and `0 skipped`.
    - add `source/ub_test.cove` to that copy with `import std::test; import c "limits.h"; [[test]] void overflows() { int x = test::opaque<int>(INT_MAX); test::equal<int>(x + 1, 0); }` (one declaration per line) and run the same command again: it ends `… 1 failed, 0 skipped`, with `FAIL ub_test::overflows (… ms): exit status 1 before the test returned` and a `runtime error: signed integer overflow` line. Remove the scratch directory afterwards. This checks the flags; the unset is checked by the `grep` of step 1.
- `make test`, only through the memory-guarded wrapper of the user's memory notes, one heavy run at a time: every run passes, `std-ubsan debug` included, and the last line has one pass more than the same suite before this plan (the std loop counts one pass per run, not per test).
- Size: `git diff <start point> -- tests/run.sh | grep '^+[^+]' | grep -vE '^\+\s*($|#)' | wc -l` prints at most 10. The start point is the commit this plan's branch starts from.
- The Docker test stage, when Docker is available: `docker build --target test .` passes; its log has no `FAIL std-ubsan debug`. Without Docker, check by reading that `libclang-rt-20-dev` is on the runtime stage's install line and that the test stage is `FROM runtime`.

---

## Documentation Impact

No user-facing behaviour of `cove` changes. The contributor documents change: `CLAUDE.md`'s `make test` and `Dockerfile` items, the README's build requirements, the header comment of `tests/run.sh`, and `.agents/ssot/tests.md` with its index line. `docs/build.md` needs no change: its Testing section already says how a project's tests run under a sanitizer, and its Container images section already lists the sanitizer runtimes in the published image, which does not change.

---

## Potential Challenges

- `tests/std/cove.project` gaining a `[build]` table later would make the appended table a duplicate, which TOML rejects; the run then fails loudly as `FAIL std-ubsan debug` with the parse error, and the fix is to merge the flags into that table.
- Plan `std-simd-pass-leaves` appends entries to the same loop list; after this plan its entries start with the copy's name, as `"std --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul"`. Rebase onto whichever merges first and keep both.
- The UBSan build compiles std's C again in a fourth build directory; the measuring run took 11 s with no memory trouble, but run `make test` only through the guard all the same.

---

## Critical Files

- [tests/run.sh:151-172](tests/run.sh#L151): the std loop, the precedent this plan extends.
- [tests/run.sh:27-28](tests/run.sh#L27): the `unset` line.
- [tests/project/test_cove_test.sh:580-598](tests/project/test_cove_test.sh#L580): the runner's UBSan test, and its `printf` of a `cove.project` with sanitizer flags.
- [docs/build.md:721-725](docs/build.md#L721) and [docs/build.md:785](docs/build.md#L785): how `cove test` runs a sanitized test, and the compile and link flag order.
- [src/project/test_runner.cpp:41-44](src/project/test_runner.cpp#L41) and [446-448](src/project/test_runner.cpp#L446): `UBSAN_HALT`.
- [Dockerfile:41-58](Dockerfile#L41): the runtime stage's install line and the test stage, built `FROM runtime`.
- [.agents/ssot/tests.md](.agents/ssot/tests.md).
- `plans/str-empty-null.md`: the plan this one follows, and its UBSan footnote.

---

## Non-Goals

- **`cove test --sanitize` or a `--cflag` that reaches a project's link.** Project flags already work and are documented for tests; a new option is CLI, docs and plumbing for no case the project flags miss.[^no-option]
- **A UBSan run of `tests/simdutf`.**[^simdutf]
- **UBSan in release, or with `-UNDEBUG`.**[^debug-only]
- **AddressSanitizer or other sanitizers.** The user's decision names UBSan. AddressSanitizer would add the leak check and out-of-bounds reads in std's SIMD code, and is a separate decision, with its own cost.
- **A test that a UBSan report fails `make test`.** The runner's halting is tested in `test_cove_test.sh`, and the judging in `tests/run.sh` is the loop the other std runs share; Verification checks the new entry by hand.

---

## Addendum: Measuring Run

One run, 2026-12-05, alone on the machine (no `make`, `cove`, `clang` or `run.sh` process; `MemAvailable` 12.4 GB of 16 GB): `cove test -Werror` with `tests/run.sh`'s `STRICT_C` flags, in a scratch copy of `tests/std` at `c8585690` with the `[build]` table of Decision 2 appended, using that stack's debug `cove` (`.worktrees/std-number-parsing/build/debug_checked/cove`, since removed), `XDG_CACHE_HOME` in the scratch directory, `UBSAN_OPTIONS` unset. The stack has since merged into main as `d3e75ee2`, whose tree is identical to `c8585690`, so the result holds for main, and every line number this plan cites is main's.

- Result: `170 passed, 0 failed, 0 skipped`, exit status 0, no `runtime error` line. The tests that exist at `c8585690` reach no undefined behaviour UBSan reports. The null-`Str` reports did not appear because the zero-`Str` tests that reach them are added by `str-empty-null` itself.
- The flags reached both commands: `build/debug-test/obj/command` holds `-fsanitize=undefined` in the compile and the link, and the 36 objects reference UBSan's handlers (`type_mismatch_v1` in 32 of them, `pointer_overflow` 26, `load_invalid_value` 24, `nonnull_arg` 23, `out_of_bounds` 20, `function_type_mismatch` 16, `shift_out_of_bounds` 14, and others), all the recoverable kind, as Decision 2 expects.
- Time: 11.3 s from a cold copy, the build included, on 24 threads with the debug cove.

---

## Notes

[^one-judge]: The loop's condition at tests/run.sh:164-167 checks the exit status, the last line's form, the count against the first run, and whether skips are allowed. A separate block for the UBSan run would repeat those five lines. Making each entry name its copy is the smallest change that lets one entry use a different directory. Plan `std-simd-pass-leaves` reached the same conclusion for its wider runs ("Fold the judging into the existing loop").

[^link-flags]: In a project, the link command's flags are `[build] ldflags`, the profile's `ldflags` and the libraries ([src/main.cpp:549-552](src/main.cpp#L549), docs/build.md:785); `--cflag` is added to the link only for a single file (src/main.cpp:765-766). `-fsanitize=undefined` at the link brings in `libclang_rt.ubsan_standalone`; without it the link fails with undefined `__ubsan_handle_*` symbols. `str-empty-null` found this too.

[^checks]: Left out on purpose: `float-divide-by-zero`, since C23's Annex F, which clang follows, defines division by zero for floats, and `std::fmt` works with infinities; `unsigned-integer-overflow` and `implicit-conversion`, which report behaviour C defines and std's hashes (rapidhash, SipHash, CRC-32) use on purpose; `local-bounds`, which traps with an illegal instruction and no message, so a failure would read `FAIL …: Illegal instruction` with no place; the nullability checks, which need annotations std does not have. Clang's documentation lists these as the checks `-fsanitize=undefined` does not include.

[^halt]: The runner prepends `halt_on_error=1` to `UBSAN_OPTIONS` (src/project/test_runner.cpp:41-44 and 446-448), every process of a test inherits it, and test_cove_test.sh:580-598 tests that a report fails a test with `exit status 1 before the test returned`. A test that expects an abort and meets a report first fails too, with `expected an abort, got exit status 1`, since UBSan exits rather than aborting. `-fno-sanitize-recover=all` would give the same result and was not added, as it duplicates the runner's documented behaviour; with the variable unset (Decision 3), nothing can override it.

[^unset]: The runner puts the user's own `UBSAN_OPTIONS` after `halt_on_error=1`, and a later option wins, so an exported `halt_on_error=0` lets the test go on, and the test passes if its checks pass. A `suppressions=` file would hide a report altogether. `-fno-sanitize-recover=all` would cover the first but not the second; unsetting covers both, in the place where `tests/run.sh` already unsets the developer's other settings. It also clears the developer's options for the debug `cove`'s own UBSan during `make test`, which is consistent with that line's rule that their settings must not change the results.

[^debug-only]: UBSan inserts its checks when clang generates code, before optimization, so an optimized build checks the same operations; what changes between profiles in std is `NDEBUG`, which only removes asserts. The debug run keeps the tests that need asserts (a release run skips them), gives line numbers unaffected by inlining, and costs one build instead of two or three. Target-file and `#ifdef` branches are chosen by architecture and `-march`, not by profile.

[^required]: The user decided that `make test` runs it. A `SKIP` where the runtime is missing would let `make test` pass on such a machine without the check, and telling whether the runtime is there needs a trial build with the same clang `cove` uses, whose path is fixed in `cove` (test_cove_test.sh:587 does that trial and skips its UBSan part silently). Building `cove` with `make` already needs a sanitizer runtime, though for the `clang++` the Makefile uses, which may be another version. On this machine `libclang-rt-20-dev` is installed; `apt-cache show clang-20` lists no dependency on it, so the Docker runtime stage installs it explicitly, and the test stage inherits it.

[^simdutf]: The binding's Cove code is calls into simdutf's C API, which declares no `nonnull` attributes, so UBSan has nothing to check at those calls; after `str-empty-null`, each function's only own work is a length test. simdutf's static library is not built with the sanitizer, so nothing inside it is checked. A run would add a build and the pkg-config gating for no check.

[^no-option]: `docs/build.md:721-725` already documents sanitizers through `[build]` `cflags` and `ldflags` for `cove test`, and `test_cove_test.sh` tests it. An option would need an entry in the option table and help (src/main.cpp:57, 373), its flags added to compile and link in `make_cc_command`, a separate build directory or command record per sanitizer, docs and a test, while `tests/run.sh` needs only the two `printf`ed lines. It is not simpler overall.

[^cost]: In the stack's last `make test` (scratch log `stack-check/test2.log.mem`, 2026-12-05), the debug std run appeared from about 07:58:2x to 07:58:38, `--release` from 07:58:39 to 07:58:51 and `-UNDEBUG` from 07:58:52 to 07:59:05, so about 11 to 15 s each, of a suite that took about 21 minutes with the compiler's build. The UBSan run measured 11.3 s cold (Addendum), so it adds roughly 11 s, under 1% of `make test`. In the Docker test stage, with a release `cove`, it is shorter.

## Implementation Notes

- **Start point and drift.** Implemented on `feature/std-ubsan-tests`, started at a349f6ae (the tip of `feature/constexpr-array-length`), with five branches under it that the plan was not drafted against. The std loop and the `unset` line of `tests/run.sh` were where and as the plan shows; `feature/pkg-versions` changed only the simdutf block after them. `CLAUDE.md`'s `Dockerfile` item had been reworded by `feature/repo-fixes` and already named the sanitizer runtimes, so its addition follows the current wording (the image's sanitizer runtimes serving the UBSan run).
- **No Dockerfile change.** The plan was drafted before `feature/repo-fixes` made the Docker runtime stage install `libclang-rt-20-dev` (with `python3`) for users' `-fsanitize` builds and built the test stage `FROM runtime`, so the runtime the UBSan run links is already in the published image and the test stage. The implement run's orchestrator directed this departure when it started this worker: drop the Dockerfile change, make the plan's text say what is now true of the image, and record it in the start commit or these notes. Following that direction and the precedent of `plans/implemented/constexpr-array-length.md`, whose in-progress commit amended the plan's text, the plan's step 4, its `Dockerfile` row and the `Dockerfile` share of the budget were dropped in the in-progress commit, and its text, the `CLAUDE.md` wording and the ssot plan-choice paragraph now say that the runtime stage installs the runtime and the test stage inherits it, rather than that the published image lacks it. The Non-Goal about the runtime in the published image went with it; `docs/build.md`'s Container images table already lists the sanitizer runtimes.
- **Verification by hand.** With the worktree's debug `cove`, in a scratch copy of `tests/std` with the `[build]` table appended, `UBSAN_OPTIONS` unset and `XDG_CACHE_HOME` in the scratch directory: `182 passed, 0 failed, 0 skipped`, exit status 0, no `runtime error` line, and `build/debug-test/obj/command` holds `-fsanitize=undefined` in both its commands. With `source/ub_test.cove` added (the plan's `overflows` test): `182 passed, 1 failed, 0 skipped`, exit status 1, `FAIL ub_test::overflows (15 ms): exit status 1 before the test returned` and `source/ub_test.cove:6:57: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'`. The whole check took 22 s with two builds.
- **Verification.** With `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` run first, `make` (clang-tidy, ASan, UBSan) and `make test` through the guard pass: 533 passed, 0 failed, 0 skipped, one pass more than the 532 of `feature/constexpr-array-length`'s last run, with no `FAIL std-ubsan debug` line. The worktree has no docs venv, so `make test` did not run its MkDocs check; `mkdocs build --strict` with the main tree's venv passes. Without Docker, the runtime stage's install line holds `libclang-rt-20-dev` and the test stage is `FROM runtime`. Size: against a349f6ae, `tests/run.sh` adds 7 code lines by the formula of `## Verification` (14 lines in all, 8 removed), within the budget of 10.
- **Audit round 1.** The reviewer found the code, its precedent and the documents sound, with one BLOCKING item: the in-progress commit rewrote the plan's text, which worker.md keeps to `## Implementation Notes`, with nothing on the branch showing who agreed. The invariant restored: a change to the approved plan's text is traceable to whoever directed it. The orchestrator's direction is now cited in the Dockerfile note above; the plan's text stays as the in-progress commit amended it, as the direction asked. Its advisories were left: `CLAUDE.md`'s `make test` item, as the plan words it, ties the unset `UBSAN_OPTIONS` to the std-ubsan run, though `tests/run.sh` unsets it for the whole suite; the README names `libclang-rt-20-dev`, while with `make LLVM_CONFIG=llvm-config-NN` the run needs that LLVM's runtime; step 1's check names line 28, and the `unset` is now on line 29, as the header comment grew by a line.
- **Audit rounds 2 and 3.** The follow-up round ruled round 1's finding closed and found nothing new; the final round, a full review again, found nothing BLOCKING, and its advisories repeat round 1's, besides noting that unsetting `UBSAN_OPTIONS` also clears the developer's options for the debug `cove`'s own UBSan during `make test`, as the plan's footnote [^unset] intends.
