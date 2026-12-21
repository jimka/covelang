---
depends-on: [library-function-header-note]
---

# Rechecking the Header Note of an Undeclared C Library Function — Implementation Plan

## Overview

Since `plans/implemented/library-function-header-note.md`, a C library function used as a value with no declaration gets an error and a note that names its header: `the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";' (spec 2.4)`. `report_unknown` ([src/sema/names.cpp:145](src/sema/names.cpp#L145)) leaves the note out when a header line of the module's C file has the same spelling as the header. That comparison is wrong in two directions. A `stdlib.h` of the project's own, found before the system's, gets the note for `abs`, although `import c "stdlib.h";` would find the local file and change nothing.[^checked] A C file that already reaches `string.h` through another header, while a feature macro hides `memcpy` there, also gets a note whose line changes nothing.

The user decided on 2026-12-21: "Sure, let's do the recheck, if it's only done when there's already an error." After this plan, `report_unknown` asks libclang the C-name question once more, with `#include "<header>"` after the module's C file. It gives the note only when the name is then known. The note then appears exactly when the line it gives makes the name known. The spelling comparison and its known gap go away.

The C-name question moves from `src/backend/c_probe.cpp` into `CReader` as `CReader::name_question`, so both the probe and the report can ask it. `HeaderReader::ask` gets a `keep` flag, so the recheck's answer is kept for the run only, never in `cove-c-macros.cache`. `read_answer` takes a fatal error in any file as the problem, since clang reads nothing after one. It touches `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/backend/c_probe.cpp`, `src/sema/names.cpp` and `src/sema/names.h`, extends one `tests/diagnostics` test, and updates the spec, the rationale, the build guide, `ARCHITECTURE.md` and the ssot.

**Budget (hard): at most 24 added and a net of at most +6 lines of code in `src/`; at most 44 added and a net of at most +14 lines in all, comments and blank lines included, a changed line counting as one added and one removed (the Verification measures).** About 21 added and 16 removed code lines are planned, a net of +5, and about 38 added and 27 removed lines in all.[^budget] If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Architecture Decisions

### The recheck is the C-name question again, with the header included first

`report_unknown` asks `CReader::name_question(module, name, header)`, which writes `#include "<header>"` and then the C-name question that `probe_c_names` asks. The name is known when the answer's `problem` is empty, the same rule by which `probe_c_names` answers `CAnswer::Known` ([src/backend/c_probe.cpp:229](src/backend/c_probe.cpp#L229)). The include is quoted and stands in the same in-memory file as the C file's header lines, so libclang searches for the header as an `import c` line's `#include` would ([src/sema/c_headers.cpp:2398](src/sema/c_headers.cpp#L2398), `headers_source`).[^include-place]

| Module's C file and directory | Use | First `name_question` answer | Recheck answer | Note |
|---|---|---|---|---|
| no header line; no own `string.h` | `memcpy(copy, "abc", 4)` | undeclared, note `<string.h>` | known | given |
| no header line; own `stdlib.h` declaring nothing | `abs(-1)` | undeclared, note `<stdlib.h>` | undeclared: the own `stdlib.h` is found | none |
| `import c "ctype.h";`, own `ctype.h` declaring nothing | `isalpha(copy[0])` | undeclared, note `<ctype.h>` | undeclared | none |
| no header line; own `stdio.h` that includes a missing file | `printf("%s", copy)` | undeclared, note `<stdio.h>` | `'missing.h' file not found` | none |
| reaches `string.h` through another header; a feature macro hides `memcpy` | `memcpy(…)` | undeclared, note `<string.h>` | undeclared: the include guard skips `string.h` | none |

The overall shape follows two precedents. `CReader::macro_call` and `CReader::returns` ([src/sema/c_headers.cpp:4416](src/sema/c_headers.cpp#L4416), [:4420](src/sema/c_headers.cpp#L4420)) are `CReader` methods that build a question's C and ask it. Type checking already asks `program.c_reader` from sema, as in [src/sema/check_type.cpp:818](src/sema/check_type.cpp#L818).[^precedent]

### `CReader::name_question` holds the C-name question

`name_question` moves from the anonymous namespace of `src/backend/c_probe.cpp` ([src/backend/c_probe.cpp:212](src/backend/c_probe.cpp#L212)) into `CReader`. It returns the answer rather than the question's text. `probe_c_names` calls it with no header, and `report_unknown` with one. `src/sema/names.cpp` cannot include `backend/c_probe.h`, as no file of `src/sema/` includes a backend header, so the question has to live in sema.

### The recheck runs only for an error that will show the note

The recheck is the last test of the note's condition, after `header != end()` and `!finding.as_type`, which `&&` evaluates first. So it runs only in `report_unknown`'s `CAnswer::Unknown` branch, for a value use of a name clang records a header for. That branch reports the error `'<name>' is not declared` every time it runs. A name that resolves, or that libclang knows, never gets there.[^error-path] Two findings of one name in one C file ask once, as `HeaderReader::ask` keeps every answer for the run by its digest.

### The recheck's answer is kept for the run only

`HeaderReader::ask` gets a parameter `bool keep = true`. With `keep` false it still parses and keeps the answer in `_answers` for the run, but it writes `""` into `_encoded[digest]`, which `save_answers` skips, and it does not set `_asked`. `name_question` passes `keep` as `header.empty()`. So the first question is cached as today. The recheck is parsed again in every run that reports the error, and a run that asks nothing else still writes no cache file. The precedent is the answer with another module's tag, which `encoded` returns as `""` and which ARCHITECTURE item 6 calls "kept for the run only".[^not-kept]

### A fatal error in any file is the answer's problem

`read_answer` takes a diagnostic of severity `CXDiagnostic_Fatal` as the problem wherever it is, not only in `cove-question`. clang reports nothing after a fatal error. A header that includes a missing file therefore hides the question's own error, and without this rule the recheck would answer "known".[^fatal] No other question includes a file, and the C file's own headers parsed without error when they were read, so for every other question the rule changes nothing.

---

## Public API

```cpp
// src/sema/c_headers.h, in class CReader, after macro_call
/**
 * libclang's answer whether `module`'s C file knows `name` (spec 2.4): an identifier that no macro names is used in
 * `__typeof__`, which takes a value or a type. clang rejects a builtin there with BUILTIN_NOT_CALLED, and a library
 * function no header declares, as `memcpy`, as an undeclared call. A keyword clang knows as a builtin, as
 * `__builtin_offsetof`, gets the same problem from an `#error`; a macro or another keyword asks nothing.
 *
 * @param header - when not empty, the question comes after `#include "<header>"`, as a new header line would include
 * it; that answer reads files the C file need not read, which the answers cache would not see change, so it is
 * kept for the run only.
 */
const MacroAnswer &name_question(const Module &module, const std::string &name, const std::string &header = "");
```

The private `HeaderReader::ask` ([src/sema/c_headers.cpp:516](src/sema/c_headers.cpp#L516)) becomes:

```cpp
const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                       const RoleProbe *probe, bool warnings = false, bool keep = true);
```

`CReader::ask` keeps its signature.

---

## Internal Structure

`CReader::name_question`, in `src/sema/c_headers.cpp` after `CReader::macro_call`:

```cpp
const MacroAnswer &CReader::name_question(const Module &module, const std::string &name, const std::string &header) {
    std::string unnamed = "!defined(" + name + ")";
    std::string include = header.empty() ? "" : "#include \"" + header + "\"\n";
    std::string question = include + "#if " + unnamed + " && __is_identifier(" + name + ")\n" +
                           "void __cove_name__(void) { __typeof__(" + name + ") *__cove_use__; }\n" + "#elif " +
                           unnamed + " && __has_builtin(" + name + ")\n#error " + BUILTIN_NOT_CALLED + "\n#endif\n";

    return _state->reader.ask(module, question, {}, nullptr, false, header.empty());
}
```

With an empty `header`, `question` is byte for byte the text the old `name_question` returned.

In `HeaderReader::ask` ([src/sema/c_headers.cpp:3966](src/sema/c_headers.cpp#L3966)):

```cpp
    _encoded[digest] = unit != nullptr && keep ? encoded(answer->second, cove_tags, record.tags) : "";
    _asked = _asked || keep;
```

In `read_answer` ([src/sema/c_headers.cpp:3851](src/sema/c_headers.cpp#L3851)), the two lines of the `if` become:

```cpp
        bool question = take(file) == QUESTION_FILE;
        answer.falls_off = answer.falls_off || (question && text == FALLS_OFF);
        CXDiagnosticSeverity severity = clang_getDiagnosticSeverity(diagnostic);
        bool fatal = severity == CXDiagnostic_Fatal;  // clang reads no more, also in a header the question includes

        if ((question || fatal) && ((severity >= CXDiagnostic_Error && text != FALLS_OFF) || text == ENUM_TOO_LARGE)) {
```

The body of the `if` stays as it is.

In `report_unknown` ([src/sema/names.cpp:162](src/sema/names.cpp#L162)), the `names_header` lambda goes, and the block becomes:

```cpp
        auto header = program.c_library_headers.find(name);

        // The header clang records for a C library function, when the C file with that header included after it knows
        // the name, as a new header line would make it (spec 2.4).
        if (header != program.c_library_headers.end() && !finding.as_type &&
            program.c_reader->name_question(module, name, header->second).problem.empty()) {
            note(path.loc(), /* the message, unchanged */);
        }
```

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.h`**: in `class CReader`, after `macro_call` ([src/sema/c_headers.h:414](src/sema/c_headers.h#L414)), add `name_question` with its doc comment, as in Public API. In `MacroAnswer::problem`'s doc comment ([src/sema/c_headers.h:325](src/sema/c_headers.h#L325)), replace "libclang's first error in the C written after the C file, the returns question's warning aside (falls_off);" with "libclang's first error in the C written after the C file, the returns question's warning aside (falls_off), or a fatal error in any file, after which clang reads no more;".
2. **`src/sema/c_headers.cpp`**:
    - `HeaderReader`'s declaration of `ask` ([src/sema/c_headers.cpp:516](src/sema/c_headers.cpp#L516)): add `bool keep = true`, as in Public API. Its definition ([src/sema/c_headers.cpp:3936](src/sema/c_headers.cpp#L3936)): add `bool keep` after `bool warnings`, and change the `_encoded` and `_asked` lines as in Internal Structure.
    - The `_asked` member's comment ([src/sema/c_headers.cpp:621](src/sema/c_headers.cpp#L621)): "this run asked a question the cache did not answer" becomes "this run asked a question to keep that the cache did not answer".
    - `read_answer` ([src/sema/c_headers.cpp:3854](src/sema/c_headers.cpp#L3854)): add the `severity` and `fatal` lines and change the `if`, as in Internal Structure. In its doc comment ([src/sema/c_headers.cpp:3827](src/sema/c_headers.cpp#L3827)), replace "with libclang's first error in the question," with "with libclang's first error in the question, or a fatal error in any file, after which clang reads no more, as in a header the question includes (CReader::name_question),".
    - Add `CReader::name_question` after `CReader::macro_call` ([src/sema/c_headers.cpp:4416](src/sema/c_headers.cpp#L4416)), as in Internal Structure.

    Check: `grep -n 'bool keep' src/sema/c_headers.cpp` gives two matches.
3. **`src/backend/c_probe.cpp`**: delete `name_question` and its doc comment ([src/backend/c_probe.cpp:206](src/backend/c_probe.cpp#L206)–[:218](src/backend/c_probe.cpp#L218)). In `probe_c_names` ([src/backend/c_probe.cpp:228](src/backend/c_probe.cpp#L228)), the `asked` line becomes `const MacroAnswer &asked = program.c_reader->name_question(*program.modules[m], name);`.

    Check: `grep -rn 'name_question' src` gives the declaration in `c_headers.h`, the definition in `c_headers.cpp`, and the calls in `c_probe.cpp` and `names.cpp` (after step 4), nothing else.
4. **`src/sema/names.cpp`**: add `#include "sema/c_headers.h"` before `#include "sema/lookup.h"` ([src/sema/names.cpp:10](src/sema/names.cpp#L10)). In `report_unknown`, change the block as in Internal Structure. The message's three lines stay as they are.
5. **`src/sema/names.h`**: in `report_names`' doc comment ([src/sema/names.h:24](src/sema/names.h#L24)), replace "when the name is a C library function used as a value and no header line of the module's C file names that header." with "when the name is a C library function used as a value and the module's C file knows it with that header included after it (CReader::name_question)."

    Check: `make` builds; `make lint` passes for the changed files.
6. **`tests/diagnostics/library_function_headers/`**: replace `main.cove` and `expected.txt`, and create `stdlib.h` and `stdio.h`, exactly as in Expected Behaviour; `ctype.h` stays. Check: in a scratch copy of the directory, `build/debug_checked/cove emit main.cove` (the checkout's absolute path) prints exactly `expected.txt`'s six diagnostic lines and exits non-zero.
7. **`tests/project/test_c_probe.sh`**: in the comment at its top, whose sentence runs over two `#` lines, replace "so a second check asks nothing again and gives the same diagnostics, the note naming a C library function's header too, until a header changes." with "so a second check asks nothing again but the header note's recheck, which is not kept, and gives the same diagnostics, the note naming a C library function's header too, until a header changes." Rewrap the comment within 120 columns; its commands stay as they are.
8. **Documents**, per Documentation Impact.
9. Run `make test` through the guarded wrapper this machine requires, and check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/names.h` |
| Modify | `tests/diagnostics/library_function_headers/main.cove` |
| Modify | `tests/diagnostics/library_function_headers/expected.txt` |
| Create | `tests/diagnostics/library_function_headers/stdlib.h` |
| Create | `tests/diagnostics/library_function_headers/stdio.h` |
| Modify | `tests/project/test_c_probe.sh` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/checked-names-and-calls.md` |
| Modify | `docs/build/commands.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/watch.md` |

---

## Expected Behaviour

The test `tests/diagnostics/library_function_headers/` (unit-testable). `main.cove`:

```cove
// A C library function without its header is not declared, with a note naming the header to import, which clang
// records for it, when importing that header would declare the name: not where the name is used as a type, nor where
// the header the line would find declares nothing, as a header line's `ctype.h` or this test's own `stdlib.h`, nor
// where it does not compile, as this test's own `stdio.h` (spec 2.4).
import c "ctype.h";

memcpy held;

int main() {
    char copy[4];

    memcpy(copy, "abc", 4);
    printf("%s", copy);

    return isalpha(copy[0]) + abs(-1);
}
```

`ctype.h`, unchanged: `// Named like the C library's header, this header declares nothing.`

`stdlib.h`, new, the same one line as `ctype.h`:

```c
// Named like the C library's header, this header declares nothing.
```

`stdio.h`, new:

```c
// Named like the C library's header, this header does not compile: the file it includes is missing.
#include "missing.h"
```

`expected.txt`:

```text
main.cove:7:1: error: 'memcpy' is not a declared type (spec 2.4)
main.cove:12:5: error: 'memcpy' is not declared (spec 2.4)
main.cove:12:5: note: the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";' (spec 2.4)
main.cove:13:5: error: 'printf' is not declared (spec 2.4)
main.cove:15:12: error: 'isalpha' is not declared (spec 2.4)
main.cove:15:31: error: 'abs' is not declared (spec 2.4)
```

Before this plan, the same files give these lines plus a note after `printf`'s error and one after `abs`'s.[^checked]

| Case | Result | Tested by |
|---|---|---|
| A C library function called without its header, which importing it declares (line 12) | the error, then the header note | the test |
| The same name as a type (line 7) | the error alone; no recheck | the test |
| An own `stdlib.h` that declares nothing is found first, no header line (line 15, `abs`) | the error alone; the note was given before | the test |
| An own `stdio.h` that stops on a missing file (line 13) | the error alone, as the recheck's problem is the fatal error | the test |
| A header line's own `ctype.h` declares nothing (line 15, `isalpha`) | the error alone, as before | the test |
| An undeclared name clang knows no header for, as `twise` | the error alone; no recheck | `tests/diagnostics/checked_names`, unchanged |
| A second check of the same program, from the caches | the same diagnostics, the header note included; neither cache file written again | `tests/project/test_c_probe.sh` |
| `memcpy` in `tests/errors/library_function_undeclared` | the error and the note, unchanged | `tests/errors` |
| A C file that reaches `string.h` through another header while a feature macro hides `memcpy` | the error alone | not tested: needs a function glibc hides under Cove's `-D_DEFAULT_SOURCE` that clang counts among its library builtins |
| A name that resolves, or that libclang knows | no recheck | by construction: the recheck is only in the `CAnswer::Unknown` branch |
| Every other question | unchanged answers, still kept | `make test` |

---

## Verification

- `make` and `make lint` pass.
- `make test`, through the guarded wrapper, passes: the changed test, `tests/project/test_c_probe.sh`, `tests/errors/library_function_undeclared`, `tests/diagnostics/checked_names`, and every other test unchanged.
- `grep -rn 'name_question' src` gives only the four places named in step 3. `grep -n 'names_header' src/sema/names.cpp` gives nothing.
- The cache: in a scratch copy of the test's directory, run `build/debug_checked/cove emit main.cove -d out` twice. Both runs print the six lines. Between the runs, `out/cove-c-macros.cache` keeps its modification time, and `grep -c '#include' out/cove-c-macros.cache` prints 0 both times, as no recheck is kept.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 24;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 6;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 44, and `git diff --shortstat <base> -- src/` shows at most 14 more insertions than deletions.
- Manual: in a project, put a `stdlib.h` that declares nothing under `source/` and call `abs(-1)` in `source/main.cove` with no `import c` line; `cove check` gives the error with no note. Delete the file; the next `cove check` gives the note.

---

## Documentation Impact

No declaration of `lib/` changes, so `make api-docs` is not needed.

- `docs/spec/2-modules.md`, spec 2.4 rule 4 ([docs/spec/2-modules.md:135](docs/spec/2-modules.md#L135)): replace the sentence that starts "A function of the C library used as a value, whose header clang records," and ends "`… write 'import c "string.h";'`." with: "A function of the C library used as a value, whose header clang records, also gets a note naming that header and the line to write, when that line would declare it: for such an error only, libclang is asked again, with the header included after the module's C file, as the line would include it. `memcpy` in a module whose C file has no `string.h` gets `the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";'`. It gets none when a `string.h` of the project's own is found first and does not declare it, or when the C file already includes `string.h` and a feature macro hides `memcpy` there."
- `docs/rationale/checked-names-and-calls.md`:
    - Line 27: replace "and its note names the header to import, which clang records for each such function and gives in the same answer." with "and its note names the header to import, which clang records for each such function and gives in the same answer. The note is given only when libclang, asked again with that header after the C file, knows the name, so the line it gives always makes the name known."
    - The Cost paragraph (line 29): after "so the next check asks nothing.", add: "A C library function whose error names a header costs one parse more at each check that reports it, with the header after the C file. That answer is not kept, as it reads files the C file does not, whose changes the cache would not see."
- `docs/build/commands.md` (line 119): after "the answers are kept in `cove-c-macros.cache` too.", add: "When the error for such a name names the header of a C library function, libclang is asked again, with that header after the module's C file, at each check that reports the error; that answer is not kept."
- `ARCHITECTURE.md`:
    - Item 3 (line 7): replace "and, for a value use of a C library function, one naming the header clang records (`Program::c_library_headers`) unless a header line of the module's C file names it." with "and, for a value use of a C library function, one naming the header clang records (`Program::c_library_headers`) when the C-name question, asked again with that header included after the module's C file (`CReader::name_question`), finds the name known, a question asked only for such an error."
    - Item 5 (line 9): replace "asks each Unknown name of a module through `CReader::ask`, a function that uses it" with "asks each Unknown name of a module through `CReader::name_question`, a function that uses it", and delete " (`name_question`)" after "an `#error` of `BUILTIN_NOT_CALLED`".
    - Item 6 (line 10): replace "with the first error in `cove-question` as `MacroAnswer::problem` (`read_answer`)" with "with the first error in `cove-question`, or a fatal error in any file, after which clang reads no more, as `MacroAnswer::problem` (`read_answer`)". In the same item, replace "an answer with another tag is kept for the run only" with "an answer with another tag, and one `CReader::name_question` asks after a header (`HeaderReader::ask`'s `keep`), which reads files the C file need not read, are kept for the run only".
- `.agents/ssot/checked-names.md`:
    - `## Decisions`, after the paragraph "The user's request of 2026-12-21 (builtin-hover's audit, advisory 6): …", add: "The user's decision of 2026-12-21 (`plans/header-note-recheck.md`): \"Sure, let's do the recheck, if it's only done when there's already an error.\" Before the header note, libclang is asked the C-name question again with the header included after the module's C file, and the note is given only when the name is then known; the question is asked only for a name already reported as not declared. It replaces the plan choice that compared header lines by spelling, and that choice's known gap."
    - `## Plan choices`, the bullet "The header to import (…)": replace "`report_unknown` adds the note after the module notes, for a value use, when no header line of the module's C file names that header, compared by spelling." with "`report_unknown` adds the note after the module notes, for a value use, when `CReader::name_question` with the header (`plans/header-note-recheck.md`) finds the name known; that answer is kept for the run only, as it reads files the C file need not read, and a fatal error in any file is a question's problem, as clang reads no more after it."
    - `## Known gaps`: delete the bullet "The header note compares header lines by spelling. …".
- `.agents/ssot/watch.md`, `## Known gaps`, first bullet: replace "A header that no run read, outside `source/`," with "A header that no run read, or that only the header note's recheck read (`CReader::name_question`), outside `source/`,".[^watch]
- Unchanged: `README.md`, `docs/tour.md`, `docs/from-c.md` (its bullet says only that the note gives the line to write), `docs/conventions.md`, `docs/std/`, `docs/editors/`, `docs/api/`, and `.agents/ssot/README.md`'s Checked names line.

---

## Potential Challenges

- **The test's own `stdio.h` and `stdlib.h`.** The source directory is an `-I` directory, so any `<stdio.h>` or `<stdlib.h>` of a system header found in this test would find them too. The test's C file includes only its own `ctype.h`, which includes nothing; if a later change of the command line or prelude includes one of them, the test fails at once, so the change is seen.
- **Line width.** The new `if` in `read_answer` is 119 columns; keep it on one line, and the other new lines within 120 columns, as the rest of `src/`.
- **`CXDiagnostic_Fatal` and `error_lines`.** A fatal error in a header inserts that header's line into `error_lines`. This only matters for a value probe in the same parse, and clang stops before any probe, as the include comes first, so leave it.

---

## Critical Files

- [src/sema/names.cpp:145](src/sema/names.cpp#L145) `report_unknown`: the note and its condition.
- [src/backend/c_probe.cpp:206](src/backend/c_probe.cpp#L206) `name_question` and [:222](src/backend/c_probe.cpp#L222) `probe_c_names`: the question that moves and its caller.
- [src/sema/c_headers.cpp:3832](src/sema/c_headers.cpp#L3832) `read_answer`, [:3936](src/sema/c_headers.cpp#L3936) `HeaderReader::ask` and [:4175](src/sema/c_headers.cpp#L4175) `save_answers`: how answers are kept.
- [src/sema/c_headers.cpp:4416](src/sema/c_headers.cpp#L4416) `CReader::macro_call` and [:4420](src/sema/c_headers.cpp#L4420) `CReader::returns`: the precedent question methods.
- [src/sema/c_headers.cpp:2398](src/sema/c_headers.cpp#L2398) `headers_source`: how a header line's `#include` is written.
- `plans/implemented/library-function-header-note.md`, with its Implementation Notes: the note this plan rechecks.
- `tests/project/test_c_probe.sh`: the caches' rule this plan keeps.
- `tests/CLAUDE.md`: what a `tests/diagnostics` test requires.

---

## Non-Goals

- **Keeping the recheck's answer in `cove-c-macros.cache`.** Its answer reads files the C file need not read, which the cache's key does not cover; listing them per answer is more code for a parse that runs only beside an error.[^not-kept]
- **A recheck for a type use** (`memcpy held;`): the note is never given there, so nothing is asked.
- **A header that compiles with an error that is not fatal,** as an `#error` of its own, while it still declares the name: the note is given, and the line it gives reports the header's error when it is read. The note's claim, that the line makes the name known, still holds.
- **Watching the files the recheck reads** in `--watch`: recorded as an extension of watch.md's first known gap.[^watch]

---

## Notes

[^checked]: Checked on 2026-12-21 with the release build of `main` at 3ee88dbd. With the test's files as Expected Behaviour gives them, `cove emit main.cove` prints the six lines of `expected.txt` plus `note: the C compiler knows 'printf' as a function of the C library that "stdio.h" declares: …` after `printf`'s error and the same note naming `"stdlib.h"` after `abs`'s. Adding `import c "stdlib.h";` to that `main.cove` leaves `'abs' is not declared` in place, so the module's line reads the test's own `stdlib.h`, and the old note's line changes nothing.

[^include-place]: The question's C is the C file's header lines, the prelude, `#line 1 "cove-question"` and the snippet, all one in-memory file at `<c_dir>/cove-c-headers.c` (`question_unit`). clang searches for a quoted include first in the directory of the real file that includes it, which `#line` does not change, then in the `-I` directories, the source directory among them. So `#include "stdlib.h"` in the snippet finds the same file as a header line's `#include "stdlib.h"`. The include stands after the prelude, a new last header line before it. The prelude only declares the 128-bit and matrix typedefs and Cove's own `cove_…__` macros, so the position changes what a library header declares in no case. A system header's include guard makes a second include of a header the C file already reaches do nothing, which is the case a feature macro hides a function in.

[^precedent]: The search for precedents looked for libclang questions built in one place and asked from several (`CReader::macro_call`, `macro_roles`, `returns`), for questions asked from sema after resolution (`check_type.cpp`, `check_macros.cpp`, `check_c_names.cpp`, `tests.cpp`), and for answers not written to the cache (`encoded` returning `""` for another module's tag, and the unparsed answer). Another way to reach a backend function from sema exists: `generate_c` passes `enum_underlying` to `check_types` as a callback. It would add a parameter to `report_names` and `report_unknown` and leave the C-name question in the backend; moving the question into `CReader` is less code, and puts the question beside the other questions `CReader` builds.

[^error-path]: `probe_c_names` asks every name of `unknown_names`, and only for those does `report_unknown` run, with `CAnswer::Unknown` only where libclang did not know the name. The names a destructuring assignment discards are asked too, but their findings are dropped before `report_names` (`check_destructuring_assignment`), and they are all `_`, for which clang records no header. Doing the recheck in `probe_c_names` instead would also run it for type uses, and would need a per-module map in place of `Program::c_library_headers`, since the recheck's answer depends on the module's C file while clang's recorded header does not.

[^not-kept]: The answers cache keeps an answer under the digest of the C file's key, the files the C file reads with their digests (`ContextRecord::digest`), and the snippet. The recheck's answer also depends on the header it includes and every file that header reads, which the C file does not read, so a cached answer would not be asked again when one of them changes, as when a project's own `string.h` is edited or created. `read_kept`, which keeps a list of the files each parse read beside its answer, shows what exact caching would cost: a file list per answer, its digest on every read, and code to write both. The recheck runs only beside an error, once per name and C file in a run, and reuses the question unit's precompiled preamble, so parsing it each time costs one parse of the header and its question.

[^fatal]: Checked on 2026-12-21 with clang 20: a `string.h` holding only `#include "missing.h"`, included before `void f(void) { __typeof__(memcpy) *u; }`, gives `fatal error: 'missing.h' file not found` in `string.h` and no error for `memcpy`, `1 error generated`. `read_answer` reads only `cove-question`'s errors, so its problem stayed empty. A fatal error can come only from a file the question includes: the C file's headers parsed without error when `CReader::read` read them, with the same flags, and no other question includes a file. clang's `too many errors emitted` is fatal too, but it comes after the first error, which is already the problem.

[^watch]: `--watch` watches the `.h` files under `source/` and every file a run read, as `Context::files` and the other lists give them. A project's own `string.h` under `source/` is watched in any case. A header the recheck reads outside `source/`, as a system header or one in an `-I` directory of `cflags`, is not listed, so an edit of it starts no run, and the note stays as the last run gave it until another change starts one. That is the same limit as watch.md's first known gap, for headers no run read, so the gap's line names it rather than the plan adding a list.

[^budget]: Code lines, a changed line counted once added and once removed. Added: `c_headers.h` 1 (the declaration); `c_headers.cpp` 17 (the `ask` declaration 1, its definition's signature 2, `_encoded` 1, `_asked` 1, the `_asked` member 1, `read_answer` 3, `name_question` 8); `c_probe.cpp` 1; `names.cpp` 2 (the include, the condition). About 21. Removed: `c_headers.cpp` 7 (the `ask` declaration 1, its signature 1, `_encoded` 1, `_asked` 1, the member 1, the `if` 2); `c_probe.cpp` 7 (`name_question` 6, the `asked` line 1); `names.cpp` 2 (the lambda, the condition). About 16, a net of +5. Comments: the doc comment of `name_question` replaces the old one, about 9 lines for 5, and the changed doc comments of `MacroAnswer::problem`, `read_answer`, `report_unknown`'s comment and `report_names` add a line or two each; with blank lines, about 38 added and 27 removed in all.

## Implementation Notes

- The comment above the note's condition in `report_unknown` is one line, `// The header clang records for a C library function, if including it after the C file declares it (spec 2.4).`, where Internal Structure shows two. With the rewrapped doc comments of `read_answer` and `name_question`'s `@param`, which the plan's wording takes past 120 columns, the two-line comment gave 15 more insertions than deletions in `src/`, one past the budget's +14; the one line says the same. Measured: 21 added and 16 removed code lines; 43 added lines by the plan's `grep`, 46 insertions and 32 deletions by `git diff --shortstat`.
- `.agents/ssot/checked-names.md` cites the plan as `plans/implemented/header-note-recheck.md` in the decision and the plan choice, where Documentation Impact writes `plans/header-note-recheck.md`, as the plan ends there and the bullet's precedent cites `plans/implemented/library-function-header-note.md`.
- Test first: the new `tests/diagnostics/library_function_headers` files, run with the release build of `main` at 3e9d2719, gave the six lines plus the `printf` and `abs` notes, as footnote checked says; with the change, exactly `expected.txt`. The Verification's cache check: two `cove emit main.cove -d out` runs print the six lines, `out/cove-c-macros.cache` keeps its modification time and holds no `#include`. The manual check in a project: an own `source/stdlib.h` declaring nothing gives `abs`'s error alone; deleting it gives the note.
- Audit round 1 (BLOCKING 1): the Verification's manual check is now the end of `tests/project/test_c_probe.sh`. With an own `source/stdlib.h` that declares nothing, `abs(-1)` gives the error alone; with the file deleted, the next check gives the note. The invariant it pins: the recheck's answer is never read back from `cove-c-macros.cache` (`HeaderReader::ask` with `keep` false writes `""` into `_encoded`), so creating or deleting a file that only the recheck reads changes the note at the next check. Were the answer kept, the second check would find it under the same digest, as `ContextRecord::digest` covers only the files the C file reads and the headers cache's key only cove and the command line, and would leave the note out; the test would fail. Nothing else reads `keep`; the first question's answers are kept as before, which the test's earlier "caches unchanged" checks pin.
- Audit final round (BLOCKING 1): `ARCHITECTURE.md` item 6 said the answers file is written when a run asked a question it did not hold, which a run whose only new question is the recheck no longer does; it now says "a question to keep that it did not hold", as the `_asked` member's comment does. The invariant: `save_answers` writes only when `_asked`, which only a question asked with `keep` sets; the sentence is the only other place that states it.
