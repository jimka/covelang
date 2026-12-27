---
depends-on: [str-indexing]
---

# A Project's `--cflag` Reaches the Link — Implementation Plan

## Overview

`cove run --cflag -fsanitize=address` checks the memory use of a single file. In a project the same command compiles, then fails to link with a page of `undefined reference to __asan_…`. The cause is one difference: a single file's `--cflag`s go to both the compile command and the link command, a project's only to the compile command.

After this change `--cflag` goes to both commands everywhere, so `cove run`, `cove build` and `cove test` work with a sanitizer in a project, with nothing in `cove.project`. The user asked for this on 2026-12-27.

The change is in `make_cc_command` and `file_project` in [src/main.cpp:597-648](src/main.cpp#L597). It replaces the single file's special case, so the code does not grow.

**Budget, net growth at most:** `src/` 2 lines (0 lines of code, the rest comments), `tests/` 65 lines, `docs/` 20 lines, `architecture/` 0 lines, `.agents/ssot/` 2 lines.

---

## Architecture Decisions

### `--cflag` goes to the compile and the link, for files and projects alike

`make_cc_command` appends `opts.cflags` to the link flags itself, after `[build]`'s and the profile's `ldflags`. `file_project` no longer copies them into `project.ldflags`, which is what made the two modes differ.[^history]

| Command | The user's part of the link flags today | After |
|---|---|---|
| single file, `--cflag -fsanitize=address` | `-fsanitize=address` | the same |
| project, `--cflag -fsanitize=address` | nothing | `-fsanitize=address` |
| project, `[build] ldflags = ["-Lother"]`, `--cflag -Lclib` | `-Lother` | `-Lother -Lclib` |
| project, `[build] ldflags = ["-Wl,-z,now"]`, `--cflag -Wl,-z,lazy` | `-Wl,-z,now` | `-Wl,-z,now -Wl,-z,lazy`, so lazy wins |
| project, `[build] cflags = ["-DX"]`, no `--cflag` | nothing | nothing |

The command line comes last, as it does in the compile command, so it wins over `cove.project`. The libraries (`-l…`) still follow all of these.

The precedent is the single-file mode, whose order and place in the command stay as they are. No option is named or treated specially, because clang takes compile options at the link and ignores those that mean nothing there.[^link-flags]

### `cflags` and `ldflags` in `cove.project` keep their meaning

`cflags` in `cove.project` reaches only the compile, `ldflags` only the link. The rule is then: a key goes where its name says, and the command line's one option goes to both. A sanitizer written into `cove.project` still needs both keys, as the documents say.[^toml]

### The incremental build needs no change

`compile_incrementally` already stores both commands in `obj/command`, and compiles every object again when either differs ([src/backend/cc.cpp:730](src/backend/cc.cpp#L730)). Turning the flag on or off therefore never mixes objects.

### Leaks: a sentence in the documents, no code

AddressSanitizer's leak check works here, WSL included. It misses a leak when an old copy of the pointer is still lying in the stack's memory, since it takes any pointer it finds there as a use.[^leaks] `LSAN_OPTIONS=use_stacks=0` stops it from looking at the stack. Cove does not set that option, because a program that calls `exit` while its variables still hold memory would then get false reports.

---

## Ordered Implementation Steps

1. **Test first: create `tests/project/test_sanitizers.sh`** with this text:[^test-tried]

    ```sh
    # Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
    # See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
    # SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

    source "$(dirname "$0")/lib.sh"

    # A --cflag reaches the link, so AddressSanitizer needs nothing in cove.project (docs/build/compiling.md, The compile
    # commands).
    cat >source/past.cove <<'END'
    import std::libc::stdlib;

    /** The int at index `n` of a block of four, so 4 reads past the block's end. */
    int read_at(int n) {
        int *p = stdlib::malloc(4 * sizeof(int));
        p[0] = 1;
        int value = p[n];
        stdlib::free(p);

        return value;
    }
    END
    cat >source/main.cove <<'END'
    import past;

    int main() {
        return past::read_at(4) == 0 ? 0 : 1;
    }
    END
    cat >source/past_test.cove <<'END'
    import std::test;
    import past;

    [[test]]
    void reads_past() {
        test::check(past::read_at(4) == 0);
    }
    END

    # reports CMD...: CMD must fail with AddressSanitizer's report of the read past the block.
    reports() {
        if "$@" >report 2>&1; then
            echo "$* succeeded" >&2
            return 1
        fi

        grep -q 'AddressSanitizer: heap-buffer-overflow' report || { cat report >&2; return 1; }
    }

    asan=(--cflag -fsanitize=address)
    reports "$COVE" run "${asan[@]}"
    reports "$COVE" run --release "${asan[@]}"
    reports "$COVE" test "${asan[@]}"
    "$COVE" build "${asan[@]}"
    reports build/debug/app

    # Without the flag every object is compiled again, so no checked one is left in the program.
    "$COVE" build
    nm build/debug/app >symbols
    lacks -q __asan symbols

    # A single file, as before.
    reports "$COVE" run "${asan[@]}" source/main.cove
    ```

2. **More tests, still before the fix.**
    - [tests/project/test_link.sh](tests/project/test_link.sh), at the end:

        ```sh
        # In a project too, a --cflag reaches the link, after cove.project's own link flags.
        sed -i 's/^ldflags = .*/ldflags = ["-Lother"]/' cove.project
        prints "a is 3" "$COVE" run --cflag -Lclib
        grep -qE -- ' -Lother -Lclib -la -lb -lc -lm$' build/debug/obj/command
        ```

    - [tests/project/test_bind_now.sh](tests/project/test_bind_now.sh), before the comment `# [build]'s ldflags come after the flag as well`:

        ```sh
        # So does a project's.
        "$COVE" build --cflag -Wl,-z,lazy 2>/dev/null
        [ "$(bind_now build/debug/app)" -eq 0 ]
        ```

    Run `make test ONLY='project/test_sanitizers project/test_link project/test_bind_now'`. All three must fail: the first with `undefined reference to '__asan_…'`, the second because `-la` is not found, the third at the new `[ … -eq 0 ]`.

3. **The fix, in [src/main.cpp](src/main.cpp).**
    - `file_project` (line 597) loses its parameter and the line `project.ldflags = opts.cflags;`:

        ```cpp
        /** The settings of a single file, which has no cove.project. */
        cove::Project file_project() {
            cove::Project project;
            project.debug = {};

            return project;
        }
        ```

        Its one caller, line 1852, becomes `cove::Project project = file_project();`.
    - In `make_cc_command`, directly after the line that inserts `profile.ldflags` (line 648), add:

        ```cpp
        cmd.ldflags.insert(cmd.ldflags.end(), opts.cflags.begin(), opts.cflags.end());
        ```

    - In the function's doc comment (line 629), replace `user's link flags: [build]'s and the profile's ldflags, a single file's being its --cflags (file_project).` with `user's link flags: [build]'s ldflags, the profile's, then each --cflag, as -L and -fsanitize=… must reach the link.` and wrap at the file's width.
    - The help text of `--cflag` (line 315): `"extra C compiler flag, for each compile and the link; repeatable"`.

    Check: `grep -n 'project.ldflags = ' src/main.cpp` gives no match. Run the three tests of step 2 again, then `make test ONLY='project/test_settings project/test_lto project/test_debug_info project/test_asserts project/test_scripts project/test_incremental project/test_pkg_config project/test_std_size_zero project/test_cpu_* project/test_inlining project/test_mocks project/test_cove_test'`. All pass.

4. **[tests/run.sh:473-475](tests/run.sh#L473).** The comment says that a project's `--cflag` does not reach the link, which is no longer true. End it with `the flags go in cove.project, as a project that always builds with them has them.` The code stays. The comment on `probe_tsan` (line 434) loses its sentence `A single file's --cflag reaches the link.`

5. **Build reference.**
    - [docs/build/commands.md:29](docs/build/commands.md#L29): `an extra compile flag; repeatable;` becomes `an extra flag for the C compiler, given to each compile and to the link; repeatable;`.
    - [docs/build/compiling.md:133](docs/build/compiling.md#L133): in the list of `<ldflags>`, after ``then the profile's `ldflags`,`` add ``then each `--cflag`,``.
    - Directly after that paragraph, add:

        ```markdown
        So `--cflag` goes to both commands, and the keys of `cove.project` go where their names say: `cflags` to the compile, `ldflags` to the link. clang ignores a compile option that means nothing to the link. In the other direction it warns: with `--cflag -L<dir>` or `--cflag -Wl,…`, each compile says that the flag is unused, which `--cflag -Werror` makes an error. Put such a flag in `ldflags`.
        ```

    - [docs/build/compiling.md:137](docs/build/compiling.md#L137), the single file: replace ``then the `--cflag`s, so that `--cflag -L<dir>` or `--cflag -fsanitize=address` reaches the link, then`` with ``then the `--cflag`s, then``.
    - [docs/build/compiling.md:139](docs/build/compiling.md#L139): ``or `--cflag -Wl,-z,lazy` for a single file, comes later and restores lazy binding; clang then warns at each compile that a single file's `-Wl,-z,lazy` is unused there.`` becomes ``or `--cflag -Wl,-z,lazy`, comes later and restores lazy binding; with `--cflag`, clang warns at each compile that it is unused there.``
    - [docs/build/compiling.md:97](docs/build/compiling.md#L97), another architecture: after the `toml` block, before `Then`, add the paragraph ``For one run, `--cflag --target=aarch64-linux-gnu` does the same.``

6. **Sanitizers in the other pages.** Each keeps its `cove.project` form and gains the option.
    - [docs/build/testing.md:83](docs/build/testing.md#L83): the first sentence becomes ``A sanitizer needs one option, `cove test --cflag -fsanitize=undefined`, or an entry in both `cflags` and `ldflags` of `cove.project`.`` Rewrap the item.
    - [docs/std/thread.md:166](docs/std/thread.md#L166): ``Build with it in both `cflags` and `ldflags`:`` becomes ``Build with `--cflag -fsanitize=thread`, or put it in both `cflags` and `ldflags` to use it in every build:``.
    - [docs/profiling.md:64-72](docs/profiling.md#L64): replace the item's second sentence with ``To check a program with them instead, with reports that name `.cove` lines, run `cove run --cflag -fsanitize=address,undefined`. To use them in every debug build, put them in `cove.project`:``. After the item's paragraph that starts `A report reads like`, add this one, indented by four spaces like it:

        ```markdown
        AddressSanitizer also reports memory that was never freed, when the program ends. It misses a block when an old copy of its pointer is still somewhere on the stack, so no report is no proof. `LSAN_OPTIONS=use_stacks=0 cove run --cflag -fsanitize=address` ignores the stack and finds those too, but it also reports what `main` still holds in a program that ends by calling `exit`.
        ```

7. **Architecture: [architecture/7-driver.md](architecture/7-driver.md).**
    - Line 30: ``which are `[build]`'s and the profile's `ldflags`, or for a single file the `--cflag`s (`file_project`)`` becomes ``which are `[build]`'s `ldflags`, the profile's, then the `--cflag`s, in a project and for a single file alike``.
    - Line 48: ``for which `file_project` gives a `Project` of its `--cflag`s`` becomes ``for which `file_project` gives a `Project` of default settings with an empty debug profile``.
    - Line 63: delete ``the `--cflag`s also first in the link flags, ``, which was already out of date.

8. **Notes: [.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md).**
    - Line 18: ``or a single file's `--cflag`, restores lazy binding`` becomes ``or a `--cflag`, restores lazy binding``.
    - At the end of `## Decisions`:

        ```markdown
        - `cove run`, `build` and `test` with `--cflag -fsanitize=address` work in a project without settings in `cove.project` (user decision, 2026-12-27).
        ```

    - At the end of `## Plan choices`:

        ```markdown
        - A `--cflag` goes to every compile and to the link, in a project and for a single file, after `cove.project`'s own flags in both commands (plan `cflags-reach-project-link`). `cflags` in `cove.project` stays out of the link, as `ldflags` is there for it. Not chosen: a `--ldflag` option, or an option for sanitizers. Cove does not set `LSAN_OPTIONS`: `use_stacks=0` finds more leaks, but reports what a program holds when it calls `exit`.
        ```

    - In [.agents/ssot/README.md:23](.agents/ssot/README.md#L23), after `` `-fno-plt` measured and not adopted; `` add `` a `--cflag` reaches the link too; ``.

9. **Check the documents:** `make docs`, and `make test ONLY='docs/build/* docs/profiling.md* docs/std/thread.md* site tools'`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/project/test_sanitizers.sh` |
| Modify | `tests/project/test_link.sh`, `tests/project/test_bind_now.sh`, `tests/run.sh` (comments) |
| Modify | `src/main.cpp` |
| Modify | `docs/build/commands.md`, `docs/build/compiling.md`, `docs/build/testing.md`, `docs/std/thread.md`, `docs/profiling.md` |
| Modify | `architecture/7-driver.md`, `.agents/ssot/c-compiler.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

The bug, in a project whose program reads past a heap block, with nothing about sanitizers in `cove.project`:

| Command | Today | After |
|---|---|---|
| `cove run --cflag -fsanitize=address` | link error, `undefined reference to '__asan_…'` | runs, and AddressSanitizer reports `heap-buffer-overflow` with the `.cove` line |
| the same with `--release` | link error | the same report |
| `cove test --cflag -fsanitize=address` | link error | the test fails with the report |
| `cove build --cflag -fsanitize=address`, then the executable | link error | the same report |

What must keep working:

| Case | Result |
|---|---|
| `cove build` straight after a build with the flag | every object compiled again, no `__asan` symbol in the program |
| a single file with `--cflag -fsanitize=address` or `--cflag -Lclib` | as today |
| a project's build without `--cflag` | the same two commands as today |
| `[build] ldflags`, the profile's `ldflags` and a `--cflag` | in that order, before the libraries |

All are covered by `test_sanitizers.sh`, `test_link.sh`, `test_bind_now.sh`, and the existing `test_lto.sh` and `test_debug_info.sh`, which compare whole link commands.

---

## Verification

- The targeted tests of steps 2, 3 and 9.
- `git diff --numstat feature/str-indexing -- src` shows at most 2 lines of net growth.
- By hand: in a fresh `cove init` project, run the program of `test_sanitizers.sh` and see `source/past.cove:7` in the report. Then run a program whose function loses one `malloc`ed block, with and without `LSAN_OPTIONS=use_stacks=0`.
- The full `make test`, and `make test-checked` as this changes `src/`, run once at the end of the chain.

---

## Potential Challenges

- **A `--cflag` that only a compile takes, together with `--cflag -Werror`.** Of about 60 common options tried, clang calls `-mllvm …`, `-Wa,…` and `-x c` unused at the link, which `-Werror` then makes an error in a project, as it already is for a single file. `cflags` in `cove.project` takes them without that, or `--cflag -Qunused-arguments` silences clang.
- **`--release --cflag -O0`.** The link now sees `-O0` too, so link-time optimization is off for that build, which is what the flag asks for. `-O2`, `-O3`, `-march=…` and `-g0` left a small program's link-time-optimized result unchanged.
- **A build may drop the mistake.** An optimized build can remove a read whose value it can work out, so a mistake shows most surely in the debug build. The test's program was chosen to be reported in both; keep its `malloc` and its `p[0] = 1`.

---

## Critical Files

- [src/main.cpp:597-709](src/main.cpp#L597): `file_project`, `user_cflags`, `make_cc_command`.
- [src/backend/cc.cpp:335-344](src/backend/cc.cpp#L335) and [src/backend/cc.cpp:718-789](src/backend/cc.cpp#L718): the stored commands and the incremental build.
- [tests/project/lib.sh](tests/project/lib.sh): `prints`, `lacks`. Its `fails` refuses AddressSanitizer's reports, so the new test has its own `reports`.

---

## Non-Goals

- **`cflags` of `cove.project` in the link.** It would change the link command of every project, and `ldflags` is there for it.
- **A `--ldflag` option.** Nothing needs it: `--cflag` reaches the link, and lasting link flags belong in `cove.project`.
- **Setting `LSAN_OPTIONS`.** See _Leaks_ above.
- **The Book of Cove.** Its chapter on memory mistakes is planned apart, and can use `cove run --cflag -fsanitize=address` in a project after this change.
- **The sanitizer runs of `tests/run.sh`** keep their flags in `cove.project`, which tests that form.

---

## Implementation Notes

- **What clang says of a flag only one command uses.** Step 5's paragraph said that clang ignores compile options at the link, which _Potential Challenges_ contradicts: it warns about `-Wa,…`, `-mllvm …` and `-x c`. `docs/build/compiling.md` says so, and names `cflags` as the place for them. It also says that `--cflag -ffast-math` now changes how a project's program treats subnormal numbers, as clang links start-up code for it; the plan had not seen this.
- **Texts the plan missed.** `bench/compare/run.py` and `.agents/ssot/benchmarks.md` gave a `--cflag` that stops at the compile as the reason for the `-O3` copy of the benchmarks. They now give the reason that still holds; the copy stays. `docs/build/projects.md` names the `--cflag`s in the place of a package's link flags.
- **Another architecture for one run.** The sentence about `--cflag --target=…` comes after the command it adds to, not before.
- **Tests.** `test_sanitizers.sh` also checks that the report names the `.cove` line. `tests/` grew by 72 lines, not 65: the plan's own step texts add up to 71.

---

## Notes

[^history]: The difference was never a decision. The single file's `--cflag`s went to the linker first, since `-L` had no other way in. Plan `release-no-plt` moved them into `make_cc_command` and kept the two modes as they were, and `file_project` came later. No entry in `.agents/ssot/` asks for a project's `--cflag` to stay out of the link. Several implemented plans (`std-ubsan-tests`, `cross-arch-std-tests`, `std-math-faster-forms`) only note it as something to work around.

[^link-flags]: Tried with clang 20.1.2 on a link of one object with `-Werror`: optimization, `-g…`, `-W…`, `-D`, `-U`, `-I`, `-isystem`, `-include`, `-std=`, `-f…`, `-m…`, `--target`, `-MP`, `-Xclang …`, `-pthread` and `-static` are all taken without a word. Some of them, such as `-fsanitize=…`, `--target=…` and `--coverage`, are needed at the link too, so a list of the flags that go there would be a second copy of what clang knows. CMake and Automake give the C flags to the link for the same reason. `-flto=auto -fno-lto` at the link of objects built with `-fno-lto` works as well.

[^toml]: Giving `cove.project`'s `cflags` to the link as well was considered. It would put `-O0` or `-O2` in every project's link command, change what several test scripts compare, and make a project that has `-Werror` with `-Wa,…` or `-mllvm …` in `cflags` stop linking. The two keys already say where their flags go, while the command line has only one option.

[^leaks]: Tried on this machine (WSL2, clang 20, `ptrace_scope` 1), eight runs of each program built with `--cflag -fsanitize=address`. "Reported" counts the runs that ended with LeakSanitizer's report.

    | Program | Reported | With `use_stacks=0` |
    |---|---|---|
    | a function loses a `malloc`ed block, then returns | 8 of 8 | reported |
    | the same, but it also prints the value with `io::printf` | 0 of 8 | reported |
    | the same function called three times | 8 of 8, two of the three blocks | all three blocks |
    | a function loses a `List<int>` | 4 of 8 | 8 of 8 |
    | the `List<int>` with `defer l.free()` | 0 of 8 | 0 of 8 |
    | `main` holds a `List<int>` with `defer l.free()` and calls `exit(0)` | 0 of 8 | 8 of 8, a false report |

    `LSAN_OPTIONS=log_pointers=1` on the second program shows the cause: `Scanning STACK range …`, then `found 0x7a10a39e0010 pointing into chunk …`, the lost block's address in a part of the stack that a finished function had used. So neither WSL, nor ptrace, nor the way the program ends is at fault. Optimized code can also remove an unused `malloc` altogether, and then there is no leak to report.

[^test-tried]: The script's body was run on the compiler of `feature/str-indexing`. It fails there at the first `reports`, with the link error. With the flag in both keys of `cove.project` in place of `--cflag`, which gives the same two commands, all of it passes, in about 4 seconds.
