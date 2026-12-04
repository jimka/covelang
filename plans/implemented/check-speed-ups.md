# Check Speed-ups — Implementation Plan

## Overview

Four cheap speed-ups of `cove check`, `cove check --index` and `cove query`, from section 6.3 of [research/incremental-checks.md](research/incremental-checks.md). Every number below was measured again on current `main` (f9626f57, after the clang-only, export-lines and parallel-single-file-build merges), with a release build of its sources.[^measured]

1. **Agents query through a release build.** This repository's [.mcp.json](.mcp.json) names `build/release/cove:build/debug_checked/cove`. Per checkout, [tools/cove_mcp.py](tools/cove_mcp.py) runs the first of them built since the last change under the checkout's `src/`, else the most recently built one, with a note that it is older. A query of std's tests drops from 3.1-3.4 s (debug build) to 0.19-0.21 s, and an outline of a `tests/run` test from 1.3-2.4 s to 0.08 s.
2. **The program is never freed.** `run_program` ([src/main.cpp:1180](src/main.cpp#L1180)) keeps its `Program` until exit, except under AddressSanitizer, whose leak check needs the frees. Freeing it costs 4.4 % of a `check --index` at 37,000 lines and 7.7 % of a query of std's tests.
3. **The index is written with less overhead.** `Indexer::record` ([src/sema/index.cpp:1579](src/sema/index.cpp#L1579)) builds its line without an `ostringstream`, and `Indexer::_sorted` becomes a vector sorted once. The output stays byte-identical. This saves about 2 to 3 % of a check.
4. **A query's two checks run side by side.** `run_query` ([src/main.cpp:1277](src/main.cpp#L1277)) forks one child process per check. Each child writes its error count, held diagnostics and index to a temporary file, which the parent reads after the child ends. A query of a 37,000-line project with tests drops from 0.97-1.12 s to about 0.6-0.7 s. Answers, diagnostics and notes stay exactly as today.

Size budget, hard (the user's): **at most 80 code lines added net in `src/`** (lines that are not blank and not only a comment; lines holding only a brace count), **at most 130 lines in all** with comments and blanks. In `tools/cove_mcp.py`, at most 25 code lines net, 50 in all. Tests and documents are not counted. The estimate is about 64 code lines in `src/` (`main.cpp` about 61: item 2 13, item 4 48; `index.cpp` 2; `cc.h` 1; `cc.cpp` 0, a function moved) and about 105 in all; about 19 code lines and 45 in all in the script.

---

## Architecture Decisions

### What the user decided, and what is a plan choice

The user decided: the four items stay one plan, and the size budget above. Everything else is a plan choice, open to change: the design of each item (they came from the requester's design as proposals), and the scope cuts in Non-Goals, namely leaving out not printing C in `cove check` and per-module result caching. The user has not decided either of those cuts.

### Item 1: a list of builds in `COVE`, the first current one answering

`COVE` may name several relative paths separated by `:`, in order of preference. For a call, `cove_for` takes the checkout holding the call's `path`, as today (`checkout_of`). It runs the first of the checkout's builds whose modification time is not older than the newest file under the checkout's `src/`. When none is that new, it runs the most recently built one, and the answer ends with a note that it is older. When the checkout has none built, the same rule picks among the paths relative to the directory the server started in, with today's `answered by` note.[^item1-why]

| Checkout's builds (mtime) | Newest file under `src/` | Runs | Note |
|---|---|---|---|
| release 20:00, debug 18:00 | 17:00 | release | none |
| release 16:00, debug 18:00 | 17:00 | debug | none |
| release 16:00, debug 15:00 | 17:00 | release, the newer | `note: <release> was built before <src file> changed, so the answer may not be the current compiler's; build it again` |
| none | — | the server's pick, by the same rule | `note: answered by <cove> and its std, as <checkout> has none built` |

A single relative path behaves as today, plus the staleness note. An absolute `COVE`, or a bare command name, behaves exactly as today. The precedent is `cove_for`'s own per-checkout rule ([tools/cove_mcp.py:86](tools/cove_mcp.py#L86)). The `src/` check follows make's rule: a target older than one of its sources is out of date.[^make-rule]

### Item 2: release the program into a global, except under AddressSanitizer

`run_program` makes its `Program` with `std::make_unique` instead of as a local. At the end, outside the sanitized build, it moves the pointer into a file-scope `g_kept_program` with `release()`. Normal exit then flushes the streams and runs the static destructors as it does now, but nothing frees the program.[^item2-shape] The sanitized build (`COVE_ADDRESS_SANITIZER`, from clang's `__has_feature(address_sanitizer)`) frees the program as today, so that the leak check at exit still finds what the program's destructors fail to free.[^lsan] There is no precedent in the repository. Clang does the same: its driver passes `-disable-free` by default, and `llvm::BuryPointer` keeps such objects from the leak checker.

### Item 3: two local changes in `index.cpp`, the format unchanged

`Indexer::record` builds its line with `std::string` `+` and `std::to_string`, as `type_line` and the `span` lines already do in the same file ([src/sema/index.cpp:823](src/sema/index.cpp#L823)). It stores the line with `_lines.try_emplace`. `_sorted` becomes a `std::vector<std::string>`: each of its 30 `insert` calls becomes `push_back`, and `members` sorts it and removes duplicates once, just before printing it. The printed bytes are the same.[^byte-identical] The `scope` loop of `write_index` is not changed.[^scope]

### Item 4: `fork` without `exec`, one child per check, results through a temporary file

After `query_builds`, `run_query` starts every check before it waits for any. For each check it flushes the C streams, makes an empty temporary file with `cove::make_temp_file("query")` and forks. The child runs `send_check`: it calls `run_program` with `Options::index` pointing at its own `ostringstream`, writes the file with `cove::write_file`, then calls `std::exit`. The file holds one line, `<errors> <held bytes>`, then the held diagnostics, then the index.

The parent then takes each check in `query_builds`' order with `take_results`: it waits for the child (`waitpid`), reads and removes the file (`cove::take_log`), and appends the index to the query's one `ostringstream index`. So `answer_query` reads the same text as today, and the rest of `run_query` is unchanged.

The precedent for a child's output through a temporary file is `run_captured` ([src/backend/cc.cpp:507](src/backend/cc.cpp#L507)), which runs pkg-config with `make_temp_file` and `take_log`; `cove test` likewise judges each test from the results file its process writes ([src/project/test_runner.cpp:459](src/project/test_runner.cpp#L459)). The flush before `fork` follows `start_process` ([src/backend/cc.cpp:452](src/backend/cc.cpp#L452)). Forking without `exec` is new.[^fork-why]

- **Order.** The parent waits for and reads the checks in order, so the program's diagnostics still come before the test build's on stderr. A file has no capacity limit, so neither side can wait for the other.[^file-why]
- **Diagnostics reported once.** The parent calls `forget_reported_errors()` once, before the first fork. A forked child starts with the diagnostics state the first check had at that point today.[^diag-state]
- **A child that ends badly.** A child that does not exit with status 0, or whose results are cut short, is an error naming its check and how it ended (`cove::ending_text`): `cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer`. The query then gives no answer and exits with 1. A temporary file or a fork that fails is an error naming the check and `strerror`: `cove: error: cannot start 'cove check --tests': Resource temporarily unavailable`.
- **Exit.** The child ends with `std::exit`, not `_exit`, so that AddressSanitizer's leak check runs in the child.

---

## Internal Structure

`src/main.cpp`, after the includes and before `namespace fs`:

```cpp
// AddressSanitizer checks for leaks at exit, so under it run_program frees its program (see there).
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COVE_ADDRESS_SANITIZER
#endif
#endif
```

Inside the anonymous namespace, just before `run_program`'s doc comment:

```cpp
#ifndef COVE_ADDRESS_SANITIZER
/** The program run_program loaded, which nothing frees: the process's exit takes its memory back at once. */
cove::Program *g_kept_program = nullptr;
#endif
```

`run_program`:

```cpp
int run_program(const Options &opts, const cove::Project *project, const fs::path &start_dir) {
    auto program = std::make_unique<cove::Program>();
    int status = run_loaded(opts, project, start_dir, *program);

    // … the `no index` note, unchanged, with `program->indexed` …

    bool listed = opts.watch_list.empty() || write_watch_list(*program, opts.watch_list);

#ifndef COVE_ADDRESS_SANITIZER
    g_kept_program = program.release();
#endif

    return listed ? status : EXIT_COMPILE_ERROR;
}
```

`QueryBuild` keeps `command`, `held`, `errors` and `indexed`, and gains, after `indexed`:

```cpp
    /** Its child process, which runs the check (send_check). */
    pid_t pid = -1;

    /** The temporary file the child writes its results to, which take_results reads and removes. */
    std::string results;
```

The two new functions, after `QueryBuild` and before `run_query`:

```cpp
[[noreturn]] void send_check(Options opts, const cove::Project *project, const fs::path &start_dir,
                             const std::string &path) {
    std::ostringstream index;
    opts.index = &index;
    int before = cove::error_count();
    run_program(opts, project, start_dir);
    std::string held = cove::take_held_diagnostics();
    std::string results = std::to_string(cove::error_count() - before) + ' ' + std::to_string(held.size()) + '\n' +
                          held + index.str();

    std::exit(cove::write_file(path, results) ? 0 : EXIT_COMPILE_ERROR);
}

/** @returns whether the child exited with 0 and its results are whole; `status` is waitpid's. */
bool take_results(QueryBuild &build, std::ostream &index, int &status) {
    // waitpid, then status == 0; results = cove::take_log(build.results);
    // newline = results.find('\n'); parse "<errors> <held>" from results.substr(0, newline) with an istringstream
    // into build.errors and a size_t held; false when any of these fails or fewer than `held` bytes follow the line;
    // build.held = the `held` bytes after the line; build.indexed = whether bytes follow them;
    // index << std::string_view(results).substr(newline + 1 + held); true
}
```

The middle of `run_query`, from `cove::set_diagnostics_quiet(true);` up to the existing `std::vector<std::string> checks;`. The declarations `std::ostringstream index;` and `std::vector<QueryBuild> builds;` at the top stay; `opts.index = &index;` goes.

```cpp
    cove::set_diagnostics_quiet(true);
    std::vector<bool> tests_builds = query_builds(project);

    // What query_builds' walk reported is reported again by the test build that repeats it.
    cove::take_held_diagnostics();
    cove::forget_reported_errors();
    opts.command = "check";

    // Side by side, each in a process of its own, which keeps its program and its diagnostics' state to itself.
    for (bool tests : tests_builds) {
        std::fflush(nullptr);
        QueryBuild &build = builds.emplace_back(
            QueryBuild{.command = check_command(query, tests), .results = cove::make_temp_file("query")});
        opts.tests = tests;
        build.pid = build.results.empty() ? -1 : fork();

        if (build.pid == 0) {
            send_check(opts, project, start_dir, build.results);
        }

        if (build.pid < 0) {
            cove::set_diagnostics_quiet(false);
            cove::error_general("cannot start '" + build.command + "': " + std::strerror(errno));

            return EXIT_COMPILE_ERROR;
        }
    }

    cove::set_diagnostics_quiet(false);

    for (QueryBuild &build : builds) {
        int status = 0;

        if (!take_results(build, index, status)) {
            cove::error_general("'" + build.command + "' ended with " + cove::ending_text(status) +
                                " before it sent its results, so there is no answer");

            return EXIT_COMPILE_ERROR;
        }
    }
```

The flush comes before `make_temp_file`, so that `errno` is the one `mkstemp` or `fork` set. `index.str()` and `build.indexed` keep their uses after this block unchanged.

`tools/cove_mcp.py`:

```python
START: str = os.getcwd()   # where relative coves are taken from when the call's checkout has none built


def coves() -> list[str]:  # $COVE split at ':', empty entries dropped


def newest_source(root: str) -> tuple[float, str]:
    # the newest file under root/src (os.walk): its mtime and path, or (0.0, "") when there is none


def pick(root: str) -> tuple[Optional[str], str]:
    # built = [join(root, c) for c in coves()] that os.access(X_OK);
    # current = those with getmtime >= newest_source(root)[0];
    # current[0] with "" if any; None with "" if nothing is built;
    # else max(built, key=getmtime) with the 'was built before' note


def cove_for(path: str) -> tuple[str, str]:
    # unless coves() is not empty and every entry is relative with a '/': return COVE, "" as today
    # checkout = checkout_of(path); own, note = pick(checkout) when there is one; return own, note when built
    # server, note = pick(START); server = server or join(START, coves()[0])
    # return server, note + the 'answered by' note when checkout is not None
```

---

## Ordered Implementation Steps

1. **`src/sema/index.cpp`: byte-identical index (item 3).** Before editing, save a reference. In scratch copies of `tests/std` and `tests/project/fixture`, and in the g160 project of the [measurements addendum](#addendum-measurements), run the main tree's `build/release/cove check --index` and `check --tests --index` into `before/*.index`. Then:
    - In `record` (line 1579), replace the `std::ostringstream line` block (lines 1592-1595) with one `std::string line = std::string(role) + '\t' + … + '\n';`, keeping the field order. Use `std::to_string` for `at.line`, `at.col` and `name.name.size()`, and `std::string(access)`. Store it with `_lines.try_emplace(at.offset, std::move(line));`.
    - Change `std::set<std::string> _sorted;` (line 1619) to `std::vector<std::string> _sorted;`. Its comment (line 1618) says it is sorted and made unique by `members`.
    - Turn every `_sorted.insert(` into `_sorted.push_back(` (30 sites).
    - In `members`, just before `for (const std::string &line : _sorted)` (line 150), add `std::ranges::sort(_sorted);` and `_sorted.erase(std::ranges::unique(_sorted).begin(), _sorted.end());`.
    - Remove `#include <sstream>` (line 14): nothing else in the file uses a string stream. Keep `<set>`, which `VALUE_KINDS` uses.

    Check: `grep -n 'ostringstream\|_sorted.insert\|<sstream>' src/sema/index.cpp` prints nothing. After `make PROFILE=release`, every `cmp before/X after/X` of the same commands is silent.

2. **`src/main.cpp`: keep the program (item 2).** Add `#include <memory>` to the includes and the `COVE_ADDRESS_SANITIZER` block after them. Add `g_kept_program` in the anonymous namespace before `run_program` (line 1179). Rewrite `run_program` (lines 1180-1193) as shown in Internal Structure. Extend its doc comment: the program is not freed, as exit takes its memory back faster than its destructors would, except under AddressSanitizer, whose leak check at exit would otherwise miss what those destructors fail to free. Check: `make` builds with clang-tidy clean. `grep -n 'g_kept_program' src/main.cpp` shows the declaration and the one assignment, both inside `#ifndef COVE_ADDRESS_SANITIZER`.

3. **`src/backend/cc.cpp` and `cc.h`: share `make_temp_file`.** Move `make_temp_file` (cc.cpp lines 120-132, with its doc comment) out of the anonymous namespace, below its end (line 417), before `exit_status`. Its only caller, `run_captured` (line 507), is outside the namespace. Declare it in `cc.h` before `take_log` (line 77), with the doc comment it has. Check: `grep -n 'make_temp_file' src/backend/cc.h` prints the declaration; `make` builds.

4. **`src/main.cpp`: the query's checks side by side (item 4).**
    - Add `#include <cerrno>`, `<cstdio>`, `<cstring>` and `<sys/wait.h>`.
    - Add `pid` and `results` to `QueryBuild` (lines 1254-1267) as shown.
    - Add `send_check` and `take_results` before `run_query`'s doc comment (line 1269), each with a doc comment naming its part of the exchange: the line `<errors> <held bytes>`, the held text, the index; the wait before the read; the file removed.
    - Rewrite the middle of `run_query` (lines 1288-1305) as shown. Drop `opts.index = &index;` (line 1294) and the comment "An error is reported once per place, so each check forgets the first's, to report and count its own." (line 1296).
    - Update the comment of `errors_before` in `run_loaded` (line 1063) to "the walk of a query's query_builds may have counted some".
    - Update `run_query`'s doc comment (lines 1269-1276): the checks run side by side, each in a child process, and their results are read in order.

    Check: `grep -n 'forget_reported_errors' src/main.cpp` prints exactly one line, in `run_query` before the loop that starts the checks. `grep -n 'opts.index = &index' src/main.cpp` prints only `send_check`'s line. `make` builds clean.

5. **`tests/project/test_query.sh`: a check that dies.** After line 410, the end of the `--unsaved` garbage case and before the `cove-mcp` block, add case 4 of [Expected Behaviour](#expected-behaviour). The check's pkg-config run kills the check's process, which is the query's child.

    ```sh
    # A check whose process dies gives no answer, and the error names it and how it ended.
    mkdir -p killed/source
    printf '[project]\nname = "killed"\n' >killed/cove.project
    printf 'import c "stdio.h" pkg "fake";\n\nint main() {\n    return 0;\n}\n' >killed/source/main.cove
    printf '#!/bin/sh\nkill -KILL $PPID\n' >killed/killer
    chmod +x killed/killer
    cd killed
    PKG_CONFIG=./killer fails "cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer" \
        q def main
    [ "$status" -eq 1 ]
    [ -z "$(PKG_CONFIG=./killer "$COVE" query def main 2>/dev/null)" ]
    cd ..
    rm -r killed
    ```

    Check: the test passes under the debug and the release build, run one test at a time in a fixture copy as `tests/run.sh` runs it. Before step 4 it fails: the whole query is killed.

6. **`tools/cove_mcp.py`: the first current build (item 1).** Add `START`, `coves`, `newest_source` and `pick` after `checkout_of` (line 71), and rewrite `cove_for` (lines 86-103) as sketched, with Google-style docstrings as the file's other functions have. Keep `cove_path` and `COVE` for an absolute or bare `COVE`. The module docstring does not mention the variable and stays. Check: `python3 -m py_compile tools/cove_mcp.py`, and the existing MCP part of `test_query.sh` still passes, unchanged.

7. **`tests/project/test_query.sh`: the MCP rule.** After line 492, the last `prints` of the checkout block, before its `fi`, add cases 9 to 11 of Expected Behaviour:

    ```sh
        # Of several relative coves, the checkout's first built since its last change under src/ answers, else the
        # newest, with a note that it is older.
        for name in old new; do
            printf '#!/bin/sh\necho %s\nexec "%s" "$@"\n' "$name" "$COVE" >checkout/bin/$name
            chmod +x checkout/bin/$name
        done
        touch -d '2000-01-01 00:00' checkout/bin/old
        touch -d '2000-01-03 00:00' checkout/bin/new
        answer() {
            call cove_callers "{\"subject\":\"twice\",\"path\":\"$here/checkout/one.cove\"}" |
                (cd server && COVE=bin/old:bin/new timeout 120 python3 "$repo/tools/cove_mcp.py") |
                python3 -c 'import json, sys; print(json.loads(sys.stdin.readline())["result"]["content"][0]["text"], end="")'
        }
        prints 'old
    one.cove:5:5: function main: calls on line 6' answer
        mkdir checkout/src
        touch -d '2000-01-02 00:00' checkout/src/x.cpp
        prints 'new
    one.cove:5:5: function main: calls on line 6' answer
        touch checkout/src/x.cpp
        prints "new
    one.cove:5:5: function main: calls on line 6
    note: $here/checkout/bin/new was built before $here/checkout/src/x.cpp changed, so the answer may not be the current compiler's; build it again" answer
    ```

    Check: `test_query.sh` passes.

8. **`.mcp.json`.** Set `"env": {"COVE": "build/release/cove:build/debug_checked/cove"}`. Check: `python3 -c 'import json; json.load(open(".mcp.json"))'`.

9. **Documents.** Make the changes of [Documentation Impact](#documentation-impact). Check: `grep -n 'debug_checked/cove' CLAUDE.md .mcp.json docs/build.md .agents/ssot/agent-queries.md` shows only the new list and the `make` line of CLAUDE.md's Building section (line 15). `grep -n 'one after the other' ARCHITECTURE.md` finds nothing about the query's checks.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/main.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `tools/cove_mcp.py` |
| Modify | `.mcp.json` |
| Modify | `tests/project/test_query.sh` |
| Modify | `CLAUDE.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/agent-queries.md` |

---

## Expected Behaviour

Queries (item 4). Cases 1 to 3 and 5 are existing tests of `test_query.sh`, which must pass unchanged.

1. A project with `source/main.cove` and a test file, both clean: `cove query refs twice` prints the same lines as before the change, and nothing on stderr. Unit-testable (existing).
2. A test build with one error: stderr is the program's `cove check` stderr followed by the test build's `cove check --tests` stderr, in that order. After the answer comes `note: 'cove check --tests' found 1 error, shown on stderr, so answers may be incomplete`. Unit-testable (existing, lines 380-384).
3. Both builds stop before name resolution: each build's held diagnostics are the output, program first. Exit status 1. Unit-testable (existing, lines 400-406).
4. A check whose process is killed (`PKG_CONFIG=./killer`, a pkg-config that kills its parent): stderr holds `cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer`, nothing is on stdout, and the status is 1. Unit-testable (step 5).
5. A single file (`cove query def twice one.cove`): one check, answered as today. Unit-testable (existing).
6. Under the debug build, a query runs AddressSanitizer's leak check in each child. A leak there is printed on stderr, and the query fails with `ended with exit status 23`. Manual: add `new int(1);` in `run_loaded` in a scratch build, run a query, see the report, then revert.
7. No temporary file `cove-query-*` is left in the temporary directory after a query, whether it answers or a child is killed. Manual: `ls /tmp/cove-query-*` after cases 1 and 4.

Program (item 2):

8. The release build's `cove check`, `check --index`, `build`, `test` and `query` print and exit as before. The debug build still frees the program, and `make test` (its leak check included) passes. Manual (timing) plus the whole suite.

MCP (item 1), with `COVE=bin/old:bin/new` and a scratch checkout. Unit-testable (step 7).

9. No `src/` under the checkout: `bin/old` answers, the first in the list, with no note.
10. `src/x.cpp` changed after `old` was built but before `new`: `bin/new` answers, with no note.
11. `src/x.cpp` changed after both were built: `bin/new`, the newer, answers, and the answer ends with `note: <checkout>/bin/new was built before <checkout>/src/x.cpp changed, so the answer may not be the current compiler's; build it again`.
12. The checkout has neither built: the server's pick answers, with `note: answered by <server cove> and its std, as <checkout> has none built`, as today. Unit-testable (existing, line 489).

Index (item 3):

13. `cove check --index` and `check --tests --index` print byte for byte what the main tree's release build prints, for `tests/std`, `tests/project/fixture` and g160. Manual (`cmp`, step 1).

---

## Verification

- `make` and `make PROFILE=release` build with the clang-tidy gate. Then run `make test` through the guarded test run (the memory note on guarded runs), under the debug build.
- Step 1's `cmp` of the indexes, before against after, on the three projects.
- Size in `src/`: `git -C <worktree> diff main -- src | grep -E '^[+-][^+-]' | grep -vE '^[+-][[:space:]]*($|//|/\*|\*)' | cut -c1 | sort | uniq -c` gives at most 80 more `+` than `-` lines. `git -C <worktree> diff --numstat main -- src` gives at most 130 lines added net.
- Size in the script: count code lines (not blank, not a `#` comment, not in a docstring) of main's and the worktree's `tools/cove_mcp.py` with the counter below; the difference is at most 25. `git diff --numstat main -- tools/cove_mcp.py` gives at most 50 added net.

    ```sh
    python3 - FILE <<'PY'
    import sys, tokenize
    skip = {tokenize.COMMENT, tokenize.NL, tokenize.NEWLINE, tokenize.INDENT, tokenize.DEDENT, tokenize.ENDMARKER}
    lines = set()
    for tok in tokenize.generate_tokens(open(sys.argv[1]).readline):
        if tok.type not in skip and not (tok.type == tokenize.STRING and tok.line.lstrip().startswith('"""')):
            lines.update(range(tok.start[0], tok.end[0] + 1))
    print(len(lines))
    PY
    ```

    On main it prints 121.

- Timing, with the release builds before (main tree) and after (worktree), using the commands of the [addendum](#addendum-measurements), three runs after a warm-up, before and after interleaved, since this machine's times drift by up to 20 % between sessions. Record the numbers in the plan's Implementation Notes. Expected, about:

    | Command | Before | After |
    |---|---|---|
    | g160 `query refs f0` | 0.97-1.12 s | 0.6-0.7 s |
    | g160 `check --index` | 0.46-0.48 s | 0.43-0.45 s |
    | std's tests `query refs Vec` | 0.19-0.21 s | 0.17-0.19 s |

- The MCP server by hand from the main tree: with both builds present and current, a `cove_refs` call on `tests/std` answers in about 0.2 s with no note. After `touch src/main.cpp`, the answer ends with the `was built before` note.

---

## Documentation Impact

No spec, tour, rationale, from-c, README or std page changes: nothing in the language or its output changes.

- **`CLAUDE.md`, Querying Cove code (line 25).** Replace the first sentence with: "`.mcp.json` registers `cove-mcp` (`tools/cove_mcp.py`) over `build/release/cove`, then `build/debug_checked/cove`: of a checkout's builds, the first built since the last change under its `src/` answers, else the most recently built, with a note that it is older than its sources. A release build answers a query of std in about 0.2 s and the debug build in about 3, so run `make PROFILE=release` in the checkout you query, and again after changing `src/`." In the last sentence, change "once `make` has built it there" to "once `make PROFILE=release` or `make` has built one there".
- **`docs/build.md`, Queries (line 518).** After "…and answers from both indexes ([The editor index](#the-editor-index))", add: "The two checks run side by side, each in a process of its own, so a query takes about as long as the longer one."
- **`docs/build.md`, For AI agents (line 621).** Replace the sentences from "A relative `COVE` with a `/`" to the end of the paragraph with: "A relative `COVE` with a `/`, as `build/release/cove`, names a cove in each checkout, and several, separated by `:`, name several in order of preference, as this repository's `build/release/cove:build/debug_checked/cove`. A call runs one of the checkout that holds its `path`, the nearest directory at or above it with a `.git` entry, so that a git worktree's answers come from its own compiler and std. It runs the first built since the last change of a file under the checkout's `src/`, else the most recently built, and then the answer ends with `note: /home/u/cove/build/release/cove was built before /home/u/cove/src/main.cpp changed, so the answer may not be the current compiler's; build it again`. When the checkout has none built, the same rule picks among those relative to where the server started, and the answer ends with `note: answered by /home/u/cove/build/release/cove and its std, as /home/u/cove/.worktrees/x has none built`."
- **`ARCHITECTURE.md`, item 7 (line 11).**
    - After "so that `run_program`, a wrapper of `run_loaded`, writes there the files the run read or looked for (`write_watch_list`: …);", say that `run_program` keeps its `Program` until exit (`g_kept_program`) except under AddressSanitizer (`COVE_ADDRESS_SANITIZER`), where it frees it for the leak check.
    - In the `cove query` sentence, replace "one after the other with `Options::index` pointing at one string and" with "side by side, each in a child process `fork` makes without `exec`, with", and replace "`run_program` comparing the error count with its own `errors_before` so that the first check's errors do not stop the second, and `forget_reported_errors` clearing `g_reported`, which keys an error by its file's path, offset and message, before each check, so that the second check reports and counts the errors the first did;" with a description of the exchange. It covers: `send_check`, which runs `run_program` with `Options::index` at its own string and writes `<errors> <held bytes>`, the held text and the index to the temporary file `make_temp_file` made before the fork, then ends with `std::exit`; `take_results`, which waits for each child in order, reads and removes its file (`take_log`) and appends its index to the one string `answer_query` reads; a child that did not exit with 0 after writing whole results being an error naming its check and `ending_text`; `run_program` comparing the error count with its own `errors_before`, so that what `query_builds`' walk counted does not stop a check; and `forget_reported_errors`, clearing `g_reported`, which keys an error by its file's path, offset and message, called once before the first fork, so that the test build reports again what `query_builds`' walk did.
    - In the `tools/cove_mcp.py` sentence, replace "(a relative `COVE` resolved in `checkout_of` the call's `path`, else the server's own with a note)" with "(the relative paths of `COVE`, separated by `:`, resolved in `checkout_of` the call's `path`, the first built since the newest file under that checkout's `src/` (`newest_source`), else the newest with a note, by `pick`; else the server's own by the same rule, with a note)".
    - Item 3 needs no change of item 9: the index's lines and their order stay as described.
- **`.agents/ssot/agent-queries.md`.**
    - Under Decisions, add: "- 2026-12-03, user decision (kept 2026-12-04): four cheap speed-ups of `cove check`, `--index` and `cove query` in one plan (check-speed-ups), with a hard size budget of 80 code lines in `src/` and 25 in `tools/cove_mcp.py`. The items themselves (this repository's agents on a release build, the program not freed at exit, a faster index writer, a query's two checks side by side) are plan choices from the requester's design."
    - In the Plan choices paragraph (line 15), replace "this repository's `.mcp.json` running the script and `build/debug_checked/cove` of the checkout" with "this repository's `.mcp.json` running the script over `build/release/cove:build/debug_checked/cove` of the checkout (since check-speed-ups)".
    - Add a paragraph: "From the check-speed-ups plan (2026-12-04): a query's checks run side by side, each in a child process `fork` makes without `exec`, which writes its error count, held diagnostics and index to a temporary file the parent reads in order once the child has ended; a child that ends otherwise than with 0 after writing them is an error naming its check and how it ended, and the query gives no answer; no command frees its program, except under AddressSanitizer, whose leak check needs the frees; `COVE` may name several relative builds separated by `:`, the first built since the last change under the checkout's `src/` answering, else the newest, with a note. Left out as scope choices, not the user's: not printing C in `cove check`, and per-module result caching."
    - Under Known gaps, replace the last bullet ("Two checks per query take twice a check's time, …") with: "- A query takes about its longer check's time plus the answer, 0.6 to 0.7 s at 37,000 lines in a release build, and ten or more times that under the debug build's sanitizers; it holds both checks' programs at once." Then add: "- The two checks of a query print what pkg-config writes on stderr as they run, so with packages that have no table the two checks' pkg-config warnings may come in either order."

---

## Potential Challenges

- **clang-tidy on the global.** `g_kept_program` and its one assignment are both inside `#ifndef COVE_ADDRESS_SANITIZER`, so the sanitized build has no unused variable. In the release build the variable is assigned, which counts as a use, and the analyzer sees the program escape rather than leak.
- **`-Wundef`.** The Makefile passes it, so `__has_feature` is tested only inside `#if defined(__has_feature)`.[^lsan]
- **Locals at `std::exit`.** `send_check`'s strings are still on its stack when it calls `std::exit`. LeakSanitizer scans the stack, so they count as reachable, not leaked. If the debug build reports them anyway, put the body before `std::exit` in a block of its own so that they are destroyed first.
- **A fork that fails.** Checks already started run to their end and leave their temporary files behind, as the parent has returned. This needs a process limit or no memory; the error says which.
- **Memory.** A query now holds both programs at once: about 195 + 210 MB at 37,000 lines in the release build, against 226 MB before, and about twice the debug build's 580 MB under the sanitizers.

---

## Critical Files

- [src/main.cpp:1061-1352](src/main.cpp#L1061): `run_loaded`, `run_program`, `query_builds`, `check_command`, `QueryBuild`, `run_query`.
- [src/backend/cc.cpp:120-132](src/backend/cc.cpp#L120) `make_temp_file`, [:492](src/backend/cc.cpp#L492) `take_log` and [:507](src/backend/cc.cpp#L507) `run_captured`, the precedent for a child's output through a temporary file; [:441](src/backend/cc.cpp#L441) `start_process`, the precedent for `fflush` before `fork`; [:427](src/backend/cc.cpp#L427) `ending_text`.
- [src/support/diag.cpp:161-171](src/support/diag.cpp#L161): the quiet mode, `forget_reported_errors` and `take_held_diagnostics`; `g_reported` and the other globals at lines 20-51.
- [src/support/source.h:112](src/support/source.h#L112): `write_file`.
- [src/sema/index.cpp](src/sema/index.cpp): `Indexer::members` (123), `type_line` (823), `record` (1579), `_lines` and `_sorted` (1616-1619).
- [tools/cove_mcp.py:54-103](tools/cove_mcp.py#L54): `cove_path`, `checkout_of`, `cove_for`.
- [tests/project/test_query.sh:371-493](tests/project/test_query.sh#L371): the stderr-order tests and the MCP checkout tests; [tests/project/test_pkg_config.sh](tests/project/test_pkg_config.sh) for `PKG_CONFIG` in a test.
- [research/incremental-checks.md](research/incremental-checks.md), sections 2, 3 and 6.3.

---

## Non-Goals

- **The header cache's load and format.** It is 37 % of a query of std's tests and has its own plan, [plans/per-context-header-cache.md](plans/per-context-header-cache.md). This plan does not touch `src/sema/c_headers.cpp`.
- **Not printing C in `cove check`, and per-module result caching.** Scope choices of this plan, not the user's decisions. research/incremental-checks.md (section 6.3, section 7) and research/lowered-c-tree.md weigh them, and the user has decided neither.
- **The VS Code extension's two checks after a save.** They still run one after the other (`editors/vscode/check.js`). Starting both at once is a change to the extension, not to cove.
- **Speeding up a single check.** Item 4 does nothing for std's tests or a single file, which have one build; items 2 and 3 are what they gain.
- **`answer_query`'s parse of the index** (8.2 % of a two-build query). Nothing measured points to a cheap fix.
- **`COVE_WATCH_LIST` in a query.** `--watch` does not take `query`. A variable set by hand makes both children write the list, the later one winning, as the second check won before.

---

## Addendum: Measurements

Binaries: `/home/jika/cpp/covelang/build/release/cove`, built on 2026-12-04 at 20:10 from f9626f57's sources (`make -n PROFILE=release` reports it up to date), and `build/debug_checked/cove` of 19:57 the same day, also current. The release executable has no section headers, so `perf` cannot name its functions; the profiles come from the same objects (`build/release/src/*.o`) linked again into a scratch executable, whose times match within noise. WSL2 with 24 cores and 15 GB. `perf` is `/usr/lib/linux-tools-6.8.0-151/perf`, sampling user space only (`perf_event_paranoid` is 2). Caches were warm, and each time comes after one warm-up run; times drifted by up to 20 % between sessions (g160 `check --index` 0.46 s in one, 0.58-0.60 s in another).

Projects:

- `std`: a copy of `tests/std`, importing all of `lib/std`. It has no `source/main.cove`, so a query runs only the test build. Its index is 2.3 MB in 23,877 lines.
- `generics`: a copy of `tests/run/generics`, a single file with three imported files.
- `g160` and `g40`: generated by the script below, 160 and 40 chained modules (37,451 and 9,371 lines), with a `source/main.cove` and one test file, so that a query runs both builds. The g160 index is 6.7 MB in 102,436 lines, including 974 `scope` lines.

```sh
# gen.py ROOT N
python3 gen.py g160 160 && python3 gen.py g40 40
```

```python
import os, sys
root, n = sys.argv[1], int(sys.argv[2])
os.makedirs(f"{root}/source/gen", exist_ok=True)
open(f"{root}/cove.project", "w").write('[project]\nname = "g"\n')
for i in range(n):
    L = ["import std::io;"] + ([f"import gen::m{i-1};"] if i > 0 else [])
    L += ["", f"struct S{i} {{", "    int a;", "    int b;", "    int c;", "}", "", f"impl S{i} {{"]
    for k in range(3):
        L += [f"    int get{k}() const {{", f"        int total = self.a + {k};", "",
              "        for (int j = 0; j < self.b; j++) {", "            total += j * self.c;", "        }", "",
              "        return total;", "    }", ""]
    L += ["}", ""]
    for k in range(12):
        L += [f"int f{k}(int x) {{", f"    S{i} s = {{ x, {k}, 2 }};", "    int sum = 0;", "",
              "    for (int j = 0; j < x; j++) {", f"        sum += s.get{k % 3}();", "        if (sum > 1000) {",
              "            sum -= 1000;", "        }", "    }", "", f'    io::printf("m{i} f{k} %d\\n", sum);', "",
              f"    return sum + m{i-1}::f{k}(x - 1);" if i > 0 else "    return sum;", "}", ""]
    open(f"{root}/source/gen/m{i}.cove", "w").write("\n".join(L) + "\n")
open(f"{root}/source/main.cove", "w").write(
    f"import gen::m{n-1};\n\nint main() {{\n    return m{n-1}::f0(3) > 0 ? 0 : 1;\n}}\n")
open(f"{root}/source/main_test.cove", "w").write(
    f"import gen::m{n-1};\nimport std::test;\n\n[[test]]\nvoid test_f0() {{\n    test::check(m{n-1}::f0(1) >= 0);\n}}\n")
```

Wall clock (`/usr/bin/time -f '%e s %M KB'`):

| Project | Command | Time | Peak memory |
|---|---|---|---|
| std | `query refs Vec`, release | 0.19-0.21 s | 130 MB |
| std | `query refs Vec`, debug | 3.06-3.39 s | 584 MB |
| std | `check --tests --index`, release | 0.19-0.24 s | 125 MB |
| generics | `query outline main.cove main.cove`, release | 0.08 s | 94 MB |
| generics | the same, debug | 1.30-2.44 s | 572 MB |
| g160 | `check` | 0.37 s | 194 MB |
| g160 | `check --index` | 0.46-0.48 s | 197 MB |
| g160 | `check --tests --index` | 0.50-0.53 s | 208 MB |
| g160 | `query refs f0` | 0.97-1.12 s | 226 MB |
| g160 | both `--index` checks at once (`a & b & wait`) | 0.55-0.60 s | |
| g160 | the same, one after the other | 0.97-1.06 s | |
| g40 | `query refs f0` | 0.30 s | 133 MB |
| g40 | both checks at once | 0.19-0.23 s | |

Writing, reading and removing a 6.7 MB temporary file in `/tmp` (ext4 here) takes about 3 ms.

Profiles:

```sh
perf record -e task-clock:u -c 50000 --call-graph dwarf,16384 --user-callchains -o g160.perf cove check --index >/dev/null
perf script -i g160.perf -F ip,sym > g160.txt
```

The std query was sampled every 20 µs and the g160 query every 250 µs. Each sample is given to the outermost function on its stack that is one of `generate_c`'s stages (`cove::lex_module`, `cove::CReader::read`, `cove::parse_module_bodies`, `cove::resolve_names`, `cove::check_types`, `cove::write_index`, `cove::emit_program`, `cove::Program::~Program`, `cove::answer_query`, …). libclang parses on threads of its own (`llvm::CrashRecoveryContext::RunSafely` under `clone3`), which it starts and joins inside each call, so the samples of a cold header cache land outside every stage; these runs had a warm cache.

| Stage | g160 `check --index` (9,121 samples) | std `query refs Vec` (11,055) | g160 `query refs f0` (3,769) |
|---|---|---|---|
| Print C (`emit_program`) | 33.3 % | 12.2 % | 30.9 % |
| Write the index | 19.6 % | 11.8 % | 16.6 % |
| Type check | 10.5 % | 6.0 % | 9.4 % |
| C headers (cache hit) | 9.1 % | 37.4 % | 9.3 % |
| Parse bodies | 6.9 % | 3.5 % | 6.6 % |
| Resolve | 5.4 % | 2.8 % | 5.1 % |
| `Program::~Program` | 4.4 % | 7.7 % | 3.7 % |
| Lex | 4.1 % | 2.4 % | 3.8 % |
| `answer_query` | | 6.5 % | 8.2 % |
| Unused imports | 1.7 % | 0.7 % | 1.6 % |

Inside `write_index`, by the library code below the innermost `cove::` frame (`record` is inlined into its callers):

| Part | g160 `check --index` | std query | g160 query |
|---|---|---|---|
| `set<string>` inserts (`_sorted`, `_docs`) | 2.6 % | 2.3 % | 2.5 % |
| Stream `<<` (`record`'s line and the writes to the output) | 2.7 % | 1.3 % | 1.7 % |
| `ostringstream` construction, destruction and `str()` | 0.8 % | 0.9 % | 1.1 % |
| `_lines` map inserts | 0.6 % | 0.5 % | 0.5 % |
| The rest: traversal, targets, `describe_type`, concatenation | 13.0 % | 7.0 % | 10.8 % |

---

## Notes

[^measured]: All numbers are in [Addendum: Measurements](#addendum-measurements). Against the old plan's numbers from 07d5e57f, a release `check --index` of g160 is unchanged (0.46 s), a query of std's tests is slightly slower (0.19-0.21 s against 0.17-0.18 s) and the debug build's query of std's tests is slower (3.1-3.4 s against the research's 3.0 s). The stage shares moved by under two points, so each item still pays for its lines: item 1 is 15 times faster for agents, item 2 removes 4 to 8 %, item 3 2 to 3 % for about 2 code lines, item 4 about 40 % of a two-build query. The clang-only merge removed the C compiler's probe and enum processes, so a check now starts no process unless a package without a `[pkg.<name>]` table runs pkg-config.

[^item1-why]: A single `COVE=build/release/cove` would leave most worktrees without a release build. Implementers run `make`, the debug build, and a release build of a whole worktree takes minutes. Those worktrees would fall back to the main tree's compiler and its `lib/std`, so a worktree that changes std would get answers about main's std, which is worse than today. With the list, a worktree's own debug build answers, as today, and the release build answers wherever it is current. The server does not run `make` itself: a query would then wait minutes, or fail midway through an edit that does not compile.

[^make-rule]: The Makefile rebuilds `build/<profile>/cove` when an object is older than its `.cpp` or a header the `.d` files list, all under `src/`. "Not older than every file under `src/`" therefore says current exactly when make would do nothing, in practice. The exceptions are a deleted source file and a changed system or libclang header, which make does not count either. `std` needs no check: every build reads the checkout's `lib/` live through `build/lib/cove`, which `library_dirs` finds beside the executable ([src/modules/module_graph.cpp:719](src/modules/module_graph.cpp#L719)). The walk of `src/`, about 80 files, takes about a millisecond.

[^item2-shape]: With item 4, every process calls `run_program` at most once: `main` for a command, or a query's child for its check. The global therefore holds one program. Ending the process with `_exit` instead would skip the leak check, and calling `std::exit` inside `run_program` would end a query's child before it writes its results. Nothing in `Program` has a destructor with an effect outside memory: it owns no libclang handle and no file. `CReader`, which owns libclang's translation units through `HeaderReader` (whose destructor disposes of the question unit and its preamble), is a local of `generate_c` ([src/main.cpp:625](src/main.cpp#L625)) and of `check_unloaded_files`, and is still destroyed when they return.

[^lsan]: LeakSanitizer reports only memory that nothing points to at exit. A program kept in a global is reachable, so it is never reported. But a member that its destructor forgets to free would then go unreported too, and that is what the debug build's leak check finds today. Freeing under AddressSanitizer keeps that check as it is. The Makefile compiles with `clang++` (18.1.3 here); neither it nor `clang++-20` defines `__SANITIZE_ADDRESS__` (checked with `-fsanitize=address -dM -E`), so `__has_feature` is the test.

[^byte-identical]: `std::set<std::string>` iterates in `operator<` order with each line once. `std::ranges::sort` with the same `operator<`, followed by `unique`, gives the same sequence. `operator<<` of a `uint32_t` or `size_t` writes the same digits as `std::to_string`. `try_emplace` keeps the first record for a place, as `emplace` did, but builds no node for a place that already has one. The profile puts the `ostringstream`'s own overhead at 0.8 to 1.1 % and its `<<` at part of 1.3 to 2.7 %, and the set inserts at 2.3 to 2.6 %. Sorting the vector still compares strings, so the estimate is to save most of the first share and about half of the second. The rest of the index's cost is its traversal and its target strings, which have no cheap fix.

[^scope]: The research called the `scope` lines quadratic in the module count. The loop is quadratic: `impl_in_scope` is called for every pair of modules, and each call looks at one module's imports. At 160 modules it does not show in the profile, and at 480 it would be about 230,000 short calls, a few milliseconds of a 1.2 s check. It is left as it is.

[^fork-why]: The search for a precedent found `--watch`, which runs a new cove per run with `start_process` and `exec` ([src/project/watch.cpp:110](src/project/watch.cpp#L110)), and `cove test`, which runs the built test executable. Neither fits: exec'ing `/proc/self/exe check --index` would need the `--unsaved` text sent again on each child's stdin, and the error count, which the notes print exactly, and the held diagnostics passed back in a format of their own. A child forked after `read_unsaved` and `query_builds` already holds the parsed options, the unsaved texts and the quiet mode. Nothing calls libclang before the fork: `main` and `run_project` reach `run_query` without it, and libclang's own threads are started and joined inside each of its calls, all in the children. So forking is safe. Threads are not an option: the globals of `diag.cpp` and the current directory are shared (research section 3).

[^file-why]: A pipe was the first design. It needs `pipe2` with `O_CLOEXEC`, so that a pkg-config a child starts does not hold the write end, a read loop that retries on `EINTR`, and the rule to read each pipe to its end before waiting, since a 7 MB index fills a 64 KiB pipe and the child would wait forever. A temporary file needs none of these, reuses `make_temp_file`, `write_file` and `take_log`, and costs about 3 ms for g160's index.

[^diag-state]: Today the program's check starts after `query_builds`, `take_held_diagnostics` and `forget_reported_errors`. The test build starts after the same calls, plus whatever the program's check left in `g_counted`, `g_stopping` and the error count. Only `stopping_error` reads those, for the `no index` note of `--index` on stdout, which a query never prints. Every count `run_query` and `run_loaded` use is a difference from the count at the check's start. So each child gives exactly the diagnostics, counts and index its check gave in sequence. Each build keeps its caches in a directory of its own (`build/<profile>/c`, `build/<profile>-test/c` and their `unloaded` directories), so the two children write no file in common.

## Implementation Notes

1. Step 1's `cmp` compared the indexes with the checkout's path normalized: an index names std's files by their absolute path under the compiler's `build/lib/cove`, which differs between the main tree and the worktree. With that one substitution every `cmp` of the six indexes (`check --index` and `check --tests --index` of `tests/std`, `tests/project/fixture` and g160) is silent.
2. Turning `_sorted.insert(` into `_sorted.push_back(` moved the continuation lines of 17 calls by three columns, and three calls were wrapped again to stay within 120 columns, with no line added.
3. `run_query` makes each `QueryBuild` with `emplace_back()` and assigns `command` and `results`, instead of the plan's designated initializer: clang-tidy's `missing-field-initializers` rejects one that leaves out `held`, `errors` and `indexed`.
4. `run_query` waits for every child and reads every file before it gives up, reporting each check that ended badly, instead of returning at the first: returning there left a later child running and its `cove-query-*` file behind, against Expected Behaviour 7. Since note 13 no query leaves a `cove-query-*` file behind in any case, and since note 9 no child outlives the query. A temporary file or a fork that fails still returns at once, as the plan's Potential Challenges accept; the children already started then end with the query (note 9).
5. Expected Behaviour 6: the leak check of a debug child fails it with exit status 1, AddressSanitizer's exit code, not LeakSanitizer's 23, so the query says `'cove check' ended with exit status 1 before it sent its results, so there is no answer` after the leak report (checked with `new int(1);` in `run_loaded`, then reverted).
6. `tools/cove_mcp.py` reads `$COVE`'s list once at start into `COVES`, as `COVE` is, instead of the plan's `coves()` function, which kept the script within its 50-line budget. `newest_source` skips a file removed between the walk's listing and its `stat` (an editor's atomic save), which would otherwise end the server with an exception.
7. Timings, release builds, before (main tree, f9626f57's sources) and after (this branch), interleaved, three runs after a warm-up, each on its own copy of the project so that the two compilers share no cache: g160 `query refs f0` 0.98-0.99 s before, 0.64-0.65 s after; g160 `check --index` 0.46-0.49 s, 0.43-0.46 s; std's tests `query refs Vec` 0.20-0.21 s, 0.19-0.22 s (no change beyond noise). The g160 answers are byte-identical. Through `cove-mcp` with both builds current, a `cove_refs` of `tests/std` answered in 0.23 s with no note; after `touch src/main.cpp` it ended with the `was built before` note, and after `make PROFILE=release` it had none again.
8. Size: `src/` adds 151 code lines and removes 74, net 77 of the 80 allowed, and 215 lines in all against 85 removed, net 130 of 130 (66 and 109 before the round-1 fixes of notes 9 to 11, 78 and 130 before note 13). `tools/cove_mcp.py` has 22 more code lines (143 against 121) and 48 more lines in all, of 25 and 50.
9. Audit round 1, a killed query left its checks running: `cove-mcp`'s timeout, or any kill of the query's process, killed the parent alone, and a hung check went on as an orphan. Invariant: a query's checks do not outlive its process. `send_check` first sets `PR_SET_PDEATHSIG` to `SIGKILL`, then compares `getppid()` with the pid `run_query` took before forking, which closes the window where the parent died before the call, and ends with `EXIT_COMPILE_ERROR` if either fails. No other code reads the children's lifetime; `take_results` still waits for each. `prctl` is Linux's, as `pipe2` and `/proc/self/exe` already are, unguarded, in `src/`. `test_query.sh` kills a query whose checks hang in pkg-config and checks that both checks end.
10. Audit round 1, a temporary directory that is not one: `make_temp_file` called the throwing `fs::temp_directory_path()`, and every query now calls it, so `TMPDIR=/missing` aborted with an uncaught `filesystem_error`. Invariant: `make_temp_file` never throws; it returns "" with `errno` saying why. Its readers are `run_captured`, which still says it cannot create a temporary file, and `run_query`, which says `cannot start '<check>': No such file or directory`, as `test_query.sh` checks.
11. Audit round 1, the order of what checks print on stderr as they run (pkg-config's warnings, a leak report), which the plan had accepted as a known gap: two children printed it in whichever order they ran. Invariant: a query's stderr holds the program's check's output, then the test build's, as when they ran one after the other. Each child's stderr goes to a second temporary file (`QueryBuild::stderr_file`, `freopen` before the check), which `take_results` copies to stderr in the checks' order, before the held diagnostics are printed, where the live output came before. The ssot gap line went. `test_query.sh` checks the order with a pkg-config that is slower for the program's package; without the fix it printed the test build's first.
12. Audit round 1, coverage: `test_query.sh` checks with `TMPDIR` in a scratch directory that an answered query leaves no file and that a killed one leaves no `cove-query-*` file, and kills both checks of a two-build project, expecting two errors. A killed check's own pkg-config output files (`cove-out-*`, `cove-err-*` of `run_captured`) stay, as no process is left to remove them. `docs/build.md`, Queries, names the error of a check that ended without sending its results, and ARCHITECTURE.md's sentence on the kept program stands on its own.
13. Audit round 2, named temporary files outlived a killed query: the results and stderr files had names only the parent removed, so a killed query (whose children now die with it, note 9) or a failed fork left them in the temporary directory. Invariant: a query's temporary files have no name once made, so nothing is left whatever ends the query. `make_temp_file` takes `unnamed`: it removes the file at once, keeps it open (`mkostemp` with `O_CLOEXEC`, so that pkg-config inherits none) and returns `/dev/fd/<n>`, through which the parent and its forked children open it again from its start (`freopen`, `write_file`, `take_log`, whose removal of that path fails harmlessly and is ignored). `run_captured` keeps named files. `test_query.sh` runs the killed query with `TMPDIR` in a scratch directory and finds no `cove-query-*` file. To stay within the budget, the `COVE_ADDRESS_SANITIZER` macro went: the build is clang's only, which always has `__has_feature`, so the two guards test `!__has_feature(address_sanitizer)` directly, which `-Wundef` accepts.
14. Not fixed, outside the target: `make_temp_build_dir` (`src/main.cpp`), base code, still calls the throwing `fs::temp_directory_path()`, so `cove run` on a file with a temporary directory that is not one aborts when it falls back to a temporary build directory (found later by the round-2 audit).
