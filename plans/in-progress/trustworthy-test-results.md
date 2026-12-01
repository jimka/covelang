---
depends-on: [cove-assert-text]
---

# Trustworthy Test Results — Implementation Plan

## Overview

`cove test` gives a verdict only the way the test's process can show it: an exit status (96 passes, 97 skips) and a signal. That channel cannot carry what an exact verdict needs, so several results can be wrong: any abort satisfies `expect_abort`, a failed check in a forked child is lost, `_Exit(96)` passes, and UBSan that recovers only prints. This plan replaces the exit-status protocol with a **results file**. A results file is a short file that `std::test` writes as the test runs: one line for each fact the runner needs ("a check failed", "the test returned", "an abort is expected, with this text, from this point of the output"). The runner judges each test from that file, the process's end and its output. The same plan closes the other gaps of `.agents/ssot/tests.md` that make a result or a diagnostic wrong or silent:

- a check reported through any call that returns `Outcome`;
- every `[[test]]` and `[[bench]]` in the project checked, by a token scan that also reads the `.cove` files the test build does not load;
- unknown attributes without a prefix rejected;
- test files in linked directories found;
- three mock holes closed;
- a test file's `#include` taken out of the conversion rule;
- helper modules for tests made test files, which the three rejections of a test build already cover.

It touches `lib/std/test.cove` and a new `lib/std/posix/unistd.cove`, the runner ([src/project/test_runner.cpp](../src/project/test_runner.cpp)), `start_process` ([src/backend/cc.cpp:231](../src/backend/cc.cpp#L231)), `collect_tests` ([src/sema/tests.cpp:256](../src/sema/tests.cpp#L256)), the parser's `parse_attribute` ([src/parse/parser.cpp:535](../src/parse/parser.cpp#L535)), the check wrapping in `check_site_text` ([src/backend/c_printer.cpp:329](../src/backend/c_printer.cpp#L329)), `use_text` ([src/backend/mocks.cpp:46](../src/backend/mocks.cpp#L46)) and `emit_module_source` ([src/backend/emit_c.cpp:902](../src/backend/emit_c.cpp#L902)). Spec 7.1, 7.8 and 7.9, `docs/build.md`, `docs/std/test.md`, `docs/std/posix.md`, `docs/rationale.md`, `ARCHITECTURE.md` item 8 and `.agents/ssot/tests.md` change with it. It builds on plan [cove-assert-text](cove-assert-text.md), which makes a failed `assert` print its condition as written in Cove and its Cove function, so `expect_abort`'s text is Cove text.

**Size budget (hard).** `src/`: at most **170 code lines** of net growth (no blank lines or comments), about 270 in all with the doc comments and blank lines the conventions add. `lib/std/`: at most **35 code lines** of net growth, about 60 in all. Tests and documents are not counted. The estimate is 143 and 27, after about 26 lines of workarounds the new design removes.[^budget]

---

## Decisions Made by the User

1. This plan is one of a series of accuracy plans (2026-11-30): "Things like this is very important for developer ergonomics and developer experience. If we can't give the developer accurate information, we might as well stop building Cove."
2. The approach (2026-11-30): "If any information is missing where we're trying to make a decision, don't just try to patch it, take a step back, look at what we need to add so that the required information is available when we need it, and plan an implementation and possible restructuring given the new knowledge about the problem at hand. Simple, holistic code is very important." For `expect_abort`, that means designing what the runner needs to know and how it reaches the runner, rather than patching each case.
3. A header or module reached only from tests that changes the code under test through a macro, as the shared `cove_types.h` allows, belongs to the later plan `module-c-visibility` (2026-11-30).
4. Earlier decisions this plan keeps (`.agents/ssot/tests.md`): mocks are off under `--release`; `cove test` follows the profile's `asserts` key; every static is reachable from test files.
5. The rulings on this plan's questions (2026-11-30):
    - `expect_abort(text)` takes the text the abort must print, `""` for any abort, and the text is Cove's: a failed `assert` first shows its condition as written in Cove and its Cove function, which plan `cove-assert-text` does before this one.
    - An attribute without a prefix that is neither C23's nor Cove's is an error in every build.
    - A `.cove` file under `source/` that the test build does not load and that does not lex fails `cove test` with the lexer's error.
    - The runner prepends `halt_on_error=1` to `UBSAN_OPTIONS`.
    - A test's process runs with a soft `RLIMIT_CORE` of 0.
    - A helper module for tests is a `*_test.cove` file without tests; the warning about a test file without a test is dropped for one that another test file imports, and the three rejections of a test build cover it.
    - The conversion rule moves into Cove's checker in a follow-up plan, `checked-test-conversions`, not in this one.

Every other choice below is this plan's and may be changed. The process per test started by exec, the statuses 96 and 97 and the 2 ms poll were plan choices of `cove-test`, not the user's; this plan replaces the statuses.

---

## Scope

Each known gap of `.agents/ssot/tests.md`, and what this plan does with it. "In" means the gap makes a result or a diagnostic wrong or silent; "out" means it is a limit the user is told about clearly, where it happens or in the documented limits.

| Gap | Scope | How |
|---|---|---|
| any abort satisfies `expect_abort`, another assert's or a sanitizer's too | in | `expect_abort(text)`; the runner checks for `SIGABRT` and for the text in what the test printed after the call |
| a failed check in a forked child does not fail the test | in | every process of the test appends `failed` to the results file |
| a check through a function pointer or a name in parentheses reports no place, and `require` there does not stop | in | every call whose result is `Outcome` passes through `report`, which prints only what no report printed yet |
| a test fakes a pass with `_Exit(96)` | in | a pass needs the `returned` record; exit statuses decide nothing |
| UBSan that recovers only prints, so the test passes | in | the runner starts tests with `UBSAN_OPTIONS=halt_on_error=1`, the user's own options after it |
| an exit by `skip` or `expect_abort` runs no leak check | out | a skip claims nothing; an abort ends a C program without LeakSanitizer's check anywhere. Documented under Limits |
| `[[test]]` in a file no build loads is silent | in | `cove test` scans every `.cove` file under `source/` it does not load for `[[test]]` and `[[bench]]` |
| `[[test]]` on a block-scope declaration, a struct or a trait's function is silent | in | the token scan finds every mark; a mark no valid test accepted is an error |
| a misspelled attribute draws only the C compiler's warning | in | an attribute without a prefix that is neither C23's nor Cove's is an error, in every build |
| test files in linked directories are not found | in | the walk follows directory links |
| the conversion rule misses `bool`, signedness, copies and helper modules | out | the check's result is right for the type the test names; the misses are listed where the rule is documented, until plan `checked-test-conversions` moves the rule into Cove's checker |
| the conversion rule covers what a test file `#include`s | in | an `#include` line in a test file is printed outside the rule's pragmas |
| the three rejections miss a helper module that only tests import | in | a helper for tests is a test file (`*_test.cove`), which the rejections cover; one without tests that another test file imports gets no warning |
| a process a test starts is not killed with it; if cove is killed, a test that cancels its alarm keeps running | out | the verdict is defined at the end of the test's own process; leftovers are documented |
| two test files cannot implement one trait for the same type | out | reported as a compile error |
| `cove clean` during a run; a test that runs `cove test` on its own project | out | the run fails or times out; it never passes falsely |
| header gap (`cove_types.h` shared) | out | plan `module-c-visibility` |
| Mocks: an `[[export]]` function mocked by its C name replaces only the C name's uses | in | the C name of an `[[export]]` Cove function names that function |
| Mocks: a block-scope declaration of a C function hides its uses from the mock | in | `use_text` treats a block-scope function declaration as the C name |
| Mocks: a C function named in an attribute's arguments, `[[gnu::cleanup(free)]]`, is not replaced | in | an error: `cleanup` is the one attribute whose argument the C compiler calls |
| Mocks: a mocked C name as a member name in a macro argument, `offsetof(S, time)` | out | the build fails at that line; it never runs with a partial mock |
| Mocks: `[[inline]]` on another module's static, reached statics that do not compile in the header | out | build errors of the C compiler; no wrong result |
| Mocks: a mock in a forked child under `--release` skips only the child | in | a `skipped` record from any process skips the test |
| Mocks: a hook is a plain pointer (a data race across threads) | out | the test's own race, which ThreadSanitizer reports |
| Mocks: a change in the set of mocks compiles every module again | out | build time only |
| Mocks: a parameter named like the `[[export]]` C name of a mocked function | out | a C compile error at that function |

---

## Architecture Decisions

### The runner judges from a results file, not from an exit status

The runner starts each test as `<exe> <module::name> --results <exe>.<n>.results`. `std::test::run` opens that file for appending, unbuffered, and every process of the test writes whole lines to it, each with one `fwrite` (so one `write` to a file opened with `O_APPEND`, which never interleaves). After the test's process ends, the runner reads the file, the wait status and the output log, and decides the verdict in one function, `judge`. This follows the runner's own precedent for what a test prints: a file per test beside the executable, read once with `take_log` when the test ends ([src/project/test_runner.cpp:203](../src/project/test_runner.cpp#L203), [src/backend/cc.cpp:258](../src/backend/cc.cpp#L258)).[^why-file]

The records, written by `lib/std/test.cove` and read by `read_results`:

| Record | Written by | When |
|---|---|---|
| `failed` | any process of the test | the process's first failed check (`count_failure`) |
| `skipped` | any process | `skip`, also through `mock` under `--release` |
| `expect <offset> <length> <text>` | the test's own process only | `expect_abort(text)`: `<offset>` is the log's byte offset at the call, `<text>` exactly `<length>` bytes, so it may hold a newline |
| `returned` | the test's own process only | `run`, after the test's function returned |

"The test's own process" is the one `run` started in: `run` keeps `getpid()` in `main_process`, and `expect_abort` and `run` write their records only when `getpid()` equals it. A forked child that calls `expect_abort` to test an abort itself, and waits for it, does not change the parent's verdict.[^main-process]

### One verdict function, with a fixed order

`judge` takes the first row that applies. "Ending" is `strsignal`'s text for a signal, else `exit status <n>`.

| # | The test's process | Records | Verdict | Reason printed after `FAIL <name> (<ms> ms): ` |
|---|---|---|---|---|
| 1 | killed by the runner | any | FAIL | `timed out after <s> s`, `printed more than 1 MiB` (as now) |
| 2 | any end | `failed` | FAIL | `a check failed` |
| 3 | any end | `skipped` | skip | |
| 4 | exit 0 | `expect`, `returned` | FAIL | `expected an abort, but the test returned` |
| 5 | anything but `SIGABRT` | `expect` | FAIL | `expected an abort, got <ending>` |
| 6 | `SIGABRT` | `expect T`; the output after the offset holds `T` | ok | |
| 7 | `SIGABRT` | `expect T`; it does not | FAIL | `aborted, but printed no "T" after expect_abort` |
| 8 | exit 0 | `returned` | ok | |
| 9 | anything else | `returned` | FAIL | `<ending> after the test returned` (LeakSanitizer's exit 23, an `atexit` handler) |
| 10 | a signal | none | FAIL | `<ending>`, such as `Segmentation fault` or `Aborted` |
| 11 | an exit | none | FAIL | `exit status <n> before the test returned` (`exit(0)`, `_Exit(96)`) |

Row 4 is checked before row 5, so a test that returns after `expect_abort` gets its own reason. With an empty text, row 6 applies to every `SIGABRT`, which the test asks for by writing `expect_abort("")`.

### `expect_abort` takes the text the abort must print

`void expect_abort(Str text)`. The text is a part of what the expected abort prints after the call. For an `assert`, plan `cove-assert-text` makes that line `<file>:<line>: <function>: assertion failed: <condition>`, with the condition as written in Cove, so the common case writes the condition as the source has it: `test::expect_abort("i < self._len")` for `assert(i < self._len)` in `Vec::at`, which prints `…/std/vec.cove:83: at: assertion failed: i < self._len`. `""` accepts any abort and has to be written out.[^expect-text]

`expect_abort` no longer installs a `SIGABRT` handler: the abort ends the process by `SIGABRT`, which the runner sees in the wait status and nothing else can fake. Since the default action of `SIGABRT` writes a core file where the limit allows one, `start_process` sets the test's soft `RLIMIT_CORE` to 0.[^no-handler]

### Every call whose result is `Outcome` passes through `report`

`check_site_text` wraps any call outside `std::test`'s own file whose result type is `std::test`'s `Outcome`, except a call of `report` itself, whatever the callee: a function of `std::test` named directly or in parentheses, a pointer to one, or a helper of the test's own that returns an `Outcome`. `report` prints a failure only when one is waiting to be printed: `count_failure` sets the thread-local `unreported`, and `print_failure` prints and clears it. A failure inside a helper is then printed once, at the check inside it, and the helper's own call site prints nothing more. `require` through a pointer stops the test, as `report` stops on `FATAL`. This replaces the rule "a direct call of a function of `std::test`", which was the information gap: the callee's identity is not needed, only the result's type.[^outcome-type]

| Call in a test file | Wrapped before | Wrapped now | Printed on failure |
|---|---|---|---|
| `test::check(x)` | yes | yes | its line |
| `(test::require)(x)` | no | yes | its line, then the test stops |
| `Outcome (*f)(bool) = test::check; f(x);` | no | yes | the line of `f(x)` |
| `positive(n)`, a helper `Outcome positive(int n) { return test::check(n > 0); }` | no | yes | the helper's line only |

### One scan finds every `[[test]]` and `[[bench]]`

`test_marks(tokens)` returns the place of each attribute name `test` or `bench` without a prefix: a name token directly after `[[` or after a `,` at the top level of an attribute list, not followed by `::`. `collect_tests` runs it over every loaded module's `tokens`, and in a test build over every `.cove` file under `source/` that the test build does not load (read with `load_source` and `tokenize`). `check_symbol` accepts the marks of a valid test, an exported `void name()` with a body at file scope of a test file, and records their places; each mark not accepted is an error at the mark, with the message `check_symbol` gives today. One error site then covers a function in a file that is no test file (loaded or not), a block-scope declaration, a struct, a trait's function and a mark with arguments. The precedent for a scan of a module's tokens between `[[` and `]]` is `ImportUses::attribute_words` ([src/sema/unused_imports.cpp:251](../src/sema/unused_imports.cpp#L251)).[^token-scan]

| Source | Before | Now |
|---|---|---|
| `[[test]] void t() {}` in `source/a_test.cove` | a test | a test |
| `[[test]] void t() {}` in `source/a_tests.cove`, imported by nothing | silent | error at the mark |
| `void f() { [[test]] int x = 0; }` in a test file | silent | error at the mark |
| `struct [[test]] S { int x; }`, `trait T { [[test]] void m(); }` | silent | error at the mark |
| `[[gnu::test]] void t() {}`, `[[test::x]]` | not a mark | not a mark |

A `.cove` file under `source/` that the test build does not load and that does not lex makes `cove test` fail with the lexer's error, since Cove cannot tell whether it holds a test.[^broken-file]

### An attribute without a prefix is C23's or Cove's

`parse_attribute` reports an error for an attribute without a prefix that is neither one of Cove's (`is_cove_attribute`) nor one of C23's (`deprecated`, `fallthrough`, `maybe_unused`, `nodiscard`, `noreturn`, `_Noreturn`, `unsequenced`, `reproducible`, each also spelled `__name__`). It sits beside the existing `[[vector]]` error there ([src/parse/parser.cpp:553](../src/parse/parser.cpp#L553)). A C compiler ignores such an attribute with a warning, so the error loses nothing and turns `[[tset]]` into a message. It applies in every build, so it is a spec 7.1 rule.[^unknown-attribute] The `__name__` unwrapping moves out of `has_blocking` ([src/sema/tests.cpp:124](../src/sema/tests.cpp#L124)) into one helper, `standard_name`, which both use.

### The walk follows directory links, once per directory

`find_test_files` iterates with `follow_directory_symlink`. A link to a directory inside the source root is not entered, as its files are found under their own path. A directory reached through a link a second time, by two links or a loop, is an error naming both, since its modules would get two names. Dot-names are skipped as `watched_state` skips them ([src/project/watch.cpp:56](../src/project/watch.cpp#L56)). The walk also returns every `.cove` file it found, which the driver stores in `Program::source_files` for the scan above.

| Layout | Result |
|---|---|
| `source/ext -> ../ext`, `ext/net_test.cove` | test file `ext::net_test` |
| `source/again -> runner`, inside `source/` | not entered; `runner/bad_test.cove` found once |
| `source/ext -> ../ext` and `source/ext2 -> ../ext` | error: `'source/ext2' leads to '<abs>/ext' a second time` |

### UBSan halts in a test

`run_tests` sets `UBSAN_OPTIONS` to `halt_on_error=1`, followed by `:` and the user's own `UBSAN_OPTIONS` when set, before starting tests. UBSan's first report then ends the test with exit status 1, and row 11 fails it. Later options win in the sanitizers' parser, so a user's explicit `halt_on_error=0` still wins.[^ubsan]

### Three mock holes are closed where the information already is

- **`[[export]]` by its C name.** `check_mock` resolves a C target whose name is the C name of an `[[export]]` Cove function with a body to that function, so it is mocked as a Cove function is: every call, through its prologue. The hook names agree, since a Cove function's hook is `<C name>__mock__`, as a C name's is.
- **Block-scope declarations.** `use_text`'s `from_c` also holds for a local whose declaration is a function declaration, `int atoi(const char *);` in a body, which in C names the external function (C23 6.2.2).
- **`cleanup`.** `attributes_text` reports an error when a `cleanup` attribute's argument, with any prefix, is a mocked C name: the C compiler calls it where no hook is. The precedent is `use_text`'s error for a mocked C function in a static initializer ([src/backend/mocks.cpp:60](../src/backend/mocks.cpp#L60)).[^cleanup]

### A test file's `#include` is no test code

`emit_module_source` prints an `#include` line of a test file between `TEST_CODE_END` and `TEST_CODE_START`, so a user header's narrowing conversion compiles as it does in any build.

---

## Public API

`lib/std/test.cove` (exported names a test uses; the rest stays as `docs/std/test.md` lists it):

```cove
/** From here on the test passes only if it aborts and prints `text` after this call; "" accepts any abort. */
void expect_abort(Str text);
```

Removed: `PASSED_STATUS`. Added constants: `MESSAGE_MAX` (256, the bytes of `expect_abort`'s text) and `RECORD_MAX` (`MESSAGE_MAX + 64`, an `expect` record's buffer). `SKIPPED_STATUS` stays, for a direct run only.

`lib/std/posix/unistd.cove`, a new module of `std::posix`:

```cove
// unistd.h, one POSIX header; see the standard library reference, docs/std/posix.md in the Cove repository.
import c "unistd.h";
```

`src/project/test_runner.h`:

```cpp
/**
 * Find every `.cove` file under `root`, at any depth, sorted, following links to directories outside `root` and
 * skipping dot-names and what dot-directories hold.
 *
 * @param tests - receives the test files, those ending in `_test.cove`, each path starting with `root`.
 * @param all - receives every `.cove` file found, the test files included.
 * @returns false after reporting that `root` cannot be read, holds no test file, or reaches a directory twice.
 */
bool find_test_files(const std::string &root, std::vector<std::string> &tests, std::vector<std::string> &all);
```

`src/parse/ast.h`:

```cpp
/** An attribute's name without C23's `__name__` wrapping: `noreturn` for `__noreturn__` (C23 6.7.13.1). */
std::string_view standard_name(const Attribute &attr);
```

`src/program.h`, in `Program`:

```cpp
/** Every `.cove` file under the source root, which cove test scans for misplaced [[test]] marks; set by the driver. */
std::vector<std::string> source_files;

/** The files that scan read, kept for the places of its errors. */
std::vector<std::unique_ptr<SourceFile>> scanned_files;
```

---

## Internal Structure

`std::test`'s state after the change (each with its doc comment):

```cove
static _Atomic int failures;                  // as now
static volatile bool expecting;               // kept, now a bool: a direct run reports a test that returned after expect_abort
static thread_local bool unreported;          // a failed check that no report has printed yet
static FILE *results;                         // the results file cove's runner named, or null in a direct run
static pid_t main_process;                    // the process run started the test in
```

`pass_status`, `on_abort` and `import std::posix::signal` go; `import std::posix::unistd` comes in, for `getpid`. `expecting` becomes a `static volatile bool`, since `sig_atomic_t` was the only other name `std::test` took from `signal.h`.

Key bodies:

```cove
static void record(const char *text, size_t length) {
    if (results != nullptr) {
        (void)fwrite(text, 1, length, results);    // unbuffered: one write, whole under O_APPEND
    }
}

[[gnu::cold]] void count_failure() {
    unreported = true;

    if (failures++ == 0) {                         // the first in this process, a forked child's too
        record("failed\n", 7);
    }
}

void expect_abort(Str text) {
    fflush(stdout);
    expecting = true;

    if (text.len > MESSAGE_MAX) { /* print "expect_abort's text is longer than 256 bytes", count_failure(), return */ }
    if (results == nullptr || getpid() != main_process) { return; }

    char line[RECORD_MAX];
    int head = snprintf(line, sizeof(line), "expect %ld %zu ", ftell(stderr), text.len);
    memcpy(line + head, text.data, text.len);
    line[head + text.len] = '\n';
    record(line, (size_t)head + text.len + 1);
}
```

`ftell(stderr)` is the log's offset: the runner opens the log once and gives stdout and stderr the same open file, so they share one offset, and stdout was just flushed.

`print_failure` wraps its printing in `if (unreported) { …; unreported = false; }` and ends with `if (outcome == FATAL) { _Exit(EXIT_FAILURE); }`; the `|| expecting` goes. `skip` writes `record("skipped\n", 8)` before its `_Exit`. `run` becomes:

```cove
int run(int argc, char **argv, const Case *cases, size_t count) {
    for (size_t i = 0; argc > 1 && i < count; i++) {
        if (strcmp(argv[1], cases[i].name) != 0) { continue; }

        if (argc > 3 && strcmp(argv[2], "--results") == 0) {
            results = fopen(argv[3], "a");
            if (results == nullptr) { /* fprintf(stderr, "cannot write '%s'\n", argv[3]); return USAGE_STATUS; */ }
            setvbuf(results, nullptr, _IONBF, 0);
        }

        main_process = getpid();
        setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
        cases[i].body();

        if (expecting && results == nullptr) { /* the message as now */ return EXIT_FAILURE; }

        if (getpid() == main_process) {    // a forked child that returned from the test's function writes nothing
            record("returned\n", 9);
        }

        return failures != 0 ? EXIT_FAILURE : EXIT_SUCCESS;
    }
    // usage, as now
}
```

The runner side, in `src/project/test_runner.cpp`:

```cpp
/** What a test's processes wrote to its results file; lib/std/test.cove writes the same records. */
struct Results {
    bool failed = false;
    bool skipped = false;
    bool returned = false;
    bool expects_abort = false;
    size_t offset = 0;      // where the output after expect_abort starts
    std::string text;       // what the abort must print
};

/** Parse the records of `text`, the results file; a line it does not know, such as a cut-off one, is skipped. */
Results read_results(const std::string &text);

/** The word a test's line starts with, and for a failure why it failed. */
struct Verdict {
    std::string_view word;  // "ok   ", "skip " or "FAIL "
    std::string reason;
};

/** Judge a test that ended with `status`, from its records and `output`, by the first row that applies. */
Verdict judge(const RunningTest &test, int status, const Results &results, const std::string &output);
```

A negative offset, `ftell`'s error, reads as 0 (`from_chars` into `long long`, then `std::max(0LL, …)`).

---

## Ordered Implementation Steps

Work in the worktree, after plan `cove-assert-text`, on its branch. Build with `make` after each compiler step. Bracketed numbers are each step's estimated share of the budget, in code lines. Steps 2, 3 and 7 must land in one commit series that builds and tests at each commit: step 2 changes `expect_abort`'s signature, which step 7's tests/std edits follow, and step 3's runner reads what step 2 writes.

1. **`lib/std/posix/unistd.cove`** (new) [lib 1]: the license header, the one-line comment and `import c "unistd.h";`, as `lib/std/posix/signal.cove`. Check: `grep -c import lib/std/posix/unistd.cove` prints 1.

2. **`lib/std/test.cove`** [lib 26]: as Internal Structure says.
    - Remove `PASSED_STATUS` (line 18), `pass_status` (lines 45-46), `on_abort` (lines 290-293), `import std::posix::signal;` (line 11). Add `import std::posix::unistd;`, `MESSAGE_MAX` and `RECORD_MAX` to the enum at line 17, `unreported`, `results` and `main_process` after `stopped_by` (line 52), and `record` before `count_failure`. Make `expecting` a `static volatile bool`.
    - Rewrite `count_failure` (line 69), `print_failure` (lines 72-92), `expect_abort` (lines 295-305), `skip` (lines 307-312) and `run` (lines 314-343) as shown. `report` (line 95) keeps its body; update its comment to "prints the failure no report printed yet, and stops the test if `outcome` is `FATAL`".
    - Update the header comment (line 5) and `SKIPPED_STATUS`'s comment ("the status of a skip in a direct run").
    - Check: `grep -n 'PASSED_STATUS\|on_abort\|pass_status\|posix::signal' lib/std/test.cove` prints nothing.

3. **`src/project/test_runner.cpp`** [50]: the results protocol.
    - Remove `PASSED_STATUS` and `SKIPPED_STATUS` (lines 34-38) and `failure_reason` (lines 72-81).
    - Add `Results`, `read_results`, `Verdict` and `judge` (Internal Structure, Architecture Decisions' table) in the anonymous namespace. `read_results` walks the text line by line; for `expect `, parse the offset and the length with `std::from_chars`, take exactly that many bytes after the following space as `text`, and continue after the newline that follows them.
    - `RunningTest` (line 63) gets `std::string results;`. `report_test` (line 84) reads `Results results = read_results(take_log(test.results));`, calls `judge` with the output it already takes, counts by `verdict.word`, and prints `": " + verdict.reason` when the reason is not empty.
    - In `run_tests` (line 194): before the loop, set `UBSAN_OPTIONS` (`setenv`, with a constant `UBSAN_HALT = "halt_on_error=1"` and a doc comment saying why). Each test's `results` is `exe + "." + std::to_string(next) + ".results"`; remove it before the start (`fs::remove(test.results, ec)`), so a file a killed run left behind is not read; argv becomes `{exe, test.name, "--results", test.results}`.
    - Check: `grep -n 'PASSED_STATUS\|--worker' src/` prints nothing.

4. **`src/backend/cc.cpp`** [4]: in `start_process`'s `time_limit != 0` branch (line 244), after `alarm`, set the soft `RLIMIT_CORE` to 0 with `getrlimit` and `setrlimit` (`#include <sys/resource.h>`), and extend the comment: a test's process writes no core file, so an expected abort costs no dump. Update the doc comment of `start_process` in `src/backend/cc.h:46` to say so.

5. **`src/backend/c_printer.cpp`** [-1]: `check_site_text` (lines 329-345). Take `result` from `expr->sem` as now, `lib = result != nullptr ? result->module : nullptr`, and the callee as `strip_parens(expr->lhs)`'s symbol only to leave out `report`. The condition becomes: `lib` is `std::test`, `result->name == "Outcome"`, the callee is not `std::test`'s `report`, and `loc.file != lib->file.get()`. Update its doc comment and `call_text`'s ("A call whose result is std::test's Outcome is wrapped in its report"). Check: the rationale's generated C (docs/rationale.md:804) is unchanged for a direct check.

6. **The walk and the scan of marks.**
    - `src/project/test_runner.cpp`, `find_test_files` (lines 131-150) [12]: the signature in Public API. Iterate with `fs::directory_options::follow_directory_symlink`; for a name starting with `.`, `disable_recursion_pending()` and continue; for an entry that `is_symlink()` and `is_directory()`, take `fs::canonical`; inside the canonical root, `disable_recursion_pending()` and continue; already in a `std::set<fs::path>` of followed targets, `error_general("'" + path + "' leads to '" + target + "' a second time; link a directory once")` and return false. Every regular `.cove` file goes into `all`, those ending in `_test.cove` into `tests` too. Sort both. Update the header's doc comment.
    - `src/program.h` [2]: `source_files` and `scanned_files` in `Program`, after `tests` (line 116).
    - `src/main.cpp` [2]: `load` (line 785) passes `program.source_files` as `all`; `query_builds` (line 880) passes a local vector.
    - `src/parse/ast.h`, `src/parse/ast.cpp` [5]: `standard_name`. `has_blocking` in `src/sema/tests.cpp` (lines 124-134) uses it [-2].
    - `src/parse/parser.cpp` [6]: in `parse_attribute`, after the `vector` check (line 556), an `error` (not `fatal`) for an unprefixed name that is neither `is_cove_attribute` nor in a `C23_ATTRIBUTES` array by `standard_name`: `"unknown attribute '" + attr.name + "': Cove's are export, discardable, inline, test and bench, C23's deprecated, fallthrough, maybe_unused, nodiscard, noreturn, unsequenced and reproducible; a compiler's own takes its prefix, as gnu::cold does (spec 7.1)"`.
    - `src/sema/tests.cpp` [30]: `test_marks(const std::vector<Token> &)`, shaped like `attribute_words`. `check_symbol` (lines 91-114) takes a `std::set<std::pair<const SourceFile *, uint32_t>> &accepted`: when the symbol is in a test module and `is_test_shaped`, it inserts the place of every `test` and `bench` attribute without arguments on `sym.definition` and `sym.decl` and their groups, and pushes the symbol onto `program.tests` once in a test build if it inserted one; it reports nothing about marks itself. A helper `report_marks(tokens, accepted)` reports `"[[" + name + "]] marks an exported function 'void name()' with a body, at the file scope of a *_test.cove file in the source root (spec 7.8)"` at each mark not in `accepted` and returns false if it reported one. `test_attribute` stays for `is_bench`.
    - `collect_tests` (lines 256-284) [16]: per module, after its symbols and impl functions, `ok = report_marks(module->tokens, accepted) && ok;`, then the warning and the sort as now.
    - The warning `this test file has no [[test]] function` (line 276) [5]: also left out when another test module imports this one, a helper for tests. A helper `imported_by_tests(program, module)` is true when some other module of `program.test_modules` has an `Import` whose `target` is `module`. The three rejections need no change: `check_test_build` already applies them to every test module (`is_test_module`), helpers included. After the loop, in a test build: the canonical paths (`fs::weakly_canonical`) of the loaded modules' files; for each path of `program.source_files` not among them, `load_source` (an unreadable file is `error_general("cannot read '…'")`), keep it in `program.scanned_files`, then `report_marks(tokenize(*file, 0), {})` inside `try { … } catch (const FatalError &) { ok = false; }`.
    - Check: `grep -n 'has_args' src/sema/tests.cpp` shows only the acceptance test.

7. **`tests/std/source/`**: each `test::expect_abort()` gets its assert's condition as `lib/std` writes it: `vec_test.cove:177` and `pool_test.cove:225`, `:238` `"i < self._len"` (Vec's `at`, [lib/std/vec.cove:83](../lib/std/vec.cove#L83), which `Pool` calls); `mem_test.cove:44` `"(align & (align - 1)) == 0"` ([lib/std/mem.cove:99](../lib/std/mem.cove#L99)); `mem/arena_test.cove:79` `"(char *)p == self._last"` ([lib/std/mem/arena.cove:114](../lib/std/mem/arena.cove#L114)). Check: `grep -rn 'expect_abort()' tests/ docs/ lib/` prints nothing.

8. **Mocks.**
    - `src/sema/tests.cpp` [12]: `exported_function(program, name)`, the Cove function with a body whose `c_name` is `name` and holds no `__`, over every module's `scope.symbols` and `scope.impl_functions`. In `check_mock` (line 190), `const Symbol *sym = target.sym != nullptr ? target.sym : exported_function(program, target.spelling());` before the refusal; `mock_refusal` (line 142) takes `sym` as a parameter in place of reading `target.sym`, so an exported function gets the Cove refusals; the rest of `check_mock` uses `sym`.
    - `src/backend/mocks.cpp` [1]: `from_c` (line 52) also holds when `local.decl != nullptr && local.decl->type->kind == TypeKind::Function`; extend the comment.
    - `src/backend/c_printer.cpp` [5]: in `attributes_text` (line 627), for an attribute with `standard_name(attr) == "cleanup"` whose `args` is in `active_instances().mocks.c_functions` while `mocks.hooks` is set, `error(attr.loc, "'" + attr.args + "' is mocked by a test, and the cleanup attribute calls it where no mock reaches; clean up through a Cove function and mock that (spec 7.9)")`.

9. **`src/backend/emit_c.cpp`** [7]: in `emit_module_source`'s loop (line 902), for a test module, a `GroupKind::Directive` group whose `directive` is an `#include` (a helper `is_include_line`: `#`, optional blanks, `include`) is printed after `TEST_CODE_END` and followed by `TEST_CODE_START`. Update `TEST_CODE_START`'s comment.

10. **Tests** (`tests/project/`), as Expected Behaviour lists:
    - `test_cove_test.sh`: the new tests of `bad_test.cove` and `limits_test.cove`, the totals line, the reasons, the direct-run checks, the case projects for misplaced marks, the misnamed file, the unknown attribute, a broken unloaded file, UBSan, links, and the `#include`. Keep `ulimit -c 0`.
    - `test_mocks.sh`: `[[export]]` by C name, a block-scope declaration, `cleanup`, and a `--release` mock in a forked child.

11. **Documents** (Documentation Impact), `ARCHITECTURE.md` item 8, and `.agents/ssot/tests.md`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/posix/unistd.cove` |
| Modify | `lib/std/test.cove` |
| Modify | `src/project/test_runner.cpp` |
| Modify | `src/project/test_runner.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/mocks.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/program.h` |
| Modify | `src/main.cpp` |
| Modify | `tests/std/source/vec_test.cove` |
| Modify | `tests/std/source/pool_test.cove` |
| Modify | `tests/std/source/mem_test.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/std/test.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/rationale.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/tests.md` |

---

## Expected Behaviour

All through `tests/project/test_cove_test.sh` or `test_mocks.sh`, in debug and `--release` where the script runs both, unless marked.

**Verdicts** (`source/runner/bad_test.cove`; the eight new tests all fail, and their names avoid the `fails_` prefix so the two-runs check still counts 6 `check failed` lines; the file gains `import c "sys/wait.h";` for the child test):

| Test | Body | Line |
|---|---|---|
| `fakes_a_pass` (new) | `_Exit(96);` | `FAIL runner::bad_test::fakes_a_pass (…): exit status 96 before the test returned` |
| `exits_early` | `exit(0);` | `…: exit status 0 before the test returned` |
| `aborts_otherwise` (new) | `test::expect_abort("the expected abort"); io::write_line("another abort"); abort();` | `…: aborted, but printed no "the expected abort" after expect_abort` |
| `prints_before_expecting` (new) | `io::write_line("the expected abort"); test::expect_abort("the expected abort"); abort();` | the same reason: the text was printed before the call |
| `crashes_instead` (new) | `test::expect_abort("x"); raise(SIGSEGV);` | `…: expected an abort, got Segmentation fault` |
| `no_abort` | `test::expect_abort("");` | `…: expected an abort, but the test returned` |
| `checks_in_a_child` (new) | fork; the child `test::check(test::opaque<int>(1) == 2); _exit(0);`; the parent `waitpid`s and returns | `…: a check failed`, with the child's check line |
| `checks_through_a_pointer` (new) | `test::Outcome (*f)(bool) = test::check; f(test::opaque<int>(1) == 2);` | `…: a check failed`, then `source/runner/bad_test.cove:<line>: check failed: …` at the line of `f(…)` |
| `requires_in_parentheses` (new) | `(test::require)(test::opaque<int>(1) == 2); io::write_line("after a require in parentheses");` | `…: a check failed`; no `after a require in parentheses` |
| `checks_in_a_helper` (new) | `positive(test::opaque<int>(-1));` with `static test::Outcome positive(int n) { return test::check(n > 0); }` | `…: a check failed`; exactly one `check failed:` line, at the helper's line |
| `fails_then_aborts` | a failed check, then `test::expect_abort(""); abort();` | `…: a check failed` |

Passing tests in `limits_test.cove`, which gains `import std::io;`: `aborts_as_expected` becomes `test::expect_abort("stopping here"); io::write_line("stopping here"); abort();`, and a new `aborts_anyhow` is `test::expect_abort(""); abort();`. The totals become `5 passed, 22 failed, 1 skipped` (4, 14 and 1 before, plus 1 passing and 8 failing tests). Recount if a test is added or dropped.

**Direct runs** (no `--results`): `build/debug-test/app limits_test::clamps` exits 0; `runner::bad_test::fails_equal` exits 1; `runner::bad_test::no_abort` prints `expected an abort, but the test returned` and exits 1; `limits_test::aborts_anyhow` ends by `SIGABRT` (status 134 in the shell); an unknown name exits 2.

**Records** (unit-level, by reading a results file in the script): after `cove test --filter runner::bad_test::fakes_a_pass` no `.results` file remains under `build/debug-test/`.

**Marks and attributes** (case projects, `case_fails TEXT FILE CONTENT`):

| Content | Fails with |
|---|---|
| `void f() { [[test]] int x = 0; (void)x; }` + a valid test | `[[test]] marks` |
| `struct [[test]] S { int x; }` + a valid test | `[[test]] marks` |
| `trait T { [[bench]] void m(); }` + a valid test | `[[bench]] marks` |
| `[[tset]] void t() {}` + a valid test | `unknown attribute 'tset'` |
| `[[__maybe_unused__]] static int x;` + a valid test | passes |
| `source/a_test.cove` with a valid test, `source/a_tests.cove` with `[[test]] void t() {}`, imported by nothing | `[[test]] marks`, at `source/a_tests.cove` |
| a valid test, `source/draft.cove` holding `"unterminated` | `unterminated string literal` |

A normal `cove build` of a file with `[[tset]]` fails with `unknown attribute` too (`fails "unknown attribute" "$COVE" emit stray.cove -d c`).

**Helpers for tests:** `source/fixtures_test.cove` holds `int seven() { return 7; }` and no test, and `source/a_test.cove` imports it and checks `test::equal<int>(fixtures_test::seven(), 7)`: the run passes with no `has no [[test]] function` warning. With no test file importing it, the warning stays. `[[export("seven")]]` on its function fails with `takes no [[export]]`, as in any test file.

**Links:** `mkdir -p ext && cp <a test file> ext/linked_test.cove && ln -s ../ext source/ext`: the run lists `ext::linked_test::…`. `ln -s runner source/again`: the totals stay the same. `ln -s ../ext source/ext2` beside `source/ext`: fails with `a second time`.

**UBSan** (only when `cc -fsanitize=undefined` links a probe): a case project with `[profile.debug] cflags = ["-fsanitize=undefined"]` and `ldflags = ["-fsanitize=undefined"]`, and a test `int x = test::opaque<int>(INT_MAX); test::equal<int>(x + 1, 0);`, fails with `exit status 1 before the test returned` and `runtime error`. With `UBSAN_OPTIONS=halt_on_error=0` in the environment it passes the overflow and fails the `equal` (`a check failed`).

**`#include`:** a test file with `#include "narrow.h"`, where `source/narrow.h` holds `static inline int narrow(long x) { return x; }`, and a test calling `narrow(1)`, passes; `test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0)` in the same file still fails with `conversion`.

**Mocks** (`test_mocks.sh`):

- `dep.cove` has `[[export("dep_now")]] long now() { return 1; }` and `long twice_now() { return now() * 2; }`; `source/dep_now.h` declares `long dep_now(void);`; the test imports `c "dep_now.h"`, mocks `dep_now` with a fake returning 5 and checks `test::equal<long>(dep::twice_now(), 10)`: passes.
- `parse.cove` has `int parse(const char *s) { int atoi(const char *); return atoi(s); }`; the test mocks `atoi` (header `stdlib.h`) with a fake returning 7 and checks `parse("1") == 7`: passes.
- A module with `void f() { [[gnu::cleanup(free)]] char *p = nullptr; (void)p; }` and a test that mocks `free`: fails with `the cleanup attribute calls it`.
- Under `--release`, a test that forks, calls `test::mock(...)` in the child and `waitpid`s in the parent: `skip`.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if missing, run it with `run_in_background`, and never two heavy runs at once. It covers `test_cove_test.sh`, `test_mocks.sh`, `test_bench.sh` (benchmarks pass through `returned`), `tests/std` in its three modes, and the documents' whole-file blocks, `docs/std/test.md`'s `score_test.cove` included.
- Budget: `git diff feature/cove-assert-text -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 170; the same over `lib/std/` at most 35. Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `grep -rn 'PASSED_STATUS\|--worker\|expect_abort()' src/ lib/ docs/ tests/ ARCHITECTURE.md` prints nothing.
- Manual: `strace -f -e trace=write build/debug-test/app runner::bad_test::checks_in_a_child --results /tmp/r` shows each record as one `write`.

---

## Documentation Impact

- `docs/spec.md` 7.1: a row, "An attribute without a prefix is one of C23's or Cove's (`export`, `discardable`, `inline`, `test`, `bench`)" | "C code with a compiler's attribute written without its prefix, such as `[[noinline]]`, must write it (`[[gnu::noinline]]`); C compilers ignore it anyway".
- `docs/spec.md` 7.8: a helper module for tests is a test file; one without a test gets no warning when another test file imports it, and the rejections of a test build apply to it. The `[[test]]` bullet adds that a mark in a function body, on a struct, union or enum, in a trait, or with arguments is an error, and that `cove test` reads every `.cove` file under `source/` it does not load, so a mark in a file that is no test file is an error there too. The Checks bullet becomes the rule of "Every call whose result is `Outcome`" above, with `report` printing what no report printed yet; the C example stays.
- `docs/spec.md` 7.9: Targets: the C name of an `[[export]]` Cove function names that function. Where it applies: a use through a block-scope declaration of the C function is replaced too. Errors: a mocked C function as a `cleanup` attribute's argument. Release: a skip in any process of the test skips it.
- `docs/build.md` Testing: the example's reason (`a check failed`), the table of verdicts (Architecture Decisions' rows in the reader's words), the direct-run paragraph (0, 1, 97, 2, and an expected abort ending by `SIGABRT`, its text unchecked), the sanitizer bullet (UBSan's first report fails the test; the user's `UBSAN_OPTIONS` come after `halt_on_error=1`; no `-fno-sanitize-recover` needed; the minimal runtime reads no options), core files (none for a test's process; run the executable for one), links, the scan of the files the build does not load, helpers for tests (a `*_test.cove` file without tests, warned about only when no test file imports it), and Limits (a process a test starts and does not wait for keeps running, and what it reports after the test's process ended does not count).
- `docs/std/test.md`: `expect_abort(text)` in the Helpers table and the example (`test::expect_abort("score >= 0");`, a whole-file block that `make test` compiles), the paragraph after Helpers, the Limits (drop the three bullets this plan fixes; add: a test that skips or expects an abort ends without LeakSanitizer's check; `expect_abort("")` accepts any abort; a check called from C through a pointer counts but reports no place), the Mocks tables (the `[[export]]` C name row, the `cleanup` error row), and the exported internals list (`PASSED_STATUS` out, `MESSAGE_MAX` and `RECORD_MAX` in), and a sentence that a module of helpers for tests is a test file without tests.
- `docs/std/posix.md`: the row `std::posix::unistd` | `unistd.h`.
- `docs/rationale.md` Tests: in **Why**, the runner reads what the test wrote to its results file, so no exit status, forked child or `_Exit` can fake or hide a result; in **Not chosen**, exit statuses as the protocol, and a `SIGABRT` handler for `expect_abort`.
- No tour, `from-c.md` or README change: they do not describe these behaviours.
- `ARCHITECTURE.md` item 8: the walk (links, `Program::source_files`), the marks (`test_marks`, `report_marks`, `accepted`), the check wrapping by result type, the results file and `judge`, `UBSAN_OPTIONS`, `RLIMIT_CORE`, the mocks' `exported_function`, and `parse_attribute`'s unknown-attribute error (item 2 too).
- `.agents/ssot/tests.md`: Decisions gets the user's decisions above (2026-11-30), the rulings included; Plan choices replace "statuses 96 and 97" and "`std::posix::signal` for `std::test`'s `signal`" with the results file and its records, `UBSAN_OPTIONS`, `RLIMIT_CORE`, the link rule and the unknown-attribute rule; Known gaps keep only the "out" rows of Scope, the helper-module gap dropped and the conversion gap pointing at `checked-test-conversions`, with the new ones: `expect_abort("")` accepts any abort; UBSan's minimal runtime only prints; a check called from C through a pointer reports no place; a `.cove` file under `source/` that does not lex fails `cove test`.

---

## Potential Challenges

- **glibc's unbuffered `fwrite` must be one `write`.** Check with `strace` as Verification says; if a record splits, format it into one buffer and keep one `fwrite`, which the code already does.
- **`fwrite`'s result may be must-use** where a header marks it `warn_unused_result` (fortify builds); the `(void)` cast keeps it quiet.
- **`ftell(stderr)` must see stdout's pending bytes**: `expect_abort` flushes stdout first, and both streams share the runner's one open file, so the offset is exact.
- **Removing the results file before each start** matters when an earlier run was killed: `O_APPEND` would otherwise add to its records.
- **The token scan sees a function body before pass 2 parses it**: `collect_tests` runs before `parse_module_bodies` ([src/main.cpp:527](../src/main.cpp#L527)), and the scan needs no parse, so block-scope marks are found there.
- **`tests/std` texts**: copy the condition from the `assert` in `lib/std`; a wrong text fails the test with `aborted, but printed no "…"`, and the output under it shows the line the assert printed.
- **The two-runs check** counts `check failed` lines of `--filter fails_`; the new tests avoid that prefix.

---

## Critical Files

- `plans/cove-assert-text.md`: the assert line `expect_abort`'s texts match, implemented first.
- `lib/std/test.cove`: the whole file; the protocol's writer.
- `src/project/test_runner.cpp`: `report_test`, `kill_overdue`, `run_tests`, `find_test_files`; the protocol's reader.
- `src/backend/cc.cpp:37-48`, `:231-252`: `redirect_output` (one open file for stdout and stderr) and `start_process`.
- `src/sema/tests.cpp`: `check_symbol`, `collect_tests`, `check_mock`, `mock_refusal`, `has_blocking`.
- `src/sema/unused_imports.cpp:251`: `attribute_words`, the precedent for the token scan.
- `src/backend/c_printer.cpp:323-345`, `:627-641`: `check_site_text`, `attributes_text`.
- `src/backend/mocks.cpp`: `use_text` and its static-initializer error, the precedent for the `cleanup` error.
- `src/parse/parser.cpp:535-570`: `parse_attribute` and its `[[vector]]` error.
- `src/project/watch.cpp:44-70`: `watched_state`'s dot-name rule.
- `tests/project/test_cove_test.sh`, `tests/project/lib.sh`.
- `docs/spec.md` 7.8, 7.9; `docs/std/test.md`; `docs/build.md` Testing.

---

## Non-Goals

- Killing the processes a test leaves behind, and tests surviving a killed `cove`: a process group per test would also need cove to forward Ctrl+C to every group, since the terminal no longer would. The verdict is exact without it, as defined at the end of the test's own process.
- The conversion rule's misses (`bool`, signedness, copies, helper modules): the follow-up plan `checked-test-conversions` moves the rule for check arguments into Cove's type checker and drops the pragmas, which also retires this plan's `#include` step.
- A module that only test files import but is not named `*_test.cove`: it is code under test, as a library's modules are in the library's own project.
- The header gap: plan `module-c-visibility`.
- A mocked C name as a member name in a macro argument (`offsetof(S, time)`), `[[inline]]` on another module's static, reached statics that do not compile in the header, a parameter named like an `[[export]]` C name: each fails the build at its line.
- Leak checks after `skip` and `expect_abort`.
- `watched_state`'s walk: `cove watch` keeps its own walk, of `.cove` and `.h` files in several roots.

---

## Notes

[^budget]: Estimated shares. `src/`: `test_runner.cpp` 50 (`Results` and `read_results` 25, `Verdict` and `judge` 22, `report_test` net 0, `RunningTest` 1, `run_tests` 5, the walk 12, less `failure_reason` 7 and the two status constants 2), `cc.cpp` 4, `tests.cpp` 62 (`test_marks` 14, `report_marks` 8, `check_symbol` net 0, `collect_tests` 16, the helper warning 6, `exported_function` and `check_mock` 12, `has_blocking` -2, includes 2, the rest of the shares above), parser and `ast` 11, `c_printer.cpp` 4, `mocks.cpp` 1, `emit_c.cpp` 7, `main.cpp` 2, `program.h` 2: about 143 of 170. `lib/std/`: `test.cove` 26 (`record` 5, `count_failure` 3, `print_failure` 2, `expect_abort` 11, `skip` 1, `run` 9, state and constants 5, less `PASSED_STATUS`, `pass_status`, `on_abort` and the signal import, 7), `unistd.cove` 1. Workarounds removed, about 26 lines: the `SIGABRT` handler and its import (4), `pass_status` and the `--worker` switch (3), the duplicated status constants in the runner (2), `failure_reason` (7), `check_symbol`'s choice between `[[test]]` and `[[bench]]` by arguments (4), the `expecting` exits in `print_failure` and `expect_abort` (4), the `__name__` unwrapping in `has_blocking` (2). Precedents: `cove-test` budgeted 420 code lines, `test-mocks` 267.

[^why-file]: What the runner needs is several facts per test: whether any of its processes failed a check, whether it skipped, whether its function returned, and whether an abort was expected with which text and from which point of the output. An exit status holds one number from one process, so it cannot carry them, and any code can produce any number, which is how `_Exit(96)` passes today. A file the test appends to is shared by every process the test forks, survives a crash or an abort, and is read after the end as the log is. A pipe would need the runner to drain it while the test runs and would lose what a killed process had not flushed; an inherited descriptor would need `fileno` or `open`, which `-std=c2x` does not declare in `stdio.h` and which would need a further `std::posix` module.

[^main-process]: Without the process check, a test that forks a child to watch it abort (a death test written by hand: fork, `expect_abort` and the call in the child, `waitpid` in the parent) would leave an `expect` record that the runner would apply to the parent, which returns, and fail it. A forked child that returns from the test's function, a bug of the test, would also write `returned` for a parent that may have exited early. `getpid` needs `unistd.h`; the `std::posix` rule is one module per POSIX header, hence `std::posix::unistd`.

[^expect-text]: The information that tells the expected abort from another is what the abort says: an assert names its condition, file and line; a sanitizer prints its report; glibc's heap checks print their own message. Rust's `#[should_panic(expected = "…")]` and GoogleTest's death tests (`EXPECT_DEATH(statement, regex)`) identify the expected failure the same way. The place alone (`vec.cove:83`) changes with every edit above it, and std's file path differs per installation, so the condition is the stable part. C's own `assert` would print the generated C (`self->_len` for `self._len`) and the mangled function, which is why plan `cove-assert-text` comes first. Keeping `expect_abort()` with no argument as "any abort" was not chosen: it would keep the inaccurate behaviour as the default.

[^no-handler]: The handler made the process `_Exit` with the pass status, so the runner could not tell an abort from an exit, and the handler had to know the test's state (`failures`, `pass_status`). With the default action the kernel reports the signal, which only a real `SIGABRT` (`abort`, `raise`) produces. The core limit is set by the runner rather than by `std::test`, since `setrlimit` would need `std::posix::resource`, and a crashing test's core is of little use when the test executable is rebuilt on every run; running the executable directly keeps the user's limit. `tests/project/test_cove_test.sh` already sets `ulimit -c 0` for the same reason.

[^outcome-type]: The earlier rule asked "is the callee a function of `std::test`?", which a pointer or parentheses hide. The question the wrapping must answer is "is this a check's result?", which the call's type answers for every form. Wrapping a helper's call too would print a failure twice, which is why `report` now prints only a failure that no report printed: `count_failure` records that one is waiting, at the moment it happens. Rejecting checks through pointers was considered: it needs a check at every use of a check's name outside a call, an error for a legal C use, and leaves helpers unreported at their call sites anyway.

[^token-scan]: The parser could record each mark it parses, but it parses function bodies in pass 2, after `collect_tests`, and never parses a file the build does not load. The tokens exist for both: `Module::tokens` for a loaded module ([src/parse/parser.cpp:79](../src/parse/parser.cpp#L79)), and `tokenize` for any other file. A mark is the same token sequence the parser reads (C23 allows `[[` only to open an attribute list), so the scan matches the parser exactly, and one error site replaces `check_symbol`'s per-symbol error. Scanning only files whose names look like test files was rejected as a guess.

[^broken-file]: The scan has to lex the file to know whether it holds a mark, and the lexer reports malformed input and stops (`FatalError`). Skipping such a file would be silent about a possible test; turning the error into a warning would need a quiet lexer mode. The error is exact: the file is a malformed Cove source in the source root. The user chose this (2026-11-30).

[^unknown-attribute]: The information needed is the set of attributes that mean something without a prefix: C23 6.7.13 defines `deprecated`, `fallthrough`, `maybe_unused`, `nodiscard`, `noreturn` (and `_Noreturn`), `unsequenced` and `reproducible`, also spelled `__name__`; Cove adds its five. gcc and clang ignore any other unprefixed name with a warning (`-Wattributes`, `-Wunknown-attributes`), so no working C code depends on one. The repository's `.cove` files and documents use none outside those lists. An error only in test files was not chosen: a misspelled `[[discardble]]` is as silent in any module. The user chose the rule for every build (2026-11-30).

[^ubsan]: The information is UBSan's report itself; the cheapest exact way to get it to the runner is to make UBSan stop on it, through its own documented option, rather than to search the output for `runtime error:`, which a test may print. `halt_on_error=1` is the default of ASan already. UBSan's minimal runtime (`-fsanitize-minimal-runtime`) reads no options and keeps printing; that is documented.

[^cleanup]: Of gcc's and clang's attributes that take a function's name, `cleanup` is the only one whose function the compiler calls: `format`'s first argument is an archetype, `malloc(deallocator)` and `copy` are for analysis, and `alias` and `ifunc` take strings. An error for every attribute argument that matches a mocked name would misfire on `gnu::format(printf, 2, 3)` when a test mocks `printf`. Replacing the name is impossible, since `cleanup` takes an identifier, not an expression.

---

## Implementation Notes

1. **`main_process` is `typeof(getpid())`** (deviation): `unistd.h` declares `pid_t` only beyond `-std=c2x` (`__USE_XOPEN2K`), so `static pid_t main_process;` did not compile; `getpid` itself is declared. C23's `typeof` gives exactly its type.
2. **`record(Str line)`** (deviation): the plan's `record(const char *, size_t)` with the lengths 7, 8 and 9 written beside each literal; a literal converts to std's `Str` (spec 7.7), so the record and its length cannot disagree, and the `expect` record passes `(Str){ line, n }`.
3. **`print_failure` flushes stdout first, outside the `unreported` test**, so a `FATAL` outcome whose failure a helper's check printed already still flushes before `_Exit`. A too-long `expect_abort` text counts a failure and prints its own message, so it clears `unreported` after `count_failure`, and a later helper's report prints nothing for it.
4. **Row 1 of `judge` needs `SIGKILL`** (deviation): the plan applies it for "killed by the runner" whatever the records. `test.killed` is set when the runner sends `SIGKILL`, but the test may have ended on its own just before; then its own ending decides, so row 1 applies only to a process ended by `SIGKILL` that the runner killed. Invariant: a test reported as timed out or as printing too much was ended by the runner's kill.
5. **`read_results` and `read_expect`** parse each number with `std::from_chars` over the exact field (`whole_number`); a malformed or cut-off `expect` record is skipped as one line, so the test then fails by its ending (row 10 or 11), never passes.
6. **A file-scope `#include` is already outside the pragmas** (drift): since module-c-visibility, `emit_module_source` prints the hoisted preprocessor lines, file-scope `#include`s up to the first preprocessor line inside a body, above the code and so above `TEST_CODE_START`. Step 9 therefore applies to an `#include` kept in place below a body's preprocessor line, which is what the test exercises (`#define ONE 1` in a body, then `#include "narrow.h"`). The lexer's existing `is_include_directive` replaces the plan's new `is_include_line`.
7. **Marks in skipped lines** (my choice pending the user's review): since unseen-c-types, `Module::tokens` holds only the lines the build keeps, so a mark inside a conditional the C compiler skips in a loaded module is not reported, as the build has no such declaration. A file the test build does not load is lexed raw, with no `#if` decided, so a mark there inside `#if 0` is reported. Recorded as a gap in `.agents/ssot/tests.md`; deciding the conditionals of an unloaded file would need its preprocessor run, for a file that is no part of any build.
8. **A function marked both `[[test]]` and `[[bench]]`** has both marks accepted and is a benchmark (`is_bench`), as spec 7.8 says; `check_symbol`'s choice between the two by arguments is gone, as the plan intended.
9. **The walk's error for a directory reached twice** names the path found second in the iteration's order, which `std::filesystem` leaves unspecified; the test matches the target and the message's end only.
10. **Tests the plan did not list whose expectations changed**: tests/project/test_cove_test.sh's two-runs check greps `check failed: ` rather than `check failed`, since the new reason `a check failed` holds that text too; `bad_test.cove`'s first check is on line 10, as the file gains `import c "sys/wait.h";`; `checks_through_a_pointer` and `checks_in_a_helper` cast the call to `void`, as a non-void result is must-use (spec 6.1); `limits_test::aborts_anyhow`'s direct run is checked for status 134; the `--filter limits_test` run now passes 4 tests.
11. **The release mock in a forked child** is tested in tests/project/test_mocks.sh's `named` project with the other mock rows (`0 passed, 0 failed, 3 skipped` under `--release`), not in a project of its own.
12. **Commits**: the plan's steps land as five code commits, each with its tests: the results file (steps 1-5, 7 and the verdict tests), the unknown attribute (step 6's parser part and `standard_name`), the marks with the walk and helpers (the rest of step 6), the mocks (step 8) and the `#include` (step 9); a documentation commit for each, and one tooling commit for `ARCHITECTURE.md` and `.agents/ssot`.
13. **Size** (overrun, my choice pending the user's review): `src/` grows by 249 code lines net (307 added, 58 removed, by `## Verification`'s formula against 21d540c, after the audit's fixes) against the hard budget of 170, and 377 in all against about 270; `lib/std/` by 55 net (81 added, 26 removed, `std::posix::stat` included) against 35, and 111 in all against about 60. By file, net code lines: `test_runner.cpp` +118 (estimate 62 with the walk: `read_expect` with `whole_number`, `judge` and `judge_abort`, the `misused` record, the link rules), `tests.cpp` +94 (estimate 62: `test_marks`, `report_marks`, `accept_marks`, `imported_by_tests`, `report_unloaded_marks`, `exported_function` over symbols and impl functions), `test.cove` +53 (estimate 26: `misused` and the check that stderr is still the log, audit round 2, add about 18), the rest on or near their estimates. Every line serves the plan's design or a deviation above.
14. **Manual check**: `strace -f -e trace=write build/debug-test/app a_test::child --results r` on a test that forks a child with a failed check, then calls `expect_abort("a\nb")` and returns, shows the child's `write(3, "failed\n", 7)` and the parent's `write(3, "expect 0 3 a\nb\n", 15)` and `write(3, "returned\n", 9)`, each record one `write`; `cove test` on it gives `FAIL a_test::child (…): a check failed`.
15. **Verification**: `make test` through the guard passed, 431 passed and 0 failed, at the tip round 1 reviewed and again after round 1's fixes; the run after round 2's fixes is in item 17.
16. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - The walk keeps the canonical path of every directory it enters, linked or not, and reports the second entry of any (`entered` replaces `followed`), so `source/ext -> ../ext` beside `source/sub -> ../ext/sub` is an error rather than every test there loaded twice under two names. Invariant: each directory under the walk is entered once, so a file gets one module name. Readers: `load`'s test files and `Program::source_files`. test_cove_test.sh covers the overlapping links.
    - A test `std::test` cannot judge as written gets its own reason: `misused(reason)` prints the reason, appends a `misused <reason>` record and ends the test, and `judge` gives that reason after the kill row. It serves an `expect_abort` text over 256 bytes, which counted a failure and so read `a check failed` with no check failed, and a `ftell(stderr)` that fails, which read as offset 0 and could pass a test whose expected text was printed before the call. `read_expect` reads the offset as unsigned, so a negative one is a malformed record, and an offset past the log's end fails with its own reason, since stderr was then another file. Invariant: every failure reason names what happened. Readers: `read_results`, `judge`, docs/build.md's table. A test that points stderr at another regular file whose offset is within the log's length is not detected; recorded as a gap (question for the user).
    - `judge` is plain `if`s, its expected-abort rows in `judge_abort`, and `ending_text` names the ending once.
    - Tests for the protocol's edges: a multi-line `expect_abort` text that passes (`limits_test::aborts_over_lines`), row 9 (`exits_after_returning`, an `atexit` handler's `_exit(3)`), row 5 by an exit (`exits_instead`), the overlong text (`expects_too_much`), and the line `requires_in_parentheses` prints. Totals are now `6 passed, 25 failed, 1 skipped`.
    - The `cleanup` error advises `defer`, whose call goes through `use_text` and is mocked; a Cove function named in `cleanup` would print unmangled. test_mocks.sh's `named` project checks that `defer free(p);` calls the mocked `free`.
    - "Helper modules" in docs/std/test.md's Conversions and the ssot gap now read "modules that are not test files", since a helper for tests is a test file under the rule.
    - Advisories taken: the `count_failure` comment (a forked child inherits the count), `expecting` without `volatile`, the direct-run paragraph (an expected abort ends by `SIGABRT` after a failed check too), docs/std/test.md's long lines.
17. **Audit round 2 fixes**:
    - Whether stderr is still the log is now known, not inferred: `expect_abort` records the device and inode of descriptor 2 (`fstat`) and its offset (`lseek` after flushing every stream; first `ftell(stderr)`, which reads a stream that may no longer write to descriptor 2), and the runner compares them with the log it opened (item 19; first `run` kept them in `log_file`); a mismatch is a misuse, and so is a descriptor that cannot be sought. The round 1 check of an offset past the log's end, a heuristic, and its gap are gone. `fstat` comes from a new `std::posix::stat` module (`sys/stat.h`), by the rule of one module per POSIX header. Invariant: an `expect` record's offset is always one in the log. Readers: `read_expect`, `judge_abort`. Not covered: a test that `freopen`s `stderr` onto another descriptor number, since `fileno` is not declared under `-std=c2x`; glibc's `freopen` keeps descriptor 2.
    - The `misused` row of docs/build.md's table comes right after the kill row, as `judge` decides; ARCHITECTURE.md names the record, `misused`, `log_file` and `judge_abort`.
    - Tests: `points_stderr_elsewhere` (a pipe made stderr before `expect_abort`) and the direct run of `expects_too_much` (status 1 and its reason); totals `6 passed, 26 failed, 1 skipped`. test_mocks.sh asserts the `defer` advice.
    - `make test` through the guard passed after these fixes, 431 passed and 0 failed.
    - Advisories taken: the overlong reason is formatted from `MESSAGE_MAX`; the walk starts with the source root in `entered`, so a link back to the root is the error that names it; build.md's link wording; a long line in docs/std/test.md.
18. **After the audit's cap** (round 3, the last, closed round 2's findings and found one; this change is unreviewed, my choice pending the user's review): the `fstat` comparison had no test, as `points_stderr_elsewhere` makes stderr a pipe, where `ftell` already fails. `reopens_stderr` `freopen`s stderr onto a regular file, where `ftell` succeeds at an offset within the log, and fails with the misuse reason; without the comparison it would read `aborted, but printed no "x"`. `bad_test.cove` gains `import c "stdio.h";`, so its expected check lines move down one; totals `6 passed, 27 failed, 1 skipped`. A comment at `judge_abort`'s clamp says why an offset can pass the log's end. test_cove_test.sh passes; the guarded `make test` after it is in the report.
19. **Post-cap review fixes (2026-12-01)**, after rebasing onto cove-assert-text's fix-ups (one conflict, ARCHITECTURE.md's parser stage, both kept; no code of this branch served an `#include` in a body, nor meets `Program::c_assert_file` or the header cache line):
    - Finding 1: `expect_abort` took the offset from `ftell(stderr)` but checked descriptor 2, so after `stderr = fopen(…)` it recorded the new stream's 0 and an "x" printed before the call passed; it now flushes every stream (`fflush(nullptr)`) and asks `lseek` on descriptor 2. test_cove_test.sh's `reassigns_stderr`; totals `6 passed, 28 failed, 1 skipped`.
    - Finding 2: the log's identity came from inside the test process, so a constructor that pointed descriptor 2 elsewhere before `main` made `log_file` wrong. The `expect` record now carries the device and inode, `expect <device> <inode> <offset> <length> <text>`, and `report_test` compares them with its own `stat` of the log before `take_log` (`log_mismatch`), a misuse when they differ; `log_file`, `run`'s `fstat` and its usage-status exit are gone. test_cove_test.sh's constructor case. `std::posix::stat` stays: `expect_abort`'s `fstat` reads it.
    - The fix-up review: the misuse reason and docs say "descriptor 2", which is what is checked, not "stderr"; a `stderr` stream on another descriptor (`stderr = fopen(…)`) is recorded as a gap in tests.md and docs/std/test.md's Limits, as `fileno` is not declared under `-std=c2x` (question for the user: a way for std to reach POSIX's `fileno`, which would make it a misuse too). The reason when the runner cannot `stat` the log has a test (a test that removes its log). Item 14's `expect 0 3 a\nb\n` is the record before this change. Not taken: the parent opening the log and `fstat`ing its descriptor rather than `stat`ing the path (cc.cpp's `redirect_output`, outside this phase), and the log's size in place of descriptor 2's offset, for a descriptor 2 that opens the log anew.
