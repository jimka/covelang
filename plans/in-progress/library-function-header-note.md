---
depends-on: [builtin-without-call]
---

# The Header to Import for an Undeclared C Library Function — Implementation Plan

## Overview

Since builtin-hover (`plans/implemented/builtin-hover.md`), a C library function used in a `.cove` file whose C file has no header that declares it is an error: `'memcpy' is not declared (spec 2.4)`, from `report_unknown` ([src/sema/names.cpp:142](src/sema/names.cpp#L142)). The error does not say what to write. clang does: its error for the same C comes with the note `include the header <string.h> or explicitly provide a declaration for 'memcpy'`, from the header its builtin table records for each C library function. After this plan, Cove's error gets a note of its own that names that header as a line to paste:

```text
main.cove:10:5: error: 'memcpy' is not declared (spec 2.4)
main.cove:10:5: note: the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";' (spec 2.4)
```

The header comes from libclang, in the answer to the question Cove already asks about the name; Cove keeps no table of its own. `read_answer` keeps the note libclang gives right after a question's problem ([src/sema/c_headers.cpp:3832](src/sema/c_headers.cpp#L3832)), the answers cache keeps it, `probe_c_names` takes the header out of it into `Program::c_library_headers` ([src/backend/c_probe.cpp:222](src/backend/c_probe.cpp#L222)), and `report_unknown` writes the note. It touches `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/program.h`, `src/backend/c_probe.cpp`, `src/backend/c_probe.h`, `src/sema/names.cpp` and `src/sema/names.h`, adds one `tests/diagnostics` test, and updates the spec, the rationale, the porting guide, `ARCHITECTURE.md` and the ssot.

**Budget (hard): at most 28 added lines of code in `src/` and at most 50 added lines in all, comments and blank lines included, counting a changed line as added (the Verification measure).** About 23 code lines and 40 lines in all are planned.[^budget] If the implementation passes a limit, stop and report instead of trimming by special cases.

This plan must land after `plans/builtin-without-call.md`, which is implemented first. The code does not overlap: that plan changes only `Checker::c_name_type`, and this one leaves `c_name_answers` and `check_expr.cpp` alone. The documents do overlap: both edit spec 2.4 rule 4, the same paragraph of `docs/rationale/checked-names-and-calls.md`, the same bullet of `docs/from-c.md`, `.agents/ssot/checked-names.md` and the Checked names line of `.agents/ssot/README.md`. The document steps below are written against the text as that plan leaves it. Start the branch from `main` once `feature/builtin-hover`, `feature/vector-typedef-hover` and `feature/builtin-without-call` are merged, else from `feature/builtin-without-call`'s tip.

---

## Architecture Decisions

### The header comes from clang's note, in the answer Cove already gets

The C-name question for `memcpy` already makes clang report `call to undeclared library function 'memcpy' …`, which `read_answer` takes as the answer's problem. clang follows that error with a note, a diagnostic of severity `CXDiagnostic_Note` at the same place, whose text is `include the header <string.h> or explicitly provide a declaration for 'memcpy'`. libclang lists the note as its own diagnostic, right after the error.[^libclang-note] `read_answer` now keeps that note as `MacroAnswer::note`, and `probe_c_names` reads the header from it by the note's fixed start, `include the header <`, a new constant `INCLUDE_HEADER`. Matching a fixed text of clang 20 follows the precedent of `BUILTIN_NOT_CALLED`, which `probe_c_names` already compares with the problem ([src/backend/c_probe.cpp:229](src/backend/c_probe.cpp#L229)).[^no-table]

When clang names no header, there is no note and no entry, and the error stands alone, as today. It is still true.

### `MacroAnswer::note` is the problem's note, for every question

`read_answer` keeps the note for every question, not only for C-name questions. A note is the diagnostic directly after the problem's, and only when its severity is `CXDiagnostic_Note`. The answers cache writes it as a `note` line after the `problem` line. Only `probe_c_names` reads it. Old caches need no care: the cache's key holds the cove executable's digest (`reader_identity`), so a new cove reads none of them.

### One map for the program: `Program::c_library_headers`

`probe_c_names` writes the header into `Program::c_library_headers`, keyed by the name, beside `Program::c_names_problem`, which it already writes the same way ([src/backend/c_probe.cpp:233](src/backend/c_probe.cpp#L233)). `c_name_answers` keeps its type, so `src/sema/index.cpp`, `src/sema/check_expr.cpp` and `report_untold` do not change.[^one-map]

### The note follows the module notes, for a value use, when no header line names the header

`report_unknown` adds the note in its `CAnswer::Unknown` branch, after the existing notes (a module that declares the name, a module that exposes it), when all three hold:

- `Program::c_library_headers` has an entry for the name;
- the finding is not a type use (`!finding.as_type`): `import c "string.h";` makes `memcpy` a function, not a type;[^as-type]
- no header line of the module's C file (`Module::c_file_lines`, each `line.import->header`) names that header, compared by spelling.[^spelling]

| Module | Use | Notes after the error |
|---|---|---|
| no `import c` line | `memcpy(copy, "abc", 4);` | the header note, `"string.h"` |
| no `import c` line | `memcpy held;` at file scope | none: a type use |
| `import c "ctype.h";`, whose `ctype.h` declares nothing | `isalpha(copy[0])` | none: a header line names `ctype.h` |
| no `import c` line | `twise(3)` | none: clang records no header for it |

The note's text names what clang knows and the line to write, in the style of the module note `'twice' is declared in module 'geo': write 'geo::twice', …`, with the header in double quotes, as `where_to_find` writes header names ([src/sema/names.cpp:114](src/sema/names.cpp#L114)):

`the C compiler knows '<name>' as a function of the C library that "<header>" declares: write 'import c "<header>";' (spec 2.4)`

The precedents are `note_imported_declaration` ([src/sema/names.cpp:124](src/sema/names.cpp#L124)) and the exposing note ([src/sema/names.cpp:154](src/sema/names.cpp#L154)), notes `report_unknown` already adds after the same error.

### std's modules are named only by the existing exposing note

A module of the program that exposes the name as a C name, as a `std::libc` module that passes on `string.h`, already gets the note `'memcpy' is a C name that module '…' exposes: import it`. The header note follows it; both fixes work. Naming a std module the program does not load would mean loading it to ask, so it is left out.

---

## Public API

```cpp
// src/sema/c_headers.h, after BUILTIN_NOT_CALLED
/** How clang 20's note on an undeclared C library function starts, before the header it records (probe_c_names). */
inline constexpr std::string_view INCLUDE_HEADER = "include the header <";

// src/sema/c_headers.h, in struct MacroAnswer, after `problem`
/**
 * libclang's note on `problem`, the diagnostic right after it when that is a note, as clang 20's `include the header
 * <string.h> or explicitly provide a declaration for 'memcpy'`; empty for none.
 */
std::string note;

// src/program.h, in struct Program, after c_names_problem
/**
 * The header clang records for each asked name it knows as a C library function that the asking module's C file does
 * not declare, by name, `string.h` for `memcpy` (probe_c_names), which the name's error names (spec 2.4).
 */
std::unordered_map<std::string, std::string> c_library_headers;
```

`INCLUDE_HEADER` is a `std::string_view`, like `ENUM_TOO_LARGE`, as it is only compared and measured.

---

## Internal Structure

`read_answer`, in `src/sema/c_headers.cpp`; the new lines are marked:

```cpp
    std::set<unsigned> error_lines;  // of the question
    std::optional<unsigned> noted;   // new: the index of the diagnostic after the problem's, its note if it is one

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        // ... as today, through `answer.falls_off = …;`
        answer.note = noted == i && clang_getDiagnosticSeverity(diagnostic) == CXDiagnostic_Note ? text : answer.note;  // new

        if (question && (/* as today */)) {
            noted = answer.problem.empty() ? std::optional(i + 1) : noted;  // new, before the problem is set
            answer.problem = answer.problem.empty() ? text : answer.problem;
            error_lines.insert(line);
        }
        // ...
```

The `noted` line must stand before the `answer.problem` line, as both test whether the problem is still empty.

In `probe_c_names`, `src/backend/c_probe.cpp`:

```cpp
            const MacroAnswer &asked = program.c_reader->ask(*program.modules[m], name_question(name), {});
            const std::string &problem = asked.problem;
            // ... the answer, c_names_problem and answers[m][name] as today

            if (asked.note.starts_with(INCLUDE_HEADER)) {  // clang names the header of a C library function
                size_t start = INCLUDE_HEADER.size();
                program.c_library_headers[name] = asked.note.substr(start, asked.note.find('>') - start);
            }
```

In `report_unknown`, `src/sema/names.cpp`, at the end of the `CAnswer::Unknown` branch, after the exposing note's `if`:

```cpp
        auto header = program.c_library_headers.find(name);
        auto names_header = [&](const CHeaderLine &line) { return line.import->header == header->second; };

        // The header clang records for a C library function, unless a header line of the C file names it (spec 2.4).
        if (header != program.c_library_headers.end() && !finding.as_type &&
            std::ranges::none_of(module.c_file_lines, names_header)) {
            note(path.loc(), "the C compiler knows '" + name + "' as a function of the C library that \"" +
                                 header->second + "\" declares: write 'import c \"" + header->second + "\";' (spec 2.4)");
        }
```

The lambda is called only after the `!= end()` test, which `&&` evaluates first.

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.h`**: add `INCLUDE_HEADER` after `BUILTIN_NOT_CALLED` ([src/sema/c_headers.h:282](src/sema/c_headers.h#L282)) and `MacroAnswer::note` after `problem` ([src/sema/c_headers.h:327](src/sema/c_headers.h#L327)), as in Public API.
2. **`src/sema/c_headers.cpp`**:
    - In `read_answer` ([src/sema/c_headers.cpp:3842](src/sema/c_headers.cpp#L3842)), add the three lines of Internal Structure. In its doc comment ([src/sema/c_headers.cpp:3826](src/sema/c_headers.cpp#L3826)), after "with libclang's first error in the question", add ", and the note right after that error, when the diagnostic there is one (MacroAnswer::note)".
    - In `encoded`, after `out << "problem " << answer.problem << '\n';` ([src/sema/c_headers.cpp:4071](src/sema/c_headers.cpp#L4071)), add `out << "note " << answer.note << '\n';`. In its doc comment, replace "a `references` line (uses_word) and a `problem` line" with "a `references` line (uses_word), a `problem` line and a `note` line".
    - In `decoded`, after the `problem` branch ([src/sema/c_headers.cpp:4126](src/sema/c_headers.cpp#L4126)), add a `note` branch written as the `problem` one: `in.skip();` with the comment `// the space before the note, which holds spaces`, then `answer.note = in.line();`.

    Check: `grep -n '"note' src/sema/c_headers.cpp` — two matches.
3. **`src/program.h`**: add `c_library_headers` after `c_names_problem` ([src/program.h:370](src/program.h#L370)), as in Public API.
4. **`src/backend/c_probe.cpp`**: in `probe_c_names`, replace the `problem` line ([src/backend/c_probe.cpp:228](src/backend/c_probe.cpp#L228)) by the `asked` and `problem` lines of Internal Structure, and add the `if` after `answers[m][name] = answer;`.
5. **`src/backend/c_probe.h`**: in `probe_c_names`' doc comment ([src/backend/c_probe.h:17](src/backend/c_probe.h#L17)), replace "sets `program.c_names_problem` when it cannot tell." with "sets `program.c_names_problem` when it cannot tell, and `program.c_library_headers` for each name whose answer's note names the header of a C library function (INCLUDE_HEADER)."
6. **`src/sema/names.cpp`**: add the block of Internal Structure in `report_unknown`. In its doc comment ([src/sema/names.cpp:141](src/sema/names.cpp#L141)), replace "not declared, or declared by C" with "not declared, with notes for a module that declares or exposes it and for the header of a C library function, or declared by C".
7. **`src/sema/names.h`**: in `report_names`' doc comment ([src/sema/names.h:21](src/sema/names.h#L21)), after "an error when the compiler does not know the name", add ", with a note naming the header clang records when the name is a C library function (Program::c_library_headers)".

    Check: `make` builds; `make lint` passes for the changed files.
8. **`tests/diagnostics/library_function_headers/`**: create `main.cove`, `ctype.h` and `expected.txt` exactly as in Expected Behaviour. Check: in a scratch copy of the directory, `build/debug_checked/cove emit main.cove` (the checkout's absolute path) prints exactly `expected.txt`'s four diagnostic lines and exits non-zero.
9. **Documents**, per Documentation Impact.
10. Run `make test` through the guarded wrapper this machine requires, and check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/program.h` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/names.h` |
| Create | `tests/diagnostics/library_function_headers/main.cove` |
| Create | `tests/diagnostics/library_function_headers/ctype.h` |
| Create | `tests/diagnostics/library_function_headers/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/checked-names-and-calls.md` |
| Modify | `docs/from-c.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The test `tests/diagnostics/library_function_headers/` (unit-testable). `main.cove`:

```cove
// A C library function without its header is not declared, with a note naming the header to import, which clang
// records for it; not where the name is used as a type, nor where a header line already names that header (spec 2.4).
import c "ctype.h";

memcpy held;

int main() {
    char copy[4];

    memcpy(copy, "abc", 4);

    return isalpha(copy[0]);
}
```

`ctype.h`, a header of the test's own that the module's `import c` line finds before the system's:[^local-header]

```c
// Named like the C library's header, this header declares nothing.
```

`expected.txt`:

```text
main.cove:5:1: error: 'memcpy' is not a declared type (spec 2.4)
main.cove:10:5: error: 'memcpy' is not declared (spec 2.4)
main.cove:10:5: note: the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";' (spec 2.4)
main.cove:12:12: error: 'isalpha' is not declared (spec 2.4)
```

| Case | Result | Tested by |
|---|---|---|
| A C library function called without its header (line 10) | the error, then the header note | the new test |
| The same name as a type (line 5) | the error alone | the new test |
| A C library function whose header a header line names, which does not declare it (line 12) | the error alone | the new test |
| An undeclared name clang knows no header for, as `twise` | the error alone | `tests/diagnostics/checked_names`, unchanged |
| `memcpy` in `tests/errors/library_function_undeclared` | the error, then the note; its `expect` is matched as a substring, so it passes unchanged | `tests/errors` |
| A module of the program exposes the name as a C name | the exposing note, then the header note | not tested; the notes' order in `report_unknown` |
| libclang cannot parse the C file | the warning that Cove cannot tell, no note, as today | existing behaviour |
| A second `cove emit` with the same output directory, the answer read from `cove-c-macros.cache` | the same four lines | manual, Verification |
| Every other question (macro calls, roles, returns, enums) | unchanged answers; their cached form gains a `note` line | `make test` |

---

## Verification

- `make` and `make lint` pass.
- `make test`, through the guarded wrapper, passes: the new test, `tests/errors/library_function_undeclared`, `tests/diagnostics/checked_names`, and every other test unchanged.
- The cache: in a scratch copy of the new test's directory, run `build/debug_checked/cove emit main.cove -d out` twice. Both runs print the same four diagnostic lines, the second from the cache, and in the cache file `find out -name cove-c-macros.cache` lists, `grep -c "^note include the header <string.h>"` prints at least 1.
- `grep -rn 'c_library_headers' src` — matches in `program.h`, `c_probe.cpp`, `c_probe.h`, `names.cpp` and `names.h` only.
- Size: with `<base>` the commit the branch starts from, `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 28, and `git diff <base> -- src/ | grep -c '^+[^+]'` at most 50.
- Manual, in VS Code with `build/cove.vsix`: in a `.cove` file with no `import c` line, type `memcpy(a, b, 1);` and save. The error at `memcpy` shows the note with the `import c "string.h";` line.

---

## Documentation Impact

No declaration of `lib/` changes, so `make api-docs` is not needed. Each anchor below is text that `plans/builtin-without-call.md` leaves as it is.

- `docs/spec/2-modules.md`, spec 2.4 rule 4 ([docs/spec/2-modules.md:135](docs/spec/2-modules.md#L135)): after the sentence "A name it does not know is an error, `'twise' is not declared`, with a note when a module the file imports declares it, or when a module exposes it as a C name: `printf` in a module whose C file has no `stdio.h`.", insert: "A function of the C library used as a value, whose header clang records, also gets a note naming that header and the line to write, unless a header line of the module's C file already names that header: `memcpy` in a module whose C file has no `string.h` gets `the C compiler knows 'memcpy' as a function of the C library that "string.h" declares: write 'import c "string.h";'`."
- `docs/rationale/checked-names-and-calls.md` ([docs/rationale/checked-names-and-calls.md:27](docs/rationale/checked-names-and-calls.md#L27)): replace "is an error without its header, as the C compiler would make it." with "is an error without its header, as the C compiler would make it, and its note names the header to import, which clang records for each such function and gives in the same answer." The sentence builtin-without-call adds after it stays.
- `docs/from-c.md`, the bullet "**Names and calls are checked.**" ([docs/from-c.md:82](docs/from-c.md#L82)): at its end, after builtin-without-call's "…is an error, as in C.", add: "A function of the C library called without its header, as `memcpy`, is not declared either, and the error's note gives the line to write, `import c "string.h";`." The C-patterns table has no row for headers of library functions, so it is unchanged.
- `ARCHITECTURE.md`:
    - Item 3, the `report_names` sentence: replace "an Unknown one as an error with a note for a module that declares it (`exported_declarations`) or exposes it as a C name (`exposing_module`) when the compiler does not know it" with "an Unknown one, when the compiler does not know it, as an error with a note for a module that declares it (`exported_declarations`) or exposes it as a C name (`exposing_module`), and, for a value use of a C library function, one naming the header clang records (`Program::c_library_headers`) unless a header line of the module's C file names it".
    - Item 5, the `probe_c_names` sentence: after "and any other problem `Unknown`, a library function with no declaration among them", add ", whose answer's note, clang 20's `include the header <…>` (`INCLUDE_HEADER`), gives the header into `Program::c_library_headers`".
    - Item 6: after "with the first error in `cove-question` as `MacroAnswer::problem` (`read_answer`)", add ", the note right after that error, when the diagnostic there is one, as `MacroAnswer::note`, which the answers cache writes as a `note` line".
    - Item 7, the `generate_c` sentence: replace "(`probe_c_names`, into `Program::c_name_answers` and `c_names_problem`, item 3)" with "(`probe_c_names`, into `Program::c_name_answers`, `c_names_problem` and `c_library_headers`, item 3)".
- `.agents/ssot/checked-names.md`:
    - `## Decisions`, after the paragraph "The user's ruling of 2026-12-01 (spec 2.4 rule 4): …", add: "The user's request of 2026-12-21 (builtin-hover's audit, advisory 6): the error for a C library function used without its header names the header to import, as clang knows it."
    - `## Plan choices`, after the last bullet builtin-without-call adds there, add: "- The header to import (`plans/library-function-header-note.md`): `read_answer` keeps libclang's note right after a question's problem (`MacroAnswer::note`, cached as a `note` line); `probe_c_names` takes the header from clang 20's note `include the header <…>` (`INCLUDE_HEADER`) into one map for the program, `Program::c_library_headers`, as clang's record does not depend on the module; `report_unknown` adds the note after the module notes, for a value use, when no header line of the module's C file names that header, compared by spelling. No table of Cove's own; std's modules are named only by the exposing note."
    - `## Known gaps`, add: "- The header note compares header lines by spelling. A C file that reaches clang's header through another header, or spells it another way, while a feature macro hides the function there, gets the note, though the line it gives changes nothing; the error itself is true. It needs a feature macro that hides a function clang counts among its library builtins, which Cove's `-D_DEFAULT_SOURCE` makes rare."
- `.agents/ssot/README.md`, the Checked names line ([.agents/ssot/README.md:95](.agents/ssot/README.md#L95)): replace "a library function clang knows still needing its declaration" with "a library function clang knows still needing its declaration, its note naming the header to import".
- Unchanged: `README.md`'s feature line, `docs/tour.md`, `docs/conventions.md`, `docs/std/`, `docs/editors/` (the note shows wherever diagnostics show) and `docs/api/`.

---

## Potential Challenges

- **The note's place.** If a clang version put another diagnostic between the error and its note, `noted` would miss it and the error would stand alone, which is still true; the new test fails then, so the change is seen.
- **The local `ctype.h`.** If the test ever finds the system's `ctype.h`, `isalpha` is declared and line 12 has no error; the test fails, so the shadowing cannot break silently.
- **Wrapping the note's string.** Keep the message on the lines shown, within 120 columns, as the rest of `src/`.

---

## Critical Files

- [src/sema/c_headers.cpp:3832](src/sema/c_headers.cpp#L3832) `read_answer`, and `encoded` and `decoded` ([src/sema/c_headers.cpp:4034](src/sema/c_headers.cpp#L4034)).
- [src/backend/c_probe.cpp:222](src/backend/c_probe.cpp#L222) `probe_c_names`: the precedent for matching clang's fixed texts and for writing `Program` fields.
- [src/sema/names.cpp:124](src/sema/names.cpp#L124) `note_imported_declaration` and [src/sema/names.cpp:142](src/sema/names.cpp#L142) `report_unknown`: the precedent notes.
- [src/program.h:77](src/program.h#L77) `CHeaderLine` and [src/modules/imports.h:71](src/modules/imports.h#L71) `Import::header`.
- `plans/implemented/builtin-hover.md`, Architecture Decisions: the C-name question and its answers.
- `plans/builtin-without-call.md`: the document edits this plan's land beside.
- `tests/CLAUDE.md`: what a `tests/diagnostics` test requires.

---

## Non-Goals

- **A table of headers in Cove.** clang's record is the authority, and it comes with the answer already asked.
- **Naming std modules the program does not load,** such as a `std::libc` topic module: it would mean loading them to ask.
- **A note for a type use** of a library function's name: the header would not make it a type.
- **An editor quick fix** that inserts the `import c` line: not asked for.
- **Telling a hidden declaration apart** when the header is reached through another header: recorded as a known gap.[^spelling]

---

## Notes

[^budget]: Code lines planned, a changed line counted as added: `c_headers.h` 2 (the constant, the field); `c_headers.cpp` 7 (`read_answer` 3, `encoded` 1, `decoded` 3); `program.h` 1; `c_probe.cpp` 6 (the `asked` line and the rewritten `problem` line, the `if` of 4 lines); `names.cpp` 7. About 23 in all. The doc comments of the constant, the field, the map and the changed doc comments of `read_answer`, `encoded`, `probe_c_names`, `report_unknown` and `report_names`, plus a comment and blank lines, bring it to about 40.

[^libclang-note]: Checked on 2026-12-21 with clang 20 and `c-index-test -test-load-source` (which prints libclang's diagnostics) on the C-name question, with `-std=c2x -w`: for `memcpy`, `printf`, `abs`, `isalpha` and `fabs`, libclang lists the error `call to undeclared library function '…'` and then, as a separate diagnostic of its own at the same place, the note `include the header <string.h> or explicitly provide a declaration for 'memcpy'` (`<stdio.h>`, `<stdlib.h>`, `<ctype.h>`, `<math.h>` for the others). `-w` hides neither. clang's Sema emits that note (`note_include_header_or_declare`) only when its builtin table records a header for the function, so a function without one gets the error alone. A plain undeclared name, as `setjmp` under `-std=c2x`, gets `use of undeclared identifier` and no note.

[^no-table]: Three other sources were weighed. A table of C library functions and headers in Cove would repeat clang's, drift from it, and guess for other C libraries and targets. The error's own text names the function's type, not its header. A second question per name, such as an `#include` attempt per candidate header, would cost a parse each and still have to guess the candidates. The note costs nothing: it is in the answer Cove already gets and caches.

[^one-map]: The header clang records for a function comes from its builtin table, which depends on the build's language and target, the same for every module of one build. So one map keyed by the name is exact wherever the name's answer is `Unknown`, which is the only place `report_unknown` reads it. Changing `c_name_answers` to hold a header beside each `CAnswer` would touch its three other readers, `Indexer::builtin_names`, `Checker::c_answer` and `report_untold`, and `check_expr.cpp`, which builtin-without-call changes.

[^as-type]: For `memcpy held;`, importing `string.h` turns the error into `'memcpy' is not a type`, so the note's line would not fix the code.

[^spelling]: A feature macro can hide a C library function in its own header: glibc's headers declare some functions only under `_DEFAULT_SOURCE`, `_GNU_SOURCE` or a POSIX level. clang's note still names that header, since its table does not depend on what the header declares. If a header line of the module's C file already names the header, the note's line would change nothing, so the note is left out and the error stands alone, which is true. The comparison is by spelling, the header as the `import c` line writes it, which is what the note tells the user to write. A header reached only through another header, or spelled another way, as `./string.h`, is not seen; Cove would have to resolve each spelling to a file as clang does to see it. That case needs a hidden library function besides, so it is recorded as a known gap. The new test pins the spelling rule with a `ctype.h` of its own that declares nothing.

[^local-header]: Checked on 2026-12-21 with the release build of `feature/vector-typedef-hover`: with a `ctype.h` beside `main.cove` that declares nothing, `cove emit main.cove` reports `'isalpha' is not declared`, so the module's line reads the local header, and nothing else in the run changes. `ctype.h` is used because clang 20 counts `isalpha` among its library builtins under `-std=c2x`, with `<ctype.h>` as its header, and Cove's prelude does not include it.

## Implementation Notes

- **The note is a child of the error, not the next diagnostic.** The plan's `read_answer` lines take the note as the top-level diagnostic right after the problem's (`noted`). With clang 20's libclang the unit lists only the error; the note `include the header <string.h> or explicitly provide a declaration for 'memcpy'` is its child, from `clang_getChildDiagnostics` (`c-index-test` prints children too, which is how footnote libclang-note read it as its own diagnostic). Built as planned, the test's note was missing and the cache held empty `note` lines. `read_answer` now reads the first child of the problem's diagnostic, `clang_getDiagnosticInSet(notes, 0)`, which is null when there is none, and disposes it; the children of a diagnostic are its notes, so the severity test is dropped. Checked with a small libclang program under ASan: null past the end, `clang_disposeDiagnostic(nullptr)` safe, no leak. Four lines where the plan had three; the `MacroAnswer::note` and `read_answer` doc comments, `ARCHITECTURE.md` item 6 and the ssot's plan choice say "the first note libclang attaches to" the error instead of "the note right after" it.
- The note's message in `report_unknown` takes three lines, not the two the plan shows, to stay within 120 columns.
- The plan-choice bullet in `.agents/ssot/checked-names.md` cites the plan as `plans/implemented/library-function-header-note.md`, as the plan ends there and the bullet before it cites `plans/implemented/builtin-without-call.md`.
- The cache check of Verification is done by hand and now also by `tests/project/test_c_probe.sh` (audit round 1): its program calls `memcpy` without `string.h` on a line that was blank, so no other expected line moves, and its `check` keeps `note:` lines, so the second check, which reads the caches and must write neither, has to give the header note back from the `note` line. The invariant it pins: the answers cache gives back every field `read_answer` sets, so a check from the cache reports what a fresh one does; `decoded` restores it and `probe_c_names` reads it. By hand: two `cove emit main.cove -d out` runs of the new test print the same four lines, and the cache holds `note include the header <string.h> …` twice and `<ctype.h>` twice.
- The manual VS Code step was checked through what the extension reads, not in the editor: `cove check --index` of a file with `memcpy(a, b, 1);` and no `import c` line prints the error and the note line on stderr, and `editors/vscode/check.js` (`DIAGNOSTIC`) takes each `file:line:col: note:` line as an Information diagnostic at its place.
- Follow-ups the user asked for after the run (2026-12-21): `report_names`' doc comment names its two conditions, a value use and no header line naming the header; `ARCHITECTURE.md` item 3 and the area's index line no longer read as if the note were an error or "nothing when it does" referred to the header line.
