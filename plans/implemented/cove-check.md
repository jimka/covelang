---
depends-on: [lexer-cache-fixes]
---

# `cove check` — Implementation Plan

## Overview

`cove check` is a new command that reports what `cove emit` reports, without writing any C or running the C compiler, so that an editor can run it on every save. It runs the whole frontend: the import pre-pass, the C headers, both parse passes, declaration collection, name resolution, type checking and, when those find no error, the printing of the C, which finds a few errors of its own. Diagnostics keep today's format. A later plan, editor-index, adds `cove check --index`, and a VS Code extension reads both.

Where a build stops a module at the first syntax error inside a function body, `check` parses every body and goes on to resolution and type checking without the bodies that failed. This recovery happens in `check` only, as the user decided; builds are unchanged. `cove check --tests` checks the test build, which `cove test` compiles, instead of the program. The only file `check` writes is the C header cache, the one `cove run` would use. The work is in the driver ([src/main.cpp](src/main.cpp)), in pass 2 of the parser ([src/parse/parser.cpp:44](src/parse/parser.cpp#L44)) and in one early return of `emit_program` ([src/backend/emit_c.cpp:983](src/backend/emit_c.cpp#L983)).

**Size budget (hard).** About 34 code lines and 61 lines in all, comments and blank lines included (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat main -- src/`: **at most 100 insertions and at most 75 lines of net growth, of which at most 45 are code lines.** The brief proposed at most 140 code lines; this design needs far fewer.[^budget] Tests and documents are not counted.

---

## Decisions Made by the User

1. Editor support goes through the compiler's own command line instead of a language server: first `cove check`, later `cove check --index` (the editor-index plan), whose output a VS Code extension reads directly (2026-11-26).
2. Parse error recovery, if any, happens in `check` only. Builds keep stopping at the first parse error as now (2026-11-26).

Every other choice below is this plan's, open to change.

---

## Architecture Decisions

### `check` is `emit` that writes nothing

`check` goes through the same functions as `emit`: `build` for a single file, `build_project` for a project and `test_project` with `--tests`. Each passes `opts.command == "check"` to `generate_c` as a new parameter `check_only`, and returns before compiling. The precedent is `emit` itself, which `build_project` already ends after `generate_c` ([src/main.cpp:475](src/main.cpp#L475)).[^precedent]

With `check_only`, `generate_c` changes two things:

- pass 2 recovers from a syntax error in a function body (next decision), and resolution and type checking run even after one;
- it calls `emit_program` with an empty `out_dir`, which prints every module, so printing's own errors are reported, then returns before writing anything.[^printing]

An empty `out_dir` never reaches `emit_program` from another command: a single file's `-d ""` falls back to `cove-out` in `run_program`, and a project's directories are fixed strings.

### Recovery per function body, in pass 2 only

`parse_module_bodies` gets a parameter `recover`. Each function body is parsed by a `Parser` of its own, and with `recover` a `FatalError` from one body is caught and the next body is parsed. Without `recover` the error is thrown on, and `parse_module_bodies` catches it as today, so a build still stops the module at its first syntax error.[^parser-per-body]

A body that failed keeps no body: `Decl::body` stays null, as `parse_function_body` assigns it only after `parse_compound` returns. Resolution and the type checker already skip a null body ([src/sema/resolve.cpp:96](src/sema/resolve.cpp#L96), [src/sema/check.cpp:44](src/sema/check.cpp#L44)), so the function's signature is still checked and its callers still resolve.[^null-body]

Pass 1 has no recovery. A syntax error outside a function body, a brace without its partner or a lexical error still ends the check after pass 1 of every module, as it ends a build. Pass 1 finds each body's extent, so one broken body cannot hide another.

| Module text | `cove emit` reports | `cove check` reports |
|---|---|---|
| `int first() { return 1 +; }`, then `int second() { return 2 +; }`, then a type error in `typed()` | `first`'s syntax error only | both syntax errors and the type error |
| one type error, no syntax error | the type error | the same lines, byte for byte |
| `struct P { int x }` (a syntax error at file scope), and a type error in a body | the struct's error only | the same |

### Both a project and a single file

`check` works where `emit` works: on the project found at or above the current directory, or on a named `.cove` file. In a project it checks the program that `source/main.cove` starts.

### `--tests` checks the test build

`cove check --tests` checks what `cove test` would compile: every `*_test.cove` file under `source/` and what they import, with the test build's rules and, without `--release`, the mocks' hooks set as `cove test` sets them. It goes through `test_project`, which skips `lock_test_build` for `check`, so a check never waits for a running `cove test`. `--tests` is accepted only with `check` and only in a project. A test build does not load `source/main.cove`, so an editor runs both commands to cover a whole project.[^tests-flag]

### The only file written is the header cache `cove run` would use

`check` writes no generated C, no `cove-generated` list, no object and no lock. It reads and writes the C header cache that `cove run` uses for the same target:

| Target | Cache file | Shared with |
|---|---|---|
| a project | `build/<profile>/c/cove-c-headers.cache` | `cove build`, `run`, `emit` |
| a project, `--tests` | `build/<profile>-test/c/cove-c-headers.cache` | `cove test` |
| a single file | `$XDG_CACHE_HOME/cove/run/<digest>.cache`, else `$HOME/.cache/cove/run/…` | `cove run` on that file |
| a single file, neither variable absolute | `cove-out/` or `-d DIR`, as `emit` | `cove emit` and `build` on that file |

In a project nothing changes in the code: `check` passes the build's C directory, as `emit` does. For a single file, `run_program` sets `Program::c_header_cache` to `run_cache_path(opts.entry)` for `check`, as `build_and_run` does for `run` ([src/main.cpp:450](src/main.cpp#L450)).[^cache-shared]

Sharing a file with a concurrent build is safe. `write_file` rewrites in place ([src/support/source.cpp:72](src/support/source.cpp#L72)), so a build that reads the cache while a check rewrites it may read it cut short; the digest on the cache's first line then rejects it, and the build reads the headers again and rewrites the cache.

### Exit status as for `emit`

`check` exits with 0 when no error was reported (warnings do not count, unless `-Werror` makes them errors), with 1 (`EXIT_COMPILE_ERROR`) after an error, and with 2 (`EXIT_USAGE`) for a command line it rejects. It prints nothing on stdout, which stays free for the index of the editor-index plan.[^exit]

### Saved files only

`check` reads the files as saved. Reading unsaved text from stdin or through a path override is left to the editor-index plan, which needs it for completion while typing; on-save diagnostics do not.[^buffers]

---

## Public API

The command line:

```text
cove check [--tests] [--release] [--cc CMD] [--cflag FLAG] [--c-visibility V] [-Werror] [<file.cove>]
```

`src/parse/parser.h`:

```cpp
bool parse_module_bodies(Module &module, const TypeOracle &oracle, bool recover);
```

`src/backend/emit_c.h`, signature unchanged, an empty `out_dir` newly meaning "write nothing":

```cpp
bool emit_program(Program &program, const std::string &out_dir, std::vector<std::string> &c_files);
```

`src/main.cpp`, internal:

```cpp
struct Options {
    // …
    /** `cove check`'s --tests: check the test build instead of the program. */
    bool tests = false;
};

bool generate_c(cove::Program &program, const std::vector<std::string> &cflags, const std::string &c_dir,
                std::vector<std::string> &c_files, bool check_only);
```

---

## Implementation

`parse_group_bodies` and `parse_module_bodies` in [src/parse/parser.cpp](src/parse/parser.cpp):

```cpp
/**
 * Pass 2 for one group: parse the body of each function it defines, in `impl` or at file scope (null).
 *
 * @param recover - go on after a body with a syntax error, which then keeps no body, instead of throwing.
 * @returns false if a body had a syntax error, already reported.
 */
bool parse_group_bodies(Module &module, const TypeOracle &oracle, const DeclGroup &group, const ImplDecl *impl,
                        bool recover) {
    bool ok = true;

    for (Decl *decl : group.decls) {
        if (!decl->has_body) {
            continue;
        }

        // A parser for each body, so that one that stops halfway leaves no scope behind for the next.
        try {
            Parser parser(module, oracle);
            parser.parse_function_body(decl, impl);
        } catch (const FatalError &) {
            if (!recover) {
                throw;
            }

            ok = false;
        }
    }

    return ok;
}

bool parse_module_bodies(Module &module, const TypeOracle &oracle, bool recover) {
    try {
        bool ok = true;

        for (DeclGroup *group : module.ast.items) {
            if (group->kind != GroupKind::Impl) {
                ok = parse_group_bodies(module, oracle, *group, nullptr, recover) && ok;

                continue;
            }

            for (DeclGroup *item : group->impl->items) {
                ok = parse_group_bodies(module, oracle, *item, group->impl, recover) && ok;
            }
        }

        return ok;
    } catch (const FatalError &) {
        return false;
    }
}
```

The end of `generate_c` ([src/main.cpp:383](src/main.cpp#L383)):

```cpp
    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(*module);
        ok = cove::parse_module_bodies(*module, oracle, check_only) && ok;
    }

    // Some errors, such as identifiers containing `__`, are reported without stopping their stage. `cove check` goes
    // on past a function body with a syntax error, to report the other bodies' errors too.
    ok = (ok || check_only) && cove::resolve_names(program) && cove::check_types(program) && cove::error_count() == 0;

    return ok && cove::emit_program(program, check_only ? "" : c_dir, c_files);
```

`(ok || check_only)` lets resolution run after a body error; `error_count() == 0` then still keeps printing from running, since the body error was counted.

The early return in `emit_program`, after the existing error check ([src/backend/emit_c.cpp:983](src/backend/emit_c.cpp#L983)):

```cpp
    if (error_count() != errors_before) {
        return false;
    }

    // `cove check` prints the program for the errors printing finds, and writes none of it.
    if (out_dir.empty()) {
        return true;
    }
```

The start of `test_project` ([src/main.cpp:500](src/main.cpp#L500)):

```cpp
    bool check = opts.command == "check";  // `cove check --tests`: the test build's checks, with no lock and no output
    program.mocks.hooks = !opts.release;

    if ((!check && !cove::lock_test_build(out)) ||
        !make_cc_command(opts, project, profile, out + "/c", program, cmd) ||
        !generate_c(program, cmd.cflags, out + "/c", c_files, check)) {
        return EXIT_COMPILE_ERROR;
    }

    if (check) {
        return 0;
    }
```

The two new rejections in `check_mode_options` ([src/main.cpp:225](src/main.cpp#L225)), after the `--filter` one:

```cpp
    } else if (opts.tests && opts.command != "check") {
        message = "'--tests' belongs to 'cove check'";
    } else if (opts.tests && !project_mode) {
        message = "'--tests' needs a project; a single file has no test files";
```

---

## Ordered Implementation Steps

1. **Test first.** Create `tests/project/test_check.sh` with the text in [Addendum: Test script](#addendum-test-script). Run it against the current compiler (command in step 7). Check: it fails at its first command, since `check` is not a command yet (status 2, a usage error, not a crash).

2. **Pass 2 recovery.** In [src/parse/parser.cpp](src/parse/parser.cpp), replace `parse_group_bodies` (lines 43–51, its doc comment included) and `parse_module_bodies` (lines 68–88) with the code in `## Implementation`. In [src/parse/parser.h:54](src/parse/parser.h#L54), add the parameter `bool recover` to `parse_module_bodies`, and these two lines to its doc comment after `@param oracle` (line 51):
   ` * @param recover - cove check: go on after a body with a syntax error, which then keeps no body (a null Decl::body), to`
   ` * report the other bodies' errors too; without it the module's first syntax error ends its pass 2.`
   Check: `grep -n 'Parser parser' src/parse/parser.cpp` shows two lines, one in `parse_module_declarations` and one in `parse_group_bodies`, and none in `parse_module_bodies`.

3. **`emit_program` without writing.** In [src/backend/emit_c.cpp](src/backend/emit_c.cpp), add the early return from `## Implementation` after the error check at lines 983–985, with a blank line before it. In [src/backend/emit_c.h](src/backend/emit_c.h), add to the doc comment of `emit_program`, before `@param c_files`: ` * @param out_dir - the directory to write into, or "" to write nothing (cove check), which still prints the program for`, ` * the errors printing finds.` Check: `grep -n 'out_dir.empty()' src/backend/emit_c.cpp` prints one line.

4. **The command line.** In [src/main.cpp](src/main.cpp):
    - `USAGE` (lines 32–65): after the `emit` line, add `  check       report the errors and warnings emit would, writing no C (for editors)`. After the `--timeout` line, add `  --tests           check: the project's test build (its *_test.cove files) instead of its program`.
    - `Options` (line 106): after `unsigned timeout = 0;` (line 122), add a blank line and `bool tests = false;` with the doc comment shown in `## Public API`.
    - `parse_options` (line 204): after the `-Werror` branch, add `} else if (arg == "--tests") {` with `opts.tests = true;`.
    - `check_mode_options`: add the two branches from `## Implementation` after the `--filter` branch (line 234–235).
    - `main` (lines 675–677): add `args[0] == "check"` to `known_command`, after `args[0] == "test"`.

   Check: `grep -c '"check"' src/main.cpp` prints at least 2.

5. **Run `check`.** In [src/main.cpp](src/main.cpp):
    - `generate_c` (lines 360–392): add the parameter `bool check_only` and change its last lines as `## Implementation` shows. Its doc comment becomes: `Read the C headers, then parse, collect, resolve and type-check every module, then print the C and write it into` / `` `c_dir`. Each stage runs only if the previous one succeeded, except that `check_only` goes on past function bodies `` / `with a syntax error.`, with the new line after `@param cflags`: `` @param check_only - for `cove check`: recover from syntax errors in function bodies, and write no C. ``
    - `build` (line 400): pass `opts.command == "check"` as `generate_c`'s last argument.
    - `build_project` (line 471): the same; and line 475 becomes `if (opts.command == "emit" || opts.command == "check") {`.
    - `test_project` (lines 500–511): the code in `## Implementation`. Its doc comment gains a second sentence: `` `cove check --tests`: only the checks, which take no lock and write nothing but the C header cache. ``
    - `load` (line 555): the condition becomes `opts.command == "test" || opts.tests`; its doc comment says `the test files for 'test' and 'check --tests'`, in backquotes as the file writes them.
    - `run_program`: line 594 becomes `if (opts.command == "test" || opts.tests) {`. Before `std::string exe;` (line 606), add, followed by a blank line:

      ```cpp
          // A single file's check keeps the header cache `cove run` keeps, so that it writes nothing beside the file.
          if (opts.command == "check") {
              program.c_header_cache = run_cache_path(opts.entry);
          }
      ```

   Check: `grep -n 'generate_c(' src/main.cpp` shows four lines, each with five arguments.

6. **Build.** `make` builds `build/debug_checked/cove` with no clang-tidy finding.[^tidy]

7. **Run the new test alone.** From the repository root:

   ```sh
   R=$PWD; d=$(mktemp -d); cp -r tests/project/fixture/. "$d"
   (cd "$d" && unset COVE_PATH COVE_HOME PKG_CONFIG && XDG_CACHE_HOME="$d/xdg" COVE="$R/build/debug_checked/cove" bash -e "$R/tests/project/test_check.sh") && echo passed
   ```

   Check: it prints `passed`.

8. **Documentation.**
    - [docs/build.md](docs/build.md), the Commands table (lines 111–120): after the `cove emit` row, add ``| `cove check` | report what `cove emit` would, writing no C ([Checking](#checking)) | same |``.
    - The options table (lines 126–138): after the `--timeout` row, add ``| `--tests` | `cove check` only, in a project: check the test build instead of the program ([Checking](#checking)) |``.
    - A new section `## Checking` before `## Testing` (line 142), with the text in [Addendum: docs/build.md section](#addendum-docsbuildmd-section).
    - The C header cache (line 252): after its sentence ending `replace each other's cache.`, add: `` `cove check` keeps the cache that `cove run` would: the build's in a project, `build/<profile>-test/c/`'s with `--tests`, and the one in `$XDG_CACHE_HOME/cove/run/` for a single file, or in `cove-out/` or `-d DIR` when neither variable is absolute. A build that reads the cache while a check rewrites it finds it cut short, and reads the headers again. ``
    - [CLAUDE.md:17](CLAUDE.md#L17), the CLI line: `cove init|build|run|clean|emit|check|deps|test [-j N]`.
    - [CLAUDE.md:27](CLAUDE.md#L27), architecture item 7 (Driver), append: `` `cove check` runs what `cove emit` runs but writes no C (`generate_c`'s `check_only`, which calls `emit_program` with an empty `out_dir`, so printing's errors are still found); pass 2 then goes on past a function body with a syntax error (`parse_module_bodies`'s `recover`: a `Parser` per body, the failed body left null, which resolution and the checker skip, so an `[[inline]]` call of it also reports that Cove sees no body for it), and resolution and type checking run even so. It keeps the header cache `cove run` would (the build's in a project, `run_cache_path` for a single file), and `--tests` (`Options::tests`) checks the test build through `test_project`, without its lock. ``

   Check: `grep -n 'cove check' docs/build.md CLAUDE.md` shows the new lines.

9. **Full suite.** `make test` passes, with `project/test_check`. When `make docs` has run once, `make test` also builds the site with `--strict`, which checks the new `#checking` anchor.

10. **Size.** `git diff --shortstat main -- src/` is within the limits in `## Overview`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/project/test_check.sh` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/emit_c.h` |
| Modify | `src/main.cpp` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The fixture is `tests/project/fixture`, whose modules import `stdio.h`, so each run has a header cache. "Tested" means `tests/project/test_check.sh`.

| Case | Command | Result | Test |
|---|---|---|---|
| A program with no error or warning, never built | `cove check` | prints nothing, status 0; `build/` holds only `build/debug/c/cove-c-headers.cache` | tested |
| The same, after `cove build` | `cove check` | status 0; every file under `build/` keeps its modification time, the header cache aside | tested |
| `int f()`, and `f();` in another function | `cove check` | the unused-result warning, status 0 | tested |
| The same | `cove check -Werror` | `source/extra.cove:6:5: error: result of 'f()' is unused…[-Werror]`, status 1 | tested |
| Syntax errors in two bodies of one module, then a type error in a third | `cove check` | `source/extra.cove:3:25: error: expected an expression, found ';'`, then `5:26` with the same message, then `10:14: error: 'struct P' has no member named 'zz'`; status 1 | tested |
| The same | `cove emit` | the `3:25` error only, status 1 | tested |
| The same, after a build | `cove check`, `cove emit` | no file under `build/` changes, the header cache aside | tested |
| One type error, no syntax error | `cove check` and `cove emit` | identical output, holding `source/extra.cove:7:14: error: 'struct P' has no member named 'zz'` | tested |
| A test file `source/extra_test.cove` with a syntax error | `cove check` | prints nothing, status 0: test files are not read | tested |
| The same | `cove check --tests` | `source/extra_test.cove:3:32: error: expected an expression, found ';'`, status 1; no `build/debug-test.lock`; nothing under `build/debug-test/` but the header cache | tested |
| A single file importing `stdio.h`, in its own directory | `cove check one.cove` | status 0; nothing new beside the file; one cache file in `$XDG_CACHE_HOME/cove/run/` | tested |
| `--tests` with another command | `cove build --tests` | `'--tests' belongs to 'cove check'`, status 2 | tested |
| `--tests` with a file | `cove check --tests loose/one.cove` | `'--tests' needs a project; a single file has no test files`, status 2 | tested |
| A syntax error at file scope and a type error in a body | `cove check` | the syntax error only, status 1, as `emit` | manual |
| A lexical error (an unterminated string) in a body | `cove check` | the error only, status 1, no crash (lexer-cache-fixes) | manual, under `gdb -batch` |
| An `[[inline]]` call of a function whose body has a syntax error | `cove check` | the syntax error, and at the call `Cove sees no body for it` | manual |
| Two structs that contain each other by value | `cove check` | `type definitions contain each other by value`, status 1, as `emit` | manual |
| `cove test` running, holding `build/debug-test.lock` | `cove check --tests` in the same project | finishes without waiting | manual |

---

## Verification

- `make` passes the clang-tidy gate.
- `make test` passes, with `project/test_check`.
- `git diff --shortstat main -- src/` within the limits in `## Overview`.
- `grep -rn 'parse_module_bodies(' src/` shows the declaration, the definition and one call, in `generate_c`, each with `recover` or `check_only`.
- Manual, in a scratch project with a `[[inline]]` call of a function whose body is `{ return 1 +; }`: `build/debug_checked/cove check` reports the syntax error and the `Cove sees no body for it` error, status 1.
- Manual, after lexer-cache-fixes: a body with `"abc;` makes `cove check` print `unterminated string literal` and exit with 1. Run it once under `gdb -batch -ex run --args …`, so that a crash would write no dump.

---

## Documentation Impact

- **`docs/build.md`:** a Commands row, an options row, the new section `## Checking` and two sentences in "The C header cache" (step 8). The site's `nav` is unchanged, since the page exists.
- **`cove help`:** two lines of `USAGE` (step 4).
- **`CLAUDE.md`:** the CLI line and architecture item 7 (step 8).
- **No spec, tour, rationale, from-c or README change.** `check` adds no language rule: the spec defines the language, and the commands live in `docs/build.md`, which the others link to.

---

## Potential Challenges

- **`feature/vector-types` touches three of these files.**[^overlap] `CLAUDE.md` will conflict: both branches edit architecture item 7, one long line; keep both additions. `src/main.cpp` and `docs/build.md` should merge cleanly, since that branch's hunks are in `make_cc_command`, the constants after line 73, "The compile commands" and the header cache's flag bullet (line 248), away from this plan's lines.
- **`plans/debug-info.md` edits `src/main.cpp` nearby.** It adds a field after `Options::release` (line 116), a branch after `parse_options`' `--release` branch (lines 206–207) and a `USAGE` line after `--release`'s (line 48), and it appends to `CLAUDE.md`'s item 7 too. This plan's field goes after `timeout` (line 122) and its branch after `-Werror`'s (lines 204–205), with unchanged lines between, so only `CLAUDE.md` item 7 conflicts; keep both additions. libclang gets none of that plan's `-g…` flags, so `check` and the build keep sharing one header cache key.
- **The `Parser` must be made inside the `try`.** Made outside, a second failed body would reuse the scopes the first one left. The snippet has it inside.
- **`resolve_names` must not see the pass 2 result.** It counts only its own errors ([src/sema/resolve.cpp:1007](src/sema/resolve.cpp#L1007)), so it runs after a body error; keep `(ok || check_only)` before it, and `error_count() == 0` after `check_types`, so printing still needs a clean program.
- **The debug compiler is slow for an editor.** The sanitized build takes about 2.4 s on a 15k-line program, against 0.12 s for the release build; the VS Code plan should point at a release `cove`.

---

## Critical Files

- [src/main.cpp:360](src/main.cpp#L360): `generate_c`; `build` (395), `build_project` (463) with its `emit` return at 475, `test_project` (500), `load` (554), `run_program` (571), `check_mode_options` (225), `run_cache_path` (423).
- [src/parse/parser.cpp:44](src/parse/parser.cpp#L44): `parse_group_bodies` and `parse_module_bodies` (68); `Parser::parse_function_body` (105), which assigns `function->body` last.
- [src/parse/parser_internal.h:77](src/parse/parser_internal.h#L77): `Parser`'s state (`_scopes`, `_self_scope`, `_split_greater`, `_in_body`).
- [src/backend/emit_c.cpp:964](src/backend/emit_c.cpp#L964): `emit_program`.
- [src/sema/c_headers.cpp:77](src/sema/c_headers.cpp#L77): where the cache path comes from; `save_cache` (952).
- [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh), [tests/project/test_options.sh](tests/project/test_options.sh) and [tests/project/lib.sh](tests/project/lib.sh): the shape of the new test and its helpers `fails`, `warns` and `stamps`.
- [plans/lexer-cache-fixes.md](plans/lexer-cache-fixes.md): lands first; it moves `tokenize` inside pass 1's `try`, so a lexical error ends a check cleanly.

---

## Non-Goals

- **The index** (`cove check --index`) and any editor code: the editor-index and vscode-extension plans.
- **Unsaved text** from stdin or a path override, and files no module imports: the editor-index plan, if it needs them. That plan must then decide the header cache too, since an unsaved `import c` line would write a cache for text no build sees.
- **Recovery anywhere but between function bodies:** inside a body (statement by statement), in pass 1 or in the lexer. A broken declaration still hides the module's type errors.
- **Recovery in builds,** by the user's decision.
- **The C compiler's diagnostics** on the generated C, which `check` never compiles.
- **A header cache of `check`'s own,** and a cache per header context to cut the 2.3 s that a saved edit of an import costs with heavy headers: later, if it annoys.
- **The program and the test build in one run,** which would read shared modules twice and print their diagnostics twice.
- **Atomic cache writes:** the digest already rejects a cache cut short.

---

## Addendum: docs/build.md section

```text
## Checking

`cove check` reports what `cove emit` would, without writing any C or running the C compiler, so an editor can run it
on every save. It runs the whole frontend: the import pre-pass, the C headers, both parse passes, declaration
collection, name resolution, type checking and, when those find no error, the printing of the C, which finds a few
errors of its own, such as two structs that contain each other by value. Its diagnostics are those of the other
commands, on stderr in the same format, `path:line:col: severity: message` followed by the source line and a caret; in
a project, paths are relative to the project directory. It exits with 0 when there was no error (warnings do not
count, unless `-Werror` makes them errors), with 1 when there was one, and with 2 for a command line it rejects.

Where a build stops a module at its first syntax error inside a function body, `cove check` parses every function
body, then resolves and type-checks the program without the bodies that failed, so a mistake in one function does not
hide the errors of the others. A syntax error outside a function body, such as in a declaration or a struct, a brace
without its partner, or a lexical error such as a string without its closing quote, still ends the check once every
module's declarations are parsed, as it ends a build. A function whose body failed counts as having none, so an
`[[inline]]` call of it also reports that Cove sees no body for it.

`cove check` works on a project or on a single file, like the other commands. In a project it checks the program that
`source/main.cove` starts. `cove check --tests` checks the test build instead, as `cove test` would compile it: every
`*_test.cove` file and what they import, with the rules of a test build ([spec 7.8](spec.md#78-tests)). A test build
does not read `source/main.cove`, so run both to check every file of a project.

The only file `cove check` writes is the C header cache, the one `cove run` would use: in a project the build's own,
so that a check and a build each reuse what the other read, and for a single file the one in
`$XDG_CACHE_HOME/cove/run/` ([The C header cache](#the-c-header-cache)). It writes no generated C, no list of
generated files, no object and no lock, so it can run while `cove build` or `cove test` runs in the same project. It
reads the files as saved: an editor's unsaved text is not seen.
```

Write it into `docs/build.md` as Markdown, without the `text` fence, joining each paragraph's lines into one line as the rest of the file does.

---

## Addendum: Test script

`tests/project/test_check.sh`:

```sh
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check (docs/build.md, Checking): what cove emit reports, every function body's errors, the test build with
# --tests, and nothing written but the C header cache.

# outputs: each file under build/ with its time, but the header cache, which a check may rewrite.
outputs() {
    stamps build | grep -v '^debug/c/cove-c-headers.cache '
}

# No error: no output, status 0, and the build's header cache is the only file written.
out=$("$COVE" check 2>&1)
[ -z "$out" ]
[ -f build/debug/c/cove-c-headers.cache ]
[ -z "$(find build -type f ! -name cove-c-headers.cache)" ]

# After a build, a check leaves the build's files as they were, whatever it reports.
"$COVE" build >/dev/null
before=$(outputs)
"$COVE" check
[ "$(outputs)" == "$before" ]

# A warning does not fail a check, unless -Werror makes it an error.
sed -i '1i import extra;' source/main.cove
cat >source/extra.cove <<'COVE'
int f() {
    return 1;
}

void g() {
    f();
}
COVE
[ "$(warns f "$COVE" check)" == yes ]
fails "source/extra.cove:6:5: error: result of 'f()' is unused" "$COVE" check -Werror
[ "$status" -eq 1 ]

# A syntax error in a body: check goes on to the other bodies and to type checking; emit stops at the first.
cat >source/extra.cove <<'COVE'
struct P { int x; }

int first() { return 1 +; }

int second() { return 2 +; }

int typed() {
    P p = {};

    return p.zz;
}
COVE
fails "source/extra.cove:3:25: error: expected an expression, found ';'" "$COVE" check
[ "$status" -eq 1 ]
[[ $stderr == *"source/extra.cove:5:26: error: expected an expression, found ';'"* ]]
[[ $stderr == *"source/extra.cove:10:14: error: 'struct P' has no member named 'zz'"* ]]
fails "source/extra.cove:3:25: error: expected an expression, found ';'" "$COVE" emit
[[ $stderr != *"5:26"* && $stderr != *"no member"* ]]
[ "$(outputs)" == "$before" ]

# Without a syntax error, check prints what emit prints.
sed -i '3,5d' source/extra.cove
checked=$("$COVE" check 2>&1) || true
emitted=$("$COVE" emit 2>&1) || true
[[ $checked == *"source/extra.cove:7:14: error: 'struct P' has no member named 'zz'"* ]]
[ "$checked" == "$emitted" ]
[ "$(outputs)" == "$before" ]

# Test files: only --tests reads them, and it takes no lock and writes nothing but the header cache.
printf 'int f() {\n    return 1;\n}\n' >source/extra.cove
cat >source/extra_test.cove <<'COVE'
import std::test;

[[test]] void adds() { int x = ; }
COVE
out=$("$COVE" check 2>&1)
[ -z "$out" ]
fails "source/extra_test.cove:3:32: error: expected an expression, found ';'" "$COVE" check --tests
[ "$status" -eq 1 ]
[ ! -e build/debug-test.lock ]
[ -z "$(find build/debug-test -type f ! -name cove-c-headers.cache 2>/dev/null)" ]

# A single file: nothing beside it; its header cache is cove run's.
mkdir loose
printf 'import c "stdio.h";\n\nint main() {\n    return 0;\n}\n' >loose/one.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check one.cove)
[ "$(ls loose)" == one.cove ]
[ "$(ls cache/cove/run | wc -l)" -eq 1 ]

fails "'--tests' belongs to 'cove check'" "$COVE" build --tests
[ "$status" -eq 2 ]
fails "'--tests' needs a project; a single file has no test files" "$COVE" check --tests loose/one.cove
[ "$status" -eq 2 ]
```

The line and column numbers come from running `cove emit` and `cove test` at `8cd0038` on the same files.

---

## Addendum: Size estimate

| File | Lines in all | Code lines | What |
|---|---|---|---|
| `src/parse/parser.cpp` | 23 | 12 | `parse_group_bodies` grows from 7 code lines to 19, its doc comment by 4 lines, plus the inline comment and 5 blank lines; `parse_module_bodies` trades its `Parser` line for `bool ok = true;` |
| `src/parse/parser.h` | 2 | 0 | the `recover` lines of the doc comment; the signature stays one line |
| `src/backend/emit_c.cpp` | 6 | 3 | the early return, its comment and 2 blank lines |
| `src/backend/emit_c.h` | 2 | 0 | the `out_dir` lines of the doc comment |
| `src/main.cpp` | 28 | 19 | `USAGE` (2), `Options::tests` (3 with its comment and a blank line), `--tests` in `parse_options` (2), `check_mode_options` (4), `generate_c`'s parameter and doc comment (4, 1 of code), `test_project` (8, 5 of code), the single-file cache (5, 3 of code); `build`, `build_project`, `load`, the `run_program` routing and `known_command` change in place |
| **Total** | **61** | **34** | |

---

## Notes

[^budget]: The research estimated about 135 lines for `check`, against this plan's 34 code lines. Its prototype (`lsp.patch`, against `030b979`) also read unsaved buffers from stdin, added open buffers as extra entries in `ModuleLoader::load` and `load_source`, and planned a header cache of `check`'s own; this plan leaves the first two to the editor-index plan and shares the existing caches instead. The rest is the same shape: a `write` switch on `emit_program`, a parser per body with a catch, and `check` routed after `make_cc_command`.

[^precedent]: Two precedents shape the design. `emit` is `build` stopped after `generate_c` ([src/main.cpp:475](src/main.cpp#L475)), and `check` is `emit` stopped before writing. Recovery follows `generate_c`'s own loops ([src/main.cpp:374](src/main.cpp#L374)), which already go on to the next module after one fails, with `ok = parse(…) && ok`; pass 2 now does the same from one body to the next. No new function or file is needed, and the commands keep one path through the frontend, so `check` cannot drift from what a build reports.

[^printing]: Printing reports errors that only it finds: structs that contain each other by value, a type definition that uses a later one by value ([src/backend/emit_c.cpp:187](src/backend/emit_c.cpp#L187), 263), a generic whose instantiation does not end ([src/backend/instances.cpp:102](src/backend/instances.cpp#L102)), an `[[inline]]` call that an instance's own function replaces inside a copy (183), and a mocked C name in a static initializer ([src/backend/mocks.cpp:59](src/backend/mocks.cpp#L59)). Skipping printing would make `check` pass programs that `emit` rejects. Printing happens in memory before `emit_program`'s last error check, so returning at that check writes nothing and runs `remove_stale_files` neither.

[^parser-per-body]: A fresh `Parser` per body behaves as the one per module did. `parse_function_body` sets `_pos`, `_self_scope` and `_in_body` itself and pushes and pops its own scopes, and `_split_greater` lasts only inside one type argument list; none of them carries from one body to the next. What a body that throws leaves behind is extra scopes and possibly `_split_greater`, which is why each body needs its own parser once the module goes on after an error. Making a `Parser` copies two references and a flag, so the cost per body is nothing measurable. The research prototype did the same.

[^null-body]: The other choice was an empty compound statement as the failed function's body, as the research prototype did. It avoids one follow-on error, `Cove sees no body for it` at an `[[inline]]` call of the function ([src/sema/check_inline.cpp:49](src/sema/check_inline.cpp#L49)), and costs code. No other part of resolution or checking reads a body without testing it for null (searched: `->body` and `.body` in `src/sema/`), and printing never runs after an error, so a null body cannot crash a later stage.

[^tests-flag]: Three other ways were weighed. Checking both the program and the test build in one run would load the modules they share twice, as two programs, and print their diagnostics twice, which an editor's problem list shows twice. Treating a named `*_test.cove` file as a request for the test build would make single-file mode mean two things. Leaving test files out would give an editor no diagnostics in them at all. The flag costs about 8 code lines, and an editor runs `cove check --tests` beside `cove check`, or only when a test file was saved.

[^cache-shared]: The research proposed a header cache of `check`'s own, so that `check` would not churn the build's cache while imports are typed. That concern is about unsaved text. A check on save reads the files the next build reads, so sharing the cache makes `check` warm the build's cache and the reverse; a cache of its own would pay the cold header read (2.3–2.6 s with heavy headers, measured) twice after each saved edit of an import, once in `check` and once in the build. The key leaves out the C directory ([src/sema/c_headers.cpp:779](src/sema/c_headers.cpp#L779)) and `check` passes the same flags as the build of the same profile, so the keys match. For a single file, `cove run`'s cache was chosen over `emit`'s `cove-out/`, so that an editor checking a loose file creates no directory beside it.

[^exit]: These are the statuses every command already uses ([src/main.cpp:67](src/main.cpp#L67)). An editor reads the diagnostics from stderr whatever the status; the status serves scripts and CI, where `cove check` is a fast gate before a build.

[^buffers]: The VS Code plan runs `check` on save, so saved files are all it needs. Unsaved text touches the module loader (an open buffer replaces a file, and a buffer no module imports needs to become an entry), the source reader and the header cache, about 40 lines in the research prototype, and matters for completion while typing, which is the index's job. The format of that input is best decided with the index's output.

[^tidy]: The brief reports that a combined research prototype failed the clang-tidy gate with `missing-field-initializers`. This plan adds no aggregate initializer, so that check has nothing new to flag.

[^overlap]: `git diff --stat main...feature/vector-types` lists 41 files; of this plan's files it touches `CLAUDE.md` (architecture items 2 to 7, lines 21–27, and the known-gaps paragraph), `src/main.cpp` (a `PSABI_FLAG` constant after line 73 and three lines of `make_cc_command`, 298–320) and `docs/build.md` (lines 217, 221 and 225 of "The compile commands" and the flags bullet of "The C header cache", line 248). This plan edits `CLAUDE.md` lines 17 and 27, `src/main.cpp` outside `make_cc_command` and its constants, and `docs/build.md` lines 111–142 and 252, with unchanged lines between 248 and 252. `plans/line-mapping-fixes.md` edits `CLAUDE.md` items 5 and the known gaps, and none of this plan's other files.

---

## Implementation Notes

- **The test goes beyond the addendum's script (audit round 1).** The plan's Expected Behaviour marks five rows "manual" that the harness can exercise, and its script asserted the `--tests` cache only through a `find` that passes when `build/debug-test` is missing. `tests/project/test_check.sh` keeps the addendum's text and adds: a file-scope syntax error that stops the check, after two bodies, one with a type error and one with a syntax error, that a check going on past pass 1 would report (audit round 2: with the bodies after it, pass 1 never recorded them, so the assertion could not fail); an `[[inline]]` call of a failed body that reports `Cove sees no body for it`; structs that contain each other by value, which `check` must report through printing, with status 1 and nothing on stdout, each its own statement, since `bash -e` does not stop at a failure on the left of `&&` (audit round 2); `build/debug-test/c/cove-c-headers.cache` existing after `check --tests`; `check --tests` finishing while `flock` holds `build/debug-test.lock`; the build's header cache keeping its modification time across a check after `cove build`; and a single file's cache, written by `check`, kept unchanged by `cove run` on that file. Invariant: the suite pins each contract the plan states and later plans rely on (printing runs under `check`, the cache locations, no lock), so a regression in any of them fails `make test`. Only the test changed, so no code reads it; a mutation that skips printing for `check` now fails the script. The lexical-error row stays manual, since a crash would write a dump on this machine; it was run under `gdb -batch` and prints `unterminated string literal` with status 1.
- **Pre-existing build output.** clang-tidy prints `2 warnings generated.` for `src/main.cpp` and `src/backend/emit_c.cpp` before and after this change: suppressed findings that do not fail the gate.
