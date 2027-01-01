# 1. Import pre-pass

**Import pre-pass** (`src/modules/`): scan only the import section of each file to build the module graph and build order (Tarjan SCCs, so cycles are allowed).

## Module search

Each import is looked up in the source root, each `COVE_PATH` directory, then the system directory (`COVE_HOME`, else `<cove's dir>/../lib/cove`), first match wins, and `std::` only in the system directory (spec 2.6); `Program::module_dirs` records the directories that supplied a module, for `-I`, which `finish_graph` puts in search order. In each search directory a module's file is its target file `<path>.<arch>.cove` when that exists, else `<path>.cove` (`module_file`, spec 2.7), `<arch>` being `Program::target_arch`; while the target is unknown (`Program::target_problem`), an import whose search directory holds a target file of the module is an error that names it and the reason (`unknown_target_file`).

- `locate` searches for a module path by spec 2.6 and 2.7 (`unknown_target_file`, `module_file`, which adds each tested path to the list it is given, all free functions) and returns a `Located`, for `ModuleLoader::find_or_add`, which passes `Program::looked_files`, which `--watch` watches ([stage 7](7-driver.md)), and for `importable_modules`, which gives the editor index every module an import could name, a file of std by its `std::` name only where the source root lies in std: each loaded module, then each path `module_candidates` finds under `Program::search_dirs` (the source root and the library directories, which `search_dirs` records), walked, with the unsaved files below each directory it enters (`add_unsaved`), links followed, as module search follows them, but not into a directory that already holds the entry, nor into one that cannot be a module segment, that `locate` finds a file for, a test file of a project's source root marked (`Importable::test_file`, by `test_module`, the rule by which `add_module` sets `Module::is_test_module`);
- an entry file is taken as named, and one whose name does not end in `.cove`, such as a script, is the module `main` (`ModuleLoader::module_path_of`, spec 2).

`load_source_root`, for `cove fmt`, loads every module of the source root as an import would find it (`ModuleLoader::load_modules` over `module_candidates`, each path `path_problem` accepts), so a module with target files is read from the one its target picks.

## Reading a module's file

`ModuleLoader::read_module` reads a module's file through `load_source` (`src/support/source.cpp`), which takes the text `read_unsaved` read for its canonical path (`g_unsaved`, filled only by `cove check --unsaved`, [stage 7](7-driver.md)) when there is one; the module search and the entry's check ask `source_exists`, true for a regular file or a path `--unsaved` gave a text for, so a module the editor has not saved is found. The pre-pass rejects a file containing a carriage return, at the line and column of the first (`loc_at`, spec 7.1); `load_source` refuses a file of 4 GiB or more by its size, before reading it, and `unreadable_source` gives the reason its callers print.

## The module graph and the build order

`finish_graph` sets `Module::component`, the module's index in `Program::build_order`, whose entries are import cycles or single modules, and fills `Program::reached_components`, what each component reaches through its imports at any depth, which `Program::includes_types_of` reads, and `Program::dependencies`, the components each one imports (`dependencies_of`); `Program::c_headers(k)` its modules' C file, a depth-first walk that lists each dependency's headers before its own, each header once, as `CHeaderLine`s that name the module whose line it is (spec 2.4).

The order of import lines means nothing (spec 2.4). `imported_modules` gives a module's imports by `module_place`: `std`'s modules, `ext`'s, the others, each by `name_order`, a text that compares as the names do, a run of digits by its value. `BuildOrder::visit` and `dependencies_of`, the two walks that decide the order of headers and link flags, read imports only through it, and `dependencies_of` sorts the components by their first modules' places, as a component's index depends on the entry file. `finish_graph` computes them once, since `c_headers` asks for them at every step of its walk.

## What each import records

The pre-pass records each import's module in `Import::target`, and the place of each path segment in `Import::path_locs`, for the editor index ([stage 7](7-driver.md)), as it records in `ImportSection::words` each token it reads as a word of its grammar, the `import` and `export` that start a line, `c` before a header, `as` before an alias and `link` and `pkg` before their strings (`ImportScanner::note`), for the index's `word` lines.

A `pkg` string's form, a package name or a name, a comparison and a version, is checked as it is read (`is_package_requirement`, from `parse_name_strings`), and `requirement_package` gives its package name. `Import::wildcard_loc` keeps the place of `*`, where an unused `{ * }` is reported ([stage 4](4-type-checker-constants-and-c-names.md)).

## Export lines

After the imports, the scanner reads the export lines (spec 2.1, 2.2) into `ImportSection::exports` (`Export`, `ExportedName`; `parse_export`, its list and entries, and their errors), and `ImportSection::end`, the offset after the section's last `;`, export lines included; an `import` after an export line is reported (`imports come before export lines`), and `export import` is an error whose text gives the export line it meant (`legacy_export`, `Export::text`). A C header's list entry that the supported C leaves out, as `__int128_t`, gets the lexer's error (`unsupported_word_error`, which `report_unsupported_tokens` uses too).

- `attach_exports`, run once the imports stop growing so its pointers stay valid, attaches each export line to the import line it names by the text alone (`attach_whole` for `export a::b;` and `export c "h";`, by path or header; `attach_entry` for each entry: `m::n` to the import binding `m`, a bare `n` to the import whose list binds `n` by its own name, the first by `module_place` of two, any other bare entry left for the C reader as a C name of the file's own headers) and marks that line: `Import::passes_whole`, or a name in `Import::passed_names`, which `Import::passes_on` and `passes_any` read for every reader;
- `load_program` fills `Module::reexports`, the modules a module passes on, whole or for a name, transitively, which impl scope, `*` imports ([stage 3](3-declaration-collection.md)) and the backend's includes read.

## Sorting the import section

The scanner keeps every comment up to the first token after the section in `ImportSection::comments`, through the `LexRecords` of its lexer.

`import_lines` is the one place that says which comments are a line's: it gives the bytes of each import and export line with the `//` comments directly above it, the comments before it on its source line, and those after its `;`. A comment with code after it on its last line is that code's, as `place_comment` has it, so a file sorts alike before and after it is formatted. The sort and the removal of an unused import (`statement_span`, [stage 4](4-type-checker-constants-and-c-names.md)) both read it. `head_end` gives where the comments that stay above the first import end.

`sorted_imports` (`ImportSorter`) gives the sorted section, for `cove fmt` ([stage 10](10-formatter.md)). Each line with its comments is a part with a `Place`: its section, then its order there. What stands between two lines' bytes is a heading, a part that comes first in the section of the line below it. A stable sort of the parts keeps headings and `import c` lines as written. `add` sorts a list by putting each name's bytes (`span`) where another name stood, so commas and line breaks stay; a comment before the `;` keeps the list's order.
