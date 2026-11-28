---
depends-on: [cove-check, vscode-extension]
---

# Editor Index — Implementation Plan

## Overview

`cove check --index` prints, on stdout, an index of the checked program: one tab-separated line for each name written in a Cove file, with what the name is and where it is declared. The VS Code extension of `editors/vscode/` reads it and answers go to definition, hover, find all references, the document outline and semantic colours through VS Code's provider APIs. There is no language server. The index comes from the same `cove check` process that gives the diagnostics on save, and from a check the extension runs when a file of a target without an index opens.

The compiler side is a new `src/sema/index.cpp` that reads each module's arena of syntax nodes after name resolution and type checking. Smaller changes record what the index needs: where a field is declared (`Field::loc`), which field a member access or designator names (`Expr::field`, `Designator::named_field`), and where a C header declares each name (`CName::file`, `line`, `col`, `is_macro`, kept in the header cache). It also fixes the place of a one-segment import's name. The driver ([src/main.cpp](../src/main.cpp)) gains `--index`. The extension gains `editors/vscode/index.js` and small changes to `check.js`, `extension.js` and `package.json`. Unsaved text is not read: the index describes the files as saved, and the extension maps its lines onto an edited buffer.

**Size budget (hard).** `src/`: at most **290 code lines of net growth** (no blank lines or comments; the user's cap), about 278 expected, and at most 430 lines inserted in all, measured with `git diff main -- src/` after cove-check and vscode-extension have landed. JavaScript: `index.js` at most 160 code lines, `check.js` and `extension.js` at most 15 more together; `package.json` at most 4 more lines. Tests and documents are not counted. Every file in the addenda was built and run for this plan in a scratch copy of `8cd0038`: the C++ passed the clang-tidy gate and the 347 tests of `make test`, and the JavaScript ran in a private VS Code 1.144.[^prototype]

Line numbers are those of `main` at `8cd0038`; cove-check moves some in `src/main.cpp`, so steps there name the function too.

---

## Decisions Made by the User

1. Editor features come from `cove check --index`: the compiler prints an index of the checked program, and the VS Code extension reads it directly through VS Code's provider APIs. There is no language server (2026-11-26).
2. The features are go to definition, hover (type and signature), find references, the document outline (symbols), and semantic tokens over the standalone TextMate grammar (2026-11-26).
3. If other editors are wanted later, a thin LSP wrapper around the same command line is the route; it is not part of this plan (2026-11-26).

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### The index is printed after name resolution, from each module's node arenas

`generate_c` calls `write_index(program, std::cout)` right after type checking, whenever name resolution succeeded, even if type checking reported errors. `write_index` lives in a new `src/sema/index.cpp`, beside the data it prints, as `print_module_graph` ([src/modules/module_graph.cpp:498](../src/modules/module_graph.cpp#L498)) prints `cove deps`'s output beside the module graph. The stage switch follows cove-check's `check_only` parameter of `generate_c`.[^precedent]

The index reads each module's nodes with a new accessor, `Ast::all<Node>()`, which returns one of the `std::deque`s the `Ast` already owns ([src/parse/ast.h:678](../src/parse/ast.h#L678)), one node kind at a time. Reading the arenas, instead of walking the tree, is a new pattern; nothing in the compiler walks every node for an output that is not C.[^arenas]

### The format: ten tab-separated fields per line, for the whole program

| Field | Meaning |
|---|---|
| 1 role | `top`: a declaration of a module-level name or an impl's function, which an outline shows; `decl`: any other declaration (field, parameter, type parameter, local, local enum constant, a trait's function); `use`: everything else |
| 2–4 | the name's file (as diagnostics spell it), line from 1, byte column from 1 |
| 5 | the name's length in bytes |
| 6 kind | one of VS Code's semantic token types: `namespace`, `struct` (also unions), `enum`, `type` (typedefs), `typeParameter`, `interface` (traits), `function`, `method`, `variable`, `parameter`, `property` (fields), `enumMember`, `macro` |
| 7–9 | where the name is declared, the same way; a declaration's own place for a declaration; empty, `0`, `0` when unknown |
| 10 detail | for a `use`, the type of what it names in `describe_type`'s spelling (`struct Point`, `int (int)`), when known; for the `top` record of an impl's function, the impl (`Point`, `Point::Area`); else empty |

Three lines of the test's index, with `|` for each tab:

```text
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)
top|source/geo.cove|18|9|4|method|source/geo.cove|18|9|Point::Area
```

The index covers every module the check loaded, std's included, file by file in `program.modules` order and by place within a file. A place has at most one line. A reader takes the lines with ten fields and skips any other, so a later plan can add lines of another shape.[^format]

### Each place's first record wins, and the passes run in a fixed order

Records of one module are kept in a `std::map` from byte offset to line, and a second record for a place is dropped. The passes run in this order, so earlier ones win:

1. import lines: the module's name, each listed name and its `as` alias;
2. declarations: tags with bodies, fields, enumerators, traits, every `Decl`, impl heads, parameters, type parameters and their bounds;
3. calls: the callee of every call that the checker resolved to a method (`Expr::method`) or to a bound's trait (`Expr::bound_trait`);
4. type names, tag names, then every name and member expression, then designators.

| Place | Candidates | Kept | Why |
|---|---|---|---|
| `sum` in `int sum() const {` of an impl | `top` from pass 2, nothing else | `top` | |
| `area` in `geo::Area::area(&p)` | the method from pass 3 (`Expr::method`), the trait-qualified name from pass 4 | the method, pointing to `impl Area for Point`'s `area` | pass 3 runs first |
| a function's definition after its prototype | `top` pointing to the prototype (`Symbol::loc`) | that line | the definition's `Decl::sym` is the prototype's symbol |

A record is also dropped when the source at its place is not its name. That removes `self` and its type `Self`, which the parser places at the method's name ([src/parse/parse_decl.cpp:675](../src/parse/parse_decl.cpp#L675)), and anything left half-built by a function body that failed to parse under cove-check's recovery.[^guard]

### What each name points to comes from what resolution and checking recorded

The index adds no lookup of its own beyond `find_unqualified` for a qualifier and `find_trait_function` for a bound's method. The target of each name:

| Name | Recorded in | Target |
|---|---|---|
| module-level name | `NamePath::sym` | `Symbol::loc`, if the symbol has a module; no target for a symbol an impl made for a C struct, built-in type, pointer type or instance (`Symbol::module` null) |
| local, parameter, local tag, local enumerator, type parameter | `NamePath::local` | the declaration's name |
| C name | `NamePath::c_decl` | `CName::file`, `line`, `col` |
| `x.m()`, `Tr::m(p)` | `Expr::method` of the call | the impl function the call calls |
| `x.m()` on a bounded `T` | `Expr::bound_trait` of the call | the trait's declaration of `m` |
| `x.f`, `.f = …` | `Expr::field`, `Designator::named_field` (new) | `Field::loc` (new); none for a C struct's member |
| `m::`, `T::`, `Tr::` before a name | module bindings, then `find_unqualified`, then the impl of the function the name resolved to | the module's file at 1:1; the symbol; the impl's trait or type |
| an import's module name, a listed name | `Import::binding_loc`, `ModuleScope::imported` | the module's file at 1:1; the listed declaration |

| Source | Record |
|---|---|
| `p.sum()` with `impl Point { int sum() const … }` | `method`, target `sum` in the impl |
| `geo::Area::area(&p)` | `geo`: `namespace` to `geo.cove:1:1`; `Area`: `interface` to the trait; `area`: `method` to `impl Area for Point`'s `area` |
| `impl size_t { … }` | `size_t`: `struct`, no target |
| `import geo { Point as P };` | `geo`: `namespace`; `Point` and `P`: `struct` to `Point` |

A target that would be wrong is left out: a `use` with no target is better than one pointing to an impl head.[^accuracy]

### C names carry the place their header declares them

`HeaderReader::record` ([src/sema/c_headers.cpp:283](../src/sema/c_headers.cpp#L283)) stores the expansion location of each typedef, function, variable, enumeration constant and macro in the new `CName` fields `file`, `line` and `col`, and sets `is_macro` for a macro. `file` is the path as libclang names it: absolute for a system header, relative to the working directory for a quoted header found through a relative `-I`. A declaration a macro writes, as glibc writes `sqrt` through `__MATHCALL`, points to that macro's use. The header cache writes the three fields at the end of each name's line and reads them back, so a run that reads the cache gives the same index. The cache key already holds a digest of the cove executable, so caches of an older cove are not read.[^c-places]

### Hover shows the declaration's line and Cove's type spelling

The hover is the declaration's source line, as its signature, in a `cove` or `c` code block, then `Type: \`…\`` from the detail field for a use of a value: a variable, parameter, field, enumerator or macro. The type is spelled as cove's diagnostics spell it (`struct Point`, `const struct Point *`, `struct Vec<int>`). Functions and methods show only their line, which already holds the signature. The line is shown without its indentation and without a `{` that ends it.[^hover]

### Only an index after successful name resolution, and the extension keeps the last one

The compiler prints the index when `resolve_names` returned true: a type error or a syntax error inside a function body (recovered by cove-check) still gives one. Any earlier failure prints nothing: a syntax error outside a body, a failed import, a header error, or a resolution error such as `unknown module 'zz'`. `index.js` replaces a target's index only with a non-empty one, so the last good index stays until the next.[^when]

### Saved files only; no stdin, no path overrides, no change to the header cache

`cove check --index` reads the files as saved, like `cove check`. The extension does not send unsaved text, and the header cache stays the one cove-check shares with the build.[^saved]

### One process per save gives the diagnostics and the index

`checkTarget` adds `--index` to every check it runs, `runCheck` collects stdout and hands it to `index.update` when the check ends, and check.js also checks a file when it opens if its target has no index yet and no check of the target is running. Opening the first file of a project therefore indexes it without a save. `cove.checkOnSave` governs both: with it off, no check runs and the providers have no index.[^one-process]

### An edited buffer keeps the records of its unchanged first and last lines

Each index entry keeps the lines of its file as read when the index arrived. Before answering, `index.js` compares them with the document's text now: lines before the first changed line keep their numbers, lines after the last changed line move by the difference in line count, and lines in between have no records until the next index.

| Saved lines | Lines now | Saved line → line now |
|---|---|---|
| `a b c d` | `a x y c d` | 0 → 0, 1 → none, 2 → 3, 3 → 4 |
| `a b` | `a b` | 0 → 0, 1 → 1 |

Definitions in other open documents are mapped the same way; a line that falls in an edited region keeps its saved number.[^mapping]

### One index per check target, and references within one index

`index.js` keeps one index per check: `cwd` plus the check's arguments, so a project's program and its test build each have one. A document uses its own target's index when that holds its file, else any index that holds it, as a std module's file is held by the index of a project that imports it. Find all references searches the index the document's record came from.[^targets]

### The one-segment import's place is fixed

`ImportScanner::parse_module_import` sets `binding_loc` after reading the first segment, so for `import geo;` it points to the token after `geo` ([src/modules/imports.cpp:97](../src/modules/imports.cpp#L97)). The two lines swap, so `binding_loc` is the name's place for every import. No test expects the old place.[^binding]

### Tests: a project test for the index, and node tests for index.js

A new `tests/project/test_index.sh` compares the whole index of a two-module fixture with a C header against the expected lines, twice, the second time from the header cache, and checks the error cases, `--tests` and a single file. `test_vscode.sh`'s node part checks `checkTarget`'s new arguments and `index.js`'s pure functions with the `vscode` stub it already has. The providers themselves are checked by hand in VS Code.

---

## Public API

The command line (cove-check's `check`, with the new option):

```text
cove check [--tests] [--index] [--release] [--cc CMD] [--cflag FLAG] [--c-visibility V] [-Werror] [<file.cove>]
```

`--index` with any other command is a usage error, status 2: `'--index' belongs to 'cove check'`.

`src/sema/index.h` (new):

```cpp
void write_index(const Program &program, std::ostream &out);
```

`src/parse/ast.h`:

```cpp
class Ast {
public:
    template <typename Node>
    const std::deque<Node> &all() const;      // new
    // …
};

struct Designator {
    // …
    const Field *named_field = nullptr;        // new: the field a field designator names
};

struct Expr {
    // …
    const Field *field = nullptr;              // new: the field `.m` or `->m` names
};
```

`src/sema/types.h`:

```cpp
struct Field {
    std::string name;
    const SemType *type = nullptr;
    bool is_composed = false;
    Loc loc{};                                 // new: where a Cove struct declares it; no file for a C member
};
```

`src/sema/c_headers.h`:

```cpp
struct CName {
    const SemType *type = nullptr;
    bool must_use = false;
    bool noreturn = false;
    bool is_macro = false;                     // new
    std::string file{};                        // new
    unsigned line = 0;                         // new
    unsigned col = 0;                          // new
};
```

`src/main.cpp`, internal:

```cpp
struct Options {
    // …
    /** `cove check`'s --index: print the editor index on stdout after the checks. */
    bool index = false;
};

bool generate_c(cove::Program &program, const std::vector<std::string> &cflags, const std::string &c_dir,
                std::vector<std::string> &c_files, bool check_only, bool index);
```

`editors/vscode/index.js` (new):

```js
function registerIndex(context) {}       // returns { has(target), update(target, text) }
function parseIndex(cwd, text) {}        // returns Map<absolute file, { lines, records }>
function lineMapping(saved, current) {}  // returns { toCurrent(line), toSaved(line) }, -1 for an edited line
function declarationOf(lines, line) {}   // returns the hover's signature line
// module.exports = { registerIndex, parseIndex, lineMapping, declarationOf }
```

`editors/vscode/check.js` (changed signatures and exports):

```js
function registerCheckOnSave(context, index) {}
function runCheck(target, collection, checks, index) {}
// module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics, readLines }
```

---

## Implementation

The end of `generate_c`, after cove-check's version of it:

```cpp
    // Some errors, such as identifiers containing `__`, are reported without stopping their stage. `cove check` goes
    // on past a function body with a syntax error, to report the other bodies' errors too.
    bool resolved = (ok || check_only) && cove::resolve_names(program);
    ok = resolved && cove::check_types(program) && cove::error_count() == 0;

    // `cove check --index`: what resolution and type checking found, also when they reported errors.
    if (index && resolved) {
        cove::write_index(program, std::cout);
    }

    return ok && cove::emit_program(program, check_only ? "" : c_dir, c_files);
```

`HeaderReader::record` ([src/sema/c_headers.cpp:282-294](../src/sema/c_headers.cpp#L282-L294)) becomes:

```cpp
/** Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out) {
    CName *c = nullptr;

    if (kind == CXCursor_TypedefDecl) {
        c = &(out.typedefs[name] = CName{convert(clang_getTypedefDeclUnderlyingType(cursor))});
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        bool function = kind == CXCursor_FunctionDecl;
        c = &(out.values[name] = CName{convert(clang_getCursorType(cursor)), function && is_must_use(cursor),
                                       function && is_noreturn(cursor)});
    } else if (kind == CXCursor_MacroDefinition) {
        auto typed = _macro_types.find(name);
        const SemType *type = typed != _macro_types.end() ? typed->second : _types.unknown();
        c = &(out.macros[name] = CName{type, false, false, true});
    }

    if (c != nullptr) {
        CXFile file = nullptr;
        clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, &c->line, &c->col, nullptr);
        c->file = file != nullptr ? take(clang_getFileName(file)) : "";
    }
}
```

The cache reader ([src/sema/c_headers.cpp:881](../src/sema/c_headers.cpp#L881)) replaces its last line with:

```cpp
            CName &read = names[name] = CName{types.at(type), must_use != 0, noreturn != 0, word == "macro"};
            in >> read.line >> read.col;
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, read.file);
```

and the writer ([src/sema/c_headers.cpp:1009-1010](../src/sema/c_headers.cpp#L1009-L1010)) ends each name's line with the three fields:

```cpp
                    body << word << ' ' << line << ' ' << write_type(c.type, head) << ' '
                         << static_cast<int>(c.must_use) << ' ' << static_cast<int>(c.noreturn) << ' ' << name << ' '
                         << c.line << ' ' << c.col << ' ' << c.file << '\n';
```

The whole of `src/sema/index.cpp`, `index.h` and `editors/vscode/index.js` is in the addenda.

---

## Ordered Implementation Steps

1. **Test first.** Create `tests/project/test_index.sh` from [Addendum: tests/project/test_index.sh](#addendum-testsprojecttest_indexsh). Run it as in step 9. Check: it fails at its first `prints`, because `--index` is not an option yet (status 2, not a crash).

2. **C names' places.** In [src/sema/c_headers.h](../src/sema/c_headers.h), add after `bool noreturn = false;` (line 27), with a blank line before each comment:

    ```cpp
        /** A macro, which an editor colours as one (cove check --index). */
        bool is_macro = false;

        /** Where a header declares it, for cove check --index: the file as libclang names it, line and byte column. */
        std::string file{};
        unsigned line = 0;
        unsigned col = 0;
    ```

    Each new member has a default member initializer, `{}` for the string, so that the existing `CName{…}` initializers that leave them out pass the clang-tidy gate.[^tidy] In [src/sema/c_headers.cpp](../src/sema/c_headers.cpp), replace `HeaderReader::record` (lines 282–294), the cache reader's line 881 and the writer's lines 1009–1010 with the code in `## Implementation`. Check: `make` passes; `grep -c 'read.file\|c->file\|c.file' src/sema/c_headers.cpp` prints 3.

3. **Field places.** In [src/sema/types.h:43](../src/sema/types.h#L43), add after `is_composed` the member `Loc loc{};                 // where a Cove struct declares it, for cove check --index; no file for a C member`. In [src/sema/check_type.cpp:441](../src/sema/check_type.cpp#L441) pass `decl->name.loc` as the fourth initializer, and in [src/sema/types.cpp:413](../src/sema/types.cpp#L413) pass `field.loc` (the line then wraps after `push_back(`). The two `Field{…}` initializers in `c_headers.cpp` (lines 490 and 867) stay as they are: a C member has no place.

4. **The field a member names.** In [src/parse/ast.h](../src/parse/ast.h): add `struct Field;` after `struct SemType;` (line 34); after `std::string composed_path;` of `Designator` (line 450) add a blank line and `/** Type checking: for a field designator, the field it names, for cove check --index; else null. */` with `const Field *named_field = nullptr;`; after `std::string composed_path;` of `Expr` (line 594) add a blank line and `/** Type checking: for \`.m\` or \`->m\` naming a field, the field, for cove check --index; else null. */` with `const Field *field = nullptr;`. In [src/sema/check_expr.cpp:751](../src/sema/check_expr.cpp#L751) add `member->field = found.field;` after the `composed_path` line, and in [src/sema/check_compose.cpp:357](../src/sema/check_compose.cpp#L357) add `designator.named_field = found.field;` after its `composed_path` line. `found.field` is null unless the lookup found a field. Check: `make` passes.

5. **The arena accessor.** In `class Ast` ([src/parse/ast.h:680](../src/parse/ast.h#L680)), after `std::vector<DeclGroup *> items;` and a blank line, add:

    ```cpp
        /** Every node of one kind, in the order they were made (cove check --index). */
        template <typename Node>
        const std::deque<Node> &all() const {
            return std::get<std::deque<Node>>(_nodes);
        }
    ```

6. **The import's place.** In [src/modules/imports.cpp:97-98](../src/modules/imports.cpp#L97-L98), swap the two lines, so `import.binding_loc = _tok.loc;` comes before `import.path.push_back(expect_identifier("module name", true));`.

7. **The index.** Create `src/sema/index.h` and `src/sema/index.cpp` from [Addendum: src/sema/index.h and index.cpp](#addendum-srcsemaindexh-and-indexcpp). Check: `make` passes the clang-tidy gate.

8. **The option.** In [src/main.cpp](../src/main.cpp):
    - add `#include "sema/index.h"` after `#include "sema/collect.h"`, keeping the includes sorted;
    - `USAGE`: after cove-check's `--tests` line add `  --index           check: also print the editor index of the checked program on stdout (docs/build.md)`;
    - `Options`: after cove-check's `bool tests = false;` add a blank line and the member in `## Public API`;
    - `parse_options`: after cove-check's `--tests` branch, add `} else if (arg == "--index") {` with `opts.index = true;`;
    - `check_mode_options`: after cove-check's two `--tests` branches, add `} else if (opts.index && opts.command != "check") {` with `message = "'--index' belongs to 'cove check'";`;
    - `generate_c`: add the parameter `bool index` after `check_only`, the doc line `` @param index - for `cove check --index`: print the editor index on stdout once name resolution succeeded. ``, and the end in `## Implementation`;
    - `build`, `build_project` and `test_project`: pass `opts.index` as `generate_c`'s last argument.

    Check: `grep -n 'generate_c(' src/main.cpp` shows four lines, each call with six arguments.

9. **Run the new test.** `make`, then from the repository root:

    ```sh
    R=$PWD; d=$(mktemp -d); cp -r tests/project/fixture/. "$d"
    (cd "$d" && unset COVE_PATH COVE_HOME PKG_CONFIG && XDG_CACHE_HOME="$d/xdg" COVE="$R/build/debug_checked/cove" bash -e "$R/tests/project/test_index.sh") && echo passed
    ```

    Check: it prints `passed`.

10. **The extension.** Create `editors/vscode/index.js` from [Addendum: editors/vscode/index.js](#addendum-editorsvscodeindexjs). Apply [Addendum: check.js and extension.js changes](#addendum-checkjs-and-extensionjs-changes). In `editors/vscode/package.json`: add `"configurationDefaults": { "[cove]": { "editor.semanticHighlighting.enabled": true } },` as the first member of `contributes`; change `description` to `"Cove language support: highlighting, diagnostics on save, navigation, breakpoints, and std's types and Cove names in gdb and LLDB"`; change the description of `cove.checkOnSave` to ``"Run `cove check --index` when a .cove file is saved, or opened while its project has no index, and show its errors and warnings; navigation and semantic colours use its index."``. Check: `node --check` passes on each `.js` file, and `python3 -m json.tool editors/vscode/package.json` succeeds.

11. **Extension test.** In `tests/project/test_vscode.sh`, part 3 (the `node -` block), apply [Addendum: test_vscode.sh changes](#addendum-test_vscodesh-changes). Check: `make test` passes `project/test_vscode` with node installed.

12. **Documentation.** Make the edits in `## Documentation Impact`, with the texts of [Addendum: docs/build.md section](#addendum-docsbuildmd-section) and [Addendum: docs/editors.md changes](#addendum-docseditorsmd-changes). Check: `make docs` builds with `--strict`.

13. **Full suite and budget.** `make test` passes. `git diff --numstat main -- src/` and a count of non-blank, non-comment lines are within `## Overview`'s limits; count `editors/vscode/index.js` and the growth of `check.js` and `extension.js` the same way.

14. **VS Code by hand.** Run the manual checks in `## Verification`, and write which passed in the implementation notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/index.h` |
| Create | `src/sema/index.cpp` |
| Create | `tests/project/test_index.sh` |
| Create | `editors/vscode/index.js` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/main.cpp` |
| Modify | `editors/vscode/check.js` |
| Modify | `editors/vscode/extension.js` |
| Modify | `editors/vscode/package.json` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The fixture is `tests/project/fixture` with `source/main.cove`, `source/geo.cove` and `source/calc.h` of the test. "Tested" means `tests/project/test_index.sh`, "node" the node part of `test_vscode.sh`.

| Case | Result | Test |
|---|---|---|
| `cove check --index` on the fixture | exactly the 37 lines of the test, status 0 | tested |
| the same again, the C names now read from the header cache | the same 37 lines | tested |
| `p.sum()` | `use … method` to `source/geo.cove:12:9` | tested |
| `geo::Area::area(&p)` | `geo` `namespace` to `source/geo.cove:1:1`, `Area` `interface` to `7:7`, `area` `method` to `18:9` (the impl's) | tested |
| `.x = 2` in a brace list | `use … property` to `source/geo.cove:3:9`, detail `int` | tested |
| `LIMIT` and `twice` from `calc.h` | `macro` to `source/calc.h:2:9` detail `int`; `function` to `source/calc.h:1:5` detail `int (int)` | tested |
| `self.x` in a method | `self`: `parameter` to the method's name, detail `const struct Point *` | tested |
| `int sum() const` in `impl Point` / in `impl Area for Point` | `top … method`, detail `Point` / `Point::Area` | tested |
| the trait's `int area() const;` | `decl … method`, its own place | tested |
| a type error `p.nosuch` | the error, status 1, and the index printed | tested |
| `int broken() { return 1 +; }` in another module | the syntax error, status 1, `top` for `broken`, and the other bodies' records | tested |
| `zz::f()` with no module `zz` | `unknown module 'zz'`, status 1, nothing on stdout | tested |
| `cove check --tests --index` with `source/geo_test.cove` | records of `geo_test.cove` and `geo.cove`, none of `main.cove` | tested |
| a single file `cove check --index one.cove` | `one.cove`'s records, paths as named | tested |
| `cove build --index` | `'--index' belongs to 'cove check'`, status 2 | tested |
| `checkTarget` of `source/main.cove`, a test file, a loose file | `['check', '--index']`, `['check', '--tests', '--index']`, `['check', '--index', 'c.cove']` | node |
| an index line for `é` and one with no target | UTF-16 columns 8–9 and 12–13; target `null`; a line of 2 fields skipped | node |
| `lineMapping(['a','b','c','d'], ['a','x','y','c','d'])` | the table in `## Architecture Decisions` | node |
| `declarationOf(['    struct Point {'], 0)` | `struct Point` | node |
| F12 on `sum` in `p.sum()` | opens `geo.cove` at `sum` | manual |
| hover on `p` | `Point p = { .x = 2, .y = LIMIT };`, then ``Type: `struct Point` `` | manual |
| hover on `twice` | `int twice(int x);` in a `c` block, no type line | manual |
| Shift+F12 on `Point` | its declaration, its use in `impl Point`, `impl Area for Point`, the import list and `main` | manual |
| the Outline view of `geo.cove` | `Point` (struct), `Area` (interface), `sum` with `Point`, `area` with `Point::Area` | manual |
| two lines typed at the top of `main.cove`, unsaved | F12 on `p.sum()`, two lines lower, still opens `sum`; colours below the typed lines stay | manual |
| opening `main.cove` in a fresh window, no save | navigation works after the first check ends | manual |
| a syntax error outside a body, saved | diagnostics change; navigation keeps the last index | manual |
| F12 on `printf` | opens `stdio.h` at its declaration | manual |

---

## Verification

- `make` passes the clang-tidy gate; `make test` passes, `project/test_index` and `project/test_vscode` among them, with node installed.
- `git diff main -- src/` within `## Overview`'s limits; the JavaScript counts within theirs.
- `make docs` builds with `--strict` (the `#the-editor-index` and `#navigation-hover-and-colours` anchors).
- In VS Code, on the user's setup (a window connected to WSL, a release `cove` in `cove.path`, the extension installed from `make vscode`): open `tests/project/fixture` after replacing its sources by the test's three files, then check each `manual` row of `## Expected Behaviour`. Also open a file of `lib/std/` through F12 and check that hover and F12 work there.
- Write in the implementation notes which manual rows passed.

---

## Documentation Impact

- **`docs/build.md`:** an options row after cove-check's `--tests` row: ``| `--index` | `cove check` only: also print the editor index on stdout ([The editor index](#the-editor-index)) |``. A new section `## The editor index` after cove-check's `## Checking`, from the addendum. In "The C header cache" (line 243), add at the end of its second paragraph (the one starting "A change to any of these", line 252), after cove-check's sentence there: `The cache also keeps where each header declares each name, for the editor index.`
- **`docs/editors.md`** (the vscode-extension plan's page): the edits in [Addendum: docs/editors.md changes](#addendum-docseditorsmd-changes).
- **`docs/tour.md`:** in "Where next", the vscode-extension plan's bullet becomes `- [Editors and debugging](editors.md): the VS Code extension, diagnostics on save, navigation, and debugging in gdb and LLDB.`
- **`CLAUDE.md`:**
    1. Architecture item 7 (Driver), after cove-check's sentences: "`cove check --index` (`Options::index`, `generate_c`'s `index`) prints `write_index` (`src/sema/index.cpp`, docs/build.md, The editor index) on stdout once name resolution succeeded, also after type errors: a tab-separated line per name of each module's file, read from the module's arenas (`Ast::all`) one node kind at a time, each place's first record winning (declarations, then the calls the checker resolved, then names), and dropped where the source is not the name (`self`, `Self`). Targets come from what resolution and checking recorded: `NamePath::sym` (none for a symbol with no module), `local` and `c_decl`, `Expr::method`, `Expr::bound_trait`, `Expr::field` and `Designator::named_field` with `Field::loc`, and for a C name `CName::file`, `line` and `col`, which `HeaderReader::record` takes from libclang's expansion location and the header cache keeps."
    2. Architecture item 9 (Editor support, from the vscode-extension plan), at the end: "`index.js` keeps the index of each check (one per target and arguments, so a project's program and test build apart), which check.js gets by running `cove check --index` on save and when a file whose target has no index opens, and serves definition, hover (the declaration's line and the value's type), references, the outline (`top` records) and semantic tokens; `lineMapping` relates the lines an index was read from to an edited document by its unchanged first and last lines."
    3. Known gaps, at the end: "Editor index: the module before `::` of a C name (`io::printf`) has no record, since resolution drops it; neither do import path segments before the module's name, C names in import lists, attributes, labels and names inside a `.cove` file's macros; members of C structs, C tags, an enum's underlying type and the type of an impl on a C struct, built-in, pointer type or instance have no target; a trait method's uses point to the impl the call calls, so references of the trait's own declaration find none; `self` points to its method's name; a hover shows one line of a declaration that spans several; a file under `source/` that no module imports, nor any test file, has no index; references search one check's index, the program's or the test build's; while a buffer has unsaved edits, the lines between its first and last edit have no records."
    4. Decisions already made, after the vscode-extension plan's "Editor support" bullet: "- Editor index (user decisions, 2026-11-26): editor features come from `cove check --index`, which the VS Code extension reads through VS Code's provider APIs, with no language server: go to definition, hover (type and signature), references, outline and semantic tokens over the TextMate grammar; other editors later through a thin LSP wrapper of the same command line. Plan choices, not the user's: ten tab-separated fields per line for the whole program, roles `top`, `decl` and `use`, VS Code's semantic token types as kinds; the index printed only after name resolution succeeded, the extension keeping the last one; saved files only, with the extension mapping an edited buffer's lines by its unchanged first and last lines; one process per save, plus a check on open when a target has no index; C names' places from libclang's expansion location, kept in the header cache; hover as the declaration's line and `describe_type`'s spelling; one index per check target."
- **No spec, rationale, from-c, README or std change:** the index adds no language rule, and the commands live in `docs/build.md`.

---

## Potential Challenges

- **The plans this one builds on.** It needs cove-check's `check` command, its `check_only` parameter and its `--tests`, and the vscode-extension plan's `editors/vscode/` and `test_vscode.sh`. Implement it after both, as the frontmatter says.
- **clang-tidy's `missing-field-initializers`.** A new member without a default member initializer makes every `CName{…}` or `Field{…}` that leaves it out an error; that is how the research's combined prototype failed. `std::string file{}` and `Loc loc{}` avoid it, as clang 18 accepts omitted members that have one.[^tidy]
- **`Field` pointers.** `Expr::field` and `Designator::named_field` point into `TagInfo::fields`, which `MemberLookup::field` already does; those vectors stop growing once built, so the pointers stay valid.
- **`feature/vector-types` touches eight of these files.**[^overlap] `CLAUDE.md` conflicts (items 4 to 7 and the known gaps); keep both. In `src/parse/ast.h` that branch appends `swizzle` and `temporary_types` at the end of `Expr`; this plan's `Expr::field` goes after `composed_path` (line 594) to stay out of that hunk. Its swizzles return before `member->field` is set, so a swizzle is a `property` with no target, and an impl on a vector type has a symbol with no module, so its head has no target either.
- **Output size.** The index of a 37,000-line program is 6.5 MB and takes 69 ms to print; `parseIndex` reads it in about 140 ms in node. Both run once per save.[^cost]
- **An older cove.** A `cove` without `--index` answers every check with its usage text, which check.js shows as a warning on each save. The extension and the compiler come from one repository; `docs/editors.md` says to install both from the same checkout.
- **The debug compiler is slow.** As cove-check notes, the sanitized `build/debug_checked/cove` takes seconds on large programs; point `cove.path` at a release build.

---

## Critical Files

- [plans/cove-check.md](cove-check.md): `generate_c`'s `check_only`, `parse_module_bodies`' recovery, `--tests`, and stdout kept free.
- [plans/vscode-extension.md](vscode-extension.md): `check.js` (`checkTarget`, `runCheck`, `readLines`), `extension.js`, `package.json`, `test_vscode.sh` and `docs/editors.md`, which this plan edits.
- [src/modules/module_graph.cpp:498](../src/modules/module_graph.cpp#L498): `print_module_graph`, the precedent for an output beside its data.
- [src/parse/ast.h:57-96](../src/parse/ast.h#L57-L96): `LocalRef` and `NamePath`, what resolution records; [src/parse/ast.h:524](../src/parse/ast.h#L524): `Expr`'s `method`, `bound_trait`, `sem`.
- [src/sema/symbols.h:33](../src/sema/symbols.h#L33): `Symbol` (`loc`, `module`, `impl`, `decl`) and `ModuleScope` (`module_bindings`, `imported`).
- [src/sema/impls.h:150-154](../src/sema/impls.h#L150-L154): `find_trait_function` and `impl_function_spelling`.
- [src/sema/check_expr.cpp:683](../src/sema/check_expr.cpp#L683): `find_member`; [src/sema/check_compose.cpp:336](../src/sema/check_compose.cpp#L336): `designated_field`.
- [src/sema/c_headers.cpp:253](../src/sema/c_headers.cpp#L253): `read_declaration` and `record` (283); `load_cache` (798), whose name lines this plan extends at 881, and `save_cache` (952), at 1009.
- [tests/project/test_c_header_cache.sh](../tests/project/test_c_header_cache.sh) and [tests/project/lib.sh](../tests/project/lib.sh): the shape of the new test and `prints`, `fails`.

---

## Non-Goals

- **Completion.** The editor-completion plan adds member completion after `.`. This plan leaves it room: readers skip lines that do not have ten fields, so that plan can add lines of its own shape, and `Expr::field`, `Field::loc` and the `detail` field's types are there to build on.
- **A language server, or unsaved text** through stdin or path overrides; the header cache stays as cove-check left it.
- **Rename, signature help, workspace symbols, call hierarchy, code actions:** not asked for. Rename would also need references that are complete, which they are not (see the known gaps).
- **Doc comments in hovers, and a nested outline:** the user asked for type and signature; a nested outline needs the end of each declaration, which the AST does not keep for impls.
- **Places for C struct members, import path segments, labels and attribute arguments**, and the module before `::` of a C name.
- **Other editors:** the index is editor-neutral; a thin LSP wrapper is a later plan.

---

## Open Questions

None block the plan. Two choices the user may want to revisit:

- **Checks on open.** Opening a file whose target has no index runs a check, which also shows that check's diagnostics, so opening a test file first shows the test build's. The alternative is no navigation until the first save.
- **The budget.** The design lands near the 290-line cap. Dropping the import-line records, the trait-name declarations and the impl detail of outline entries would save about 15 code lines, at the cost of those features.

---

## Addendum: src/sema/index.h and index.cpp

`src/sema/index.h`:

```cpp
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>

#include "program.h"

namespace cove {

/**
 * Write the editor index of `cove check --index` (docs/build.md, The editor index): one tab-separated line per name in
 * each module's file, in the order of the modules and of the names in each file.
 */
void write_index(const Program &program, std::ostream &out);

} // namespace cove
```

`src/sema/index.cpp`:

```cpp
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <map>
#include <sstream>

#include "sema/impls.h"
#include "sema/lookup.h"

// The editor index of `cove check --index` (docs/build.md, The editor index): one line per name in a module's file,
// with what the name is and where it is declared. Each module's nodes are read from its arenas, one node kind at a
// time, so no walk of the syntax tree is needed.

namespace cove {

namespace {

/** The index kind of a module-level symbol or impl function, one of VS Code's semantic token types. */
const char *symbol_kind(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return sym.decl != nullptr && sym.decl->has_self ? "method" : "function";
    case SymbolKind::Variable:
        return "variable";
    case SymbolKind::Typedef:
        return "type";
    case SymbolKind::Tag:
        return sym.tag_kind == TagKind::Enum ? "enum" : "struct";
    case SymbolKind::EnumConstant:
        return "enumMember";
    case SymbolKind::Trait:
        return "interface";
    }

    return "variable";
}

/**
 * Where `sym` is declared in Cove; nowhere for the symbol an impl makes for a C struct, a built-in type or one instance
 * of a generic struct, so that no wrong place is given.
 */
Loc declared_at(const Symbol &sym) {
    return sym.module != nullptr ? sym.loc : Loc{};
}

/** A record's target: the file as the index prints it, the line and the byte column; "", 0 and 0 for none. */
std::string target_of(const std::string &file, uint32_t line, uint32_t col) {
    return file + '\t' + std::to_string(line) + '\t' + std::to_string(col);
}

std::string target_of(const Loc &loc) {
    return loc.file == nullptr ? target_of("", 0, 0) : target_of(loc.file->path, loc.line, loc.col);
}

class Indexer {
public:
    explicit Indexer(std::ostream &out) : _out(out) {}

    /** Write the records of `module`'s file, in the order of their places. */
    void module(const Module &module) {
        _module = &module;
        imports();
        declarations();
        uses();

        for (const auto &[offset, line] : _lines) {
            _out << line;
        }

        _lines.clear();
    }

private:
    /** Each imported module's name, to the module's file, and each listed name, to what it names. */
    void imports() {
        for (const Import &import : _module->imports.imports) {
            if (import.target == nullptr) {
                continue;
            }

            std::string file = target_of(import.target->file->path, 1, 1);
            record("use", Ident{import.binding, import.binding_loc}, "namespace", file);

            for (const ImportedName &listed : import.names) {
                auto bound = _module->scope.imported.find(listed.binding);

                if (bound != _module->scope.imported.end()) {
                    std::string to = target_of(declared_at(*bound->second));
                    record("use", Ident{listed.name, listed.loc}, symbol_kind(*bound->second), to);
                    record("use", Ident{listed.binding, listed.binding_loc}, symbol_kind(*bound->second), to);
                }
            }
        }
    }

    /** Every declaration: of tags, fields, enumerators, traits, functions, variables, typedefs and parameters. */
    void declarations() {
        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_body && tag.has_name()) {
                declare(tag.name.segments.back(), tag.kind == TagKind::Enum ? "enum" : "struct", tag.name.sym);
            }

            for (const DeclGroup *group : tag.members) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, "property", nullptr);
                }
            }

            for (const Enumerator &value : tag.enumerators) {
                declare(value.name, "enumMember", value.sym);
            }

            type_params(tag.type_params);
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            declare(trait.name, "interface", trait.sym);
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
            const char *kind =
                is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
            declare(decl.name, kind, decl.sym);
            type_params(decl.type_params);
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            type_params(impl.type_params);
            path(impl.target, nullptr, true);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr);
            }

            declare(type.va_param.name, "parameter", nullptr);
        }
    }

    /** Type parameters, and the traits their bounds name. */
    void type_params(const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            declare(param.name, "typeParameter", nullptr);

            for (const NamePath &bound : param.bounds) {
                path(bound, nullptr, true);
            }
        }
    }

    /**
     * Declare `name`: with `sym`, a module-level symbol or impl function, which an outline shows, at the symbol's
     * place (a function's first declaration) and with an impl function's impl as its detail; else at its own place.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym) {
        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc));

            return;
        }

        std::string spelling = sym->impl != nullptr ? impl_function_spelling(*sym) : "";
        std::string container = spelling.empty() ? "" : spelling.substr(0, spelling.size() - sym->name.size() - 2);
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), container);
    }

    /** Names in types, calls, expressions and designators, and tags named without a body. */
    void uses() {
        // Calls first: the name a method call calls is the method's, which no other record may take.
        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Call && expr.lhs != nullptr) {
                callee(expr, *expr.lhs);
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Named) {
                path(type.name, nullptr, true);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            path(tag.name, nullptr, true);
        }

        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Name) {
                path(expr.name, expr.sem, false);
            } else if (expr.kind == ExprKind::Member) {
                field(expr.member, expr.field);
            }
        }

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                for (const Designator &designator : item.designators) {
                    field(designator.field, designator.named_field);
                }
            }
        }
    }

    /** A member or designator, to the field the checker found, if it found one. */
    void field(const Ident &name, const Field *found) {
        record("use", name, "property", target_of(found != nullptr ? found->loc : Loc{}),
               found != nullptr ? described(found->type) : "");
    }

    /** The function a call calls through `x.m()` or `Tr::m(p)`, or the trait function a bound's method call calls. */
    void callee(const Expr &call, const Expr &function) {
        const TraitDecl *bound = call.bound_trait != nullptr ? call.bound_trait->trait_def : nullptr;

        if (function.kind == ExprKind::Member && call.method != nullptr) {
            record("use", function.member, "method", target_of(call.method->loc));
        } else if (function.kind == ExprKind::Member && bound != nullptr) {
            const Decl *declared = find_trait_function(*bound, function.member.name);
            record("use", function.member, "method", target_of(declared != nullptr ? declared->name.loc : Loc{}));
        } else if (function.kind == ExprKind::Name && call.method != nullptr) {
            qualifiers(function.name, call.method);
            record("use", function.name.segments.back(), "method", target_of(call.method->loc));
        }
    }

    /** A name as written: its qualifiers, then its last segment, by what resolution bound it to. */
    void path(const NamePath &name, const SemType *type, bool as_type) {
        if (name.segments.empty()) {
            return;
        }

        qualifiers(name, name.sym);
        const Ident &last = name.segments.back();
        const LocalRef &local = name.local;

        if (name.sym != nullptr) {
            record("use", last, symbol_kind(*name.sym), target_of(declared_at(*name.sym)), described(type));
        } else if (local.decl != nullptr) {
            record("use", last, as_type ? "type" : "variable", target_of(local.decl->name.loc), described(type));
        } else if (local.param != nullptr) {
            record("use", last, "parameter", target_of(local.param->name.loc), described(type));
        } else if (local.tag != nullptr) {
            const char *kind = local.tag->kind == TagKind::Enum ? "enum" : "struct";
            record("use", last, kind, target_of(local.tag->name.segments.back().loc));
        } else if (local.enumerator != nullptr) {
            record("use", last, "enumMember", target_of(local.enumerator->name.loc), described(type));
        } else if (local.type_param != nullptr) {
            record("use", last, "typeParameter", target_of(local.type_param->name.loc));
        } else if (name.c_decl != nullptr) {
            const CName &c = *name.c_decl;
            bool function = c.type != nullptr && c.type->kind == SemKind::Function;
            const char *kind = as_type ? "type" : c.is_macro ? "macro" : function ? "function" : "variable";
            record("use", last, kind, target_of(c.file, c.line, c.col), described(type));
        } else if (as_type) {
            record("use", last, "type", target_of(Loc{}));
        }
    }

    /**
     * The segments before a name's last: a module, else what the first one names in this file (a typedef of a struct),
     * else the trait or the type of the impl that defines `function`, which the name names or calls (`Self`, `T::Tr`).
     */
    void qualifiers(const NamePath &name, const Symbol *function) {
        const ImplInfo *impl = function != nullptr ? function->impl : nullptr;

        for (size_t i = 0; i + 1 < name.segments.size(); i++) {
            const Ident &ident = name.segments[i];
            auto bound = _module->scope.module_bindings.find(ident.name);
            const Symbol *seen = i == 0 ? find_unqualified(_module->scope, ident.name) : nullptr;

            if (bound != _module->scope.module_bindings.end()) {
                record("use", ident, "namespace", target_of(bound->second->file->path, 1, 1));
            } else if (seen != nullptr && seen->module != nullptr) {
                record("use", ident, symbol_kind(*seen), target_of(seen->loc));
            } else if (impl != nullptr && impl->trait != nullptr && impl->trait->name == ident.name) {
                record("use", ident, "interface", target_of(declared_at(*impl->trait)));
            } else if (impl != nullptr) {
                record("use", ident, "struct", target_of(declared_at(*impl->type)));
            }
        }
    }

    /** A value's type as a hover shows it; empty when the frontend does not know it. */
    static std::string described(const SemType *type) {
        return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
    }

    /**
     * Keep a record, unless its place has one already or the source there is not the name, as for `self` and its type
     * `Self`, which the parser places at a method's name.
     */
    void record(const char *role, const Ident &name, const char *kind, const std::string &to,
                const std::string &detail = "") {
        const Loc &at = name.loc;

        if (at.file != _module->file.get() || name.name.empty() ||
            at.file->text.compare(at.offset, name.name.size(), name.name) != 0) {
            return;
        }

        std::ostringstream line;
        line << role << '\t' << at.file->path << '\t' << at.line << '\t' << at.col << '\t' << name.name.size() << '\t'
             << kind << '\t' << to << '\t' << detail << '\n';
        _lines.emplace(at.offset, line.str());
    }

    std::ostream &_out;
    const Module *_module = nullptr;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;
};

} // namespace

void write_index(const Program &program, std::ostream &out) {
    Indexer indexer(out);

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }
}

} // namespace cove
```

---

## Addendum: editors/vscode/index.js

```js
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition, hover, references, the outline and semantic colours, from the index that `cove check --index`
// prints (docs/build.md, The editor index). check.js runs the checks, and each index a check prints replaces its
// target's, which the providers read until the next.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, readLines } = require('./check');

/** The index's kinds, which are VS Code's semantic token types, in the order of the legend. */
const KINDS = ['namespace', 'struct', 'enum', 'type', 'typeParameter', 'interface', 'function', 'method', 'variable',
    'parameter', 'property', 'enumMember', 'macro'];

/** The outline's symbol kind for each kind a `top` record has. */
const OUTLINE = { struct: 'Struct', enum: 'Enum', type: 'Class', interface: 'Interface', function: 'Function',
    method: 'Method', variable: 'Variable', enumMember: 'EnumMember' };

/** The fields of an index line: role, file, line, column, length, kind, target file, line and column, detail. */
const FIELDS = 10;

/** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
const indexes = new Map();

/** Fired when an index changes, so that VS Code asks for the semantic colours again. */
let changed = null;

/**
 * Register the five providers.
 *
 * @param context - the extension's context.
 * @returns what check.js calls: `has(target)`, whether a target has an index, and `update(target, text)`, which
 * replaces the target's index with what a check printed, unless it printed nothing.
 */
function registerIndex(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const legend = new vscode.SemanticTokensLegend(KINDS, ['declaration']);
    changed = new vscode.EventEmitter();
    const tokens = {
        onDidChangeSemanticTokens: changed.event,
        provideDocumentSemanticTokens: document => semanticTokens(document, legend),
    };

    context.subscriptions.push(changed,
        vscode.languages.registerDefinitionProvider(selector, { provideDefinition: definition }),
        vscode.languages.registerHoverProvider(selector, { provideHover: hover }),
        vscode.languages.registerReferenceProvider(selector, { provideReferences: references }),
        vscode.languages.registerDocumentSymbolProvider(selector, { provideDocumentSymbols: outline }),
        vscode.languages.registerDocumentSemanticTokensProvider(selector, tokens, legend));

    return {
        has: target => indexes.has(keyOf(target)),
        update(target, text) {
            if (text) {
                indexes.set(keyOf(target), parseIndex(target.cwd, text));
                changed.fire();
            }
        },
    };
}

/** One index per check: a project's program and its test build each have one. */
function keyOf(target) {
    return `${target.cwd}\n${target.args.join(' ')}`;
}

/**
 * The index entry of a document's file, from its own target's index, else from any index that holds it, as a std
 * module's file is held by the index of a project that imports it.
 *
 * @returns `{ index, entry, mapping }`, `mapping` relating the lines the index was read from to the document's; or
 * null.
 */
function entryOf(document) {
    const file = document.uri.fsPath;
    const own = indexes.get(keyOf(checkTarget(file)));
    const index = own?.has(file) ? own : [...indexes.values()].find(each => each.has(file));
    const entry = index?.get(file);

    return entry ? { index, entry, mapping: lineMapping(entry.lines, document.getText().split('\n')) } : null;
}

/** The record at a position of a document, with its entry; or null. */
function recordAt(document, position) {
    const found = entryOf(document);
    const line = found ? found.mapping.toSaved(position.line) : -1;
    const record = found?.entry.records.find(r => r.line === line && r.start <= position.character &&
        position.character <= r.end);

    return record ? { ...found, record } : null;
}

/**
 * A place of an index as a Location in the file as it is now: in a document with unsaved edits, a line outside the
 * edited lines follows the edits.
 */
function locationOf(index, file, line, start, end = start) {
    const document = vscode.workspace.textDocuments.find(d => d.uri.fsPath === file);
    const entry = index.get(file);
    const moved = document && entry ? lineMapping(entry.lines, document.getText().split('\n')).toCurrent(line) : line;
    const now = moved < 0 ? line : moved;

    return new vscode.Location(vscode.Uri.file(file), new vscode.Range(now, start, now, end));
}

/** The target of the record at the position. */
function definition(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;

    return target ? locationOf(found.index, target.file, target.line, target.character) : null;
}

/** Every record of the same index whose target is the target of the record at the position. */
function references(document, position, context) {
    const found = recordAt(document, position);
    const target = found?.record.target;
    const same = r => r.target?.file === target.file && r.target.line === target.line &&
        r.target.character === target.character && (context.includeDeclaration || r.role === 'use');

    return [...(target ? found.index : [])].flatMap(([file, entry]) => entry.records.filter(same)
        .map(r => locationOf(found.index, file, r.line, r.start, r.end)));
}

/** The declaration's line, as its signature, and for a use of a value its type. */
function hover(document, position) {
    const found = recordAt(document, position);

    if (!found) {
        return null;
    }

    const { record, mapping } = found;
    const target = record.target;
    const text = new vscode.MarkdownString();

    if (target && record.kind !== 'namespace') {
        const lines = found.index.get(target.file)?.lines ?? readLines(target.file);
        text.appendCodeblock(declarationOf(lines, target.line), target.file.endsWith('.cove') ? 'cove' : 'c');
    }

    if (record.detail && record.role === 'use' && record.kind !== 'function' && record.kind !== 'method') {
        text.appendMarkdown(`\n\nType: \`${record.detail}\``);
    }

    const line = mapping.toCurrent(record.line);

    return new vscode.Hover(text, new vscode.Range(line, record.start, line, record.end));
}

/** The document's `top` records, its module-level declarations and impl functions, each impl's as the detail. */
function outline(document) {
    const found = entryOf(document);
    const shown = r => r.role === 'top' && OUTLINE[r.kind] && found.mapping.toCurrent(r.line) >= 0;

    return (found ? found.entry.records.filter(shown) : []).map(r => {
        const line = found.mapping.toCurrent(r.line);
        const range = new vscode.Range(line, r.start, line, r.end);
        const name = found.entry.lines[r.line].slice(r.start, r.end);

        return new vscode.DocumentSymbol(name, r.detail, vscode.SymbolKind[OUTLINE[r.kind]], range, range);
    });
}

/** A token per record on a line not edited since the index was made, with `declaration` for a declaration. */
function semanticTokens(document, legend) {
    const found = entryOf(document);
    const builder = new vscode.SemanticTokensBuilder(legend);

    for (const r of found ? found.entry.records : []) {
        const line = found.mapping.toCurrent(r.line);

        if (line >= 0 && KINDS.includes(r.kind)) {
            builder.push(line, r.start, r.end - r.start, KINDS.indexOf(r.kind), r.role === 'use' ? 0 : 1);
        }
    }

    return builder.build();
}

/**
 * Read an index: the records of each Cove file, with places in VS Code's UTF-16 units from 0, converted from cove's
 * byte columns from 1 through each file's lines as read now.
 *
 * @param cwd - the directory relative paths start from.
 * @param text - the index cove printed.
 * @returns a Map from each Cove file to `{ lines, records }`.
 */
function parseIndex(cwd, text) {
    const texts = new Map();
    const paths = new Map();
    const fileOf = name => paths.get(name) ?? paths.set(name, path.resolve(cwd, name)).get(name);
    const linesOf = file => texts.get(file) ?? texts.set(file, readLines(file)).get(file);
    const columnOf = (file, line, bytes) => Buffer.from(linesOf(file)[line] ?? '').subarray(0, bytes).toString()
        .length;
    const files = new Map();

    for (const f of text.split('\n').map(row => row.split('\t')).filter(fields => fields.length === FIELDS)) {
        const file = fileOf(f[1]);
        const [line, column, length, targetLine] = [f[2] - 1, f[3] - 1, Number(f[4]), f[7] - 1];
        const target = f[6] && { file: fileOf(f[6]), line: targetLine };

        if (target) {
            target.character = columnOf(target.file, targetLine, f[8] - 1);
        }

        if (!files.has(file)) {
            files.set(file, { lines: linesOf(file), records: [] });
        }

        files.get(file).records.push({ role: f[0], line, start: columnOf(file, line, column),
            end: columnOf(file, line, column + length), kind: f[5], target: target || null, detail: f[9] });
    }

    return files;
}

/**
 * Relate the lines an index was read from to a document's lines now: the lines before the first changed line and
 * after the last one keep their records, and the lines between have none until the next index.
 *
 * @returns `toCurrent` and `toSaved`, which give -1 for a line between.
 */
function lineMapping(saved, current) {
    let head = 0;
    let tail = 0;

    while (head < saved.length && head < current.length && saved[head] === current[head]) {
        head++;
    }

    while (tail < saved.length - head && tail < current.length - head &&
        saved[saved.length - 1 - tail] === current[current.length - 1 - tail]) {
        tail++;
    }

    const shift = current.length - saved.length;

    return {
        toCurrent: line => (line < head ? line : line >= saved.length - tail ? line + shift : -1),
        toSaved: line => (line < head ? line : line >= current.length - tail ? line - shift : -1),
    };
}

/** A declaration's line, without its indentation and a `{` that ends it. */
function declarationOf(lines, line) {
    return (lines[line] ?? '').trim().replace(/\s*\{$/, '');
}

module.exports = { registerIndex, parseIndex, lineMapping, declarationOf };
```

---

## Addendum: check.js and extension.js changes

A unified diff against the vscode-extension plan's files.

```diff
--- editors/vscode/check.js
+++ editors/vscode/check.js
@@ -2,8 +2,8 @@
-// Diagnostics on save: `cove check` on the saved file's project, or on the file alone, with its errors and warnings
-// shown in the editor and the Problems view (docs/build.md, Checking).
+// Diagnostics on save: `cove check --index` on the saved file's project, or on the file alone, with its errors and
+// warnings shown in the editor and the Problems view (docs/build.md, Checking), and its index given to index.js.
@@ -22,20 +22,31 @@
 /**
- * Check each .cove file when it is saved, in a trusted workspace, unless `cove.checkOnSave` is off. A save replaces
- * what the last check of the same target reported, and stops that check if it is still running.
+ * Check each .cove file when it is saved, in a trusted workspace, unless `cove.checkOnSave` is off, and a file whose
+ * target has no index yet when it opens. A save replaces what the last check of the same target reported, and stops
+ * that check if it is still running.
  *
  * @param context - the extension's context.
+ * @param index - index.js's store, which takes each check's index.
  */
-function registerCheckOnSave(context) {
+function registerCheckOnSave(context, index) {
     const collection = vscode.languages.createDiagnosticCollection('cove');
     const checks = new Map(); // target key -> { child, files }: the running check, and the files the last one reported
+    const enabled = document => vscode.workspace.getConfiguration('cove').get('checkOnSave') &&
+        vscode.workspace.isTrusted && document.languageId === 'cove' && document.uri.scheme === 'file';
 
     const onSave = document => {
-        const enabled = vscode.workspace.getConfiguration('cove').get('checkOnSave');
+        if (enabled(document)) {
+            runCheck(checkTarget(document.uri.fsPath), collection, checks, index);
+        }
+    };
+
+    // A file whose target has no index, and no check running, is checked when it opens, so that navigation works.
+    const onOpen = document => {
+        const target = enabled(document) ? checkTarget(document.uri.fsPath) : null;
 
-        if (enabled && vscode.workspace.isTrusted && document.languageId === 'cove' && document.uri.scheme === 'file') {
-            runCheck(checkTarget(document.uri.fsPath), collection, checks);
+        if (target && !index.has(target) && !checks.get(target.key)?.child) {
+            runCheck(target, collection, checks, index);
         }
     };
 
@@ -45,7 +56,10 @@
-    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(onSave), { dispose: stopAll });
+    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(onSave), { dispose: stopAll },
+        vscode.workspace.onDidOpenTextDocument(onOpen),
+        vscode.workspace.onDidGrantWorkspaceTrust(() => vscode.workspace.textDocuments.forEach(onOpen)));
+    vscode.workspace.textDocuments.forEach(onOpen);
 }
@@ -64,13 +78,13 @@
-            return { key: dir, cwd: dir, args: tests ? ['check', '--tests'] : ['check'] };
+            return { key: dir, cwd: dir, args: tests ? ['check', '--tests', '--index'] : ['check', '--index'] };
@@
-    return { key: file, cwd: path.dirname(file), args: ['check', path.basename(file)] };
+    return { key: file, cwd: path.dirname(file), args: ['check', '--index', path.basename(file)] };
@@ -80,17 +94,20 @@
  * @param checks - the state of each target.
+ * @param index - index.js's store, which takes the check's index.
  */
-function runCheck(target, collection, checks) {
+function runCheck(target, collection, checks, index) {
@@
     const stderr = [];
+    const stdout = [];
@@
     child.stderr.on('data', chunk => stderr.push(chunk));
+    child.stdout.on('data', chunk => stdout.push(chunk));
@@ -106,6 +123,7 @@
         check.child = null;
+        index.update(target, Buffer.concat(stdout).toString());
 
         const text = Buffer.concat(stderr).toString();
@@ -179,4 +197,4 @@
-module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics };
+module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics, readLines };
--- editors/vscode/extension.js
+++ editors/vscode/extension.js
@@ -8,6 +8,7 @@
 const { registerCheckOnSave } = require('./check');
 const { registerDebugSetup } = require('./debug');
+const { registerIndex } = require('./index');
@@ -15,7 +16,7 @@
 function activate(context) {
-    registerCheckOnSave(context);
+    registerCheckOnSave(context, registerIndex(context));
     registerDebugSetup(context);
 }
```

`index.update` is called before the existing check for a failed run with no diagnostics, so an index is kept even when that check shows its warning; an empty stdout changes nothing.

---

## Addendum: tests/project/test_index.sh

```sh
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --index (docs/build.md, The editor index): a line per name, with what it is and where it is declared; the
# same lines when the C names come from the header cache; an index after a type error or a broken body, none after an
# error that stops name resolution; the test build's files with --tests.

# index ARGS...: cove check --index ARGS, with `|` for each tab, as the expected lines below are written.
index() {
    "$COVE" check --index "$@" | tr '\t' '|'
}

printf 'int twice(int x);\n#define LIMIT 10\n' >source/calc.h
cat >source/geo.cove <<'COVE'
/** A point on the plane. */
struct Point {
    int x;
    int y;
}

trait Area {
    int area() const;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

impl Area for Point {
    int area() const {
        return self.x * self.y;
    }
}
COVE
cat >source/main.cove <<'COVE'
import geo { Point };
import c "calc.h";

int main() {
    Point p = { .x = 2, .y = LIMIT };
    int total = p.sum() + twice(p.x) + geo::Area::area(&p);

    return total - 36;
}
COVE

expected=$(cat <<'INDEX'
use|source/main.cove|1|8|3|namespace|source/geo.cove|1|1|
use|source/main.cove|1|14|5|struct|source/geo.cove|2|8|
top|source/main.cove|4|5|4|function|source/main.cove|4|5|
use|source/main.cove|5|5|5|struct|source/geo.cove|2|8|
decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|
use|source/main.cove|5|18|1|property|source/geo.cove|3|9|int
use|source/main.cove|5|26|1|property|source/geo.cove|4|9|int
use|source/main.cove|5|30|5|macro|source/calc.h|2|9|int
decl|source/main.cove|6|9|5|variable|source/main.cove|6|9|
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)
use|source/main.cove|6|33|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|6|35|1|property|source/geo.cove|3|9|int
use|source/main.cove|6|40|3|namespace|source/geo.cove|1|1|
use|source/main.cove|6|45|4|interface|source/geo.cove|7|7|
use|source/main.cove|6|51|4|method|source/geo.cove|18|9|
use|source/main.cove|6|57|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|8|12|5|variable|source/main.cove|6|9|int
top|source/geo.cove|2|8|5|struct|source/geo.cove|2|8|
decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|
decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|
top|source/geo.cove|7|7|4|interface|source/geo.cove|7|7|
decl|source/geo.cove|8|9|4|method|source/geo.cove|8|9|
use|source/geo.cove|11|6|5|struct|source/geo.cove|2|8|
top|source/geo.cove|12|9|3|method|source/geo.cove|12|9|Point
use|source/geo.cove|13|16|4|parameter|source/geo.cove|12|9|const struct Point *
use|source/geo.cove|13|21|1|property|source/geo.cove|3|9|int
use|source/geo.cove|13|25|4|parameter|source/geo.cove|12|9|const struct Point *
use|source/geo.cove|13|30|1|property|source/geo.cove|4|9|int
use|source/geo.cove|17|6|4|interface|source/geo.cove|7|7|
use|source/geo.cove|17|15|5|struct|source/geo.cove|2|8|
top|source/geo.cove|18|9|4|method|source/geo.cove|18|9|Point::Area
use|source/geo.cove|19|16|4|parameter|source/geo.cove|18|9|const struct Point *
use|source/geo.cove|19|21|1|property|source/geo.cove|3|9|int
use|source/geo.cove|19|25|4|parameter|source/geo.cove|18|9|const struct Point *
use|source/geo.cove|19|30|1|property|source/geo.cove|4|9|int
INDEX
)

# The first check reads calc.h through libclang and writes the header cache; the second reads the cache.
prints "$expected" index
test -s build/debug/c/cove-c-headers.cache
prints "$expected" index

# A type error: status 1, and the index is still printed.
sed -i 's/    return total - 36;/    return total - 36 + p.nosuch;/' source/main.cove
fails "has no member named 'nosuch'" "$COVE" check --index
[ "$status" -eq 1 ]
[[ $(index 2>/dev/null) == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
sed -i 's/ + p.nosuch;/;/' source/main.cove

# A syntax error in another function's body (cove check's recovery): the other bodies keep their records.
printf '\nint broken() { return 1 +; }\n' >>source/geo.cove
out=$(index 2>/dev/null)
[[ $out == *"top|source/geo.cove|23|5|6|function|source/geo.cove|23|5|"* ]]
[[ $out == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
sed -i '$d' source/geo.cove
sed -i '$d' source/geo.cove

# An error that stops name resolution: status 1 and no index at all.
sed -i 's/    return total - 36;/    return total - zz::f();/' source/main.cove
fails "unknown module 'zz'" "$COVE" check --index
[ -z "$("$COVE" check --index 2>/dev/null)" ]
sed -i 's/    return total - zz::f();/    return total - 36;/' source/main.cove
prints "$expected" index

# The test build: its test file and what it imports, not main.cove.
cat >source/geo_test.cove <<'COVE'
import std::test;
import geo { Point };

[[test]] void sums() {
    Point p = { 1, 2 };
    test::check(p.sum() == 3);
}
COVE
out=$(index --tests)
[[ $out == *"use|source/geo_test.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
[[ $out != *"source/main.cove|"* ]]

# A single file, and --index outside check.
mkdir loose
printf 'int main() {\n    int n = 0;\n\n    return n;\n}\n' >loose/one.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check --index one.cove | tr '\t' '|' >../one.idx)
grep -qx 'use|one.cove|4|12|1|variable|one.cove|2|9|int' one.idx
fails "'--index' belongs to 'cove check'" "$COVE" build --index
[ "$status" -eq 2 ]
```

The 37 expected lines, the type-error and resolution-error parts and the single file's line were produced by the scratch prototype; the broken body's line and the `--tests` line are derived from cove-check's recovery and the same columns, since the prototype had no `check` command of its own.[^prototype]

---

## Addendum: test_vscode.sh changes

In part 3's `node -` block, replace the three `checkTarget` assertions with:

```js
assert.deepStrictEqual(checkTarget(`${proj}/source/main.cove`).args, ['check', '--index']);
assert.deepStrictEqual(checkTarget(`${proj}/source/a/b_test.cove`).args, ['check', '--tests', '--index']);
assert.deepStrictEqual(checkTarget(`${proj}/other/c.cove`), { key: `${proj}/other/c.cove`, cwd: `${proj}/other`, args: ['check', '--index', 'c.cove'] });
```

and add at the end of the block, before `END`:

```js
const { parseIndex, lineMapping, declarationOf } = require(`${process.env.EXT}/index.js`);
const index = parseIndex(proj, 'decl\tsource/main.cove\t2\t9\t2\tvariable\tsource/main.cove\t2\t9\t\n' +
    'use\tsource/main.cove\t2\t14\t1\tvariable\t\t0\t0\t\nshorter\tline\n');
const records = index.get(`${proj}/source/main.cove`).records;
assert.deepStrictEqual(records.map(r => [r.role, r.line, r.start, r.end, r.kind]), [['decl', 1, 8, 9, 'variable'], ['use', 1, 12, 13, 'variable']]);
assert.deepStrictEqual(records[0].target, { file: `${proj}/source/main.cove`, line: 1, character: 8 });
assert.strictEqual(records[1].target, null);
const moved = lineMapping(['a', 'b', 'c', 'd'], ['a', 'x', 'y', 'c', 'd']);
assert.deepStrictEqual([0, 1, 2, 3].map(moved.toCurrent), [0, -1, 3, 4]);
assert.deepStrictEqual([0, 1, 2, 3, 4].map(moved.toSaved), [0, -1, -1, 2, 3]);
assert.strictEqual(declarationOf(['    struct Point {'], 0), 'struct Point');
```

They read the block's existing `proj/source/main.cove`, whose second line is `    int é = x;`: `é` starts at byte column 9 and UTF-16 character 8, `x` at byte column 14 and character 12. `index.js` loads `./check`, which the block has already loaded with the `vscode` stub, and uses no other part of the stub when it loads.

---

## Addendum: docs/build.md section

Write it after cove-check's `## Checking`, joining each paragraph into one line as the file does.

````markdown
## The editor index

`cove check --index` also prints an index of the checked program on stdout, for editors: one line for each name written in a Cove file of the program, with what the name is and where it is declared. Every module the check loads is in it, std's included, and `cove check --tests --index` gives the test build's. The diagnostics stay on stderr, and the exit status is the check's. The index is printed once name resolution has finished without an error, so a type error, or a syntax error inside a function body, still gives one, without what that error left unresolved. An error that stops the check earlier prints none: a syntax error outside a function body, an import that cannot be found, or an error of name resolution, such as an unknown module in `m::name`. The VS Code extension reads the index ([editors](editors.md#navigation-hover-and-colours)).

Each line holds ten fields, separated by tabs:

| Field | Meaning |
|---|---|
| role | `top`: a declaration at file scope or a function of an impl, which an outline lists; `decl`: any other declaration, of a field, a parameter, a type parameter, a local, a local enum's constant or a trait's function; `use`: any other name |
| file, line, column | where the name is: the file as diagnostics name it, the line from 1 and the column in bytes from 1 |
| length | the name's length in bytes |
| kind | `namespace` (a module), `struct` (also a union), `enum`, `type` (a typedef), `typeParameter`, `interface` (a trait), `function`, `method`, `variable`, `parameter`, `property` (a field), `enumMember` or `macro` |
| target file, line, column | where the name is declared, written the same way, and a declaration's own place for a declaration; an empty file and `0` and `0` when the place is not known |
| detail | for a `use`, the type of what it names as cove's messages spell it, such as `struct Point` or `int (int)`, when it is known; for the `top` line of an impl's function, the impl, such as `Point` or `Point::Area`; otherwise empty |

For `p.sum() + twice(p.x)`, with `sum` a method of `Point` in `geo.cove` and `twice` declared in `calc.h`, three of the lines are, with `|` in place of each tab:

```text
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)
```

The lines come file by file, in the build order `cove deps` prints, and within a file in the order of the names; a place has at most one line. A module's file is named as in diagnostics: relative to the project directory in a project, as the command line names it for a single file, and absolute for a module found in `COVE_PATH` or the system directory. A C declaration's file is named as libclang named it when it read the headers, absolute for a system header. Its place is where the header declares the name, or, for a declaration a macro writes, as glibc declares `sqrt` through `__MATHCALL`, where that macro is used; the header cache keeps these places. A reader takes the lines with ten fields and skips any other line, which a later version may add.

What the index leaves out: the segments of an import path before the module's name (`std` in `import std::string;`), the module before `::` of a C name (`io` in `io::printf`, with `std::libc::io` imported as `io`), C names in an import's list, attributes and their arguments, labels, macros and string pieces a `.cove` file defines, and compiler built-ins such as `__builtin_expect`. Names it knows but cannot place: members of a C struct, a C struct's tag, an enum's underlying type, and the type of an impl on a C struct, a built-in or pointer type or one instance of a generic struct. `self` points to its method's name. A method call through a trait points to the impl the call calls, not to the trait's declaration.
````

---

## Addendum: docs/editors.md changes

1. The page's first paragraph: after "checks each `.cove` file you save with `cove check` and shows its errors and warnings," add "takes you to definitions, finds references, shows types on hover, lists a file's declarations in the outline and colours names by what they are,".
2. The Settings table: the `cove.checkOnSave` row's meaning becomes `Check each .cove file when it is saved, and a file of a project or single file with no index yet when it opens; when off, no check runs and navigation has no index`.
3. "Errors and warnings on save": in the table, `cove check` becomes `cove check --index` in each row (`cove check --tests --index` for a test file, `cove check --index name.cove` for any other file), and after the table add: `The extension adds --index, and keeps the index the check prints for navigation (see below).`
4. A new section after "Errors and warnings on save":

    ````markdown
    ## Navigation, hover and colours

    The extension answers go to definition (F12, or Ctrl+click), hover, Find All References (Shift+F12), the outline (the Outline view and Ctrl+Shift+O) and semantic colours from the index of the last check ([the editor index](build.md#the-editor-index)). The first time you open a file of a project or a single file, the extension checks it, so these work before your first save.

    | Feature | What it gives |
    |---|---|
    | Go to definition | the declaration of a variable, parameter, field, function, method, type, trait or module, also one in std, and for a C name its declaration in the header |
    | Hover | the declaration's line, and for a variable, parameter, field, enum constant or macro its type, as cove's messages spell it |
    | Find All References | every use of the same declaration in the program, or in the test build for a test file |
    | Outline | the file's declarations at file scope and the functions of its impls, each with its impl |
    | Semantic colours | each name coloured by what it is, which corrects the grammar's guesses about lower-case typedefs, function pointers and macros |

    The index follows your files as saved. While a file has unsaved changes, the lines above and below those you changed since the last save keep their navigation and colours; the changed lines have none, and show the grammar's colours, until you save. A check that stops before name resolution, as after a syntax error outside a function body, keeps the last index. The program's index and the test build's are kept apart, and a test file uses the test build's. Install the extension and `cove` from the same checkout: an older `cove` rejects `--index`, and every save then shows its usage text.
    ````

5. "Limits": the grammar bullet ends with `Semantic colours correct this once a check has indexed the file.` Add a bullet: `- Navigation misses what the index leaves out ([the editor index](build.md#the-editor-index)), such as the module in io::printf for a C function, and references of a trait's method declaration find none, since each call points to the impl it calls.` (with `io::printf` in backquotes).
6. "Other editors": add the sentence `` `cove check --index` prints the same index for any tool ([the editor index](build.md#the-editor-index)); a thin language server around it is the planned route for other editors. ``

---

## Addendum: Accuracy and cost

**What the research prototype got wrong.** Its index covered 95.7 % of 17,992 identifiers at `030b979` (the 55 run tests and three generated fixtures), and 99.7 % of the definitions it gave started with the name. The misses were import path segments (310), designators (241), names in lists after `{` and `,` (87, mostly selective import lists), attributes (41) and smaller groups; 59 definitions pointed elsewhere: impl heads on C structs and built-in types, whose symbols are placed at the first impl (`Size` → `size_t {`), `Tr::m(p)` recorded as the trait instead of the impl's method, a local struct placed at `struct` instead of its name, and qualifiers misread as structs. The measurement only compared the text at the target with the name, so an alias that points to its original counted as wrong.

**This design, measured the same way** on the 54 run tests of `8cd0038` and the std modules they import (8,307 identifiers by the research's tokenizer, of which 42 are keywords or `_`): 95.5 % of the identifiers have a record, and every definition given is right. The records left out are import path segments before the module's name (201), attributes (48), the module before `::` of a C name (37), C names in import lists (32), macros and string pieces of `.cove` files (19), labels (11), compiler built-ins (11), member names inside `offsetof` (7) and 6 others. 100 records have no target: C struct members (62), C tags and enum underlying types (21), impl heads on C structs, built-in types and instances (26 with the instance heads). The 28 targets whose text differs from the name are 24 alias uses, which are right, and 4 C declarations written by glibc macros, which point to the macro's use.

What closes the research's gaps: designators through `Designator::named_field`; selective imports through `ModuleScope::imported`; the one-segment import through the `binding_loc` fix; `Tr::m(p)` through the call's `Expr::method`, recorded before names; module-less symbols given no target; a local tag placed at its name; any segment that names a module binding read as a module, so `Stack<double>::box::Size::empty()` reads `box` as the module.

**Cost**, release compiler, on the research's generated fixtures (warm, median of five): `cove emit` against `cove emit --index` took 40 against 53 ms at 5,000 lines, 90 against 113 ms at 15,500 and 173 against 242 ms at 37,000, printing 1.2, 2.9 and 6.5 MB. The header cache grew from 676 to 824 kB for a GTK program and warm runs took 2 ms longer. `parseIndex` read the 37,000-line index (75,795 lines) in about 140 ms in node 25.

---

## Notes

[^prototype]: The prototype was a copy of `8cd0038` in the scratchpad with this plan's `src/` changes and a stand-in for cove-check (`check` mapped to `emit`, and `--index` printing after resolution). Built with `make PROFILE=release`, every changed file passed `clang-tidy --warnings-as-errors='*'`, and `make test` passed 347 of 347. The parts of `test_index.sh` that need no cove-check behaviour passed against it (the 37 lines twice, the type error, the resolution error, the single file). The extension, made from the vscode-extension plan's addenda plus `index.js` and the changes above, ran in a private VS Code 1.144 with its own profile and extensions directory, offline, in a scratch workspace: go to definition reached a method, a local, a C function in its header, a field through a designator and a module; hovers showed `Point p = { .x = 1, .y = LIMIT };` with ``Type: `struct Point` ``, `int sum() const`, `int twice(int x);` and `#define LIMIT 10` with ``Type: `int` ``; references of `Point` gave its four places; the outline of `geo.cove` gave `Point` and `sum` with `Point`; semantic tokens were returned; after two lines were typed at the top, unsaved, definition still worked at the moved place and the tokens had moved down two lines; after a save the check ran again. Nothing was installed into the user's VS Code. JavaScript counts: `index.js` 154 code lines, `check.js` 13 more, `extension.js` 1 more.

[^precedent]: `print_module_graph` is the compiler's other function that writes a description of the program to stdout, and it lives in `src/modules/` with the graph it prints; `write_index` prints names and their resolution, so it lives in `src/sema/`, beside `lookup.h` and `impls.h`, whose functions it calls. The switch reuses cove-check's shape: `generate_c` already takes `check_only`, and `index` is one more flag on the same path, so `cove check` and the index cannot see different programs.

[^arenas]: Searched for a walk over every node: the resolver and the checker each walk the tree for their own stage, interleaved with scopes and diagnostics, and the backend walks it to print C; none can be reused to visit names without its stage's side effects. A new walker would need a case for every statement, expression and type kind. The `Ast` already keeps every node in one `std::deque` per kind, so reading those deques visits every name exactly once with no recursion. The research's prototype did the same and measured it on 8,500 mutated programs without a crash.

[^format]: JSON lines and one JSON document were weighed. Both need a string escaper in C++ (about 10 lines for paths and type spellings) and make the output about 40 % larger, and nothing in the five features needs nesting; JavaScript splits tab-separated lines as easily as it parses JSON. One file at a time was also weighed: references across files and definitions into other modules need the whole program, which the check has loaded anyway. The order (modules, then places) and the one-line-per-place rule make the output deterministic, which the test relies on, although `ModuleScope::symbols` is an unordered map.

[^guard]: The text check costs one comparison per record. Without it, the generated `self` parameter would declare `self` at the method's name, and the generated `Self` type would record a `use` there; with cove-check's recovery, nodes of a body that failed to parse stay in the arena, half filled, and their names fail the check or resolve to nothing. The prototype's `self` uses still point to the method's name, where the parser placed the parameter, which is the nearest thing to a declaration.

[^accuracy]: See *Addendum: Accuracy and cost*. The research counted 59 wrong targets; this design gives none in the same measurement, by refusing a target when the symbol has no module and by taking the call's `Expr::method` before the name's resolution.

[^c-places]: `clang_getExpansionLocation` already gives `read_declaration` the file of each cursor; asking it for the line and column too costs nothing. The spelling location was rejected because for glibc's macro-written declarations it points inside the macro's definition, which shows nothing about the name. The cache key holds a digest of the cove executable (`HeaderReader::cache_key`, [src/sema/c_headers.cpp:764](../src/sema/c_headers.cpp#L764)), so a cache written by a cove without the three fields is never read by one that expects them. Paths are written in full on each line; a table of files, as the cache has for types, would shrink the cache but cost about 10 lines.

[^hover]: `describe_type` is how every diagnostic spells a type, so a hover agrees with the error messages beside it. Its `struct Point` spelling differs from how Cove code names the type (`Point`), as the diagnostics already do. Showing the type for functions would repeat their declaration line; showing a declaration's own type would need the declaration's semantic type, which the AST does not keep for locals. Doc comments were left out: the user asked for type and signature, and the comment reader cost about 18 lines of JavaScript.

[^when]: Type checking runs only after resolution succeeds, and resolution fails only on errors it reports itself, such as an unknown module or a type used as a value. After such an error, members, methods and types are unknown, so an index would lose most targets; keeping the last good one is better, and the line mapping keeps it usable on lines the user did not change. A syntax error outside a body or a failed import ends the check before resolution, as cove-check decided.

[^saved]: The five features work from the saved state: the user saves to see diagnostics anyway, and between saves the line mapping keeps the unchanged lines usable. Reading unsaved text would touch the module loader (a buffer replacing a file, a buffer no module imports becoming an entry), the source reader and the header cache, about 40 lines in the research's prototype plus a cache decision, and it would need a check on every pause in typing to pay off. Completion while typing is the one feature that would want it, and it belongs to the editor-completion plan, which can work from the saved index for a name before `.` or add its own input.

[^one-process]: The index costs about 20 % on top of the check (23 ms at 15,500 lines), much less than a second process, which would read the headers and parse everything again. Running on demand, at the first F12, was rejected: the first request would wait for a whole check, and semantic colours need the index before any request. The open trigger covers the first file opened in a session; the `checks` map keeps several files of one project, opened together, from starting one check each.

[^mapping]: A full line diff (longest common subsequence) would keep records between two edited regions too, for about 25 more lines of JavaScript. The common case between saves is one edited region, which prefix and suffix comparison handles exactly. Returning no semantic tokens while a document is dirty was rejected: VS Code clears the colours when a provider returns none, so every keystroke would drop them until the next save.

[^targets]: The vscode-extension plan keys diagnostics by project, so a test-build check replaces the program's diagnostics. The index cannot share that key: saving a test file would replace the program's index with one that lacks `main.cove`, and navigation there would stop until the next save of a program file. Keying by `cwd` and arguments keeps both, at the cost that references search only the index of the document's own target.

[^binding]: The scanner reads the first segment with `expect_identifier`, which advances, and only then stores `_tok.loc`; the loop for later segments stores it before reading, so only one-segment imports were affected. `bind_name` reports a clash at `binding_loc`, so the fix also moves that diagnostic onto the name. The full suite passed with the fix.

[^tidy]: Tested with clang 18.1.3 and `-Wextra`: in `struct A { int x = 0; bool b = false; std::string f; };`, both `A{1}` and `A{.x = 1}` warn `missing field 'f' initializer`, and with `std::string f{};` neither does. The existing `CName{convert(…)}` already omits `must_use` and `noreturn`, which have initializers, and passes. The research's prototype added `std::string file;` without one.

[^overlap]: `git diff --stat main...feature/vector-types` lists 41 files; of this plan's it touches `src/main.cpp` (a `PSABI_FLAG` constant and `make_cc_command`, away from this plan's lines), `src/parse/ast.h` (the end of `Expr`, `Initializer` at line 461, and declarations after `is_discard`), `src/sema/c_headers.cpp` (`convert_unqualified` at 423 and `read_type`/`write_type` at 893–950, near but not at this plan's 881), `src/sema/check_expr.cpp` (`find_member`, hunks around 700–760, with this plan's line after 751), `src/sema/check_compose.cpp` (274–340, before this plan's 357), `src/sema/check_type.cpp` (303–330), `src/sema/types.h` (`SemType` around 34–39, three lines above this plan's `Field` change) and `src/sema/types.cpp`, plus `CLAUDE.md` and `docs/build.md` (217–248, away from this plan's lines). It adds `SemKind::Vector`, which `describe_type` spells, so details of vector values need nothing more.

[^cost]: Printing goes through one `ostringstream` per record and a `std::map` per module; at 75,795 records that is 69 ms, under a third of the check. `parseIndex` caches each path's resolution and each file's lines; without the path cache it took 250 ms. An ASCII fast path for the UTF-16 conversion was tried and saved little.

---

## Implementation Notes

- **`test_vscode.sh` follows the real part 3.** The addendum replaces three `checkTarget` assertions; the implemented vscode-extension plan's part 3 has five (its audit added the loose file in a fresh temporary directory and the library row), so all five gain `--index`. The real part 3 also drives `registerCheckOnSave` through a `vscode` stub and the real cove in a library; that stub gains `onDidOpenTextDocument`, `onDidGrantWorkspaceTrust` and an empty `textDocuments`, which the new `registerCheckOnSave` calls, the call passes an index store, and the once-only warning it expects now reads `cove check --tests --index: …`. The store records what each check hands it, and the test asserts that the two failing checks hand an empty stdout and the passing one an index holding the test file's `top` record, so `runCheck`'s `index.update` is pinned. Against the unchanged `check.js` the new part 3 fails. The addendum's `parseIndex`, `lineMapping` and `declarationOf` assertions are as written.
- **`docs/build.md`: the order of the files.** The addendum says the lines come "in the build order `cove deps` prints"; they come in `program.modules` order, which is the order of `cove deps`'s `modules:` list (`main` before `geo` in the test), not its build order (`geo` first). The section says "in the order `cove deps` lists the modules".
- **The check.js and extension.js diff applied to the real files** without other change: the real `registerCheckOnSave` keeps its `failure` comment on `checks`, and `onOpen` uses the same `checks` map.
- **Audit round 1: the check on open covers each target of a project.** The addendum's `onOpen` skipped a file while any check of its project was running (`checks.get(target.key)?.child`, the key shared by the program and the test build, as the vscode-extension plan keys diagnostics by project), and a save of the other target killed an on-open check before it reached `index.update`; so with a program file and a test file open together (a restored window), or a test file saved during the program's first check, one target got no index until its own file was saved, against *Architecture Decisions* ("a check the extension runs when a file of a target without an index opens") and `docs/editors.md`. The rule restored: every open file's target gets a check that ends, without a save. `update` now fires `onDidChange` at the end of every check that was not replaced, and stores an empty index for a target that has none (an empty index still never replaces one with records), so `has(target)` means that a check of the target ended; check.js runs `onOpen` over the open documents at each `onDidChange`. Readers: `has` is read only by `onOpen`; the stored empty index holds no file, so `entryOf` skips it and no record comes from it; the extra `changed.fire()` only makes VS Code ask for the semantic tokens again. It cannot loop: a target is checked on open at most until one of its checks ends, failing or not, and a replaced check, which never calls `update`, leaves its target to the rescan after the check that replaced it. The test, written first and failing before the fix, drives the real `registerCheckOnSave` with the real `registerIndex` in two fresh projects: a program file and a test file open together start `check --index` and then `check --tests --index`, and a test file saved during the program's on-open check runs the program's check again once the test build's ends; both targets then report `has`. Audit round 2: the empty index stored for a target with none is what ends the on-open checks of a target whose check prints nothing (a syntax error at file scope), so a third scenario opens such a file and asserts one check and `has`; with that branch removed it fails, the checks repeating at every `onDidChange`. `registerCheckOnSave`'s doc comment now states the rescan too.
- **Budget**, measured against the start point `671929a` (cove-check and vscode-extension merged), counting non-blank, non-comment lines: `src/` adds 293 code lines and removes 14, **net 279 of 290**, with 415 lines inserted of 430; `index.js` 155 of 160; `check.js` 14 more and `extension.js` 1 more, 15 of 15 (the audit's fix added one line to each of `index.js` and `check.js`); `package.json` 3 lines inserted and 2 removed. The extension's JavaScript outside `index.js` is now 167 code lines against the vscode-extension plan's own 150 (152 before this plan); this plan budgets its growth separately.
- **Docs build.** `make docs` would install MkDocs into the worktree's `build/docs-venv` over the network; the site was built instead with the main checkout's venv of the same pinned versions, `mkdocs build --strict`, which passed and has both anchors (`#the-editor-index`, `#navigation-hover-and-colours`).
- **Pre-existing build output.** clang-tidy prints `2 warnings generated.` for `src/sema/index.cpp` as for unchanged files such as `src/sema/check_expr.cpp`: suppressed findings that do not fail the gate.
- **VS Code, in a private Linux VS Code 1.144** (its own `--user-data-dir` and `--extensions-dir` in the session scratchpad, under a private X server, offline, workspace trust off), the extension loaded from `editors/vscode/` as the development path, `cove.path` the branch's release build and `COVE_HOME` the branch's `lib/`, a workspace of `tests/project/fixture` with the test's three files and a `loose/hello.cove` that imports `stdio.h` and `std::string { Str }`. Every manual row of *Expected Behaviour* passed: opening `main.cove` with no save, F12 on `sum` in `p.sum()` gave `geo.cove:12:9` after the first check; hover on `p` gave `Point p = { .x = 2, .y = LIMIT };` in a `cove` block and ``Type: `struct Point` ``; on `twice`, `int twice(int x);` in a `c` block with no type line (on `LIMIT`, `#define LIMIT 10` and ``Type: `int` ``); Shift+F12 on `Point` gave its declaration, `impl Point`, `impl Area for Point`, the import list and `main`; the outline of `geo.cove` gave `Point` (Struct), `Area` (Interface), `sum` with `Point` and `area` with `Point::Area` (Method); with two lines typed at the top, unsaved, F12 two lines lower still gave `sum` and the semantic tokens moved down two lines, none on the typed lines; after saving `int bad = ;` at the end, the diagnostic `expected an expression, found ';'` appeared and F12 still worked from the last index, and the fix cleared it; F12 on `printf` opened `/usr/include/stdio.h` at line 363, its hover the declaration in a `c` block; F12 on `Str` opened the branch's `lib/std/string.cove`, where F12 and hover on `Str` in `impl Str` and the outline (27 entries) worked from the loose file's index. Not checked: colours by eye, and the Remote-WSL window of *Verification*, which needs the user's own VS Code.
