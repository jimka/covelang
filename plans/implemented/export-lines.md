# Export Lines — Implementation Plan

## Overview

Re-exports move out of `import` lines into export lines of their own, and `import c` becomes private to its module. After the imports, before any declaration, a file may write:

```cove
import std::libc::io { FILE, stdout, EOF };
import std::error;
import c "zlib.h" link "z";
export { FILE, stdout, EOF };   // names an import list binds
export std::error;              // a module, by its full path
export c "zlib.h";              // a C header
```

An export line names something an import line of the same file brings; it imports nothing itself. `export import …` becomes an error that gives the line to write. A module's own `import c` names are no longer visible to its importers unless an `export c` line or an export list passes them on.

The change is mostly a new spelling feeding the structures re-exports already use. The import pre-pass ([src/modules/imports.cpp](src/modules/imports.cpp)) reads export lines and marks the import line each names: `Import::passes_whole`, or a name in `Import::passed_names`. `Import::passes_on` ([src/modules/imports.cpp:269](src/modules/imports.cpp#L269)), the `m::name` depth search, `Module::reexports`, impl scope, `{ * }`, the backend's includes and the C fold read those marks as they read `export import` today. New code is limited to:

- the export lines' parse and errors;
- the own-versus-exported split of a module's C names (`Module::c_own`, [src/sema/c_headers.cpp:2012](src/sema/c_headers.cpp#L2012));
- one hint for a private header's name ([src/sema/names.cpp:88](src/sema/names.cpp#L88));
- the export lines as uses of their imports ([src/sema/unused_imports.cpp:86](src/sema/unused_imports.cpp#L86));
- index records, `cove deps` and the editor.

`lib/std` migrates: 27 `export import` statements, plus 32 `export c` lines in its 17 binding modules. Tests and every document CLAUDE.md names change with it.

Every path and line number below is as on `main` at 07d5e57f.

**Size budget (hard), in `src/`, counted by `## Verification`'s size formula; tests, documents, `lib/`, `tools/` and `editors/` are not counted:**[^budget]

- **added: at most 320 code lines** (neither blank nor comment);
- **added: at most 480 lines** in all, comments and blank lines included;
- **net: at most +290 code lines.**

---

## Decisions Made by the User

All of 2026-12-03. They replace parts of the user decisions of 2026-11-18 and 2026-11-19 in `.agents/ssot/re-exports.md` and of 2026-11-14 in `.agents/ssot/c-headers.md` (step 7 says which).

1. Re-exports move to lines of their own: `export { a, b };` names what a module passes on, and `import` lines only say what the module uses. This replaces `export import m { … };`.
2. A whole module is passed on by its full module path, `export std::types::integer;`, not by the name its import binds. This replaces `export import std::types::integer;`.
3. A whole C header is passed on with `export c "zlib.h";`.
4. Export lines stand after the imports, before anything else.
5. A listed name passes on its source module's impls whole, as `export import m { n }` does today.
6. A module's own non-`static` declarations stay exported by default; export lines name only what comes from elsewhere.
7. `import c "h";` becomes private to its module. Its names are no longer visible to the module's direct importers (spec 2.2's "second exception" goes), only through `export c "h";` or a name in `export { … }`.
8. One change for all of the above: the research report `research/export-lines.md`, then this plan.

Everything under `## Architecture Decisions` that the list above does not state is a plan choice, open to change.

---

## Architecture Decisions

### An export line marks the import line it names; everything downstream reads the marks

The pre-pass attaches each export line to an import line of its file, by the text of the file alone, right after scanning (`attach_exports`). Attaching sets one of two marks on that import line:

- **`passes_whole`**, set by `export a::b;` and by `export c "h";`;
- **a name in `passed_names`**, set by each entry of `export { … }`.

`Import::is_export` goes. `Import::passes_on(name)` becomes `passes_whole || name in passed_names`. Each reader of `is_export` reads the marks instead.[^precedent]

| Export line | Marks |
|---|---|
| `import std::types::integer;` + `export std::types::integer;` | the import: `passes_whole` |
| `import c "zlib.h" link "z";` + `export c "zlib.h";` | the `import c` line: `passes_whole` |
| `import std::error { Error };` + `export { Error };` | `import std::error`: `passed_names = {Error}` |
| `import net::tls as t;` + `export { t::Session };` | `import net::tls`: `passed_names = {Session}` |
| `import c "zlib.h";` + `export { deflate };` | no import line; `deflate` is a C name of the file's own headers, folded by the C reader |

`Module::reexports` follows every import line that passes anything on, as it follows every `export import` today. So decision 5 holds for every entry of an export list that names an import line: its module's impls pass on whole.

### An export line names an import line of its file and imports nothing

`export a::b;` needs an import line of the file whose path is `a::b`. That line may have an `as`, a list or `{ * }`. `export c "h";` needs an `import c "h";` line with the same spelling, and takes no `link` or `pkg`.[^no-import] A path that matches no import is an error that gives the line to add.

A bare path always names a module, so the syntax decides: `export std::error::Error;` is the error above. When the path without its last segment is an import of the file, the message gives the list form instead (table in `### The errors and their texts`).

The cost falls on modules that import something only to pass it on. A binding module becomes two lines, `import c "zlib.h" link "z";` and `export c "zlib.h";`. `std::types` writes each of its three paths twice. This is question 1 for the user.

### `export` is a reserved keyword

`export` joins the lexer's `KEYWORDS`, as `import` is. The scanner and the parser test it as a keyword. `[[export]]` keeps working, because an attribute name may be a keyword ([src/parse/parser.cpp:956](src/parse/parser.cpp#L956)), as `[[inline]]` already shows. An `export` among the declarations is always the error `export lines come right after the imports, before any declaration or preprocessor line (spec 2.1)`.[^keyword] The cost is that a C declaration named `export` cannot be named from Cove. This replaces the 2026-11-18 decision that `export` is a word only before `import`, so it is question 2 for the user.

### Placement: imports, then export lines, then the rest

The scanner reads `import` and `export` statements while either comes. Once it has read an export line, an `import` is the error `imports come before export lines (spec 2.1)`. It reports this without stopping and still reads the import, so its module still loads.

The parser's tokens start after the last `;` of the section, export lines included. That is the new field `ImportSection::end`, replacing `imports.back().end.offset + 1` in `lex_module` ([src/parse/parser.cpp:91](src/parse/parser.cpp#L91)).

### The entries of an export list

An entry is `n` or `m::n`.

- **`m::n`.** `m` must be a module name that one of the file's import lines binds: its last segment, or its `as` alias. The entry marks that import line with `n`. It names whatever `m::n` names (spec 2.5), a Cove declaration or a C name `m` passes on.
- **A bare `n` that an import list of the file binds by its own name** marks that import line with `n`, as `import std::error { Error }; export { Error };` does.
- **Any other bare `n`** is taken for a C name of the file's own `import c` headers. The C reader folds it into what the module passes on. Collection checks it once declarations are known.

| Entry, with the file's imports | Result |
|---|---|
| `export { Error };` with `import std::error { Error };` | passes `error`'s `Error` and `std::error`'s impls |
| `export { error::message };` with `import std::error;` | passes `message` |
| `export { deflate };` with `import c "zlib.h";` | passes the C name `deflate` |
| `export { z };` with `import other { z as w };` | error: `'z' … no import list … write 'export { other::z };'` (collection) |
| `export { w };` with `import other { z as w };` | error at `w`: it is `other::z` renamed; write `export { other::z };` |
| `export { k };` with `import geo { * };` and `geo` declaring `k` | error: write `export { geo::k };` |
| `export { area };` where the file declares `area` | error: the module exports its own declarations already |
| `export { FILE };` with `import std::libc::io;` and no list | error: write `export { io::FILE };` |

A name that `*` brings, or a C name a direct import passes on, is spelled `m::n` or listed in its import line. The pre-pass then knows each entry's import line from the text alone, which `Module::reexports` needs before any declaration is read.[^bare-entries]

`as`, `*`, an empty list and a name containing `__` are errors at the entry. A list names no tag, as a re-export list names none today.

A name listed twice, or listed from a module the file also passes on whole, is not an error. Two different declarations reaching an importer under one name are reported where the importer uses `m::x`, as for two whole exports today.[^duplicates]

### A module's own C names: `c_own` is what it sees, `c_exported` what it passes on

`Module` gets `CDeclarations c_own`: the C names its own `import c` lines make visible to it, after its `__` lists. `HeaderReader::read_exports` ([src/sema/c_headers.cpp:2012](src/sema/c_headers.cpp#L2012)) fills `c_own` where it fills `c_exported` today. It merges a line's names into `c_exported` only when that own `import c` line `passes_whole`.

`export_own_names` then:

1. trims `c_exported` to the names `c_own` holds, so an unlisted `__` name a line's entry carries is dropped;
2. copies from `c_own` the `__` names that an exported `import c` line lists;
3. copies each bare export-list entry that names no import line, and adds it to `c_listed`.

`c_visible` becomes `c_own`, plus each direct import's `c_exported`, plus the command line's macros ([src/sema/c_headers.cpp:3482](src/sema/c_headers.cpp#L3482)). `c_exported` keeps its meaning for every reader of another module's names: what importers see and what `m::name` reaches.[^c-own]

Privacy concerns names only. An importer's generated C still includes the header, because a module's C file holds its imports' headers at any depth (spec 2.4). So the header's macros and tags still apply there, and a wrapper may return a C type it does not pass on. An importer holds such a value with `auto`, and spelling the type gets the warning below.[^wrapper-types]

### The warning for a name of a private header names the module and its line

`where_to_find` gets a branch between the exposing-module branch and the file branch. It applies when the header line that brings the name belongs to another module whose `c_own` holds the name (`find_in_c_file`'s `line->module`). The warning then names that module and its `import c` line:

```text
'deflate' is not visible here; module 'zlib' imports "zlib.h" but does not export it: write 'import c "zlib.h";' here, or 'export c "zlib.h";' in module 'zlib' (spec 2.2)
```

The `or 'export c …' in module …` part is written only when that module is in the source root, since a library module cannot be edited. Without the branch, the file branch would say that a header "includes but does not make visible" the name, which is wrong for this case.[^hint]

### C name warnings: a name an export list passes on is quiet

`add_listed` reads `passed_names` where it reads an `export import` list today. An own-header C name listed bare goes into `c_listed` too (`export_own_names`). That follows the existing plan choices "a module's own list counts as its own" and "any quiet path wins": the name is quiet in the module and in its importers. A header passed on with `export c` adds nothing to `c_listed`, as a module's own headers add nothing today. This is question 5 for the user.

### Unused imports: an export line is a use of the import it names

`ImportUses` judges every module import, the ones export lines name included. The plan choice "never `export import`" goes. Each export line marks used:

- the import line it names;
- for a bare entry bound by an import list, that list entry.

An `m::n` entry marks the import of `m` but not a list entry of `n`, which the export does not use. A `*` that nothing uses is reported, also on a line an export names, because the export passes the module on without it. `import c` lines stay unjudged.

### Index and editor

**Index records (step 6):**

- An **`exportstmt`** line, eleven fields: `exportstmt`, the file, the line and column of the `export` and of its `;`, of its path's start and end (`0` and `0` without a path), and its path joined by `::` (empty without one).
- A module path's segments get the `use` records of an import path (`namespace`, to the module the path up to it names).
- A list entry's `m` gets a `use` record and a `qualifier` line, as a module name before `::` does elsewhere, and its name a `use` record to what it names.

**Index record (step 4):** a **`cprivate`** line, seven fields like `cname`: each C name of `c_own` that the module does not pass on. Today a file's own C names reach completion through its own `export` lines, and decision 7 takes them out of those lines. Writing only the names not passed on keeps the index from listing a binding module's header twice.[^cprivate]

**Editor (step 6):**

- `module.js`'s `importsOf` also returns each export line's path, marked as binding no name. A module move then rewrites `export a::b;` and leaves the uses before `::` to the import line.
- `signature.js`'s `importing` counts export lines, so change signature does not take `export { f }` for a use of `f`'s address.
- Completion after `export ` offers the next segment of the file's import paths. Inside `export {`, it offers the module names the file binds, the names its import lists bind by their own names, and its `cprivate` names. After `m::` inside the list, the existing `m::` completion answers. The four `IMPORT_*` regular expressions lose `(?:export\s+)?`.
- The grammar's import rule begins at `export` or `import`.

### `cove deps` prints export lines as written

`print_module_graph` ([src/modules/module_graph.cpp:794](src/modules/module_graph.cpp#L794)) prints each import as `import …`, then each export line as `export a::b`, `export c "h"` or `export { a, m::b }`, through `Export::text()`.

### `export import` is lowered during the migration, then an error with the replacement

While std and the tests migrate (steps 2 to 4), the scanner turns each `export import …` into its import line plus the export line it means (`legacy_export`). Downstream code sees only the new model. Step 5 replaces the lowering with an error built from the same `legacy_export`:

```text
'export import' is no longer Cove: drop 'export' here and add 'export { Error };' after the imports (spec 2.2)
```

`legacy_export` gives:

- `export a::b` for a path without a list, with `{ * }` or with an empty list;
- `export c "h"` for a C header;
- `export { … }` for a list, each entry bare, or `binding::name` where it has an `as`.

### The errors and their texts

All of them are `error`, not `fatal`, so a file reports them all; a malformed line stays a `fatal` `expected …`.

| Input | Stage | Message |
|---|---|---|
| `import lib;` after an export line | scanner | `imports come before export lines (spec 2.1)` |
| `export lib;` after a declaration | parser | `export lines come right after the imports, before any declaration or preprocessor line (spec 2.1)` |
| `export nope;`, `nope` not imported | attach | `'nope' is not a module this file imports; import it first: 'import nope;' (spec 2.2)` |
| `export lib::thing;` with `import lib;` | attach | `'lib::thing' is not a module this file imports; to pass on the name 'thing', write 'export { lib::thing };' (spec 2.2)` |
| `export c "zlib.h";`, no such import | attach | `'zlib.h' is not a header this file imports; import it first: 'import c "zlib.h";' (spec 2.2)` |
| `export c "stdio.h" link "z";` | scanner, at `link` | `'link' belongs on the 'import c' line, not on 'export c' (spec 2.2)` (and `'pkg'` alike) |
| `export { };` | scanner, at `{` | `an empty export list passes nothing on (spec 2.2)` |
| `export { * };` | scanner, at `*` | `'*' cannot be listed after 'export'; 'export a::b;' passes a module on whole (spec 2.2)` |
| `export { a as b };` | scanner, at `as` | `an export list cannot rename with 'as': importers reach a name by its own name (spec 2.2)` |
| `export { __x };` | scanner | `a listed name may not contain '__' (spec 3.6); 'export c "h";' passes on the '__' names its 'import c' line lists (spec 2.4)` |
| `export { q::z };`, `q` bound by no import | attach | `'q' is not a module name this file's imports bind (spec 2.5)` |
| `export { w };` with `import other { z as w };` | attach | `'w' is 'other::z' renamed with 'as'; write 'export { other::z };', as importers reach a name by its own name (spec 2.2)` |
| `export { lib::nope };` | collection | today's `module 'lib' has no declaration named 'nope'` (`lookup_exported`) |
| `export { lib::s };`, `s` static | collection | today's `'s' is static in module 'lib'` |
| `export { own };`, the module declares `own` | collection | `'own' is declared in this module, which exports it unless it is static; an export list names what comes from imports and C headers (spec 2.2)` |
| `export { k };`, `geo { * }` brings `k` | collection | `'k' is bound by no import list of this file; write 'export { geo::k };' (spec 2.2)` |
| `export { missing };` | collection | `no import or C header of this file gives 'missing' (spec 2.2)` |
| `export import std::error { Error };` | scanner (step 5) | `'export import' is no longer Cove: drop 'export' here and add 'export { Error };' after the imports (spec 2.2)` |

The collection messages come from `check_exported_names`, called at the end of `bind_imports` ([src/sema/collect.cpp:510](src/sema/collect.cpp#L510)). The `geo::k` hint names the first import line, in file order, whose module reaches the name, as a Cove declaration or a C name it passes on.

---

## Public API

```cpp
// src/modules/imports.h

/** An entry of an export list, `n` or `m::n` (spec 2.2). */
struct ExportedName {
    std::string qualifier;  // `m` of `m::n`; empty for a bare name
    Loc qualifier_loc;
    std::string name;
    Loc loc;

    /** The import line it passes `name` on from, set by attach_exports; null for a C name of the file's own headers. */
    const Import *import = nullptr;
};

enum class ExportKind : uint8_t {
    Module,   // export a::b;
    CHeader,  // export c "h";
    List,     // export { n, m::k };
};

/** One export line (spec 2.2). */
struct Export {
    ExportKind kind = ExportKind::Module;
    Loc loc;  // its `export`
    std::vector<std::string> path;  // Module
    std::vector<Loc> path_locs;
    std::string header;  // CHeader, without quotes
    std::vector<ExportedName> names;  // List
    Loc end;  // its `;`

    /** The import line it names, set by attach_exports (Module, CHeader); null when none matched (reported). */
    const Import *import = nullptr;

    /** The line as `cove deps` prints it and messages quote it, without `;`: `export a::b`, `export { a, m::b }`. */
    std::string text() const;
};

struct Import {
    // `bool is_export` is removed.

    /** `export a::b;` or `export c "h";` names this line: it passes on everything it brings (spec 2.2). */
    bool passes_whole = false;

    /** The names export lists pass on through this line, `n` of `export { n }` or `export { m::n }` (spec 2.2). */
    std::vector<std::string> passed_names;

    /** True if an export line names this line, whole or for a name (spec 2.2). */
    bool passes_any() const;

    /** True if this line passes `name` on: whole, or `name` is one of passed_names (spec 2.2). */
    bool passes_on(const std::string &name) const;
    // … other members unchanged
};

struct ImportSection {
    std::vector<Import> imports;

    /** The export lines, after the imports (spec 2.1, 2.2). */
    std::vector<Export> exports;

    /** The offset after the section's last `;`, its export lines' included; 0 for a file with neither. */
    uint32_t end = 0;
};

// src/program.h, struct Module
/** The C names its own `import c` headers make visible to it, after its `__` lists (spec 2.4); private unless an
 * export line passes them on (spec 2.2). */
CDeclarations c_own;
```

The comments of `Module::c_visible`, `c_exported`, `c_listed` and `reexports` ([src/program.h:93](src/program.h#L93), [:141](src/program.h#L141)–[:164](src/program.h#L164)) are rewritten to these meanings. `c_exported` holds what the module passes on, `c_visible` holds `c_own` plus its direct imports' `c_exported`, and `reexports` holds the modules its import lines marked by export lines reach.

---

## Internal Structure

The scanner loop ([src/modules/imports.cpp:33](src/modules/imports.cpp#L33)):

```cpp
void scan(ImportSection &out) {
    bool after_export = false;

    while (_tok.is("import") || _tok.is("export")) {
        if (_tok.is("export") && !peek().is("import")) {
            out.exports.push_back(parse_export());
            after_export = true;
        } else {
            if (after_export) {
                error(_tok.loc, "imports come before export lines (spec 2.1)");
            }

            out.imports.push_back(parse_import(out));  // steps 2–4: an `export import` also pushes legacy_export
        }

        out.end = _last_semicolon.offset + 1;
    }
}
```

`scan_import_section` calls `attach_exports(out)` after `scan`, once `out.imports` has stopped growing, so that the `const Import *` it stores stay valid.

`attach_exports`, by kind:

```text
Module:  line.import = the module import whose path equals line.path; mark passes_whole
         none: if an import's path equals line.path minus its last segment, the "to pass on the name" error,
               else the "import it first" error
CHeader: line.import = the C import whose header equals line.header; mark passes_whole; none: error
List, each entry:
  qualified: the module import whose binding equals the qualifier; push name to passed_names; none: error
  bare:      the module import with a list entry whose binding equals name:
                 entry renamed (name != binding): error, else push name to passed_names
             none: leave entry.import null (a C name of the file's own headers)
```

`export_own_names` and its helper, beside `drop_unlisted` in `c_headers.cpp`:

```cpp
/** Copy the typedef, value or macro `name` of `from` into `to`; false if `from` has none. */
bool copy_c_name(const CDeclarations &from, CDeclarations &to, const std::string &name);

void export_own_names(Module &module) {
    erase_names(module.c_exported, [&](const std::string &name) { return !module.c_own.has(name); });

    for (const Import &line : module.imports.imports) {
        // an exported `import c` line's listed `__` names
    }

    for (const Export &line : module.imports.exports) {
        // each entry with import == nullptr: copy_c_name, and on success c_listed.insert
    }
}
```

`check_exported_names(Module &)` in `collect.cpp`. It goes through every export list entry:

- An entry whose import line has a target and a qualifier goes through the C-name test and `lookup_exported`, as `bind_selected_names` does ([src/sema/collect.cpp:416](src/sema/collect.cpp#L416)).
- An entry bound by a list is already checked by that list.
- An entry with no import line and no `c_own` name gets one of the three collection errors above:
    - `module.scope.find_own(name)` decides the "declared in this module" message;
    - else the first import whose target has `exported_declarations(target, name)` non-empty, or `target.c_exported.has(name)`, gives the `m::n` hint;
    - else the "gives" message.

`ImportUses` gets `export_lines()`, called in its constructor. For each export line it marks the `Use` of `line.import`, or of `entry.import`, whole. For a bare entry it also marks the list entry whose binding is the entry's name.

---

## Ordered Implementation Steps

`make test` passes at the end of every step. Run it only through the memory guard (the user's standing rule), never directly.

### 1. `export` becomes a keyword

1. [src/lex/lexer.cpp:23](src/lex/lexer.cpp#L23): add `"export"` to `KEYWORDS`.
2. [src/modules/imports.cpp:78](src/modules/imports.cpp#L78) `at_export_import`: `_tok.is("export") && peek().is("import")`, with its comment.
3. [src/parse/parser.cpp:584](src/parse/parser.cpp#L584) `reject_unsupported_keyword`: `tok.is("import")` keeps its message. A new test `tok.is("export")` gives `export lines come right after the imports, before any declaration or preprocessor line (spec 2.1)`. The identifier test goes.
4. [tools/vscode/gen_grammar.py:26](tools/vscode/gen_grammar.py#L26): add `"export"` to `keyword.other.cove`. Regenerate the grammar: `python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > editors/vscode/syntaxes/cove.tmLanguage.json`.
5. [editors/vscode/completion.js:498](editors/vscode/completion.js#L498): drop `.concat(outer ? [] : ['export'])`, since `export` now comes with the index's keywords. Drop "and `export` at file scope" from `scopeNames`' comment.
6. [tests/project/test_vscode.sh:967](tests/project/test_vscode.sh#L967): `export` is offered at both places, as every keyword is. [:1119](tests/project/test_vscode.sh#L1119)–1120: the hand-written index has no keyword lines, so `impItems('import std::io as ')` gives `[]`, and the comment says so.
7. [tests/run/reexports/mid.cove:7](tests/run/reexports/mid.cove#L7): the local `export` becomes `quadrupled`, and the comment above it goes.
8. `tests/errors/export_import_after_decl/expect`: the new parser message.

Check: `grep -n '"export"' src/lex/lexer.cpp` finds the table entry; `make test`.

### 2. The export model and export lines, `export import` lowered to it

1. `src/modules/imports.h`: the `Public API` above. `is_export` goes.
2. `src/modules/imports.cpp`:
    - `scan` as in `Internal Structure`.
    - `parse_export` reads the three forms: `export seg (:: seg)* ;`, `export c "h" ;` (the `c` test factored out of `parse_import` as `at_c_header()`), and `export { [seg ::] name (, [seg ::] name)* [,] } ;`. On `link` or `pkg` after the header it reports the error and skips the clause through `parse_name_strings`.
    - The list's errors from the table.
    - `attach_exports`, `Export::text`, `passes_any`, `passes_on`.
    - `parse_import` on `export import`: keep today's checks, and push `legacy_export(import)`, built from the parsed import, to `out.exports`.
    - The grammar comment at [:19](src/modules/imports.cpp#L19).
3. [src/parse/parser.cpp:91](src/parse/parser.cpp#L91): `tokenize` from `module.imports.end`.
4. [src/modules/module_graph.cpp:550](src/modules/module_graph.cpp#L550): `import.passes_any()`. [:803](src/modules/module_graph.cpp#L803): print `import` alone, then each `Export::text()` after the module's imports.
5. `src/program.h`: `c_own`, and the comments of `Public API`.
6. `src/sema/c_headers.cpp`:
    - `read_exports` merges each own line into `c_own` only, where it merges into `c_exported` today;
    - it runs `drop_unlisted` on `c_own`, then `merge(module.c_exported, module.c_own)`, so that every own name still passes on, `__` lists included, as today; then it calls `export_own_names`, whose trim and copies change nothing while `c_exported` holds all of `c_own`, and which adds the bare entries to `c_listed`;
    - `merge_reexported` and `add_listed` read `passes_any()`, `passes_whole` and `passed_names`;
    - after `read_exports`, `drop_macros(module->c_own, module->c_visible_hidden)`;
    - [:3483](src/sema/c_headers.cpp#L3483)–3484 become `merge(module->c_visible, module->c_own)`. The `c_exported_hidden` merge into `c_visible_hidden` goes, since `c_own`'s hidden names went there.
7. `src/sema/collect.cpp`: `check_exported_names`, called last in `bind_imports`. The comment at [:415](src/sema/collect.cpp#L415) loses "an `export import` passes it on".
8. `src/sema/unused_imports.cpp:90`: drop `!import.is_export`; add `export_lines()`; update the comment at [:81](src/sema/unused_imports.cpp#L81).
9. `src/sema/index.cpp:218`: `bool whole = import.passes_whole && import.target != nullptr;`.
10. Tests:
    - new `tests/run/export_lines`;
    - new `tests/diagnostics/export_lines` (the scanner and attach rows of the table, one file);
    - new `tests/diagnostics/export_list_entries` (the collection rows);
    - `tests/deps/reexports.expected` in the new print form.

Check: `grep -rn 'is_export' src/` finds nothing; `make test`.

### 3. Migrate `lib/std` and the tests to export lines

1. `lib/std`: each of the 27 statements of `grep -rn 'export import' lib/std`.
    - `export import m { a, b };` becomes `import m { a, b };`, and `a`, `b` join one `export { … };` line after the module's imports.
    - `export import m;` becomes `import m;` and `export m;`.
    - The comments above each statement move with the import line, and a comment saying what is passed on goes above the export line. `std::types::integer` keeps one list per source module, as three export lines.
2. `lib/std`'s 17 binding modules (`grep -rln '^import c' lib/std`): one `export c "h";` per `import c` line, after the imports, 32 in all. Before step 4 these change nothing.
3. Tests, by the same rule, each file of `grep -rln 'export import' tests --include=*.cove` except `tests/errors/export_import_after_decl` and `tests/diagnostics/reexport_imports`, which test the old form. Also `tests/project/test_reexports.sh:9`–10, `test_index.sh:317, 377–378, 394, 522` and `test_vscode.sh:2416, 2574`. `tests/run/wildcard_imports/geo.cove`'s `export import extra { * };` becomes `import extra { * };` and `export extra;`.
4. Where a moved line shifts the lines below it in a file whose diagnostics a test expects, update the line numbers of its `expected.txt`.

Check: `grep -rn 'export import' lib tests --include=*.cove` finds only the two old-form tests; `make test`.

### 4. `import c` becomes private

1. `src/sema/c_headers.cpp` `read_exports`: in the loop over the lines, also merge an own line into `c_exported` when its own `import c` line `passes_whole`, and drop the merge of `c_own` into `c_exported` added in step 2. `export_own_names` then trims and copies as `Internal Structure` shows.
2. `src/sema/names.cpp` `where_to_find`: the branch of `### The warning for a name of a private header`. `report_unknown`'s note keeps its exposing-module text.
3. `src/sema/index.cpp` `exports`: the `cprivate` lines. Use `c_declared(module.c_own, name)` for each name of `c_own`'s typedefs, values and macros that `c_exported` lacks, written like `cname` lines ([:251](src/sema/index.cpp#L251)).
4. `editors/vscode/index.js`: `cprivate: 7` in `FIELDS`, parsed like `cname` into `cprivates`. `completion.js` `scopeNames`: the file's own C names add `index.cprivates.get(file)`.
5. Tests that relied on one-level C visibility, as research/export-lines.md section 4.2 lists them:
    - `tests/run`: `builtin_impls`, `c_header_context`, `c_header_name_list`, `c_name_lists`, `c_struct_impls`, `c_tag_definitions`, `macro_calls`, `module_c_files`, `reexports`, `selective_reexports`;
    - `tests/errors`: `c_name_list_unlisted`, `module_list_c_alias`;
    - `tests/diagnostics`: `c_header_macros`, `c_header_must_use`, `c_header_name_list`, `c_header_strict`, `c_header_visibility`, `c_name_warnings`, `c_tag_declared_only`, `module_c_visibility`, `reexport_boundary`, `reexport_unlisted_c`, `unused_imports`;
    - project scripts: `test_c_header_cache.sh`, `test_c_visibility.sh`, `test_index.sh`, `test_pkg_config.sh`, `test_unseen_c.sh`.

    The rule for each:

    - **A test whose subject is not C visibility** gets an `export c "h";` line in the module whose `import c` names its importers use. Its expected output then changes only by line numbers the new line shifts.
    - **`module_c_visibility`**, the test of the rule itself: `low.cove` gets `export c "low.h";`, so its existing lines keep their meaning. Add a module `priv.cove` with `import c "priv.h";` and no export line, and a module `privuser.cove` that imports `priv` and uses `priv_value()` and `struct priv_pt`. Each gets the new warning, with the source-root clause. Rewrite the comments of `mid.cove` and `pass.cove` to the new rule.
    - **The index expectations of `test_index.sh` and `test_vscode.sh`** lose the own private C names from `export` lines and gain `cprivate` lines.
Check: `make test`; `cove check` of a copy of `tests/diagnostics/module_c_visibility` prints the new warning lines.

### 5. `export import` becomes an error

1. `src/modules/imports.cpp` `parse_import`: on `export import`, report the error of the table, built from `legacy_export(import).text()`, and push no export line. The old form's own checks go: `as` on the module ([:110](src/modules/imports.cpp#L110)), the empty list ([:132](src/modules/imports.cpp#L132)), `as` in the list ([:156](src/modules/imports.cpp#L156)) and `export` before `import c` ([:56](src/modules/imports.cpp#L56)).
2. `git mv tests/diagnostics/reexport_imports tests/diagnostics/export_import_gone`. Its four old-form lines now each give the error with its replacement:
    - `export c "stdio.h"`;
    - `export lib`;
    - `export { other::z }`;
    - `export more`.
3. `git mv tests/errors/export_import_after_decl tests/errors/export_after_decl`. Its `main.cove` becomes `import lib;`, `int x = 1;`, `export lib;`, `int main() { return x; }`, with the parser's message in `expect`.

Check: `grep -n 'is_export\|export import' src/modules/imports.cpp` finds only the error's text and the grammar comment's note; `make test`.

### 6. Index records and the editor

1. `src/sema/index.cpp`:
    - Split `import_path` ([:569](src/sema/index.cpp#L569)) into `path_uses(path, path_locs)`, which records the segments and returns the last one's target, and the binding record.
    - Add `export_lines()`, called in `module()` after `imports()`. It writes the `exportstmt` line of each export line and the `path_uses` of a module path. For each list entry: `module_use` and `qualifier_line` for its qualifier, then a `use` record. The record goes to the one declaration `exported_declarations` finds through `entry.import->target`, else to the C name through that target's `c_exported`, else, for an entry with no import line, through `_module->c_own`.
    - `statement`'s comment drops "or `export`".
2. `editors/vscode/index.js`: `exportstmt: 11` in `FIELDS`, parsed into `exportStatements` by file as `{ start, end, pathStart, pathEnd, path }`.
3. `editors/vscode/module.js` `importsOf`: append each export statement with a path, as `aliased: true`. The comment says an export line binds no name, so no use is renamed through it.
4. `editors/vscode/signature.js` `importing`: test `statements` and `exportStatements`.
5. `editors/vscode/completion.js`:
    - the four `IMPORT_*` expressions lose `(?:export\s+)?`;
    - `EXPORT_PATH`, `^\s*export\s+((?:[A-Za-z_]\w*\s*::\s*)*)\w*$`, gives `exportItems`: the next segment of each path of the file's import statements under the typed prefix, built as `importItems` builds its items;
    - `EXPORT_LIST`, `^\s*export\s*\{([^{}]*)$`, with no `::` in the entry being typed, gives `exportNames`:
        - the file's `binding` names, as namespace items;
        - the names its `importentry` records list by their own name (the entry's text equals its name, and it is not `*`);
        - its `cprivate` names;
        - minus the entries already on the line;
    - an entry with `::` falls through to `moduleNames`;
    - the comments of `complete` and `importItems`.
6. `tools/vscode/gen_grammar.py:149`: begin `^\s*(?:(export)|(import))\b` with captures 1 `keyword.control.export.cove` and 2 `keyword.control.import.cove`, and add `export` to the end look-ahead. Regenerate the grammar.
7. `tests/project/test_vscode.sh`:
    - [:1080](tests/project/test_vscode.sh#L1080)'s comment;
    - [:1115](tests/project/test_vscode.sh#L1115) becomes `impItems('export ')` giving `['geo Module', 'std Folder']`, and `impItems('export std::')` giving `['io Module']`;
    - an `exportNames` case on a hand-written index with `binding`, `importentry` and `cprivate` lines;
    - the module move test ([:1765](tests/project/test_vscode.sh#L1765)) gains `export geo;` and `export { geo::twice };` in `util/text.cove`, and the expected edits gain the export path.
8. `tests/project/test_index.sh`: an `exportstmt` line and the entries' `use` records for one file with each form.

Check: `make vscode`; `make test`.

### 7. Documents, decisions and architecture

Per `## Documentation Impact`. Check: `make docs`; `grep -rn 'export import' README.md docs ARCHITECTURE.md .agents editors tools` finds only the rationale's "Not chosen" and the `.agents/ssot/` sentences that record what the 2026-12-03 decisions replaced; `make test` (it compiles the documents' whole-file blocks).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `tools/vscode/gen_grammar.py` |
| Modify | `editors/vscode/syntaxes/cove.tmLanguage.json` (regenerated) |
| Modify | `editors/vscode/completion.js` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/module.js` |
| Modify | `editors/vscode/signature.js` |
| Modify | `lib/std/` `bench`, `error`, `io`, `mem`, `mem/arena`, `pool`, `string`, `test`, `text/utf8`, `types`, `types/floating`, `types/integer`, `vec` (`.cove`) |
| Modify | `lib/std/libc.cove`, `lib/std/libc/{assert,ctype,errno,io,limits,math,stddef,stdint,stdlib,string,time,varargs}.cove`, `lib/std/posix/{mman,signal,stat,unistd}.cove` |
| Create | `tests/run/export_lines/` |
| Create | `tests/diagnostics/export_lines/` |
| Create | `tests/diagnostics/export_list_entries/` |
| Move | `tests/diagnostics/reexport_imports/` → `tests/diagnostics/export_import_gone/` |
| Move | `tests/errors/export_import_after_decl/` → `tests/errors/export_after_decl/` |
| Modify | the test directories of steps 1, 3 and 4 (`tests/run/reexports/mid.cove` in step 1), `tests/deps/reexports.expected` |
| Modify | `tests/project/test_reexports.sh`, `test_index.sh`, `test_vscode.sh`, `test_c_header_cache.sh`, `test_c_visibility.sh`, `test_pkg_config.sh`, `test_unseen_c.sh` |
| Modify | `docs/spec.md`, `docs/tour.md`, `docs/rationale.md`, `docs/from-c.md`, `docs/build.md`, `docs/editors.md`, `README.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/std/io.md`, `docs/std/string.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/re-exports.md`, `c-headers.md`, `c-name-warnings.md`, `wildcard-imports.md`, `unused-imports.md`, `std-io.md`, `errors.md`, `editor-index.md`, `editor-completion.md`, `editor-refactoring.md`, `README.md` |

---

## Expected Behaviour

All of these can be checked by `make test` except where marked.

### Passing on (run test `tests/run/export_lines`)

`point.cove` declares `struct Point { int x; int y; }` with `impl Point { int sum() const … }`. `shapes.cove` declares `int area(int w, int h)` and `int unlisted`. `nums.cove` declares `int answer = 42;`. `cfuncs.h` has `static inline int c_twice(int v)`, `static inline int c_hidden(void)` and `#define C_LIMIT 3`. `ctwo.h` has `static inline int c_all(void)`. `hub.cove`:

```cove
import point { Point };
import shapes;
import nums;
import c "cfuncs.h";
import c "ctwo.h";
export { Point, shapes::area, c_twice, C_LIMIT };
export nums;
export c "ctwo.h";

int hub_value() { return c_hidden(); }
```

| In `main.cove`, with `import hub;` | Result |
|---|---|
| `hub::Point p = { 3, 4 }; p.sum()` | `7`: listed, and point's impl passes on with it |
| `hub::area(2, 3)` | `6`: an `m::n` entry |
| `hub::answer` | `42`: `export nums;` passes nums whole |
| `c_twice(2)`, `hub::c_twice(1)`, `C_LIMIT` | `4`, `2`, `3`: own-header C names listed bare, visible unqualified and as `hub::` |
| `c_all()` | `5`: `export c "ctwo.h";` |
| `hub::hub_value()` | `7`: `c_hidden` works in hub, which sees its own header |

### Privacy (diagnostics `module_c_visibility`, after step 4)

| In a module that imports `priv`, whose `priv.cove` holds only `import c "priv.h";` | Diagnostic |
|---|---|
| `priv_value()` | warning: `'priv_value' is not visible here; module 'priv' imports "priv.h" but does not export it: write 'import c "priv.h";' here, or 'export c "priv.h";' in module 'priv' (spec 2.2)` |
| `struct priv_pt *p` | the same warning for `'struct priv_pt'` |
| `priv::priv_value()` | error: `module 'priv' has no declaration named 'priv_value'` |
| with `export c "priv.h";` added to `priv.cove` | none of these |
| `mid`, which imports `low` (`low.cove` exporting `low.h`) | `low_value()` and `struct low_pt` visible, as today |

### Placement, attach and parse errors (diagnostics `export_lines`, one `main.cove`)

Each row of `### The errors and their texts` marked scanner or attach, in one file: the scanner's errors in file order, then the attach errors in file order.

### Entry errors (diagnostics `export_list_entries`)

`lib.cove` declares `int f;` and `static int s;`. `wild.cove` declares `int w_name;`. `own.h` declares `int own_c_fn(void);`. `main.cove`:

```cove
import lib;
import wild { * };
import c "own.h";
export { lib::nope, lib::s, w_name, own_decl, missing, own_c_fn, lib::f };

int own_decl = 1;

int main() { return 0; }
```

| Entry | Diagnostic |
|---|---|
| `lib::nope` | `module 'lib' has no declaration named 'nope'` |
| `lib::s` | `'s' is static in module 'lib'` |
| `w_name` | `'w_name' is bound by no import list of this file; write 'export { wild::w_name };' (spec 2.2)` |
| `own_decl` | `'own_decl' is declared in this module, which exports it unless it is static; …` |
| `missing` | `no import or C header of this file gives 'missing' (spec 2.2)` |
| `own_c_fn`, `lib::f` | none |

### The old form (diagnostics `export_import_gone`, step 5)

| Line | Message's export line |
|---|---|
| `export import c "stdio.h";` | `export c "stdio.h"` |
| `export import lib as l;` | `export lib` |
| `export import other { z as w };` | `export { other::z }` |
| `export import more {};` | `export more` |

### Unused imports (diagnostics `unused_imports`, `--warn-unused-imports`)

| File | Finding |
|---|---|
| `import one; export one;` | none |
| `import one { Solo }; export { Solo };` | none |
| `import one { Solo }; export { one::Solo };`, `Solo` not used otherwise | `'Solo' is listed but never used` |
| `import one { * }; export one;`, no `*` name used | `no name that '*' brings from 'one' is used` |

### `cove deps` (`tests/deps/reexports.expected`)

```text
  mid (tests/run/reexports/mid.cove)
    import base
    import other
    export base
    export other
  base (tests/run/reexports/base.cove)
    import deep
    import c "stdio.h"
    export deep
    export c "stdio.h"
```

### Editor (`tests/project/test_vscode.sh`)

- `export ` in a file importing `geo` and `std::io` offers `geo` (module) and `std` (folder); `export std::` offers `io`.
- `export { ` offers the file's module names, its unrenamed list entries and its `cprivate` names. `export { io::` offers what `io::name` reaches.
- Moving module `geo` to `shapes::geo` rewrites `export geo;` to `export shapes::geo;`, beside the import's edit.
- Scope completion in a module with `import c "h";` and no export line still offers `h`'s names (from `cprivate`); a module importing it does not get them.
- Manual: in VS Code, `export` is coloured as a keyword on an export line and in `[[export]]`.

---

## Verification

- `make` (clang-tidy gate), `make test` through the memory guard, `make docs` (MkDocs `--strict`), `make vscode`.
- Greps:
    - `grep -rn 'is_export' src/` finds nothing;
    - `grep -rn 'export import' lib tests --include=*.cove` finds only `tests/diagnostics/export_import_gone/main.cove`;
    - `grep -c 'export c' lib/std/libc.cove` prints 14.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/export-lines -- src | awk '{a+=$1; d+=$2} END {print "added", a, "removed", d, "net", a-d}'
    git diff -U0 main...feature/export-lines -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'   # added code lines
    git diff -U0 main...feature/export-lines -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'   # removed code lines
    ```

- `tests/project/test_vscode.sh` passes with the regenerated grammar (its staleness check).

---

## Documentation Impact

### `docs/spec.md`

- **2, the example block:** the two `export import` lines become `import text::format;` and `import text::style { Color };` among the imports. After the imports come `export text::format;  // pass on a module, see 2.2`, `export { Color };  // pass on a name, see 2.2` and `export c "zlib.h";  // pass on a C header, see 2.2`. The sentence before it: "All imports appear at the top of the file, then its export lines, before any declaration."
- **2.1:** the placement rule of `### Placement`: the import section holds comments, blank lines, `import` statements, then export lines; an `import` after an export line or any other token, and an export line after any other token, are errors.
- **2.2:** rewritten as `## Addendum: Spec 2.2`.
- **2.4:**
    - the first bullet: "makes them visible in the module; an `export c` line passes them on (2.2)";
    - the binding module of the `link` bullet holds `import c "zlib.h" link "z";` and `export c "zlib.h";`;
    - the `pkg` bullet's binding is two lines;
    - the `__` bullet: visible in the module, and passed on by `export c` (an export list cannot list such a name);
    - the bullet on names the module cannot see adds the private-header case with the new warning's text;
    - the tag bullet: "An export list passes on no tag (2.2)".
- **2.5:**
    - "a C name or macro that `a::b` makes visible to its importers" becomes "… that `a::b` passes on";
    - the `*` bullet: "what it passes on (2.2)";
    - the depth-search bullet and its two tables: `mid` holds `import a; import b; export a; export b; int n;` and `a` holds `import c; export c; …`, and the list example is `export { a::y, a::z, a::w }; export b;` with `import a; import b;`, giving the same rows;
    - the C names bullet: "a C name that module `m` passes on: those of its `export c` headers, the C names its export lists give, and those the modules it passes on pass on".
- **3.5 Scope:** "or is passed on by an export line (2.2), whole or for a listed name, by a module imported directly".

### Other documents

- **`docs/tour.md`:**
    - the "Imports are not transitive" bullet ([:98](docs/tour.md#L98)) teaches `import util::mathx;` and `export util::mathx;` in `geo`, and `import geo { Vec2, distance };` with `export { Vec2, distance };` in `shapes`;
    - [:437](docs/tour.md#L437): a header's names are visible in its module, and `export c "header.h";` passes them on to importers;
    - [:89](docs/tour.md#L89): "two modules one of them passes on".
- **`docs/rationale.md`:** a new section `## Export lines` after `## Modules`, in the house shape:
    - What: export lines after the imports pass on a module, a header or names; `import c` is private.
    - Cove beside its generated C: `std::io`'s import list and export list, and an importer whose generated C still includes `<stdio.h>` and spells `std__error__Error`.
    - Why: a file's imports say what it uses, its export lines what it offers; a wrapper's header stays out of its users' scope; a full path names the same module in every file.
    - Cost: none at run time; privacy is names only, so the importer's C still includes the header; binding modules are two lines.
    - Not chosen: `export import` in one line (one statement with two meanings); export lines that import, as Rust's `pub use` (a second source of the module graph and of `link`); exporting by the import's binding, as Haskell's `module N` (reads differently in every file); renaming on the export line (importers reach a name by its own name); a header hidden from importers' generated C (they need its types and macros).

    The Modules section's sentence on `export import` points to the new section.
- **`docs/from-c.md`:**
    - [:64](docs/from-c.md#L64): a module's headers are private to it; `export c "h";` passes one on; a name from another module's private header works, typed, with a warning that says what to write;
    - [:70](docs/from-c.md#L70): a binding module is the import line and its `export c` line;
    - [:191](docs/from-c.md#L191), the C-patterns table: `import geo;` and `export geo;` in `shapes.cove`, linking `[Export lines](rationale.md#export-lines)`;
    - a row "`#include "zlib.h"` in `wrap.h`, so that `wrap.h`'s includers get zlib" with `export c "zlib.h";` in `wrap.cove`;
    - [:47](docs/from-c.md#L47)'s paragraph gets one sentence: other modules that use the library import that module, which passes the header on with `export c "legacy.h";`.
- **`README.md` [:56](README.md#L56):** the Modules bullet adds "export lines pass on what a module imports".
- **`docs/build.md`:**
    - [:46](docs/build.md#L46): the binding module's two lines;
    - [:104](docs/build.md#L104): "passes on by an export list";
    - [:114](docs/build.md#L114) and the unused-imports text: an import an export line names is used;
    - [:318](docs/build.md#L318): add `cprivate` and `exportstmt` to the list of kinds;
    - [:400](docs/build.md#L400): `importstmt` from its `import`; a paragraph for `exportstmt` with an example;
    - [:418](docs/build.md#L418) and [:433](docs/build.md#L433): "passes on with an export line";
    - a `cprivate` paragraph after the `cname` one ([:442](docs/build.md#L442));
    - [:444](docs/build.md#L444) and [:457](docs/build.md#L457): a file sees its own `cprivate` lines;
    - the Commands table's `cove deps` row is unchanged.
- **`docs/editors.md`:** [:271](docs/editors.md#L271), not `import c`, and an import an export line names is used; [:279](docs/editors.md#L279), after `import `, and a sentence on completion in export lines.
- **`docs/std/README.md` [:38](docs/std/README.md#L38)–39:** C headers are private to their module (spec 2.2), so a std module that wraps one passes it on with `export c`; std's binding modules read their headers with C's transitive meaning, so one that exports a header passes on every name it brings.
- **`docs/std/error.md` [:11](docs/std/error.md#L11), [:73](docs/std/error.md#L73)–75; `docs/std/io.md` [:7](docs/std/io.md#L7)–8, [:157](docs/std/io.md#L157); `docs/std/string.md` [:10](docs/std/string.md#L10):** the new spelling, `import std::error { Error };` with `export { Error };`.
- **`ARCHITECTURE.md`:**
    - item 1 (line 5): export lines, `ImportSection::exports` and `end`, `attach_exports`, the marks, `legacy_export` only in the error;
    - item 2 (line 6): `lex_module` from `ImportSection::end`, the misplaced-`export` error, `export` a keyword;
    - item 3 (line 7): `check_exported_names`; "re-exports" read as "passed on by export lines";
    - item 4 (line 8): `find_unused_imports` judges every module import, and export lines mark theirs;
    - item 6 (line 10): `c_own`, `c_exported` as what a module passes on, `export_own_names`, `c_visible` from `c_own`, the private-header branch of `where_to_find`;
    - item 7 (line 11): `cove deps` prints export lines, and the index's `exportstmt` and `cprivate` lines;
    - item 9 (line 14): `exportItems`, `exportNames`, `importsOf` with export paths, `importing`, the grammar's rule.

### Decisions (`.agents/ssot/`)

- **`re-exports.md`:**
    - The summary line becomes: "`export` lines after the imports pass on a module (`export a::b;`), a header (`export c "h";`) or names (`export { n, m::k }`); an export line imports nothing; `m::name` searches by depth like `compose`; `import c` is private."
    - The Decisions paragraph records decisions 1 to 8 as the user's of 2026-12-03. It says they replace these parts of the 2026-11-18 and 2026-11-19 decisions: the `export import` form, its list that both bound and passed on names, `export` as a keyword only before `import`, and `export import c` as an error. It keeps from those decisions: what a whole re-export passes (declarations as `m::name`, impls, C names), chaining, the depth search like `compose`, no renaming, and the empty list as an error.
    - A new Plan choices section (`plans/export-lines.md`, open to change): an export line names an import line of its file and imports nothing, no `link` or `pkg` on `export c`; `export` reserved, `[[export]]` unchanged; a bare path names a module; a bare entry is a name an import list binds by its own name or a C name of the file's own headers, else `m::n`; the errors of `### The errors and their texts`; no error for a name listed twice or also passed whole; an unexported C type in a wrapper's API is allowed; `export import` is an error giving the export line; the old lowering only during the migration.
- **`c-headers.md`:**
    - The first Decisions paragraph's "it exposes only what its own headers bring beyond those, and sees its own and its direct imports' exposed names" is replaced, by the user's decision 7 of 2026-12-03, with: a module's own headers are private to it; it passes on what its `export c` lines and export lists name; it sees its own headers and what its direct imports pass on. "`std::libc` still exports everything its headers bring" becomes "through its `export c` lines".
    - Plan choices gain `Module::c_own` and the private-header warning.
    - The `A re-export with a list passes on no tag` choice reads "an export list".
- **`c-name-warnings.md`:** "by name in an `export import` list" becomes "by name in an export list (since 2026-12-03)". A plan choice records that an own-header C name an export list names is quiet, by "any quiet path wins".
- **`wildcard-imports.md`:** the plan choice "`export import a::b { * };` a whole re-export that also binds `*`" becomes "`import a::b { * };` with `export a::b;` (since 2026-12-03)".
- **`unused-imports.md`:** "never `export import` or `import c`" becomes "never `import c`; an export line marks the import line it names, and a bare entry its list entry".
- **`std-io.md`, `errors.md`:** the new spelling, same meaning.
- **`editor-index.md`:** plan choices gain `exportstmt` (eleven fields) and `cprivate` (seven).
- **`editor-completion.md`:** completion in export lines.
- **`editor-refactoring.md` (line 43):** "import paths are read from the text of lines starting with `import` or `export import`" becomes "from the index's `importstmt` and `exportstmt` lines".
- **`README.md`:**
    - the Re-exports line takes the new summary;
    - the C headers line adds "a module's headers are private to it, `export c` passes one on";
    - the C name warnings line reads "a C name passed on by an export list is quiet".

---

## Potential Challenges

- **Pointers into `ImportSection::imports`.** `attach_exports` runs after `scan` has stopped pushing, so `Export::import` and `ExportedName::import` stay valid. The module never moves (`Module`'s comment), as `ImportBinding` already relies on.
- **The C fold's order.** `export_own_names` runs inside `read_exports`, before the fixed-point loop, so an importer's fold sees the module's own exported names. That is where today's own names enter `c_exported`.
- **Line numbers in expected outputs.** Steps 3 and 4 add lines to modules whose diagnostics tests expect. Renumber from the new files, never from a run's output alone.
- **`test_index.sh` expectations.** Privacy removes own C names from `export` lines. Check each changed line against the rule of `### A module's own C names`, not against the new output.
- **The grammar check.** `test_vscode.sh` compares the committed grammar with `gen_grammar.py`'s output, so regenerate in steps 1 and 6.

---

## Critical Files

- [src/modules/imports.cpp](src/modules/imports.cpp) and [imports.h](src/modules/imports.h): the scanner and `Import`, the precedent the export lines follow.
- [src/sema/lookup.cpp:216](src/sema/lookup.cpp#L216) `exported_declarations`: the depth search the marks feed.
- [src/sema/c_headers.cpp:1925](src/sema/c_headers.cpp#L1925)–2052 and [:3425](src/sema/c_headers.cpp#L3425)–3507: the C fold, `read_exports`, `CReader::read`.
- [src/sema/collect.cpp:412](src/sema/collect.cpp#L412) `bind_selected_names`: the shape `check_exported_names` copies.
- [src/sema/names.cpp:88](src/sema/names.cpp#L88) `where_to_find`.
- [src/sema/unused_imports.cpp:86](src/sema/unused_imports.cpp#L86) `ImportUses`.
- [src/sema/index.cpp:201](src/sema/index.cpp#L201) `exports`, [:543](src/sema/index.cpp#L543)–604 `imports`, `import_path`, `statement`.
- `editors/vscode/completion.js`, `module.js`, `index.js`, `signature.js`; `tools/vscode/gen_grammar.py`.
- `research/export-lines.md` (sections 3 and 4.2) and `plans/implemented/selective-reexports.md`, the sibling feature this replaces.

---

## Non-Goals

- **Completion after `export c `.** The index has no header names for a file's `import c` lines, so nothing is offered there; the line is short to type.
- **A quick fix that inserts `import c "h";` for a private header's name.** The warning says what to write. The `hidden` quick fix still offers a module that passes the name on.
- **Judging `import c` lines for unused-imports.** They are private now, which would make that exact, but this change does not need it.
- **Renaming on export lines and export lines that import.** Not chosen (rationale's "Not chosen", footnotes).
- **Anything else in `research/`**, the header cache's code in `c_headers.cpp` included.

---

## Addendum: Spec 2.2

The bullets after the two on `static` read, in this order:

- Importing a module makes visible in the importing file its exported declarations and what it passes on with its export lines (below). Imports are not transitive otherwise. The names of a module's `import c` headers, which depend on where the module was found (2.4), are visible in the module only, unless it passes them on.
- **Export lines.** After its imports, before anything else (2.1), a file may have export lines. Each names what an import line of the file brings, and imports nothing itself.
    - `export a::b;` passes on module `a::b`, which an import line of the file imports, with or without `as`, a list or `{ * }`. A module that imports the exporting module `m` gets what a direct import of `a::b` gives, reached through `m`: `a::b`'s exported declarations as `m::name` (2.5), the functions of its impls (3.5), and the C names `a::b` passes on, unqualified and as `m::name`. Passing on chains: what `a::b` passes on is passed on too. Export lines may form cycles, and a module reached by two paths counts once. A path after `export` always names a module: `export std::error::Error;` is an error that shows `export { error::Error };`.
    - `export c "h";` passes on what the file's `import c "h";` line makes visible in the module (2.4), its tags and the `__` names it lists included. `link` and `pkg` belong to the import line.
    - `export { n, m::k };` passes on the listed names. An entry `m::k` names what `m::k` names (2.5), a Cove declaration or a C name, where `m` is a module name the file's imports bind. A bare entry `n` is a name that an import list of the file binds by its own name, as `import std::error { Error };` binds `Error`, or a C name of the file's own `import c` headers. Importers of `m` reach a listed Cove declaration as `m::n`, and a listed C name unqualified and as `m::n`. The impls of an entry's module, and of the modules it passes on, are passed on as by `export a::b;` (3.5). A list names no tag. An entry renamed by `as` in its import is written `m::k`, and so is a name `*` brings. `as`, `*`, a name containing `__`, an empty list and a declaration of the module itself, which is exported already, are errors. Each error says what to write.
- `export` is a keyword. Importers reach what a module passes on through the module's name, `m::`, and by each name's own name.

The two examples become:

```cove
// in shapes.cove
import shapes::circle;              // shapes/circle.cove: struct Circle and its impl
export shapes::circle;

struct Rect { float w; float h; }

// in main.cove
import shapes;

shapes::Circle c = { 1.0f };
shapes::Rect r = { 2.0f, 3.0f };
float a = c.area();                 // the impl of shapes::circle is in scope through shapes
```

```cove
// in streams.cove
import std::libc::io { FILE, stdout, EOF };
export { FILE, stdout, EOF };       // passes on these three names only

// in main.cove
import streams;

int main() {
    FILE *out = stdout;             // visible unqualified, and as streams::stdout
    streams::printf("hi\n");        // error: module 'streams' has no declaration named 'printf'
    return streams::EOF < 0 ? 0 : 1;
}
```

A third shows a header:

```cove
// in zlib.cove, a binding module
import c "zlib.h" link "z";
export c "zlib.h";

// in gz.cove, which passes on one name of the header
import c "zlib.h" link "z";
export { z_stream };

int compress_all(z_stream *s);      // gz's own declaration, exported as gz::compress_all
```

---

## Addendum: Questions for the user

The plan is written as each recommendation below says; a different answer changes the decision named.

**Answered (2026-12-03):** the user chose every recommendation below ("go with recommendations"). Record each in the ssot edits as the user's choice of the plan's recommendation, dated 2026-12-03, not as a plan choice.

1. **May an export line also import?** Recommended: no (`### An export line names an import line of its file and imports nothing`). Effect on the common case: a binding module is two lines, `import c "zlib.h" link "z";` and `export c "zlib.h";`, where spec 2.4 promises one; `std::types` writes each of its three paths twice.
2. **Is `export` a reserved keyword?** Recommended: yes (`### export is a reserved keyword`), replacing the 2026-11-18 decision. Effect: a misplaced export line is always reported as one; a C declaration named `export` cannot be named from Cove.
3. **Bare entries only for list bindings and own-header C names** (replaces the report's 5.3). Effect: std's migration does not change; `import zlib; export { deflate };` is an error that says `export { zlib::deflate };`.
4. **No error for redundant entries** (replaces the report's 5.3 duplicate errors). Effect: `export { a::x, b::x }` with two different `x` is reported where an importer uses `m::x`, as two whole exports are; `export { Error, Error }` is accepted.
5. **An own-header C name listed bare is quiet under `warn_c_names`**, in the module and its importers, by "any quiet path wins". Effect: with `import c "zlib.h"; export { deflate };`, the module's own `deflate` calls no longer warn, though its other `zlib.h` names do.

---

## Notes

[^budget]: Estimate of the added code lines in `src/`, by part:
    - `imports.h`: about 25 (the two structs, the enum, the marks, `ImportSection`'s two fields);
    - `imports.cpp`: about 115 added and 12 removed (the loop, `parse_export`, the list parse and its errors, `attach_exports`, `legacy_export`, `Export::text`, the step-5 error, minus the old form's checks);
    - `c_headers.cpp`: about 30 added and 6 removed (`c_own`, `export_own_names`, `copy_c_name`, the marks in the fold, `c_visible`);
    - `collect.cpp`: about 32 (`check_exported_names`);
    - `index.cpp`: about 40 (`export_lines`, `path_uses`, `cprivate`);
    - `unused_imports.cpp`: about 18;
    - `module_graph.cpp`: about 14;
    - `names.cpp`: about 12;
    - `parser.cpp`, `lexer.cpp`, `program.h`: about 5.

    That is about 291 added and 25 removed. The research report estimated 380 added and 100 removed with an export-record fold in the C reader; the bare-entry rule makes that fold unnecessary (footnote `bare-entries`).

[^precedent]: The precedent is the selective re-export (`plans/implemented/selective-reexports.md`). It made one predicate on the import line, `Import::passes_on`, the only thing the depth search, the C fold and `add_listed` ask, and left `Module::reexports` following every passing line. This plan keeps that predicate and its readers. Only the place the marks come from changes: an export line instead of the `export` keyword on the import line. A separate pass-on structure with its own depth search and fold was considered and not chosen. It would duplicate `exported_declarations` and the fixed-point loop for the same answers.

[^no-import]: The research report (5.1, 5.2, question 1) recommends this. If an export line could import, the module graph and `link` would get a second source. It would also leave open whether the exporting module sees what it exports. With it, the C file of a module stays made of its import lines, and the pre-pass needs no module search for an export line.

[^keyword]: As an identifier, `export x;` after a declaration could also be a declaration of `x` whose type is a C typedef named `export`. The two-pass parser could tell the two apart only with type names it reads later (research report 5.7). C++ reserves the word, so headers meant for C++ never declare it.

[^bare-entries]: The research report (5.3) allows a bare C name that a direct import passes on, and has the C reader attach it to its import line. That attachment would come after `Module::reexports` is computed, so such an entry would pass on its module's impls only if the fold also extended `reexports`. Otherwise decision 5 would fail for it. Restricting bare entries to list bindings and the file's own headers attaches every other entry by text in the pre-pass, where `reexports` is computed. The std migration does not change, because std keeps its import lists: `import std::libc::io { FILE, … };` with `export { FILE, … };`. This replaces the report's recommendation, so it is question 3 for the user.

[^duplicates]: The research report (5.3) recommends errors for a name listed twice and for a name also passed on whole. Both are redundant, not wrong. `export { a::x, b::x }` with two different declarations is reported where an importer uses `m::x`, as `ambiguous … both declare it`, which is what two whole exports give today. Reporting it at the list would need the depth search run per entry at collection. This replaces the report's recommendation, so it is question 4 for the user.

[^c-own]: Today `c_exported` holds a module's own headers' names and what it re-exports. Readers of another module's names (`m::name`, the C fold, importers' `c_visible`, `exposing_module`, unused imports) use it, and so does the module's own `c_visible`. Splitting off `c_own` leaves every reader of another module correct as it is. The module's own visibility gets its source of its own. The hint and the index need `c_own` too, to tell that a name belongs to a module's private header.

[^wrapper-types]: The research report (5.6) probed this on the current compiler: `auto a = w::make();` and `a.w` give no diagnostic, and spelling `win` warns. An opaque handle that importers hold with `auto` and pass back is a legitimate API, as Go and Oberon allow, so no diagnostic at the wrapper. std's rule that a module passes on the types its API returns (`memory.md`) stays a std convention, which its lists already follow.

[^hint]: `exposing_module` needs no change, because `c_exported` now means "passes on". The hint offers the `export c` fix only for a module whose `in_source_root` is set: a library module's file is not the user's to edit. The research report's probe showed today's text, `module 'x_cpriv' exposes it`, only because the probe split a module in two.

[^cprivate]: Completion reads a file's own C names from its own `export` lines today (`docs/build.md`, "A module that nothing imports … has export lines too"). Writing every name of `c_own` would double the lines of a binding module with a large header. The research report counts GTK 3 at 30,681 export lines. Writing only the names a module keeps private adds nothing for a binding module that passes its header on. A file's own C names are then its `cprivate` lines plus the C names of its own `export` lines. A separate record is used because `cname` lines are read for importers too.

---

## Implementation Notes

- **Size, over the budget (accepted by the user, 2026-12-04).** By `## Verification`'s formula the branch adds 410 code lines in `src/` (budget 320), 656 lines in all (480), net +347 code lines (+290), the audit's fixes included (405, 649 and +343 before them, which the user accepted). The scanner (`src/modules/imports.cpp`) is most of it: about 212 added code lines against the estimate's 115, for the three export forms and their list, the attach code and above all the errors of `### The errors and their texts`, each with the line to write (`legacy_export` and `Export::text` give the `export import` error its replacement). The user chose to keep the fix-it texts. The other files are near their estimates: `index.cpp` +52 (40), `c_headers.cpp` +45 (30), `collect.cpp` +31 (32), `imports.h` +28 (25).
- **Test order.** Step 2's tests (`tests/run/export_lines`, `tests/diagnostics/export_lines`, `export_list_entries`) were written from `## Expected Behaviour` right after the code rather than before it; each passed on its first run.
- **`priv::priv_value()` in its own test.** The error is in a new `tests/errors/private_c_header`, not in `module_c_visibility`: an error of collection stops the stages that report that test's warnings. The two new warnings in `module_c_visibility` (`privuser.cove`) have the plan's text exactly.
- **Tests the plan did not list.** `tests/diagnostics/checked_names` needed `export c "stddef.h";` in its `main.cove`, so its warning still names module `main`: without it the file branch names clang's `__stddef_size_t.h`, which differs between machines. `tests/run/module_c_files` needed nothing. `tests/errors/c_name_list_unlisted` passed unchanged but only because both its names failed, so `low.cove` gets `export c "lw.h";` and the test checks what it means. `tests/diagnostics/unused_imports` gained `ex_whole`, `ex_bare`, `ex_qual` and `ex_star` for the four rows of the unused-imports table.
- **std comments.** The "Importers get …" comments of `lib/std` moved above the export lines, which say what is passed on; a binding module's export lines get one such comment. `std::types::integer` keeps its three import lists, with three export lists repeating the names, as the plan says.
- **std::vec's assert moved a line.** The migration moved `Vec::at`'s assert from line 83 to 84 (`SmallVec`'s from 178 to 179), which `test_asserts.sh`, `test_std_vec.sh`, `docs/spec.md`, `docs/build.md` and `docs/std/libc.md` name, so they follow.
- **Shared module path parse.** `parse_path` reads a module path for both `parse_module_import` and `parse_export`, and `attach_whole` attaches both `export a::b;` and `export c "h";`, by path and header together, in place of a function each.
- **`test_pkg_config.sh` and `test_unseen_c.sh`.** The plan listed both. `test_pkg_config.sh`'s `fake.cove` is a binding module, so both its writes get `export c "fake.h";`, and a check that `main` sees `a()` without a warning; `test_unseen_c.sh` needed nothing, as only `main` imports its headers.
- **The rationale's example.** `## Export lines` in `docs/rationale.md` shows a small `streams.cove`, an import list and its export list, as a whole-file block the documents' test compiles, with an importer's generated C, in place of the plan's `std::io` lists and `std__error__Error`.
- **Audits rounds 1 to 3, the private-header warning.** Rule: the branch of `where_to_find` that names another module's private header applies wherever the header line that brings the name makes it visible to the module as the module reads that header, so that writing `import c` there helps, whatever the owner itself sees: `find_in_c_file` now says whether it found the name among a line's hidden names (`CFileDeclaration::hidden`), and a hidden name, which that header includes without making visible to this module, gets the file branch's reason, also when the module imports the header itself; and its `export c` clause only when that module is a direct import of the module, in the source root and sees the name itself (`Module::c_own`; otherwise passing the header on would not reach the module, would not pass the name, or the file is not the user's). Round 1 tested the module's own `import c` lines instead, which round 2 found still misled for a library module's header under strict visibility; round 3 found the owner's `c_own` still gating the branch, which gave the file's reason where the owner, a library module, reads the name as another header's, and moved that test to the `export c` clause. The audit's cap of three rounds was reached with that last fix, which no further round reviewed. Readers: the NotVisible warning and the NotInCFile error, the only callers; `find_in_c_file`'s other callers ignore the new field; `exposing_module` and the index's `hidden` lines are unchanged. Tests: `privfar.cove` in `module_c_visibility` (an owner two imports away, no `export c` clause) and four cases in `test_c_visibility.sh` (a `COVE_PATH` owner, a name of a file its header includes, with and without the file's own `import c` line, and a name the owner reads as another header's).
- **Audit round 1, coverage.** `c_name_warnings` gains `pick.cove`, whose bare own-header entry is quiet in it and in `main` while another name of its header warns; the change-signature project of `test_vscode.sh` gains `relay.cove`, whose export list's `twice` is no use to rewrite or note; and the export list completion test covers `export { geo::` and a file importing `hub`, which does not get hub's `cprivate` names.
- **Audit advisories not acted on.** The audit's ADVISORY findings were left as they are, by the review stopping rule (fix only silent or wrong results and regressions): no `export c` alternative is offered when the first header line that brings the name belongs to a library module; scope completion is offered after `export c `; an `export {` list spanning lines gets no completion; export path completion does not leave out paths already exported; `attach_entry` and `ImportUses::export_lines` could be shorter; no test covers `pkg` on `export c`; `checked_names`'s hint points `geo` at `main`, an import cycle, which Cove allows. The round-3 fix of the private-header warning was read by the orchestrator, not by a fourth audit round. Still to check by hand: VS Code colours `export` as a keyword on an export line and in `[[export]]`.
