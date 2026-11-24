---
depends-on: [release-lto, generic-results, const-self, std-error, std-io-errors, std-mem, std-vec, std-pool, string-update, generic-inline, mkdocs-site, release-asserts]
---

# Unit Tests with `cove test` — Implementation Plan

## Overview

`cove test` builds and runs a project's unit tests. A test is a `[[test]]` function in a `*_test.cove` file beside the code. It calls the checks of a new module, `std::test`. The compiler adds each check's file, line and source text. The driver runs every test in a process of its own and exits nonzero for a failure, for no tests and for a filter that matches none.

The compiler work is in `src/modules/`, a new `src/sema/tests.cpp`, the C backend, a new `src/project/test_runner.cpp` and [src/main.cpp](src/main.cpp). The library work is `lib/std/test.cove` and the one-line `lib/std/posix/signal.cove`. std's behaviour tests then move from `tests/run/` to a project, `tests/std/`, which `make test` runs with `cove test`. A normal build reads and generates what it does today.

**Budget, hard:** at most 420 net lines of code in `src/`, not counting blank lines and comments. The prototype of this design took 415, and 687 with blanks and comments.[^prototype] Outside the budget, `lib/std/` grows by about 190 code lines (272 in all), the feature's test script is about 280 lines, and `tests/std/` is about 2,100 lines that replace about 1,900 in `tests/run/`. If `src/` needs more than 420, stop and report.

**Line numbers are those of `46c1edd`**, the tip of `feature/string-update`. `generic-inline`, `mkdocs-site` and `release-asserts` land before this plan and change `c_printer.cpp`, `emit_c.cpp`, `main.cpp`, `tests/run.sh` and the documents, so find each place by the quoted name or words. `release-asserts` edits `docs/build.md` (the example, the key table and the compile commands), `docs/std/libc.md`, `mem.md`, `vec.md` and `pool.md`, and CLAUDE.md's Driver item: find those passages by their words too.

`test-mocks` (mocking and white-box access) is a later plan that depends on this one. [What test-mocks builds on](#what-test-mocks-builds-on) lists what it needs from here.

---

## Decisions Made by the User

Decided by the user on 2026-11-22:

1. Unit testing is two plans: this one, then mocking and white-box testing ("write both plans").
2. Unit testing must support mocks and white-box tests: "all statics reachable", "mocks off under release". The second plan does that work. This plan may not rule it out.
3. A profile key `asserts`, separate from `cflags` as `lto` is: `[profile.release]` defaults to `asserts = false`, which defines `NDEBUG`, and `[profile.debug]` to `asserts = true`. [plans/release-asserts.md](plans/release-asserts.md) implements it before this plan.

Accepted proposals. The user was shown numbered decisions and asked "with those answered and decisions 1, 2, 4 and 5 agreed, shall I write both plans?", and answered by asking for both. So these are accepted proposals, not the user's own wording:

4. `cove test`, the attribute `[[test]]`, and sibling `*_test.cove` files.
5. The compiler recognizes `std::test`'s checks and adds file, line and source text.
6. `equal` prints built-in types only until `std::fmt` exists. The orphan rule is not relaxed.
7. The plans are written now and implemented after the series. std's behaviour tests then move onto `cove test`.
8. The budget of 420 code lines in `src/`.

Everything else here is a choice of this plan. Do not record it as a user decision.

---

## Architecture Decisions

### A test build is a project build with another entry

`cove test` follows `cove build`: [`build_project`](src/main.cpp#L394) is the precedent for the driver, [`load_program`](src/modules/module_graph.cpp#L387) for loading, and [`run_parallel`](src/backend/cc.cpp#L169) for running children with captured output. It differs in four ways.

- **Entries:** every `*_test.cove` under `source/`, at any depth, and `std::test`. `source/main.cove` is not an entry, so a library project without one can be tested.
- **One program:** all tests link into one executable.[^one-binary]
- **Main:** the backend writes `cove-test-main.c`, which holds the table of tests and `main`.
- **Output:** `build/debug-test/`, or `build/release-test/` with `--release`, each with the usual `c/` and `obj/`. The executable is `build/<profile>-test/<name>`.

| File under `source/` | Module | Under `cove test` | Under `cove build` |
|---|---|---|---|
| `scores_test.cove` | `scores_test` | a test file | not read |
| `net/http_test.cove` | `net::http_test` | a test file | not read |
| `test.cove` | `test` | only if a test imports it | as today |
| `testing.cove`, a helper | `testing` | only if a test imports it | as today |

A *test module* is a module of the source root whose name ends in `_test`. A *test build* is the program `cove test` makes, the one with `Program::test_modules` not empty.

There is no single-file mode. `cove test file.cove` is a usage error.[^single-file]

### `[[test]]` is checked wherever it is loaded

`[[test]]` becomes an attribute Cove consumes, like `discardable`. It marks an exported, non-generic `void name()` with a body, at file scope of a test module. It takes no arguments.

| Source | Result |
|---|---|
| `[[test]] void a() {}` in `x_test.cove` | a test, named `x_test::a` |
| `[[test]] void a(void) {}` | a test |
| `[[test]] void c();` and, later, `void c() {}` | a test |
| `[[test]] static void a() {}` | error |
| `[[test]] int b() { … }`, `void a(int x)`, `void d<T>(T x)` | error |
| `[[test]]` on an impl's function, or `[[test("slow")]]` | error |
| `[[test]] void a() {}` in `lib.cove`, in any build | error |

A test file with no test gets a warning under `cove test`, which catches a forgotten attribute.

### What a test build rejects

All tests share one program, so three things would change the code under test for every test. Each is an error in a test build only.

1. **A `main`**, in any module of the test build. The generated main takes its place.
2. **`[[export]]` in a test module.** `[[export("time")]]` would replace libc's `time` in every test.
3. **A function of a test module's impl on one instance that hides a function of a module under test** (spec 8.6 defines hiding). The generic's copies would silently call the test's function.

Rule 3 is narrow, so that helpers and fakes keep working:[^replace]

| In `box_test.cove`, with `impl<T> Box<T> { int tag() … }` in `box.cove` | Result |
|---|---|
| `impl box::Box<int> { int tag() { … } }` | error, with a note at `box`'s `tag` |
| `impl Show for box::Box<int>`, with trait and generic both outside the test file | error already, by the orphan rule (spec 3.5) |
| `impl box::Box<int> { int doubled() { … } }` | allowed: it hides nothing |
| `struct Fake { int n; }` and `impl box::Source for Fake { … }` | allowed |
| An impl on an instance of the test file's own generic | allowed |

### Checks are a language item

The precedent is std's `Str`, recognized by module and name ([`is_std_str`](src/sema/check_expr.cpp#L41)). A direct call of a `std::test` function whose result is `std::test`'s `Outcome` prints wrapped in `report`, with the call's path, line and that line's text.[^report]

```cove
// source/clamp_test.cove, line 8
    test::check(clamp(250) == 100);
```
```c
    std__test__report__inline__(std__test__check__inline__(clamp_test__clamp(250) == 100), "source/clamp_test.cove", 8, "test::check(clamp(250) == 100);");
```

| Call | Wrapped |
|---|---|
| `test::check(x)`, `check(x)` from a selective import, `test::equal<int>(a, b)` | yes |
| A check inside a helper, generic or not | yes, at the helper's line |
| A call inside `std::test` itself | no |
| A user's function that returns `test::Outcome` | no; the check inside it is |
| `report` itself | no |
| A check through a function pointer or a name in parentheses | no: it counts, but prints no place and `require` does not stop (a known gap) |

### A narrowing conversion in test code is an error

`test::equal<int>(4294967296UL, 0)` would pass, because the argument converts to `int` before the compare. In a test build the backend puts the test module's own code between three diagnostic pragmas and a `pop`. Both gcc and clang read them.

```c
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
/* the module's static_asserts, variables and functions */
#pragma GCC diagnostic pop
/* the copies of generics, which compile as in a normal build */
```

| In a test file | Result |
|---|---|
| `test::equal<int>(opaque_ulong, 0)`, `test::equal<int>(3.9, 3)` | a C compile error at the test's line |
| `test::equal<size_t>(v.len(), 5)` | compiles |
| `test::equal<int>(v.len(), 5)` | error: write `equal<size_t>` |
| `test::equal<bool>(2, true)` | passes: any scalar converts to `bool` (a known gap) |
| `test::equal<unsigned>(-1, 4294967295U)` | passes: signedness is not checked (a known gap) |

The pragmas do not reach the copies, so a production generic that narrows still compiles under `cove test`.[^conversion]

### One process per test, and the parent enforces the limits

The driver starts `<exe> <module::name> --worker` with stdin at `/dev/null` and stdout and stderr in a log file. It runs up to `-j` tests at once and prints each as it finishes.

| How the child ends | Printed | Counts as |
|---|---|---|
| exit status 96 | `ok   <name> (<ms> ms)`, output hidden | passed |
| exit status 97 | `skip <name> (<ms> ms)`, then its output | skipped |
| exit status 0 | `FAIL …: exited before the test finished`, then its output | failed |
| any other exit status | `FAIL …: exit status <n>`, then its output | failed |
| a signal | `FAIL …: <strsignal's text>`, then its output | failed |
| running after `--timeout` seconds (default 10) | killed; `FAIL …: timed out after <s> s` | failed |
| more than 1 MiB of output | killed; `FAIL …: printed more than 1 MiB` | failed |

The parent polls every 2 ms and kills with `SIGKILL`, which no test can catch, block or ignore. Each child also has an alarm five seconds after the limit, for the case that cove itself was killed.[^kill] The last line is `<n> passed, <n> failed, <n> skipped`. The status is 0 only if none failed.

Without `--worker` the executable is for people and debuggers. A pass exits 0, a failure 1. An unknown or missing name prints the list of tests and exits 2.

```console
$ gdb --args build/debug-test/scores scores_test::clamps_high_scores
```

`--filter TEXT` selects the tests whose `module::name` contains `TEXT`. A test named exactly `TEXT` is then the only one selected.

| Tests | `--filter` | Runs |
|---|---|---|
| `v_test::push`, `v_test::push_many` | `push` | both |
| the same | `v_test::push` | `v_test::push` only |
| the same | `pop` | none: `no test matches 'pop'`, status 1 |

There is no `--list`. The executable lists the tests when run without a name.[^list]

### Concurrent runs take turns

`cove test` takes an exclusive `flock` on `build/<profile>-test.lock` before it generates C and holds it until it exits. A second run in the same profile waits. The descriptor is `O_CLOEXEC`, so a process that a test leaves behind does not hold the lock.[^lock]

### `std::test` is small and independent of `assert`

Its checks never follow `NDEBUG`. `debug_checks()` reports whether the build keeps `assert`, so a test of an `assert` can skip where there is none. `cove test` takes the profile as it is and adds no flag of its own. The compile command is the one `release-asserts` fixes, and the last `-DNDEBUG` or `-UNDEBUG` in it wins. The link command gets neither.

```text
<cc> -std=c2x -I <c dir> -I source [-I <dir>…] [-flto=auto] [-DNDEBUG] <package cflags> <[build] cflags> <profile cflags> <--cflag…>
```

| Build | Flags after the `-I` options | Asserts | `test::debug_checks()` | A test that needs asserts |
|---|---|---|---|---|
| `cove test` | `-g -O0` | on | true | runs |
| `cove test --release` | `-flto=auto -DNDEBUG -O2` | off | false | skipped |
| `cove test --release --cflag -UNDEBUG` | `-flto=auto -DNDEBUG -O2 -UNDEBUG` | on | true | runs, optimized |
| `cove test --release`, with `asserts = true` | `-flto=auto -O2` | on | true | runs, optimized |

`equal` takes a type that satisfies `ops::Eq` and `Show`. `Show` has impls for the built-in arithmetic types, `long double` included, and for `void *` and `const void *`. `equal<int *>` and `equal<char *>` do not compile: compare pointers as `equal<const void *>` and C strings with `equal_c_text`.[^show]

`std::test` gets `signal` through a new header module, `std::posix::signal`, as `std::mem::arena` gets `mmap` through `std::posix::mman`.

### What test-mocks builds on

This plan leaves these in place for the next one:

- `is_test_module` and `Program::is_test_build()` say where hooks and access to statics apply.
- `cove-test-main.c` is generated per test build and can define the hooks.
- `std::test` can gain `mock` and `unmock`. The skip status already reports a test as skipped, as mocking tests will be under `--release`.
- None of the three rejections concerns a static, a fake or a hook. Rule 3 forbids replacing a generic's function by an impl, which is the job of `mock`.
- The pragmas cover only test code, and a hook's generated casts are explicit.
- The check for `main` is one `if`. If `test-mocks` must reach the statics of the module that defines `main`, it replaces that check.

---

## Public API

### The command

```text
cove test [--release] [--filter TEXT] [--timeout N] [-j N] [--cc CMD] [--cflag FLAG] [--c-visibility V] [-Werror]
```

| Misuse | Message | Status |
|---|---|---|
| `cove test x_test.cove` | `'test' takes no file; it tests the project's *_test.cove files, and --filter selects among them` | 2 |
| `cove test -- x` | `'test' passes no arguments to tests; nothing may follow --` | 2 |
| `cove build --filter x` | `'--filter' and '--timeout' belong to 'cove test'` | 2 |
| `cove test --timeout 0` | `'--timeout' needs a positive number of seconds, not '0'` | 2 |
| no test file | `no *_test.cove files in source/` | 1 |
| `source/` unreadable | `cannot read 'source': <reason>` | 1 |
| test files without a test | `no [[test]] functions found` | 1 |
| a filter that matches nothing | `no test matches '<TEXT>'` | 1 |

Compiler errors:

```text
[[test]] marks an exported function 'void name()' with a body, at the file scope of a *_test.cove file in the source root (spec 7.8)
cove test supplies main: move what is tested out of the module with one (spec 7.8)
a test file takes no [[export]], which every test would share (spec 7.8)
a test file cannot replace '<name>' of a generic under test (spec 7.8)
note: the replaced '<name>' is here
warning: this test file has no [[test]] function
```

### `std::test`

```cove
export import std::error { Error };
export import std::libc::stddef { size_t };
export import std::string { Str };

enum Outcome : int { FATAL = -1, FAILED = 0, PASSED = 1 };

[[discardable]] inline Outcome check(bool ok);
[[discardable]] inline Outcome require(bool ok);                                    // stops the test
[[discardable, gnu::format(printf, 2, 3)]] Outcome checkf(bool ok, const char *format, ...args);
[[discardable]] Outcome succeeded(Error e);                                         // stops the test
[[discardable]] Outcome equal<T: ops::Eq + Show>(T got, T expected);
[[discardable]] Outcome equal_text(Str got, Str expected);
[[discardable]] Outcome equal_c_text(const char *got, const char *expected);       // null equals only null
T opaque<T>(T x);
inline bool debug_checks();
void expect_abort();
[[noreturn]] void skip(const char *reason);

trait Show { void show_value(char *out, size_t size) const; }

// For the generated C and std::test's own inline functions, not for tests:
struct Case { const char *name; void (*body)(); }
[[discardable]] inline Outcome report(Outcome outcome, const char *file, int line, const char *text);
void count_failure();
void print_failure(Outcome outcome, const char *file, int line, const char *text);
void unequal(const char *got, const char *expected);
void unequal_values<T: Show>(T got, T expected);
int run(int argc, char **argv, const Case *cases, size_t count);
```

### Compiler interfaces

```cpp
// src/program.h, in Program
std::vector<Module *> test_modules;     // the entries of a test build; empty in every other command
std::vector<const Symbol *> tests;      // by test module, then source order
bool is_test_build() const { return !test_modules.empty(); }

// src/modules/module_graph.h
bool load_tests(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program);

// src/sema/tests.h
bool is_test_module(const Module &module);
std::string test_name(const Symbol &test);      // "module::name"
bool collect_tests(Program &program);

// src/backend/cc.h (both move out of cc.cpp's anonymous namespace)
pid_t start_process(const std::vector<std::string> &argv, const std::string &output, unsigned time_limit = 0);
std::string take_log(const std::string &log);

// src/project/test_runner.h
inline constexpr unsigned DEFAULT_TEST_TIMEOUT = 10;
bool find_test_files(const std::string &root, std::vector<std::string> &files);
bool lock_test_build(const std::string &out);
std::vector<const Symbol *> select_tests(const Program &program, const std::string &filter);
bool run_tests(const std::string &exe, const std::vector<const Symbol *> &tests, int jobs, unsigned timeout);
```

---

## Internal Structure

The generated main of a test build:

```c
/* Generated by cove from source/score_test.cove. Do not edit. */
#include "std__test.cove.h"
#include "score_test.cove.h"

static const struct std__test__Case cases[] = {
    { "score_test::clamps_high_scores", score_test__clamps_high_scores },
};

int main(int argc, char **argv) {
    return std__test__run(argc, argv, cases, sizeof(cases) / sizeof(cases[0]));
}
```

Four points are easy to get wrong:

- **An exported name is found by its spelling.** Every mangled name holds `__` and no `[[export]]` name may (spec 3.6). A symbol of a test module with a C name that is not empty and lacks `__` is therefore exported. No attribute search is needed.
- **Test modules are collected first**, as they are the first modules loaded. `Program::tests` still needs a sort by source offset within each module, because a module's scope is a hash map.
- **`std::test` is loaded even if no test imports it**, through an `Import` with the path `std::test` and no location.
- **The log is a file, not a pipe**, so a grandchild that inherits it cannot keep the runner waiting.

The code for these is in [Addendum: Compiler code](#addendum-compiler-code).

---

## Ordered Implementation Steps

Write each step's test before its code where the step names one. Give every function the doc comment `~/.claude/CODE_CONVENTIONS.md` asks for.

1. **Check the base.**
   - `plans/implemented/` holds `generic-inline.md`, `mkdocs-site.md` and `release-asserts.md`.
   - `make test` passes. Note its count, `N`.
   - `grep -c '\.asserts"' src/project/project.cpp` prints 2 and `make test` runs `project/test_asserts`, which checks that `--release --cflag -UNDEBUG` keeps the asserts. Step 11 depends on that.
   - Keep a copy of this `cove` and `lib/` for the comparison in Verification.

2. **Create the two std modules.** `lib/std/posix/signal.cove` is a comment and `import c "signal.h";`, shaped as `lib/std/posix/mman.cove`. `lib/std/test.cove` is [Addendum: std::test](#addendum-stdtest).
   - Check: a file holding `import std::test;` passes `cove emit -Werror`.

3. **Write the feature's test.** Create `tests/project/test_cove_test.sh` from [Addendum: The feature's test](#addendum-the-features-test).
   - Check: it fails, since `test` is not a command.

4. **Consume the attribute and load test builds.**
   - [`is_cove_attribute`](src/parse/ast.cpp#L33): add `test`. Update the comment at [src/parse/ast.h:107](src/parse/ast.h#L107).
   - [src/program.h:74](src/program.h#L74): add the two fields and `is_test_build()` after `entry`.
   - [`ModuleLoader::load`](src/modules/module_graph.cpp#L46): split it into private `add_entry(file)` and `load_imports()`. Add public `load_tests(files)`.
   - Beside `BuildOrder`, add `search_dirs` (the start of `load_program` that sets `module_dirs` and the directory list) and `finish_graph` (its end that computes the build order and re-exports). Use both in `load_program` and the new free `load_tests`.
   - Check: `make test` still passes except the new script.

5. **Add the semantic checks.** Create `src/sema/tests.h` and `src/sema/tests.cpp` per the addendum. In [`generate_c`](src/main.cpp#L310), call `collect_tests` directly after `collect_declarations` succeeds.
   - Check: `cove emit` of a `stray.cove` holding `[[test]] void never() {}` fails with `[[test]] marks`.

6. **Change the backend.**
   - [`call_text`](src/backend/c_printer.cpp#L233): include `program.h`, and add `c_string` and `check_site_text` above its doc comment, leaving that comment on `call_text`. Return `check_site_text(expr, out + ")")`. `return out + ")";` occurs twice in the file, and only `call_text`'s changes. Add "A check is wrapped in its report (spec 7.8)." to its comment.
   - [`emit_module_source`](src/backend/emit_c.cpp#L830): add `bool is_test_code`. Write the pragmas around the loop over `module.ast.items`, before the copies are emitted. [`emit_program`](src/backend/emit_c.cpp#L893) passes `program.is_test_build() && is_test_module(*module)`.
   - Add `TEST_MAIN_FILE`, `"cove-test-main.c"`: no module name holds `-`. Add `emit_test_main`. In `emit_program`, before [`remove_stale_files`](src/backend/emit_c.cpp#L935), write it when `program.tests` is not empty and add it to `written` and `c_files`.
   - Check: `make` is clean of clang-tidy errors.

7. **Share the process helpers.** Move [`start_process`](src/backend/cc.cpp#L46) and [`take_log`](src/backend/cc.cpp#L156) below the [anonymous namespace](src/backend/cc.cpp#L246), declare them in `cc.h` with `#include <sys/types.h>`, and give `start_process` its `time_limit`: if it is not 0, the child reads `/dev/null` and calls `alarm(time_limit)` before `execvp`.

8. **Create the runner**, `src/project/test_runner.h` and `.cpp`, per Public API and the addendum.

9. **Wire the driver** in `src/main.cpp`.
   - `USAGE`: the command line and the two options of [Documentation Impact](#documentation-impact).
   - `Options`: `std::string filter;` and `unsigned timeout = 0;`, 0 meaning not given.
   - [`parse_options`](src/main.cpp#L138) and `take_option_value`: the two options. [`check_mode_options`](src/main.cpp#L182): the three usage errors, first in its chain.
   - Add `load(opts, project, program)`, which replaces the [`loaded` expression](src/main.cpp#L443), and `test_project`, called before [`build_project`](src/main.cpp#L457). Add `test` to the [known commands](src/main.cpp#L533).
   - Check: `project/test_cove_test` passes with gcc and clang, and `make test` passes with `N + 1`.

10. **Count the budget.** At most 420 net code lines in `src/`. Report the total with blanks and comments too.

11. **Start `tests/std` and run it from `make test`.**
    - Create `tests/std/cove.project` and move `tests/run/std_error` to `tests/std/source/error_test.cove` by [The migration](#addendum-the-migration). Delete `tests/run/std_error/`.
    - In `tests/run.sh`, add the loop and header line of that addendum before the project scripts' loop.
    - Add `/tests/std/build/` to `.gitignore`.
    - Check: `make test` passes with `N + 3`.

12. **Move std::text** to `tests/std/source/text/utf8_test.cove` and `text/ascii_test.cove`. Delete `tests/run/std_text/`. Check: `N + 2`.

13. **Move std::mem** to `tests/std/source/mem/arena_test.cove`, `mem_test.cove` for `mem::heap` and the `Allocator`, and the helper `arena_only.cove`. Add the test of `grow_top`'s assert. Delete `tests/run/std_mem/` and `tests/project/test_std_mem.sh`, whose `-DNDEBUG -O2` build the release run covers. Check: `N`.

14. **Move std::vec** to `tests/std/source/vec_test.cove`, with the `at(len())` test. In `tests/project/test_std_vec.sh`, emit the addendum's `copies.cove` in place of the run test. Its `past.cove` loop stays: `release-asserts` relies on it for a single file keeping its asserts. Delete `tests/run/std_vec/`. Check: `N - 1`.

15. **Move std::pool** to `tests/std/source/pool_test.cove`, with the null-handle tests of `at` and `remove`. Change `tests/project/test_std_pool.sh` the same way and delete its `null.cove` loop. Delete `tests/run/std_pool/`. Check: `N - 2`.

16. **Move std::string** to `tests/std/source/string_test.cove`. Delete `tests/run/std_string/`. Check: `N - 3`.

17. **Move most of std::io** to `tests/std/source/io_test.cove`. `tests/run/std_io/` keeps what can only be seen on standard output: the first block of its `main`, through the line that prints `written.failed()`, and the final `stdout.flush()` line. Its `expected.txt` becomes the old file's first eight lines and its last. `tests/project/test_std_io.sh` stays. Check: `N - 3`.

18. **Write the user documents** per Documentation Impact.
    - Check: `make test` passes with `N + 1`, as four new whole-file examples compile. `make docs` passes if MkDocs is installed.

19. **Update CLAUDE.md, NOTES.md and ROADMAP.md** per Documentation Impact. Check: `make test` passes, and `grep -n 'cove test' CLAUDE.md NOTES.md ROADMAP.md` finds all three.

20. **Verify** per Verification.

Give each of steps 11 to 17 a commit of its own, separate from the compiler's.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/test.cove` |
| Create | `lib/std/posix/signal.cove` |
| Create | `src/sema/tests.h`, `src/sema/tests.cpp` |
| Create | `src/project/test_runner.h`, `src/project/test_runner.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/program.h` |
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/modules/module_graph.h`, `src/modules/module_graph.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/cc.h`, `src/backend/cc.cpp` |
| Create | `tests/project/test_cove_test.sh` |
| Create | `tests/std/cove.project` |
| Create | `tests/std/source/error_test.cove`, `io_test.cove`, `mem_test.cove`, `pool_test.cove`, `string_test.cove`, `vec_test.cove`, `arena_only.cove` |
| Create | `tests/std/source/mem/arena_test.cove`, `tests/std/source/text/utf8_test.cove`, `tests/std/source/text/ascii_test.cove` |
| Modify | `tests/run.sh`, `.gitignore` |
| Modify | `tests/run/std_io/main.cove`, `tests/run/std_io/expected.txt` |
| Modify | `tests/project/test_std_vec.sh`, `tests/project/test_std_pool.sh` |
| Delete | `tests/project/test_std_mem.sh` |
| Delete | `tests/run/std_error/`, `std_mem/`, `std_vec/`, `std_pool/`, `std_string/`, `std_text/` |
| Create | `docs/std/test.md` |
| Modify | `docs/std/README.md`, `docs/std/posix.md` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/tour.md`, `docs/from-c.md`, `docs/build.md` |
| Modify | `README.md`, `mkdocs.yml` |
| Modify | `CLAUDE.md`, `NOTES.md`, `ROADMAP.md` |

The `Makefile` stays. `make test` reaches `tests/std` through `tests/run.sh`.

---

## Expected Behaviour

Automated, in `tests/project/test_cove_test.sh` (P), `make test`'s std runs (S) or the document check (D):

| Case | Expected | Test |
|---|---|---|
| The fixture of 19 tests, gcc and clang, debug and release, strict flags | `4 passed, 14 failed, 1 skipped` each time | P |
| A failed `equal<int>(250, 100)` | file, line, the source line, `got: 250`, `expected: 100` | P |
| A failed `checkf` | its message under the check | P |
| A failed `require` or `succeeded` | the test stops; `succeeded` prints the error's message | P |
| `equal_c_text(nullptr, "(null)")` | fails | P |
| A crash | fails, with what it printed before | P |
| `exit(0)` inside a test | fails | P |
| `expect_abort()` and no abort, or an abort after a failed check | fails | P |
| `skip` after a failed check | fails | P |
| A test reading stdin | gets end of file at once | P |
| `alarm(0)` or an ignored `SIGALRM`, then a hang | killed and reported as timed out; the run returns | P |
| A loop that prints | killed at 1 MiB | P |
| A process a test leaves behind | neither the run nor the next one waits for it | P |
| One test run directly, as gdb does | 0 for a pass, 1 for a failure, 2 and the list for an unknown name | P |
| An exact filter | that test alone | P |
| No files, no tests, no match | the messages above, status 1 | P |
| A file argument, arguments after `--`, the options on another command, `--timeout 0` | status 2 | P |
| Two runs at once in one project | both print every failure's output | P |
| A broken test file in `source/`, no `std/test.cove` in the system directory | `cove build` succeeds | P |
| Each bad `[[test]]` shape | the `[[test]]` error | P |
| `main`, `[[export]]` on a function or variable, a replaced generic function | the three errors | P |
| A test's trait impl on a production instance | the orphan rule's error | P |
| A test file with no test | the warning | P |
| A fake with a production trait; a helper on an instance that hides nothing; hiding in the test's own generic | compile and pass | P |
| `equal<int>` of an `unsigned long` or a `double` | C compile errors | P |
| `equal<char *>` | a Cove error: no `Show` | P |
| `equal<long double>`, `equal<const void *>` of an `int *` | compile and pass | P |
| std's behaviour in debug | all pass | S |
| std's behaviour in `--release`, so with asserts off | pass; a test that needs asserts skips | S |
| a single file keeps its asserts | as `release-asserts` left it | `test_std_vec.sh` |
| std's behaviour in `--release --cflag -UNDEBUG` | pass, with the assert tests run | S |
| The documents' examples | compile with `-Werror` | D |

Manual, in Verification: gdb, the unchanged normal build and the time for 1,000 tests.

---

## Verification

- `make` and `make PROFILE=release` are clean. `make test` passes with `N + 1` after step 18.
- The budget count of step 10 holds.
- **A normal build is unchanged.** For every `tests/run/*/main.cove` of the start point, emit with the compiler of step 1 and the new one, both with step 1's `lib/` as `COVE_HOME`. `diff -r -x cove-c-headers.cache` shows nothing. The prototype gave 58 of 58.
- **Nothing more is read.** `strace -f -e trace=openat cove build` in a project with a test file shows no open of that file or of `std/test.cove`.
- **The test tests something.** Make `report_test` count every test as passed: `project/test_cove_test` fails. Put it back.
- **Both compilers are used.** `command -v gcc clang` finds both, since the script skips a missing one.
- **std on both compilers.** In a copy of `tests/std`, run the three rows of the matrix with `--cc gcc` and `--cc clang`.
- **gdb.** In the project of `docs/std/test.md`, `gdb --args build/debug-test/<name> score_test::clamps_high_scores` stops at a breakpoint in `score__clamp`, with the test's `.cove` line in the backtrace.
- **Scale.** 100 files of 10 tests run in a few seconds. The prototype, built in release, took 1.3 s cold and 0.7 s built.
- After the tests, `pgrep -f 'build/(debug|release)-test/'` finds nothing once ten seconds have passed.

---

## Documentation Impact

Keep Python-Markdown's rules that `mkdocs-site` adds to CLAUDE.md: a blank line before every list, four spaces inside a list item.

### `docs/spec.md`

Add after 7.7, as 7.8, so that section 9 keeps its number:

````markdown
### 7.8 Tests

A test is a function marked `[[test]]` in a test file: a module of the source root whose name ends in `_test`, such as `scores_test` from `scores_test.cove`. `cove test` builds the project's test files into one program, the test build ([Building Cove programs](build.md#testing)). Every other build ignores the files it does not import.

- `[[test]]` takes no arguments and marks an exported function `void name()` with a body, at file scope and without type parameters. Anywhere else it is an error, in every build.
- `[[test]]` is consumed by Cove and changes nothing about the function.
- A test build has a `main` of its own, so a module in it that defines `main` is an error.
- In a test build a test file takes no `[[export]]`, and no function of its impls on one instance may hide a function of a module that is not a test file (8.6): either would change the code under test for every test. Impls on the test file's own types, and functions that hide nothing, are allowed.
- In a test build a narrowing conversion in a test file's own code is an error of the C compiler (`-Wconversion` without `-Wsign-conversion`). Copies of generic and `inline` functions are compiled as in any build.
- **Checks:** a direct call of a function of `std::test` whose result is `std::test`'s `Outcome` passes that result through `std::test::report`, with the call's file, line and the text of that line. The enum and `report` are a language item, recognized by module and name as `Str` is (7.7). Calls inside `std::test` are left alone.

```c
std__test__report__inline__(std__test__check__inline__(n == 1), "source/a_test.cove", 8, "test::check(n == 1);");
```
````

In 8.6's **Hiding** paragraph, after the sentence that starts "The hiding function must have the hidden one's signature", add: "In a test build a test file's function may not hide one of a module under test (7.8)."

### `docs/rationale.md`

Add before "## The standard library":

````markdown
## Tests

A `[[test]]` function in a `*_test.cove` file beside the code is a test, and `cove test` runs each in a process of its own. Rules: [spec 7.8](spec.md#78-tests).

```cove
// clamp_test.cove
import std::test;

static int clamp(int score) {
    return score > 100 ? 100 : score;
}

[[test]] void clamps() {
    test::check(clamp(250) == 100);
}
```
```c
// generated C, abridged
void clamp_test__clamps(void) {
    std__test__report__inline__(std__test__check__inline__(clamp_test__clamp(250) == 100), "source/clamp_test.cove", 9, "test::check(clamp(250) == 100);");
}
// cove-test-main.c
static const struct std__test__Case cases[] = {
    { "clamp_test::clamps", clamp_test__clamps },
};
int main(int argc, char **argv) {
    return std__test__run(argc, argv, cases, sizeof(cases) / sizeof(cases[0]));
}
```

**Why.** C has no test runner, so each project picks a framework and registers every test a second time, or finds them with macros and linker tricks. The compiler already knows every function, so it writes the table. It also knows where each check is written, so a check needs no macro to report its file, line and text. A process per test keeps a crash, a hang or changed global state in that one test, and starting it by exec leaves the test a clean process for threads and debuggers. The checks are not `assert`, so a release run still checks.

**Cost.** None in a normal build: test files and `std::test` are not read. A test build is one program, so one test file that does not compile stops all tests. With optimization a passing check is a compare and a branch where the C compiler inlines it, and each test costs one process: 1,000 trivial tests ran in under two seconds.

**Not chosen.**

- One program per test file: 100 files took about 30 times as long to build and run.
- `fork` without exec: the child inherits the runner's state, and gdb cannot start one test.
- Registration by constructors or linker sections: a static library loses them.
- Tests inside the module they test: every build would read them.
- A text form for every type: `equal` prints built-in types until std has formatting.
````

### `docs/tour.md`

Before "## 10. Where next":

````markdown
### Testing it

A test is a function marked `[[test]]` in a `*_test.cove` file beside the code. In a project with `geo.cove` in `source/`, this is `source/geo_test.cove`:

```cove
// geo_test.cove
import geo { Vec2, distance };
import std::test;

[[test]] void distance_of_a_3_4_5_triangle() {
    Vec2 a = { 0, 0 };
    Vec2 b = { 3, 4 };
    test::equal<float>(distance(a, b), 5);
}
```

`cove test` runs each test in a process of its own and shows a failed check's file, line, text and values ([std::test](std/test.md), [Testing](build.md#testing)).
````

Add `std::test` to the module list in section 10.

### `docs/from-c.md`

A row in the C-patterns table, after the `va_list` row:

````markdown
| A `main` of `assert`s, or a test framework's `RUN_TEST(f)` list | `[[test]] void f()` in a `*_test.cove` file, run by `cove test` | [Tests](rationale.md#tests) |
````

### `docs/build.md`

- Layout: `build/debug-test/` and `build/release-test/`, "output of `cove test` (see Testing)".
- Commands table: `cove test` | "build and run the tests of `source/`" | "error".
- Options table: `--filter TEXT` | "`cove test` only: the tests whose `module::name` contains `TEXT`, or just the one named exactly `TEXT`". `--timeout N` | "`cove test` only: seconds each test may run (default: 10)".
- `cove help` gets the same: `test        build the project's *_test.cove files and run each [[test]] in a process of its own`, `--filter TEXT     test: only the tests whose module::name contains TEXT, or is exactly TEXT`, `--timeout N       test: seconds each test may run (default: 10)`.
- A section "## Testing" after Commands, with:
    - the project layout and one failing run's output, as `console`, such as this one of the std::test page's example with `clamp` broken:

        ```console
        $ cove test -j 1
        FAIL score_test::clamps_high_scores (1 ms): exit status 1
        source/score_test.cove:6: check failed: test::equal<int>(score::clamp(250), 100);
               got: 250
          expected: 100
        ok   score_test::tens_checks_its_argument (1 ms)
        1 passed, 1 failed, 0 skipped
        ```

    - the table of how a child ends and the filter rule, from this plan;
    - `--release` uses the release profile, whose `asserts` is off by default; `--cflag -UNDEBUG` keeps them for one run, as build.md's `asserts` paragraph says;
    - the gdb command, and that a run without a name lists the tests;
    - tests run in the project directory, at once, in no fixed order: give files their own names, or use `-j 1`;
    - a second run waits for the first through the `.lock` file;
    - sanitizers: pass `-fsanitize=…` in both `cflags` and `ldflags`, with `-fno-sanitize-recover=all`, or UBSan only prints and the test passes;
    - the limits: symlinked directories are not searched, and a test file that is not found is silent.

### `docs/std/test.md`, new

The page starts with this text and examples, which were compiled and run:

````markdown
# std::test

[The standard library](README.md)

`std::test` is what a test calls. A test is an exported `void name()` marked `[[test]]` in a `*_test.cove` file beside
the code it tests (spec 7.8), and [`cove test`](../build.md#testing) runs each in a process of its own.

```cove
// score.cove
import std::libc::assert;

/** score, at most 100. */
int clamp(int score) {
    return score > 100 ? 100 : score;
}

/** The whole tens in score, which must not be negative. */
int tens(int score) {
    assert(score >= 0);

    return score / 10;
}
```

```cove
// score_test.cove
import score;
import std::test;

[[test]] void clamps_high_scores() {
    test::equal<int>(score::clamp(250), 100);
}

[[test]] void tens_checks_its_argument() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    test::expect_abort();
    (void)score::tens(test::opaque<int>(-1));
}
```
````

`cove test` then gives `2 passed, 0 failed, 0 skipped`, and `cove test --release` `1 passed, 0 failed, 1 skipped`. The rest of the page follows the other std pages:

- A table of the functions of Public API with what each does on failure and its cost. Leave out the group marked "for the generated C".
- The types `equal` prints, and what to use for the others: `check`, `equal_text`, `equal_c_text`, `equal<const void *>`. `Show` is replaced when `std::fmt` comes.
- The conversion rule, with the table of this plan.
- A reported line is the line where the call starts, so a call over several lines shows its first.
- Limits: any abort satisfies `expect_abort`; a check in a forked child or through a function pointer; a header a test imports can define `NDEBUG` for the code under test; a floating `equal` is `==`, so NaN equals nothing.

### `docs/std/README.md`, `docs/std/posix.md`, `mkdocs.yml`

- An index line after `std::pool`'s: "[`std::test`](test.md), what unit tests call: checks that `cove test` reports with their file, line and text."
- `posix.md`'s table: `std::posix::signal` | `signal.h`.
- `mkdocs.yml`: `- std/test.md` after `- std/pool.md`. The site's rationale then shows one more tab set, 18.

### `README.md`

- A feature line before the standard library's: "Tests: `[[test]]` functions beside the code, run by `cove test`, with no framework and no cost to a normal build ([why](docs/rationale.md#tests))."
- Add `std::test` to the standard library's line. The sentence "A program with several files is a project" gains ", and `cove test` runs its tests".

### `CLAUDE.md`

- `make test`'s bullet, before the project scripts: "`tests/std`, std's behaviour tests, must pass `cove test` in debug, `--release` and `--release --cflag -UNDEBUG`, run in a copy;".
- CLI: add `test`.
- Architecture, a new item 8, **Tests**: entries and `Program::test_modules` (`load_tests`), `collect_tests` and its three rules, `check_site_text`, the pragmas of `emit_module_source`, `emit_test_main`, and the runner (`src/project/test_runner.cpp`) with statuses 96 and 97, which `lib/std/test.cove` repeats.
- A decisions bullet, **Tests**, in three labelled parts: user decisions (two plans, mocks and white-box access in the second, the `asserts` profile that `cove test` follows); proposals accepted with the request (4 to 8 above); plan choices (everything else, named briefly).
- Known gaps, the list under Non-Goals' "Known gaps".

### `NOTES.md`, `ROADMAP.md`

- NOTES: the features row linking `plans/implemented/cove-test.md`, the status sentence (`cove test`, `std::test`, where std's tests live) and the test count. In item 10 of "What is left", "and the run tests build at `-O0`" becomes "and `tests/std`'s release runs, which are `-O2`, hit it in none of their tests".
- ROADMAP: mark `cove test` done in "Alongside the library" and in the recommended order, and add `std::test` to "Today std holds".

---

## Potential Challenges

- **The conversion error in migrated tests.** Name the value's own type (`equal<size_t>`, `equal<ptrdiff_t>`) or cast where the test means it. All seven std programs, wrapped whole as tests, compiled under the pragmas with both compilers.
- **gcc's false warnings with optimization.** `String` draws `-Wstringop-overflow` at `-O2`, printed during the LTO link, where it does not fail the build. If a moved test draws such a warning while compiling, pass the value that triggers it through `test::opaque`. Add no warning flag to `tests/std`.
- **`generic-inline` changes `call_text`.** The wrap is around its final result, so it applies whatever the callee's name.
- **`mkdocs-site` changes `tests/run.sh` and the Markdown rules.** Place the std loop by the words "for script in tests/project", and check the new page with `make docs`.
- **The status numbers are in two files.** The fixture's fixed totals fail if 96 or 97 differ between `test_runner.cpp` and `std::test`.
- **`COVE_HOME` from an older install** has no `std::test`. `cove test` then stops with `cannot find module 'std::test'`, which is correct.
- **Under a sanitized cove, forking is slow**, about 50 ms a test. Measure time with a release build.
- **A helper variable or function that only an assert reads** is unused in the release std run, and `-Werror` stops it. Read it with a check, or in both branches of the `debug_checks` guard.
- **`release-asserts` removes user asserts in release**, also ones a test relies on. Such a test uses the `debug_checks` guard. `expect_abort` without it fails with "expected an abort, but the test returned".
- **A build directory inside `tests/std`.** `make test` works in a copy, but running `cove test` there by hand makes one, and `.gitignore` ignores only the root's `build/`. Step 11 adds `/tests/std/build/` to it.

---

## Critical Files

- [src/main.cpp:394](src/main.cpp#L394) `build_project`: the precedent of the driver.
- [src/backend/cc.cpp:169](src/backend/cc.cpp#L169) `run_parallel`: the precedent of the runner.
- [src/modules/module_graph.cpp:387](src/modules/module_graph.cpp#L387) `load_program`, and the loader at line 46.
- [src/sema/check_expr.cpp:41](src/sema/check_expr.cpp#L41) `is_std_str`: the precedent of the language item.
- [src/sema/impls.cpp:152](src/sema/impls.cpp#L152) `hiding_function`: what rule 3 asks.
- [src/backend/emit_c.cpp:830](src/backend/emit_c.cpp#L830) `emit_module_source` and `emit_program`.
- [lib/std/posix/mman.cove](lib/std/posix/mman.cove): the precedent of `std::posix::signal`.
- [tests/run.sh](tests/run.sh) and [tests/project/lib.sh](tests/project/lib.sh): the test layout.
- `plans/implemented/release-asserts.md`, `plans/implemented/mkdocs-site.md`, spec 3.5, 3.6 and 8.6.

---

## Non-Goals

- **Mocking, and access to another module's statics:** `test-mocks`.
- **The `asserts` key:** `release-asserts`.
- **Single-file tests, `--list`, test tags, fixtures, parameterized tests, benchmarks, coverage and machine-readable output.**
- **Printing structs in `equal`, and relaxing the orphan rule:** after `std::fmt`.
- **Testing a module that defines `main`.** Move the code out of it.
- **Moving compiler tests.** The other run tests, errors, diagnostics, deps, project scripts and document blocks stay.
- **Moving `tests/run/std_libc`, `std_libc_mixed` and `std_libc_topics`.** They test C header imports and stay as single files, which keep their asserts. The first and last would not build under the strict flags with `NDEBUG`, as `release-asserts` found: their variable `now` is read only by an assert.

Known gaps, for CLAUDE.md:

- Any abort satisfies `expect_abort`, also another assert or a sanitizer's abort.
- A header or module reached from tests, the C headers of `std::test` included, can change the C of the code under test through a macro such as `NDEBUG` or a declared name, as `cove_types.h` is shared (the existing header gap).
- A failed check in a forked child does not fail the test. A check through a function pointer or a name in parentheses reports no place, and `require` there does not stop.
- A test can fake a pass with `_Exit(96)`.
- UBSan that recovers only prints, so the test passes. An exit by `skip` or `expect_abort` runs no leak check.
- `[[test]]` in a file that no build loads is silent, as is one on a block-scope declaration, a struct or a trait's function. A misspelled attribute draws only the C compiler's warning.
- Test files in symlinked directories are not found.
- The conversion rule misses `bool`, signedness, and code in copies and helper modules. It also covers what a test file `#include`s.
- The three rejections do not cover a helper module that only tests import.
- A process a test starts is not killed with it. If cove is killed, a test that cancels its alarm keeps running.
- Two test files cannot implement one trait for the same type, as they share a program.
- `cove clean` during a run is not guarded. A test that runs `cove test` on its own project waits for the lock and is killed at its timeout.

---

## Addendum: The problems found in the spike

An earlier spike showed these. Each has its answer here.

| Problem | Answer | Where |
|---|---|---|
| A test that cancels or ignores the alarm hangs the run | fixed: the parent kills | One process per test |
| `equal<int>` passes on a converted value | fixed, except `bool` and signedness, which are gaps | A narrowing conversion |
| A test's impl silently replaces a generic's method | rejected | What a test build rejects |
| A test's `[[export]]` replaces a C function | rejected | What a test build rejects |
| Concurrent runs lose output and share a build directory | fixed: they take turns | Concurrent runs |
| `equal` lacks `long double`, `char *`, `int *` | `long double` and `const void *` added; text and typed pointers rejected on purpose | `std::test` |
| A file argument without the suffix was accepted | rejected: no single-file mode | A test build |
| Arguments after `--` ignored; `--list` wrote C; a misplaced comment | rejected; dropped; fixed | Public API, step 6 |
| Any abort, `NDEBUG` from a header, a forked child, UBSan, an unloaded file | known gaps | Non-Goals |

---

## Addendum: Compiler code

Copied from the prototype, which built clean under clang-tidy and passed the tests below.

`src/modules/module_graph.cpp`, in `ModuleLoader`:

```cpp
    /** Load each test file as an entry, std::test, and what they import, transitively. */
    bool load_tests(const std::vector<std::string> &files) {
        for (const std::string &file : files) {
            Module *module = add_entry(fs::path(file).lexically_normal());

            if (module == nullptr) {
                return false;
            }

            _program.test_modules.push_back(module);
        }

        _program.entry = _program.test_modules.front();

        // The generated main calls std::test::run, so it is loaded whether a test imports it or not.
        Import runner;
        runner.path = {std::string(STD_SEGMENT), "test"};

        return find_or_add(runner) != nullptr && load_imports();
    }
```

`src/sema/tests.cpp`. `is_test_module` is `module.in_source_root && module.name.ends_with(TEST_MODULE_SUFFIX)`, the suffix being `_test`. `test_name` is `test.module->name + "::" + test.name`. The file includes `<algorithm>` and `<span>`.

```cpp
/** The `[[test]]` of any declaration of a module's function or variable, or null. */
const Attribute *test_attribute(const Symbol &sym) {
    const Attribute *attr = nullptr;

    for (const Decl *decl : {sym.definition, sym.decl}) {
        if (decl != nullptr && decl->group != nullptr) {
            attr = attr != nullptr ? attr : find_attribute(decl->attrs, "test");
            attr = attr != nullptr ? attr : find_attribute(decl->group->attrs, "test");
        }
    }

    return attr;
}

/** Whether `sym` can be a test: an exported `void name()` with a body, at file scope, and not generic. */
bool is_test_shaped(const Symbol &sym) {
    if (sym.kind != SymbolKind::Function || sym.is_static || sym.impl != nullptr || sym.definition == nullptr ||
        sym.is_generic()) {
        return false;
    }

    const Type &type = *sym.definition->type;

    return type.params.empty() && !type.variadic && !sym.definition->has_va_param() &&
           type.base->kind == TypeKind::Builtin && type.base->builtin == BuiltinKind::Void;
}

/** The function of a module under test that `sym`, of an impl on one instance, would hide (spec 8.6), or null. */
const Symbol *replaced_function(const ImplTable &impls, const Symbol &sym) {
    const SemType *type = sym.impl != nullptr ? sym.impl->type->type : nullptr;

    if (type == nullptr || type->kind != SemKind::Tag) {
        return nullptr;
    }

    const Symbol *hidden = hiding_function(impls, *type->tag->sym, sym);

    return hidden != nullptr && !is_test_module(*hidden->module) ? hidden : nullptr;
}

/** Report `sym` if a test build cannot hold it. Returns false after an error. */
bool check_test_build(const Program &program, const Symbol &sym) {
    if (sym.c_name == "main") {
        error(sym.loc, "cove test supplies main: move what is tested out of the module with one (spec 7.8)");

        return false;
    }

    if (!is_test_module(*sym.module)) {
        return true;
    }

    // Every mangled name holds `__`, and no [[export]] name does (spec 3.6).
    if (!sym.c_name.empty() && sym.c_name.find("__") == std::string::npos) {
        error(sym.loc, "a test file takes no [[export]], which every test would share (spec 7.8)");

        return false;
    }

    if (const Symbol *hidden = replaced_function(program.impls, sym)) {
        error(sym.loc, "a test file cannot replace '" + sym.name + "' of a generic under test (spec 7.8)");
        note(hidden->loc, "the replaced '" + hidden->name + "' is here");

        return false;
    }

    return true;
}

/** Check one symbol and, in a test build, record it if it is a test. Returns false after an error. */
bool check_symbol(Program &program, const Symbol &sym) {
    bool ok = !program.is_test_build() || check_test_build(program, sym);
    const Attribute *attr = test_attribute(sym);

    if (attr == nullptr) {
        return ok;
    }

    if (!is_test_module(*sym.module) || attr->has_args || !is_test_shaped(sym)) {
        error(attr->loc, "[[test]] marks an exported function 'void name()' with a body, at the file scope of a "
                         "*_test.cove file in the source root (spec 7.8)");

        return false;
    }

    if (program.is_test_build()) {
        program.tests.push_back(&sym);
    }

    return ok;
}

bool collect_tests(Program &program) {
    bool ok = true;

    for (const auto &module : program.modules) {
        size_t first = program.tests.size();

        for (const auto &[name, sym] : module->scope.symbols) {
            ok = check_symbol(program, *sym) && ok;
        }

        for (const auto &sym : module->scope.impl_functions) {
            ok = check_symbol(program, *sym) && ok;
        }

        if (ok && program.is_test_build() && is_test_module(*module) && program.tests.size() == first) {
            warning(Loc{.file = module->file.get(), .line = 1, .col = 1}, "this test file has no [[test]] function");
        }

        // In source order: a scope is a hash map.
        std::ranges::sort(std::span(program.tests).subspan(first), {}, [](const Symbol *sym) { return sym->loc.offset; });
    }

    return ok;
}
```

`src/backend/c_printer.cpp`. The inline copy's name is written out, as `emit_test_main` writes `std__test__run`:

```cpp
/** A C string literal of `text`, a source line or path, with `?` escaped so that gcc sees no trigraph in it. */
std::string c_string(std::string_view text) {
    std::string out = "\"";

    for (char c : text) {
        out += c == '"' || c == '\\' || c == '?' ? "\\" : "";
        out += c;
    }

    return out + "\"";
}

/**
 * A call of a std::test function that returns an Outcome, wrapped in std::test::report with the call's file, line and
 * source line (spec 7.8). std::test's own calls are left alone, so only the place in the caller is reported. It is a
 * language item, recognized by module and name as std's Str is (spec 7.7).
 */
std::string check_site_text(const Expr *expr, std::string call) {
    const SemType *type = expr->sem;
    const Symbol *result = type != nullptr && type->kind == SemKind::Tag ? type->tag->sym : nullptr;
    const Symbol *callee = expr->lhs->name.sym;
    const Module *lib = callee != nullptr ? callee->module : nullptr;
    const Loc &loc = expr->lhs->loc;

    if (lib == nullptr || lib->name != "std::test" || result == nullptr || result->module != lib ||
        result->name != "Outcome" || callee->name == "report" || loc.file == lib->file.get()) {
        return call;
    }

    std::string_view line = loc.file->line_text(loc.line);
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));

    return "std__test__report__inline__(" + call + ", " + c_string(loc.file->path) + ", " +
           std::to_string(loc.line) + ", " + c_string(line) + ")";
}
```

`src/backend/emit_c.cpp`:

```cpp
/**
 * Around a test file's own code in a test build (spec 7.8): a narrowing conversion is an error, so that equal<int> of a
 * long cannot pass by converting it. gcc and clang both read these; -Wsign-conversion is left off, as `5` for a size_t
 * would need a cast.
 */
constexpr std::string_view TEST_CODE_START = "#pragma GCC diagnostic push\n"
                                             "#pragma GCC diagnostic error \"-Wconversion\"\n"
                                             "#pragma GCC diagnostic ignored \"-Wsign-conversion\"\n";
constexpr std::string_view TEST_CODE_END = "#pragma GCC diagnostic pop\n";

std::string emit_module_source(const Module &module, Instances &instances, bool is_test_code) {
    instances.start_module();
    CWriter declarations;
    emit_declarations(declarations, module, true);
    CWriter code;
    code.write(is_test_code ? TEST_CODE_START : "");

    for (const DeclGroup *group : module.ast.items) {
        if (group->kind == GroupKind::StaticAssert) {
            code.sync(group->loc);
            code.write(group_text(*group, 0) + "\n");
        } else {
            emit_top_level_group(code, *group);
        }
    }

    // The copies stay outside: production generics must compile as they do in a normal build.
    code.write(is_test_code ? TEST_CODE_END : "");
    GenericCopies copies = emit_generic_copies(module, instances);

    if (code.text().empty() && copies.definitions.empty()) {
        return "";
    }

    CWriter head;
    head.write(generated_banner(module.file->path));
    head.write("#include \"" + module.mangle_prefix + MODULE_HEADER_SUFFIX + "\"\n");
    head.write(copies.includes + "\n");

    return head.text() + declarations.text() + copies.prototypes + code.text() + copies.definitions;
}

/** A test build's main: the table of its tests, by `module::name`, handed to std::test::run. */
std::string emit_test_main(const Program &program) {
    std::string out = generated_banner(program.entry->file->path) + "#include \"std__test.cove.h\"\n";
    std::string cases;

    for (const Module *module : program.test_modules) {
        out += "#include \"" + module->mangle_prefix + MODULE_HEADER_SUFFIX + "\"\n";
    }

    for (const Symbol *test : program.tests) {
        cases += "    { \"" + test_name(*test) + "\", " + test->c_name + " },\n";
    }

    return out + "\nstatic const struct std__test__Case cases[] = {\n" + cases + "};\n\n" +
           "int main(int argc, char **argv) {\n" +
           "    return std__test__run(argc, argv, cases, sizeof(cases) / sizeof(cases[0]));\n}\n";
}
```

`src/backend/cc.cpp`, in the child of `start_process`, before `execvp`:

```cpp
        // A pending alarm survives exec, so it ends the child even if cove dies.
        if (time_limit != 0) {
            int empty = open("/dev/null", O_RDONLY);

            dup2(empty, STDIN_FILENO);
            close(empty);
            alarm(time_limit);
        }
```

`src/project/test_runner.cpp`. `Totals` holds the ints `passed`, `failed` and `skipped`, and `TEST_FILE_SUFFIX` is `_test.cove`. It includes `<fcntl.h>`, `<sys/file.h>`, `<sys/wait.h>`, `<csignal>`, `<cstring>`, `<thread>`, `backend/cc.h` and `sema/tests.h` beside the usual ones. The other constants are `PASSED_STATUS` 96, `SKIPPED_STATUS` 97, `POLL_INTERVAL` 2 ms, `ALARM_GRACE` 5, `OUTPUT_LIMIT` `1ULL << 20` and `LOCK_FILE_MODE` 0644, each with a comment that gives its reason.

```cpp
/** A test that is running. */
struct RunningTest {
    std::string name;
    std::string log;
    std::chrono::steady_clock::time_point start;

    /** Why the runner killed it, or empty. */
    std::string killed;
};

/** Why a test that ended with `status` failed. */
std::string failure_reason(const RunningTest &test, int status) {
    if (WIFSIGNALED(status)) {
        return test.killed.empty() ? strsignal(WTERMSIG(status)) : test.killed;
    }

    int code = WEXITSTATUS(status);

    return code == 0 ? "exited before the test finished" : "exit status " + std::to_string(code);
}

/** Count and print a test that ended with `status`, and what it wrote if it did not pass. */
void report_test(const RunningTest &test, int status, Totals &totals) {
    auto elapsed = std::chrono::steady_clock::now() - test.start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    std::string output = take_log(test.log);
    bool passed = WIFEXITED(status) && WEXITSTATUS(status) == PASSED_STATUS;
    bool skipped = WIFEXITED(status) && WEXITSTATUS(status) == SKIPPED_STATUS;

    totals.passed += static_cast<int>(passed);
    totals.skipped += static_cast<int>(skipped);
    totals.failed += static_cast<int>(!passed && !skipped);

    std::cout << (passed ? "ok   " : skipped ? "skip " : "FAIL ") << test.name << " (" << ms << " ms)";

    if (!passed && !skipped) {
        std::cout << ": " << failure_reason(test, status);
    }

    std::cout << "\n";

    if (!passed && !output.empty()) {
        std::cout << output << (output.ends_with('\n') ? "" : "\n");
    }

    std::cout << std::flush;
}

/** Kill each test that ran out of time or printed too much, with SIGKILL, which a test cannot block or ignore. */
void kill_overdue(std::map<pid_t, RunningTest> &running, unsigned timeout) {
    auto now = std::chrono::steady_clock::now();

    for (auto &[pid, test] : running) {
        std::error_code ec;

        if (now - test.start > std::chrono::seconds(timeout)) {
            test.killed = "timed out after " + std::to_string(timeout) + " s";
        } else if (fs::file_size(test.log, ec) > OUTPUT_LIMIT && !ec) {
            test.killed = "printed more than 1 MiB";
        } else {
            continue;
        }

        kill(pid, SIGKILL);
    }
}

bool find_test_files(const std::string &root, std::vector<std::string> &files) {
    std::error_code ec;

    for (fs::recursive_directory_iterator entry(root, ec), end; !ec && entry != end; entry.increment(ec)) {
        if (entry->path().string().ends_with(TEST_FILE_SUFFIX)) {
            files.push_back(entry->path().string());
        }
    }

    if (ec || files.empty()) {
        error_general(ec ? "cannot read '" + root + "': " + ec.message() : "no *_test.cove files in " + root + "/");

        return false;
    }

    std::ranges::sort(files);

    return true;
}

bool lock_test_build(const std::string &out) {
    std::string path = out + ".lock";
    std::error_code ignored;
    fs::create_directories(fs::path(path).parent_path(), ignored);

    // Never closed, so held until cove exits. Not inherited, so a process a test leaves behind does not hold it.
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, LOCK_FILE_MODE);

    if (fd < 0 || flock(fd, LOCK_EX) != 0) {
        error_general("cannot lock '" + path + "': " + std::strerror(errno));

        return false;
    }

    return true;
}

std::vector<const Symbol *> select_tests(const Program &program, const std::string &filter) {
    std::vector<const Symbol *> selected;

    for (const Symbol *test : program.tests) {
        std::string name = test_name(*test);

        if (name == filter) {
            return {test};
        }

        if (name.find(filter) != std::string::npos) {
            selected.push_back(test);
        }
    }

    return selected;
}

bool run_tests(const std::string &exe, const std::vector<const Symbol *> &tests, int jobs, unsigned timeout) {
    size_t limit = jobs > 0 ? static_cast<size_t>(jobs) : std::max(1U, std::thread::hardware_concurrency());
    std::map<pid_t, RunningTest> running;
    Totals totals;
    size_t next = 0;

    while (next < tests.size() || !running.empty()) {
        if (next < tests.size() && running.size() < limit) {
            RunningTest test{.name = test_name(*tests[next]), .log = exe + "." + std::to_string(next) + ".log",
                             .start = std::chrono::steady_clock::now(), .killed = {}};
            pid_t pid = start_process({exe, test.name, "--worker"}, test.log, timeout + ALARM_GRACE);
            next++;

            if (pid < 0) {
                error_general("cannot start test '" + test.name + "'");

                return false;
            }

            running[pid] = std::move(test);

            continue;
        }

        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);

        if (pid == 0) {
            kill_overdue(running, timeout);
            std::this_thread::sleep_for(POLL_INTERVAL);

            continue;
        }

        if (pid < 0) {
            error_general("cannot wait for the tests");

            return false;
        }

        if (auto it = running.find(pid); it != running.end()) {
            report_test(it->second, status, totals);
            running.erase(it);
        }
    }

    std::cout << totals.passed << " passed, " << totals.failed << " failed, " << totals.skipped << " skipped\n";

    return totals.failed == 0;
}
```

`src/main.cpp`:

```cpp
/**
 * `cove test`: build the test files into one program in `build/<profile>-test`, then run the selected tests.
 *
 * @returns 0 if a test was selected and none failed.
 */
int test_project(const Options &opts, const cove::Project &project, cove::Program &program) {
    std::string out = opts.release ? "build/release-test" : "build/debug-test";
    std::string exe = out + "/" + project.name;
    const cove::Profile &profile = opts.release ? project.release : project.debug;
    std::vector<std::string> c_files;
    cove::CcCommand cmd;

    if (!cove::lock_test_build(out) || !make_cc_command(opts, project, profile, out + "/c", program, cmd) ||
        !generate_c(program, cmd.cflags, out + "/c", c_files)) {
        return EXIT_COMPILE_ERROR;
    }

    std::vector<const cove::Symbol *> tests = cove::select_tests(program, opts.filter);

    if (tests.empty()) {
        cove::error_general(program.tests.empty() ? "no [[test]] functions found"
                                                  : "no test matches '" + opts.filter + "'");

        return EXIT_COMPILE_ERROR;
    }

    unsigned timeout = opts.timeout != 0 ? opts.timeout : cove::DEFAULT_TEST_TIMEOUT;
    bool built = cove::compile_incrementally(cmd, c_files, out + "/obj", exe, opts.jobs);

    return built && cove::run_tests(exe, tests, opts.jobs, timeout) ? 0 : EXIT_COMPILE_ERROR;
}

/**
 * Load what a command works on: the test files for `test`, else the program from its entry file.
 *
 * @param project - the project in the current directory, or null for the single file `opts.entry`.
 */
bool load(const Options &opts, const cove::Project *project, cove::Program &program) {
    if (opts.command == "test") {
        std::vector<std::string> files;

        return cove::find_test_files("source", files) && cove::load_tests(files, "source", opts.library_dirs, program);
    }

    return project != nullptr ? cove::load_program("source/main.cove", "source", opts.library_dirs, program)
                              : cove::load_program(opts.entry, opts.root, opts.library_dirs, program);
}
```

---

## Addendum: std::test

The whole of `lib/std/test.cove`, as tested:

```cove
// std::test: what a test calls, and the entry of the program `cove test` generates, which runs one test per process;
// see the standard library reference, docs/std/test.md in the Cove repository. Its checks do not follow NDEBUG.
export import std::error { Error };
export import std::libc::stddef { size_t };
export import std::string { Str };
import std::ops;
import std::posix::signal;
import std::libc::io;
import std::libc::stdlib;
import std::libc::string as cstring;
import std::libc::varargs;

enum {
    PASSED_STATUS = 96,     // the test returned with no failed check, so exit(0) is no pass; cove's runner has the same
    SKIPPED_STATUS = 97,    // the test called skip; cove's runner has the same value
    USAGE_STATUS = 2,       // no test has the name given: getopt's status for misuse
    SHOWN_MAX = 160,        // the bytes of a value a failure shows, its terminator included: two terminal lines
    QUOTED_MAX = 128,       // the bytes of a text it quotes, which leaves room for the quotes and the length
    DETAILS_MAX = 640,      // the bytes of a failure's details: got and expected with their labels, or checkf's text
};

/** The result of a check. Cove adds the call's file, line and text to every call that returns one. */
enum Outcome : int {
    FATAL = -1,     // a failed require or succeeded: the test stops
    FAILED = 0,     // a failed check: the test goes on
    PASSED = 1,
};

/** One test, as the generated main lists it. */
struct Case {
    const char *name;
    void (*body)();
}

static _Atomic int failures;
static volatile sig_atomic_t expecting;
static volatile sig_atomic_t pass_status;
static thread_local char details[DETAILS_MAX];

/** Counts a failed check; for this module's inline functions. */
[[gnu::cold]] void count_failure() { failures++; }

/** Prints a failed check with its place and details, then stops the test if it was fatal or an abort is expected. */
[[gnu::cold, gnu::noinline]] void print_failure(Outcome outcome, const char *file, int line, const char *text) {
    fprintf(stderr, "%s:%d: check failed: %s\n", file, line, text);

    if (details[0] != '\0') {
        fprintf(stderr, "%s\n", details);
    }

    details[0] = '\0';
    fflush(stdout);
    fflush(stderr);

    if (outcome == FATAL || expecting) {
        _Exit(EXIT_FAILURE);
    }
}

/** What Cove wraps around each call that returns an Outcome, with the call's place. */
[[discardable]] inline Outcome report(Outcome outcome, const char *file, int line, const char *text) {
    if (outcome != PASSED) {
        print_failure(outcome, file, line, text);
    }

    return outcome;
}

/** Counts a failed check if ok is false; the test goes on. */
[[discardable]] inline Outcome check(bool ok) {
    if (ok) {
        return PASSED;
    }

    count_failure();

    return FAILED;
}

/** Stops the test if ok is false. */
[[discardable]] inline Outcome require(bool ok) {
    if (ok) {
        return PASSED;
    }

    count_failure();

    return FATAL;
}

/** check, with a message for its failure, such as the case of a table that failed. */
[[discardable, gnu::format(printf, 2, 3)]] Outcome checkf(bool ok, const char *format, ...args) {
    if (ok) {
        return PASSED;
    }

    vsnprintf(details, sizeof(details), format, args);
    count_failure();

    return FAILED;
}

/** Stops the test, with the error's message, if e is a failure. */
[[discardable]] Outcome succeeded(Error e) {
    if (!e.failed()) {
        return PASSED;
    }

    snprintf(details, sizeof(details), "  error: %s", error::message(e));
    count_failure();

    return FATAL;
}

/** A type whose values equal prints: the built-in types below, until std::fmt takes this over. */
trait Show {
    void show_value(char *out, size_t size) const;
}

// One impl per built-in type, each its printf conversion. A typedef of one, such as size_t, is that type.
impl Show for bool { void show_value(char *out, size_t size) const { snprintf(out, size, "%s", *self ? "true" : "false"); } }
impl Show for char { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for signed char { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for unsigned char { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for short { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for unsigned short { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for int { void show_value(char *out, size_t size) const { snprintf(out, size, "%d", *self); } }
impl Show for unsigned int { void show_value(char *out, size_t size) const { snprintf(out, size, "%u", *self); } }
impl Show for long { void show_value(char *out, size_t size) const { snprintf(out, size, "%ld", *self); } }
impl Show for unsigned long { void show_value(char *out, size_t size) const { snprintf(out, size, "%lu", *self); } }
impl Show for long long { void show_value(char *out, size_t size) const { snprintf(out, size, "%lld", *self); } }
impl Show for unsigned long long { void show_value(char *out, size_t size) const { snprintf(out, size, "%llu", *self); } }
// 9, 17 and 21 digits read back exactly as float, double and x87's long double (C23 FLT_, DBL_ and LDBL_DECIMAL_DIG).
impl Show for float { void show_value(char *out, size_t size) const { snprintf(out, size, "%.9g", (double)*self); } }
impl Show for double { void show_value(char *out, size_t size) const { snprintf(out, size, "%.17g", *self); } }
impl Show for long double { void show_value(char *out, size_t size) const { snprintf(out, size, "%.21Lg", *self); } }
// No other pointer type: an object pointer converts to these, and a char * would look like a comparison of text.
impl Show for void * { void show_value(char *out, size_t size) const { snprintf(out, size, "%p", *self); } }
impl Show for const void * { void show_value(char *out, size_t size) const { snprintf(out, size, "%p", *self); } }

/** Keeps the two values of a failed equal, as text, for the report that follows, and counts the failure. */
[[gnu::cold]] void unequal(const char *got, const char *expected) {
    snprintf(details, sizeof(details), "       got: %s\n  expected: %s", got, expected);
    count_failure();
}

/** unequal of two values. Out of line, so a check in a hot loop adds only its compare. */
[[gnu::cold, gnu::noinline]] void unequal_values<T: Show>(T got, T expected) {
    char shown_got[SHOWN_MAX];
    char shown_expected[SHOWN_MAX];
    got.show_value(shown_got, sizeof(shown_got));
    expected.show_value(shown_expected, sizeof(shown_expected));
    unequal(shown_got, shown_expected);
}

/** Counts a failure and prints both values if got == expected is false; the test goes on. */
[[discardable]] Outcome equal<T: ops::Eq + Show>(T got, T expected) {
    if (got == expected) {
        return PASSED;
    }

    unequal_values<T>(got, expected);

    return FAILED;
}

/** Writes text in quotes, cut after QUOTED_MAX bytes, and its length to out, of SHOWN_MAX bytes. */
static void quote(char *out, Str text) {
    int shown = text.len < QUOTED_MAX ? (int)text.len : QUOTED_MAX;
    snprintf(out, SHOWN_MAX, "\"%.*s\" (%zu bytes)", shown, text.data, text.len);
}

/** Counts a failure and prints both texts if their bytes differ; a literal converts to Str. */
[[discardable]] Outcome equal_text(Str got, Str expected) {
    if (got.equals(expected)) {
        return PASSED;
    }

    char shown_got[SHOWN_MAX];
    char shown_expected[SHOWN_MAX];
    quote(shown_got, got);
    quote(shown_expected, expected);
    unequal(shown_got, shown_expected);

    return FAILED;
}

/** equal_text of two C strings; null equals only null. */
[[discardable]] Outcome equal_c_text(const char *got, const char *expected) {
    if (got != nullptr && expected != nullptr) {
        return equal_text(string::view(got), string::view(expected));
    }

    if (got == expected) {
        return PASSED;
    }

    unequal(got ?? "(null)", expected ?? "(null)");

    return FAILED;
}

/** x, read back through volatile memory, so the optimizer cannot compute the result of a call on it. */
T opaque<T>(T x) {
    volatile T hidden = x;

    return hidden;
}

/** Whether this build keeps assert, as std's debug checks do: false with NDEBUG. */
inline bool debug_checks() {
#ifdef NDEBUG
    return false;
#else
    return true;
#endif
}

/** The SIGABRT handler while an abort is expected: the test passes. */
[[noreturn]] static void on_abort([[maybe_unused]] int signal_number) { _Exit((int)pass_status); }

/** From here on the test passes only if it aborts; call it just before the statement that must. */
void expect_abort() {
    fflush(stdout);

    if (failures != 0) {
        _Exit(EXIT_FAILURE);
    }

    expecting = 1;
    signal(SIGABRT, on_abort);
}

/** Stops the test and reports it as skipped, or as failed if a check had failed. */
[[noreturn]] void skip(const char *reason) {
    printf("skipped: %s\n", reason);
    fflush(stdout);
    _Exit(failures != 0 ? EXIT_FAILURE : SKIPPED_STATUS);
}

/** The generated main's work: run the test argv[1] names in this process, with `--worker` for cove's exit statuses. */
int run(int argc, char **argv, const Case *cases, size_t count) {
    pass_status = argc > 2 && strcmp(argv[2], "--worker") == 0 ? PASSED_STATUS : EXIT_SUCCESS;

    for (size_t i = 0; argc > 1 && i < count; i++) {
        if (strcmp(argv[1], cases[i].name) != 0) {
            continue;
        }

        // Line buffered, so what a test printed survives its crash.
        setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
        cases[i].body();

        if (expecting) {
            fprintf(stderr, "%s: expected an abort, but the test returned\n", cases[i].name);

            return EXIT_FAILURE;
        }

        return failures != 0 ? EXIT_FAILURE : (int)pass_status;
    }

    fprintf(stderr, "usage: %s <test>, one of:\n", argv[0]);

    for (size_t i = 0; i < count; i++) {
        fprintf(stderr, "  %s\n", cases[i].name);
    }

    return USAGE_STATUS;
}
```

---

## Addendum: The feature's test

The whole of `tests/project/test_cove_test.sh`, as tested with gcc 13 and clang 18. It takes about 14 seconds.

```sh
source "$(dirname "$0")/lib.sh"
ulimit -c 0    # tests here crash on purpose; a core dump can take longer than their time limit

# cove test (spec 7.8, docs/build.md, docs/std/test.md). The totals are fixed, so a runner that passes everything, loses a
# test or miscounts one fails here. The totals tests abort with abort(), so they do not depend on NDEBUG.
cat >source/limits.cove <<'COVE'
struct Box<T> { T v; }

impl<T> Box<T> {
    int tag() { return 1; }
    int tag_twice() { return self.tag() * 2; }
}

trait Source { int next(); }

impl<T> Source for Box<T> { int next() { return 0; } }

int read_twice<S: Source>(S source) { return source.next() + source.next(); }

int clamp(int score) { return score > 100 ? 100 : score; }
COVE

cat >source/limits_test.cove <<'COVE'
import limits;
import std::test;
import std::error;
import std::libc::stdlib;
import std::libc::stddef;

struct Fixed { int value; }

impl limits::Source for Fixed { int next() { return self.value; } }    // a fake of the test's own

impl limits::Box<int> { int doubled() { return self.v * 2; } }         // a helper: it replaces nothing

struct Own<T> { T v; }

impl<T> Own<T> { int tag() { return 1; } }

impl Own<int> { int tag() { return 2; } }                               // the test's own generic: it may be hidden

[[test]] void clamps() {
    test::equal<int>(limits::clamp(test::opaque<int>(250)), 100);
    test::equal<size_t>(sizeof(int), 4);
    test::equal<long double>(0.5L, 0.5L);
    test::equal_text("a", "a");
    test::equal_c_text(nullptr, nullptr);
    test::succeeded((error::Error){});
}

[[test]] void fakes() {
    test::equal<int>(limits::read_twice<Fixed>((Fixed){ 4 }), 8);
    limits::Box<int> box = { 3 };
    test::equal<int>(box.doubled(), 6);
    int n = 0;
    test::equal<const void *>(&n, &n);
    Own<int> own = {};
    test::equal<int>(own.tag(), 2);
}

[[test]] void aborts_as_expected() {
    test::expect_abort();
    abort();
}
COVE

mkdir -p source/runner
cat >source/runner/bad_test.cove <<'COVE'
import std::test;
import std::error;
import std::libc;
import std::posix::signal;
import c "unistd.h";

[[test]] void fails_check() {
    test::check(test::opaque<int>(1) == 2);
    test::checkf(test::opaque<int>(3) == 4, "case %d", 7);
}

[[test]] void fails_equal() {
    test::equal<int>(test::opaque<int>(250), 100);
}

[[test]] void fails_text() {
    test::equal_text("a\"b", "ab");    // ??/ in a comment: the reported line holds it
    test::equal_c_text(nullptr, "(null)");
}

[[test]] void stops_at_require() {
    test::require(test::opaque<int>(1) == 2);
    printf("after require\n");
}

[[test]] void stops_at_error() {
    test::succeeded((error::Error){ error::OUT_OF_MEMORY, error::STD });
}

[[test]] void crashes() {
    printf("before the crash\n");
    raise(SIGSEGV);
}

[[test]] void aborts() { abort(); }

[[test]] void exits_early() { exit(0); }

[[test]] void no_abort() { test::expect_abort(); }

[[test]] void fails_then_aborts() {
    test::check(test::opaque<int>(1) == 2);
    test::expect_abort();
    abort();
}

[[test]] void fails_then_skips() {
    test::check(test::opaque<int>(1) == 2);
    test::skip("too late");
}

[[test]] void cancels_alarm() {
    alarm(0);

    while (true) {
        pause();
    }
}

[[test]] void ignores_alarm() {
    signal(SIGALRM, SIG_IGN);

    while (true) {
        pause();
    }
}

[[test]] void prints_forever() {
    while (true) {
        printf("%04000d\n", 1);
    }
}

[[test]] void reads_empty_stdin() { test::equal<int>(getchar(), EOF); }

[[test]] void skips() { test::skip("not here"); }
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.4000s\n' "$1" "$out" >&2; return 1; }
}

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    for profile in "" --release; do
        # $profile is unquoted on purpose: it is one option or none.
        out=$(timeout 60 "$COVE" test $profile --timeout 1 --cc "$cc" "${STRICT[@]}" </dev/null | cut -c1-300 | uniq)
        expect "4 passed, 14 failed, 1 skipped"
        expect "source/runner/bad_test.cove:8: check failed: test::check(test::opaque<int>(1) == 2);"
        expect "case 7"
        expect "       got: 250"
        expect "  expected: 100"
        expect 'got: "a"b" (3 bytes)'
        expect "// ??/ in a comment"
        expect "got: (null)"
        expect "  error: out of memory"
        expect "before the crash"
        expect "runner::bad_test::exits_early ("
        expect "exited before the test finished"
        expect "no_abort: expected an abort, but the test returned"
        expect "runner::bad_test::cancels_alarm ("
        expect "timed out after 1 s"
        expect "printed more than 1 MiB"
        expect "skipped: not here"
        [[ $out != *"after require"* ]]
    done
done

# The exit status, and one test: an exact name wins over the longer ones that contain it.
fails "" "$COVE" test --timeout 1 --filter fails_
"$COVE" test --filter limits_test >passing
grep -q '^3 passed, 0 failed, 0 skipped$' passing
"$COVE" test --filter runner::bad_test::skips | grep -q '^0 passed, 0 failed, 1 skipped$'

# Directly, as under gdb: 0 for a pass, 1 for a failure, 2 with the list for no such test.
build/debug-test/app limits_test::clamps
fails "got: 250" build/debug-test/app runner::bad_test::fails_equal
test "$status" = 1
fails "limits_test::fakes" build/debug-test/app nothing
test "$status" = 2

# Nothing selected, and what cove test does not take.
fails "no test matches 'nothing'" "$COVE" test --filter nothing
fails "'test' takes no file" "$COVE" test source/limits_test.cove
fails "nothing may follow --" "$COVE" test -- x
fails "belong to 'cove test'" "$COVE" build --filter x
fails "needs a positive number" "$COVE" test --timeout 0

# Two runs in one project: the second waits, and each shows every failure's output.
"$COVE" test --filter fails_ >first 2>&1 &
first=$!
"$COVE" test --filter fails_ >second 2>&1 || true
wait "$first" || true

for run in first second; do
    test "$(grep -c 'check failed' "$run")" = 7
done

# A process a test leaves behind holds neither the run nor the lock.
cat >source/child_test.cove <<'COVE'
import std::test;
import c "unistd.h";

[[test]] void leaves_child() {
    if (fork() == 0) {
        sleep(8);    // longer than the timeout of the runs below
        _exit(0);
    }
}
COVE
timeout 6 "$COVE" test --filter child_test >child
timeout 6 "$COVE" test --filter child_test >child
rm source/child_test.cove

# A normal build neither reads a test file nor needs std::test.
mkdir sys
cp -rL "$(dirname "$(readlink -f "$COVE")")/../lib/cove/." sys/
rm sys/std/test.cove
echo 'this is not Cove (' >source/broken_test.cove
COVE_HOME=$PWD/sys "$COVE" build
fails "cannot find module 'std::test'" env COVE_HOME="$PWD/sys" "$COVE" test
rm source/broken_test.cove

# What a test build rejects. Each case is a project of its own.
# case_fails TEXT FILE CONTENT: cove test fails with TEXT when source/FILE holds CONTENT beside limits.cove.
case_fails() {
    rm -rf case
    mkdir -p case/source
    cp source/limits.cove case/source/
    printf '[project]\nname = "case"\n' >case/cove.project
    printf '%b' "$3" >"case/source/$2"
    (cd case && fails "$1" "$COVE" test --cc "${CC:-cc}")
}

case_fails "no *_test.cove files" other.cove 'int x;\n'
case_fails "no [[test]] functions found" a_test.cove 'int x;\n'
case_fails "[[test]] marks" a_test.cove '[[test]] void t(int x) { (void)x; }\n'
case_fails "[[test]] marks" a_test.cove '[[test]] static void t() {}\n'
case_fails "[[test]] marks" a_test.cove '[[test]] int t() { return 0; }\n'
case_fails "[[test]] marks" a_test.cove '[[test]] void t<T>(T x) { (void)x; }\n'
case_fails "[[test]] marks" a_test.cove 'struct S { int x; }\nimpl S { [[test]] void t() {} }\n'
case_fails "[[test]] marks" a_test.cove '[[test("slow")]] void t() {}\n'
case_fails "cove test supplies main" a_test.cove '[[test]] void t() {}\nint main() { return 0; }\n'
case_fails "takes no [[export]]" a_test.cove '[[export("time")]] long fake() { return 100; }\n[[test]] void t() {}\n'
case_fails "takes no [[export]]" a_test.cove '[[export("seconds")]] long now = 100;\n[[test]] void t() {}\n'
case_fails "cannot replace 'tag'" a_test.cove \
    'import limits;\nimpl limits::Box<int> { int tag() { return 2; } }\n[[test]] void t() {}\n'
# A test's trait impl on a production instance needs no rule of its own: it is an orphan (spec 3.5).
case_fails "orphan rule" a_test.cove \
    'import limits;\nimpl limits::Source for limits::Box<int> { int next() { return 2; } }\n[[test]] void t() {}\n'
case_fails "this test file has no [[test]] function" a_test.cove 'int x;\n'
case_fails "conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0); }\n'
case_fails "conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<double>(3.9), 3); }\n'
case_fails "does not" a_test.cove \
    'import std::test;\n[[test]] void t() { char *p = nullptr; test::equal<char *>(p, p); }\n'

# [[test]] in a file that is no test file is an error in a normal build too.
printf '[[test]] void never() {}\n' >stray.cove
fails "[[test]] marks" "$COVE" emit stray.cove -d c
```

---

## Addendum: The migration

`tests/std/cove.project`:

```toml
# std's behaviour tests, which make test runs with cove test (CLAUDE.md).
[project]
name = "std-tests"
```

In `tests/run.sh`, before the loop over the project scripts:

```sh
# A copy, so cove test writes its build directory and its tests their files outside the tree. -UNDEBUG: optimized code
# with the asserts that release leaves out.
cp -r tests/std "$TMP/std"

for options in "" "--release" "--release --cflag -UNDEBUG"; do
    name="std ${options:-debug}"

    # $options is unquoted on purpose: it holds zero or more separate options.
    if (cd "$TMP/std" && "$COVE" test $options -Werror "${STRICT_C[@]}") </dev/null >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done
```

Its header line: `#   tests/std/    std's behaviour tests; `cove test` must pass in debug, in release and in release with asserts`.

How a run test becomes tests:

- Each `check_*` function, or each distinct behaviour inside one, becomes a `[[test]]` named for the behaviour.
- Each value a run test printed becomes one check, with the expected value taken from `expected.txt`. Lose none: go through `expected.txt` field by field.
- Rows of one shape become a table and a `checkf` that names the row.
- Each test makes its own arena, allocator and counters. An offset that depended on an earlier check's allocations is recomputed from that test's own start, from the rules in the module's page.
- A helper that printed a structure, as pool's `print_list`, instead fills an array that the test compares.
- A setup that must work is `test::succeeded(e)` or `test::require(ok)`.
- Helper functions are `static`.
- A test of an assert starts with the `debug_checks` guard and calls `expect_abort` just before the statement.
- Files a test writes get names of its own, since tests run at once.

| `expected.txt` field | Printed by | Becomes |
|---|---|---|
| `42` | `printf("%d", n)` | `test::equal<int32_t>(n, 42);` |
| `0` | `printf("%d", e.failed())` | `test::check(!e.failed());`, or `test::succeeded(e);` for setup |
| `8` | `printf("%zu", sizeof(Error))` | `test::equal<size_t>(sizeof(Error), 8);` |
| `no error` | `printf("%s", error::message(e))` | `test::equal_c_text(error::message(e), "no error");` |
| `"hi"` | `printf("\"%.*s\"", …)` of a `Str` | `test::equal_text(hi, "hi");` |

Two moved tests, as run:

```cove
[[test]] void errno_failures_keep_code_and_domain() {
    int32_t n, Error e = parse("99999999999999999999");
    test::equal<int32_t>(n, 0);
    test::check(e.failed());
    test::check(e.is(ERANGE, ERRNO));
    test::equal_c_text(error::message(e), strerror(ERANGE));

    _, e = parse("4x");
    test::check(e.is(EINVAL, ERRNO));
    test::check(!e.is(EINVAL, STD));
    test::check(!e.is(ERANGE, ERRNO));
}

[[test]] void encode() {
    struct Row { uint32_t code; Str bytes; }
    const Row rows[] = {
        { 0x41, "A" },
        { 0xE9, "\xC3\xA9" },
        { 0x20AC, "\xE2\x82\xAC" },
        { 0x1F600, "\xF0\x9F\x98\x80" },
        { 0xD800, "\xEF\xBF\xBD" },
        { 0x110000, "\xEF\xBF\xBD" },
    };

    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        char out[4];
        size_t n = utf8::encode(rows[i].code, out);
        test::equal_text((Str){ out, n }, rows[i].bytes);
    }
}
```

The assert tests. The pool one replaces its script's loop; vec's script keeps its loop, for single files. `at(len())` does nothing wrong without asserts, as `&data[8]` of 8 is one past the end, so it runs in every build. The null handle is out of range, so its test skips.

```cove
[[test]] void at_checks_its_index() {
    Vec<int> v = {};
    test::succeeded(v.reserve(8));

    if (test::debug_checks()) {
        test::expect_abort();
    }

    (void)v.at(v.len());
    v.free();
}

[[test]] void remove_checks_the_null_handle() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    Pool<int> q = {};
    Handle<int> added, pool::Error e = q.add(1);
    (void)added;
    test::succeeded(e);
    test::expect_abort();
    q.remove((Handle<int>){});
}
```

What replaces the emit of the run test in `tests/project/test_std_vec.sh`, whose `c/main.c` becomes `c/copies.c`:

```sh
cat >copies.cove <<'COVE'
import std::vec { Vec, SmallVec, Cap4 };

int main() {
    Vec<int> v = {};
    SmallVec<int, Cap4> small = {};
    bool failed = v.reserve(1).failed() || v.push(1).failed() || small.reserve(1).failed() || small.push(1).failed();
    v.free();
    small.free();

    return failed;
}
COVE
"$COVE" emit copies.cove -d c
```

And in `tests/project/test_std_pool.sh`, the same way:

```sh
cat >copies.cove <<'COVE'
import std::pool { Pool, Handle };

int main() {
    Pool<int> q = {};
    Handle<int> added, pool::Error e = q.add(1);
    (void)added;
    q.free();

    return e.failed();
}
COVE
"$COVE" emit copies.cove -d c
test -e c/copies.c
```

---

## Notes

[^prototype]: The design was prototyped on an export of `46c1edd`, starting from an earlier spike. It built clean under clang-tidy. The suite, with the feature's script, two moved std tests, the std matrix and the four document examples, gave 340 passed and 0 failed, against 334 at the start point. The C of all 58 run tests was identical to the start point's, and a normal build opened neither a test file nor `std/test.cove`. The edits of `plans/release-asserts.md` were then applied to a copy of the prototype: the suite gave 341 passed and 0 failed, with that plan's test, and the std matrix passed with gcc and clang in all three builds. `generic-inline` and `mkdocs-site` did not exist as code, so the prototype was not run on top of them, and the site was not built. Only two of the seven std programs were converted to tests (202 lines became 230, which is the basis of the 2,100 estimate). The other five, and those two, were also run whole, each as one test, under the conversion pragmas.

[^one-binary]: One binary per file was measured at about 3.4 s for 10 files and 34 s for 100, against about 1 to 2 s for 1,000 tests in one binary. Zig, Rust with nextest, Go and Hare also let the compiler or build tool find the tests. One binary is the reason for the three rejections, and the cost is that one broken test file stops the run.

[^single-file]: The spike had a single-file mode. It accepted files without the suffix, needed its own loading, temporary directory and header cache path, and gave little over `--filter`. Dropping it was presented to the user as a proposal, not decided by them, and pays for the fixes.

[^replace]: A function of an impl on one instance wins over the generic impl's in every module and inside the generic's copies (spec 8.6). A test that did this passed on 4 while the program returned 2. Rejecting every impl on a production generic's instance was simpler to say but not shorter to write, as `hiding_function` already answers the exact question when it is given the generic's symbol and the instance's function. No other way for a test impl to change production code was found while planning. Inherent lookup needs the impl's module in scope, a trait impl on a production generic's instance is an orphan unless the trait is the test's own, and a trait impl that satisfies a bound only lets code compile that a normal build would reject.

[^report]: The backend prints the wrap, so no pass changes the tree and must-use, types and `[[inline]]` see the call as written. A macro in `std::test` would need a macro export, which Cove does not have. The C string escapes `?` as well as `"` and `\`, since gcc warns about a trigraph in a generated literal.

[^conversion]: `-Wconversion` in the whole translation unit would make production generics fail under `cove test` alone, since their copies are printed into the test module's C. A check in Cove's type checker would need C's conversion ranks and constant values. `_Pragma` around one call is not possible inside an expression. `-Wsign-conversion` stays off, or `equal<size_t>(n, i)` with an `int i` would need a cast. gcc turns it on with `-Wconversion` in C, hence the explicit `ignored`.

[^kill]: The spike's only limit was the child's alarm, and a test calling `alarm(0)` hung the run for ever. `waitpid` with `WNOHANG` and a sleep needs no signal handler in cove. 1,000 tests took 0.7 s with it. Five seconds of grace keep a runner that is busy printing the one that kills, so the reason reads "timed out". The output limit was added in planning: a printing loop writes gigabytes within ten seconds, and the runner reads the log into memory to print it.

[^list]: The spike's `--list` wrote the C although its help said it compiled nothing, and it was about ten lines. The executable already lists the names.

[^lock]: Two runs shared log names and the executable, and lost failure output. Unique log names would not stop one run from relinking the executable under the other, and a directory per run would make every run a cold build. A lock is about ten lines, and the kernel releases it however cove ends.

[^show]: Impls on every pointer type are not possible, since `Show` would need one impl per pointee. An impl for `char *` would make `equal<char *>` compare addresses where the reader expects text, so its absence is the safer answer. An object pointer converts to `const void *` without a cast. `long double` prints with 21 digits, its `LDBL_DECIMAL_DIG` on x86.

## Implementation Notes

- **`tests/project/test_std_string.sh` also emitted a run test.** The plan knew of `test_std_vec.sh` and `test_std_pool.sh`, but `test_std_string.sh`, added when `string-update` was merged (after `46c1edd`) and changed by `string-append`, emitted `tests/run/std_string/main.cove` to grep the inline copies and heap tests of `std::string`'s header and C file. Step 16 deletes that run test, so the script now emits a `copies.cove` of its own, as steps 14 and 15 do for vec and pool: a `main` that appends a text and a byte to a `String`. Its checks are unchanged.
- **Migration choices.** Where a run test's values depended on earlier phases (the counting allocator's call counts in `std::string`, offsets in the arena), each test starts from its own setup and the expected values are recomputed from it: `string_test.cove`'s on-heap phase expects 1 and 3 calls where the run test printed 3 and 5, and its free phase 2 where it printed 6, the two calls of the inline phase and the on-heap phase's setup taken away. `pool_test.cove` writes its lists and in-order trees to a text buffer that the test compares (`list_text`, `in_order_text`), and the free-link helper reads the pushed item before the next add, which may take its slot, as the run test printed it.
- **Budget.** 419 net code lines in `src/` (711 with blanks and comments, `git diff --shortstat e09aa22 -- src`), counted as lines that are neither blank nor comments against `e09aa22`, also after the fixes below, which add no code line.
- **gcc's `-Wstringop-overflow` on `String::append`** is printed during the LTO link of `tests/std`'s release runs, for three tests of `string_test.cove`, and does not fail the build, as Potential Challenges expected; no compile draws it, so no value goes through `test::opaque` for it.
- **Leftover tests after cove dies.** A `cove test | head` that closes the pipe early kills cove with `SIGPIPE`, and a running test that cancels or ignores its alarm then keeps running, the known gap of Non-Goals ("if cove is killed, a test that cancels its alarm keeps running").
- **Audit round 1: the std runs check their skips.** The plan's `tests/run.sh` loop checked only each run's exit status, so a `cove test` that lost the asserts in debug or with `-UNDEBUG` (`NDEBUG` defined where it should not be) would have skipped every assert test and still passed with status 0. Invariant restored: only plain `--release` removes the asserts, so the debug and `--release --cflag -UNDEBUG` runs must end `<n> passed, 0 failed, 0 skipped` and the `--release` run with a skipped count above 0. The loop reads only the run's last line, which `run_tests` always prints last, and nothing else reads these runs' output. With `--cflag -DNDEBUG` added to the debug and `-UNDEBUG` runs, which then end `88 passed, 0 failed, 3 skipped` with status 0, the loop now fails them; a `debug_checks()` that always says false failed already, through `vec_test.cove`'s `at(len())` test, and still does.
- **Verification**, as run: `make` and `make PROFILE=release` are clean (clang-tidy's "2 warnings generated" on every file, as on the start point); `make test` gives 340 without the website and 341 with it; the C of all 58 run tests of `e09aa22`, emitted by its compiler and this one on its `lib/`, is identical; `strace -f -e trace=openat cove build` in a project with a test file opens neither it nor `std/test.cove` (with `ASAN_OPTIONS=detect_leaks=0`, as LeakSanitizer stops under ptrace); with `report_test` counting every test that did not skip as passed, `project/test_cove_test` fails at its totals; `tests/std` passes all three builds with `--cc gcc` and `--cc clang` (91, 88 and 3 skipped, 91 at the time; 89, 86 and 3 skipped, 89 after the fixes below); gdb on `build/debug-test/score score_test::clamps_high_scores` stops in `score__clamp` with the test's `.cove` line in the backtrace; 100 files of 10 tests take 1.0 s cold and 0.6 s built with a release cove; and ten seconds after the feature's script no test process is left.
- **Fixes after the audit, approved by the user.** Each is folded into the commit it belongs to.
    - *The feature's script tests the exact filter and `succeeded`.* The plan's script, as its addendum gave it, missed two rows of Expected Behaviour. `fails_then_skips` is now `skips_after_a_failure`, so `--filter runner::bad_test::skips` matches two names and only the exact-name rule selects one, and the `fails_` runs count 6 failed checks, not 7. `stops_at_error` prints a line after `succeeded`, which must not appear. Checked by mutation: without the exact-name rule the script fails at the filter, and with `succeeded` returning `FAILED` at the new line's check.
    - *Dot-files are not test files.* `find_test_files` took an editor's lock link `source/.#a_test.cove` as a test file and stopped at its module name. Rule: a path with a component under `source/` that starts with `.` holds no test file, tested by the condition `find("/.")` on the path, since every path starts with `source/`. Nothing else reads the list but `load_tests`. The script makes such a link and a `.hidden/` directory holding an invalid test file, and the run still selects its three tests.
    - *A timeout near `UINT_MAX` no longer wraps the child's alarm.* `timeout + ALARM_GRACE` wrapped, `--timeout 4294967292` giving `alarm(1)`. The alarm is now `std::max(timeout, timeout + ALARM_GRACE)`, the timeout alone where the sum wraps; the parent's limit is unchanged, so the child's alarm still never comes before it. The script runs a test that sleeps 2 s with that timeout.
    - *The reuse-after-free checks the migration lost are back.* `vec_test.cove`'s `a_small_vec_spills_again_after_free` (was `…_works_again_after_free`) first spills a vector to a block and frees it, on the same counting allocator, as the run test did, then goes on as before; `string_test.cove`'s inline test reserves a block after `fill_and_empty` and checks that it comes from the same allocator; and `pool_test.cove` again reuses a pool after `free()` where a stale write or a double remove had corrupted its free list, as `check_stale_item` and `check_double_remove` did: the two pairs of tests are one test each again, and the reused pool's handles start at slot 0. Those two tests show the pool working after `free()`, not that `free` resets the free-list head, which their last adds have already consumed; `the_heap_pool_and_handle_equality` checks the reset. `tests/std` now has 89 tests.
    - *`tests/run.sh` checks every count of the std runs.* Each run must end `<p> passed, 0 failed, <s> skipped` with `p` above 0 and `p + s` equal to the debug run's, and `s` above 0 exactly in plain `--release`. The header comment and CLAUDE.md's `make test` bullet say so.
    - *Documents.* `docs/build.md` gives a direct run's 97 for a skip, says the runner prints the signal's description as `strsignal` gives it, and that dot-files are no test files; the rationale's standard library sentence names `std::test`; `docs/std/test.md` lists the six constants among what is for the generated C. `expect_abort` cannot tell one abort from another without reading the child's output, which a test cannot do cheaply, so the pool null-handle tests accept any abort, as `docs/std/test.md`'s Limits and CLAUDE.md's known gaps already said; the page now adds that a test of an assert should call `expect_abort` just before the one statement that must abort.
    - *Style.* A blank line follows the two-line initializer in `run_tests`.
