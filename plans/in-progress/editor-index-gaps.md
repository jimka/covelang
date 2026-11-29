# Editor Index Gaps — Implementation Plan

## Overview

Go to definition, hover, Find All References, the outline and semantic colours come from `cove check --index` ([src/sema/index.cpp](../src/sema/index.cpp), printed by `generate_c` at [src/main.cpp:470](../src/main.cpp#L470)), which [editors/vscode/index.js](../editors/vscode/index.js) reads. This plan closes the navigation gaps that `.agents/ssot/editor-index.md` lists among its known gaps, as far as each can be closed with a few lines: references search both builds of a project and link a trait's function with the impl functions that define it; the index gains records for the module before `::` of a C name, import path segments, C names in import lists and labels; C struct members, C tags, an enum's underlying type and impl heads on C structs and instances get targets; `self` stops sharing its method's place; and hover shows a declaration written over several lines. It is plan 1 of the editor series (`editor-unsaved-buffers`, `editor-navigation-providers`, `editor-rename`, `editor-unused-imports`, `editor-rename-module`, `editor-extract-variable`, `editor-extract-function`, `editor-change-signature`); [What later plans may rely on](#what-later-plans-may-rely-on) lists what they can build on.

The compiler side touches the index, the import pre-pass (a place per path segment), resolution (keep the `m` that `bind_c_name` drops, resolve an enum's underlying type), the parser (where `self` is placed) and the C header reader (places of C tags and members, kept in the header cache). The extension side touches `check.js` (check both builds of a project, diagnostics kept per build) and `index.js` (stale indexes, the trait links, references over every index, multi-line hover).

**Size budget (hard).** `src/`: at most **140 code lines** of net growth (no blank lines or comments), about 210 lines in all with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **75 code lines**, about 110 in all. Tests and documents are not counted. The estimate is about 130 and 65: eleven small closures of 3 to 20 lines each, listed per step.[^budget]

---

## Decisions Made by the User

1. Editor features come from `cove check --index`, with no language server; one VS Code extension with no dependencies (no npm) (2026-11-26, `.agents/ssot/editor-support.md`, `editor-index.md`).
2. A series of plans covers the navigation gaps, document highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).
3. Refactorings (rename and the rest of the series) are refused on symbols declared outside the local project (std, `COVE_PATH` and system-directory modules, C headers) and edit only project files. Navigation (definition, references, hover) keeps working on library symbols (2026-11-29).
4. Editor features should work on unsaved buffers too, where possible, for faster feedback; this replaces "saved files only" as the goal. The work is the later plan `editor-unsaved-buffers`; this plan designs nothing that assumes saved files only (2026-11-29).

Every other choice below is this plan's and may be changed. The brief's proposals (how the trait links are encoded, how both builds are searched) were replaced where something simpler fits; each such choice is marked as the plan's in its footnote.

---

## Gap Decisions

Every gap of the known gaps of `.agents/ssot/editor-index.md`, and the editor gaps of `editor-completion.md`, `editor-scope-completion.md` and `editor-support.md` there:

| Gap | Decision | How, or why not |
|---|---|---|
| references search one check's index | close | the extension checks both builds of a project and searches every index it holds |
| a trait method's uses point to the impl, so the trait's declaration finds none | close | `implements` lines; references treat a trait's function and its impl functions as one group |
| no record for the module before `::` of a C name (`io::printf`) | close | resolution keeps the dropped segment in `NamePath::c_module` |
| no record for import path segments before the module's name | close | `Import::path_locs`; a segment points to the module of that path when the program loaded it |
| no record for C names in import lists | close | looked up as `m::name` resolves them |
| no record for labels | close | a `label` record per label and `goto` |
| no record for attributes | leave | they name no Cove declaration: their arguments are C text the compiler does not mangle, and the grammar colours them[^attributes] |
| no record for names inside a `.cove` file's macros | leave | preprocessor lines pass through uninterpreted; records need a C preprocessor in the frontend |
| no target for members of C structs, C tags | close | the header reader keeps their places, as it keeps C names' |
| no target for an enum's underlying type | close | resolution resolves it; this also fixes a Cove typedef there, which today reaches C unmangled[^enum-bug] |
| no target for the type of an impl on a C struct or an instance | close | the index looks the head's name up again |
| no target for the type of an impl on a built-in type or a pointer to one | leave | a keyword names it; nothing declares it. A pointer to a named type already has its target |
| `self` points to its method's name | close | the parser places `self` at its method's `(` |
| a hover shows one line of a multi-line declaration | close partly | hover follows brackets opened on the name's line, up to eight lines; a type on the line above the name stays unshown |
| a file under `source/` that nothing imports has no index | leave | no build loads it, and checking it alone would resolve its imports differently |
| no records between the first and last unsaved edit | leave here | `editor-unsaved-buffers` |
| doc comment heuristics (comment placement, Markdown, no docs for locals) | leave | heuristics of the extension, not navigation |
| a bound method call on a `T` has an empty detail | leave | the trait's type has `Self` unsubstituted, which would mislead completion |
| Editor completion and Scope completion gaps | leave | completion, not navigation; most need the unsaved buffer (`editor-unsaved-buffers`) or type inference in the extension |
| Editor support: a check of the test build replaces the program's diagnostics and the reverse | close | a consequence of checking both builds: diagnostics are kept per build |
| Editor support: the grammar's guesses, a library with nothing to check, diagnostics outside the workspace, the debugger and problem matcher gaps | leave | not navigation |

---

## Architecture Decisions

### The compiler fills the index; the extension combines indexes

Each gap the compiler can answer becomes a record or target in `index.cpp`, in the passes it already has: `imports()`, `declarations()`, `uses()` and the sorted lines. Each record still goes through `Indexer::record` ([src/sema/index.cpp:512](../src/sema/index.cpp#L512)), so the first record of a place wins and a place whose text is not the name gets none. Combining what several checks know (both builds, trait groups) is the extension's job, as completion already combines member and scope lines.[^precedent]

`Indexer` takes the program in its constructor (`Indexer(Program &program, std::ostream &out)`), since C tags, loaded modules and impls are program-wide; `members()` loses its parameter.

### A trait's function and its impl functions are linked by `implements` lines

After the names, among the sorted lines, the index writes one `implements` line per function of each trait impl: the impl function's place, then the place of the trait's declaration of it. Seven fields:

```text
implements|source/geo.cove|18|9|source/geo.cove|8|9
```

Here `area` of `impl Area for Point` (line 18) implements `area` of `trait Area` (line 8). Spec 3.3 has an impl define every function its trait declares and nothing else, so every function of a trait impl has a line, static ones included.[^implements]

### References search every index, by group

Find All References takes the target of the record at the cursor and widens it to its group: a trait function and every impl function linked to it, from either end. It then returns every record of every index the extension holds whose target is in the group, a `decl` or `top` record only with `includeDeclaration`. Two records that map to the same place in the file as it is now count once.

| Cursor on | Group | Found (test fixture) |
|---|---|---|
| `area` in `trait Area` | `geo.cove:8:9`, `geo.cove:18:9` | the trait's declaration, the impl's `area`, `geo::Area::area(&p)` in `main.cove` |
| `area` in `impl Area for Point` | the same | the same |
| `sum` of the inherent impl | `geo.cove:12:9` | its declaration, `p.sum()` in `main.cove` (program index) and in `geo_test.cove` (test index) |

Indexes of other projects are searched too. A project file is only ever in its own project's indexes, so they add only uses of shared library modules, which are real uses.[^all-indexes]

### Both builds of a project are checked, and an index goes stale when a file it holds is saved

`check.js` gets `targetsOf(file)`: the file's own target (`checkTarget`), and for a file under a project's `source/` the project's other build when it exists. That is the test build when a `*_test.cove` file is under `source/`, and the program when `source/main.cove` exists.

| File | `targetsOf` |
|---|---|
| `source/geo.cove`, project with `main.cove` and `geo_test.cove` | program, then test build |
| `source/geo_test.cove`, same project | test build, then program |
| `source/twice.cove` of a library (no `main.cove`) | test build |
| `source/main.cove` of a project with no test file | program |
| a `.cove` file outside any project | that file alone |

`onOpen` runs each target of an open file that has no current index; the two builds of one project share a check slot (`target.key`), so the second runs when the first ends, through the existing `index.onDidChange` → `onOpen` loop. On save, `index.outdate(file)` marks every index holding the saved file stale before the save's own check starts. A stale index still answers requests, but `index.has(target)` is false for it, so the same loop checks it again once the save's check ends. A save of a file both builds hold therefore runs two checks one after the other; a save of `main.cove` or of a test file runs one.[^both-builds]

### Diagnostics are kept per build

The state that remembers which files a check reported and which failure it showed moves from the project slot to the build, keyed by `keyOf(target)` (cwd and arguments). The running child stays per project slot. So the test build's check no longer clears the program's diagnostics of `main.cove`, and the reverse. `keyOf` moves from `index.js` to `check.js`, which `index.js` already imports from.[^diagnostics]

### C tags and members keep the place their header declares them at

`types.h` gets `struct CPlace { std::string file; unsigned line = 0; unsigned col = 0; }`, and `Field::c_place` and `TagInfo::c_place` of that type. The header reader fills them from libclang's expansion location, as `HeaderReader::record` does for C names ([src/sema/c_headers.cpp:302-306](../src/sema/c_headers.cpp#L302-L306)), through a shared `place_of(CXCursor)`. A tag takes its definition's place when the headers define it, else its declaration's. The header cache keeps both (format in [Internal Structure](#internal-structure)); its key holds the cove executable's digest, so old caches are not read.[^cplace]

### `m::` of a C name is kept in `NamePath::c_module`

`bind_c_name` ([src/sema/resolve.cpp:530](../src/sema/resolve.cpp#L530)) erases `m` so the name prints as C spells it. Before the erase it copies the segment into a new `Ident NamePath::c_module`; nothing but the index reads it. `Indexer::path` records it as a `namespace` use of the module it binds, by the same lookup `qualifiers` makes for a module segment, moved into a shared `module_use(const Ident &)`.

### Import path segments get places, and point to loaded modules

`Import` gets `std::vector<Loc> path_locs`, one per `path` segment, filled beside `path` in `parse_module_import` ([src/modules/imports.cpp:96](../src/modules/imports.cpp#L96)). `Indexer::imports` records each segment before the last, and the last when `as` renames it, as a `namespace` use. Its target is the module whose name is the path up to that segment, when the program loaded one; otherwise it has none.

| Import | Records added |
|---|---|
| `import std::libc::io;` (std::libc not loaded) | `std` and `libc`: `namespace`, no target |
| `import util::text as words;` (`util` imported elsewhere) | `util` → `source/util.cove`; `text` → `source/util/text.cove` (`words` has its record today) |

### C names in import lists are recorded as `m::name` resolves them

For a listed name that `ModuleScope::imported` lacks, `Indexer::imports` looks it up among the target module's `c_exported` names, or the module's own `c_visible` names for an `import c` list. The lookup that `resolved()` does for export lines is shared through a new `c_declared(const CDeclarations &, const std::string &)`. It returns the kind and place, or nothing. `Indexer::path`'s own C kind choice uses the same kind helper, `c_kind`.

### Labels are matched within their function by place

A `label` record (a new kind, VS Code's semantic token type `label`) is written for each `Label` statement (`decl`, its own place) and each `goto` (`use`, the label's place, or none for an unknown label). A label belongs to the function whose body holds it. Bodies do not nest, so the function is found from a map of body start offsets to end offsets.

### An impl head on a C struct or an instance is looked up again by its name

An impl head's `NamePath::sym` is the symbol collection made for the impl, which has no module and no place for a C struct, a C typedef or an instance. A new `Indexer::impl_head(const ImplDecl &)` replaces `path(impl.target, …)` in `declarations()`. When the head's symbol has no module, it records the last segment by, in order: the one Cove declaration the name names (an instance's generic, a Cove typedef of a C struct), the C struct tag for `impl struct tag`, the C typedef the module sees. It uses `find_unqualified` or `exported_declarations`, which report nothing.[^impl-head]

### An enum's underlying type is resolved

`resolve_tag` ([src/sema/resolve.cpp:277](../src/sema/resolve.cpp#L277)) calls `resolve_type(tag->enum_base)` before the members. The index then records it like any other type name, and the backend prints a Cove typedef there by its C name.

### `self` is placed at its method's `(`

`Parser::add_self_parameter` ([src/parse/parse_decl.cpp:676](../src/parse/parse_decl.cpp#L676)) gives the `self` parameter the place of the function declarator's `(` (`method->type->loc`) instead of the method's name; `Self`'s type node keeps the name's place. A use of `self` then targets that `(`: go to definition lands on the method's parameter list, hover shows the method's line, and references of `self` and of the method no longer mix. The declaration record of `self` is still dropped, since the text at `(` is not `self`.[^self]

### Hover follows brackets over several lines

`declarationOf` keeps adding lines while a `(` or `[` opened since the name's line is still open, up to `MAX_DECLARATION_LINES` (8) lines. Each later line loses the first line's indentation, and the trailing `{` and comments are dropped as today.

| Declaration | Hover shows |
|---|---|
| `int add(int a,` / `        int b) {` | `int add(int a,` / `        int b)` |
| `    struct Point {` | `struct Point` |
| `static int` / `twice(int x) {`, the name on the second line | `twice(int x)`: the line above stays a gap |

---

## Public API

The command line is unchanged. The index format (docs/build.md, The editor index) gains:

- the kind `label`, on `decl` records of labels and `use` records of `goto`s;
- `implements` lines, seven fields: `implements`, the impl function's file, line and column, the trait function's file, line and column; sorted with the `binding`, `export`, `import`, `member` and `test` lines;
- places for a C struct's members on `member` lines and on `use` records of members, and for C tags;
- `use` records for import path segments, `m` of `m::cname`, C names in import lists and an enum's underlying type;
- `self`'s target: the `(` of its method's parameter list.

Internal C++ additions:

```cpp
// src/modules/imports.h, struct Import
std::vector<Loc> path_locs;   // the place of each `path` segment

// src/parse/ast.h, struct NamePath
Ident c_module;               // resolution: the `m` of `m::name` that bind_c_name dropped; empty otherwise

// src/sema/types.h
struct CPlace { std::string file; unsigned line = 0; unsigned col = 0; };
// struct Field:   CPlace c_place;   // where a header declares a C member; empty for a Cove one
// struct TagInfo: CPlace c_place;   // where a header defines (else declares) a C tag; empty otherwise
```

Extension (`editors/vscode/`):

```js
// check.js, exported
function keyOf(target)        // moved from index.js: `${target.cwd}\n${target.args.join(' ')}`
function targetsOf(file)      // [own target, the project's other build if it exists]

// index.js, registerIndex's returned store
has(target)                   // a current (not stale) index exists for the target
outdate(file)                 // mark stale every index holding `file`
update(target, text)          // as today; also clears the target's stale mark
// parseIndex's result gains `implements`: Map from an impl function's place key to its trait function's
```

---

## Internal Structure

**Labels** (`Indexer::labels`, called from `module()` after `uses()`):

```cpp
std::map<uint32_t, uint32_t> bodies;  // a function body's start offset -> its `}` offset
// for each Decl with a body: bodies[body->loc.offset] = body->end_loc.offset
auto function_of = [&](const Loc &at) {
    auto next = bodies.upper_bound(at.offset);
    return next == bodies.begin() ? UINT32_MAX : std::prev(next)->first;
};
std::map<std::pair<uint32_t, std::string>, Loc> labels;  // (function, name) -> the label's place
// first every Label statement: labels[{function_of(loc), name}] = label.loc; record decl, kind "label"
// then every Goto: record use, kind "label", target the label found, else Loc{}
```

**`implements` lines** (written in `members()`, into `_sorted`):

```cpp
for (const ImplInfo &impl : _program.impls.all) {
    const TraitDecl *trait = impl.trait != nullptr ? impl.trait->trait_def : nullptr;
    for (const auto &[name, function] : impl.functions) {
        const Decl *declared = trait != nullptr ? find_trait_function(*trait, name) : nullptr;
        if (declared != nullptr) {
            _sorted.insert("implements\t" + target_of(function->loc) + '\t' + target_of(declared->name.loc) + '\n');
        }
    }
}
```

**Header cache lines.** A tag with a place gets a line before its `fields` line; a `fields` line now ends after its count, and each member follows on a line of its own, since a file name may hold spaces:

```text
place 3 7 8 /usr/include/x86_64-linux-gnu/bits/types/struct_tm.h
fields 3 2
5 9 9 tm_sec /usr/include/x86_64-linux-gnu/bits/types/struct_tm.h
5 10 9 tm_min /usr/include/x86_64-linux-gnu/bits/types/struct_tm.h
```

A member line is `<type> <line> <col> <name> <file>`; the writer always writes the space before the file, so an empty file reads back empty (`in.get()`, then `std::getline`). Reading a `fields` line's members moves into `read_tag_fields(std::istream &, TagInfo &, const std::vector<const SemType *> &)` to keep `read_entries` short.

**The group of a target** (`index.js`, `related`):

```js
const placeKey = t => `${t.file}\n${t.line}\n${t.character}`;
function related(target) {
    const links = [...indexes.values()].flatMap(index => [...index.implements]);
    const key = placeKey(target);
    const trait = links.find(([impl]) => impl === key)?.[1] ?? key;
    return new Set([trait, ...links.filter(([, t]) => t === trait).map(([impl]) => impl)]);
}
```

`parseIndex` builds `implements` with the same byte-to-UTF-16 conversion (`columnOf`) as targets, so the keys compare.

---

## Ordered Implementation Steps

Work in the worktree; build with `make` after each compiler step. Line counts in brackets are the step's estimated share of the budget (code lines).

1. **Places in the pre-pass, the parser and resolution** [7].
    - `src/modules/imports.h`: add `Import::path_locs` with a doc comment beside `path` (line 48). `src/modules/imports.cpp` `parse_module_import` (line 96): push `_tok.loc` into `path_locs` before each `path.push_back`.
    - `src/parse/ast.h`: add `Ident c_module` to `NamePath` after `c_decl` (line 80), with the doc comment of [Public API](#public-api).
    - `src/sema/resolve.cpp` `bind_c_name`: before `path.segments.erase(…)` (line 542), `if (path.is_qualified()) { path.c_module = path.segments[0]; }`. `resolve_tag` (line 277): `resolve_type(tag->enum_base);` before `push_scope()`.
    - `src/parse/parse_decl.cpp` `add_self_parameter`: `self.name = Ident{"self", method->type->loc};`, keeping `loc` for the `Self` and pointer type nodes.
    - Check: `make`; `grep -n 'path_locs' src/modules/imports.cpp` shows the two pushes.
2. **C places in the header reader** [30].
    - `src/sema/types.h`: add `CPlace` before `Field` (line 44), and `CPlace c_place` to `Field` and `TagInfo` (line 54), each with a doc comment. Leave `Field::loc` for Cove members.
    - `src/sema/c_headers.cpp`: add `CPlace place_of(CXCursor cursor)` (expansion location, file name through `take(clang_getFileName(…))`, empty when no file) and use it in `HeaderReader::record` (lines 302-306) for the `CName` fields. In `tag_of` (line 469) set `tag.c_place = place_of(declaration)` when the tag is new, and `place_of(definition)` when the fields are built. In `collect_fields` (line 512) give each `Field` `place_of(field)`.
    - Cache: in `write_entries` (lines 1045-1055) write a `place` line per tag with a non-empty place, then the `fields` line and one line per member, as [Internal Structure](#internal-structure) shows. In `read_entries` (lines 911-917) read `place` lines into `tags.at(index)->c_place` and read members with the new `read_tag_fields`.
    - Check: `make`; in a scratch project with `import c "time.h";` and `struct tm t = {}; int y = t.tm_year;`, run `cove check --index` twice (the second reads the cache) and see the same `property` record with `time.h`'s place both times.
3. **The index** [95].
    - `Indexer(Program &program, std::ostream &out)`, member `Program &_program`; `members()` without a parameter; `write_index` passes the program.
    - Helpers: `target_of(const CPlace &)`; `c_kind(const CName &, bool is_type)` (the kind choice of `path()` at lines 467-469 and of `resolved()` at lines 192-195); `c_declared(const CDeclarations &, const std::string &)`, returning `std::optional<std::pair<const char *, std::string>>` (kind, target), used by `resolved()`; `module_use(const Ident &)`, the module branch of `qualifiers()` (lines 485-489), returning true when it recorded; `loaded(const std::string &name)`, the module of `_program.modules` with that name, or null.
    - `imports()` (line 246): per module import, record the path segments as decided; per listed name missing from `scope.imported`, `c_declared` on `import.target->c_exported` (module import) or `_module->c_visible` (C header import).
    - `path()` (line 444): `module_use(name.c_module)` when it is not empty.
    - `declarations()` (line 301): `impl_head(impl)` in place of `path(impl.target, nullptr, true)`.
    - `uses()` TagDecl loop (line 397): for a tag reference with a name and no body, no `sym`, no local, unqualified, whose `_program.types.find_c_tag(tag.kind, name)` is found, record `use` with kind `struct` or `enum` and the tag's `c_place`; else `path()` as today.
    - `field()` (line 419) and `member()` (line 376): a member with no Cove place (`loc.file == nullptr`) takes `target_of(c_place)`; `member()` takes the target string instead of a `Loc`.
    - `labels()` and the `implements` lines of [Internal Structure](#internal-structure); `module()` calls `labels()` after `uses()`.
    - Check: `make` (clang-tidy gate); the scratch fixture of [Expected Behaviour](#expected-behaviour) prints the listed records.
4. **Index tests.**
    - `tests/project/test_index.sh`: in the first expected index, the targets of the two `self` records on source line 13 become `source/geo.cove|12|12`, and of the two on line 19 `source/geo.cove|18|13`, and the sorted part gains `implements|source/geo.cove|18|9|source/geo.cove|8|9` before the `import` line. Add a part with the gap fixture of [Expected Behaviour](#expected-behaviour) (files `box.h`, `util.cove`, `util/text.cove`, `main.cove`), checking each listed line with `grep -qxF`, and the same lines again from the header cache.
    - `tests/run/c_core/main.cove`: add `typedef uint8_t Shade;` before line 20 and write `enum Color : Shade`; `expected.txt` is unchanged (`sizeof(enum Color)` stays 1).
    - Check: `bash -e` of the two tests is part of `make test` (step 10).
5. **check.js** [20].
    - Move `keyOf` from `index.js` (line 93) to `check.js` and export it; `index.js` imports it.
    - Add `targetsOf(file)` after `checkTarget` (line 76), as the table decides: the test build exists when `fs.readdirSync(source, { recursive: true })` names a file ending `_test.cove`, the program when `source/main.cove` exists.
    - `onOpen` (line 47): run each target of `targetsOf` with no current index (`!index.has(target)`) and no running child in its slot.
    - `onSave` (line 39): `index.outdate(document.uri.fsPath)` before `runCheck`.
    - `runCheck` (line 105): keep `child` in `checks` by `target.key`; keep `files` and `failure` in a second Map, `reports`, by `keyOf(target)`.
    - Check: `node --check editors/vscode/check.js`.
6. **index.js** [45].
    - `KINDS` (line 15): add `'label'` at the end.
    - `registerIndex` (line 63): a `stale` Set of keys; `has` is `indexes.has(key) && !stale.has(key)`; `outdate(file)` adds the key of every index that holds `file`; `update` deletes the key from `stale`.
    - `parseIndex` (line 232): read 7-field `implements` lines (constant `IMPLEMENTS_FIELDS`) into a Map of place keys, converted with `columnOf`; add it to the result.
    - `placeKey` and `related` of [Internal Structure](#internal-structure); `references` (line 145) as decided, deduplicating by the file and the mapped range start.
    - `declarationOf` (line 320) as decided, with `MAX_DECLARATION_LINES` and a comment saying why eight.
    - Check: `node --check editors/vscode/index.js`.
7. **Extension tests** (`tests/project/test_vscode.sh`).
    - The stub's `Range` gets `start` (`{ line, character }`); `registerReferenceProvider` keeps the provider, as `registerHoverProvider` does; `createDiagnosticCollection` records `set` and `delete` per file.
    - Add the cases of [Expected Behaviour](#expected-behaviour) marked "test_vscode": `targetsOf`, per-build diagnostics, `outdate`/`has`, references over two real indexes (program and test build of one fixture project) with the trait group, and `declarationOf` over several lines.
8. **User documents.**
    - `docs/build.md`, The editor index: the role table (`decl` includes labels), the kind list (`label`), the target field (`self`'s `(`), the member line (a C member's place), a paragraph and example for `implements` lines, the reader's list of line kinds, the sorted lines' list, and the "What the index leaves out" paragraph, which keeps attributes, macros a `.cove` file defines, compiler built-ins and an impl on a built-in type or a pointer to one.
    - `docs/editors.md`: the save section's paragraph on what each check replaces (per build; the other build checked after a save when it holds the file, and on open), the Find All References row (both builds, trait groups), the Hover row (several lines), the paragraph "The program's index and the test build's are kept apart…", and the Limits bullet on navigation.
9. **Project documents.**
    - `ARCHITECTURE.md`: item 1 (`Import::path_locs`), item 3 (`NamePath::c_module`, `enum_base` resolved), item 6 (`CPlace`, `place_of`, the cache's `place` and member lines), item 7 (the index paragraph: the new records, `impl_head`, `labels`, `implements` lines, `self`'s place), item 9 (`targetsOf`, `outdate`, per-build `reports`, `related`, references over every index, `declarationOf`).
    - `.agents/ssot/editor-index.md` (decisions and known gaps moved there from NOTES.md on 2026-11-29), Known gaps: rewrite to what [Gap Decisions](#gap-decisions) leaves, plus [Potential Challenges](#potential-challenges)' new limits; drop "a check of the test build replaces the project's program diagnostics and the reverse" from `.agents/ssot/editor-support.md`'s gaps. Decisions: append decisions 3 and 4 of this plan, dated 2026-11-29, and this plan's choices (`implements` lines, references over every index by group, both builds checked with stale marks, diagnostics per build, `self` at `(`, C places in the header cache). Also the completion gaps it changes in `.agents/ssot/editor-completion.md` and `editor-scope-completion.md`, if any.
    - `.agents/ssot/README.md`, the **Editor index** line (CLAUDE.md imports this index): "editor features from `cove check --index`, no language server; unsaved buffers the goal, saved files for now; refactorings only on project symbols, editing project files."
10. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/check.js` |
| Modify | `editors/vscode/index.js` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `tests/run/c_core/main.cove` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/editor-support.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**Index records** (test_index; with `|` for each tab). The gap fixture, in a project `g`:

`source/box.h`:

```c
struct box {
    int w;
};

typedef struct box box_t;

int util_c(void);
```

`source/util.cove` is `import c "box.h";` and `int one(void) { return 1; }` on lines 3-5; `source/util/text.cove` is `int size(void) {` / `    return 2;` / `}`. `source/main.cove`:

```cove
import std::libc::io;
import util::text as words;
import util { util_c };
import c "box.h";
import std::types;

typedef uint8_t Byte;

enum Tone : Byte {
    DARK,
}

impl struct box {
    int width() const {
        return self.w;
    }
}

impl box_t * {
    int twice() const {
        return 2 * (*self).w;
    }
}

struct Pair<T> {
    T a;
}

impl Pair<int> {
    int first() const {
        return self.a;
    }
}

int main() {
    struct box b = { .w = 2 };
    io::printf("%d\n", b.w);
    goto done;
done:
    return words::size() + util_c() - 2;
}
```

| Case | Line expected |
|---|---|
| `std` before a module that is not loaded | `use|source/main.cove|1|8|3|namespace||0|0|` |
| `util` in `util::text`, `util` loaded | `use|source/main.cove|2|8|4|namespace|source/util.cove|1|1|` |
| `text` renamed by `as` | `use|source/main.cove|2|14|4|namespace|source/util/text.cove|1|1|` |
| listed C name | `use|source/main.cove|3|15|6|function|source/box.h|7|5|` |
| enum's underlying Cove typedef | `use|source/main.cove|9|13|4|type|source/main.cove|7|17|` |
| `impl struct box` head | `use|source/main.cove|13|13|3|struct|source/box.h|1|8|` |
| `self` | `use|source/main.cove|15|16|4|parameter|source/main.cove|14|14|const struct box *` |
| C member | `use|source/main.cove|15|21|1|property|source/box.h|2|9|int` |
| `impl box_t *` head (unchanged) | `use|source/main.cove|19|6|5|type|source/box.h|5|20|` |
| instance head `Pair<int>` | `use|source/main.cove|29|6|4|struct|source/main.cove|25|8|` |
| C tag in a declaration | `use|source/main.cove|36|12|3|struct|source/box.h|1|8|` |
| `io` before a C name | a line starting `use|source/main.cove|37|5|2|namespace|` and ending `std/libc/io.cove|1|1|` |
| `goto` | `use|source/main.cove|38|10|4|label|source/main.cove|39|1|` |
| label | `decl|source/main.cove|39|1|4|label|source/main.cove|39|1|` |
| C member line | `member|struct box|w|property|source/box.h|2|9|int` |

The same lines come from a second run, which reads the header cache. In the existing geo fixture: `implements|source/geo.cove|18|9|source/geo.cove|8|9`, and `self` in `sum` targets `source/geo.cove|12|12`. `cove build` of `tests/run/c_core` compiles `enum Color : Shade` (make test's run tests).

**Extension** (test_vscode, with the stub):

- `targetsOf` gives the five rows of the table in [Architecture Decisions](#both-builds-of-a-project-are-checked-and-an-index-goes-stale-when-a-file-it-holds-is-saved).
- After `update` of a target, `has` is true; after `outdate` of a file its index holds, false; after another `update`, true. `outdate` of a file the index does not hold leaves it true.
- Diagnostics: a program check that reports `main.cove`, then a test-build check with no diagnostics, leaves `main.cove`'s diagnostics set (no `delete` of it).
- References, with both indexes of the geo fixture (with `geo_test.cove`) loaded through `update`: from `sum`'s declaration, the uses in `main.cove` and in `geo_test.cove`, each once; from `area` in the trait, and from `area` in the impl, the same three places (with `includeDeclaration`: plus both declarations); a `self` in `sum`'s body finds only the `self`s of `sum`.
- `declarationOf(['int add(int a,', '        int b) {'], 0)` is `'int add(int a,\n        int b)'`; `declarationOf(['    int f(int a,', '          int b) const {'], 0)` is `'int f(int a,\n      int b) const'`; nine lines whose `(` never closes give eight; the existing single-line cases (lines 203-226 of the test) keep their results.

**Manual** (VS Code with the packaged extension, `make vscode`): open a project with a test file; Shift+F12 on a function both builds use lists the uses in test files and in the program; Shift+F12 on a trait's method lists the impls' functions and the calls; F12 on `io` in `io::printf` opens std's `io.cove`; F12 on `t.tm_year` opens `struct_tm.h` at the member; save `geo.cove` and see two `cove check` processes, one after the other; an error in `main.cove` stays shown after saving a test file.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if missing, run `guarded-test.sh <worktree> <log>` with `run_in_background`, and never run two heavy runs at once. It covers `test_index.sh`, `test_vscode.sh`, the run tests, the documents' code blocks and `mkdocs build --strict`.
- Budget: `git diff main -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 140; the same over `editors/vscode/` at most 75. Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `make vscode` packages the extension; the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/build.md`, The editor index: the format changes of [Public API](#public-api), the `implements` example, and the "What the index leaves out" paragraph.
- `docs/editors.md`: Errors and warnings on save (per build; the other build checked too), Navigation, hover and colours (references, hover), Limits.
- No spec, tour, rationale, README or `docs/std/` change: the language and std do not change, except the enum fix, which makes `enum E : Byte` with a Cove typedef do what spec and C already say.
- `ARCHITECTURE.md` items 1, 3, 6, 7 and 9; the `.agents/ssot/` editor area files and the index line in `.agents/ssot/README.md`.

---

## What Later Plans May Rely On

- **Every index, by group** (`editor-rename`, `editor-navigation-providers`): `related(target)` and `placeKey` in `index.js` give a declaration's group, and references read every index the extension holds. Both builds of a project are kept current: after a save, `has(target)` is false until the stale build's check ends. A refactoring that needs current indexes can wait for `onDidChange` until `has` holds for every target of `targetsOf(file)`.
- **`implements` lines** (go to implementation, rename): each impl function to its trait function; a trait's impls are the `container` fields of those impl functions' `top` records.
- **Records for every name written** in import lines (segments, aliases, listed Cove and C names), `m::` of C names, labels and impl heads (`editor-unused-imports`, `editor-rename-module`, rename): an import is used when some record in the file targets its module or a name it binds; a module path's segments have places.
- **`self`'s target is unique per method** (document highlights).
- **Library or project**: the extension holds every place as an absolute path; a place under the project's `source/` (`target.cwd` plus `source/`) is a project file and anything else a library's or a header's, which is the test user decision 3's refusal needs.
- **Unsaved buffers** (`editor-unsaved-buffers`): nothing here reads saved files beyond what the index already did. `outdate(file)` takes no save event and can be called on a buffer change; `targetsOf` and the per-build diagnostics do not depend on how a check gets its text. `parseIndex` still converts columns through the file as read from disk (`readLines`); that plan must give it the text the check read, and the `implements` keys go through the same `columnOf`.

---

## Potential Challenges

- **A stale index answers between a save and the end of the other build's check**: its places for the saved file map through `lineMapping`, so lines between the first and last change have none. Record it as a gap; refactorings wait for `has` (above).
- **Two checks per save of a shared file, and two on open**: about twice the cove time for those saves. Mitigation: only when the other build holds the saved file, one after the other in one slot.
- **`readdirSync` with `recursive` walks directories starting with `.`**, which `cove test` skips, so a test file only under `source/.x/` gives a test-build check that fails quietly with no located diagnostic, reported once. Record as a gap.
- **Header cache size**: each C member line carries its file. GTK 3 has tens of thousands of members, adding a few MB. Accept; the cache is per build directory.
- **Moving `self`'s place** could change a diagnostic placed at a parameter's name; none is known. `make test`'s diagnostics tests would show a change.
- **Resolving `enum_base`** subjects it to `warn_c_names` and deferred-use rules like any type name; a C typedef there now warns under `warn_c_names` as it does elsewhere.
- **clang-tidy's function size check** on `read_entries` and `Indexer::imports`: `read_tag_fields` and `module_use` keep them short; split `impl_head`'s lookup into `head_declaration` if the gate asks.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): the precedent for every record; `record`, `path`, `qualifiers`, `resolved`, `members`.
- [editors/vscode/index.js](../editors/vscode/index.js) and [editors/vscode/check.js](../editors/vscode/check.js): `references`, `parseIndex`, `registerIndex`, `onOpen`, `runCheck`.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `record`, `tag_of`, `collect_fields`, `read_entries`, `write_entries`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `bind_c_name`, `resolve_tag`.
- [src/sema/impls.h](../src/sema/impls.h) and [src/sema/lookup.h](../src/sema/lookup.h): `ImplInfo`, `find_trait_function`, `find_unqualified`, `exported_declarations`.
- [src/sema/collect_impls.cpp:166-209](../src/sema/collect_impls.cpp#L166-L209): how an impl head is looked up, which `impl_head` follows.
- [tests/project/test_index.sh](../tests/project/test_index.sh), [tests/project/test_vscode.sh](../tests/project/test_vscode.sh).
- [plans/implemented/editor-index.md](implemented/editor-index.md), [plans/implemented/editor-scope-completion.md](implemented/editor-scope-completion.md): the format's rules and the precedent for new line kinds.

---

## Non-Goals

- Records on unsaved lines: `editor-unsaved-buffers`.
- Document highlights, go to implementation, workspace symbols, call hierarchy, rename and the other refactorings: later plans of the series.
- Attributes, names in a `.cove` file's macros, impls on built-in types: see [Gap Decisions](#gap-decisions).
- Completion gaps, and the doc comment heuristics.
- A declaration's place range from the compiler (start and end of each declaration): hover's bracket rule covers the common case without a format change.

---

## Notes

[^budget]: Estimated shares: places in pre-pass, parser and resolution 7; C places and the cache 30; the index 95 (segments 12, listed C names 8, `c_module` 5, labels 16, C tags 8, member places 6, impl heads 20, `implements` 10, constructor and helpers 10); `check.js` 20; `index.js` 45. The precedents: editor-index added 290 code lines, editor-completion 120. A budget of 140 leaves a margin of about 10 for the clang-tidy splits named in Potential Challenges.

[^attributes]: `[[gnu::cleanup(f)]]` keeps `f` as written in C, so a Cove function there does not even compile unless exported under its own name; recording attribute names alone would give colour with no navigation, which the grammar already gives. A rename that missed an attribute argument therefore breaks nothing that worked.

[^enum-bug]: Checked on `main` at `b8fe89e`: `typedef uint8_t Byte; enum Color : Byte { RED, }` prints `enum main__Color : Byte {` into `cove_types.h`, and gcc rejects it, since `resolve_tag` never visits `TagDecl::enum_base`. Resolving it makes the printer use the typedef's C name. C typedefs there (`uint8_t`) work today and keep working.

[^precedent]: Precedent: every record type of `index.cpp` is added as a pass over the module's arenas and kept through `record`; new line kinds (`block`, `binding`, `import`, `keyword`) came with editor-scope-completion as lines with their own first field and field count, which readers skip when unknown (docs/build.md). The extension already merges indexes for completion (`moduleNames` follows `passes` lines; `entryOf` picks any index holding a std file).

[^implements]: The brief proposed links between trait declarations and impl functions without fixing the encoding; this plan's choice is a separate line kind. A twelfth field on the impl function's `top` record was rejected: readers take only lines of ten or eleven fields as names, so an older extension would drop every impl function's record. A line from the trait's side listing all impls would vary in length. Links between the impl head and the trait are not needed: `impl Area for Point` already records `Area` as a use of the trait.

[^all-indexes]: The brief proposed covering both builds; searching every held index is this plan's choice, simpler than filtering by project. A file under a project's `source/` is always checked through its project (`checkTarget`), so another project's index never holds it; another project's index can add uses of a std or `COVE_PATH` module, which are real uses of that library. Duplicates come from a file both builds hold, removed by comparing the mapped place.

[^both-builds]: Running the other build only when its index holds the saved file keeps one process per save for `main.cove` (only the program holds it) and for test files (only the test build). The test build is assumed to exist only when a `*_test.cove` file is found, so a project without tests never runs a `cove check --tests` that fails with "no `*_test.cove` files". The editor-index plan's "one process per save" was a plan choice, not the user's.

[^diagnostics]: With both builds checked after a save, keeping diagnostics per project slot (today) would let the second check clear the first's: the test build's check would remove `main.cove`'s errors after every save of a shared file. Keeping them per build fixes that and closes the "Editor support" gap. A file both builds hold gets each build's diagnostics in turn; they are the same module's errors, so the last one shown is right. A quiet second check (index only) was rejected: a file opened later whose own build had been checked quietly would show no diagnostics until its next save.

[^cplace]: `CName` keeps its own `file`, `line` and `col`; moving it to `CPlace` would touch the cache and index lines for no behaviour change. A member's file is stored per member, not taken from its tag, because `Field` does not know its tag and a member can come from an `#include` inside a struct body.

[^impl-head]: Recording the head in collection (`collect_impls.cpp` finds the Cove symbol, C typedef or tag there) would need a new field per kind on `NamePath` or `ImplDecl`. The index repeats the lookup in about 20 lines with lookups that report nothing; `lookup_module_level` is not used because it reports an error for a qualified name that names a C typedef.

[^self]: The method's `(` is where Cove declares `self` implicitly (spec 3.1). Today `self`'s target equals the method's own place, so references of a method listed every `self` in its body and the reverse. Pointing `self` nowhere was rejected: go to definition and references on `self` would stop working, while they are useful within a method.

---

## Implementation Notes

- **Budget.** Final, after the audit and the user's trim: `src/` grew by 146 code lines by the Verification formula, 6 past the 140 the plan sets; `editors/vscode/` by 77, 2 past its 75, which the user accepted (2026-11-29) with the fix of audit round 3's finding. Before the trim `src/` was at 151. On the user's request (2026-11-29) it was trimmed by sharing code, not by dropping features: `impl_head` now looks a head up as collection does, through the new `c_typedef_name` (the C typedef with its place, which `c_typedef_type` now returns the type of) and `lookup_module_level`, instead of repeating their binding and lookup logic; the binding record of an import moved into `import_path`; `c_tag_use` was folded into the `uses` loop, whose `path` call records nothing where the C tag's record was kept; and a local alias went from the cache writer. What stays past 140 is new behaviour rather than repetition. At the first measurement the overrun was spread over the index's helpers rather than one piece: `c_declared`, `c_kind`, `module_use`, `field_target`, `target_of(CPlace)` and `loaded` (about 30 lines, which the plan's 10 for "constructor and helpers" underestimated), `impl_head` (about 20, as estimated), the header cache's member lines with `read_tag_fields` (about 25) and `labels` (about 20). After trimming (a qualified head handled through the same lookups, `c_declared` for a header list's names, `resize` in `read_tag_fields`) nothing shorter kept the code readable.
- **The enum fix is its own commit.** Resolving `TagDecl::enum_base` fixes a bug that exists without the index (a Cove typedef there reached C unmangled), so it is a code commit of its own, with the `c_core` test, before the index's.
- **`labels` keeps only body starts.** The plan's map of body start to end offset never read the end, so `Indexer::labels` keeps a `std::set` of the starts; the function holding a label or `goto` is the body that starts last before it.
- **`impl_head` covers qualified heads.** For `impl m::Pair<int>` or `impl m::box_t` it looks the name up through `exported_declarations` and m's `c_exported`, as `m::name` resolves, rather than `find_unqualified` and the module's `c_visible`, which only fit an unqualified head.
- **A C-header import's list.** `Indexer::imports` used to skip every import with no target, a C header's included; it now records a module import's binding only when it has a target, and looks a listed name up in the target's `c_exported`, or the module's `c_visible` for `import c "h" { __foo };`.
- **`implements` in `parseIndex`.** `implements` is a reserved word in strict-mode JavaScript, so the Map is built as `links` and stored as the index's `implements` property; a `placeOf` helper converts both places of the line and now also a record's target.
- **References deduplicate by the mapped place** through a Map keyed by `placeKey` of the file and the Location's start, read as `range.start.line` and `range.start.character`, since VS Code's `Position` has them as getters, which a spread would miss.
- **Extension test stub.** Besides the plan's changes (Range `start`, the reference provider, recorded diagnostics), the stub gained `vscode.Location`, which references now builds for the first time in a test, and the library test's hand-written store gained `outdate`, which `onSave` now calls.
- **Audit round 1, references across indexes of different ages.** Invariant restored: a place taken from an index is compared, and shown, only as it is in the file now, mapped through the lines that index read (`lineMapping` against `currentLines`: an open document's text, else the file on disk). Its readers are `references` (each record's target and its own place, and the cursor's target), `related` (the `implements` places, now kept as place pairs rather than keys) and `locationOf`, which `definition` uses (it used to map only through an open document, so a stale index's place in a closed file kept its old line). `currentPlaces` builds each file's mapping once per request, so the comparisons stay cheap, and gives null for a place on a line edited since its index read the file: such a record is neither matched nor shown, and an `implements` link with such an end is left out, so no null enters a group. So `related` takes the cursor target's current key and the place function (`related(key, now)`), not the plan's `related(target)`, which later plans should call as `references` does; and `has` is not false until the stale build's check ends in every case, as What Later Plans May Rely On says, but only when that check prints an index (see the known gap). `has()` still counts an index current after a check that printed none, since keeping it stale would repeat that check after every check; the known gap says so, with the other cases in which a stale index keeps answering.
- **Audit round 2.** The first fix still placed a record through `locationOf`, whose fallback put a record on an edited line at its old line, and let a link with a null end put null into a trait's group, which then matched every record whose target was on an edited line. `references` now maps each record's own place through `currentPlaces` too and skips it when null, and `related` drops links with a null end; a test of a save that edits lines in place (a swapped `self.x + self.y`, a comment after `area`'s head, the test build left stale) pins both, and failed against the round-2 code.
- **Audit round 1, coverage.** The gap fixture of `test_index.sh` gained a C header's list (`import c "box.h" { __box_secret };`), a qualified impl head (`impl util::box_t`) and a C enum tag named without a body; all three gave their records with no code change.
- **Manual checks not run.** The plan's manual VS Code checks (two checks after saving `geo.cove`, F12 on `io` and `tm_year`, diagnostics surviving a test file's save) need VS Code, which this headless run does not have; `test_vscode.sh` covers the same paths through its stub (the two checks in turn, references over both builds, per-build diagnostics), and `test_index.sh` the records F12 follows.
- **Audit round 3 and the user's decision (2026-11-29).** Round 3 found that the round-1 fix made Find All References return nothing when the declaration's line was inside a buffer's unsaved edits, since the cursor's target then maps to no current place. Invariant: each index's targets agree with each other, so a target with no current place still compares raw within its own index. When the cursor's target maps to null, `references` searches only the cursor's index, compares raw targets there, with no trait group, as main did, and still shows each record where it is now, or skips it. A stub test with an unsaved geo.cove buffer pins it and failed against the round-3 code. The user chose this fix over a known gap, accepting the extension's budget overrun.
- **What later plans call instead of `related(target)`.** The plan's "What Later Plans May Rely On" promised `related(target)`. index.js now exports `related`, `currentPlaces` and `placeKey`. A later feature takes the record at the cursor with its index (`recordAt`), makes `const now = currentPlaces()` once per request, maps the target with `now(index, record.target)`, and calls `related(placeKey(place), now)`; this gives the group's keys in the files as they are now. A record of index `i` is in the group when `now(i, r.target)` is not null and its `placeKey` is in the set. A null place means the target's line was edited since `i` was read: compare raw targets within the cursor's index instead, as `references` does. `has(target)` is false from a save until that build's check ends only when the check prints an index. After a check that printed none it is true again, although that index predates the save. A refactoring must therefore also check that no index holding a file it edits predates that file's last save, or simply refuse while any file has unsaved changes.
