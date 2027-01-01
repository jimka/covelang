# Sort Imports — Implementation Plan

## Overview

Cove gets a way to sort the import section of a file. In VS Code, **Organize Imports** (Shift+Alt+O) removes the unused imports and sorts the rest, and a new command, **Sort Imports**, only sorts. `cove fmt` gets two options: `--sort-imports` sorts and formats, and `--only-imports` sorts and leaves the code below alone. Plain `cove fmt` and Format Document never sort.

Today the order of module imports can change a program, so the plan first removes that meaning. [`Program::dependencies`](src/modules/module_graph.cpp#L640), [`BuildOrder::visit`](src/modules/module_graph.cpp#L526) and [`attach_entry`](src/modules/imports.cpp#L479) stop following the order of the lines and follow the modules' names. The sort itself is a text function in `src/modules/imports.cpp`. It works on what the import pre-pass reads, so it needs no parse of the code below.

**Size budget (hard, net growth).**

| Directory | Code lines | Total, with comments and blank lines |
|---|---|---|
| `src/` | 215 | 325 |
| `editors/vscode/` | 30 | 45 |

If the code goes past a budget, stop and report.[^size]

The plan is implemented on top of `feature/fmt-split-and-blank-lines`. Line numbers here are those of `main` at `1046dd4f2`. Steps marked **(check the tip)** touch what that branch changes: read its code before starting them.

---

## Decisions of the user (2027-01-01)

1. The order of module imports stops having a meaning.
2. The sorted order is five sections with one blank line between them: `std` modules, `ext` modules, other modules, `import c` lines, export lines. Each is in order, except that `import c` lines keep the order they were written in. The names inside `{ … }` are sorted too.
3. `cove fmt --sort-imports` is included and opt-in. Formatting never sorts by default.
4. The order is alphanumerical: uppercase before lowercase, and a run of digits by its value, as in `A`, `B`, `a`, `b`, `int8_t`, `int16_t`.
5. A `/* … */` comment belongs to the group of imports below it. A `//` comment belongs to the adjacent line. The style decides, not the number of lines.
6. Organize Imports removes unused imports and sorts. Sort Imports only sorts. When the program has errors, Organize Imports still sorts and removes nothing.
7. Organize Imports replaces the action "Remove all unused imports".
8. Removing an unused import also removes the `//` comment directly above it, in Organize Imports and in the quick fix for one import.
9. `lib/` is sorted in a commit of its own after the feature, with `make api-docs` run in that commit. `tests/` is left alone.
10. `cove fmt` will not remove redundant braces or reflow comments.

Everything else below is a choice of this plan and open to change.

---

## Architecture Decisions

### The order of module imports means nothing

Today that order decides four things:

| What | Where | How the order reaches it |
|---|---|---|
| The order of C headers in a module's C file | `Program::c_headers` | It walks `Program::dependencies`, which lists the imports as written |
| The order of `-l` and package flags | `Program::link_items` | It walks `Program::build_order`, which `BuildOrder::visit` fills in import order |
| The order of `-I` directories | `Program::module_dirs` | A directory is appended when the first module is found in it |
| Which module `export { n };` passes on | `attach_entry` | It takes the first import list that holds `n`; two lists may hold the same C name |

The first row can change a value. This program prints 8 with a warning today, and 4 with its last two imports swapped. `wide.h` defines `WIDTH`, and `cell.h` makes `cell` a `long` if `WIDTH` is defined, else an `int`:

```cove
import std::io;
import wide;     // import c "wide.h";
import cells;    // import c "cell.h"; export c "cell.h";

int main(void) {
    io::printf("%d\n", (int)sizeof(cells::cell));
}
```

After the change, both orders print 4, because `cells` comes before `wide` by name.

The last row decides which impls an importer can call. Say `one` and `two` both pass on the C name `tag`, and only `two` passes on an impl. A module with `import one { tag }; import two { tag }; export { tag };` passes on `one`'s impls, and with the imports swapped `two`'s. After the change it always passes on `one`'s.

The rule changes in those four places and nowhere else.[^readers] A module's headers still come after those of the modules it imports. The order of `import c` lines keeps its meaning, as in C.

### The order of export lines and of listed names means nothing already

Export lines only mark which imports are passed on. The names of a list, in an import, an export or `import c "h" { __a };`, are only looked up. In both cases the order decides at most the order of messages and index lines. So sorting them changes no program.[^names]

### One function gives a module's place

`module_place(name)` returns 0 for `std::…`, 1 for `ext::…` and 2 for others, with the name. `dependencies`, `BuildOrder::visit`, `attach_entry` and the sort all compare by it. So a sorted file lists its imports in the order Cove reads their headers, and there is one order to explain.

`std` comes first, so no project header's macro reaches a system header that `std` reads. There are no `ext` modules yet; a project's own module under `ext/` counts as one.

### One comparison is used everywhere

`name_order(name)` returns a text to compare by. The names of a list, module paths and the headers of export lines all use it, and so does the order in which headers are read. The rules, from the left:

1. A run of digits compares by its value, so leading zeros do not count.
2. Other characters compare by their bytes: digits, uppercase letters, `_`, lowercase letters.
3. Names equal by both rules differ only in leading zeros. They compare by their bytes, so every pair of names has one order.

| Names | In order | Rule |
|---|---|---|
| `size_t`, `Str`, `EOF`, `FILE`, `Error` | `EOF`, `Error`, `FILE`, `Str`, `size_t` | 2 |
| `int16_t`, `int_t`, `int8_t` | `int8_t`, `int16_t`, `int_t` | 1, then 2 |
| `m10`, `m2` | `m2`, `m10` | 1 |
| `a1`, `b`, `a01` | `a01`, `a1`, `b` | 3 |
| `net::http`, `std::io`, `app`, `std::error` | `std::error`, `std::io`, blank line, `app`, `net::http` | sections, then 2 |

### How the lines are sorted

| Lines | Order |
|---|---|
| Module imports | By `module_place`. A module has one import line, so no two are equal |
| `import c "h";` | As written |
| `export a::b;` | First among the exports, by `module_place` |
| `export c "h";` | Next, by header. An export includes nothing, so its order is free |
| `export { … };` | Last, by their names after each list is sorted. Lists are not merged |

There is no blank line within the export section, nor within any other.

### How the names of a list are sorted

- An entry is compared by its text as written: `open_file as open` by `open_file`, `io::Fd` by `io::Fd`.
- Names change places, and the commas, blanks and line breaks between them stay. So a list over several lines keeps its shape, and a comma after the last name stays valid.
- `{ * }` is always the only entry.
- **A list with a comment inside it keeps its order.** Cove cannot tell whether such a comment is about one name or about the names below it. No list in `lib/` has one.

### Where comments go

A comment is a line's comment or a heading. A heading goes to the top of the section that holds the first line below it, because sorting merges the writer's groups. Several headings in one section keep their order.

| Comment | Is |
|---|---|
| `//` lines with no blank line between them and the import or export below | That line's, all of them |
| Either style after the `;` of a line, on the same source line, also if it goes on over more lines | That line's |
| `/* … */` at the start of the source line an import is on | That line's |
| `/* … */` on lines of its own | A heading |
| `//` followed by a blank line, or by a heading | A heading. The blank line stays, so that a second sort reads it alike |
| Below the last line of the section | Not moved |

Export lines follow the same rules, the first one too.

**Comments above the first import need one more rule.** Notes for maintainers stand there as `//` comments, often with no blank line below them. Cove cannot tell such a note from a comment about the first import.[^notes] So these stay at the top of the file:

- the `#!` line;
- the comment that starts the file, in either style, which is the license or a description, unless the first import is on its last source line;
- a `/** … */` comment, which may be the module doc comment;
- every `//` comment;
- anything above one of these.

A `/* … */` comment below all of these is a heading, as elsewhere.

If another import becomes the first, a blank line is put below the comments that stay, unless there is one. A `//` comment about the old first import then does not read as one about the new.

A `/** … */` comment that moves to the top of a file without a module doc comment becomes one. The documentation says so.

Two imports on one line are put on lines of their own, as `cove fmt` does after `fmt-split-and-blank-lines`.

Before and after `--only-imports`:

```text
// Notes on the file.                             // Notes on the file.
import util;
import c "b.h";                                   // Texts
/* The application */
// for its tables                                 import std::error;    // Error
import app {                                      import std::io { File, open_file as open, printf };
    two,
    one,                                          import ext::glfw;
    Two
};                                                /* The application */
// Texts                                          // for its tables
                                                  import app {
import std::io { printf, File, open_file as open };   Two,
import ext::glfw;                                     one,
import std::error;  // Error                          two
import c "a.h";                                   };
                                                  import util;
// Passed on.
                                                  import c "b.h";
export { util::util_v, app::two };                import c "a.h";
// its errors too
export std::io;                                   // Passed on.
export app;
                                                  // its errors too
                                                  export std::io;
                                                  export app;
                                                  export { app::two, util::util_v };
```

### Sorting twice gives the same text

Each part of the result is read the same way again. A heading is at the top of its section, with the line of its section below it. A line's comment is still directly above its line. A comment that reaches the top of the file is then one of those that stay there.

### The formatter lays out the sorted section

`format_module` first formats the file, unless the option is `--only-imports`. Then `sort_imports` takes the text through three steps:

1. Scan the import section and sort it.
2. Run `Formatter` on the sorted section alone, as a file without declarations. This lines up the comments of moved lines.
3. Put the result back between the text above and the code below, with one blank line before that code.

So the sorted section is laid out by the same code as every other line, and a second `cove fmt` finds nothing to change.

### The safety check covers moved words

`reads_same` stays as it is. It checks the formatted file before the sort and the section's layout after it. The sort between the two gets its own check: the tokens and comments of the section must be the same before and after, in any order (`parts_of`). If they differ, cove reports a bug in itself and leaves the file alone.

### `--only-imports` stops after the import pre-pass

It needs every import of the run to be readable and its module found, but not a program that parses. It lays out the import section and changes nothing below it. It works with `--check`, `--print`, `--libraries` and `--unsaved`, as `cove fmt` does.

### Organize Imports makes one edit

Both editor actions run `cove fmt --print FILE --only-imports --unsaved` through `format.js`, as Format Document runs cove. Organize Imports first takes the unused spans out of the text in memory, and gives cove that text. The edit replaces the document's text by cove's answer, so one undo takes both back.

| The program has | Organize Imports | Sort Imports |
|---|---|---|
| no error | removes and sorts | sorts |
| a syntax or type error below the imports | sorts, removes nothing | sorts |
| an import whose module is not found, in any file of the run | changes nothing, shows cove's first error | the same |
| nothing unused, imports in order | no edit | no edit |

Cove does not know what is unused while there is an error, and the status bar already says `Unused imports paused`. Sorting stays right without that knowledge.

The quick fix on each unused import stays.

### Removing an import removes its comments

The compiler computes what to delete today. `import_removal` in `src/sema/unused_imports.cpp` gives the span of a whole import by `statement_span`, and the index's `unused` lines carry it. The quick fix and Organize Imports both apply those spans, so the change is in `statement_span` alone.

What a line's comments are is decided in one function, `import_lines`. The sort and `statement_span` both call it.

| Removed | What happens to comments |
|---|---|
| A whole import | The `//` lines directly above it go, and so does a comment after its `;`. Today a `//` after the `;` goes, while one above it and a `/* … */` after the `;` stay |
| One name of a list, or `{ * }` | Comments above and after the import stay |
| Every name of a list, while `m::` is still used | The same: `import m { a, b };` becomes `import m;`. If nothing of `m` is used, the finding is the whole import |
| A whole import below a heading | The heading stays |
| The first import | Everything above it stays, since it may be notes for maintainers |
| One of two imports on a source line | The comment above the line goes with the first of them, the one after the last `;` with the last |

**A limit:** if the first import is removed and the next one has a `//` comment above it, that comment now stands above the first import. Organize Imports then keeps it at the top, as it does every `//` comment there. No text is lost. The documentation says so.

### The kinds of the actions

Organize Imports has the kind `source.organizeImports`, and Sort Imports `source.sortImports`. Neither kind is under the other, so Shift+Alt+O finds one action and runs it at once.[^kind]

On save, a user lists one of them in `editor.codeActionsOnSave`. Organize Imports includes the sort, so listing both does nothing more. `editor.formatOnSave` beside it works, since formatting keeps a sorted section.

---

## Public API

`src/modules/imports.h`:

```cpp
struct ImportSection {
    // …
    /** Every comment up to the first token after the section, in order, for sorted_imports. */
    std::vector<Comment> comments;
};

/**
 * A text that compares as `name` does among sorted names: by bytes, so uppercase, `_`, lowercase, but a run of digits
 * by its value, as int8_t before int16_t; names that differ only in leading zeros by bytes.
 */
std::string name_order(const std::string &name);

/**
 * Where the module `name` stands among others, in sorted imports and in the order their C headers are read: std's
 * modules (0), ext's (1), others (2), each by name_order.
 */
std::pair<int, std::string> module_place(const std::string &name);

/** Bytes `begin` to `end` of a file; moved here from sema/unused_imports.h. */
struct ByteSpan {
    uint32_t begin = 0;
    uint32_t end = 0;
};

/**
 * The bytes of each import, then of each export line, of `file` with the comments that are the line's: those after its
 * `;`, and the `//` ones directly above it, but not above the first import, where they may be about the file.
 */
std::vector<ByteSpan> import_lines(const SourceFile &file, const ImportSection &section);

/**
 * The part of a file from its first import line, or the heading above it, to its last import or export line, sorted.
 * The text starts with a line break where a blank line must be added above it.
 */
struct SortedImports {
    uint32_t begin = 0;
    uint32_t end = 0;
    std::string text;
};

/** Sort the import section `section` of `file`, which has an import. */
SortedImports sorted_imports(const SourceFile &file, const ImportSection &section);
```

`src/format/format.h`:

```cpp
/** What `cove fmt` does with import and export lines. */
enum class ImportOrder : uint8_t {
    Keep,
    Sort,  // --sort-imports: format the file, then sort them
    Only,  // --only-imports: sort them, and lay out nothing else
};

struct FormatRequest { /* … */ ImportOrder imports = ImportOrder::Keep; };

std::optional<std::string> format_module(const Module &module, ImportOrder imports);
```

`src/sema/unused_imports.h`, where the module replaces the text:

```cpp
std::vector<ByteSpan> import_removal(const Module &module, const Import &import, const std::vector<uint32_t> &entries);
```

Command line. Of the two options, the last one given wins:

```text
--sort-imports    fmt: also sort each file's imports
--only-imports    fmt: sort each file's imports and change nothing else, also where the code below them does not parse
```

---

## Internal Structure

In `src/modules/module_graph.cpp`, above `BuildOrder`, for both walks:

```cpp
/** The modules `module` imports, by module_place, so that the order of its import lines means nothing (spec 2.4). */
std::vector<Module *> imported_modules(const Module &module);
```

`Program::dependencies` collects the components of `imported_modules` for each module of the component. It then sorts them by the `module_place` of each one's first module, `build_order[k].front()->name`.[^by-name]

`name_order` replaces each run of digits by three things: a `9` for each digit after the leading zeros, a `0`, and those digits. A longer number then compares after a shorter one, with no limit on its length. The function appends a zero byte and the name itself, which decides between `a1` and `a01`.

In `src/modules/imports.cpp`, the class `ImportSorter` holds the file, the section, the end of the last line it read (`_end`) and a list of parts. A part is a line with its comments, or the headings above a line. It has a text, which ends in a line break, and a place:

```cpp
/** Where a part of the import section stands: its section, then its order there. */
using Place = std::tuple<int, int, std::string>;
```

| Part | `Place` |
|---|---|
| headings of a section | `{section, -1, ""}` |
| module import | `{module_place's number, 0, its name_order}` |
| `import c` | `{3, 0, ""}`, so that a stable sort keeps the written order |
| `export a::b` | `{4, module_place's number, its name_order}` |
| `export c "h"` | `{4, 3, name_order of the header}` |
| `export { … }` | `{4, 4, name_order of the sorted list}` |

1. `head_end(file, section)` finds the end of the comments that stay at the top. `_end` starts there.
2. `import_lines` finds the bytes of each line with its comments, for the imports and then the exports:
    - Go through the comments backwards from the line, as far as the end of the line before it, or `head_end` for the first. Take a comment that ends on the line just above and is `//`, or one that ends on the same source line.
    - Go through the comments forwards from the `;`. Take each that has only blanks before it.
3. `add(place, from, semicolon)` runs for each line:
    - Sort the names of the line's list with `with_sorted_names`. It finds the list after the line's last `"`, so a header's name is never read as one. It returns a list that holds a `/` unchanged, because only a comment puts one there.
    - What stands between `_end` and the line's bytes are headings. Add them as a part, with the line breaks below them.
4. Sort the parts with `std::ranges::stable_sort`, and join them, with `\n` more between sections.

`statement_span` takes the import's bytes from `import_lines`. If only blanks stand beside them, it widens them to whole source lines. Otherwise it adds the blanks after them.

`src/format/format.cpp` gets `parts_of` and `sort_imports`, as described above.

---

## Ordered Implementation Steps

Build with `make PROFILE=release`.

1. **Tests first.** Add `tests/run/import_order/`. Its `main.cove` imports two modules that import `wide` and `cells` in opposite orders, and prints `sizeof(cells::cell)` from each: `4` twice and no warning. Two more modules import `one { tag }` and `two { tag }` in opposite orders, with `export { tag };`. A call of an impl that only `one` passes on compiles through both. Check: the test fails today.
2. **`src/modules/imports.h`, `imports.cpp`:** add `name_order` and `module_place`. In `attach_entry`, take the import list with the first `module_place` among those that hold the name.
3. **`src/modules/module_graph.cpp`:** add `imported_modules`. Use it in `BuildOrder::visit` and `Program::dependencies`, and delete their loops over `imports.imports`. At the start of `finish_graph`, sort `program.module_dirs` by each directory's index in `program.search_dirs`. In `src/program.h`, correct the comments of `module_dirs` ("in search order") and `dependencies`. Check: step 1's test passes.
4. **Tests that relied on the order.** Six tests import conflicting headers in an order that names do not give: `tests/run/c_name_in_effect`; `c_name_in_effect`, `c_name_replaced` and `c_name_passed_on` in `tests/diagnostics`; the modules `wide` and `w` near line 207 of `tests/project/test_index.sh`; and the modules `wide` and `narrow` near line 509 of `tests/project/test_c_header_cache.sh`.[^tested] In each, rename modules so that the one to read first sorts first: `a` beside `good` becomes `late`, for example. Where one fixture tests both orders of a pair, as `y_first.cove` does, add a module `early` that only imports the one to read first, and import `early`. Apart from names and line numbers, no expected line may change. Check: `make test ONLY='*c_name* project/test_index project/test_c_header_cache'`.
5. **Test of the `-I` order.** In a new `tests/project/test_import_order.sh`, put a `size.h` with another `SIZE` in each of two `COVE_PATH` directories, with one module in each. A program that imports both modules and `size.h` gives the first directory's `SIZE` in either import order.
6. **Tests of the sort (check the tip).** Add the cases of `## Expected Behaviour` to `tests/project/test_fmt.sh`. Each case is sorted a second time, and the text must not change.
7. **`src/modules/imports.h`, `imports.cpp`:** give `ImportScanner` a member `LexRecords _records`, declared before `_lexer`, and pass it to the lexer. At the end of `scan`, move its comments into `ImportSection::comments`. Add `ByteSpan`, `head_end`, `import_lines`, `with_sorted_names`, `ImportSorter` and `sorted_imports`. A comment belongs to the nearest `;` before it, so handle two imports on one line with a comment after the second.
8. **`src/format/format.h`, `format.cpp` (check the tip):** add `ImportOrder`, the field of `FormatRequest`, `parts_of` and `sort_imports`, and give `format_module` its second parameter. `sort_imports` runs `Formatter` on a `Module` that has only a file and its `imports`, without token marks. Confirm three things on the tip:
    - Such a module still formats: the branch splits items by marks, and here each line already stands alone.
    - Its new `end_item` adds no blank line between imports of several lines.
    - Its blank line before the first export line, above that line's comments, is where the sort puts it.
9. **`src/main.cpp` (check the tip for the help text):** add the two options before `--libraries`. In `generate_program`, after the block of `deps` near line 1355, let `Only` set `program.formatted` and return `format_program`. In `run_program`, give `Only` its own note: `cove: note: no imports are sorted: cove fmt --only-imports needs every import read and its module found`. Check: step 6's tests pass.
10. **`src/sema/unused_imports.h`, `unused_imports.cpp`, `index.cpp`:** write the tests first. In `tests/project/test_vscode.sh`, near line 3800, the row `import geo; /* shapes */` now gives an empty section, and the rows of `## Expected Behaviour` are added. In `tests/project/test_index.sh`, near line 806, add an `unused` line whose span starts at the comment. Then make `import_removal` take the module, and `statement_span` use `import_lines`. In `Indexer::unused_lines`, pass `*unused[0].module`, because `_module` is not set there. Check: both tests pass.
11. **`editors/vscode/format.js`:** split `format(document)` into `format(document)` and `layOut(document, given, options, name)`. `given` is the text cove reads, and `name` is the command as messages name it. Export `layOut`. The message for status 2 now says that cove is older than the extension.
12. **`editors/vscode/imports.js`, `package.json`:** replace the action "Remove all unused imports" by "Organize imports" and "Sort imports", both always offered. Neither has an edit until `resolveCodeAction` runs, so offering them starts no process. Register `cove.sortImports`, which executes `editor.action.codeAction` with the kind `source.sortImports` and `apply: 'first'`. Add it as "Sort Imports" to `commands` and `commandPalette`.
13. **`tests/project/test_vscode.sh`:** change the expected actions near line 3884, and add the cases of `## Expected Behaviour`. The mock of `vscode` needs `CodeActionKind.Source` and `WorkspaceEdit.set`.
14. **Documents**, as `## Documentation Impact` lists.
15. Run `make test`, then `make test-checked` once on the stack's tip.
16. **Sort `lib/`, in a commit of its own, after the feature is done (check the tip).**
    - Put a blank line below the comment above the first export line in `lib/std/libc/limits.cove`, `lib/std/libc/stdint.cove` and `lib/std/types/integer.cove`. Each is about all the export lines, so it must be a heading.
    - Run `cove fmt --sort-imports --libraries` on `tests/std`, which reads most of `lib/`. About 60 of its 110 files change.
    - Sort the files that run does not read: target files of other architectures, portable files a target file replaces, and `std::text::simdutf`. For a target file, copy it to a scratch directory under a plain name and sort it there.
    - Break the two lists of `lib/std/types/integer.cove` again by hand: sorting makes a line in each longer than 120 characters.
    - Read every comment that counts or orders names. The one above the export list of `lib/std/io.cove` says "Importers get these six stdio.h names, io::Error, …".
    - Run `make PROFILE=release api-docs` and `make test`. About 30 files get a blank line below their notes for maintainers, because another import comes first. That moves the line numbers of the API reference.
    - Leave `tests/` as it is.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/program.h` (comments only) |
| Modify | `src/format/format.h` |
| Modify | `src/format/format.cpp` |
| Modify | `src/sema/unused_imports.h` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/main.cpp` |
| Modify | `editors/vscode/format.js` |
| Modify | `editors/vscode/imports.js` |
| Modify | `editors/vscode/package.json` |
| Create | `tests/run/import_order/` |
| Create | `tests/project/test_import_order.sh` |
| Modify | `tests/run/c_name_in_effect/` |
| Modify | `tests/diagnostics/c_name_in_effect/` |
| Modify | `tests/diagnostics/c_name_replaced/` |
| Modify | `tests/diagnostics/c_name_passed_on/` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `tests/project/test_fmt.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | the documents of `## Documentation Impact` |
| Modify | `lib/`, `docs/api/` (step 16, its own commit) |

---

## Expected Behaviour

### The order of imports

| Case | Today | After |
|---|---|---|
| `import wide; import cells;` | 8 and a warning | 4 |
| `import cells; import wide;` | 4 | 4 |
| `import c "wide.h"; import c "cell.h";` in one module | `long` | `long`: `import c` lines keep their order |
| `size.h` in two library directories, either import order | the directory of the first import | the first directory of `COVE_PATH` |
| `import two { tag }; import one { tag }; export { tag };` | passes on `two`'s impls | passes on `one`'s |

### The sort, with `--only-imports --print`

| Input | Result |
|---|---|
| the example under _Where comments go_ | its right side |
| a sorted section, or a file without imports | the same text |
| a license, a module doc comment, `// notes`, then directly `import b;` / `import a;` | the comments stay, a blank line, `a`, `b` |
| the same with `import a;` / `import b;` | the same text, no blank line added |
| `// license` / blank line / `/* Group */` / `import b;` / `import std::io;` | the license, `io`, a blank line, `/* Group */`, `b` |
| `import b;` / `// for a` / `// two` / `import a;` | both comments, `a`, `b` |
| `import b;` / `import m;` / `// Heading` / blank line / `import c;` | `// Heading`, blank line, `b`, `c`, `m` |
| `import b;` / `/* G1 */` / `import m;` / `/* G2 */` / `import a;` | `/* G1 */`, `/* G2 */`, `a`, `b`, `m` |
| `import b;` / `// one` / `/* two */` / `// three` / `import a;` | `// one`, `/* two */`, `// three`, `a`, `b` |
| `// about m` directly above the first of two exports, `export { m::x };` / `export b;` | `export b;`, `// about m`, `export { m::x };` |
| `import m { int16_t, a1, int8_t, a01, B, a, A };` | `A, B, a, a01, a1, int8_t, int16_t` |
| `import b;` / blank line / `import a;` | `a`, `b`, with no blank line between |
| `import b; import a;` on one line | two lines, `a` then `b` |
| `import b; import m; // why` / `import a;` | `a`, `b`, `import m; // why` |
| `import b; /* spans` / `lines */` / `import a;` | `import a;`, then the two lines of `b` |
| `import m { y, x, };` | `import m { x, y, };` |
| `import m { y, /* why */ x };` | the list stays as written |
| `import c "h" { __b, __a };` | `import c "h" { __a, __b };` |
| `export c "b.h";` / `export { b };` / `export m;` | `export m;`, `export c "b.h";`, `export { b };` |
| `import a; int x;` on one line | `import a;`, a blank line, `int x;` |
| a syntax error in `main` | sorted, the rest unchanged, status 0 |
| an import whose module is missing | that error and the note of step 9, status 1 |

### The options

| Command | Result |
|---|---|
| `cove fmt` | never moves an import or a name |
| `cove fmt --sort-imports` | sorted and formatted |
| then `cove fmt --check`, with either option or none | prints nothing, status 0 |
| `cove fmt --sort-imports` with a syntax error | nothing changes, and today's note |
| `cove fmt --check --only-imports` | lists the files whose import section would change, status 1 |

### Removing an unused import, by the quick fix or Organize Imports

`b` is unused, `a` is used.

| Input | After the removal |
|---|---|
| `import a;` / `// for b` / `// more` / `import b;` | `import a;` |
| `import a;` / `import b; /* e` / `f */` | `import a;` |
| `import a;` / `/* G */` / `import b;` | `import a;` / `/* G */` |
| `import a;` / `// H` / blank line / `import b;` | `import a;` / `// H` / blank line |
| `// note` / `import b;` / `import a;` | `// note` / `import a;` |
| `import a;` / `// c` / `import b { x, y };`, only `b::z` used | `import a;` / `// c` / `import b;` |
| `import z;` / `// c` / `import b; import a; // e`, `z` used | `import z;` / `import a; // e` |

### In VS Code

Tested in `test_vscode.sh`:

- the table under _Organize Imports makes one edit_, on unsaved text;
- the arguments cove gets;
- no run in a workspace that is not trusted;
- no process started by offering the actions.

Checked by hand in VS Code:

- Shift+Alt+O runs at once, without a menu;
- the palette command, and both entries under Source Action…;
- `editor.codeActionsOnSave` with either kind and with both, together with `editor.formatOnSave`.

---

## Verification

- `make test`, and `make test-checked` once on the tip.
- `grep -n 'imports.imports' src/modules/module_graph.cpp`: neither `BuildOrder::visit` nor `Program::dependencies` loops over it.
- Before step 16, sort a scratch copy of `lib/` and run std's tests on it. They pass, and `cove fmt --check --libraries` prints nothing.
- Size: `git diff --numstat` against the tip of `feature/fmt-split-and-blank-lines`, for `src` and `editors/vscode`, and the same count without comments and blank lines.
- `make docs` and `make vscode`.

---

## Documentation Impact

| Document | Change |
|---|---|
| `docs/spec/2-modules.md`, 2.2 | A bare entry that two import lists bind passes on the module that comes first in the order of 2.4 |
| `docs/spec/2-modules.md`, 2.4 | The C headers of imported modules are read `std`'s first, then `ext`'s, then the others', each by name. The order of module imports never changes a program; that of `import c` lines does |
| `docs/rationale/macros-by-place.md` | The example imports `sizes` and then `a`. Rename `a` so that its header is still read last, and say that the order is by name |
| `docs/rationale/c-headers.md` | Why the order is by name, and what it costs |
| `docs/from-c/calling-c-from-cove.md` | "One meaning per name": swapping module imports changes nothing |
| `docs/build/commands.md` | The two options, and a section Sorting imports with the order, the comparison, the comment table, what stays above the first import, and the list with a comment |
| `docs/editors/imports-and-completion.md` | "Remove all unused imports" becomes Organize Imports, which also sorts; "Removing an import does not sort the others" holds for the quick fixes only. The comments that go with a removed import, and the limit for the first import. A section Sort Imports with the `codeActionsOnSave` setting |
| `docs/build/editor-index.md` | The `unused` line: the deletion of a whole import takes its comments |
| `architecture/4-type-checker-constants-and-c-names.md` | `import_removal` uses `import_lines` |
| `docs/editors.md`, `README.md` | Sort Imports, where each lists what the extension and `cove fmt` do |
| `docs/conventions/names-and-files.md` | The sorted order is how Cove code orders its imports. Above a group of imports, `/* … */` or `//` with a blank line below is a heading, and `//` directly above a line is that line's |
| `docs/releases.md` | Code that may break: the header order, and the impls a bare export entry passes on. Tools: both commands and the options, and the comments that go with a removed import |
| `architecture/1-import-pre-pass.md`, `9-editor-support.md`, `10-formatter.md` | `imported_modules`, `name_order`, `module_place`, `module_dirs`, `attach_entry`, `import_lines`, `sorted_imports`; the two actions; `sort_imports` and `parts_of` |
| `.agents/ssot/formatting.md`, `c-headers.md`, `editor-support.md`, `unused-imports.md`, `README.md` | The user's decisions of 2027-01-01, redundant braces and comment reflow among them, and this plan's choices as plan choices |

---

## Potential Challenges

- **A program that relied on the order.** Its headers are now read in another order. Either a header no longer compiles and Cove reports it, or a name reads another declaration than its module does and Cove warns, as today (spec 2.4). Where the old order gave that warning and the new one does not, as for `cell` above, the value changes and the warning goes. The release note says so. The remedy is that a module whose header needs another module's header first imports that module.
- **A project header that defines a feature macro such as `_GNU_SOURCE`** no longer comes before `std`'s headers when its module is imported first. The release note says to give such a macro in `cflags`.
- **Static libraries of two unrelated modules** may link in another order. A module whose library needs another's imports that module, or lists both with `link`.
- **A test added since this plan was written** may rely on the old order too. The full `make test` of step 15 finds it; treat it as step 4 does.

---

## Critical Files

- `src/modules/module_graph.cpp`: `BuildOrder`, `finish_graph`, `dependencies`, `c_headers`, `link_items`.
- `src/modules/imports.cpp`: `ImportScanner`, `attach_entry`.
- `src/format/format.cpp`: `Formatter`, `reads_same`, `format_module`, `format_program`.
- `editors/vscode/imports.js` and `format.js`; `extract.js` line 48 for registering commands.
- `plans/fmt-split-and-blank-lines.md` and the code of its branch.
- `docs/spec/2-modules.md`, 2.1, 2.2 and 2.4.

---

## Non-Goals

- Sorting by default, in `cove fmt` or Format Document.
- Sorting `import c` lines.
- Merging export lists, or breaking and joining the lines of a list.
- Keeping the writer's own groups of imports.
- Changing where the import quick fixes and completion insert a line. Sort Imports puts it in place afterwards.
- A canonical order of the `#include "….cove.h"` lines in the generated C. They follow the import lines, after all C headers, and mean nothing.

---

## Notes

[^size]: A prototype of all parts was built on 2027-01-01 and thrown away. Code lines, then the total: `module_graph.cpp` 8 and 12, `imports.cpp` 135 and 193, `imports.h` 14 and 40, `format.cpp` 40 and 61, `format.h` 6 and 8, `main.cpp` 13 and 16. `unused_imports.*` shrinks by 4 and 9. That is 212 and 321 for `src/`. The comparison by number costs about 10 code lines, and the comment rules with the top of the file about 20. One `import_lines` for the sort and the removal costs about 13 over having it inside the sorter. The extension's scripts grew by 14 and 27, before `package.json`.

[^readers]: `grep -rn 'imports\.imports' src` lists the other readers. They ask whether any import matches, collect a set, choose the order or wording of messages, or write the `#include` lines of Cove's own headers, which come after every C header. In messages, the order still decides the order of module names in "ambiguous" errors, and which of two clashing declarations is called the other.

[^notes]: In `lib/`, 56 of the 108 files with imports have `//` notes directly above the first import, up to 35 lines of them. The notes of `lib/std/text/simdutf/raw.cove` are about its import lines, and those of `lib/std/fmt.cove` credit the source its code is ported from. The style and the blank lines are the same.

[^names]: Checked with the prototype on the programs of `tests/run`, `tests/diagnostics` and `tests/errors`. Reversing names and export lines gave the same generated C and messages in all 74 programs that have them. Reversing module imports gave the same C in 201 programs. In 4 more, only messages differed.

[^tested]: An earlier prototype, whose header order differed only in comparing digits by bytes, ran 1125 checks of `make test`, all but std's own runs: 1119 passed, and the 6 that failed are these. For the first five the cause was read from the output: each needs the old order. For `test_c_header_cache` it is taken from the line where the script stops.

[^kind]: VS Code applies a single matching action at once and shows a menu for several, and a kind includes its sub-kinds. This is from knowledge of VS Code, not tested here, so it is among the checks by hand. TypeScript's extension uses `source.sortImports` in the same way.

[^by-name]: Sorting by component index would be shorter, but the index depends on the program's entry file. By name, a module's header order depends only on the modules it reaches, so a library reads its headers alike in every program.

---

## Implementation Notes

- **`Program::dependencies` is a field, not a function.** `finish_graph` fills it once. `c_headers` asked the function at every step of its walk, and with the names' orders to compute each time, `cove check` of `tests/std` took about a tenth longer. With the field it takes what it took before the change. `src/backend/emit_c.cpp` reads the field too.
- **Names are found and compared by what the scanner parsed, not by the line's text.** `ImportedName` and `ExportedName` give their text and their bytes (`text`, `span`). The plan looked for the list after the line's last `"`, which misses the list of `import c "h" { __b, __a } link "m";`. Export lists compared by their raw text sorted `{ a,b }` and `{ a, c }` by their blanks, so a second sort could differ.
- **A list keeps its order if a comment stands anywhere before the line's `;`**, found among the recorded comments, not by a `/` in the text. So `with_sorted_names` is part of `ImportSorter::add`.
- **Comments at the top end at a line's end** (`head_end`). Invariant: a source line that goes on with the first import is the import's, whatever comments stand on it. Without this rule a comment before the first import on its line, beside others that stay, gave another text when sorted twice. Random import sections, sorted twice, found it.
- **`parts_of` also serves `reads_same`**, which lexed and collected the same things.
- **The code below keeps its indentation under `--only-imports`**, unless it stood on the last import's line.
- **A comment after a `;` with code after it on its last line belongs to that code** (`import_lines`). The plan gave it to the line before. Invariant: the sort, the removal and `cove fmt`'s splitting of lines agree on whose a comment is. `cove fmt` moves `/* x */` in `import b; /* x */ import a;` to the line of `a`, so the plan's rule made `--sort-imports` and `--only-imports` differ. Found by the audit, round 1.
- **End-of-line comments do not line up across the end of the import section** (`Formatter::_code`). Invariant: the layout of the code does not depend on the lines above the blank line that the sort puts there. `--sort-imports` lined up the code's first comments with the last import's and then moved the import, so `cove fmt --check` found a change. Found by the audit, round 1.
- **The modules of an import cycle are in the order of `module_place` too** (`BuildOrder::pop_component`, which compared bytes). Invariant: every order of modules that a program can notice is that of `module_place`. Found by the audit, round 1.
- **The unused spans are read when an action is resolved**, not when it is offered, so the edit fits the text at that moment.
- **The modules `early` of the changed fixtures export a function that their importers call**, or `--warn-unused-imports` would report them.
