# Repository Fixes — Implementation Plan

## Overview

Four fixes the user asked for on 2026-12-05, none of them a language change:

1. **CI is broken.** The `Makefile`'s `install` target installs `tools/cove_mcp.py` as `cove-mcp` ([Makefile:111](Makefile#L111)), but [.dockerignore](.dockerignore) leaves the file out of the build context and the [Dockerfile](Dockerfile#L26) copies only `tools/perf2cpuprofile.py`. So `make PROFILE=release install` fails in the `build` stage. Once that passes, `tests/project/test_query.sh` fails in the `test` stage, because it runs `python3 "$repo/tools/cove_mcp.py"` ([test_query.sh:494](tests/project/test_query.sh#L494)). The fix copies `tools/` whole in both stages, as `src/`, `docs/` and `tests/` already are. The runtime image also gets `python3`, so the installed `cove-mcp` and `cove-perf2cpuprofile` can run in the published image, and clang 20's sanitizer runtime, so a project there can link with `-fsanitize=undefined` and the other sanitizers the docs describe (user decisions, 2026-12-05).
2. **A wrong line number in the spec.** The assert example at [docs/spec.md:858](docs/spec.md#L858) passes line `83`, but the `assert` in `at` is on line 84 of `lib/std/list.cove`, which line 861 prints correctly. A check of every shown `file.cove:line` in the documents found three more wrong outputs in [docs/build.md](docs/build.md), all fixed here.
3. **`tests/project/test_watch.sh` is flaky.** The cause is in the watcher, not the test: [watch.cpp:226](src/project/watch.cpp#L226) prints `waiting for changes` before [line 232](src/project/watch.cpp#L232) records the state of the files. An edit the test makes right after it sees the line can land in that recorded state, and then it never starts a run. The fix records the state first. To replace the test's two timed "no run" checks with checks that do not depend on timing, the watcher also prints, before each run but the first, the files whose change started it.
4. **`ROADMAP.md` and `NOTES.md` are out of date.** Rows and the recommended order still say "Planned in `plans/<x>.md`" for modules that are implemented, and NOTES lists gaps that no longer exist.

**Base: start `feature/repo-fixes` from `main` at `d3e75ee2` or later, which holds the merged std stack.** The stack changed the same lines of `Dockerfile`, `.dockerignore`, `docs/spec.md` (line 858) and `ROADMAP.md` that this plan edits. Line numbers below are those of `main` at `d3e75ee2`.

**Budget (hard):** at most 40 added lines of code in `src/project/watch.cpp`, the `Dockerfile` and `.dockerignore`, counting non-blank lines that are not only a comment, brace-only lines included, and at most 80 added lines with comments and blank lines. Estimate: `watch.cpp` 24 code lines (`changed_files` 19, the loop 4, an include 1); `Dockerfile` and `.dockerignore` 10 added (two `COPY` lines, the runtime's package line, the test stage's `ln` line, the four-line check, two `.dockerignore` lines) and 11 removed; 34 in all. Tests and documents are outside the budget.

---

## Architecture Decisions

### The image copies `tools/` whole

`.dockerignore` allows `tools/`, and both stages run `COPY tools ./tools`. This matches how the Dockerfile already copies `src`, `lib`, `docs`, `editors` and `tests` ([Dockerfile:24-25](Dockerfile#L24), [63-70](Dockerfile#L63)). A new script under `tools/` that `make install` or a test reads then reaches the image with no Dockerfile change. Listing files one by one is how `cove_mcp.py` got lost.[^tools-whole] `.dockerignore` also gains `**/__pycache__`, so that Python bytecode from a local checkout (`tools/mkdocs/__pycache__/` exists in the main tree) stays out of the image.

### The runtime image holds python3 and the sanitizer runtime

The `runtime` stage installs `python3` and `libclang-rt-20-dev` beside `clang-20`, `git` and `pkg-config`, in its one package line (user decisions, 2026-12-05).

- `python3`: `make install` already puts `cove-mcp` and `cove-perf2cpuprofile`, Python scripts, into `/usr/local/bin`, and without an interpreter neither runs in the published image.
- `libclang-rt-20-dev`, clang 20's sanitizer runtimes (about 49 MB): without it, a project that adds `-fsanitize=undefined` to its `cflags` and `ldflags`, as [docs/build.md:721](docs/build.md#L721) and [docs/profiling.md:68](docs/profiling.md#L68) describe, fails to link in the image.

The `test` stage, built on `runtime`, inherits both and drops its own install of `python3`.[^python-size] **For the next plan, `plans/std-ubsan-tests.md`:** its step 4 adds `libclang-rt-20-dev` to the test stage's `apt-get install` line. After this plan the test stage has no such line and gets the package from `runtime`, so that implementer drops the package change and keeps only what else the step says.

Before the suite, the `test` stage checks what the image installs, in a `RUN` of its own:

- `cove-mcp` gets one JSON-RPC `ping` and must answer `{"jsonrpc": "2.0", "id": 1, "result": {}}`;
- `cove-perf2cpuprofile` gets empty input and must report `no samples in the input`;
- an empty C program built with `clang-20 -fsanitize=address,undefined`, the two sanitizers the docs name, must link and run.

The two script calls prove that the interpreter runs each script and its imports load; neither runs cove or needs a file. `tests/run.sh` reads the scripts from the repo's `tools/`, not the installed copies, so this is the only check of what the image installs. The C program uses the same clang that cove calls, so it links exactly when a project's sanitizer flags would.

### The watcher records the state before it says it is waiting

In `watch_project`, the block that reads the watch list and computes `built` ([watch.cpp:229-238](src/project/watch.cpp#L229)) moves to right after the run's exit status is known ([line 222](src/project/watch.cpp#L222)). It then comes before `start_program` and before `report_waiting`. The rule the code then keeps: everything cove or `cove run`'s program prints after a run ends comes after the state is recorded, so a change made once anything shows always starts a run.[^race]

The failure log that confirmed the cause: `FAIL project/test_watch`, `no run 13 within 60 s`, after twelve `waiting for changes` lines, failing at `waits 13` ([test_watch.sh:115](tests/project/test_watch.sh#L115)). That is the step that appends to `inc/glue2.h`, which run 12 read for the first time.[^log]

### Each run after the first says what started it

Before each run but the first, after the screen is cleared on a terminal, cove prints on stderr one line: `changed: ` and the files whose state differs from the recorded state, sorted and joined by `, `. A file is named as the watcher holds it: relative to the project directory for a file of the project, as diagnostics name it, and absolute for a file outside it, as a `COVE_PATH` module.

| What changed | Line |
|---|---|
| an edit of `source/main.cove` | `changed: source/main.cove` |
| a new `source/ffi/glue.h` and an edit of `cove.project` seen in one look | `changed: cove.project, source/ffi/glue.h` |
| an edit of `extra.cove` in the `COVE_PATH` entry `/w/path` | `changed: /w/path/extra.cove` |

This gives the test something to observe in place of a timed "no run happened" check.[^changed-line] It follows the precedent of `report_waiting` ([watch.cpp:117](src/project/watch.cpp#L117)), the watcher's one other line on stderr. It is a plan choice the user may replace.

### The test checks every run's cause in one comparison

`test_watch.sh` keeps waiting for each run with `waits N`, which polls the log for a line ([test_watch.sh:26-35](tests/project/test_watch.sh#L26)). Its two `sleep 1.5` checks ([lines 76-77](tests/project/test_watch.sh#L76), [102-103](tests/project/test_watch.sh#L102)) go. At the end of the first watcher's part, one `prints` call (from [lib.sh](tests/project/lib.sh)) compares every `changed:` line with the expected list, one file per run. A file that wrongly started a run shows up there, either in its own line, which shifts the list, or beside the next real change. Both fail the comparison, however slow the machine is.

### ROADMAP and NOTES say what is in place

Each tier 1 row says what is in place and links its `plans/implemented/<slug>.md`, in the style of the existing `std::fmt` and `std::sort` rows ([ROADMAP.md:36](ROADMAP.md#L36), [38](ROADMAP.md#L38)). The recommended order marks finished steps "Done (…)", as step 4 already does ([ROADMAP.md:185](ROADMAP.md#L185)). In NOTES' What is left, items that are no longer left are removed.[^notes-items]

---

## Ordered Implementation Steps

### Part 1: the container image

1. **`.dockerignore`**: replace the three lines `!tools/fmt/`, `!tools/perf2cpuprofile.py` and `!tools/vscode/` ([lines 11-13](.dockerignore#L11)) with one line `!tools/`. Then add a last line `**/__pycache__`, after a comment line `# Python's bytecode of a local checkout stays out.` Check: `grep -c '^!tools' .dockerignore` prints `1`.
2. **`Dockerfile`, build stage**: replace `COPY tools/perf2cpuprofile.py ./tools/` ([line 26](Dockerfile#L26)) with `COPY tools ./tools`.
3. **`Dockerfile`, runtime stage**: the package line `ca-certificates clang-20 git pkg-config` ([line 41](Dockerfile#L41)) becomes `ca-certificates clang-20 git libclang-rt-20-dev pkg-config python3`. The comment above the stage ([lines 30-32](Dockerfile#L30)) becomes:

    ```dockerfile
    # What cove needs to run: clang 20, which brings libclang 20, clang's built-in headers, which libclang reads, the linker
    # plugin of -flto, the C library's headers and the C++ runtime that simdutf's static library, under /usr/local, links
    # with, and pkg-config. libclang-rt-20-dev holds clang 20's sanitizer runtimes, so -fsanitize=... links. python3 runs
    # the installed cove-mcp and cove-perf2cpuprofile. git is for CI checkouts and `cove init`. No ENTRYPOINT, as CI
    # runners start a shell in the image.
    ```
4. **`Dockerfile`, test stage's first `RUN`** ([lines 55-58](Dockerfile#L55)): replace the four lines that install `python3` and link `cc` with `RUN ln -s /usr/bin/clang-20 /usr/local/bin/cc`. The comment above it ([lines 52-54](Dockerfile#L52)) becomes:

    ```dockerfile
    # python3, from the runtime image, runs the profile converter's test, the check of std::fmt's generated table,
    # cove-mcp's test (tests/project/test_query.sh) and the VS Code extension's checks (tests/project/test_vscode.sh);
    # without node, gdb or LLDB here, the latter skips its other parts. The tests build their C libraries with `cc`, here
    # clang.
    ```
5. **`Dockerfile`, test stage's copies**: replace the three lines `COPY --chown=tester tools/vscode ./tools/vscode`, `COPY --chown=tester tools/perf2cpuprofile.py ./tools/` and `COPY --chown=tester tools/fmt ./tools/fmt` ([lines 66-68](Dockerfile#L66)) with `COPY --chown=tester tools ./tools`. Keep `COPY --chown=tester lib/std/fmt/pow10.cove ./lib/std/fmt/` and the other lines. Check: `grep -n 'COPY.*tools' Dockerfile` shows the two `COPY … tools ./tools` lines only.
6. **`Dockerfile`, the install check**: between `USER tester` and `RUN bash tests/run.sh /usr/local/bin/cove` ([lines 71-72](Dockerfile#L71)), add:

    ```dockerfile
    # What the image installs works: the Python scripts start, python3 running each and loading its imports, and a
    # program built with the sanitizers docs/build.md and docs/profiling.md name links and runs.
    RUN echo '{"jsonrpc":"2.0","id":1,"method":"ping"}' | cove-mcp | grep -qx '{"jsonrpc": "2.0", "id": 1, "result": {}}' \
        && cove-perf2cpuprofile </dev/null 2>&1 | grep -q 'no samples in the input' \
        && echo 'int main(void) { return 0; }' | clang-20 -x c -fsanitize=address,undefined -o /tmp/sanitized - \
        && ASAN_OPTIONS=detect_leaks=0 /tmp/sanitized
    ```

    `RUN` runs `/bin/sh` without `pipefail`, so each script pipeline's status is its `grep`'s, and `&&` joins the commands, so the first failure fails the build. `clang-20` is the `/usr/lib/llvm-20/bin/clang` that cove calls. `detect_leaks=0` turns off LeakSanitizer's check at exit, which needs to stop the process's threads and can fail inside a build sandbox; the program has nothing to leak.
7. **`CLAUDE.md`, the `Dockerfile` bullet** ([line 21](CLAUDE.md#L21)): replace the first text with the second.

    ```text
    a release build of `cove` on Ubuntu 24.04 with clang 20 and `make simdutf` into `/usr/local`, and `--target test` running `tests/run.sh` against the installed compiler as an unprivileged user, with `python3` for the converter's test, the table check of `std::fmt` and `test_vscode.sh`;
    a release build of `cove` on Ubuntu 24.04 with clang 20 and its sanitizer runtimes (`libclang-rt-20-dev`), `make simdutf` into `/usr/local` and `python3`, which runs the installed `cove-mcp` and `cove-perf2cpuprofile`, and `--target test` checking that both start and that a sanitized program links, then running `tests/run.sh` against the installed compiler as an unprivileged user, `python3` also serving the converter's test, the table check of `std::fmt`, cove-mcp's test and `test_vscode.sh`;
    ```
8. **`docs/build.md:828`**, the image table's row: replace the first text with the second.

    ```text
    | `cove` and the standard library, clang 20 and libclang 20, pkg-config and git, and simdutf 9.5.1's static library for `std::text::simdutf`, on Ubuntu 24.04 |
    | `cove` and the standard library, the MCP server `cove-mcp` and the profile converter `cove-perf2cpuprofile` with Python 3, clang 20 and libclang 20 with clang's sanitizer runtimes, pkg-config and git, and simdutf 9.5.1's static library for `std::text::simdutf`, on Ubuntu 24.04 |
    ```
9. **`docs/build.md:878`**: replace the first text with the second.

    ```text
    the last command running the test suite against the installed `cove` as an unprivileged user, as CI does, without the website check:
    the last command checking that the installed `cove-mcp` and `cove-perf2cpuprofile` start and that a program built with `-fsanitize=address,undefined` links and runs, then running the test suite against the installed `cove` as an unprivileged user, as CI does, without the website check:
    ```

### Part 2: the documents' shown outputs

10. **`docs/spec.md:858`**: in the generated C, replace `".../std/list.cove", 83, "at"` with `".../std/list.cove", 84, "at"`. Line 861 (`.../std/list.cove:84`) stays. Check: `grep -n 'list.cove", 8' docs/spec.md` shows only `84`.
11. **`docs/build.md:329`** (the `span` example, for `static int` over `twice(int x) {` on the next line, so `twice` is in column 1): `span|source/geo.cove|12|9|11|12|15` becomes `span|source/geo.cove|12|1|11|12|15`.
12. **`docs/build.md:335`** (the `type` example, for `Point *p;` indented four spaces in a function body, so `p` is in column 12): `type|source/main.cove|5|14|source/geo.cove|2|8` becomes `type|source/main.cove|5|12|source/geo.cove|2|8`.
13. **`docs/build.md:610`**: the sentence's end `and a main that calls a pointer fp and a macro CALL:` gains `of a header call.h`, with the names in backticks as the line already writes them:

    ```text
    and a `main` that calls a pointer `fp` and a macro `CALL` of a header `call.h`:
    ```
14. **`docs/build.md:618-623`**, the callees block: replace its four indented lines with these, in this order (callees come in the order of their first use, and a `.cove` file cannot define a macro):

    ```text
    source/main.cove:4:5: function main: int main(void)
      source/geo.cove:2:5: function twice: int twice(int x)
      source/geo.cove:2:5: function twice: takes its address on line 7 (calls through that pointer are not followed)
      source/main.cove:7:11: variable fp: calls through it on line 8: the functions it points to are not followed
      source/call.h:1:9: macro CALL: calls on line 9: the calls in its expansion are not followed
    ```

    Check: `grep -n 'main.cove:1:9: macro' docs/build.md` prints nothing.[^audit]

### Part 3: the watcher and its test

Line numbers in steps 19-21 are those before any edit of the file.


15. **`src/project/watch.cpp`**: add `#include <set>` among the standard includes, in sorted order (after `<map>`).
16. **`src/project/watch.cpp`**: add `changed_files` after `stop_program` ([line 166](src/project/watch.cpp#L166)), before `wait_for_change`, with the doc comment shown in Implementation.
17. **`src/project/watch.cpp`, `wait_for_change`** ([lines 168-193](src/project/watch.cpp#L168)): return `std::string` instead of `void`. Replace `return;` with `return changed_files(built, now);`. Add `@returns the files whose change ends the wait (changed_files).` to its doc comment, after the parameters.
18. **`src/project/watch.cpp`, `watch_project`** ([lines 197-243](src/project/watch.cpp#L197)): restructure the loop as in Implementation. Replace `for (bool first = true;; first = false)` with `for (std::string changed;;)`. Print the clear and the `changed:` line when `changed` is not empty. Move the list-and-`built` block above `start_program`. Assign `changed = wait_for_change(listed, built, program);`. Check: `make` builds with clang-tidy clean.
19. **`tests/project/test_watch.sh`, first watcher**:
    - Change the comment at [line 70](tests/project/test_watch.sh#L70) to `# Same contents, other suffixes, dot-names: no run, as the changed lines checked below show.` Delete lines 76-77 (`sleep 1.5` and the count of 2).
    - Change the comment at [line 96](tests/project/test_watch.sh#L96) to end with `a module of that directory that none imports starts no run, as the changed lines checked below show.` Delete lines 102-103 (`sleep 1.5` and the count of 9).
    - After line 130 (the `\x1b` check), before `stop_watcher`, add the comparison of every run's `changed:` line:

    ```bash
    # Each run after the first names the one file whose change started it, so no file above that starts no run was
    # taken for a change, alone or beside another.
    prints "changed: source/main.cove
    changed: source/main.cove
    changed: source/main.cove
    changed: source/ffi/glue.h
    changed: source/extra.cove
    changed: source/extra.cove
    changed: source/main.cove
    changed: $PWD/path/extra.cove
    changed: cove.project
    changed: cove.project
    changed: source/main.cove
    changed: inc/glue2.h
    changed: source/main.cove
    changed: source/later.cove
    changed: source/main.cove
    changed: $PWD/path/later2.cove
    changed: source/main.cove" grep '^changed: ' log
    ```

    These are runs 2 to 18 in order.[^expected-list]
20. **`tests/project/test_watch.sh`, `cove run --watch` part**: after `waits 1` ([line 174](tests/project/test_watch.sh#L174)), add `grep -qx 'changed: source/main.cove' log`.
21. **`tests/project/test_watch.sh`, header comment** ([lines 7-10](tests/project/test_watch.sh#L7)): after `the watched set,` insert `the line naming what changed,`.

### Part 4: the documents about watching

22. **`docs/build.md:248`**: after the sentence about `waiting for changes (exit status N)`, add these two sentences, and keep the rest of the paragraph:

    ```text
    `cove` reads the watched files before it prints that line or starts the program, so every change from then on starts a run. Before each run but the first it prints `changed: ` and the files whose change started it, sorted and separated by `, `, named as in diagnostics: relative to the project directory, or absolute outside it, as `changed: source/main.cove`.
    ```
23. **`docs/build.md:250`**: in the limits, replace the first text with the second.

    ```text
    a file a run read for the first time and that was edited during it is seen only at its next change
    a file a run read for the first time and that was edited during it, before its `waiting for changes` line, is seen only at its next change
    ```
24. **`ARCHITECTURE.md:11`**, the watch sentence: replace the first text with the second.

    ```text
    the state after a run keeping the state before it for each file both lists hold, so an edit during a run starts the next, and runs again once the state differs and two looks agree (`wait_for_change`);
    the state after a run, read before the run's `waiting for changes` line and before `run`'s program starts, keeping the state before it for each file both lists hold, so an edit during a run starts the next, and runs again once the state differs and two looks agree (`wait_for_change`), printing `changed:` and the files that differ before that run (`changed_files`);
    ```
25. **`.agents/ssot/watch.md`**: after the driver-process-facts paragraph ([line 18](.agents/ssot/watch.md#L18)), add this paragraph:

    ```text
    From the repo-fixes plan (2026-12-05), plan choices: the state after a run is read before the run's `waiting for changes` line and before `cove run`'s program starts, so a change made once either shows starts the next run (test_watch.sh lost runs that way under load); each run but the first is preceded by `changed: ` and the files whose state differs, sorted, joined by `, `, named as the watcher holds them, so the test checks what started each run instead of waiting to see that nothing does.
    ```

    In Known gaps, the second bullet ([line 23](.agents/ssot/watch.md#L23)) becomes:

    ```text
    - A file read for the first time in a run and edited during it, before its `waiting for changes` line, is seen only at its next change, as its state before the run is unknown.
    ```

### Part 5: ROADMAP and NOTES

26. **`ROADMAP.md:5`**: in the list of what std holds, insert `` `std::posix` (POSIX headers by name, and `std::posix::io`'s additions to `stdio.h`), `` after the `std::libc` entry, and `` `std::bench` (measuring for benchmarks), `` before `` `std::test` ``.
27. **`ROADMAP.md:18-23`**: `Four plans are already written, to be implemented in this order:` becomes `Four plans implemented them, in this order:`. The four list items link `plans/implemented/generics.md`, `plans/implemented/generic-impls.md`, `plans/implemented/generic-bounds.md` and `plans/implemented/builtin-impls.md` in place of `plans/<slug>.md`.
28. **`ROADMAP.md`, tier 1 rows**: replace each "Planned in …" sentence:
    - line 31, `std::error`:

        ```text
        In place (`plans/implemented/std-error.md`): `Error`, a code and a domain, tested by `failed()`, with `from_errno()` and `message()`.
        ```
    - line 32, `std::mem`:

        ```text
        In place (`plans/implemented/std-mem.md`, each block's alignment and size from `plans/implemented/allocator-alignment.md`): `Allocator`, `mem::heap`, and `std::mem::arena`'s `Arena`, one `mmap` reservation with a guard page, and `Builder<T>`.
        ```
    - line 33, `std::string` (the row's other sentences stay):

        ```text
        In place (`plans/implemented/std-strings.md`, `plans/implemented/string-update.md`, `plans/implemented/string-append.md`), with string literals as `Str` (`plans/implemented/str-literals.md`).
        ```
    - line 34, `std::text::utf8`, `std::text::ascii`:

        ```text
        In place (`plans/implemented/std-strings.md`).
        ```
    - line 37, lists: `` `std::list` has `List<T>` and `SmallList<T, C>`. `std::pool` has `Handle<T>` and `Pool<T>`. `` becomes `` `std::list` has `List<T>` and `SmallList<T, C>` (`plans/implemented/std-vec.md`, renamed from `std::vec` by `plans/implemented/std-list-rename.md`). `std::pool` has `Handle<T>` and `Pool<T>` (`plans/implemented/std-pool.md`). ``
    - line 39, `std::hash`:

        ```text
        In place (`plans/implemented/std-hash.md`): the `Hash` trait with a seed, rapidhash V3, the folded multiply, SipHash-1-3, and CRC-32 by slice-by-8 tables in the leaf `std::hash::crc32`; carry-less-multiply folding waits for the SIMD pass.
        ```

    Check: `grep -n 'Planned in\|plans/[a-z0-9-]*\.md' ROADMAP.md | grep -v 'plans/implemented/'` prints nothing.
29. **`ROADMAP.md:45`**: `` `plans/std-strings.md` has the details `` becomes `` `plans/implemented/std-strings.md` has the details ``.
30. **`ROADMAP.md:181-184`**, recommended order:
    - step 0: `**Generics**, the four plans above. Done.` (drop the sentence about modules that could come earlier).
    - step 1: append `Done (plans/implemented/std-error.md, plans/implemented/std-mem.md).`, each path in backticks.
    - step 2: drop `(if not done earlier)` and the parenthesis naming `plans/str-literals.md`; append `Done (…)` listing, each in backticks, `plans/implemented/std-strings.md`, `plans/implemented/str-literals.md`, `plans/implemented/std-fmt.md`, `plans/implemented/std-number-parsing.md` and `plans/implemented/std-simdutf.md`.
    - step 3: replace the first text with the second, and its last sentence with the third:

        ```text
        **Containers, `std::sort` and `std::hash`**, then **a SIMD pass over tier 1**
        **Containers, `std::sort` and `std::hash`**, done (`plans/implemented/std-vec.md`, `plans/implemented/std-pool.md`, `plans/implemented/std-map.md`, `plans/implemented/std-sort.md`, `plans/implemented/std-hash.md`), then, next, **a SIMD pass over tier 1**
        `std::mem`'s alignment for types above `malloc`'s (32-byte vectors in a `List`) is settled (`plans/implemented/allocator-alignment.md`).
        ```
31. **`NOTES.md:55`**, What is left, item 1's second bullet, becomes:

    ```text
       - the header cache (`<c dir>/cove-c-headers.cache`) keeps a section per distinct module C file ([per-context-header-cache.md](plans/implemented/per-context-header-cache.md)), but `main`'s holds every header, so it is read again at any header edit or new `import c`, and a header that would now be found earlier on the search path is not noticed;
    ```
32. **`NOTES.md:57`**: delete item 2, **Preprocessor gaps**. **`NOTES.md:70`**: delete item 10, **gcc warns on correct `SmallList` code**. Renumber the items after them, so the list runs 1 to 10. Check: What is left numbers its items 1 to 10 in order, with none missing or repeated.

---

## Implementation

`changed_files`, in `src/project/watch.cpp`:

```cpp
/**
 * The files whose state differs between `built` and `now`, created and removed ones included, sorted and joined by
 * ", ", as the line before a run names them.
 */
std::string changed_files(const WatchedState &built, const WatchedState &now) {
    std::set<std::string> files;

    for (const auto &[file, digest] : now) {
        auto old = built.find(file);

        if (old == built.end() || old->second != digest) {
            files.insert(file);
        }
    }

    for (const auto &entry : built) {
        if (!now.contains(entry.first)) {
            files.insert(entry.first);
        }
    }

    std::string text;

    for (const std::string &file : files) {
        text += (text.empty() ? "" : ", ") + file;
    }

    return text;
}
```

The loop of `watch_project` after the change (lines that do not move are elided):

```cpp
    for (std::string changed;;) {
        WatchedState before = watched_state(listed);

        if (!changed.empty()) {
            if (isatty(STDOUT_FILENO) != 0) {
                std::cout << CLEAR_SCREEN << std::flush;
            }

            std::cerr << "changed: " << changed << "\n";
        }

        // … setenv, start_in, unsetenv, waitpid as now …
        int status = exit_status(wait_status);

        // Read before anything below prints, so a change made once a line shows starts the next run. A run that wrote
        // no list, as after a crash, leaves the last one in force. An edit made during the run to a file the earlier
        // list held still differs from its state before the run, so it starts the next one.
        listed = read_watch_list(list);
        WatchedState built = watched_state(listed);

        // … the merge loop over `before`, as now …

        pid_t program = status == 0 && !command.program_dir.empty() ? start_program(command) : -1;

        if (program < 0) {
            report_waiting(status);
        }

        changed = wait_for_change(listed, built, program);
        stop_program(program);
    }
```

The first run has no `changed:` line, since `changed` starts empty. Every later run has one, because `wait_for_change` returns only when the state differs from `built`, so at least one file differs.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `.dockerignore` |
| Modify | `Dockerfile` |
| Modify | `CLAUDE.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `src/project/watch.cpp` |
| Modify | `tests/project/test_watch.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/watch.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The watcher (all tested by `test_watch.sh`):

- An edit made right after a `waiting for changes` line starts a run, also for a file the last run read for the first time (`inc/glue2.h` after run 12, `$PWD/path/extra.cove` after run 8, `source/later.cove` after run 14, `$PWD/path/later2.cove` after run 16) and for a file new under `source/` (`source/extra.cove` after run 5).
- The first run prints no `changed:` line. Each later run prints exactly one, before its own output, naming only the files that differ, as in the table under Architecture Decisions.
- A removed file is named: `rm source/extra.cove` gives `changed: source/extra.cove`.
- Files that start no run never appear in a `changed:` line: `touch` without a change, `source/notes.txt`, `source/.cache/x.cove`, `source/main.cove~`, and an unimported `path/ab.cove`.
- `cove run --watch`: after an edit of `source/main.cove`, the log holds `changed: source/main.cove`, the old program is stopped, and the new one runs.
- On a terminal, the screen is cleared first and the `changed:` line is the first line on it (manual check: `cove build --watch` in a project, then save a file).

The image (CI and a local `docker build --target test .`):

- The `build` stage's `make PROFILE=release install` succeeds and puts `/usr/local/bin/cove-mcp` in the image.
- In the `test` stage, `test_query.sh`'s cove-mcp part runs and passes.
- The published image holds `python3`. In it, `cove-mcp` answers a `ping` with `{"jsonrpc": "2.0", "id": 1, "result": {}}`, and `cove-perf2cpuprofile </dev/null` fails with `no samples in the input`; the `test` stage's check fails the build otherwise.
- The published image holds clang 20's sanitizer runtimes: a project with `-fsanitize=undefined` in `cflags` and `ldflags` links there, and the check's program built with `-fsanitize=address,undefined` links and exits 0.

---

## Verification

- `make` (debug, clang-tidy as an error gate) builds.
- `test_watch.sh` alone, 20 times in a row, through the memory-guarded wrapper the user's test runs use, each in a fresh copy of the fixture, with `R` the worktree's absolute path: `for i in $(seq 20); do d=$(mktemp -d) && cp -r "$R/tests/project/fixture/." "$d" && (cd "$d" && COVE="$R/build/debug_checked/cove" bash -e "$R/tests/project/test_watch.sh") || break; done`.
- `make test` through the guarded wrapper: every test passes.
- `grep -n 'list.cove", 8' docs/spec.md` shows only `84`; `grep -n 'Planned in' ROADMAP.md` prints nothing.
- Size, against the base: `git diff <base> -- src/project/watch.cpp | grep '^+[^+]' | grep -vE '^\+\s*$|^\+\s*(//|/\*\*|\*)' | wc -l` plus `git diff <base> -- Dockerfile .dockerignore | grep '^+[^+]' | grep -vE '^\+\s*$|^\+\s*#' | wc -l`: at most 40 together; the same without the `grep -vE` filters (blank and comment lines counted): at most 80.
- The image: `docker build --target test .` when the machine is otherwise idle (it builds cove and simdutf and runs the whole suite), or the CI run of the pushed branch. Expect the `build` stage to install `cove-mcp`, the check of step 6 to pass, and the suite's last line to report no failure. To try that check alone, build the default target (`docker build -t cove .`) and run the step-6 commands in `docker run --rm -i cove sh`.
- `make docs` (when its venv exists) builds with `--strict`.

---

## Potential Challenges

- **Sanitizers inside `docker build`.** If the sanitized program still fails to run in CI's build sandbox for a reason other than linking, keep the link and drop the run: the user's decision asked for linking.
- **The interpreter's version.** `cove-mcp` needs Python 3.9 or later; Ubuntu 24.04's `python3` is 3.12.
- **A path in the expected `changed:` list differs from how the watcher spells it.** The spellings were taken from a real watch list of the fixture (`source/…` relative, `COVE_PATH` modules absolute as `$PWD/path/…`, `inc/glue2.h` relative). If one differs, fix the expected list from the log, not the watcher.
- **The docker build's cache.** With `COPY tools ./tools` before `RUN make`, a change under `tools/` rebuilds cove in CI. That cost is accepted.[^tools-whole]

---

## Critical Files

- [src/project/watch.cpp](src/project/watch.cpp) — the whole watcher; `report_waiting` is the precedent for the new line.
- [tests/project/test_watch.sh](tests/project/test_watch.sh) and [tests/project/lib.sh](tests/project/lib.sh) — `waits`, `prints`.
- [.agents/ssot/watch.md](.agents/ssot/watch.md) — the watcher's decisions and gaps.
- [Dockerfile](Dockerfile), [.dockerignore](.dockerignore), [Makefile:104-113](Makefile#L104) — what `install` reads.
- [tests/project/test_query.sh:474-588](tests/project/test_query.sh#L474) — the cove-mcp test the image must run.
- [ROADMAP.md](ROADMAP.md), [NOTES.md](NOTES.md) and `plans/implemented/` — the targets of every new link.

---

## Non-Goals

- **A test that compares the documents' shown outputs with real output.** `tests/run.sh` checks only that every fence names its language and that whole-file `cove` blocks compile. It never runs `text` or `console` blocks, so none of the four wrong outputs could have been caught. Such a check is a feature of its own.
- **The other shown places in `docs/build.md` and `docs/editors.md`** that cite no source the document shows. They were checked against the test fixtures they were copied from where possible; none was found wrong.[^audit]
- **Closing the watcher's known gap** for a file first read in a run and edited during it. That needs the state each run read, from every reader including libclang, which this plan does not change.
- **Other stale parts of ROADMAP** that state future work as future work (`docs/build.md` is to document `SIGILL` with the SIMD pass; `docs/from-c.md` is to document wrapper headers). They are still accurate.

---

## Notes

[^tools-whole]: Copying `tools/` whole means a change to any tool, such as `tools/vscode/gen_grammar.py`, invalidates the `build` stage's layers from that `COPY` on, so CI compiles cove again. Changes to `lib/` already do the same and are far more frequent. Keeping a per-file `COPY` in the build stage would avoid that, but it is the pattern that broke: the Makefile's `install` gained `cove_mcp.py` (commit `7cf26a41`) while the Dockerfile kept its list. Splitting the `RUN` line so `tools/` is copied after the compile was considered and dropped: it would move the stack's `make simdutf` step and add lines for a small saving.

[^python-size]: The image grows by `libclang-rt-20-dev`, about 49 MB, and by `python3` and its standard library, unless `clang-20`'s dependencies already bring them; the latter was not measured, as no image was built for this plan. Writing the two tools in another language, or leaving them out of the image, would keep it smaller but leave installed commands that cannot run, or an image that differs from `make install`.

[^race]: After a run, `watch_project` merges two snapshots. `before` is taken before the run, with the previous run's list. `built` is taken after it, with the new list, and for each file in both, `built` keeps the `before` digest, so an edit during the run still shows as a change. A file only in `built` keeps whatever digest it had when `built` was read. That covers a file the run read for the first time, and a file created under `source/` after `before` was taken. On `main`, `built` is read after `report_waiting`, so an edit of such a file made right after the line can go into `built`, and `wait_for_change` then sees nothing different. Five steps of the test edit such files: `source/extra.cove` (run 6), `$PWD/path/extra.cove` (run 9), `inc/glue2.h` (run 13), `source/later.cove` (run 15) and `$PWD/path/later2.cove` (run 17). Reading the list and digesting about 50 files takes under a millisecond on an idle machine, but under load the watcher can be descheduled between the print and the read for longer than the test's 0.1 s poll.

[^log]: `/tmp/claude-1000/s/900594461387/scratchpad/std-sort-work/test.log`, from a `make test` run on `feature/std-sort`, shows `FAIL project/test_watch`, then `no run 13 within 60 s:` with the log holding twelve `waiting for changes` lines, and `failed at line 115`. Line 115 is `waits 13`, right after `echo 'int glue3(void);' >>inc/glue2.h`. `inc/glue2.h` enters the watch list only with run 12, which added `import c "glue2.h";`, so it is in `built` but not in `before`.

[^changed-line]: A check that something does *not* happen can only wait and look, unless the program says why each thing it does happens. With the `changed:` line, a file that should not be watched would either start a run of its own, which adds a line and shifts the list, or appear beside the next real change. Both are seen by one comparison at the end, without any sleep. The information also helps a developer whose run started unexpectedly. Rejected: keeping `sleep 1.5`, which passes wrongly when the watcher has not polled in time; and a longer sleep, which only makes the wrong pass rarer.

[^expected-list]: The spellings come from a watch list written by `build/release/cove check` in a copy of the fixture with `COVE_WATCH_LIST` set: project files are relative (`source/main.cove`, `inc/glue2.h` through `-Iinc`), `COVE_PATH` modules absolute as the entry is given (`$PWD/path/extra.cove`, since the test exports `COVE_PATH=$PWD/path`), and a module looked for but missing is listed under the same spelling it gets once created (`source/later.cove`). Runs 10 and 11 both name `cove.project`: run 10 follows `echo '# edited' >>cove.project` after the unimported `path/ab.cove` was edited, and run 11 follows the `[build]` lines appended to it.

[^audit]: Every `file.cove:line` and `file.cove", line` reference in `README.md`, `docs/*.md` and `docs/std/*.md` was checked against the source the document shows, and against `build/release/cove` on rebuilt copies of the examples (`cove query`, `cove check --index`). Wrong: `docs/spec.md:858` (`83` for 84), `docs/build.md:329` (column 9 for 1; the prose puts `twice` at the start of its line, and the index gives `span t.cove 12 1 11 12 15`), `docs/build.md:335` (column 14 for 12, which fits only a six-space indent; the index gives column 12 for a four-space one) and `docs/build.md:618-623`. That last block placed `macro CALL` at `source/main.cove:1:9`, a `#define` in a `.cove` file, which spec 2.4 now rejects (the line dates from `04a3caab`, before own macros were removed). It also listed the address line before the declaration line, while a rebuilt program printed the order in step 14. Correct: `docs/spec.md:861`, `docs/build.md:94`, `docs/std/libc.md:16` (all `list.cove:84`), `docs/rationale.md:1159, 1169, 1204`, `docs/std/test.md:50, 91`, `docs/build.md:546-547, 585-607, 613-615, 666`. Without a shown source to check against: `docs/build.md:107-109, 282-286, 531`, `docs/editors.md`, `docs/profiling.md:72` and `docs/spec.md:1026`; the `docs/editors.md` strings match the fixtures of `tests/project/test_vscode.sh`, which asserts several of them.

[^notes-items]: NOTES' item 2, **Preprocessor gaps**, describes the state before the supported-C and preprocessor decisions: `#include` in a `.cove` file is now rejected, own macros are rejected, and libclang decides the `#if` lines (`.agents/ssot/supported-c.md`, `.agents/ssot/preprocessor.md`). Item 10 already says its gcc warning is "gone with gcc in the clang-only plan". Item 1's cache bullet still says the cache "misses per module C file", which per-context-header-cache changed to a section per distinct module C file (`.agents/ssot/c-headers.md`, Known gaps). Its other parts still hold.

---

## Implementation Notes

- **`docs/profiling.md:16`**, not in the plan's file table: it said "The container image holds neither perf nor Python", which the runtime image's `python3` and the installed `cove-perf2cpuprofile` made wrong. It now says the image holds the converter and Python 3 but not perf, so a profile is recorded on one's own machine. Committed with the image's documentation.
- **Size:** the code count of the Verification command is 43 (`watch.cpp` 33, `Dockerfile` and `.dockerignore` 10), against the budget's 40; with comment and blank lines, 61 against 80. The code is the plan's Implementation section as written. The estimate's 24 for `watch.cpp` left out what the diff counts besides it: the four lines `pid_t program = …`, `if (program < 0) {`, `report_waiting(status);` and `}`, which move below the `built` block and show as added, the clear-screen line, re-indented under the new `if`, and `wait_for_change`'s changed signature and `return` line.
- **Line numbers:** the `Makefile`'s `install` target is at lines 121-125 on `main` at `2913834c`, not 104-113; nothing else the plan points at had moved.
- **Verification:** before the change, the new `test_watch.sh` failed at its `changed:` comparison. After it, `make` builds with clang-tidy clean, `test_watch.sh` passed 20 times in a row, and `make test` (guarded) reports 526 passed, 0 failed, 1 skipped (simdutf, not installed here). `docker build --target test` ran on a buildx `docker-container` builder capped at 6 CPUs and 8 GB, with the Dockerfile unchanged. Its build stage installed `cove-mcp`, step 6's check passed, and the suite reported 528 passed, 0 failed, 0 skipped. The manual terminal check, `cove build --watch` under `script` followed by an edit, showed the clear-screen sequence, then `changed: source/main.cove` as the first line.
- **Two audit advisories, fixed on request after round 1:**
  - `test_watch.sh`'s header comment is re-wrapped at 120 characters; step 21's insertion had left a 141-character line.
  - The `use`, `span` and `type` examples of `docs/build.md`'s editor index no longer describe three different sources. The `use` example put `sum` at `geo.cove:12:9` and `p` at `main.cove:5:11`, while step 11's `span` put `twice` at `geo.cove:12:1` and step 12's `type` put `Point *p` at `main.cove:5:12`. The section now shows one project, `source/geo.cove` and `source/main.cove` as fragments with `source/calc.h` in prose, and the `span` example is `sum`, with `inline` on the line above it (`span|source/geo.cove|12|9|11|12|14`). The `type` example is `Point p = {1, 2};` (`type|source/main.cove|5|11|source/geo.cove|2|8`). Every shown line, the three `use` lines included, is what this build's `cove check --index` printed for a scratch copy of those files, a check without diagnostics.
