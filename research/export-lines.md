# Export lines: prior art and a design for Cove

Date: 2026-12-03. Scope: research for the change the user decided on 2026-12-03, which moves re-exports out of
`import` lines into export lines of their own and makes `import c` private to its module. Section 1 states the
decisions. Section 2 surveys how other module systems pass on what a module imports. Section 3 lists where the
compiler, the editor and the documents implement `export import` and the one-level C visibility today, by file and
line. Section 4 counts what the change touches in `lib/std`, the tests and the documents, with a probe that emulated
private `import c` on the current compiler. Section 5 takes the open design questions one by one, each with a
recommendation and its effect on the most common case. Section 6 estimates the size of the change. Section 7 lists
the questions for the user. The probe files were in the session's scratchpad and were not kept; the method is
described in section 4.

## Summary

- **One rule covers every export line: it passes on what an import line of the same file brings, and imports
  nothing itself** (recommended). `export std::types::integer;` names a module the file imports, `export c "zlib.h";`
  a header the file imports, and `export { a, m::b }` names the file can use. The module graph then stays the graph
  of import lines, `link` and `pkg` stay on `import c`, and an export line is a use of the import it names. The
  cost falls on modules that import something only to pass it on: a binding module becomes two lines
  (`import c "zlib.h" link "z";` and `export c "zlib.h";`), and `std::types` six.
- **A bare path after `export` always names a module, and names are always listed in braces**, so
  `export std::error::Error;` is no ambiguity but an error that shows `export { error::Error };`.
- **The implementation is mostly a change of what existing fields mean.** Today `Import::is_export` and
  `Import::names` say what an import line passes on, and `Module::c_exported` holds a module's own headers' names
  plus what it re-exports. After the change, export lines set a pass-on mark and a pass-on list on the import line
  they name, and `c_exported` holds only what the module passes on. The depth search of `m::name`, impl scope,
  `{ * }` and the backend's includes read the same data as before. A rough estimate is 380 lines added and 100
  removed in `src/`, about 280 net.
- **Making `import c` private breaks few programs, and most of those still compile with warnings.** In `lib/std`
  only the 17 binding modules (`std::libc`, its 12 topics, 4 `std::posix` modules) need `export c` lines, 32 of
  them, one per `import c` line. A probe that hid each non-entry module's headers from its importers found 10
  `tests/run`, 2 `tests/errors` and 11 `tests/diagnostics` tests that rely on a direct import's C names, and about 6
  `tests/project` scripts. No whole-file example in the documents breaks. An unqualified use of such a name stays
  typed with a warning (spec 2.4, rule 3). `m::name` and an import list naming the C name become errors.
- **`export import` appears 27 times in `lib/std` (13 modules), 31 times in `.cove` test files (16 test
  directories), 12 times in project scripts, 26 times in the documents and 3 in `ARCHITECTURE.md`.**
- **Questions for the user** (section 7): whether export lines may also import (one-line binding modules), and
  whether `export` becomes a reserved keyword, which would replace the 2026-11-18 decision that it is a keyword
  only before `import`.

## 1. The change

These are the user's decisions of 2026-12-03 and are taken as fixed:

1. `export { a, b };` names what a module passes on, and `import` lines only say what the module uses. Today
   `export import m { a, b };` does both.
2. A whole module is passed on by its full module path, `export std::types::integer;`, not by the name its import
   binds. This replaces `export import std::types::integer;`.
3. A whole C header is passed on with `export c "zlib.h";`.
4. Export lines stand after the imports and before anything else.
5. A listed name passes on its source module's impls whole, as `export import m { n }` does today.
6. A module's own declarations that are not `static` stay exported by default. Export lines name only what comes from
   elsewhere: imports and C headers.
7. `import c "h";` becomes private to its module. Its names are no longer visible to direct importers (today they
   are: spec 2.2's "second exception"), only through `export c "h";` or a name in `export { … }`.

They replace parts of the user decisions of 2026-11-18 and 2026-11-19 in `.agents/ssot/re-exports.md`: `export` as
a keyword only before `import`, and `export import c` as an error. In code, the change reads:

```cove
// today: std/io.cove
export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };
export import std::error { Error };
```

```cove
// after the change
import std::libc::io;
import std::error { Error };
export { FILE, stdin, stdout, stderr, EOF, size_t, Error };
```

## 2. Prior art

The systems below differ on four points that Cove's open choices turn on. Does passing on also import? Is a whole
module named by its path or by a local name? Can a passed-on name be renamed? What happens to instances (impls)?

| System | Pass on a name | Pass on a whole module | Rename | Instances, impls |
|---|---|---|---|---|
| Haskell | entry in the module header's export list, `module M (f, T(..)) where` | `module N` entry: every name in scope both as `e` and as `N.e`, where `N` is the import's local name (`import qualified A.B as N`) | no; rename by importing `as` | class instances always travel, cannot be listed or hidden |
| ECMAScript, TypeScript | `export { a } from "m";` binds nothing locally; or `import { a } from "m"; export { a };` | `export * from "m";` (not `default`); `export * as ns from "m";` | `export { a as b }` | none; methods travel with objects |
| Rust | `pub use m::a;` imports and passes on in one line | `pub use m::*;` (glob), or `pub use m;` to pass the module as a name | `pub use m::a as b;` | trait impls are global (coherence); `pub use` of a trait passes on the right to call its methods |
| C++20 modules | `export using N::x;`; `export { … }` blocks for own declarations | `export import M;` re-exports a module, header units included | through `using` | not applicable |
| Clang module maps | none per name | `export *` or `export M` in a `module` block; without it a submodule's imports stay private | no | not applicable |
| Modula-2, Oberon | Modula-2: everything in a definition module is exported, no re-export; Oberon: `*` marks an exported declaration | none; a module redeclares, `TYPE T* = M.T;`, `CONST c* = M.c;` | the redeclaration's name | not applicable |
| Swift | none | `@_exported import Foo` (underscored, unofficial) | no | SE-0444 (`MemberImportVisibility`, Swift 6) makes an extension's members need a direct import of the module that declares them |
| OCaml | `let x = M.y` in the structure, controlled by the `.mli` | `include M` copies M's items into the module; `module N = M` passes it as a submodule | through the binding | not applicable |
| Go | none; `type T = pkg.T` aliases (Go 1.9), `var F = pkg.F` | none | the alias | methods travel with the type |
| Zig | `pub const x = @import("m").x;` | `pub usingnamespace @import("m");`, removed in Zig 0.15 in favour of explicit `pub const` lines | the constant's name | not applicable |
| C3, Odin, Hare | no re-export statement; aliases: C3 `alias f = other::f;`, Odin `f :: other.f`, Hare `export type t = other::t;` | none | the alias | not applicable |

What this tells the open choices:

- **Whole modules.** Systems that pass a module on whole either name it by its path (C++20, Clang module maps,
  Swift, ECMAScript's `from "m"`) or by the name the import binds (Haskell's `module N`). Decision 2 takes the path,
  as the first group does. The second group shows the trade: Haskell's form lets an export follow an alias, but it
  reads differently in every file.
- **Export without import.** ECMAScript's `export { a } from "m"` passes a name on without binding it in the file.
  Rust's `pub use` imports and passes on at once. Cove's decision 1 points to neither: what a module uses is said by
  its import lines alone, and an export line refers back to one of them, as `import { a } from "m"; export { a };`
  does in ECMAScript.
- **Renaming.** Only ECMAScript and Rust rename on the export line itself. Haskell and C++20 do not, and the
  languages that go through aliases rename only because the alias is a new declaration. Cove's rule that importers
  reach a passed-on name by its own name (re-exports.md, 2026-11-19) fits the first group.
- **Instances.** Haskell instances always travel, and Rust impls are global. Swift moved the other way in Swift 6,
  making members of an extension need a direct import. Cove's decision 5 (impls pass on whole with any listed name)
  stays close to Haskell: a passed-on type comes with its methods.
- **Values of types the importer cannot name.** Go and Oberon let an importer hold and pass values of a type it
  cannot name, which is what Cove already does for a C type the module cannot see (section 5.6).
- **Ambiguous wildcards.** ECMAScript leaves out a name two `export *` give and reports it only when imported by
  name. Rust reports an ambiguous glob name only where it is used. Cove's soft rule for `{ * }` (wildcard-imports.md)
  is the same.

## 3. Current implementation

### 3.1 Import pre-pass (`src/modules/`)

- `src/modules/imports.h:39-43`: `Import::is_export`, "an error for a C header". `:57-61`: `Import::names`, on
  `export import` also the only names passed on. `:91-92`: `Import::passes_on`.
- `src/modules/imports.cpp:19-26`: the grammar comment. `:33-37`: `scan` loops while `import` or `export import`
  follows. `:41-67`: `parse_import`, with the error `'export' applies only to module imports, not to 'import c'` at
  `:55-57`. `:79-81`: `at_export_import`, the only place `export` is a word. `:110-113`: no `as` on the module.
  `:132-134`: no empty list. `:156-159`: no `as` in the list. `:268-273`: `passes_on`.
- `src/modules/module_graph.cpp:547-557`: `add_reexports`, the closure of `export import` lines, with or without a
  list, into `Module::reexports`. `:589-591`: called by `finish_graph`. `:629-643`: `add_imports`, the backend's
  includes, adds each import's `reexports`. `:803`: `cove deps` prints `export import`.
- `src/program.h:93-99`: `Module::reexports`, read by impl scope, `{ * }` and the backend's includes. `:144-145`:
  `c_visible`, own headers plus the direct imports' `c_exported`. `:154-158`: `c_exported`, own headers plus what the
  re-exports pass on. `:160-164`: `c_listed`, for `warn_c_names`.

### 3.2 Parser

- `src/parse/parser.cpp:587-589`: `import` or `export import` after a declaration is `imports must come before all
  declarations and preprocessor lines (spec 2.1)`. The parser gets only the tokens after the import section
  (`Module::tokens`, `program.h:102`), so export lines that the pre-pass reads never reach it.
- `export` is not in the lexer's `KEYWORDS` (`src/lex/lexer.cpp:23`). `[[export]]` is matched by text
  (`src/parse/ast.cpp:40`), as `[[inline]]` is, whose name is a keyword.

### 3.3 Collection and resolution

- `src/sema/collect.cpp:510-527`: `bind_imports`. `:412-440`: `bind_selected_names` binds an `export import` list as
  a plain list's, and checks a listed C name against `target.c_exported` (`:415-421`). The error for a listed name
  that is neither, `module 'lib' has no declaration named 'nope'`, comes from `lookup_exported`.
- `src/sema/collect.cpp:453-470`: `add_wildcard_names` walks `target.reexports` and asks `exported_declarations`.
- `src/sema/lookup.cpp:216-249`: `exported_declarations`, the depth search of `m::name` (spec 2.5), following each
  line for which `passes_on(name)` holds. `:253-275`: `exported_c_symbol`. `:386-387`: a C name through `m::` reads
  `binding->second->c_exported`.
- `src/sema/impls.cpp:64-71`: `impl_in_scope`, the module itself, a direct import, or a module a direct import
  re-exports (spec 3.5).
- `src/sema/resolve.cpp:623, 638, 661, 779, 836, 1050`: C names read from `c_visible` unqualified and from the
  target's `c_exported` through `m::`. `:885-897`: `c_listed` for `warn_c_names`.

### 3.4 C headers (`src/sema/c_headers.cpp`)

- `:2012-2052`: `HeaderReader::read_exports` merges into `c_exported` the names of each line of the module's C file
  that is one of the module's own `import c` lines (`:2036-2042`). This is where a module's own headers become
  visible to its importers.
- `:1925-1947`: `merge_reexported` adds what an `export import` line passes on, a tag only through a whole
  re-export. `:1955-1974`: `add_listed`. `:3466-3476`: the fixed-point loop over both. `:3482-3500`: `c_visible`,
  `c_exported` plus each direct import's `c_exported` plus the command line's macros.

### 3.5 The warning for a C name the module cannot see

- `src/sema/names.cpp:29-46`: `exposing_module`, the first module whose `c_exported` holds the name, header lines
  first, then build order. `:88-104`: `where_to_find` builds `; module 'm' exposes it: import it`, else
  `: 'f.h' declares it, which 'h.h' includes but does not make visible`. `:135-138`: the note after
  `'x' is not declared`. `:151-155`: the `NotVisible` warning, `'key' is not visible here…`.

### 3.6 Unused imports, index, editor

- `src/sema/unused_imports.cpp:90`: only module imports that are not `export import` are judged. `:119` and `:344`:
  a C name marks an import whose target's `c_exported` holds it. `:158`: `brings`, an import whose target
  re-exports the impl's module.
- `src/sema/index.cpp:201-237`: `exports`, the `export` and `passes` lines of a module, from `module.reexports`,
  `c_exported` and `import.is_export && import.names.empty()`. `:584-605`: `importstmt` and `importentry` lines,
  from which the editor removes entries, moves modules (`editors/vscode/module.js:95-107`, `importsOf`) and edits
  lists.
- `editors/vscode/completion.js:47-57`: four regular expressions that accept `export import`. `:37` and `:498`:
  `export` offered as a keyword at file scope. `:448-516`: names through `export` and `passes` lines.
- `tools/vscode/gen_grammar.py:148-151`: the `import` rule begins at `^\s*(?:(export)\s+)?(import)\b`.
- `tests/project/test_vscode.sh:1080, 1115, 2416, 2574`: completion and list edits after `export import`.

## 4. Impact

### 4.1 `export import` lines

| Where | Count |
|---|---|
| `lib/std` | 27 statements in 13 modules: `bench`, `error`, `io`, `mem`, `mem::arena`, `pool`, `string`, `test`, `text::utf8`, `types`, `types::floating`, `types::integer`, `vec` |
| `.cove` test files | 31 statements in 16 test directories: `tests/run/` `empty_modules`, `reexports`, `selective_reexports`, `wildcard_imports`; `tests/errors/` `export_import_after_decl`, `reexport_impl_scope`, `reexport_list_missing`, `std_io_hides_stdio`; `tests/diagnostics/` `c_name_warnings`, `module_c_visibility`, `reexport_boundary`, `reexport_imports`, `reexport_lookup`, `reexport_unlisted_c`, `unused_imports`, `wildcard_imports` |
| other tests | `tests/deps/reexports.expected` (5 lines); `tests/project/test_index.sh` (6), `test_reexports.sh` (2), `test_vscode.sh` (4) |
| documents | 26 in `docs/spec.md` (10), `build.md` (4), `editors.md` (4), `std/error.md` (2), `std/io.md` (2), `std/string.md`, `tour.md`, `rationale.md`, `from-c.md` (1 each); `ARCHITECTURE.md` (3) |
| decisions | `.agents/ssot/` `re-exports.md`, `c-headers.md`, `c-name-warnings.md`, `wildcard-imports.md`, `unused-imports.md`, `std-io.md`, `errors.md`, `editor-refactoring.md`, and the README's index lines |

Every std statement migrates mechanically: `export import m { a, b };` becomes `import m { a, b };` plus the names in
the module's export list, and `export import m;` becomes `import m;` plus `export m;`. In the std modules the import
of a list stays as it is, so the code that uses the bound names does not change. `std::types::integer` lists about
60 C names from three modules in one export list.

### 4.2 Modules that rely on a direct import's C names

**`lib/std`.** Only the 17 binding modules have `import c` lines: `std::libc` (14 lines), `std::libc::assert`,
`ctype`, `errno`, `io`, `limits` (2), `math`, `stddef`, `stdint` (2), `stdlib`, `string`, `time`, `varargs`, and
`std::posix::mman`, `signal`, `stat`, `unistd`: 32 lines. Every std module and every user of std reaches C through
these modules, so each needs one `export c "…";` per `import c` line. No other std module has an `import c` line,
so nothing else in std changes. A user's `import std::io;` still sees only the six names std::io lists.

**Tests and documents: the probe.** The current compiler cannot make `import c` private, but it already treats a
header two imports away as private. So the probe copied each test directory twice. In one copy, it moved every
non-entry module's `import c` lines into a new module `<name>_cpriv`. That module also imported the original
module's own imports, so its C file read the same. The original module then imported it plainly. The module still
saw its headers, and its importers no longer did, which is decision 7. The probe then ran
`build/release/cove check main.cove` (with the test's `flags`) on both copies, one at a time, and compared the
diagnostics. Some new lines appeared:

| Directory | Tests that rely on a direct import's C names |
|---|---|
| `tests/run` (10) | `builtin_impls` (`hash::size_t`), `c_header_context` (`counter::counter_put`), `c_header_name_list` (`lw::__lw_get`), `c_name_lists` (`import lib { stdout, EOF, printf }`), `c_struct_impls` (`show::handle`), `c_tag_definitions` (`c::Node`), `macro_calls` (`vecs::QVEC(int)`), `module_c_files` (`struct tm`, a warning), `reexports` (`mid::printf`), `selective_reexports` |
| `tests/errors` (2) | `c_name_list_unlisted`, `module_list_c_alias` |
| `tests/diagnostics` (11) | `c_header_macros`, `c_header_must_use`, `c_header_name_list`, `c_header_strict`, `c_header_visibility`, `c_name_warnings`, `c_tag_declared_only`, `module_c_visibility`, `reexport_boundary`, `reexport_unlisted_c`, `unused_imports` (`VECS`, warnings) |

A twelfth diagnostics test, `c_name_clashes`, changed only because the probe split a module in two, so it does not
count. Most of these tests test the one-level rule itself. For them the change rewrites the test, often to the
export line that now gives the same names. In `tests/project`, the scripts write their modules inline. Reading the
modules that have `import c` and are imported by another found six that rely on it: `test_c_header_cache.sh`
(`more::more_get`), `test_c_visibility.sh` (`outer`, `app`), `test_index.sh` (`deeper`, `low`, `util`, `kit`),
`test_pkg_config.sh` (a binding module, `a()` called through `import fake;`) and `test_unseen_c.sh` (`greet`).
`test_mocks.sh` probably does not rely on it, since its test files import their headers themselves. The fixture in
`tests/project/fixture` does not rely on it.

The whole-file examples of `README.md`, `docs/*.md` and `docs/std/*.md` include no module with `import c` whose
importer uses those names. Only the tour's `geo` has importers, and its mirror `tests/run/tour` showed no change. The
prose does change: spec 2.2 and 2.4, `docs/from-c.md:64` ("A module's headers are visible in the modules that
import it directly") and `:70` and spec 2.4's binding module ("a module holding that line is all its users need").

The usual failure is soft. An unqualified use of a name that was visible becomes rule 3 of spec 2.4: typed, with a
warning. `m::name`, `import m { cname }`, a `typedef m::cname T;` and `impl m::cname` become errors
(`module 'm' has no declaration named 'x'`).

## 5. Open design questions

### 5.1 `export a::b;`: a module or a name, and must it match an import?

- **A bare path names a module, always.** `export std::error::Error;` would be read as the module
  `std::error::Error`. There is no import of that module, so it is an error whose message shows the list form:
  `'std::error::Error' is not a module this file imports; to pass on a name, write 'export { error::Error };'`. The
  syntax decides, so the pre-pass needs no module search to tell the two apart. Recommended.
- **The path must be the path of an import line of the file.** The line may have an `as`, a list or `{ * }`. The
  export marks that import line as passed on whole, so `Module::reexports`, impl scope, `{ * }`, the includes and
  `cove deps` read it as they read `export import` today. A path that matches no import is an error with the line to
  add, `add 'import a::b;'`. Recommended, as decision 2 says "not the name its import binds", which assumes the
  import is there.
- **A module imported `as x`** is still exported by its path: `import net::tls as t; export net::tls;`. Importers
  reach its names as `m::name`, as today.
- **Effect on the common case.** A module that uses what it passes on, as `std::io` and most wrappers do, writes the
  import it already has plus one export line. A module that only gathers others, as `std::types`, writes each path
  twice. See question 1.

### 5.2 `export c "h";`

- **The file must have `import c "h";`, with the same spelling.** The export passes on what that line makes visible
  in the module, tags included, as a whole re-export passes tags today. Recommended, for the reasons of 5.1: the
  module's C file stays made of import lines, and the exporting module sees what it exports.
- **No `link` or `pkg` on an export line.** They belong to the import, which stays the one place that adds a library
  or a package. An export line with them is an error that points to the import line.
- **`__` names.** The `{ __foo }` list stays on `import c`. `export c "h";` passes the line's listed `__` names on
  with the header's other names. `export { __foo }` stays an error, as every list refuses `__` (spec 2.5). A module
  that wants to pass on a single `__` name passes the header on. Recommended: no new rule, and the case is rare
  (one test, `c_header_name_list`).
- **Effect on the common case.** A binding module is two lines:

```cove
// zlib.cove
import c "zlib.h" link "z";
export c "zlib.h";
```

### 5.3 `export { … }`

- **What may be listed.** A Cove declaration of another module, or a C name the file sees (its own headers' or one a
  direct import passes on), each without `__`. An entry is spelled one of two ways. A bare name must be a name an
  import list of the file binds (`import std::error { Error };`) or a C name. `m::n` names the declaration or C
  name `n` that `m::n` reaches, where `m` is the binding of an import of the file. Recommended.
- **A name brought by `{ * }`, spelled bare, is an error that shows `a::n`.** This is the one restriction, and it
  has a reason. The pre-pass must know which import an entry comes through, because the entry's module joins
  `Module::reexports` (decision 5: its impls pass on whole). A list binding and an `m::` qualifier say it in the
  text. A `*` binding is known only after collection, and in an import cycle another module's `{ * }` may depend on
  it. A bare C name needs no module edge for impls in the pre-pass. Its import is found when the C headers are read,
  which happens before collection, so `c_headers.cpp`'s fold can add it then.
- **Importers reach an entry by its declared name**, `m::Error` and, for a C name, also unqualified, as today. An
  entry spelled by an alias (`import m { n as z }; export { z };`) is an error that asks for `m::n`, since the
  export would otherwise rename by the back door. Re-exports.md's rule that a passed-on name keeps its own name
  stays.
- **`as` in an export list, an empty list and `{ * }` are errors**, as `as` and the empty list are today.
  `export m;` passes a module on whole.
- **A module's own declaration listed is an error**, `'f' is declared in this module, which exports it already
  (spec 2.2)`, or `'f' is static in this module` for a static one (decision 6).
- **Duplicates.** The same name twice, across all of the file's export lines, is an error at the second, also when
  the two are different declarations (`export { a::x, b::x }`). That pair would be ambiguous for every importer, so
  reporting it at the list is exact and early. A name listed from a module the file also exports whole is an error:
  `'Error' is passed on already by 'export std::error;'`.
- **Several lines.** Any number of `export` lines, in any order after the imports. `std::types::integer` keeps one
  list per source module if it wants. No rule is needed.
- **Effect on the common case.** The std pattern `export import std::error { Error };` becomes
  `import std::error { Error };` plus `Error` in the export list, and the file's code does not change.

### 5.4 Strict private-file visibility

`export c "stdio.h";` passes on exactly what the header makes visible in the exporting module (spec 2.4). In a
source-root module with strict visibility that is `printf` and `FILE` but not `size_t`. In a library module it is
C's meaning. The importer does not read the header again. This is today's `c_exported` restricted to the exported
lines (section 3.4, `:2036-2042` filtered by an export mark on the line). Recommended: no new rule.

Privacy concerns names only, and the documents should say so. The importer's C file still includes the header,
because the importer's generated C includes its imports' headers. So the header's macros still apply there (spec
2.4's collision rules), and its tags are the importer's tags.

### 5.5 The warning for a C name the module cannot see

Today the hint names a module that exposes the name (`; module 'm' exposes it: import it`), else the declaring file
and the header line that brings it. After the change, the common case is a name of a direct import's private header,
for which the second branch would say, wrongly, that a header "includes but does not make visible" it. Recommended:
a third branch, before the file branch. When the header line that brings the name is a module's own `import c` line,
the warning names that module and the line:

```text
'deflate' is not visible here; module 'zlib' imports "zlib.h" but does not export it: write 'import c "zlib.h";' here (spec 2.2)
```

When that module is in the source root, the hint adds `or 'export c "zlib.h";' in 'zlib'`. A library module cannot
be edited, so the hint offers that only for a source-root module. The note after `'x' is not declared`
(`names.cpp:135-138`) gets the same text. `exposing_module` needs no change, because `c_exported` then means "passes
on". In the probe, `tests/run/module_c_files` showed the old text, `module 'x_cpriv' exposes it`, which names a
module only because the probe split one module in two.

### 5.6 A wrapper whose API names a C type it does not export

The probe ran this program on the current compiler (`w_c` holding `import c "h.h";`, `w` importing `w_c` and
declaring `win *make()`). It shows what an importer of an unexported C type gets after the change:

```cove
import w;

int main() {
    auto a = w::make();       // no diagnostic
    int x = a.w;              // no diagnostic: the struct's members are in main's C file
    win *b = w::make();       // warning: 'win' is not visible here
    return x + win_width(b);  // warning: 'win_width' is not visible here
}
```

Recommended: allowed, with no diagnostic at the wrapper. An opaque handle that importers hold with `auto` and pass
back is a legitimate API, as Go and Oberon allow. A warning at every such declaration would be noise for it. An
importer that spells the name gets the warning of 5.5, which says exactly what to import. The std rule that "a
module passes on the types its API returns" (memory.md) stays a std convention. `std::io` and `std::mem` already
follow it with their lists.

### 5.7 Interactions

- **`{ * }`.** `import m { * };` brings what `m::name` names for each name of `m` and of what `m` passes on, through
  `exported_declarations`, as today. The plan choice that `export import a::b { * };` is a whole re-export that also
  binds `*` becomes the two lines `import a::b { * };` and `export a::b;`.
- **`m::name` depth search.** The algorithm does not change. Its edges are the import lines marked passed on, whole
  or for their listed entries, and an entry spelled `m::n` filters the line of `m` by `n`. Spec 2.5's two tables are
  rewritten line for line, `mid` holding `import a; import b; export a; export b; int n;`.
- **Import cycles.** Export lines may form cycles, as `export import` can. `add_reexports` already stops at a module
  it has seen.
- **Test files.** No rule. A helper test module may pass on names to the test files that import it.
- **Mocks.** `mock(f, fake)` of a C function needs `f` declared by "a header of the file" (spec 7.9). A test file
  that mocks a C function its module under test calls imports the header itself, as `tests/project/test_mocks.sh`
  already does. One that relied on the module's header gets the warning of 5.5.
- **`cove deps`.** It prints export lines as written (`export std::types::integer`, `export c "stdio.h"`,
  `export { … }`) after the module's imports. `tests/deps/reexports.expected` changes.
- **Unused imports.** An export line is a use. An import that only an export names is never reported, and the
  editor's removal fix never removes one. The plan choice "never `export import`" (unused-imports.md) goes, because
  such imports become ordinary imports judged like any other. `import c` lines stay unjudged. Because they are now
  private, a later change could judge them exactly, but this change does not need that.
- **Index and editor.** Export lines need index records that do for them what `importstmt` and `importentry` do
  for imports. Module moves (`module.js`) must edit `export a::b;` paths. Rename must edit an entry that names the
  renamed declaration (a `use` record per Cove entry, a `qualifier` record for `m` in `m::n`). Completion after
  `export ` offers the paths of the file's imports and `c "…"` of its headers. Inside `export {` it offers the names
  the file can pass on, minus its own declarations. The grammar gets an `export` statement rule.
- **Keyword.** Recommended: `export` becomes a keyword, as `import` is. Today it is a word only before `import`.
  After the change it would start three statement forms, and a misplaced `export x;` after a declaration could also
  be a declaration of `x` with a C typedef named `export`, a case the two-pass parser could tell only with type
  names it reads later. As a keyword, the misplaced line is always the error
  `export lines come right after the imports (spec 2.1)`. `[[export]]` keeps working, as `[[inline]]` does. The
  cost: a C declaration named `export` cannot be named from Cove. C++ reserves the word, so headers meant for C++
  never use it. This replaces a user decision (re-exports.md, 2026-11-18), so it is question 2.

### 5.8 Migration

Recommended: the old form stays an error with the exact replacement, not a parse error. The scanner sees `export`
followed by `import` and reports:

```text
'export import' is gone: write 'import std::error { Error };' and list 'Error' in 'export { … }' (spec 2.2)
```

For a whole module it gives `import a::b;` and `export a::b;`. It costs about 15 lines, `export import` was the
documented form, and `tests/errors/export_import_after_decl` becomes its test. `import` after an export line gets an
error of its own: `imports come before export lines (spec 2.1)`.

## 6. Size

Rough estimate for the compiler, from the functions in section 3:

| Part | Added | Removed |
|---|---|---|
| `src/modules/imports.{h,cpp}`: export lines (`export path;`, `export c "h";`, `export { n, m::n }`), placement, attaching each to its import, the errors of 5.1 to 5.3 and 5.8 | 160 | 35 |
| `src/modules/module_graph.cpp`: `add_reexports` from export marks, `cove deps` | 20 | 8 |
| `src/sema/c_headers.cpp`: own versus exported lines in `read_exports`, C entries in the fold, `c_visible` | 45 | 25 |
| `src/sema/collect.cpp`: entry checks (own declaration, alias, `*`, duplicates) | 50 | 5 |
| `src/sema/names.cpp`: the hint of 5.5 | 25 | 5 |
| `src/sema/unused_imports.cpp`: export lines as uses | 25 | 8 |
| `src/sema/index.cpp`: export records, `passes` from marks | 40 | 10 |
| `src/lex/lexer.cpp`, `src/parse/parser.cpp`: the keyword and the misplaced line | 8 | 4 |
| `lookup.cpp`, `impls.cpp`, the backend | 5 | 0 |
| **Total** | **about 380** | **about 100** |

`Import::passes_on`, the depth search, impl scope, `{ * }` and the includes keep their code, which is why the change
is small for its reach.

Outside the compiler:

- **Editor.** `completion.js` about 60 lines, `module.js` and `rename.js` about 20, `gen_grammar.py` about 10 and
  the regenerated grammar, `test_vscode.sh` about 40.
- **`lib/std`.** 27 statements become about 27 import lines and 13 export lines, plus 32 `export c` lines in the
  binding modules. The doc comments above them move with them.
- **Tests.** The 16 directories of 4.1 and the 23 of 4.2 (about 32 directories in all, as they overlap), 7 project
  scripts and `tests/deps`. Add new error tests for each error of 5.1 to 5.3 and 5.8, about 12, and a run test for
  each export form.
- **Documents.** Spec 2 (the example), 2.1, 2.2 (rewritten), 2.4 (four bullets), 2.5 (lists, `*`, the depth tables,
  C names through `m::`) and 3.5. Also the tour's import section, the rationale's modules section and line 1385,
  `from-c.md` lines 64, 70 and 191, `build.md` (deps, index, unused imports), `editors.md` lines 271 and 279,
  `std/error.md`, `std/io.md`, `std/string.md`, `ARCHITECTURE.md` stages 1, 3 and 6, and the ssot files of 4.1.
  `re-exports.md` and `c-headers.md` get the decision of 2026-12-03.

## 7. Questions

1. **May an export line also import?** The recommendation is no: every export line names an import of its file
   (5.1, 5.2). Its effect on the most common case is that a binding module becomes two lines,
   `import c "zlib.h" link "z";` and `export c "zlib.h";`, where spec 2.4 now promises one. A module that only
   gathers others, as `std::types`, writes each path twice. The alternative is that `export c "zlib.h" link "z";` and
   `export std::types::integer;` load what they name without an import line. It keeps one-line binding modules, but
   it gives the module graph and `link` a second source and leaves open whether the exporting module itself sees
   what it exports.
2. **Should `export` become a reserved keyword?** The recommendation is yes (5.7), in place of the 2026-11-18
   decision that it is a keyword only before `import`. Its effect: a misplaced export line is always reported as
   one, and a C declaration named `export` cannot be named from Cove.
