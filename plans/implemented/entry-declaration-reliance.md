---
depends-on: [guarded-declaration-visibility]
---

# Entry declaration reliance — Implementation Plan

## Overview

`Context::relies` tells `warn_unused_imports` which header lines of other modules a module's own header lines need. It covers a declaration their files reference, and a macro their files expand, that only another line's header brings. Two parts of it are not exact today, and both keep imports that are unused:

- **Declarations are placed by file.** `read_reliance` ([src/sema/c_headers.cpp:1690](src/sema/c_headers.cpp#L1690)) judges each declaration for every line whose header reaches the declaration's file. It should judge it only for the lines that reach the include entry the declaration lies in. An include entry is one reading of a file: the preprocessor enters a header without a working guard, as clang's `stddef.h`, once per `#include`. When such a header declares something in the entry another module's header opened, that declaration's references count today for every line that reaches the file. Plan `guarded-declaration-visibility` placed macro expansions in their entry (`IncludeGraph::expansions`); this plan places declarations the same way. This is the gap of [.agents/ssot/unused-imports.md:21](.agents/ssot/unused-imports.md#L21).
- **A guard test counts as reliance.** A module's own header may test another line's macro in an `#if`, `#ifdef`, `#ifndef` or `#elif`, as glibc's `unistd.h` tests `stdio.h`'s `__ssize_t_defined`, and then use the copy that the other header declared, `ssize_t`. Today the line relies on the other line for both, even where the header read alone declares everything it has in the C file. So a module that imports `std::io`, or any std module that reads `stdio.h`, and reads `unistd.h` itself, never hears that its `std::io` import is unused. This is the guard-reliance case the user gave a later plan of its own on 2026-12-07. Plan `guarded-declaration-visibility` left it neither fixed nor recorded, and its alone readings (`read_alone`) hold what is needed to make it exact.

The change lives in `src/sema/c_headers.cpp` only. `IncludeGraph` gains each file's entries (`opened`) and `entry_of`, which `include_graph` fills and `read_reliance` uses for declarations. `read_reliance` returns each guarded line with the reliances its alone reading may make unneeded, and a new `rely_where_needed` adds to `Context::relies` those that the alone reading does not cover. Visibility, the header cache's format and `src/sema/unused_imports.cpp` are untouched.

**Budget: at most 85 added code lines in `src/`** (neither blank nor comment; lines holding only a brace count) **and at most 140 added lines in all.** A prototype on `4fdb134f` came to 77 added and 21 removed code lines, 109 added lines in all, all in `c_headers.cpp`, before the doc-comment updates of steps 1 and 2. Its release build passed clang-tidy, all 124 diagnostics tests (the 122 existing ones and this plan's two), and the eleven project tests of Verification item 4. On `tests/std`, a cold `cove check --tests` took 17.07 s for both builds (median of five paired rounds) and a warm one 0.59 s against 0.58 s; the cache's four `crelies` lines went, and the check's one `--warn-unused-imports` finding stayed.[^timing]

---

## Decisions Made by the User

1. The unused-imports guard-reliance gap gets a later plan of its own, written after plan `guarded-declaration-visibility`'s code exists (2026-12-07). This is that plan, and it also closes the by-file gap line that plan left.
2. Accurate developer information first: diagnostics are exact or say plainly that they cannot tell; a gap that makes a tool guess is closed, not documented; simple, holistic code over a rule per case (2026-11-30, standing).
3. Minimal design with a hard size budget, and the review stopping rule: fix only wrong or misleading output on code people write, or regressions; a rare case gets a one-line gap in `.agents/ssot/` (2026-12-03, standing).
4. The visibility decisions of [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md) stand, among them that a file's declarations belong to every line whose header reaches it, every `#include` counting, guarded ones too (plan `shared-sub-header-visibility`).

---

## Architecture Decisions

### A declaration counts for the lines that reach its include entry

`read_reliance` takes a declaration's lines from `entry_lines[includes.entry_of(top)]` in place of `lines_in(_reaching_lines_of, file_of(top))`. It already takes an expansion's lines from `entry_lines[entry]` ([src/sema/c_headers.cpp:1680](src/sema/c_headers.cpp#L1680)). What the declaration references is still judged by its file (next decision).[^why-entry]

The precedent is `include_graph`'s placement of a directive or an expansion ([src/sema/c_headers.cpp:1492](src/sema/c_headers.cpp#L1492)): in its file's first entry when it lies there (`Inclusion::in_first`, an equality of locations), else in the latest entry of its file. Declarations are not in the preprocessing record, so that walk does not meet them.[^not-in-walk] `IncludeGraph::entry_of(declaration)` gives the same answer from the declaration's location:

1. A file with one entry, almost every file: that entry.
2. Else, when the declaration's location equals the location libclang gives its line and column in the file's first entry (`clang_getLocation`), the first entry, as `visit_include_directive` tests `in_first`.
3. Else the last entry of its file whose opening directive comes before the declaration, by `clang_isBeforeInTranslationUnit`: a binary search over `IncludeGraph::opened`, which lists each file's entries in the order the preprocessor opened them.
4. A file no directive opened (the in-memory file): entry 0, which no line reaches, as `_reaching_lines_of` gives such a file no line today.

| Layout | Declaration | Its lines today (by file) | Its lines after (by entry) |
|---|---|---|---|
| `lower.h` defines `NEED_X`, includes `need.h`; `own.h` includes `need.h` | `lower_t need_x(void);` in `need.h`'s first entry, under `#ifdef NEED_X` | `lower.h`'s and `own.h`'s | `lower.h`'s |
| glibc `stdio.h`, then `unistd.h` | `typedef __SIZE_TYPE__ size_t;` in `__stddef_size_t.h`'s first entry | every line reaching the file | the lines reaching that entry |
| a guarded header, entered once | any | its lines | the same lines |

### What a declaration references stays judged by its file

`rely`'s test of whether a referenced declaration lies outside a line's reach keeps reading `_reaching_lines_of` and `_lines_of` by file. That matches visibility: a line has the declarations of every file its header reaches, a guard's skip counting. So a line that reaches only a later entry of `__stddef_size_t.h`, whose guard skipped the `size_t` typedef, has `size_t` and does not rely on the line that opened the first entry.[^referenced-by-file]

### A guard test, or a reference of a copy the header has alone, waits for the alone reading

A guarded line is one whose entries test another line's macro in a conditional (`on_conditional_line`); the guarded plan reads its header alone. For such a line, two kinds of reliance can be needed only because another line came first, so `rely` files them under the line in `read_reliance`'s result (`GuardedLines`) instead of in `Context::relies`:

- a conditional's test of another line's macro, filed with an empty key;
- a reference of a declaration outside the line's reach, filed with the declaration's key (`reference_key`: `ssize_t`, `struct tm`), when the line is guarded already and the key is not empty.

After `give_alone_names`, `rely_where_needed(line, alone, waiting)` adds a waiting line to `Context::relies[line]` when the header needs it:

- always, when the header does not compile alone (`AloneRead::error`), as `first.h` with `#ifndef LOWER_H` / `#error …`;
- for a reference, when the alone reading's keys lack its key;
- for a test, when a name or tag of the line's entries, `names[line]` and `hidden[line]`, other than one starting with `__`, is not among the alone reading's keys: the line has that name only through the other lines' macros, as `extra_value` under `#ifdef LOWER_EXTRA`.

Otherwise the header, read without the other lines, declares all it has, so removing their imports takes nothing from it.[^tests-exact] A macro expanded outside a conditional, `API int foo(void);` with `#define API extern`, and any reliance of a line that is not guarded, go straight into `Context::relies`, as removing their line breaks the header.

| Header line | Waits on the other line for | Read alone | Relies on it |
|---|---|---|---|
| glibc `unistd.h` after `std::io`'s `stdio.h` | tests of `_STDIO_H`, `__ssize_t_defined`, …; references of `ssize_t` | declares all its entries hold, and `ssize_t`, `off_t` | no |
| `own.h`: `#ifndef COUNT_DEFINED` / `typedef long count_t;` / `count_t own_value(void);` | test of `COUNT_DEFINED`; reference of `count_t` | declares `count_t`, `own_value` | no |
| `needs.h`: `#ifdef LOWER_EXTRA` / `int extra_value(void);` | test of `LOWER_EXTRA` | lacks `extra_value` | yes |
| `first.h`: `#ifndef LOWER_H` / `#error …` | test of `LOWER_H` | does not compile | yes |

Every guarded line is read alone already, so this adds no parse; the comparison runs only for guarded lines of source-root modules.

### Visibility stays by file

`read_declaration` and `place_macros` keep placing names by file (`entries_of`). Placing them by entry would take `size_t` away from every line that reaches a later entry of `__stddef_size_t.h`.[^visibility-by-file] So the partial-guard gaps of both ssot files stay, reworded.

---

## Internal Structure

`IncludeGraph` ([src/sema/c_headers.cpp:258](src/sema/c_headers.cpp#L258)) gains, after `expansions`:

```cpp
std::unordered_map<CXFile, std::vector<std::pair<CXSourceLocation, size_t>>> opened;  // each file's entries, in
                                                                                      // order, by their directive

size_t entry_of(CXCursor declaration) const;
```

Its aggregate initialization in `include_graph` ([src/sema/c_headers.cpp:1487](src/sema/c_headers.cpp#L1487)) becomes `IncludeGraph graph{{_own_file}, {{}}, {}, {}};`, as clang-tidy's `missing-field-initializers` requires. `Inclusion` ([src/sema/c_headers.cpp:269](src/sema/c_headers.cpp#L269)) gains `CXSourceLocation place{};  // the directive's or the expansion's`, which `visit_include_directive` sets from the `place` it already computes ([src/sema/c_headers.cpp:1084](src/sema/c_headers.cpp#L1084)). Where `include_graph` pushes a new entry ([src/sema/c_headers.cpp:1509](src/sema/c_headers.cpp#L1509)) it adds `graph.opened[file].emplace_back(directive.place, to);`.

After `lines_in` ([src/sema/c_headers.cpp:281](src/sema/c_headers.cpp#L281)):

```cpp
/**
 * Each header line that tests another line's macro in a conditional (read_reliance): what it relies on that its header
 * read alone may not need, each line with the key the header must declare alone for it not to, empty for a test.
 */
using GuardedLines = std::map<size_t, std::vector<std::pair<uint32_t, std::string>>>;
```

`IncludeGraph::entry_of`, after `include_graph`:

```cpp
size_t IncludeGraph::entry_of(CXCursor declaration) const {
    CXSourceLocation place = clang_getCursorLocation(declaration);
    CXFile file = nullptr;
    unsigned line = 0;
    unsigned column = 0;
    clang_getExpansionLocation(place, &file, &line, &column, nullptr);
    auto found = opened.find(file);

    if (found == opened.end()) {
        return 0;
    }

    const std::vector<std::pair<CXSourceLocation, size_t>> &entries = found->second;
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(declaration);

    if (entries.size() == 1 || clang_equalLocations(place, clang_getLocation(unit, file, line, column)) != 0) {
        return entries.front().second;
    }

    auto after = std::ranges::partition_point(
        entries, [&](const auto &entry) { return clang_isBeforeInTranslationUnit(entry.first, place) != 0; });

    return after != entries.begin() ? std::prev(after)->second : entries.front().second;
}
```

`read_reliance` ([src/sema/c_headers.cpp:1639](src/sema/c_headers.cpp#L1639)) returns `GuardedLines`; its `std::set<size_t> guarded;` becomes `GuardedLines guarded;`. `rely`'s third parameter becomes `const std::string *key`: null for a reliance that never waits, empty for a conditional's test, else the referenced declaration's key. Its inner body:

```cpp
bool outside = …;  // as today
bool waits = key != nullptr && (key->empty() || guarded.contains(l));
auto *wait = outside && waits ? &guarded[l] : nullptr;

if (outside && judged(l) && wait != nullptr) {
    wait->emplace_back(static_cast<uint32_t>(k), *key);
} else if (outside && judged(l) && std::ranges::count(_out->relies[l], k) == 0) {
    _out->relies[l].push_back(static_cast<uint32_t>(k));
}
```

`&guarded[l]` makes the map hold every guarded line, of any module, as the set did, since a test always waits. The expansions loop runs before the declarations loop, so `guarded.contains(l)` is complete when references are met. After `rely`, `const std::string test;  // a conditional's test waits for every name its line's entries hold`; the expansions loop passes `on_conditional_line(unit, expansion) ? &test : nullptr`. The declarations loop ([src/sema/c_headers.cpp:1690](src/sema/c_headers.cpp#L1690)):

```cpp
for (CXCursor top : tops) {
    if (clang_isPreprocessing(clang_getCursorKind(top)) != 0) {
        continue;
    }

    const std::vector<size_t> &reaching = entry_lines.at(includes.entry_of(top));

    if (std::ranges::any_of(reaching, judged)) {
        visit_references(top, [&](CXCursor declaration) {
            std::string key = reference_key(declaration);
            rely(reaching, {file_of(declaration)}, key.empty() ? nullptr : &key);
        });
    }
}
```

`rely_where_needed`, after `read_reliance`:

```cpp
void HeaderReader::rely_where_needed(size_t line, const AloneRead &alone,
                                     const std::vector<std::pair<uint32_t, std::string>> &waiting) {
    auto lacks = [&](const auto &declared) {
        return std::ranges::any_of(declared, [&](const auto &named) {
            return !named.first.starts_with("__") && !alone.keys.contains(named.first);
        });
    };
    bool lacking = false;

    for (const CDeclarations *entry : {&_out->names.at(line), &_out->hidden.at(line)}) {
        lacking = lacking || lacks(entry->typedefs) || lacks(entry->values) || lacks(entry->macros) || lacks(entry->tags);
    }

    std::vector<uint32_t> &relies = _out->relies.at(line);

    for (const auto &[relied, key] : waiting) {
        bool needed = !alone.error.empty() || (key.empty() ? lacking : !alone.keys.contains(key));

        if (needed && std::ranges::count(relies, relied) == 0) {
            relies.push_back(relied);
        }
    }

    std::ranges::sort(relies);
}
```

`parse`'s loop ([src/sema/c_headers.cpp:2813](src/sema/c_headers.cpp#L2813)):

```cpp
for (const auto &[line, waiting] : read_reliance(unit, includes, entry_lines, lines)) {
    const AloneRead &alone = read_alone(lines[line]);
    give_alone_names(line, alone, strict);
    rely_where_needed(line, alone, waiting);
}
```

---

## Ordered Implementation Steps

1. **`IncludeGraph`, `Inclusion`, `include_graph`.** Add `opened`, `entry_of`'s declaration, `Inclusion::place` and the fourth initializer (Internal Structure); set `place` in `visit_include_directive`; record each new entry in `include_graph`; define `IncludeGraph::entry_of` after `include_graph`, with a doc comment that gives the four cases of Architecture Decisions. Add to `IncludeGraph`'s doc comment that `opened` lets `entry_of` place a declaration, which the preprocessing record does not hold. Check: `grep -n 'entry_of' src/sema/c_headers.cpp` shows the declaration, the definition and, after step 2, one use.
2. **`GuardedLines` and `read_reliance`.** Add `GuardedLines` with its doc comment after `lines_in`. Change `read_reliance`'s return type, in its declaration in `HeaderReader` ([src/sema/c_headers.cpp:515](src/sema/c_headers.cpp#L515)) too, its `guarded`, `rely`, `test`, the expansions call and the declarations loop (Internal Structure). Rewrite `rely`'s comment: what the lines `reaching` reach relies on `files`, each file outside a line's reach marking the line that brought it for a judged line; a test, or for a guarded line a reference with a key, waits in `guarded` for the alone reading (rely_where_needed). In `read_reliance`'s doc comment, "A declaration a file of the reach references" becomes "A declaration that an entry the line reaches holds references (IncludeGraph::entry_of)"; the `@returns` becomes: every header line, of any module, whose reach tests a macro of a file outside it in a conditional (on_conditional_line), which may have skipped what its header declares alone (read_alone), with what it relies on that the alone reading may make unneeded, for a line of a source-root module: those tests, and its references of declarations outside its reach, by key.
3. **`rely_where_needed` and `parse`.** Declare `void rely_where_needed(size_t line, const AloneRead &alone, const std::vector<std::pair<uint32_t, std::string>> &waiting);` after `read_reliance` in `HeaderReader`, and define it after `read_reliance` (Internal Structure) with this doc comment: add to `line`'s Context::relies each line of `waiting` that its header needs: every one where the header does not compile alone (`alone`); else a reference where the header does not declare its key alone, and a test where it does not declare every name and tag, `__` names apart, that the C file gives the line; a test that skipped only what the header declares alone, and a reference of a declaration the header has alone, take nothing from it when that line goes (spec 2.4). Write `parse`'s loop. Check: `grep -c 'rely_where_needed' src/sema/c_headers.cpp` is 3.
4. **Build and size.** `flock …/heavy.lock make` and `flock …/heavy.lock make PROFILE=release`; clang-tidy must pass in both. Run the size check of Verification.
5. **Tests** (Expected Behaviour). Change `tests/diagnostics/c_header_entry_reliance`, create `tests/diagnostics/c_header_tested_reliance`, and in `tests/project/test_c_header_cache.sh` ([tests/project/test_c_header_cache.sh:223](tests/project/test_c_header_cache.sh#L223)) copy the new test as `tested` after `guarded` and add `tested` to the `for dir in places collisions reasons guarded` loop, so its finding is checked cold and warm. Run every `tests/diagnostics/*` test as `tests/run.sh` does, and the project tests of Verification item 4.
6. **Documents** (Documentation Impact).
7. **Timing** (Verification item 5).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `tests/diagnostics/c_header_entry_reliance/{lower.h, need.h, main.cove, expected.txt}` |
| Create | `tests/diagnostics/c_header_tested_reliance/{flags, lower.h, own.h, needs.h, first.h, lower.cove, needs.cove, first.cove, main.cove, expected.txt}` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/unused-imports.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

The diagnostics cases run through `cove emit` with `--warn-unused-imports`; the expected lines are what the prototype printed, and `4fdb134f` prints none of them.

**`c_header_entry_reliance`** (changed):

- `lower.h`: `// Asks need.h for need_x, whose declaration uses lower.h's lower_t.`, `typedef int lower_t;`, `#define NEED_X`, `#include "need.h"`, `int lower_value(void);`.
- `need.h`: its comment says it declares `need_x`, which uses its includer's `lower_t`, only for an includer that defines `NEED_X` first; then `#ifdef NEED_X` / `lower_t need_x(void);` / `#endif` / `#undef NEED_X`.
- `own.h` and `lower.cove` unchanged.
- `main.cove`'s comment, three lines: `own.h`'s entry of `need.h` expands no macro of `lower.h` and declares nothing that uses `lower.h`'s names, so `own.h` does not rely on `lower.h`, and nothing else main uses comes from module lower: its import is unused (docs/build.md, warn_unused_imports). Then `import lower;`, `import c "own.h";`, a blank line, `int main() { return own_value(); }`.
- `expected.txt`: `main.cove:4:1: warning: 'lower' is imported but never used (warn_unused_imports)`.

`4fdb134f` prints nothing, as `need_x`'s reference of `lower_t` counted for `own.h`'s line by file.

**`c_header_tested_reliance`** (new, strict visibility, `flags`: `--warn-unused-imports`). Each file starts with a comment saying what it checks:

- `lower.h`: `#define LOWER_H`, `#define COUNT_DEFINED`, `typedef long count_t;`, `#define LOWER_EXTRA`, `int lower_value(void);`.
- `own.h`: `#ifndef COUNT_DEFINED` / `#define COUNT_DEFINED` / `typedef long count_t;` / `#endif`, `count_t own_value(void);`.
- `needs.h`: `#ifdef LOWER_EXTRA` / `int extra_value(void);` / `#endif`, `int needs_value(void);`.
- `first.h`: `#ifndef LOWER_H` / `#error "include lower.h first"` / `#endif`, `int first_value(void);`.
- `lower.cove`: `import c "lower.h";`, `int lower_twice() { return 2 * lower_value(); }`.
- `needs.cove`: `import lower;`, `import c "needs.h";`, `int needs_extra() { return extra_value() + needs_value(); }`.
- `first.cove`: `import lower;`, `import c "first.h";`, `int first_twice() { return 2 * first_value(); }`.
- `main.cove`:

    ```cove
    // own.h tests lower.h's COUNT_DEFINED, but read alone declares count_t and all else it gives main: nothing main uses
    // comes from module lower, so its import is unused (docs/build.md, warn_unused_imports).
    import lower;
    import needs;
    import first;
    import c "own.h";

    int main() {
        count_t n = own_value();

        return (int)n + needs::needs_extra() + first::first_twice();
    }
    ```

- `expected.txt`: `main.cove:3:1: warning: 'lower' is imported but never used (warn_unused_imports)`.

| Module | Its header | `4fdb134f` | After |
|---|---|---|---|
| `main` | `own.h`: tests and uses `count_t`, alone declares both | `import lower` kept | reported unused |
| `needs` | `needs.h`: alone lacks `extra_value` | kept | kept |
| `first` | `first.h`: does not compile alone | kept | kept |

`own.h` uses `count_t` so that the test pins both waiting kinds: with tests alone waiting, the reference of `lower.h`'s `count_t` would still keep the import.

**The most common case, by hand.** A module of the source root that imports std modules and reads a libc header itself, with `--warn-unused-imports`:

```cove
import std::io;
import std::list;
import std::string;
import c "unistd.h";

int main() {
    string::Str s = "abc";
    return (int)getpid() + (int)s.len;
}
```

| | `4fdb134f` | After |
|---|---|---|
| warnings | none: `unistd.h`'s line relies on `stdio.h`'s line, which `std::io` and `std::list` reach | `'io' is imported but never used`, `'list' is imported but never used` |
| `crelies` lines | `crelies 11 0` | none |

Removing both imports builds, with or without `-D_POSIX_C_SOURCE=200809L`. Without `import c "unistd.h"`, both builds report both imports. With `-D_POSIX_C_SOURCE=200809L`, where `stdio.h` declares `ssize_t` and `unistd.h` uses that copy, `import lower;` beside `import c "unistd.h";` in a module whose `lower` reads `stdio.h` is reported too (by `4fdb134f`: kept). A module that uses a name of `std::io` keeps its import as before.

**Unchanged:** every other `tests/diagnostics` expectation, `unused_imports` included, and `cove check --tests --warn-unused-imports` in `tests/std` reports the same one finding as `4fdb134f`, `source/hash_test.cove:8:35: warning: 'Error' is listed but never used`.

---

## Verification

1. **Size.** With `BASE` = `4fdb134f`: added code lines, `git diff BASE -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*(//|/\*|\*|$)'`, at most 85; all added lines, the first column of `git diff --numstat BASE -- src/` summed, at most 140.
2. **Grep.** `grep -c 'judges each declaration of a header by its file' .agents/ssot/unused-imports.md` prints 0.
3. **Reliance.** Release builds of `BASE` and the branch: for a cold `cove check --tests` of a copy of `tests/std` and a cold `cove emit` of each diagnostics test, compare `grep '^crelies' <cache> | sort`. The branch's lines must be a subset of `BASE`'s, the differences those of Addendum: Measurements; a new line stops the implementation for review.
4. **Tests.** Step 5, and `tests/project/test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh`, `test_module_c_files.sh`, `test_unseen_c.sh`, `test_check.sh`, `test_extract.sh` and `test_query.sh`, as `tests/run.sh` runs them (a fresh copy of `tests/project/fixture`, `COVE` set). The full suite (`make test`) runs through the user's guard, by the user.
5. **Timing.** Release builds of `BASE` and the branch, under `flock`, at least 3 paired rounds of a cold and a warm `cove check --tests` on copies of `tests/std` (the script of Addendum: Measurements). The branch's cold median must be within 2% of `BASE`'s and its warm median within one 10 ms tick, else stop for review. Record the medians in the implementation notes.

---

## Documentation Impact

- **`docs/build.md`, `warn_unused_imports` ([docs/build.md:112](docs/build.md#L112)).** After "The file's own `import c` headers count by what they rely on: a declaration or macro their files use that a header of an import brings, as `FILE` for a header that uses it without including `<stdio.h>`, uses each import reaching that header's module." add: "A header the preprocessor enters once per `#include`, as clang's `stddef.h`, counts each time by what that entry uses. What a header relies on only because another header came first counts only where it needs it: a macro it tests in an `#if`, as glibc's `unistd.h` tests `stdio.h`'s `__ssize_t_defined`, and the copy it then uses, `ssize_t`, count only where the header read alone does not compile, or lacks that copy or a name the file's C gives it. So `import std::io;` beside your own `import c "unistd.h";` is reported when nothing else uses it."
- **`ARCHITECTURE.md`, step 6 ([ARCHITECTURE.md:10](ARCHITECTURE.md#L10)).** In the `Context::relies` sentence, "a declaration a file of the reach references" becomes "a declaration that an entry of the reach holds references (`IncludeGraph::entry_of`: its file's only entry, else its first where it lies there, else the last opened before it, by `clang_isBeforeInTranslationUnit` over `IncludeGraph::opened`)". After "unused imports keeps the pairs whose relied line is another module's." add: "For a guarded line (below), a conditional's test of another line's macro, and a reference of a declaration outside its reach with a key, wait in `read_reliance`'s result (`GuardedLines`); `rely_where_needed` adds them to `Context::relies` only where the line's header does not compile alone, or its alone reading lacks the reference's key or, for a test, a name or tag of the line's `names` and `hidden`, `__` names apart."
- **`.agents/ssot/unused-imports.md`.**
    - Plan choices ([.agents/ssot/unused-imports.md:11](.agents/ssot/unused-imports.md#L11)): after "what the file's own header lines rely on (`Context::relies`: a declaration or macro their files use that a header of another module's line brings)" add "; a declaration by the include entry it lies in (`IncludeGraph::entry_of`), and for a line read alone a conditional's test, and a reference of a declaration outside its reach, only where its header read alone does not compile, or lacks the reference's key or, for a test, a name the C file gives the line (`rely_where_needed`, plan `entry-declaration-reliance`, 2026-12-08)".
    - Known gaps, line 21: replace with: "A file whose include guard does not cover all of it is entered again, and a line that reaches only a later entry has the first entry's declarations by file, as visibility gives them, but not that entry's expansions: where the first entry declares a name only under another module's macro, `#define BAR 1` before `#if BAR`, a module that uses that name is told its import of that module is unused, and removing it breaks the build (found 2026-12-08 by plan `guarded-declaration-visibility`'s audit round 2; a rare layout, left by the 2026-12-03 stopping rule)."
    - Known gaps, a new line after it: "A line read alone relies on another line for a test or a copy only where its header alone lacks a key (`rely_where_needed`): a key both declare differently, `#if BAR` / `typedef long T;` / `#else` / `typedef int T;`, is not compared, and a copy whose guard macro a third line defines is judged per import, so an import reported unused can change `T`, or break the header when removed without the other (plan `entry-declaration-reliance`; rare layouts, left by the 2026-12-03 stopping rule)."
- **`.agents/ssot/c-headers.md`.** In the "Guarded declarations" plan choice ([.agents/ssot/c-headers.md:35](.agents/ssot/c-headers.md#L35)), after "an expansion counts for the lines that reach its include entry (`IncludeGraph::expansions`)" add ", for reliance a declaration too (`IncludeGraph::entry_of`), and a test counts for unused imports only where the alone reading needs it (`rely_where_needed`, plan `entry-declaration-reliance`)". The known gap of line 42 stays, as visibility still places a declaration by its file.
- **Spec, rationale, tour, from-c, README:** none describes how unused imports judge a header's reliance.

---

## Potential Challenges

- **A declaration a macro expands.** Its location lies in the macro, so case 2 of `entry_of` never holds for it; clang orders it at its expansion point, so case 3 finds its entry.[^macro-place]
- **`entry_lines` is indexed by entry.** `entry_of` returns 0 for a file no directive opened; `entry_lines[0]`, the in-memory file's, is empty, so `.at()` does not throw and such a declaration relies on nothing, as today.
- **`rely_where_needed` runs after `give_alone_names`.** The names `give_alone_names` adds are alone keys, so the order does not change the answer; keep both in the loop that calls `read_alone`, so each header is read alone once.
- **`Context::relies` must stay sorted and unique.** `read_reliance` sorts it; `rely_where_needed` checks for the line before adding and sorts again, as the cache writes the lists in order.
- **`rely`'s `key` points at a local.** In the declarations loop, `key` lives for the call; `rely` copies `*key` into the waiting list and keeps no pointer.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `IncludeGraph` (258), `Inclusion` (269), `lines_in` (281), `AloneRead` (289), `HeaderReader`'s declarations (515-521), `reference_key` (899), `visit_references` (929), `visit_include_directive` (1078), `include_graph` (1468, the precedent for placing by entry), `attribute_files` (1533), `file_of` (1571), `on_conditional_line` (1606), `read_reliance` (1639), `give_alone_names` (2422), `read_alone` (2687), `read_alone_keys` (2720, what the alone keys hold), `parse` (2757, the loop at 2813).
- [src/sema/c_headers.h](src/sema/c_headers.h): `CDeclarations` (133-160), `Context` (172).
- [src/sema/unused_imports.cpp](src/sema/unused_imports.cpp): `relied_on` (386), which reads `Context::relies` and stays as it is.
- [plans/implemented/guarded-declaration-visibility.md](plans/implemented/guarded-declaration-visibility.md): its Implementation Notes on placing expansions in their entry and on `on_conditional_line`, and its footnote `relies-guard`, which this plan carries out.
- [tests/diagnostics/c_header_entry_reliance](tests/diagnostics/c_header_entry_reliance), [tests/diagnostics/c_header_guarded](tests/diagnostics/c_header_guarded) and [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh).

---

## Non-Goals

- **Visibility by entry.** Names stay placed by file (Architecture Decisions), so the partial-guard gaps of both ssot files stay.
- **Names starting with `__`.** They stay with the line that first brought their file ([.agents/ssot/unused-imports.md:20](.agents/ssot/unused-imports.md#L20)).[^dunder]
- **Comparing definitions.** `rely_where_needed` compares keys; a type or macro text that a test changes is a gap line (Documentation Impact).

---

## Addendum: Measurements

Release builds (`make PROFILE=release`, clang 20) of `4fdb134f` (B) and of the prototype on it (C), with the worktree's `lib/` as `COVE_HOME`, on a 24-thread x86-64 WSL2 machine under the shared build lock, 2026-12-08. User plus system CPU time of `/usr/bin/time`. Per round, B's cold run (its copy's `build` removed) and warm run, then C's, each build on a copy of `tests/std` of its own.

**`tests/std`, `cove check --tests`, five paired rounds:**

| Round | B cold | C cold | B warm | C warm |
|---|---|---|---|---|
| 1 | 17.33 s | 17.42 s | 0.60 s | 0.59 s |
| 2 | 17.07 s | 17.13 s | 0.59 s | 0.58 s |
| 3 | 17.35 s | 17.07 s | 0.59 s | 0.58 s |
| 4 | 16.95 s | 16.72 s | 0.61 s | 0.55 s |
| 5 | 16.68 s | 16.74 s | 0.57 s | 0.57 s |
| Median | 17.07 s | 17.07 s | 0.59 s | 0.58 s |

The noise between rounds is about ±0.4 s; the difference is within it. Cache: 36,382,575 bytes (B) against 36,382,519 (C). `crelies`: B has `16 7`, `17 1`, `17 6` and `17 15`, C none. `--warn-unused-imports` reports the same one finding with both.

**Diagnostics tests:** C passes all 124 (B fails only this plan's two). Their caches hold 28 `crelies` lines with B and 18 with C, all of C's among B's: lines gone in `c_header_entry_reliance` (1), `c_header_guarded` (3), `c_header_guarded_indirect` (1), `c_header_shared_strict` (2), `c_header_shared_transitive` (1), `c_header_tested_reliance` (1) and `c_tag_definitions` (1), with every other expected output unchanged.

**Size of the prototype against `4fdb134f`:** 77 added and 21 removed code lines, 109 added lines in all, before the doc-comment rewrites of steps 1 and 2. A first prototype that waited only on tests came to 64 code lines; it left the glibc case kept, through `unistd.h`'s references of `stdio.h`'s `ssize_t` under `-D_POSIX_C_SOURCE=200809L`, and waiting on references cost the other 13.

---

## Notes

[^why-entry]: The preprocessor reads a file's text once per entry, with the macros in effect then, so an entry's declarations are what that entry's text gave. A declaration in the entry another line opened is that line's reading. A line that reaches only another entry of the file did not read it and needs none of what it references. Plan `guarded-declaration-visibility` made the same argument for expansions; declarations were left by file because the walk that places expansions does not meet them.

[^not-in-walk]: libclang's `clang_visitChildren` of the translation unit visits the preprocessing record first and the declarations after it, so the order `include_graph` relies on does not hold declarations. Merging the two lists by `clang_isBeforeInTranslationUnit` was not chosen: it compares every declaration with the walk, thousands per C file, where `entry_of` compares only the declarations of a file with several entries.

[^referenced-by-file]: Judging the referenced declaration by its entry was considered and rejected. `unistd.h` uses `size_t`, whose typedef lies in the first entry of `__stddef_size_t.h`, opened by `stdio.h`'s line, so by entry `unistd.h` would rely on `stdio.h`'s module: the guard reliance this plan removes. clang's include-guard optimisation does not apply to `__stddef_size_t.h`, whose guard is `#if !defined(_SIZE_T) || (__has_feature(modules) && …)`, so every `#include` of it opens a new entry whose text the guard skips.

[^tests-exact]: Removing the imports that bring the waiting lines leaves the header to be read without their macros and declarations. Its alone reading is that reading without any other line, and its keys are what the header then declares. When they hold every key the line has in the C file, every name the module uses through the line is still declared. When they hold a reference's key, the header declares its own copy of what it uses. Where they lack one, which of the module's names would be lost is not tracked per name, so the waiting line is kept, as before this plan. The rule compares keys, not definitions, which is the gap line of Documentation Impact.

[^visibility-by-file]: Placing `read_declaration`'s names by entry would close the visibility gap of [.agents/ssot/c-headers.md:42](.agents/ssot/c-headers.md#L42). But every line that reaches a later entry of `__stddef_size_t.h` would lose `size_t`. Getting it back through alone readings would make nearly every glibc line guarded, and turn the warnings of every header that needs another one first, as `c_header_needs_first`'s `mylog.h`, into "Cove cannot tell", which that plan's audit removed. Closing the partial-guard gaps needs a way to tell a skip by the file's own guard from a skip by another line's macro, which libclang's record does not give per entry.

[^macro-place]: clang's `SourceManager::isBeforeInTranslationUnit` moves a macro location up to its expansion point and, at equal offsets, orders by file ID, so a declaration a macro made sorts right after the expansion that made it. Only a file entered again while its first entry is still open, as a guarded header that includes itself through another, could place such a declaration in the inner entry; that gives it to the inner entry's lines, which include the outer entry's, so it can only keep an import, as by file today.

[^dunder]: That gap's line says the change is "filing such names under every line that reaches their file". That is a change to `entries_of`, visibility's code, not to reliance. It enlarges every context's names and the header cache, and under strict visibility it moves a `__` name of a file that is not private into the hidden names, which `import c "h" { __foo };` lists read. It is left for a plan that measures it.

[^timing]: Release builds of `4fdb134f` and of the prototype, user plus system CPU time; see Addendum: Measurements.

---

## Implementation Notes

- **Base.** The branch starts on `906bd9e4`, plan `guarded-declaration-visibility` rebased onto std's internal-names change, whose `src/sema/c_headers.cpp` is that of `4fdb134f`; the measurements below use a release build of `906bd9e4` as `BASE`. The code follows Internal Structure as written, the prototype's diff applied, with the doc comments of steps 1 to 3 and two lines wrapped to 120 columns.
- **Budget.** The user raised the budget to about 90 added code lines in `src/` on 2026-12-09, choosing the local fix of audit round 3's first finding (below).
- **Size.** Against `906bd9e4`: 90 added and 24 removed code lines, 142 added lines in all, in `c_headers.cpp` only (budget about 90, and 140 lines in all before the raise), the fixes of audit rounds 1 and 3 below included.
- **Reliance.** All 125 diagnostics tests pass; their caches lose the same ten `crelies` lines as Addendum: Measurements lists, and gain none. A cold `cove check --tests` of `tests/std` lost `16 7`, `17 1`, `17 6` and `17 15` before audit round 1's fix and loses only `16 7` after the fixes, gaining none (`17 1` stays through `lacking`, below); `--warn-unused-imports` reports the one finding of `hash_test.cove` with both. The most common case prints both warnings and writes no `crelies` line, and the `-D_POSIX_C_SOURCE=200809L` case reports `import lower;`, which `BASE` keeps.
- **Timing.** Five paired rounds on copies of `tests/std` (std is larger than when the plan measured it): cold medians 22.38 s (`BASE`) and 22.25 s (branch), warm 0.72 s and 0.71 s; the cache shrinks from 49,430,110 to 49,430,056 bytes. After audit round 1's fix, three more paired rounds: cold medians 21.23 s and 21.29 s, warm 0.68 s and 0.69 s, the cache 49,430,082 bytes. After round 3's fix, three more: cold 21.42 s and 21.17 s, warm 0.69 s and 0.69 s, the cache 49,430,084 bytes; the follow-up round's change only drops a condition.
- **Audit round 1: a forward-declared tag.** A reference waited under a tag's key, and `rely_where_needed` dropped it when the alone reading had the key, but `declared_keys` gives a bare `struct tm;` that key too, while the C file's reference is of the definition another line brings. glibc's `wchar.h` after `stdio.h` so reported `import t;` of a module reading `time.h` unused in a module using `struct tm`'s members, and removing it left the tag incomplete. Invariant restored: a waiting reference is covered only where the alone reading declares what the C file referenced; for a tag that is its definition. `AloneRead::complete` holds each key but a tag the alone reading only declares (`declared_keys` passes whether a declaration is complete), and only `rely_where_needed`'s reference test reads it; `give_alone_names` and the test's `lacking` keep reading `keys`, so visibility does not change. `c_header_tested_reliance` gained `shape.h` and `shape.cove`, which failed before the fix. Two of `tests/std`'s four `crelies` lines, `fmt_test`'s `wchar.h` on the `stdio.h` and `time.h` lines through `struct _IO_FILE` and `struct tm`, stay as before the plan, and an unused `std::io` beside `wchar.h` is kept as before; that is the new gap line of `.agents/ssot/unused-imports.md`.
- **Audit round 3: a complete type, not a declared name.** Round 1's fix judged only a direct tag reference. A guarded typedef copy of a tag that only another line defines (`#ifndef FOO_T_DEFINED` / `typedef struct foo foo_t;`), and a tag a header declares and defines only under another line's macro (`struct shape;` / `#ifdef LOWER_EXTRA` / `struct shape { … };`), still gave a wrong unused warning, and removing the import left the type incomplete. Invariant: a waiting reference is covered only where the alone reading has its key with a complete type, for a tag or typedef, and a test only where the alone reading has every name and tag the C file gives the line, complete for a tag the C file defines. `declared_keys` calls a tag or typedef complete where `clang_Type_getSizeOf` gives its type a size by the end of the parse, void apart, which never completes; `lacking` also compares each tag of the line that the C file defines (`TagInfo::c_declared_only` false) against `AloneRead::complete`. `give_alone_names` still reads `keys`, so visibility does not change. `c_header_tested_reliance` gained `handle.h`, `polygon.h` and `cursor.h` with their modules, each failing before its fix; round 2's contrived `#ifdef`/`#else` tag keeps its import too. `c_header_entry_reliance` gained `later.h` and `later.cove`, a declaration in `need.h`'s later entry, so `entry_of`'s third case is tested: with `entry_of` returning the first entry, `later.cove`'s import of lower is reported unused. `docs/build.md` now says a type counts as lacking where the header alone leaves it incomplete.
- **Follow-up round: the test compares every tag the C file defines.** A first version compared only tags defined in a file the alone reading read, to keep `fmt_test`'s `wchar.h` from keeping a third tested line (`crelies 17 1`), as `struct tm` is incomplete alone but defined in `time.h`'s file. That deviated from the user's rule and dropped every tag another module's header defines, so a guarded `typedef struct foo *foo_p;` copy, or `extern struct foo g_foo;`, gave a wrong unused warning again; the condition is gone, `cursor.h` pins the pointer typedef, and `17 1` stays as before the plan. Every type the alone reading leaves incomplete now keeps the line's tested and referenced reliance, also one incomplete in both readings, such as an opaque typedef both headers repeat; that conservative keep is the extended gap line of `.agents/ssot/unused-imports.md`, which names the structural fix: counting a module's need of a complete C tag for the line that defines it.
- **Advisories left** (the 2026-12-03 stopping rule). `lacking` is one flag per line, so one name the alone reading lacks keeps every tested reliance of the line, which can only keep an import (in the gap line). `rely` files a waiting entry per reference without merging repeats. A waiting key starting with `__` always counts as needed, as alone keys leave `__` names out (the `__` non-goal). `rely`'s `key` has three states, null, empty and a key, which its comment explains. `rely_where_needed` also runs for guarded lines whose `waiting` is empty. `declared_keys` asks every declaration's type size, though only a tag's or typedef's is used. The trailing comment of `Inclusion::place` is not aligned with its neighbours'.
