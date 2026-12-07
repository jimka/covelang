---
depends-on: [std-string-additions]
---

# Shared sub-header visibility — Implementation Plan

## Overview

Two C headers often include the same guarded sub-header: glibc's `stdio.h` and `unistd.h` both reach clang's `__stddef_size_t.h`, and `nmmintrin.h` and `immintrin.h` both reach `emmintrin.h`. The guard makes the preprocessor enter the sub-header once, for whichever header comes first in the module's C file. Today, with transitive visibility (library modules, or `c_visibility = "transitive"`), the sub-header's names then belong only to that first header's line ([src/sema/c_headers.cpp:1058](src/sema/c_headers.cpp#L1058), `note_inclusion`). With strict visibility, a sub-header that no line makes visible is filed under that first line too ([src/sema/c_headers.cpp:1148](src/sema/c_headers.cpp#L1148)). This is the known gap of [.agents/ssot/c-headers.md:40](.agents/ssot/c-headers.md#L40). It gives two wrong diagnostics in a program that imports `std::string` and `immintrin.h` on x86-64, because `std::string::search` reads `nmmintrin.h` first:

- With transitive visibility: `'_mm_loadu_si128' is not visible here; module 'std::string::search' imports "nmmintrin.h" but does not export it: …`, although the user's own `immintrin.h` brings that name.
- With strict visibility: `… 'emmintrin.h' declares it, which 'nmmintrin.h' includes but does not make visible`, naming a header the user never imported.

The fix gives a file's names to every header line whose header reaches it, counting every `#include` directive, also one an include guard skips. libclang's preprocessing record reports those directives, and the strict reading already walks them ([src/sema/c_headers.cpp:1414](src/sema/c_headers.cpp#L1414), `attribute_files_strictly`). The change lives in `src/sema/c_headers.cpp`: the reader walks every line's reach in both modes, files a hidden name under every line that reaches it, and `find_in_c_file` looks at the module's own lines first. Then the workaround `import c "nmmintrin.h";` in `lib/std/text/utf8/scan.x86_64.cove` goes, the gap line is rewritten, the spec's transitive rule loses its exception, and two diagnostics tests pin the new answers.

**Budget: at most 50 added code lines in `src/`** (neither blank nor comment; lines holding only a brace count), **at most 25 removed, and at most 90 added lines in all.** A prototype of the design came to 41 added and 19 removed code lines, before doc comments and the shared `own_import` helper. It passed all 117 diagnostics tests unchanged, and `test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh` and `test_module_c_files.sh`. With the workaround removed from `scan.x86_64.cove`, `tests/std` checked without a warning and `std_sse_headers` printed nothing. A cold check took the same CPU time as before; the header cache grew 8 to 9%, and a warm check of `tests/std`, which reads every std module, 6% (0.52 to 0.55 s).[^timing]

glibc's `off_t`, which the brief counted with `size_t`, does not come through a shared sub-header but through a declaration each header repeats under its own `#if`. This plan does not close that case; it is recorded as the rewritten gap and asked as Question 1.

---

## Decisions Made by the User

1. Close this gap now with the fix the gap line names: record each header line's `#include` directives, guarded ones included, and give a shared sub-header's names to every line that includes it. The other choices offered were to accept the gap, or to keep `pshufb` and `pcmpestri` out of `std::string`.
2. Diagnostics are exact or say they cannot tell (CLAUDE.md, 2026-11-30); missing information is made available, with simple holistic code.
3. The decisions of [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md) stand: strict visibility in the source root, transitive for library modules, a module's headers private to it, `export c` passes one on.

---

## Architecture Decisions

### Every line that reaches a file gets its names, in both modes

A declaration belongs to every header line whose header reaches its file through the include graph. Every `#include` directive counts, also one an include guard skips. A line makes the file visible when it reaches it:

- with transitive visibility, through any files;
- with strict visibility, through private files only (`is_private`), as today.

The precedent is `HeaderReader::attribute_files_strictly` ([src/sema/c_headers.cpp:1414](src/sema/c_headers.cpp#L1414)), which already walks `include_graph`'s directives per line for strict visibility, and `read_reliance` ([src/sema/c_headers.cpp:1482](src/sema/c_headers.cpp#L1482)), which walks a line's whole reach the same way. The walk becomes one function, `attribute_files`, that takes the step rule as a parameter. Transitive visibility uses it with "follow every include", so the two modes differ only in that rule.[^include-record]

| Module's C file (in order) | File | Lines that reach it | Transitive: in `names` of | Strict: in `names` of | Strict: in `hidden` of |
|---|---|---|---|---|---|
| `nmmintrin.h` (std::string::search), `immintrin.h` (main) | `emmintrin.h` | both | both | neither | both |
| `stdio.h` (lower), `unistd.h` (main) | `__stddef_size_t.h` | both | both | neither | both |
| `outer.h` (mid), `inner.h` (main) | `inner.h` | both | both | `inner.h`'s only | `outer.h`'s |

Before this change, the first two rows gave each name to the first line only: in `names` with transitive visibility, in `hidden` with strict.

### A hidden name is filed under every line that reaches its file without making it visible

`Context::hidden` holds, per header line, the names of the files that line reaches but does not make visible. Today it holds a name only under the line that first brought its file, and only when no line makes the file visible. Now it holds a name under each such line, whether or not another line makes the file visible. This only happens with strict visibility. With transitive visibility a line that reaches a file makes it visible, so `hidden` stays empty.[^hidden-per-line]

### `find_in_c_file` looks at the module's own lines first

`find_in_c_file` ([src/sema/c_headers.cpp:3634](src/sema/c_headers.cpp#L3634)) is the one lookup of where a module's C file declares a name. It now searches the module's own header lines first, then the others. Within each group it keeps today's order: `names` before `hidden`, lines in C-file order. A line is the module's own when the module has an `import c` line for its header, also when a module below imports the same header and owns the C file's line. That is the rule `read_exports` already uses ([src/sema/c_headers.cpp:2314](src/sema/c_headers.cpp#L2314)), so both call one new helper, `own_import`.

This one rule fixes both strict-mode answers that read the line:

| Name | Module's lines that reach its file | Warning names (before → after) | `warn_unused_imports` marks (before → after) |
|---|---|---|---|
| `_mm_loadu_si128` in main (strict) | `nmmintrin.h` (search), `immintrin.h` (own) | `'nmmintrin.h' includes` → `'immintrin.h' includes` | imports reaching `std::string::search` → none |
| `shared_value` in pick (strict) | `lower.h` (lower), `own.h` (own) | `'lower.h' includes` → `'own.h' includes` | `import lower` → none, so `lower` is reported unused |
| `deep_value` in c_header_strict's main | `outer.h` (mid) only | unchanged | unchanged |

The unused-imports change is correct: removing `import lower` does not drop `shared_value` from pick's C file, since pick's own `own.h` includes `shared.h`.[^unused-exact]

### Names starting with `__` keep the line that first brought their file

A reserved name such as `__off_t` or `__m128i` is still filed under the first line only (`_lines_of`), in both modes, as today. No module sees an unlisted `__` name, and `drop_unlisted` looks a listed one up in every line's names merged ([src/sema/c_headers.cpp:2214](src/sema/c_headers.cpp#L2214)), so copying these names to more lines would change no visibility answer; it would change `warn_unused_imports`' answer, which this plan leaves as a recorded gap (Implementation Notes).[^reserved-first]

### The header cache keeps its format and needs no version change

A cache section already writes every entry by its index, `names` then `hidden` (`context_section`), so more lines per name only add `typedef`, `value`, `macro` and `ctag` lines of the existing form. The cache key holds the digest of the `cove` executable (`reader_identity`), so the first run of the new compiler reads every C file again instead of reading sections the old one wrote.

### `std::text::utf8::scan` drops its `import c "nmmintrin.h";`

With the fix, `scan.x86_64.cove`'s own `immintrin.h` line makes the SSE to SSE4.2 names visible, however `std::string::search`'s `nmmintrin.h` comes first. The import and its two-line comment are removed ([lib/std/text/utf8/scan.x86_64.cove:17](lib/std/text/utf8/scan.x86_64.cove#L17)). `tests/diagnostics/std_sse_headers` and `std_sse_headers_c_names` keep their empty expectations and so check this.

### A declaration that a header's own `#if` skips stays a known gap

glibc declares `off_t` and `ssize_t` in several headers (`stdio.h`, `unistd.h`, `sys/types.h`, …), each copy under `#ifndef __off_t_defined`. The first header read declares it; the later ones skip their copy. No `#include` links `unistd.h` to `stdio.h`'s declaration, so the include record cannot give `off_t` to a `unistd.h` line read after a module below read `stdio.h`. The warning that names that module stays, in both modes, and the gap line is rewritten to describe this case instead of the shared sub-header. Whether to close it, and how, is a question for the user (Questions for the User).[^off-t]

---

## Internal Structure

`HeaderReader`'s members ([src/sema/c_headers.cpp:510](src/sema/c_headers.cpp#L510)): `_lines_of` stays. `_private_lines_of` is replaced by two maps of the same type:

```cpp
FileLines _lines_of;           // each file of the unit: the entry of the line whose `#include` first brought it
FileLines _reaching_lines_of;  // each file: the lines whose header reaches it, every `#include` counting
FileLines _visible_lines_of;   // each file: the lines that make it visible, transitive: _reaching_lines_of
```

The walk, generalized from `attribute_files_strictly` (its body stays; `_private_lines_of[file]` becomes `out[file]`, `is_private(...)` becomes `follows(...)`):

```cpp
/**
 * Give each file of the parse, in `out`, the lines of `lines` whose header reaches it through the includes `follows`
 * accepts, `follows(file, header)`. Every `#include` counts, also one a guard skips, so the order of the lines does
 * not matter.
 */
template <typename Follows>
void HeaderReader::attribute_files(IncludeGraph &includes, const std::vector<CHeaderLine> &lines, Follows follows,
                                   FileLines &out);
```

In `parse` ([src/sema/c_headers.cpp:2458](src/sema/c_headers.cpp#L2458)), replacing the `if (strict) { attribute_files_strictly(...); }` block:

```cpp
attribute_files(includes, lines, [](CXFile, const std::string &) { return true; }, _reaching_lines_of);

if (strict) {
    attribute_files(includes, lines, is_private, _visible_lines_of);
} else {
    _visible_lines_of = _reaching_lines_of;
}
```

`entries_of` ([src/sema/c_headers.cpp:1132](src/sema/c_headers.cpp#L1132)) becomes:

```cpp
std::vector<CDeclarations *> HeaderReader::entries_of(CXFile file, const std::string &name) {
    auto first = _lines_of.find(file);

    if ((file != nullptr && file == _own_file) || (first != _lines_of.end() && first->second.front() >= _headers)) {
        return {&_out->names.at(_headers + COMMAND_LINE)};  // the `-D` and `-include` flags', above the headers
    }

    if (first == _lines_of.end()) {
        return {};
    }

    // (keep today's comment on reserved names)
    if (name.starts_with("__")) {
        return {&_out->names.at(first->second.front())};
    }

    const std::vector<size_t> &visible = lines_in(_visible_lines_of, file);
    std::vector<CDeclarations *> entries;

    for (size_t line : visible) {
        entries.push_back(&_out->names.at(line));
    }

    for (size_t line : lines_in(_reaching_lines_of, file)) {
        if (std::ranges::count(visible, line) == 0) {
            entries.push_back(&_out->hidden.at(line));  // strict visibility: it reaches the file, hiding it
        }
    }

    return entries;
}
```

`lines_in(map, file)` is a file-local function in the first anonymous namespace, next to `FileLines` ([src/sema/c_headers.cpp:257](src/sema/c_headers.cpp#L257)): the file's lines, or a reference to a `static const` empty vector. Every file `_lines_of` gives a header line is reached by that line's walk, as the walk starts at the header the line includes, so no fallback to the first line is needed.

`own_import`, a file-local function in the second anonymous namespace, above `read_exports`:

```cpp
/**
 * The import of `module` whose header is `line`'s, which makes the line the module's own also where a module below
 * imports the same header and owns the C file's line; null for none (spec 2.4).
 */
const Import *own_import(const Module &module, const CHeaderLine &line);
```

`read_exports`'s loop ([src/sema/c_headers.cpp:2315](src/sema/c_headers.cpp#L2315)) calls it in place of its `is_own` lambda and `find_if`. `find_in_c_file` wraps its two loops in `for (bool own : {true, false})` and skips a line unless `(own_import(module, module.c_file_lines[i]) != nullptr) == own`.

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.cpp`, the walk.** Rename `attribute_files_strictly` to the template `attribute_files` with the `follows` and `out` parameters (Internal Structure), in its declaration ([src/sema/c_headers.cpp:474](src/sema/c_headers.cpp#L474)) and definition. Replace `_private_lines_of` by `_reaching_lines_of` and `_visible_lines_of`, also in `parse`'s `clear()` calls ([src/sema/c_headers.cpp:2448](src/sema/c_headers.cpp#L2448)). Replace `parse`'s strict-only call by the block in Internal Structure. Check: `grep -n '_private_lines_of\|attribute_files_strictly' src/` prints nothing.
2. **`src/sema/c_headers.cpp`, `entries_of`.** Add `lines_in` and rewrite `entries_of` as in Internal Structure. Update the class comment of `HeaderReader` ([src/sema/c_headers.cpp:376](src/sema/c_headers.cpp#L376)): a declaration belongs to every header line whose header reaches its file, every `#include` counting, guarded ones too; with strict visibility only through private files, and the other reaching lines hold it as hidden; a `__` name to the line that first brought its file.
3. **`src/sema/c_headers.cpp`, `own_import` and `find_in_c_file`.** Add `own_import`, use it in `read_exports`, and make `find_in_c_file` search the module's own lines first (Internal Structure). Add a comment there: the module's own lines first, so a name its own header reaches is said to come from that header, and removing an import does not drop it.
4. **`src/sema/c_headers.h`.** `Context::hidden`'s comment ([src/sema/c_headers.h:174](src/sema/c_headers.h#L174)): "one per header line: what the files it reaches declare that it does not make visible (strict visibility only)". `CFileDeclaration::line`'s comment ([src/sema/c_headers.h:197](src/sema/c_headers.h#L197)): "a header line whose header reaches the declaring file, the module's own first; null for the command line". `find_in_c_file`'s comment ([src/sema/c_headers.h:201](src/sema/c_headers.h#L201), above its declaration at 205): the module's own lines first, then the others, each group `names` before `hidden`.
5. **Build and size.** `flock …/heavy.lock make` and `flock …/heavy.lock make PROFILE=release`; clang-tidy must pass. Run the size check of Verification.
6. **New diagnostics tests** `tests/diagnostics/c_header_shared_transitive/` and `tests/diagnostics/c_header_shared_strict/`, files as in Expected Behaviour. Run each from the repository root with `build/debug_checked/cove emit <dir>/main.cove -d <scratch> $(cat <dir>/flags)`, keep the lines matching `^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): `, strip the `<dir>` prefix and compare with `expected.txt`, as `tests/run.sh` does (its loop over `tests/diagnostics/*/`).
7. **Existing tests.** Run every `tests/diagnostics/*` test the same way, and `tests/project/test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh` and `test_module_c_files.sh`, as `tests/run.sh` runs them (a fresh copy of `tests/project/fixture`, `COVE` set). All must pass unchanged. A changed expectation is acceptable only where Expected Behaviour predicts it; anything else stops the implementation for review.
8. **`tests/project/test_c_visibility.sh:83-84`.** The comment's "though a, a library module, reads it as d.h's" is no longer true. Write: "here strict visibility gives sx to a's x.h line through the header's own name, not to d.h's, which reaches it first (spec 2.4)". The test's commands stay.
9. **`lib/std/text/utf8/scan.x86_64.cove`.** Delete lines 17-19, the two comment lines starting "std::string's std::string::search reads nmmintrin.h first" and `import c "nmmintrin.h";`. Check: `std_sse_headers` and `std_sse_headers_c_names` print nothing; `cd tests/std && ../../build/release/cove check --tests` prints no warning.
10. **Documents** (Documentation Impact).
11. **Timing** (Verification, item 4).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `lib/std/text/utf8/scan.x86_64.cove` |
| Create | `tests/diagnostics/c_header_shared_transitive/{main.cove, lower.cove, lower.h, own.h, shared.h, flags, expected.txt}` |
| Create | `tests/diagnostics/c_header_shared_strict/{main.cove, pick.cove, lower.cove, lower.h, own.h, shared.h, flags, expected.txt}` |
| Modify | `tests/project/test_c_visibility.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/std/libc.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

All cases are testable with `cove emit` on a diagnostics test, and the expected lines below are what the prototype printed.

**Shared fixture files**, the same in both new test directories:

- `shared.h`: `#ifndef SHARED_H` / `#define SHARED_H` / `int shared_value(void);` / `#endif`, with a first comment line saying lower.h and own.h both include it under an include guard.
- `lower.h`: `#include "shared.h"` and `int lower_value(void);`.
- `own.h`: `#include "shared.h"` and `int own_value(void);`.
- `lower.cove`: `import c "lower.h";`, `import c "stdio.h";`, no export line, and `int lower_twice() { return 2 * lower_value(); }`. Its comment: it brings shared.h, and stdio.h's `off_t`, first, and passes neither on.

**`c_header_shared_transitive`**, `flags`: `--c-visibility transitive --cflag -D_POSIX_C_SOURCE=200809L` (POSIX's `off_t` needs the feature macro under `-std=c23`).

```cove
// With transitive visibility, own.h makes shared.h's names visible and unistd.h stddef.h's, though lower's headers
// included both first (spec 2.4).
import lower;
import c "own.h";
import c "unistd.h";

int main() {
    size_t n = 0;
    off_t at = 0;  // unistd.h skips its own typedef after stdio.h's: warns (a known gap, .agents/ssot/c-headers.md)
    (void)at;

    return shared_value() + own_value() + (int)n + lower::lower_twice();
}
```

`expected.txt` (before the change, `size_t` and `shared_value` warned too, naming module `lower`):

```text
main.cove:9:5: warning: 'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: write 'import c "stdio.h";' here, or 'export c "stdio.h";' in module 'lower' (spec 2.2)
```

**`c_header_shared_strict`**, `flags`: `--warn-unused-imports`. `pick.cove`:

```cove
// Imports lower and own.h, which both reach shared.h: shared_value warns naming own.h, and the import of lower, which
// removing would not drop from this module's C, is unused (spec 2.4, warn_unused_imports).
import lower;
import c "own.h";

int pick() { return shared_value() + own_value(); }
```

`main.cove`:

```cove
// With strict visibility, a name of a public file that one of this module's headers includes warns naming that header,
// not the header of a module below that included the file first (spec 2.4).
import lower;
import pick;
import c "unistd.h";

int main() {
    size_t n = 0;  // stddef.h's, which unistd.h and lower's stdio.h include

    return (int)n + lower::lower_twice() + pick::pick();
}
```

`expected.txt`:

```text
main.cove:8:5: warning: 'size_t' is not visible here: '__stddef_size_t.h' declares it, which 'unistd.h' includes but does not make visible (spec 2.4)
pick.cove:6:21: warning: 'shared_value' is not visible here: 'shared.h' declares it, which 'own.h' includes but does not make visible (spec 2.4)
pick.cove:3:1: warning: 'lower' is imported but never used (warn_unused_imports)
```

Before the change the first two named `'stdio.h'` and `'lower.h'`, and the third line was missing. If the implementer's line or column numbers differ because a comment wraps differently, the expected file follows the test file, but the texts must be these.

**Other cases**, checked by hand in a scratch project (x86-64 only, since they import `immintrin.h`):

| Program | Visibility | Expected |
|---|---|---|
| `import std::string { Str }; import c "immintrin.h";`, calls `_mm_loadu_si128` | transitive | no warning |
| the same | strict | `'_mm_loadu_si128' is not visible here: 'emmintrin.h' declares it, which 'immintrin.h' includes but does not make visible (spec 2.4)` |
| `tests/diagnostics/std_sse_headers`, with scan's `nmmintrin.h` import gone | library | no diagnostic |

**Unchanged:** every existing `tests/diagnostics` expectation, including `c_header_strict` (`deep.h` is reached by `outer.h` only) and `module_c_visibility` (`low_part.h` is reached by `low.h` only), and `test_c_visibility.sh`'s `sx` case, which still prints `module 'a' imports "x.h" but does not export it`.

---

## Verification

1. **Size.** With `BASE` the commit the branch starts from: added code lines, `git diff BASE -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*(//|/\*|\*|$)'`, at most 50; removed code lines, `git diff BASE -- src/ | grep '^-[^-]' | grep -cvE '^-\s*(//|/\*|\*|$)'`, at most 25; all added lines, the first column of `git diff --numstat BASE -- src/` summed, at most 90.
2. **Grep.** `grep -rn '_private_lines_of\|attribute_files_strictly' src/ ARCHITECTURE.md` and `grep -n 'nmmintrin' lib/std/text/utf8/scan.x86_64.cove` print nothing.
3. **Tests.** Steps 6, 7 and 9. The full suite (`make test`) runs through the user's guard, by the user.
4. **Timing.** Release builds of `BASE` and the branch, each with its own `lib/`, the script of Addendum: Measurements, under `flock`: (a) a scratch project whose `source/main.cove` is `tests/diagnostics/std_sse_headers/main.cove`, 7 cold and 7 warm runs of `cove check`; (b) a copy of `tests/std`, 3 cold and 3 warm runs of `cove check --tests`. The branch's cold medians must be within 2% of `BASE`'s and its warm medians within 8%; a larger difference stops the implementation for review. Record the medians and the cache sizes in the plan's implementation notes.

---

## Documentation Impact

- **`docs/spec.md`, 2.4, second bullet ([docs/spec.md:118](docs/spec.md#L118)).** Replace "a header also makes visible what the headers it includes declare (`stdio.h` brings `size_t`), except what a header of a module it imports already included: this is C's meaning" with "a header also makes visible what the headers it includes declare, at any depth (`stdio.h` brings `size_t`), every `#include` counting here too, so also what a header of a module it imports included first: this is C's meaning". The rest of the sentence stays.
- **`docs/rationale.md`, C headers ([docs/rationale.md:459](docs/rationale.md#L459)).** In Why, after "`c_visibility = "transitive"` gives C's meaning back.", add: "Every `#include` counts, also one an include guard skips, so what a header makes visible does not depend on which module included a shared sub-header first." In Cost, add: "A file's names are kept once per header line that reaches it, which makes the header cache of `tests/std` 9% larger and its warm check 6% slower." with the branch's own figures from Verification item 4.
- **`docs/std/libc.md:48-50`.** The reason given for the topic rule is no longer true. Replace the bullet with "- A topic imports no other module, and `std::libc` imports no topic." (the rule is the user's decision of 2026-11-18 in `.agents/ssot/c-standard-library.md`).
- **`ARCHITECTURE.md`, step 6 ([ARCHITECTURE.md:10](ARCHITECTURE.md#L10)).** Replace the two sentences from "In a module of the source root (`Module::in_source_root`)" to "…first brought in its file (`clang_getInclusions`)" with: each file belongs to every header line whose header reaches it, counting every `#include` directive, guarded ones too (`attribute_files`, `_reaching_lines_of`, which matches an include directive's file to the unit's by `clang_getFileUniqueID`, as the two may spell one file differently, spec 2.4); in a module of the source root, unless `[build] c_visibility` or `--c-visibility` is `transitive` (`Program::strict_c_visibility`), a line makes the file visible only through private files (`is_private`: a `bits` directory, a leading `_`, the header's own name; `_visible_lines_of`), and the other lines that reach it hold its names in `Context::hidden`; names starting with `__` belong to the line whose `#include` first brought in their file (`clang_getInclusions`, `_lines_of`). In the same paragraph, change `Context::hidden`'s description ("the names of the files that line brought first but no line makes visible") to "the names of the files that line reaches but does not make visible", and `find_in_c_file`'s ("each line's names, then each line's hidden names") to "the module's own lines first (`own_import`), then the others, each group's names before its hidden names".
- **`.agents/ssot/c-headers.md`.**
    - Known gaps, line 40: replace with the macro-guard gap: "A declaration that a module's own header skips under its own `#if`, because a header of a module below declared it first, belongs to that header's line: glibc declares `off_t` and `ssize_t` in `stdio.h`, `unistd.h` and others, each under `#ifndef __off_t_defined`, so after a module below read `stdio.h`, a module's own `unistd.h` brings no `off_t`, and its use warns with the module below (`tests/diagnostics/c_header_shared_transitive`), in both visibility modes. No `#include` links the two headers, so the include record cannot tell; closing it needs a reading of what the header declares without the lines before it." Adjust it to the user's answer to the question below if they answer first.
    - Plan choices: add a bullet: "Shared sub-headers (`plans/implemented/shared-sub-header-visibility.md`, 2026-12-07): a file's declarations belong to every header line whose header reaches it, every `#include` counting, guarded ones too, in both visibility modes (`attribute_files`); with strict visibility the lines that reach it without making it visible hold them as hidden; a `__` name stays with the line that first brought its file; `find_in_c_file` looks at the module's own lines first (`own_import`), so the warning names the module's own header and `warn_unused_imports` keeps no import for such a name; the cost, a file's names kept once per line that reaches it, measured on `tests/std` as a 9% larger header cache and a 6% slower warm check, cold checks unchanged."
    - Plan choices, "A name or tag the module's C file declares but does not make visible is bound and typed, with a warning that names … the declaring file by its last path component and the header line that brings it": change "the header line that brings it" to "a header line that brings it, the module's own first".

`docs/build.md:100` ("with `"transitive"`, everything, as in C") and `docs/from-c.md:67` stay true and are not changed.

---

## Potential Challenges

- **A name disappears from every entry.** `entries_of` has no fallback, so a file that the include graph misses would lose its names, and the tests would show "not declared" errors. Do not add a fallback: find why `include_graph` misses the file (its `clang_getFileUniqueID` matching) and fix that.
- **The header cache grows.** A file's names are copied to each line that reaches it: about 18% more name records in a C file holding std's x86-64 headers, 8 to 9% more cache bytes, and a warm check of `tests/std` 6% slower (Addendum: Measurements). Verification item 4 bounds the effect. If it exceeds the bound, do not add a cache format of one record per name: report it, as that is a design change for the user.
- **`find_in_c_file` costs a little more.** It now calls `own_import`, a scan of the module's imports, per line. It runs per finding only, never in a loop over all names.

---

## Questions for the User

1. **`off_t` and `ssize_t` (the macro-guarded case).** The brief counts `off_t` with `size_t`, but glibc does not share `off_t` through a sub-header: each of `stdio.h`, `unistd.h`, `sys/types.h`, `fcntl.h`, `sys/stat.h` and `sys/mman.h` declares it under `#ifndef __off_t_defined`. In a C file where a module below read `stdio.h` first, `unistd.h` skips its own declaration, so no include record can give it `off_t`. After this plan a module that imports `unistd.h` and uses `off_t` still gets `'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: …` in both modes; the advice works, but the premise that the module's own `unistd.h` does not bring `off_t` is wrong for anyone who reads the header alone. Options:
    - (a) **Accept it as the rewritten gap line** (this plan's default, pinned by `c_header_shared_transitive`).
    - (b) **Say "cannot tell"**: when one of the module's own lines relies on the line that declares the name through a conditional directive (`Context::relies` already records a line's use of a lower line's macros, `#ifdef` and `#ifndef` included, such as `unistd.h`'s test of `stdio.h`'s `__off_t_defined`), the warning says Cove cannot tell whether the module's header would declare it. Small, but it also softens correct warnings for names that header never declares.
    - (c) **Make it exact**: read each module's own headers a second time without the lines before them, only where its lines test a lower line's macro in an `#if`, and give the names that reading declares to its own lines. Exact for headers that stand alone; a header that needs an earlier one (`jpeglib.h` needs `stdio.h`) would fail to parse, and each such module costs one more libclang parse on a cold check. A plan of its own.

    Recommendation: (a) now, and (c) as a separate plan if the warning shows up in real code. The most common case it affects is a strict or transitive module importing `unistd.h`, `sys/types.h` or `fcntl.h` after a std module that imports `stdio.h`, and then using `off_t`, `ssize_t` or `pid_t`.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader` (376-520, the class at 384), `is_private` (1043), `note_inclusion` (1058), `read_declaration` (1091), `entries_of` (1132), `include_graph` (1383), `attribute_files_strictly` (1414, the precedent), `read_reliance` (1482, the same walk over a line's whole reach), `place_macros` (1729, the other caller of `entries_of`), `drop_unlisted` (2214), `read_exports` (2286), `parse` (2415), `context_section` (2905), `find_in_c_file` (3634), `macro_at` (3663).
- [src/sema/c_headers.h](src/sema/c_headers.h): `Context` (172), `CFileDeclaration` (195), `find_in_c_file` (205).
- [src/sema/names.cpp](src/sema/names.cpp): `where_to_find` (90), which words the warning from `find_in_c_file`'s answer.
- [src/sema/unused_imports.cpp](src/sema/unused_imports.cpp): `ImportUses::c_name_use` (222), which marks imports from `find_in_c_file`'s line.
- [tests/diagnostics/c_header_strict](tests/diagnostics/c_header_strict), [tests/diagnostics/module_c_visibility](tests/diagnostics/module_c_visibility), [tests/project/test_c_visibility.sh](tests/project/test_c_visibility.sh): the existing visibility tests that must stay as they are.
- [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md), [docs/spec.md](docs/spec.md) 2.4.

---

## Non-Goals

- **`off_t`, `ssize_t` and other macro-guarded repeated declarations.** Recorded as the rewritten gap and asked as Question 1.
- **`Context::relies`.** `read_reliance` still marks the line that first brought a relied-on file, even where another line also reaches it; this plan changes no reliance and adds no test for it.
- **`warn_unused_imports` for a line a module below owns but whose header the module imports too.** `c_name_use` still compares `CHeaderLine::module` with the module, as today.
- **Strict visibility's private-file convention** (gap line 41) is unchanged.

---

## Addendum: Measurements

Release builds of `bb2092d0` (A) and of the prototype (C, with scan's `nmmintrin.h` import removed; B is the prototype with `bb2092d0`'s `lib/` through `COVE_HOME`), run on 2026-12-07 in WSL2 on a 24-thread machine, under the shared `flock`. Each run's user plus system CPU time from `/usr/bin/time -f '%U %S'`; a cold run starts with `rm -rf build`, which removes both caches, and a warm run follows it. Per run the script does `rm -rf build`, then times `cove check` twice, and prints the medians and the size of `build/*/c/cove-c-headers.cache`.

| Program | Build | Cold median, s | Warm median, s | Header cache, bytes |
|---|---|---|---|---|
| `std_sse_headers`'s `main.cove`, 7 runs, two rounds | A | 5.25, 5.31 | 0.12, 0.12 | 9,168,693 |
| | B | 5.20, 5.23 | 0.12, 0.13 | 9,925,081 |
| | C | 5.27, 5.32 | 0.13, 0.12 | 9,925,082 |
| `tests/std`, `cove check --tests`, 3 runs | A | 16.09 | 0.52 | 33,582,188 |
| | C | 15.95 | 0.55 (0.55, 0.55, 0.56; A: 0.52 three times) | 36,643,744 |

Cold checks are the same within noise: the walk over every line's reach costs about 0.1 ms in a C file of std's 21 x86-64 headers (a libclang program counting the include graph's 215 files), against a libclang parse of seconds. The extra name records, 1,947 on 10,749 in that C file, cost nothing measurable when parsed. A warm check reads them back from the cache, which is where the 6% of `tests/std` comes from; the timer's 10 ms resolution hides it for the smaller program. Wall-clock times of the smaller program were bimodal (about 3.2 or 6.0 s cold, for all three builds), so CPU time is the measure.

---

## Notes

[^include-record]: Checked with a small libclang 20 program that prints each `CXCursor_InclusionDirective` and `clang_getIncludedFile`, parsing `#include <nmmintrin.h>` then `#include <immintrin.h>`: the preprocessing record reports `immintrin.h:24 -> xmmintrin.h` and `immintrin.h:28 -> emmintrin.h` although both files were entered through `nmmintrin.h` first, and `_mm_loadu_si128`'s declaration is in `emmintrin.h`. With `stdio.h` then `unistd.h` it reports `unistd.h:226 -> stddef.h -> __stddef_size_t.h`, where `size_t` is declared, and `off_t` declared at `stdio.h:64` with no directive from `unistd.h` to it. The strict reading has relied on these directives since plan `strict-c-visibility`, which is what `c_header_strict`'s `both.cove` checks. A second per-mode rule (for example "transitive: first line, plus own lines") was not chosen: one walk with a step rule answers both modes.

[^hidden-per-line]: Filing a hidden name only under the first line, as today, is what made the strict warning name `nmmintrin.h`. Filing it under every reaching line lets `find_in_c_file` choose the module's own line. Adding hidden entries for a line even when another line makes the file visible keeps `entries_of` one rule and lets the own-first order find the module's own header in that case too.

[^unused-exact]: `ImportUses::c_name_use` ([src/sema/unused_imports.cpp:222](src/sema/unused_imports.cpp#L222)) marks the imports reaching the module that owns the line `find_in_c_file` returns (`CHeaderLine::module`), and nothing when that module is the module itself, as it is for pick's `own.h` line. Before, `pick`'s `import lower` was kept by `shared_value`, which pick's own `own.h` brings too. The prototype reported `lower` unused, as `c_header_shared_strict` pins.

[^reserved-first]: The prototype kept `__` names on the first line and passed every test, including `c_header_name_list`, whose `lw_sub.h` is a sub-header two headers share. Copying them would add the largest share of glibc's declarations to every line. It would change one answer: `warn_unused_imports` keeps the import of a module below for an unlisted `__` name that the module's own header also reaches (corrected after the audit; recorded in `.agents/ssot/unused-imports.md`).

[^off-t]: The prototype, run on `lower` importing `stdio.h` and `main` importing `unistd.h` with `-D_POSIX_C_SOURCE=200809L`, stopped warning for `size_t` in transitive mode and named `unistd.h` in strict mode, but still warned for `off_t` and `ssize_t` in both, naming module `lower`. glibc's headers: `stdio.h:62`, `unistd.h:241`, `sys/types.h:83`, `fcntl.h:54` each hold `#ifndef __off_t_defined` / `typedef __off_t off_t;`.

[^timing]: Measured with release builds of the prototype and of `bb2092d0`, user plus system CPU time; see Addendum: Measurements.

---

## Implementation Notes

- **Size.** Against `da0d0006`, by Verification item 1: 126 added and 71 removed code lines in `src/`, 189 added lines in all; net growth is 55 code lines. The user raised the code budget to about 100 added lines on 2026-12-07, when they chose the per-entry include graph after the audit's first round (below). Before that fix the branch stood at 54 added and 29 removed code lines, 83 added lines in all, against 50, 25 and 90. That overrun had three causes. Re-indenting `find_in_c_file`'s loops counts four lines on each side. The plan's comment changes on code lines count two. The dead `HeaderReader::_strict` member removed two. The fix rewrote the walks of `attribute_files` and `read_reliance`, which the count adds as new lines and removes as old ones, and that accounts for most of the 26 lines above 100; the round 2 fix added nine.
- **`_strict` removed.** The plan did not mention it. After `entries_of` stopped reading it, the member and its assignment in `parse` had no reader, so they go; `parse` still takes `strict`.
- **`find_in_c_file`'s condition.** The plan says to skip a line unless its ownership matches the group. The code tests `has(key)` first and calls `own_import` only for a line that holds the name, so the lookup scans the imports once per match, not once per line.
- **`.agents/ssot/simd-in-std.md`.** Its plan choice for `std::string::search` pointed to the C headers known gaps "for what the shared sub-headers do". The plan did not list this file, but that gap is gone, so the link now points to the C headers plan choices.
- **The gap line** follows the user's decision of 2026-12-07 (Question 1, option (a)). It is worded to stand alone, so plan `guarded-declaration-visibility` can delete it without touching anything else.
- **Before the change**, both new tests failed as Expected Behaviour predicts. `c_header_shared_transitive` also warned for `size_t` and `shared_value`, naming module `lower`. `c_header_shared_strict` named `stdio.h` and `lower.h` and did not report `lower` unused. With the `nmmintrin.h` import removed, the old compiler gave `std_sse_headers` 47 warnings; the new one gives none. All 119 diagnostics tests and the seven project tests of step 7 pass unchanged. `cove check --tests` in `tests/std` prints no warning. The hand cases of Expected Behaviour give no warning in transitive mode and the `immintrin.h` warning in strict mode.
- **Timing** (Verification item 4), release builds of `da0d0006` and the branch, each with its own `lib/`, user plus system CPU time, under the shared lock, 2026-12-07. Measured again after the audit's fixes, with base and branch alternating run by run. Each pair was checked before and after for any other worktree's `tests/run.sh`; none ran during these runs.

    | Program | Build | Cold median, s | Warm median, s | Header cache, bytes |
    |---|---|---|---|---|
    | `std_sse_headers`'s `main.cove`, 9 runs alternating | base | 5.03 | 0.12 | 9,168,692 |
    | | branch | 4.96 | 0.11 | 9,888,005 |
    | `tests/std`, `cove check --tests`, 3 runs | base | 15.26 | 0.51 | 33,582,187 |
    | | branch | 14.90 | 0.52 | 36,374,961 |

    Cold checks are the same within noise; the branch is 1.4% and 2.4% faster. The header cache of `tests/std` is 8.3% larger. Its warm check is one 10 ms tick slower, about 2%, against the 8% bound. The documents say 8% and about 2%.

    The per-file version that round 1 reviewed measured 9.1% and 5.8% (0.52 to 0.55 s); its cold checks were also within 2%. The per-entry graph files fewer names on lines that do not reach their entries, which explains the smaller figures.

- **Audit round 1, BLOCKING 1: per-entry include graph** (the user's choice (a), 2026-12-07). The include graph keyed directives by file, so a header the preprocessor enters once per `#include` gathered every entry's directives on one node. Clang's `stddef.h` and `stdarg.h` with `__need_` macros are such headers. Once every line walked every include, `stdio.h`'s line reached `ptrdiff_t`, `max_align_t`, `va_list` and the rest whenever a module below had entered `stddef.h` or `stdarg.h` in full. Transitive visibility went silent and strict visibility named the wrong header; base was right.
    - *Invariant:* a line reaches a file exactly when one of the entries its walk reaches is an entry into that file. Each entry's directives are those the preprocessor read in that entry, and a directive a guard skipped names its file's first entry.
    - *Readers:* `attribute_files`, both walks; `entries_of`, through `_reaching_lines_of` and `_visible_lines_of`; `read_reliance`, which now reads `_reaching_lines_of` and dropped its own walk.
    - *Why the readers keep working:* they all see per-file `FileLines` as before, so `entries_of`, the cache and `find_in_c_file` are unchanged.
    - *How `include_graph` matches:* `clang_getInclusions`' entries and the record's `#include` directives are both in processing order. A libclang 20 probe showed one directive per execution, a repeated `stddef.h:93` having distinct raw locations, and a `-include` flag's directive in the predefines buffer. A directive opens the next entry when its included file, its own file and its line match that entry's.
    - *Tests first:* both new tests gained a guard-less `need.h`, which `lower.h` enters with every part and `own.h` with part A only, and `lower` imports `stddef.h`. They pin the warnings for `need_b_value` and `ptrdiff_t` naming `lower`, both of which the per-file graph lost. The reviewer's stddef.h and stdarg.h reproductions and its export leak now warn naming `lower` in both modes.
- **Audit round 1, advisories.**
    - The stale `macro_at` comment is fixed.
    - The two pre-existing unused-import cases are recorded as gaps in `.agents/ssot/unused-imports.md`.
        - The `__` carve-out keeps a module below's import for an unlisted `__` name. The footnote `[^reserved-first]`, which said no answer changes, is corrected, and the C headers plan choice now excepts `__` names.
        - The reviewer's `import std::string; import c "immintrin.h";` keeps `std::string` with nothing used. With the per-entry walk in `read_reliance`, a shared sub-header alone no longer keeps an import (checked with `nmmintrin.h` against `immintrin.h`, `stddef.h` against `stdio.h`, and a guarded typedef header). A libclang probe traced the remaining case: `read_reliance` places each cursor by its file, not its entry. `stddef.h`'s entry that `string.h` opened expands `string.h`'s `__need_size_t`, and `immintrin.h`'s line reaches `stddef.h`, so it is judged to rely on `std::libc::string`'s line. The gap line records that cause and the structural fix: placing cursors in entries.
    - The strict message that now names the module's own header in place of the `export c` hint is left as the plan's own-first rule gives it.
- **Audit round 2, BLOCKING 1: a directive's entry in a header that re-enters itself.** `include_graph` gave each directive to the latest entry of its file. A guarded header that includes another header which includes it back gets a second, empty entry inside the first. Its later `#include` lines were then filed under that inner entry, which strict visibility reaches only through the other header. So `rec.h`'s private `_rec_z.h` warned as not visible.
    - *Invariant:* a directive that lies in its file's first entry belongs to that entry. Its place equals the one `clang_getLocation` gives for its file, line and column, which libclang places in the first entry. Any other directive belongs to its file's latest entry.
    - *Readers:* only the graph's owner edges, through `attribute_files`, whose walk and per-file collapse are unchanged.
    - *Remaining case:* a directive in a later entry of a file entered more than once is given to the file's latest entry. So for a header without a guard that re-enters itself in a later entry (round 3's `r4/later` layout), strict visibility can give a false "not visible" warning naming the outer header. It is recorded with the per-file collapse of declarations in `.agents/ssot/c-headers.md`, known gaps, and was left by the 2026-12-03 stopping rule (round 3, below).
    - *Tests first:* `c_header_shared_strict` gained `cycle.cove` with `rec.h`, `rec_back.h`, `_rec_z.h` (an include that opens an entry) and `_rec_zz.h` (one a guard skips, as `rec_back.h` included it first). Both warned before the fix and are silent after it.
    - *Iterator:* the owner is read as an index before `first.try_emplace`, which may rehash the map.
- **Audit round 2, advisories.**
    - The fixture comment of `user.cove` now says the warnings name module `lower` or its header `lower.h`.
    - The per-file collapse is recorded as a gap.
    - The timing was measured again after the fixes (below).
    - Not acted on:
        - The debug `assert` after the merge loop, as `c_headers.cpp` uses no asserts.
        - Merging the two `clang_getInclusions` walks.
        - An unused-import case in the transitive fixture, which `user.cove` already covers in strict mode on the same data.
- **Audit round 3 and the decision on it.**
    - *Finding (BLOCKING):* a directive that opens an entry from a later entry of its file still goes to the latest entry. In `r4/later`, `a.h` enters the guard-less private `_x.h` twice; the second entry includes the public `y.h`, which includes `_x.h` back, and then `_z.h`. Strict mode warns that `_z.h`'s `z_value` is not visible, naming `a.h`; base and transitive mode are silent. The reviewer named a fix of about six lines, giving an opening directive's parent by depth, and showed that the earlier record wrongly called the case one libclang cannot tell.
    - *Decision:* by the user's review-stopping rule of 2026-12-03, relayed by the coordinator, the fix was not applied and no round past the cap was run. A rare C layout is recorded as a one-line gap instead, and the gap line and the note above now state what Cove does.
    - *Size at the end:* 126 added and 71 removed code lines, net +55, against the raised budget of about 100 added lines.
