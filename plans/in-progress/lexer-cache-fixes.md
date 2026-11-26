# Lexer and Header Cache Fixes — Implementation Plan

## Overview

A lexer error anywhere after a file's import section aborts `cove` with SIGABRT, right after it prints the diagnostic. The error can be an unterminated string, character literal or comment, a stray `#`, or a character that starts no token. The lexer reports these through `fatal`, which throws `FatalError` ([src/support/diag.cpp:104](src/support/diag.cpp#L104)). `parse_module_declarations` calls `tokenize` on the line before its `try` ([src/parse/parser.cpp:56](src/parse/parser.cpp#L56)), so nothing catches the exception and the C++ runtime calls `std::terminate`. The fix moves that one statement inside the `try`.[^one-call]

The test suite did not notice because a `tests/errors` case passes on any nonzero exit status, and an abort exits with 134 after printing the expected text. `tests/run.sh` therefore also starts failing an error or diagnostics test whose `cove` was killed by a signal. Five new `tests/errors` cases cover each lexer error, one of them in the import section, which the import pre-pass already handles.

The second bug in the brief, the C header cache's bytes changing from run to run, is already fixed on main by commit `246aeeb`. That commit added a test that rewrites the cache five times and compares the bytes. This plan changes nothing there.[^cache-fixed]

Budget, `src/`: no net code lines. One statement moves into the `try`, with a blank line after it, and two doc comment lines change. Tests: 2 conditions, a 3-line constant with its comment and 2 header comment lines in `tests/run.sh`, plus 5 test directories of 2 files each. Documentation: one sentence of `CLAUDE.md` and one bullet of `NOTES.md`.

---

## Architecture Decisions

### Lex inside the `try`, as the other frontend entry points do

`parse_module_declarations` lexes the module as the first statement of its `try` block. Each frontend entry point already catches `FatalError` around all of the work that can throw it. `scan_import_section` builds its `ImportScanner`, whose lexer is the pre-pass's, inside its `try` ([src/modules/imports.cpp:256](src/modules/imports.cpp#L256)), and `parse_module_bodies` wraps its whole loop ([src/parse/parser.cpp:68](src/parse/parser.cpp#L68)). After the move, a lexer error returns `false` like a syntax error does, and the driver stops after pass 1 with exit status 1 ([src/main.cpp:374](src/main.cpp#L374)).

### Error tests fail when `cove` dies from a signal

In `tests/run.sh`, the `tests/errors` loop and the `tests/diagnostics` loop also require the exit status to be below 128. Bash reports a process killed by a signal as status 128 plus the signal's number, so an abort (134) or a segmentation fault (139) no longer counts as a clean failure. Every existing errors and diagnostics test exits with 0 or 1, so none of them starts failing.[^existing-statuses]

### One test per lexer error

Each `fatal` call of the lexer gets its own `tests/errors` case, and so does the import section. The `expect` file holds the whole first diagnostic line, so the test also pins the location. The unterminated character literal shares its branch with the string ([src/lex/lexer.cpp:261](src/lex/lexer.cpp#L261)) and gets no case of its own.

| Test | Where the error is | `expect` |
|---|---|---|
| `lex_unexpected_character` | function body | `main.cove:3:15: error: unexpected character '@'` |
| `lex_unterminated_string` | function body | `main.cove:3:21: error: unterminated string literal` |
| `lex_stray_hash` | function body | `main.cove:3:15: error: stray '#' outside a preprocessor line` |
| `lex_unterminated_comment` | file scope, after a declaration | `main.cove:4:1: error: unterminated comment` |
| `lex_import_section` | import section (already handled) | `main.cove:2:16: error: unexpected character '@'` |

---

## Implementation

`parse_module_declarations` after the change ([src/parse/parser.cpp:55](src/parse/parser.cpp#L55)):

```cpp
bool parse_module_declarations(Module &module, const TypeOracle &oracle) {
    try {
        module.tokens = tokenize(*module.file, module.imports.body_offset);

        Parser parser(module, oracle);
        parser.parse_translation_unit();

        return true;
    } catch (const FatalError &) {
        return false;
    }
}
```

The order matters: `Parser`'s constructor keeps a reference to `module.tokens` ([src/parse/parser.cpp:91](src/parse/parser.cpp#L91)), so the tokens are assigned before the parser is made, as now.

The constant and the two conditions in `tests/run.sh`:

```bash
# Bash reports a process killed by a signal as status 128 plus the signal's number. An error test must not pass when an
# abort or a crash in cove follows the diagnostic it expects.
FIRST_SIGNAL_STATUS=128

    if [ $status -ne 0 ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
        grep -qF -- "$(cat "$dir/expect")" "$TMP/stderr"; then

    if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ] &&
        [ $status -lt $FIRST_SIGNAL_STATUS ]; then
```

---

## Ordered Implementation Steps

The fix comes before the tests. Running the new tests against a compiler without the fix aborts `cove` four times, and on this WSL machine each abort writes a crash dump to a Windows folder that keeps only the last ten.[^fix-first]

1. **Move the call.** In [src/parse/parser.cpp](src/parse/parser.cpp), `parse_module_declarations`: delete line 56 (`module.tokens = tokenize(…);`) and the blank line 57 after it. Insert the same statement as the first line inside `try {`, followed by a blank line, as the snippet in `## Implementation` shows. Check: `sed -n 55,66p src/parse/parser.cpp` shows `try {` directly after the function's opening line and `tokenize` on the line after it.

2. **Doc comments.** In [src/lex/lexer.h](src/lex/lexer.h), in the doc comment of `tokenize` (lines 95–102), add a line after `Lex a whole file.`: `Malformed input is reported and throws FatalError, as Lexer::next does.` In [src/parse/parser.h:44](src/parse/parser.h#L44), the doc comment of `parse_module_declarations`, change `@returns false on a syntax error, already reported.` to `@returns false on a lexical or syntax error, already reported.` Leave the identical line of `parse_module_bodies` (line 52) as it is, since pass 2 does not lex. Check: `grep -n 'lexical or syntax' src/parse/parser.h` prints line 44 only.

3. **Build.** `make` builds `build/debug_checked/cove` with no clang-tidy finding.[^tidy]

4. **Error tests.** Create the five directories below under `tests/errors/`. Each holds `main.cove` with exactly the text shown and `expect` with the one line from the table in `## Architecture Decisions`, with a trailing newline. Test programs carry no license header. The line and column numbers in `expect` depend on each file's first line being the comment shown.

   `tests/errors/lex_unexpected_character/main.cove`:

   ```cove
   // A character that starts no token, inside a function body, is reported as an error, not a crash.
   int main() {
       int x = 1 @ 2;

       return x;
   }
   ```

   `tests/errors/lex_unterminated_string/main.cove`:

   ```cove
   // A string literal that reaches the end of its line, inside a function body, is reported as an error, not a crash.
   int main() {
       const char *s = "abc;

       return s[0];
   }
   ```

   `tests/errors/lex_stray_hash/main.cove`:

   ```cove
   // A '#' that does not start a line, inside a function body, is reported as an error, not a crash.
   int main() {
       int x = 1 # 2;

       return x;
   }
   ```

   `tests/errors/lex_unterminated_comment/main.cove`:

   ```cove
   // A block comment that is never closed, at file scope after a declaration, is reported at its start, not a crash.
   int count = 0;

   /* never closed
   int main() {
       return count;
   }
   ```

   `tests/errors/lex_import_section/main.cove`:

   ```cove
   // A lexer error in the import section is reported by the import pre-pass.
   import std::io @;

   int main() {
       return 0;
   }
   ```

   Check, for each directory `d`: `build/debug_checked/cove emit tests/errors/$d/main.cove -d /tmp/x; echo $?` prints the line of `expect` (with the directory before `main.cove`) and then `1`.

5. **Reject a crash in error tests.** In [tests/run.sh](tests/run.sh):
    - Add `FIRST_SIGNAL_STATUS=128` with its two-line comment from `## Implementation` after the `STRICT_C` array (after line 41), separated by a blank line.
    - Line 92, the `tests/errors` loop: add `[ $status -lt $FIRST_SIGNAL_STATUS ] &&` after `[ $status -ne 0 ] &&`, and break the line after that `&&` as the snippet shows, since it would pass 120 characters.
    - Line 112, the `tests/diagnostics` loop: add `&& [ $status -lt $FIRST_SIGNAL_STATUS ]` after the `should_fail` test, breaking the line after the second `&&` as the snippet shows.
    - Line 9, the header comment for `tests/errors`: change `must fail with the text in `expect` on stderr` to `must fail, not by a signal, with the text in `expect` on stderr`.
    - Line 10, the header comment for `tests/diagnostics`: change `and fail only if one is an error` to `and fail only if one is an error, never by a signal`.

   Check: `grep -c FIRST_SIGNAL_STATUS tests/run.sh` prints `3`.

6. **Documentation.** In [CLAUDE.md:14](CLAUDE.md#L14) (`## Building and testing`), change `each `tests/errors/<name>/main.cove` must fail with the text in `expect`` to `each `tests/errors/<name>/main.cove` must fail, not by a signal, with the text in `expect``, and `and fail only if one of them is an error` to `and fail only if one of them is an error, never by a signal`. In [NOTES.md](NOTES.md), `## Lessons and fixes worth remembering`, add after the bullet **Non-fatal lexer errors** (line 156):

   ```text
   - **A lexer error after the import section aborted cove** (fixed in the lexer-cache-fixes branch). `parse_module_declarations` lexed the file before its `try`, so the `FatalError` of an unterminated literal or comment, a stray `#` or an unexpected character reached `std::terminate` after the diagnostic was printed. No test noticed, because an error test passed on any nonzero status; `tests/run.sh` now fails an errors or diagnostics test whose cove was killed by a signal.
   ```

7. **Full suite.** `make test` passes, the five new `errors/lex_*` cases and `project/test_c_header_cache` included.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser.h` |
| Modify | `src/lex/lexer.h` |
| Modify | `tests/run.sh` |
| Create | `tests/errors/lex_unexpected_character/main.cove` |
| Create | `tests/errors/lex_unexpected_character/expect` |
| Create | `tests/errors/lex_unterminated_string/main.cove` |
| Create | `tests/errors/lex_unterminated_string/expect` |
| Create | `tests/errors/lex_stray_hash/main.cove` |
| Create | `tests/errors/lex_stray_hash/expect` |
| Create | `tests/errors/lex_unterminated_comment/main.cove` |
| Create | `tests/errors/lex_unterminated_comment/expect` |
| Create | `tests/errors/lex_import_section/main.cove` |
| Create | `tests/errors/lex_import_section/expect` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

| Input | Before | After | Test |
|---|---|---|---|
| `@` in a function body | diagnostic, then `terminate called after throwing an instance of 'cove::FatalError'`, status 134 | the diagnostic only, status 1 | `errors/lex_unexpected_character` |
| `"abc;` with no closing quote, in a body | the same abort | `main.cove:3:21: error: unterminated string literal`, status 1 | `errors/lex_unterminated_string` |
| `#` in the middle of a line, in a body | the same abort | `stray '#' outside a preprocessor line`, status 1 | `errors/lex_stray_hash` |
| `/*` never closed, at file scope | the same abort | `unterminated comment` at the `/*`, status 1 | `errors/lex_unterminated_comment` |
| `@` inside an import line | diagnostic, status 1 | unchanged | `errors/lex_import_section` |
| A lexer error in an imported module, not the entry file | the same abort | the diagnostic, status 1; the other modules' declarations are still parsed and their syntax errors reported | manual |
| `cove test` or `cove build` on a project with a lexer error | the same abort | the diagnostic, status 1 | manual (same function, through `generate_c`) |
| An errors or diagnostics test whose `cove` is killed by a signal | passes when the expected text was printed first | fails | none: checked by reading the condition (see `## Potential Challenges`) |
| Two runs that read the same headers | identical cache files (since `246aeeb`) | unchanged | `project/test_c_header_cache` |

---

## Verification

- `make` passes the clang-tidy gate.
- `make test` passes, with the five new `errors/lex_*` cases.
- `grep -n 'tokenize' src/parse/parser.cpp` prints one line, inside the `try` of `parse_module_declarations`.
- Manual, once, after step 1: `build/debug_checked/cove emit tests/errors/lex_unexpected_character/main.cove -d /tmp/x; echo $?` prints the diagnostic and `1`, with no `terminate called` line.
- Manual, an imported module: a directory with `main.cove` (`import util;` and an empty `main`) and `util.cove` holding `int f() { return "x; }` reports `util.cove:1:18: error: unterminated string literal` and exits with 1.

---

## Potential Challenges

- **Running the new tests on an unfixed compiler crashes it.** Build with the fix (step 3) before step 4 creates the tests, and do not check the new `run.sh` condition by running it against an unfixed `cove`.
- **The `FIRST_SIGNAL_STATUS` check cannot be shown failing without a crash.** Its correctness rests on bash's documented status for a signal (128 plus the signal's number); review the two conditions by reading them.
- **`CLAUDE.md` and `NOTES.md` are also edited on `feature/vector-types`.** That branch changes `CLAUDE.md` from line 19 and in the known-gaps paragraph, and the `NOTES.md` status paragraph at lines 4–7; this plan edits `CLAUDE.md` line 14 and adds a `NOTES.md` bullet after line 156, so the merges touch different lines.[^overlap]

---

## Critical Files

- [src/parse/parser.cpp:55](src/parse/parser.cpp#L55): `parse_module_declarations`, the fix; `parse_module_bodies` at line 68, the shape it copies.
- [src/modules/imports.cpp:256](src/modules/imports.cpp#L256): `scan_import_section`, the precedent of lexing inside the `try`.
- [src/lex/lexer.cpp](src/lex/lexer.cpp): the four `fatal` calls (lines 81, 173, 261, 307) and `tokenize` (line 317).
- [src/support/diag.h:14](src/support/diag.h#L14): `FatalError` and `fatal`.
- [src/main.cpp:366](src/main.cpp#L366): `generate_c`, which runs pass 1 for every module and stops when one fails.
- [tests/run.sh:87](tests/run.sh#L87): the `tests/errors` loop; line 100, the `tests/diagnostics` loop.
- [tests/project/test_c_header_cache.sh:92](tests/project/test_c_header_cache.sh#L92): the existing check that the cache's bytes are the same on every run.

---

## Non-Goals

- **The header cache.** Commit `246aeeb` fixed the order of its struct members, and its test already compares the bytes of five rewrites. No other order in the file depends on memory addresses.[^cache-fixed]
- **More than one lexer error per file.** The lexer stops at the first error, as the parser stops at its first syntax error; recovering would need a lexer that resumes after a bad token.
- **The line-mapping bugs and debug info** that the same research found. Separate plans cover them.
- **The test count in `NOTES.md`'s status paragraph** (342 cases), which earlier plans have not kept current either and which `feature/vector-types` edits.

---

## Notes

[^one-call]: `tokenize` has one caller, [src/parse/parser.cpp:56](src/parse/parser.cpp#L56), and every build goes through it: `cove build`, `run`, `emit` and `test` all call `generate_c` ([src/main.cpp:366](src/main.cpp#L366)), which runs pass 1 for every module. Pass 1 lexes everything after the import section in one call, so file-scope code and function bodies fail alike; pass 2 parses bodies from those tokens and never lexes. The brief placed the call in the pass-2 body parse, but it is in pass 1. The import pre-pass has its own `Lexer` inside `scan_import_section`'s `try`, and it also lexes the first token after the imports, to see that it is not `import`, so an error there is reported cleanly too. The only other `fatal` calls are in the import scanner and the parser, all inside a `try`; no file in `src/sema` or `src/backend` calls `fatal`. Checked once each on the main tree's release build at `8cd0038`, under `gdb -batch` so that no crash dump was written: a stray `@` and an unterminated string in a body and an unterminated comment at file scope each print the diagnostic and then abort with SIGABRT; `@` in an import line or on the first line after the imports exits with status 1.

[^cache-fixed]: The research ran on `030b979`. Commit `246aeeb` ("Write the C header cache in the same order on every run", 2026-11-25) replaced the loop over `_tag_ids`, a map keyed by `TagInfo` addresses, with a vector of the tags in the order they were numbered ([src/sema/c_headers.cpp:980](src/sema/c_headers.cpp#L980)), and added a five-run byte comparison to `tests/project/test_c_header_cache.sh`. Checked at `8cd0038` with the release build: 15 runs of `cove emit` on a file importing `std::libc`, `std::io` and `std::string`, each after deleting the cache, wrote byte-identical files, and `test_c_header_cache.sh` passed 10 of 10 runs. The other containers whose order reaches the file are keyed by strings: `_tags` (by USR), the three maps of each `CDeclarations` and `Program::c_macros`. libstdc++'s string hash has a fixed seed and these are filled in libclang's visit order, which is the same on every run, so their order is too; and the cache key includes a digest of the `cove` executable, so a build with another standard library never reads the file. The one remaining loop over an address-keyed map, `_lines_of` in `HeaderReader::parse` ([src/sema/c_headers.cpp:733](src/sema/c_headers.cpp#L733)), only fills `_files`, a `std::map` ordered by path.

[^existing-statuses]: Checked by running all 154 `tests/errors` and 55 `tests/diagnostics` cases under `gdb -batch` with the release build at `8cd0038`: 198 exited with status 1 and 11 with status 0, none by a signal. The debug build `make test` uses has ASan and UBSan; ASan exits with status 1 when it finds an error, which stays below 128, so the check does not change how a sanitizer report counts.

[^fix-first]: The usual order is a failing regression test first. Here the failing test would be an abort: four of the five new tests crash an unfixed `cove`, and every run of `make test` before the fix would write four crash dumps on this machine.

[^tidy]: The brief reports that a combined prototype of several research patches failed the clang-tidy gate with `missing-field-initializers`. This change moves one statement and adds no initializer, so that check has nothing new to flag here.

[^overlap]: `git diff --stat main...feature/vector-types` lists 41 files. The ones this plan also touches are `CLAUDE.md` (hunks starting at lines 19 and 64) and `NOTES.md` (the hunk at lines 4–7). The branch does not touch `src/parse/`, `src/lex/`, `tests/run.sh` or `tests/errors/lex_*`. The branch also edits `src/sema/c_headers.cpp`'s cache format (a `lanes` field per type line), which this plan does not touch.
