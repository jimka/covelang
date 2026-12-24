# Names That Are Not Imported — Implementation Plan

## Overview

When a file uses a name it does not import, cove says which modules declare that name, and the VS Code extension offers the import: as a quick fix on the error, and while completing. `open_file("a", "r")` gets a note that names `std::io` and the fix `Import 'open_file' from 'std::io'`. Typing `print` offers `printf(…)`, `fprintf(…)`, `snprintf(…)` and the others that contain it, `printf` first, and choosing one adds its import. A generic that is not imported, as in `List<int> xs`, gets the same error and fix instead of `expected an expression, found 'int'`.

When no module is found, but the text of one that cannot be read gives reason to think that it declares the name, a note says which module and why it cannot be read.

Both features read one list: what each module that an import could name declares. The new `src/sema/module_names.cpp` makes the list by reading those modules as far as declaration collection, with the code every check uses, and keeps it in the C header cache's directory. This plan's branch starts from `feature/index-unfinished-parentheses`, which builds on `feature/diagnostic-fixes`. The plan uses `fix`, `offer` and `reach_module` of [src/sema/fixes.cpp](src/sema/fixes.cpp) from the latter.

**Size budget (hard), measured by the commands in Verification.** A changed line counts as one added and one removed.

| Part | Added code lines | Added lines with comments and blanks |
|---|---|---|
| A. `src/`: the list, the notes and fixes, the parser (steps 1 to 6) | 385 | 560 |
| B. `src/`: `cove check --names` (step 7) | 80 | 120 |
| B. `editors/vscode/`: completion (step 8) | 95 | 140 |

If a part passes its limit, stop and report. Do not trim by adding special cases. Part A is complete without part B.

**Time and memory budget**, on the development machine with a release build:

| Case | Extra time | Extra memory |
|---|---|---|
| a check with no unknown name | none: the list is not read | none |
| a check with an unknown name, the list kept | at most 30 ms, of which 8 ms is one run of pkg-config | at most 10 MB |
| the same, when a listed file or a package's flags changed since | about 0.4 s | about 280 MB, in a child process that ends |
| the same, the first time after cove or the C flags changed | about 3.5 s, once | about 340 MB, the same |
| a completion of a name | at most 0.1 s, beside the check it waits for anyway | 3 MB in the extension while it runs |

---

## Architecture Decisions

### The list comes from the compiler's own reading of the modules

cove loads the modules as entries of a second `Program`, lexes them, reads their C headers, parses their declarations and collects them. It stops there: no body is parsed and no type is checked. The precedents are `load_source_root` ([src/modules/module_graph.cpp:807](src/modules/module_graph.cpp#L807)), which loads every module of a directory for `cove fmt`, and the first half of `generate_c` ([src/main.cpp:673](src/main.cpp#L673)). What `m::name` reaches is then exact, C names passed on from headers included, and there is no second parser.[^measured]

### The list is read in a child process, and only when a name is unknown

`fork` keeps the second program's errors, error count and memory out of the check, as `cove query` does for its checks (`send_check` and `take_results`, [src/main.cpp:1398](src/main.cpp#L1398)). The child is quiet, dies with its parent and writes its result to an unnamed temporary file.

Nothing is read until the first error that asks for the list. All commands ask, not only the editor's check, so that `cove build` names the module too.

### Two lists: the libraries' and the source root's

| List | Modules | When it is read again |
|---|---|---|
| libraries | every importable module outside the source root: std and `COVE_PATH` | when one of its files changes, which is rare |
| source root | the importable modules under the source root that the check did not load | when one of its files changes |

Modules of the source root that the check did load are answered by the check's own program. An edit of the current file therefore makes no list stale, unless a module the check did not load imports that file. A list with no modules is empty and starts no child. In a project that `main.cove` reaches whole, the second list is empty.

For a single file, whose source root is its directory, only the `.cove` files directly in that directory are listed. A file in a home directory must not make cove read every checkout below it.

### A list is kept with the stamps of the files it was read from

`CReader` gets `read_kept` and `keep`, which store a text in the header cache's directory under a key. The key is the header cache's own (`cache_key`: the cove binary and the C flags), all C flags with `-I`, the search directories, the C visibility and the paths of the listed modules. The file is written by a rename and starts with its digest, as a section does (`write_cache_file`), and `prune_cache` counts it.

The text starts with its stamps, one line each:

| Stamp | Compared by |
|---|---|
| a file that the listing read or looked for | its size and modification time, `-` for a file that does not exist, or the digest of the editor's unsaved text |
| a C package that a listed module needs and the check does not use | the flags pkg-config or the project's `[pkg.<name>]` table gives, or the message why there are none, asked again |

The list is valid while every stamp is the same. Installing a missing package or repairing a broken module therefore makes cove read the list again. The set of files is the one `write_watch_list` already collects ([src/main.cpp:1234](src/main.cpp#L1234)), moved into a function that both use.

If the header cache is off, the list is not kept and each check that needs it reads it again.

### A module that cannot be read costs only itself, and the list says so

If reading the modules together fails, each half is read by itself, and so on down to one module. The list then holds an `unread` line for that module in place of its names:

| Field | Content |
|---|---|
| 1 | `unread` |
| 2 | the module's path |
| 3 | the module's file |
| 4 | the names its text may declare, separated by spaces, or `*` if Cove cannot tell them |
| 5 | why: the error that stopped its reading (`stopping_error`), escaped as a `fix` line's fields are |

The names of field 4 come from the module's tokens, so comments and strings do not count: each identifier outside all brackets, and each one inside the braces of an `enum` or an `export` line. If the brackets of the file do not match, every identifier of the file counts. The field is `*` when the file cannot be opened, its import section cannot be read or its text cannot be divided into tokens. Names that start with `_` or contain `__` are left out, as they are for other modules.

The `unread` lines are part of the kept text, so an answer from the kept list says the same as the first one.

The flags are the check's, and those of each package that a listed module needs (`Program::link_items`). An installed simdutf is thus listed, although the program does not use it. The packages are asked before anything is lexed, so a missing one costs little.

If the child process itself fails, every module it was to list gets an `unread` line with `*` and how the child ended. That list is not kept.

### Cove says when a module that cannot be read may declare the name

The user decided on 2026-12-24 that such a module is not left out silently. The note follows the error about the name:

```text
main.cove:2:5: error: 'totl' is not declared (spec 2.4)
main.cove:2:5: note: 'totl' may be declared in module 'shapes', which Cove cannot read: shapes.cove:4:8: expected a type, found {
```

The note is printed when no module, imported or listed, declares the name as something that fits its use, and field 4 of an `unread` line holds the name or is `*`. A module whose field is `*` is named by at most one note per check, as it would otherwise follow every unknown name.

If several modules qualify, the note names the first in the order of the list and ends with `; 2 more such modules, see 'cove check --names'`. The reason is cut at its first `; `, after which cove's messages give advice. There is no fix, because importing the module would only move the error.

| Unknown names, in order | State | Notes about unread modules |
|---|---|---|
| `open_file` | `shapes` is broken and declares it too | none: the note names `std::io` |
| `totl` | `shapes` is broken and does not hold the name | none |
| `totl` | `shapes` is broken and holds `totl` only in a comment or as a local variable | none |
| `totl`, `area` | `shapes` is broken and declares both | one at each |
| `totl`, `cuont` | the import section of `shapes` cannot be read | one, at `totl` |
| `totl` | simdutf's package is missing | none |
| `to_utf16_length` | simdutf's package is missing | one, for `std::text::simdutf`, which declares it |

**A C header passed on whole gives no note by itself.** `std::text::simdutf::raw` passes on all of `simdutf_c.h` (`export c "simdutf_c.h";`). Without the header, Cove cannot know its names, and the text of `raw` holds none of them. A note would then follow the unknown names of every check on a machine without simdutf, and say nothing about the mistake. `cove check --names` still lists `raw` with its reason. This narrowing is the coordinator's choice of 2026-12-24, pending the user's review; it is recorded as a known gap (_Non-Goals_).

### Which modules a name is listed for

This rule is a decision of the user (2026-12-24).

A module is listed for a name that `m::name` reaches (spec 2.5) if one of these holds:

1. The module declares the name, or one of its own `import c` headers does and the module passes it on.
2. The module declares nothing of its own and only passes names on, as `std::types` and `std::libc` do.

A module that declares other things and passes the name on for its users' convenience, as `std::list` does with `size_t`, is not listed for it.

| Name | Modules, in the order shown |
|---|---|
| `open_file` | `std::io` |
| `Str` | `std::string` (13 others pass it on) |
| `spawn` | `std::os`, `std::thread` |
| `printf` | `std::io`, `std::libc`, `std::libc::io` |
| `fprintf` | `std::libc`, `std::libc::io` |
| `size_t` | 19 modules |
| `int32_t` | `std::libc`, `std::types`, `std::libc::stdint` and 8 more |

The order is by the number of segments, then by path. No module is preferred. Static names, Cove names that start with `_` and names that contain `__` are left out: an import list cannot hold the last. A test file is listed only for a test file, as `offer_matching_modules` does.

Internal modules such as `std::map::group` are listed, last by their length. The user decided on 2026-12-24 that std gets no marker for them for now.

### Which kinds fit a use

| Use | Kinds that are named | Example |
|---|---|---|
| `Value`: an undeclared name in an expression | all but traits | `open_file(…)`, `EOF`, `twice<int>(2)` |
| `Type`: a name where a type is needed | struct, union, enum, typedef | `Str s;` |
| `Head`: the first name before `::` | struct, union, typedef, trait | `String::make()` |
| `Trait`: an impl's trait, or a bound | traits | `impl Add for P`, `<T: Hash>` |

### One note names every module, with one fix per module

```text
main.cove:2:5: error: 'spawn' is not declared (spec 2.4)
main.cove:2:5: note: 'spawn' is declared in modules 'std::os', 'std::thread', which this file does not import (spec 2.5)
fix|Import 'spawn' from 'std::os'|…
fix|Import 'spawn' from 'std::thread'|…
```

With one module, the note says `is declared in module 'std::io', which this file does not import`. Modules that the file imports without listing the name keep the note and the two fixes they have today (`note_imported_declaration`), now filtered by the use's kinds. The note `is a C name that module 'm' exposes: import it` in `report_unknown` goes, since the new note covers it. The note that suggests `import c "string.h";` stays.

### One function answers how a file comes to write a name

`reach_name(module, target, name)` serves the fixes and completion:

| The file | The name is written | Edit |
|---|---|---|
| does not import `std::io` | `printf` | adds `import std::io { printf };` |
| does not import it, and another import has taken `io` | `printf` | adds `import std::io as std_io { printf };` |
| `import std::io { File };` | `printf` | extends the list: `{ File, printf }` |
| `import std::io;` | `io::printf` | none |
| `import std::io { * };`, or is `std::io` itself | no answer | none |

The alias is the path's last two segments joined by `_`. If that name is taken too, or the path has one segment, there is no answer. `reach_module` uses the same alias, so `import x::io;` beside `std::io::printf` now gets a fix where it had none.[^alias]

### A name followed by `<` and a type is a generic, also when it is unknown

The parser asks the oracle whether a name is declared at all (`TypeOracle::declares`). A name that is not, followed by a `<…>` that closes, is read as a generic when a type name or type keyword follows the `<`: no comparison has a type as its operand. It is read as a function if `(` follows the `>`, else as a type. At the start of a statement, a name after the `>` also makes it a type, so that `List<Str> xs` parses when neither name is imported.

| Written, with nothing imported | Read as | First error |
|---|---|---|
| `List<int> xs = {};` | a declaration | `'List' is not a declared type` |
| `twice<int>(2)` | a call | `'twice' is not declared` |
| `sizeof(List<int>)`, `const List<int> xs;`, `List<int> *p;` | a type | `'List' is not a declared type` |
| `List<Str> xs = {};` | a declaration | `'List' is not a declared type` |
| `x < n && y > n`, `x` unknown | a comparison, as today | `'x' is not declared` |

### Completion asks cove, and cove computes the edits

`cove check --names FILE` prints the list, its `unread` lines included, and, for each module, how FILE comes to write a name of it. The extension therefore holds no rule about imports. It runs the command through `checkWith` ([editors/vscode/check.js:326](editors/vscode/check.js#L326)), as the import list's extra check does, so unsaved text is read.

The output is index lines: `module`, `export`, `cdecl`, `doc` and `span`, with their documented fields, the `unread` lines and the new `reach` line:

| Field | Content |
|---|---|
| 1 | `reach` |
| 2 | the module's file |
| 3 | what goes before the name, `io::`, or nothing |
| 4 | the byte offset of the insertion in FILE; `0` when there is none |
| 5 | the inserted text with `*` in the place of the name, `import std::io { * };\n`, escaped as a `fix` line's fields are; empty for none |

A module without an answer from `reach_name` has no `reach` line, and its names are not offered. `parseIndex` skips `unread` lines, as it does every line it does not know. Completion shows nothing for such a module: a message at each letter would be noise, and an error on the finished name brings the note.

### A second completion provider offers the names

`editors/vscode/unimported.js` registers its own provider. VS Code merges the items of all providers and sorts them together, so [completion.js](editors/vscode/completion.js) keeps its synchronous answers. The new provider answers only where completion.js offers the names in scope: not after `.`, `::`, `struct`, in an import line, in a number or in skipped lines. A name that is in scope already is left out.

| Typed | Names offered |
|---|---|
| nothing | none |
| 1 or 2 letters | those that start with the text; the list is marked incomplete, so VS Code asks again at the next letter |
| 3 letters or more | those that contain the text anywhere |

Letter case is ignored, as VS Code ignores it. Each item shows its module beside its name (`label.description`), its declaration and doc comment as other items do, and inserts what they insert: brackets for a function, `<>` for a generic. A name that several modules declare is one item per module.

The provider waits for the command at most `NAMES_WAIT_MS` (500 ms). If the command takes longer, as the first time after an update of cove, the provider answers with an empty incomplete list and lets the command go on. One command runs at a time per build, and a request made meanwhile waits for that one. The names in scope are thus never held back longer.

### The order the user sees

VS Code sorts by its own match score first and uses `sortText` only between equal scores. Its score already gives the user's order of exactness: the exact name, names that start with the text, names with a later word that starts with it, names that contain it.[^score] `sortText` puts the names in scope first among equals, then shorter names, then the alphabet, then the module's order.

For `print`: `printf` first, then `dprintf`, `fprintf`, `sprintf`, `vprintf`, then `asprintf`, `snprintf` and the rest.

By default VS Code hides a match that does not start a word, so `print` would not find `fprintf`. The extension sets `"editor.suggest.matchOnWordStartOnly": false` under `configurationDefaults` for `[cove]`. Editor settings may be set per language. This setting also applies to the names in scope and to members, which the user asked for too.

---

## Public API

```cpp
// src/sema/module_names.h (new)
/** What a name is used as, which decides the kinds of declaration that can stand there. */
enum class NameUse : uint8_t { Value, Type, Head, Trait };

/** Whether a declaration of the index kind `kind` (symbol_kind) can stand where `use` is. */
bool fits(NameUse use, std::string_view kind);

/** Lex, read the C headers, parse the declarations and collect them: generate_c's stages up to collection. */
bool read_declarations(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir);

/** What the modules an import could name declare, read when first asked (docs/build/editor-index.md, Names). */
class ModuleNames {
public:
    ModuleNames(Program &program, const CcCommand &cmd, std::string c_dir);

    /** The `module`, `export`, `cdecl`, `doc` and `span` lines of every listed module, and the `unread` lines. */
    const std::string &lines();

    /** The modules that declare `name` as something that fits `use`, fewest segments first, then by path. */
    std::vector<std::string> declaring(const std::string &name, NameUse use, bool in_test_file);

    /** The note that modules Cove cannot read may declare `name`; empty if there is nothing to say. */
    std::string unread_note(const std::string &name, bool in_test_file);
};

// src/backend/cc.h
/** Gives a package's compile and link flags; false, with the message in `why`, if there are none. Reports nothing. */
using PackageFlags = std::function<bool(const LinkItem &package, std::vector<std::string> &cflags,
                                        std::vector<std::string> &ldflags, std::string &why)>;
PackageFlags package_flags;   // in CcCommand, set by make_cc_command; not part of command_stamp
/** As today, but reports and prints nothing: `err` receives pkg-config's stderr, or why it could not start. */
bool pkg_config(const std::string &option, const std::vector<std::string> &requirements,
                std::vector<std::string> &flags, std::string &err);

// src/program.h, in Program, beside c_reader; set by generate_c
ModuleNames *module_names = nullptr;

// src/sema/index.h
const char *symbol_kind(const Symbol &sym);   // moved out of index.cpp's unnamed namespace
void write_names(Program &program, const std::vector<const Module *> &modules, std::ostream &out);

// src/sema/fixes.h
/** How a file writes a name of a module: `qualifier` before it, after `edits`, at most one, are applied. */
struct NameReach { std::string qualifier; std::vector<Edit> edits; };
std::optional<NameReach> reach_name(const Module &module, const std::string &target, const std::string &name);
void note_declaring_modules(const Program &program, const Module &module, const Ident &name, NameUse use);
void error_unknown_module(const Program &program, const Module &module, const NamePath &path);

// src/sema/lookup.h: both take the program, for the notes
Symbol *lookup_trait(const Program &program, const Module &module, std::span<const Ident> reference, const Loc &loc);
Symbol *lookup_trait_path(const Program &program, const Module &module, const NamePath &path);

// src/sema/c_headers.h, in CReader
bool read_kept(const std::string &key, std::string &text) const;
void keep(const std::string &key, const std::string &text);

// src/modules/module_graph.h
bool load_modules(const std::set<std::vector<std::string>> &paths, const std::string &root,
                  const std::vector<std::string> &library_dirs, Program &program);
std::set<std::string> files_read(const Program &program);   // from write_watch_list

// src/parse/parser.h, in TypeOracle
/** True if anything is declared as `name`: in `module` if that is not empty, else unqualified, C names included. */
virtual bool declares(std::string_view module, std::string_view name) const = 0;
```

```js
// editors/vscode/unimported.js
module.exports = { registerUnimported, unimportedItems };   // unimportedItems(document, position) -> promise of a CompletionList
// editors/vscode/completion.js also exports itemsFrom and scopeWord
```

---

## Internal Structure

The listing in the child process:

```cpp
/** Add the names of the modules at `paths` to `lines`, and its stamps to `stamps`; a module that fails gets an `unread` line. */
void ModuleNames::list(const Paths &paths, std::string &lines, std::set<std::string> &stamps) {
    forget_reported_errors();                       // a repeated error is not counted, and would pass for success
    forget_stopping_error();                        // the parent's, or the one of the read before
    int before = error_count();
    auto listed = std::make_unique<Program>();      // freed before the halves are read
    // target_triple, target_arch, strict_c_visibility and project_build as in _program
    CcCommand cmd = _cmd;
    std::string why;
    bool ok = load_modules(paths, …, *listed) && add_packages(*listed, cmd, stamps, why);   // before CReader: its flags
    CReader reader(*listed, cmd.cflags, _c_dir);
    listed->c_reader = &reader;
    ok = ok && read_declarations(*listed, reader, cmd, _c_dir) && error_count() == before;
    …                                               // stamps of files_read, reader.save()
    // ok: write_names for the modules at `paths` only, as `listed` also holds what they import
    // else, for more than one path: list the first half, then the second
    // else an `unread` line with possible_names(module) and the reason: `why`, or stopping_error() after stop_since(before)
}
```

`write_names`, for one module, with the helpers `exports` uses ([src/sema/index.cpp:289](src/sema/index.cpp#L289)):

```cpp
// facade: no non-static symbol in module.scope.symbols, and no name in both c_own and c_exported
// for each name of the module's scope, its reexports' scopes and c_exported (as exports collects them):
//   resolved(module, name) is empty or static: skip
//   Cove: skip if it starts with `_`, contains `__`, or sym->module != &module && !facade
//   C:    skip if it contains `__`, or !module.c_own.has(name) && !facade
//   else an `export` line; for a Cove function also a `span` line from its Decl; for a Cove name a `doc` line
```

`add_packages` asks `cmd.package_flags` for each package of `listed` that the check's own program does not use, writes its stamp and appends its compile flags.

`possible_names` makes field 4 in one pass over the module's tokens, which it lexes if the listing stopped before that. It counts the depth of the brackets and notes whether the open brace belongs to an `enum` or an `export` line.

A `span` line is needed only for functions: completion counts the parameters in the signature's lines, and a signature may take several. The list writes no `passes` or `none` line, because each module's lines are complete.

---

## Ordered Implementation Steps

1. **Factor out what the listing shares; nothing changes for the user.**
    - `src/sema/module_names.{h,cpp}` (new, with the licence header): move the stages of `generate_c` from `lex_module` to `collect_declarations` into `read_declarations`, and call it from `generate_c`.
    - `src/modules/module_graph.{h,cpp}`: add `load_modules`, which `load_source_root` calls with `module_candidates` of its root. Move the collection of files from `write_watch_list` into `files_read`. Add `in_source_root` to `Importable`.
    - `src/backend/cc.{h,cpp}`, `src/main.cpp`: `pkg_config` gives its stderr instead of printing it. Split `add_package_flags` into a function that gives the flags or the message, which `make_cc_command` stores in `CcCommand::package_flags`, and the reporting around it. What the user sees stays the same, pkg-config's own warnings included.
    - Check: `make PROFILE=release`, then `make test ONLY='project/test_watch project/test_fmt project/test_index project/test_pkg_config'` passes unchanged.

2. **`src/sema/index.{h,cpp}`: `write_names`** as above, on `Indexer`, whose sorted lines it writes. Declare `symbol_kind` in the header.

3. **`src/sema/c_headers.{h,cpp}`: `read_kept` and `keep`.** They forward to `HeaderReader`, use `write_cache_file` with the new suffix `.names`, check the digest line as `load_context` does, and do nothing when `_key` is empty. Add the suffix to `prune_cache`.

4. **`src/sema/module_names.cpp`: `ModuleNames`.** Build the two sets of paths from `importable_modules`. For each: read the kept text and compare its stamps; else `fork`, list, take the result from a `make_temp_file("names", true)` file with `take_log`, and keep it. The child calls `set_diagnostics_quiet(true)` and `prctl(PR_SET_PDEATHSIG, SIGKILL)`, checks `getppid()` as `send_check` does, and ends with `_exit`. If the child cannot start, ends by a signal or gives no whole text, make the `unread` lines in the parent and keep nothing. `unread_note` compares the name with field 4 of the `unread` lines, and remembers whether it has covered the modules with `*`. Add the lines of the loaded source-root modules with `write_names` on the check's program. `generate_c` makes the object from its `program`, `cmd` and `c_dir` and sets `program.module_names`, beside `c_reader`.

5. **Fixes and notes.**
    - `src/sema/fixes.cpp`: split the list entry's edit out of `offer_declared_name`. Add a helper that gives a free binding for a path, used by `reach_module` and `reach_name`. Write `reach_name`.
    - `note_declaring_modules`: call `note_imported_declaration`, moved here from `names.cpp` with the kind filter. Then ask `declaring`, leave out the module itself and those the file imports, print the one note and, when `fixes_enabled()`, one `offer` per module with the title `Import '<name>' from '<module>'`. If neither note was printed, print `unread_note` unless it is empty. A name that contains `__` returns at once and reads no list.
    - `error_unknown_module`: `Resolver::report_unknown_module` ([src/sema/resolve.cpp:688](src/sema/resolve.cpp#L688)) as a free function, then `note_declaring_modules` for the first segment with `Head`.
    - `src/sema/names.cpp`: `report_unknown` calls `note_declaring_modules` with `Type` or `Value` by `finding.as_type`. Delete its `exposing_module` note.
    - `src/sema/lookup.cpp`: `lookup_trait` calls it with `Trait` after `unknown trait`. `lookup_trait_path` calls `error_unknown_module` when the first of two segments binds no module, in place of `does not name a trait`. Pass the program at the callers: `collect_impls.cpp:456`, `resolve.cpp:1335` and `1443`.
    - Check: `grep -rn 'report_unknown_module' src` finds nothing.

6. **The parser.**
    - `src/parse/parser.h`, `src/sema/collect.{h,cpp}`: `declares`, from the lookups `names_type` makes ([src/sema/collect.cpp:862](src/sema/collect.cpp#L862)): Cove symbols, ambiguous `*` names, C names and macros of the module's C file.
    - `src/parse/parser.cpp`: a helper `unknown_generic_end(ahead)` returns the offset after the `>`, or 0. It returns 0 unless `_types_known`, `<` follows the path, the list closes (`angle_list_end`), no local scope holds the name and the oracle does not declare it. `path_names_type` is also true when it is not 0, a type starts after the `<` and no `(` follows; `at_generic_name` when a type starts after the `<` and `(` follows. `at_declaration_start` also sets `force_type_name` when it is not 0 and a name follows.
    - Test the `<` before anything else, so that other names cost nothing.

7. **`src/main.cpp`: `cove check --names FILE`.** Parse it as `--extract` is, with the same rules for relative paths, add it to `OPTION_USES`, to `USAGE` and to the check that `--index`, `--extract` and `--names` exclude each other. `generate_c` stops after `read_declarations` and prints `lines()`, then the `reach` line of each listed module by `reach_name` with the name `*`. When collection failed, the lines of the loaded modules are missing and the rest is printed. A FILE that no module of the program is in is an error that says `why_unread`.

8. **`editors/vscode/`.**
    - `completion.js`: factor out of `complete` the test for "the names in scope are offered here" as `scopeWord(found, document, position)`, which gives the word typed or null. Export it with `itemsFrom` and `scopeNames`.
    - `index.js`: add `reach` to `FIELDS` and to `parseIndex`, a map from a module's file to `{ qualifier, offset, text }`. Export check.js's unescape function for it, and use fixes.js's conversion from bytes to positions.
    - `unimported.js` (new): the provider. It maps the names to items through `itemsFrom` with keys of name and module, sets `label`, `filterText` (the name), `sortText` (`9`, the length in three digits, the name, the number of segments in two digits, the module), puts the qualifier before the inserted text and adds the edit as `additionalTextEdits`. It drops an item whose edit lies after the first difference between the text the command read and the document's text now.
    - `extension.js`: register it. `package.json`: the setting.

9. **Documents and tests**, as the sections below say.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/module_names.h`, `src/sema/module_names.cpp`, `editors/vscode/unimported.js` |
| Modify | `src/main.cpp`, `src/program.h`, `src/modules/module_graph.h`, `src/modules/module_graph.cpp` |
| Modify | `src/sema/index.h`, `src/sema/index.cpp`, `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/fixes.h`, `src/sema/fixes.cpp`, `src/sema/names.cpp`, `src/sema/lookup.h`, `src/sema/lookup.cpp`, `src/sema/resolve.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/backend/cc.h`, `src/backend/cc.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`, `src/parse/parser.h`, `src/parse/parser.cpp`, `src/parse/parser_internal.h` |
| Modify | `editors/vscode/completion.js`, `index.js`, `check.js`, `fixes.js`, `extension.js`, `package.json` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh`, `tests/run.sh`, `expected.txt` files under `tests/diagnostics/` that gain a note |
| Modify | `docs/build/commands.md`, `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/README.md`, `diagnostics.md`, `parsing.md`, `editor-scope-completion.md`, `editor-index.md` there |

---

## Expected Behaviour

### Fixes (rows of the table in `test_index.sh`, which applies each fix and checks again)

Each row has nothing imported unless it says so. The rest of each file is valid; where another name of the row is unknown too, or the import uncovers an error, the row names it in `leaves`. `unlisted.cove` is a module beside the file that nothing imports.

| Text | Titles of the fixes |
|---|---|
| `open_file("a", "r")` | `Import 'open_file' from 'std::io'` |
| `spawn(…)` | one for `std::os`, then one for `std::thread` |
| `fprintf(stderr, "x")`, with `import std::io;` | for `fprintf`: one for `std::libc`, one for `std::libc::io`, which writes `import std::libc::io as libc_io { fprintf };` |
| `Str s;` in a body, as a parameter and as a field | `Import 'Str' from 'std::string'` |
| `String::make()` | `Import 'String' from 'std::string'` |
| `String::make()`, with `import std::string;` | `Add 'String' to the import of 'std::string'`, `Write 'string::String'` |
| `int n = EOF;` | one for `std::libc`, one for `std::libc::io` |
| `List<int> xs = {};`, `sizeof(List<int>)`, `const List<int> *p;` | `Import 'List' from 'std::list'` |
| `twice<int>(2)`, `twice` in `unlisted.cove` | `Import 'twice' from 'unlisted'` |
| `impl Add for P { … }` | `Import 'Add' from 'std::ops'` |
| `impl ops::Add for P { … }` | `Import 'std::ops'`, after `unknown module 'ops'` |
| `T id<T: Tr>(T x)`, `Tr` in `unlisted.cove` | `Import 'Tr' from 'unlisted'` |
| `x::io` imported as `io`, `std::io::printf("")` | `Import 'std::io'`, which binds `std_io` |
| `if (x < n && y > n)`, `x` and `y` unknown | none, and the two errors of today |
| `totl` | none, and no note |

### The list

- With a second module beside the file that has a syntax error, the names of `unlisted.cove` are still found.
- The notes about unread modules follow the table in _Cove says when a module that cannot be read may declare the name_, one test per row. The next check, which reads the kept list, prints the same note. After the broken module is repaired, the next check offers its name.
- `cove check --names` prints the `unread` line of the broken module, and succeeds.
- The two rows about simdutf run with `PKG_CONFIG=false`, so they do not depend on the machine's packages. pkg-config's own text is not printed, and `cove check --names` prints the `unread` line of `std::text::simdutf::raw` with its reason.
- With a `simdutf.pc` of the test's own on `PKG_CONFIG_PATH`, whose flags name a directory with a small `simdutf_c.h`, a name of that header is listed for `std::text::simdutf::raw`.
- A function added to `unlisted.cove` is found by the next check, and one in its unsaved text by a check with `--unsaved`.
- The second check with an unknown name starts no child: the kept files' modification times do not change.
- `cove check` without `--index` prints the note and no `fix` line.

### Completion (`test_vscode.sh`, with the real cove and the stub of VS Code)

| Text, file | Result |
|---|---|
| `print`, nothing imported | has `printf` of `std::io`, `fprintf` and `snprintf`; `printf` inserts `printf($0)` and adds `import std::io { printf };` |
| `print`, `import std::io { File };` | `printf` extends the list |
| `print`, `import std::io;` | `printf` inserts `io::printf($0)` with no edit |
| `pr` | has `printf`, not `fprintf`; the list is incomplete |
| `x.print`, `io::print`, `import print`, `12print` | none |
| `print`, with a local `printf` | no `printf` |
| `Lis` | `List` inserts `List<${1:T}> $0` |
| `print`, with a broken module beside the file | the same items, and no message |

The items' `sortText` puts `printf` before `fprintf`, before `snprintf`.

### By hand, in VS Code

- `print` and Ctrl+Space shows `printf` first and `fprintf` below it, and choosing one adds the import.
- `pri`, typed letter by letter, does the same, and deleting a letter asks again.
- The quick fix on `open_file(…)` and on `List<int> xs`.

---

## Verification

- While working, after `make PROFILE=release`: `make test ONLY='project/test_index project/test_vscode project/test_check project/test_watch project/test_fmt project/test_c_header_cache project/test_options project/test_pkg_config errors/* diagnostics/*'`. A changed `expected.txt` may only gain the new note or lose the `exposes it` one.
- `make lint`, then **one** full `make test` at the very end, and `make docs`.
- Code lines: `git diff feature/index-unfinished-parentheses -- src | grep -E '^\+' | grep -vE '^\+\+\+|^\+\s*($|//|/\*|\*)' | wc -l`; all lines: `git diff feature/index-unfinished-parentheses -- src | grep -E '^\+' | grep -v '^+++' | wc -l`. The same for `editors/vscode`, and for step 7's commit.
- Time and memory: ten runs of `/usr/bin/time -f '%e s %M KB'` for each row of the time budget: `cove check` of `int main() { return 0; }`, then of `int main() { open_file("a", "r"); }` with the list kept, after `touch` on a copy of std that `COVE_HOME` names, and with an empty `XDG_CACHE_HOME`; and `cove check --names main.cove`. Record the figures in the implementation notes.
- `cove check` of `tests/std` takes the same time before and after, within the noise of ten runs, which covers the parser's change.

---

## Documentation Impact

- `docs/editors/checking-and-navigation.md`: the note about a module that cannot be read, and rows in the table of quick fixes for an undeclared name, a trait and a type before `::`.
- `docs/editors/imports-and-completion.md`, Completion: names that are not imported, what choosing one does by the state of the import, from how many letters, the order, the two settings, that the first completion after an update of cove may lack them for some seconds, and that the names of a module cove cannot read are missing, which `cove check --names` lists with the reasons.
- `docs/build/commands.md`: the row of `--names`. `docs/build/editor-index.md`: a section `## Names`, with the `reach` and `unread` lines, after `## Fixes`.
- `ARCHITECTURE.md`: `read_declarations` and `ModuleNames` in items 3 and 7, `unknown_generic_end` in item 2, the kept lists in item 6, `unimported.js` in item 9.
- `.agents/ssot/`: the user's decisions of 2026-12-24 in `diagnostics.md` (which modules a name is listed for, no marker for internal modules for now, the note about a module that cannot be read) and `editor-scope-completion.md`; this plan's choices; the coordinator's choice of 2026-12-24 about headers passed on whole, marked as pending the user's review; the gaps this closes in `diagnostics.md` and those of _Non-Goals_.
- No rule of the language changes, so the spec stays. Nothing under `lib/` changes, so the API reference stays.

---

## Potential Challenges

- **Many checks reading std at once in the test suite.** Several `errors/*` and `diagnostics/*` tests have an unknown name, and a light check counts for 300 MB. Let `tests/run.sh` run `cove check` once on a file with an unknown name before it starts the checks, so that they find the list kept.
- **A target whose C headers are missing.** Then every module with headers fails, and the halving reads about 200 times, for several seconds. The result is kept with its stamps, so the cost comes once. The user sees a note only for a name that such a module's own text declares.
- **A missing package makes the first read slower.** The set is halved until the two modules of simdutf are alone, so modules that several halves import are read more than once. Measure this case too, with `PKG_CONFIG=false`, and record it in the implementation notes.
- **AddressSanitizer.** The child ends with `_exit`, so its leak check does not run.
- **Names common in tests.** If a test's undeclared name is one that std declares, the new note is right. Update the expectation.
- **Other branches.** `feature/extract-function-results` changes `src/main.cpp` near `--extract`. Keep both sides.

---

## Critical Files

- `src/main.cpp`: `generate_c`, `write_watch_list`, `run_query`, `send_check`, `take_results`.
- `src/modules/module_graph.cpp`: `load_source_root`, `importable_modules`, `why_unread`.
- `src/sema/index.cpp`: `exports`, `resolved`, `declared`, `c_declared`, `span_line`, `doc_line`.
- `src/sema/fixes.cpp`: `import_edit`, `reach_module`, `offer_declared_name`.
- `src/support/diag.h`: `stopping_error`, `stop_since`, `forget_stopping_error`. `src/main.cpp`: `make_cc_command`, `add_package_flags`.
- `src/sema/c_headers.cpp`: `cache_key`, `write_cache_file`, `load_context`, `prune_cache`.
- `src/parse/parser.cpp`: `path_names_type`, `at_declaration_start`, `at_generic_name`, `angle_list_end`.
- `editors/vscode/completion.js`: `complete`, `itemsFrom`, `scopeNames`, `item`. `editors/vscode/check.js`: `checkWith`.
- `tests/project/test_index.sh` from line 2790: the table of fixes.

---

## Non-Goals

- Spelling suggestions (`io::prinft`, `xs.psh`): the next plan, as the user decided on 2026-12-24. They need every name a module or type offers at the error, not this list.
- A method whose impl is in a module that is not loaded (`xs.sum()`). The list holds names, not impls and the types they are on. The error stays as it is; record it as a known gap.
- A note for a C name that only a header passed on whole would declare, when that header or its package is missing: `simdutf_validate_utf8` without simdutf's package gets the error and no note. Importing the module would fail until the package is installed. Record it as a known gap in `.agents/ssot/diagnostics.md`, as the coordinator's choice of 2026-12-24, pending the user's review.
- Subdirectories of a single file's directory: record as a known gap.
- A marker for internal modules in std: the user decided against one for now.
- A message in the completion list about modules that cannot be read. The note and `cove check --names` give it.

---

## Notes

[^measured]: Measured on 2026-12-24 with `feature/diagnostic-fixes`' release build, on a file that imports the 78 modules of std other than simdutf's: stopping at an error of declaration collection took 0.38 s and 275 MB with the header cache filled, and 3.4 s and 338 MB with it empty. The whole check took 0.60 s, and 1.2 s with an index. A small file's check takes 0.04 to 0.06 s. Reading the text and hash of the 420 files involved takes 31 ms in Python, asking their size and time 2 ms, so stamps are used. A scanner of its own for top-level declarations was rejected: it would be a second parser, and could not tell the C names. Marking the list by the rule in this plan gives about 8,400 pairs of name and module, for 3,800 names.

[^alias]: Tried the same day: `import std::libc::io as libc_io { snprintf };` beside `import std::io;` compiles and runs, while `import std::libc::io;` there is the error `'io' is already bound by another import`. Without the alias, no file that imports `std::io` could be offered `fprintf`.

[^score]: The scorer (`fuzzyScoreGracefulAggressive` in `src/vs/base/common/filters.ts`) and `completionModel.ts` of VS Code 1.148.0, the version of the installed server, were read and run on std's names with weak first matches allowed. For `print`: `print` 36, `printf`, `println` and `print_error` 34, `log_print` 1, `dprintf`, `fprintf`, `sprintf` and `vprintf` -2, `asprintf` and `snprintf` -3. For `pri`: `printf` 18, `PRId8` 10. With the default setting, all names from `dprintf` on are hidden. Its settings schema gives every `editor.` setting the scope `LANGUAGE_OVERRIDABLE`. The test cannot run VS Code's code, so it checks `sortText` and the offered names, and the order is checked by hand.

---

## Implementation Notes

- **Size.** Part A passes its limit: `src/` without `--names` adds 907 code lines (limit 385) and 1386 with comments and blanks (560), and removes 193 and 261 with `--names`, which adds 44 and 64 (80, 120). `editors/vscode/` adds 124 and 216 (95, 140). About 130 added lines of part A are code that moved out of `main.cpp`, `index.cpp`, `names.cpp`, `resolve.cpp` and `c_headers.cpp`. The rest of the overrun is `module_names.cpp`, at 370 code lines: the stamps of packages and of the places a header is looked for, the names a module's tokens may declare, the notes about unread modules, and the parting of a set that does not read. The plan's figure did not count these. Simplified before going on: one helper reads every cache file, one gives a file's edit of an import list, and the header stamps reuse the header cache's record of lookups. Pending the user's review.
- **Time and memory** (release build, medians of ten runs, three to five for the cold ones; other sessions were using the machine):

    | Case | Measured | Limit |
    |---|---|---|
    | no unknown name | 0.04 s, 93 MB, against 0.03 s, 88 MB at the start point | none |
    | an unknown name, the list kept | 0.05 s, 93 MB, against 0.03 s, 88 MB | 30 ms |
    | after a change of a std file, simdutf missing | 0.54 s, 200 MB | about 0.4 s |
    | the same, simdutf installed | 1.08 s, 275 MB | about 0.4 s |
    | the first time, simdutf missing | 4.8 s, 270 MB | about 3.5 s, 340 MB |
    | the first time, simdutf installed | 5.2 s, 279 MB | about 3.5 s, 340 MB |
    | the first time, `PKG_CONFIG=false` | 4.9 s, 270 MB | none given |
    | `cove check --names`, the list kept | 0.05 s, 93 MB | 0.1 s |
    | a completion of a name, in the extension | 0.10 s for `print`, `pr` and `Lis` | 0.1 s |
    | `cove check --tests` of `tests/std` | 1.21 s, against 1.25 s | the same |

    With simdutf installed, the change of a file costs more because the header cache keeps no C file that holds simdutf's header, so libclang reads it again.
- **Modules that need a missing package are read apart from the others at once** (`needs_package`), instead of by halving: halving read the rest several times.
- **The stamps also cover what the modules' C headers looked up**, by what those lookups find, so that a header installed later or put before another is noticed. The header cache's own record of lookups is used (`CReader::lookups`), and `CPATH` is part of the key. Where a header's text does not tell its lookups, as simdutf's, the names of the files in the directories searched are stamped (`unknown_lookup_dirs`), without Cove's files, so the list stays kept while a module is edited. The plan stamped only the files read. A file changed while the child reads gets a stamp that nothing matches.
- **The libraries' list has no directory in its key**, so all projects and directories with the same flags share it; the directory of the generated C is left out of the key too. The child keeps its answers about `#if` lines in `<c_dir>/names`, so that they do not replace the check's own.
- **`CcCommand::package_flags` returns a struct** (`PackageFlags`: the flags, what pkg-config said, why there are none) instead of filling references, and takes whether link flags are wanted.
- **`fprintf` with `import std::io;` in the file** gives the warning `'fprintf' is not visible here`, as `std::io` brings the header into the file's C, and not the error the plan's row has. Its fix is now `import std::libc::io as libc_io;`. The row's fixes are tested with `import std::types as io;`.
- **`Name<Arg> name` is a declaration only if `Arg` starts as a type argument that is a name does**, alone or before `,`, `<`, `>` or `*`, and if nothing declares `Name`, `Arg` or `name`. A valid comparison's names are all declared, so none is read as a declaration: `x < n && y > n;`, `__LINE__ < n > x;`. A name that starts with `__` counts as declared, since only the C compiler may know it, and so do the C symbols of Cove functions and variables and the names a macro's call declares.
- **A `reach` line has five fields**, as the plan's table lists them, where step 8 says `reach: 6`.
- **For a single file, the file is named twice**, `cove check --names main.cove main.cove`, as `--extract` needs it.
- **C names that start with `_` are listed**, as the plan leaves out only Cove's, so `print` also offers `_PRINTF_NAN_LEN_MAX`, second in VS Code's order.
- **The order in VS Code** was checked with `fuzzyScoreGracefulAggressive` of VS Code 1.148.0 on the names cove prints for std and the extension's `sortText`. `print`: `printf` 34, `_PRINTF_NAN_LEN_MAX` 0, `dprintf`, `fprintf`, `sprintf`, `vprintf` -2, `isprint`, `asprintf`, `snprintf`, `vdprintf`, `vfprintf`, `vsprintf` -3. `pri`: `printf` 18, then `PRIB8` and the other `PRI` macros 10. `pr`: `pread`, `printf`, `profil` 10. With VS Code's default setting, `print` keeps only 5 of the 33 items, without `fprintf`.
- **One spec sentence changed**, without a change of rule: section 2.4 said that the note names a module the file imports or one that exposes a C name.
- **A C name that contains `__` gets the note but no fix and no completion item**, as no import can list it (spec 3.6). A macro that names a type has the kind `type`.
- **Completion drops an answer when the document changed anywhere but in the typed word** while cove ran, as its imports may have; the list is then empty and incomplete, so VS Code asks again.
- **`why_unread` always gives a reason**, for `cove fmt` and `--names` alike, where it gave none for a project file that no module loads.
- **Audit:** three rounds. The first two found the stamps, the parser rule, completion after a change of the imports and the notes for C names incomplete, as the notes above now describe them; the third found two wrong sentences. After it, a directory's stamp became the names of its files instead of its time, so that saving a file does not make the list stale; only the targeted tests have checked that change. A file written within the clock's tick before a reading counts as changed, so the next check reads once more.
- **Not verified:** the manual steps in a real VS Code. `test_vscode.sh` runs the provider against its stub and the real cove.
