# Watching the Files of the Header Note's Recheck — Implementation Plan

## Overview

Since `plans/implemented/header-note-recheck.md`, the note that names a C library function's header is given only after `CReader::name_question(module, name, header)` asks libclang again, with `#include "<header>"` after the module's C file. `HeaderReader::ask` keeps that answer for the run only (its `keep` flag is false). This plan closes three leftovers of that work, which the user asked to look at ("See what can be done about the small things listed above"):

1. **`--watch` misses the recheck's files.** `--watch` watches the files the last run read ([src/main.cpp:1228](src/main.cpp#L1228), `write_watch_list`), but no list holds the files the recheck's parse read. A header outside `source/` that only the recheck read, such as a `ctype.h` in an `-I` directory, starts no run when edited, so the note stays as the last run gave it. After this plan, `HeaderReader::ask` adds the files that an answer kept for the run only reads to `Program::preprocessed_files`, which `write_watch_list` already writes.
2. **`read_answer`'s error lines.** `read_answer` ([src/sema/c_headers.cpp:4193](src/sema/c_headers.cpp#L4193)) takes a fatal error in any file as the question's problem. For a fatal error inside an included header, it also inserts that header's line number into `error_lines`, a set meant to hold only the question's own lines. After this plan only the question's lines go in.
3. **The feature-macro case gets its test.** A C file reaches a header while a feature macro hides the function there: the error comes with no note. The earlier plan found no function to test this with. One exists once a project undefines Cove's `-D_DEFAULT_SOURCE`: `vfork` in glibc's `unistd.h`. `tests/diagnostics/library_function_headers` gets a `flags` file, a `wrap.h` and a `vfork` call. Item 3 changes no source.

It touches `src/sema/c_headers.cpp`, `src/sema/c_headers.h`, `src/program.h`, `src/main.cpp` (a doc comment) and `src/backend/c_probe.h` (a doc comment). It extends `tests/project/test_watch.sh` and `tests/diagnostics/library_function_headers/`, and updates the build guide, `ARCHITECTURE.md` and the ssot.

**Budget (hard): at most 13 added and a net of at most +12 lines of code in `src/`; at most 34 added and a net of at most +24 lines in all, comments and blank lines included, a changed line counting as one added and one removed (the Verification measures).** About 11 added and 1 removed code lines are planned, a net of +10, and about 29 added and 9 removed lines in all.[^budget] If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Architecture Decisions

### An answer kept for the run only lists its files in `Program::preprocessed_files`

In `HeaderReader::ask` ([src/sema/c_headers.cpp:4298](src/sema/c_headers.cpp#L4298)), after `read_answer`, a parsed question asked with `keep` false adds each file it included to `_program.preprocessed_files`. `write_watch_list` already writes that set ([src/main.cpp:1230](src/main.cpp#L1230)), so the driver needs no change. The rule is tied to `keep`, not to `name_question`: an answer is kept for the run only because it reads files the C file need not read, and those same files are the ones no other list holds.[^why-keep]

The precedent is `decide_conditionals`. Its parses read files no `Context` lists, and it adds them to `program.preprocessed_files` for `--watch` ([src/backend/c_probe.cpp:249](src/backend/c_probe.cpp#L249), filled by `HeaderReader::kept_lines`, [src/sema/c_headers.cpp:4399](src/sema/c_headers.cpp#L4399)). The field keeps its name; its doc comment widens to say it holds every file a parse included that no `Context::files` lists.[^name]

### The question's `#include` directives name the files

The files come from the question unit's `#include` directive cursors (`CXCursor_InclusionDirective`), each by `clang_getIncludedFile`, skipping the null that a file not found gives. `clang_getInclusions`, which `kept_lines` uses, does not work here: when the question unit has a precompiled preamble, it lists only the preamble's files and leaves out every file included after it, which is where the recheck's `#include` stands.[^inclusions] Reading directives this way already happens in `HeaderReader::note_unit` ([src/sema/c_headers.cpp:1944](src/sema/c_headers.cpp#L1944)) and `visit_include_directive` ([src/sema/c_headers.cpp:1328](src/sema/c_headers.cpp#L1328)). The question unit is parsed with `CXTranslationUnit_DetailedPreprocessingRecord`, so the directives are there, those inside the included headers too.

| Recheck | Files added to the watch list |
|---|---|
| `#include "ctype.h"` finds `inc/ctype.h`, which includes nothing | `inc/ctype.h` |
| `#include "stdio.h"` finds the test's own `stdio.h`, which includes the missing `missing.h` | `stdio.h` (by the path libclang gives it), not `missing.h` |
| `#include "string.h"`, which the C file already includes | nothing new: the include guard skips it, and its files are already in `Context::files` |
| the parse fails (`unit` is null) | nothing |

### Only the recheck's part of watch.md's first known gap closes

After this plan, an edit of any file the recheck read starts a run. A header the recheck looked for and did not find, or a new header in an `-I` directory that would be found first, is still not seen. That is the general gap ("a header that no run read, outside `source/`… would need the compiler's include search list on every run"), which this plan leaves as it was before `header-note-recheck`. The gap line goes back to its old wording.

### `error_lines` takes only the question's lines

In `read_answer`, `error_lines.insert(line)` runs only when the diagnostic is in `cove-question` (`question`). A fatal error in a header still sets `problem` and `note` as now. Today nothing can observe the change, as no question both includes a file and has a value probe. The change makes the set's comment, "of the question", hold by construction.

### The feature-macro case is tested with `vfork` and `-U_DEFAULT_SOURCE`

clang 20 counts `vfork` as a library builtin of `unistd.h` in every language mode. glibc's `unistd.h` declares it only under `__USE_MISC`, which Cove's `-D_DEFAULT_SOURCE` turns on, or under an old X/Open mode. A project's `cflags` come after Cove's flags, so `-U_DEFAULT_SOURCE` hides `vfork`.[^feature-macro] The test's `main.cove` imports a `wrap.h` that includes `<unistd.h>`. It calls `vfork()` and gets the error with no note: the recheck's `#include "unistd.h"` is skipped by the include guard, and `vfork` stays hidden. Under the spelling comparison that the recheck replaced, the note would have been given, as no header line is named `unistd.h`. The test therefore pins the recheck.

---

## Internal Structure

In `HeaderReader::ask` ([src/sema/c_headers.cpp:4344](src/sema/c_headers.cpp#L4344)), between the `if (!encoded_lines.empty()) { … }` block and `_question_tags.clear();`, with a blank line before and after:

```cpp
    // An answer kept for the run only reads files no C file's parse lists, which --watch watches all the same
    // (write_watch_list): those its `#include` directives name, as clang_getInclusions leaves out every file included
    // after a precompiled preamble.
    if (unit != nullptr && !keep) {
        for (CXCursor directive : children_of(clang_getTranslationUnitCursor(unit), CXCursor_InclusionDirective)) {
            CXFile included = clang_getIncludedFile(directive);  // null for a file not found

            if (included != nullptr) {
                _program.preprocessed_files.insert(take(clang_getFileName(included)));
            }
        }
    }
```

In `read_answer` ([src/sema/c_headers.cpp:4223](src/sema/c_headers.cpp#L4223)), the line `error_lines.insert(line);` becomes, with a blank line before it:

```cpp
            if (question) {
                error_lines.insert(line);
            }
```

---

## Ordered Implementation Steps

1. **Test first, `tests/project/test_watch.sh`.** After `waits 18` ([tests/project/test_watch.sh:126](tests/project/test_watch.sh#L126)) and before the line `[ "$(grep -c $'\x1b' log)" -eq 0 ]`, insert:

    ```sh
    # A header that only the header note's recheck reads, in that -I directory: `isalpha`, called without its header,
    # finds this ctype.h first, which declares nothing, so its error has no note. Creating the header starts no run, as no
    # run read it yet; declaring `isalpha` there starts one, whose error has the note.
    echo "// Named like the C library's header, this header declares nothing." >inc/ctype.h
    sed -i 's/return 0;/return isalpha(argc);/' source/main.cove
    waits 19
    [ "$(grep -c 'waiting for changes (exit status 1)' log)" -eq 4 ]
    if grep -q "knows 'isalpha'" log; then echo "a note while ctype.h declares nothing" >&2; exit 1; fi
    echo 'int isalpha(int);' >>inc/ctype.h
    waits 20
    grep -q "note: the C compiler knows 'isalpha' as a function of the C library that \"ctype.h\" declares" log
    ```

    In the `prints "changed: …" grep '^changed: ' log` check below it, add two lines after the last `changed: source/main.cove`, so that the list ends:

    ```text
    changed: $PWD/path/later2.cove
    changed: source/main.cove
    changed: source/main.cove
    changed: inc/ctype.h" grep '^changed: ' log
    ```

    Check: `make test ONLY='project/test_watch'`, through the guarded wrapper, with the compiler not yet changed, fails with `no run 20 within 60 s`.
2. **Test, `tests/diagnostics/library_function_headers/`**: create `flags` and `wrap.h`, and replace `main.cove` and `expected.txt`, exactly as in Expected Behaviour; `ctype.h`, `stdlib.h` and `stdio.h` stay. Check: `make test ONLY='diagnostics/library_function_headers'` passes with the compiler not yet changed, as item 3 needs no source change.
3. **`src/sema/c_headers.cpp`**:
    - `HeaderReader::ask`: add the block of Internal Structure between the `if (!encoded_lines.empty())` block and `_question_tags.clear();` ([src/sema/c_headers.cpp:4349](src/sema/c_headers.cpp#L4349)).
    - `read_answer`: replace `error_lines.insert(line);` ([src/sema/c_headers.cpp:4223](src/sema/c_headers.cpp#L4223)) as in Internal Structure.

    Check: `grep -n 'clang_getIncludedFile' src/sema/c_headers.cpp` gives two matches, line 1328 and the new one; `grep -n -B1 'error_lines.insert' src/sema/c_headers.cpp` shows `if (question) {` before the only insert.
4. **`src/sema/c_headers.h`**: in `name_question`'s doc comment ([src/sema/c_headers.h:420](src/sema/c_headers.h#L420)), the `@param header` text ends "so it is kept for the run only, and the files it includes join `Program::preprocessed_files`, which --watch watches." in place of "so it is kept for the run only."; rewrap within 120 columns.
5. **`src/program.h`**: `preprocessed_files`' doc comment ([src/program.h:303](src/program.h#L303)) becomes `/** Every file a parse included that no Context::files lists, system headers among them, which --watch watches: those of decide_conditionals' parses and of each question HeaderReader::ask keeps for the run only; filled by them. */`, wrapped as a block comment within 120 columns.
6. **`src/backend/c_probe.h`**: in `decide_conditionals`' doc comment ([src/backend/c_probe.h:34](src/backend/c_probe.h#L34)), replace "Sets `program.preprocessed_files` to the files the parses included, also when one fails." with "Adds the files the parses included to `program.preprocessed_files`, also when one fails."; rewrap.
7. **`src/main.cpp`**: in `write_watch_list`'s doc comment ([src/main.cpp:1222](src/main.cpp#L1222)), replace "each file a C header parse or the `#if` decision's `-E` run read" with "each file a C header parse, the `#if` decision's `-E` run or a question kept for the run only read"; rewrap.

    Check: `make` builds; `make lint` passes for the changed files; `make test ONLY='project/test_watch'` now passes.
8. **Documents**, per Documentation Impact.
9. Run `make test` through the guarded wrapper this machine requires, and check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/program.h` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/main.cpp` |
| Modify | `tests/project/test_watch.sh` |
| Create | `tests/diagnostics/library_function_headers/flags` |
| Create | `tests/diagnostics/library_function_headers/wrap.h` |
| Modify | `tests/diagnostics/library_function_headers/main.cove` |
| Modify | `tests/diagnostics/library_function_headers/expected.txt` |
| Modify | `docs/build/commands.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/watch.md` |
| Modify | `.agents/ssot/checked-names.md` |

---

## Expected Behaviour

**The watch test** (unit-testable, `tests/project/test_watch.sh`, step 1). The project has `-Iinc` in `cove.project` from the earlier steps, and no C file includes `ctype.h`.

| Step | Run? | `changed:` line | Error on `isalpha` | Note |
|---|---|---|---|---|
| create `inc/ctype.h`, which declares nothing, and call `isalpha(argc)` in `main` | yes, by `main.cove` | `changed: source/main.cove` | yes, exit status 1 | none: the recheck finds `inc/ctype.h` first |
| append `int isalpha(int);` to `inc/ctype.h` | yes (before this plan: none) | `changed: inc/ctype.h` | yes | given, naming `"ctype.h"` |

**The diagnostics test** (unit-testable, step 2). `flags`:

```text
--cflag -U_DEFAULT_SOURCE
```

`wrap.h`:

```c
// Reaches the C library's unistd.h, which declares vfork only under a feature macro, as _DEFAULT_SOURCE, which this
// test's flags undefine.
#include <unistd.h>
```

`main.cove`:

```cove
// A C library function without its header is not declared, with a note naming the header to import, which clang
// records for it, when importing that header would declare the name: not where the name is used as a type, nor where
// the header the line would find declares nothing, as a header line's `ctype.h` or this test's own `stdlib.h`, nor
// where it does not compile, as this test's own `stdio.h`, nor where the C file already reaches the header and a
// feature macro hides the name there, as `vfork` in `unistd.h`, which `wrap.h` includes, without the `_DEFAULT_SOURCE`
// this test's flags undefine (spec 2.4).
import c "ctype.h";
import c "wrap.h";

memcpy held;

int main() {
    char copy[4];

    memcpy(copy, "abc", 4);
    printf("%s", copy);

    return isalpha(copy[0]) + abs(-1) + (int)vfork();
}
```

`expected.txt`:

```text
main.cove:10:1: error: 'memcpy' is not a declared type (spec 2.4)
main.cove:15:5: error: 'memcpy' is not declared (spec 2.4)
main.cove:15:5: note: the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";' (spec 2.4)
main.cove:16:5: error: 'printf' is not declared (spec 2.4)
main.cove:18:12: error: 'isalpha' is not declared (spec 2.4)
main.cove:18:31: error: 'abs' is not declared (spec 2.4)
main.cove:18:46: error: 'vfork' is not declared (spec 2.4)
```

These seven lines are what the release build of `main` prints today for these files with that flag.[^feature-macro]

| Case | Result | Tested by |
|---|---|---|
| Edit of a header outside `source/` that only the recheck read | a run starts and gives the note anew | `test_watch.sh` |
| New header in an `-I` directory that no run read | no run; seen once a run reads it (the remaining gap) | `test_watch.sh`, its `changed:` list |
| A header the recheck looked for and did not find, as `missing.h` | not listed (the remaining gap) | not tested: the general gap |
| A recheck of a header the C file already reaches | no new file listed | by construction (include guard) |
| A recheck whose parse fails | no file listed; the note is not given | by construction |
| Every kept question | the watch list unchanged | `test_watch.sh`'s earlier steps |
| A fatal error in a header a question includes | `problem` and `note` as before; `error_lines` gets no line of the header | by construction: no question both includes a file and has a value probe |
| `vfork` reached through `wrap.h` while `-U_DEFAULT_SOURCE` hides it | the error alone | `library_function_headers` |
| The other cases of `library_function_headers` with that flag | unchanged | `library_function_headers` |

---

## Verification

- Test first: step 1's check fails with the compiler unchanged (`no run 20 within 60 s`), and passes after step 7. Step 2's test passes before and after.
- The `vfork` line tests something: in a scratch directory, `build/release/cove emit main.cove` on a `main.cove` holding only `int main() { return (int)vfork(); }`, with no flags, prints the error and `note: the C compiler knows 'vfork' as a function of the C library that "unistd.h" declares: …`. So clang records `unistd.h` for `vfork`, and the test's missing note comes from the recheck.
- `make` and `make lint` pass.
- `make test`, through the guarded wrapper, passes: `project/test_watch`, `diagnostics/library_function_headers`, `project/test_c_probe`, and every other test unchanged.
- `grep -n 'clang_getIncludedFile' src/sema/c_headers.cpp` gives two lines; `grep -n -B1 'error_lines.insert' src/sema/c_headers.cpp` shows `if (question) {` before the only insert.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 13;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 12;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 34, and `git diff --shortstat <base> -- src/` shows at most 24 more insertions than deletions.

---

## Documentation Impact

No declaration of `lib/` changes, so `make api-docs` is not needed. No spec change: spec 2.4 already says the note is not given where a feature macro hides the function.

- `docs/build/commands.md`, Watching ([docs/build/commands.md:107](docs/build/commands.md#L107)): replace "each file a C header's parse read," with "each file a C header's parse read, those of the parse that checks a C library function's header note ([Checking](#checking)) among them,". The Limits paragraph (line 115) stays as it is: it already names only the general gap.
- `ARCHITECTURE.md`, item 6: after the sentence that starts "An answer with another tag, and one `CReader::name_question` asks after a header (`HeaderReader::ask`'s `keep`)," and ends "and prunes the directory.", add: "`HeaderReader::ask` adds the files such an answer's parse included, by its `#include` directives, as `clang_getInclusions` leaves out every file included after a precompiled preamble, to `Program::preprocessed_files`, which `--watch` watches (`write_watch_list`)." In the same item, after "or a fatal error in any file, after which clang reads no more, as `MacroAnswer::problem` (`read_answer`)", add ", with only the question's own lines among the error lines that void its value probes". Item 7 stays: it already lists `Program::preprocessed_files` among what `write_watch_list` writes.
- `.agents/ssot/watch.md`:
    - `## Plan choices`, after the paragraph "From the repo-fixes plan (2026-12-05), …", add: "From the recheck-watch-files plan (2026-12-22): the files that a question kept for the run only read, as the header note's recheck (`CReader::name_question` with a header), join `Program::preprocessed_files`, named by the question's `#include` directives, as `clang_getInclusions` leaves out every file included after a precompiled preamble; so an edit of a header only that recheck read, as one in an `-I` directory outside `source/`, starts a run."
    - `## Known gaps`, first bullet ([.agents/ssot/watch.md:24](.agents/ssot/watch.md#L24)): replace "A header that no run read, or that only the header note's recheck read (`CReader::name_question`), outside `source/`," with "A header that no run read, outside `source/`,".
- `.agents/ssot/checked-names.md`, `## Plan choices`, the bullet "The header to import (…)" ([.agents/ssot/checked-names.md:37](.agents/ssot/checked-names.md#L37)): replace "that answer is kept for the run only, as it reads files the C file need not read, and a fatal error in any file is a question's problem, as clang reads no more after it." with "that answer is kept for the run only, as it reads files the C file need not read, and `--watch` watches the files it includes (`plans/implemented/recheck-watch-files.md`); a fatal error in any file is a question's problem, as clang reads no more after it, while only the question's own lines void its value probes. `tests/diagnostics/library_function_headers` tests the case of a feature macro hiding the function with `vfork` and `-U_DEFAULT_SOURCE`."
- Unchanged: `README.md`, `docs/tour.md`, `docs/from-c.md`, `docs/spec/`, `docs/rationale/checked-names-and-calls.md`, `docs/conventions.md`, `docs/std/`, `docs/api/`, `docs/editors/`, and `.agents/ssot/README.md`'s Watch mode and Checked names lines.

---

## Potential Challenges

- **The test's own headers and `<unistd.h>`.** The diagnostics test's directory is an `-I` directory, so a system header that included `<stdio.h>`, `<stdlib.h>` or `<ctype.h>` would find the test's own. glibc's `unistd.h` includes none of them today; if a later glibc does, the test fails at once, so the change is seen.
- **A non-glibc C library.** The `vfork` line relies on glibc's guard. The tests run on glibc (the Docker image and the developer's machine); a C library that declares `vfork` without the feature macro would give the warning that `wrap.h` does not make it visible, and the test would fail visibly, not pass silently.
- **`inc/ctype.h` in the later steps of `test_watch.sh`.** It stays in `inc/`, which `-Iinc` searches before the system's directories for `<ctype.h>`. The later `cove run --watch` program includes `stdio.h`, `stdlib.h` and `unistd.h`, none of which includes `ctype.h`, and the file declares `isalpha` correctly by then in any case.
- **`HeaderReader::ask`'s length.** The block adds eight code lines to a long function; it stays inline, as it reads the parse's `unit` before `ask` returns, like the cache lines beside it.

---

## Critical Files

- [src/sema/c_headers.cpp:4298](src/sema/c_headers.cpp#L4298) `HeaderReader::ask`: where the block goes; `keep` and the in-run answers.
- [src/sema/c_headers.cpp:4193](src/sema/c_headers.cpp#L4193) `read_answer`: `error_lines` and the fatal-error rule.
- [src/sema/c_headers.cpp:1936](src/sema/c_headers.cpp#L1936) `HeaderReader::note_unit` and [:1324](src/sema/c_headers.cpp#L1324) `visit_include_directive`: the precedent for reading `#include` directive cursors.
- [src/sema/c_headers.cpp:4358](src/sema/c_headers.cpp#L4358) `HeaderReader::kept_lines` and [src/backend/c_probe.cpp:249](src/backend/c_probe.cpp#L249) `decide_conditionals`: the precedent for adding a parse's files to `program.preprocessed_files`.
- [src/main.cpp:1228](src/main.cpp#L1228) `write_watch_list`: what the watch list holds.
- `tests/project/test_watch.sh`: its `waits` and `changed:` checks.
- `plans/implemented/header-note-recheck.md`, with its Implementation Notes: the recheck this plan completes.
- `tests/CLAUDE.md`: what a `tests/diagnostics` test (its `flags` file) and a `tests/project` script require.

---

## Non-Goals

- **Seeing a header created where the recheck would find it first, or where it looked and found nothing.** That needs the compiler's include search list on every run, the general gap watch.md keeps.
- **Keeping the recheck's answer in `cove-c-macros.cache`.** Unchanged from `header-note-recheck`: the cache's key does not cover the files the recheck reads.
- **Replacing `clang_getInclusions` in `kept_lines` or `assert_file`.** Their parses have no preamble, so the call lists every file.

---

## Notes

[^why-keep]: `keep` is false exactly for an answer whose parse reads files outside the C file's (`CReader::name_question` with a header is the only such question today). A kept answer's parse reads only the C file's files and the question's in-memory text, and `Context::files` already lists those for the watch list. Tying the rule to `keep` means a later question that reads other files is watched without a second rule.

[^name]: Renaming `preprocessed_files` to something like `parsed_files` was considered and rejected: every file in it was included by a parse's preprocessor, so the name still holds, and a rename would touch three source files and two `ARCHITECTURE.md` items for no change in behaviour.

[^inclusions]: Checked on 2026-12-22 with clang 20's libclang, by a small C program that mirrors `question_unit`: an in-memory file of `#include <stdio.h>`, a typedef, `#line 1 "cove-question"`, `#include "ctype.h"` (found in an `-Iown` directory) and a `__typeof__` use, parsed with `CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_CreatePreambleOnFirstParse | CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_LimitSkipFunctionBodiesToPreamble | CXTranslationUnit_DetailedPreprocessingRecord`, with an index made with `ExcludeDeclarationsFromPCH` and `StorePreamblesInMemory`. `clang_getInclusions` listed `stdc-predef.h`, `stdio.h` and its headers, but not `own/ctype.h`, both after the first parse and after a reparse. Without the preamble flags it listed `own/ctype.h`. Visiting the unit's `CXCursor_InclusionDirective` children, with the preamble, gave `q.c -> own/ctype.h` and, when `own/ctype.h` included `<string.h>`, `own/ctype.h -> /usr/include/string.h` and the headers that includes, after both parses.

[^feature-macro]: The earlier plan's search held Cove's `-D_DEFAULT_SOURCE` fixed. Under Cove's own flags no function qualifies: of clang 20's 409 `LIBBUILTIN` entries (`/usr/lib/llvm-20/include/clang/Basic/Builtins.inc`), the C ones of `ALL_LANGUAGES` are ISO C's, which `-std=c2x` keeps visible, plus `vfork` and `_setjmp` (glibc's `__USE_MISC`, which `_DEFAULT_SOURCE` turns on), `__sigsetjmp` (always declared), and `getcontext`, `savectx`, `__cospi`-style names and `_Block_object_*`, which glibc's headers recorded for them do not declare at all; the `ALL_GNU_LANGUAGES` ones (`strdup`, `mempcpy`, `alloca`, …) are not builtins under `-std=c2x`. But a project's flags come after Cove's (`make_cc_command`, [src/main.cpp:569](src/main.cpp#L569)), so `-U_DEFAULT_SOURCE` undefines it; with `-std=c2x` defining `__STRICT_ANSI__`, glibc's `features.h` then turns on no `__USE_MISC`, and `unistd.h` (`#if (defined __USE_XOPEN_EXTENDED && !defined __USE_XOPEN2K8) || defined __USE_MISC`) hides `vfork`. Checked on 2026-12-22 with the release build of `main`: the Expected Behaviour files with `--cflag -U_DEFAULT_SOURCE` print exactly the seven lines of `expected.txt`; without the flag the last line is instead the warning that `vfork` is not visible, as `wrap.h` includes `unistd.h` but does not make it visible; `int main() { return (int)vfork(); }` alone gives the note naming `"unistd.h"` without the flag and none with it.

[^budget]: Code lines, by the Verification's formula, which counts a line with a trailing comment as code. Added: `ask`'s block 8 (the `if`, the `for`, the `CXFile` line, the inner `if`, the insert, three closing braces); `read_answer` 3 (the `if`, the insert, the closing brace). About 11. Removed: `read_answer`'s old insert, 1. Net +10. All lines: `ask`'s block 13 (3 comment lines, 8 code, 2 blank); `read_answer` 4 (3 code, 1 blank); `preprocessed_files`' doc comment about 3 for 1; `write_watch_list`'s doc comment about 4 for 3; `decide_conditionals`' 1 for 1; `name_question`'s `@param` about 4 for 3. About 29 added and 9 removed, a net of +20.

## Implementation Notes

- The follow-up round (2026-12-23) extended step 1's test by one run, 21: `inc/ctype.h` now includes `inc/ctype_body.h`, and defining `HIDE_ISALPHA` there, which hides `isalpha` in `ctype.h`, starts a run whose error has no note again. It tests that a header the recheck's header includes is watched too, not only the header the note names, and adds `changed: inc/ctype_body.h` to the test's list. The code did not change.
- Size by the Verification formulas against the branch's start point: 11 code lines added and 1 removed, net 10, within 13 and 12; 22 lines in all, and `--shortstat` shows 25 insertions and 5 deletions, net 20, within 34 and 24.
