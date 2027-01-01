---
depends-on: [sort-imports]
---

# Import Generate Proto — Implementation Plan

## Overview

`import generate proto a::b::c;` imports the module that the schema `a/b/c.proto` generates. Cove runs `protoc` with `protoc-gen-cove` when the schema, a schema it imports or one of the tools changed. It is the last of the four links of `std::protobuf`. It works in a project and for a single file or script, in `build`, `run`, `check`, `test`, `emit`, `deps`, `query`, `fmt`, `--watch` and the editor.

The work is in the import pre-pass: [`ModuleLoader::find_or_add`](../src/modules/module_graph.cpp#L451) finds the schema, and a new file, `src/modules/generate.cpp`, makes the module's text. From there on the module is like one of a library directory, so no later stage changes.

**Size budget (hard, net growth).**

| Directory | Code lines | Total, with comments and blank lines |
|---|---|---|
| `src/` | 380 | 570 |
| `editors/vscode/` | 30 | 45 |

A working prototype of all of `src/` has 360 and 541 lines.[^measured] If the code goes past a budget, stop and report.

---

## Architecture Decisions

The user decided these points before this plan ([generated-modules.md](../.agents/ssot/generated-modules.md), [protobuf.md](../.agents/ssot/protobuf.md)):

- The `.cove` file declares the generation, and the line names the schema, not the tool.
- Module search finds the schema, and the schema's `package` does not name the module.
- The word `generate` stays and leaves room for generators that a project registers.
- Generation is a build step, and its files are not checked in.
- `protoc` is needed to build, not to run.

Everything below is a choice of this plan and open to change.

### Where it belongs

- **The place:** `ModuleLoader::find_or_add`. It already answers "which module does this import name, and in which file is it". Now a second kind of file can answer.
- **What changes there first:** an import has a `generator`, and a module has the generator and the schema it was made from. Both are empty for everything else.
- **Precedent for running a tool:** [`pkg_config`](../src/backend/cc.cpp#L676). An import line names what is needed, an environment variable names the tool, and a missing tool is an error that says how to get it.
- **Precedent for running it only when needed:** [`object_is_stale`](../src/backend/cc.cpp#L215) and the functions around it. A record beside the output holds a digest of the files that the tool itself listed.
- **What goes away:** the special case that `cove deps` chooses no build directory ([main.cpp:1361](../src/main.cpp#L1361)), and the guide's advice to run `protoc` by hand.

### A rule changes: a module is a file the user wrote

Until now each module's file was found by module search. Three places rely on that, and each gets the new answer:

| Reader | New answer |
|---|---|
| [`importable_modules`](../src/modules/module_graph.cpp#L883), which feeds import suggestions and completion | leaves generated modules out, as `import a::b;` would be the wrong line for them |
| [`format_program`](../src/format/format.cpp#L730) with `--libraries` | leaves generated modules out |
| [`files_read`](../src/modules/module_graph.cpp#L826), which feeds `--watch` | adds the schemas |

All other readers ask `Module::in_source_root`, which is false for a generated module. So it gets no missing-docs warnings, no quick fixes and no rewrites, as a library's module gets none.[^readers]

### The generated file is real, and readable

| Command | Where `api::shop` goes |
|---|---|
| any command in a project | `build/generated/api/shop.cove` |
| `cove run x.cove`, `check`, `query`, `fmt`, `deps` on a file | `<cache home>/cove/run/<digest>/c/generated/api/shop.cove` |
| `cove build x.cove`, `emit x.cove` | `cove-out/generated/api/shop.cove`, or below the directory of `-d` |

- A project's debug, release and test builds share the file, since no setting changes it.
- Diagnostics, `#line`, the debugger and Go to Definition name this file. Its first line names the schema, and the schema's comments are its doc comments.
- `cove clean` removes it with `build/`.
- Beside it stands the record, `shop.cove.from`.

### When protoc runs

The record holds, a line each: the digest of the module's text, the digest of what it was made from, and every schema that `protoc` read. After an empty line comes what `protoc` printed. Cove gets the list of schemas from `protoc` itself, by `--dependency_out`.

`protoc` runs again unless all of this holds:

1. The module's text has the recorded digest. So an edited file is made anew, and so is one that another `cove` replaced in between.[^race]
2. The schemas' texts and the two tools' path, size and time of change give the recorded digest.
3. No schema is hidden now. A schema is hidden when a new file of its name stands in an earlier search directory.

A schema that was written while `protoc` ran leaves the second line empty, so the next run makes the module again. `ModuleNames` has the same rule ([module_names.cpp:557](../src/sema/module_names.cpp#L557)).

Each schema is one run of `protoc`.[^batch] A failed run leaves no record, so it runs again each time.

### What a generated module imports is generated too

The plugin writes `import common::money;` for a schema that `shop.proto` imports. When the importing module is generated, each of its imports outside `std` names a schema. Cove follows them as it follows all imports, so a user never lists them.[^transitive]

`protoc` gets the same directories in the same order as module search: `-I=source -I=<each COVE_PATH entry> …`. Before them stands `-I<name>=<file>` for the schema itself. That gives it the right name also where one directory lies in another, or where the project directory holds a file of the same name.

### Names

| Import line | Files | Result |
|---|---|---|
| `import generate proto api::shop;` | `source/api/shop.proto` | generated |
| `import generate proto api::shop;` | `source/api/shop.proto`, `source/api/shop.cove` | generated: the line says so |
| `import api::shop;` | the same two | `source/api/shop.cove` |
| both lines in one program | the same two | error: both would be module `api::shop` |
| `import api::shop;` | `source/api/shop.proto` only | error: cannot find the module, with the line to write |
| `import generate proto x::switch_;` | `source/x/switch.proto` | generated: `switch` is a keyword, so the module has an `_`, as the plugin names it |
| `import generate proto std::x;` | any | error: `std` is reserved |
| a schema that imports `my-file.proto` | | the plugin's error: a module cannot have the name `my-file` |

- There are no target files for schemas: `shop.x86_64.proto` is never looked for.
- `generate` is a word only before a name other than `as`. So a module named `generate` can still be imported, as `import generate;`, `import generate as g;` or `import generate { f };`.

### The schemas that protoc brings

`google/protobuf/timestamp.proto` and its like are searched last, in the directory where `protoc` itself looks for them: `<dir of protoc>`, its `include`, or `../include` beside it. They are ordinary messages until the ProtoJSON plan, as decided. A program that fills in a `Timestamp` writes `import generate proto google::protobuf::timestamp;`.

### How the two tools are found

- **`protoc`:** the file that `$PROTOC` names, else `protoc` on `PATH`. Any version that runs is taken; `protoc` itself reports a schema that is too new for it.
- **`protoc-gen-cove`:** beside the running `cove`, and nowhere else. So the plugin and std come from the same build. `make install` puts it there already.
- **In a checkout,** a new target `make plugin` builds it and links it beside `build/<profile>/cove`.

### Errors stand in the schema

`protoc`'s messages become Cove's own diagnostics at their place in the `.proto` file, in the terminal and in the editor. A last error at the import line says which module is missing:

```text
source/api/shop.proto:6:17: error: "common.Money" is not defined.
    6 | message Order { common.Money price = 1; }
      |                 ^
source/main.cove:1:1: error: protoc cannot generate module 'api::shop' from 'source/api/shop.proto'
    1 | import generate proto api::shop { Order };
      | ^
```

- A message without a place, such as the plugin's, goes behind a `: ` in that last error.
- `protoc` counts a tab as up to 8 columns. Cove turns its column into a byte of the line.
- Warnings are kept in the record and shown by every run, as long as they hold. They are shown only for schemas of the source root, and `-Werror` counts them.

### Unsaved schemas are checked as they are typed

The editor already sends the text of every unsaved file. Each unsaved `.proto` is written to a file in the run's temporary directory, and `-I<name>=<that file>` puts it in place of the saved one. Its path becomes the schema's again in all that `protoc` says. So errors stand where the user types.

### Running a tool in the editor is no new risk

The extension runs no check in a folder that is not trusted. In a trusted one, a check already runs `pkg-config` and gives the project's C flags to libclang. `protoc` comes from the user's own environment, its arguments come from Cove, and a schema cannot run anything. A generator that a project registers would run a command of the project, and then this question is open again.

### Room for registered generators

`GENERATORS` is a table of names and file extensions. Search, names, clashes, the record and the editor ask only the table and the module. What `proto` alone does is in `find_proto_tools` and `run_protoc`. A later plan would add rows from `cove.project`, each with its command. This plan builds nothing for it.

---

## Internal Structure

### `src/modules/generate.h`

```cpp
struct Generator {
    std::string_view name;       // `proto`, as the line writes it
    std::string_view extension;  // `.proto`, its schemas' file extension
};

inline constexpr auto GENERATORS = std::to_array<Generator>({{"proto", ".proto"}});

const Generator *find_generator(std::string_view name);

struct ProtoTools {
    std::string protoc;   // `$PROTOC`, else `protoc` on PATH, with its links resolved
    std::string plugin;   // protoc-gen-cove, beside cove
    std::string schemas;  // the directory of the schemas that protoc brings; or ""
    std::string problem;  // which of the two tools is missing and how to get it, or ""
};

ProtoTools find_proto_tools();

std::unique_ptr<SourceFile> generate_module(Program &program, const std::vector<std::filesystem::path> &dirs,
                                            const Import &import, const ProtoTools &tools, const std::string &schema,
                                            size_t dir);
```

`dir` is the index in `dirs` of the one that holds the schema. 0 is the source root. The result is null after an error.

### New fields

| Field | Holds |
|---|---|
| `Import::generator` | `proto`, as the line writes it; else empty |
| `Module::generator`, `Module::schema` | what made the module, and from which file |
| `BuildSettings::generated_dir` | where generated modules go. A program that is read beside the build's own gets it too |
| `Program::schema_files` | every schema that was read, or that an error is in |

### The run

```text
protoc --plugin=protoc-gen-cove=<plugin> --cove_out=<tmp> --dependency_out=<tmp>/schemas.d
       -I<name>=<file>        the schema, then each unsaved schema
       -I=<directory>         each search directory that exists
       <file>
```

`<tmp>` is `<generated_dir>/<pid>.tmp`. It is removed after the run. The module and then the record are put in place by `write_source`, which renames, so no reader sees half a file.

The text that the run checked is the text that the module gets (`make_source`). Nothing reads the file a second time.

---

## Ordered Implementation Steps

The prototype is the patch `/tmp/claude-1000/s/748794610763/scratchpad/plan-import-generate/prototype.patch`, against `130c7c96a`. Start from it if it is still there. Two things are missing in it: the message of step 3 for a `$PROTOC` that names no file, and that of step 4 for a module that the plugin did not write. Lines cited here are those of `130c7c96a`.

Suggested commits: the import line with generation and its tests; the editor; the documents. Each has its final form.

1. **`src/backend/cc.h`, `cc.cpp`.** Move `find_on_path` (line 83) and `depfile_inputs` (line 143) out of the unnamed namespace and declare them in the header. Their code does not change.
2. **`src/modules/imports.h`, `imports.cpp`.** Add `Import::generator`. Before `parse_module_import` in `parse_import` (line 87), call a new `parse_generator`. It acts when the token is `generate` and the next one is an identifier other than `as`. It notes the word for the index, and reports an unknown generator at its name: `'prot' is no generator; Cove has 'proto' (spec 2.9)`.
3. **`src/modules/generate.h`, `generate.cpp`:** the tools. When `$PROTOC` names a file that does not exist, the problem names `$PROTOC` and that file. Otherwise it says that `protoc` is not on `PATH`.
4. **The same file:** the record, the run and the diagnostics, as described above. The placed diagnostics' files go into `Program::scanned_files`, which keeps them alive; extend that field's comment. When `protoc` succeeds and the module is not there, the error says which file the plugin did not write.
5. **`src/program.h`.** Add the fields of the table above.
6. **`src/modules/module_graph.cpp`.**
    - `locate_schema` beside `locate` (line 152): each directory in order, a segment such as `struct_` standing for the keyword. It adds each path it tests to `looked_files`.
    - `resolve_import` (line 419) passes the generator: the line's own, or the importing module's when the path does not start with `std`.
    - `find_or_add` (line 451), in this order: the known module, if the generator is the same; the segments; the tools' problem; the search; the error for `std`; not found; the clash; then generate, or add as today. So a missing `protoc` is never reported as a missing schema.
    - `read_module` (line 386) loads a file only when the module has none yet.
    - `schema_hint` for a plain import that finds no module but finds a schema.
    - `importable_modules`, `files_read` and `print_module_graph`. `cove deps` prints `import generate proto api::shop` and `api::shop (build/generated/api/shop.cove, generated from source/api/shop.proto)`.
7. **`src/main.cpp`,** `generate_program` (line 1331): call `choose_target` for `deps` too, set `generated_dir`, then `load`. `choose_target` takes no lock for `deps`, as for a check.
8. **`src/project/watch.cpp`** line 68: also watch `.proto` files below `source/`. So a schema that was missing is noticed when it appears.
9. **`src/sema/index.cpp`** line 3391: start `headers` from `program.schema_files`. The `header` lines make the editor check again when a schema changes.
10. **`src/format/format.cpp`** line 730: `--libraries` leaves generated modules out.
11. **`src/lex/words.h`.** An `ImportWord` entry `generate`. Add it to `NO_EXAMPLE` (line 2268), since its example would need `protoc`. Add `generate` to the import words of `tools/vscode/gen_grammar.py` line 156, only before two names: `\bgenerate\b(?=\s+[A-Za-z_]\w*\s+[A-Za-z_])`. Write the grammar anew.
12. **`Makefile`.** A phony target `plugin`: it depends on `$(PLUGIN)` and links it to `$(BUILDDIR)/protoc-gen-cove`.
13. **`editors/vscode/check.js`.**
    - A generated module gets no check of its own: a document is not `enabled` (line 58) when `<its file>.from` exists. Checked alone, it would show errors about imports that are fine.
    - A document in which a build's last check showed a diagnostic is checked again with that build when it changes or is saved, beside the `readersOf` targets. Without this rule, a schema with an error on the first check would not be checked again when it is corrected, since that check made no index.
14. **`editors/vscode/completion.js`.**
    - `IMPORT_NAMED` and `IMPORT_LIST` allow `generate <name>` before the path. Write that part once.
    - `listItems` finds the module's file through `index.modules`, which lists each loaded module, instead of `importable`.
    - `withoutList`'s cache key uses the statement, which holds the generator, not only the path.
    - In the path of an `import generate` line, offer nothing. Today the names in scope would be offered there.
15. **`editors/vscode/package.json`** line 17: the trust text also names `protoc`.
16. **Tests,** as under Expected Behaviour.
17. **Documents,** as under Documentation Impact.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/modules/generate.h`, `src/modules/generate.cpp` |
| Create | `tests/project/test_generate.sh`, `tests/project/protoc.sh` (the stand-in) |
| Create | `docs/rationale/generated-modules.md` |
| Modify | `src/modules/imports.h`, `imports.cpp`, `module_graph.h`, `module_graph.cpp` |
| Modify | `src/program.h`, `src/main.cpp`, `src/backend/cc.h`, `src/backend/cc.cpp` |
| Modify | `src/project/watch.cpp`, `src/sema/index.cpp`, `src/format/format.cpp`, `src/lex/words.h` |
| Modify | `tools/vscode/gen_grammar.py`, `editors/vscode/syntaxes/cove.tmLanguage.json` (written by it) |
| Modify | `editors/vscode/check.js`, `completion.js`, `package.json` |
| Modify | `Makefile`, `tests/run.sh`, `tests/protoc_gen_cove.sh`, `tests/project/test_vscode.sh` |
| Modify | the documents under Documentation Impact |

---

## Expected Behaviour

CI has no `protoc`. So most tests use a stand-in, `tests/project/protoc.sh`, named by `$PROTOC`. It is a bash script of about 50 lines that takes the real arguments and reads a small form of schema:

- `import "x/y.proto";` is looked up through the `-I` flags and becomes an `import x::y;`.
- `message M` becomes `struct M { int value; }`.
- A line with `ERROR text` or `WARNING text` is printed as `<file>:<line>:<column>: …`.
- It writes the dependency file, and adds a line to `runs.log`, so that a test can count the runs.

`test_generate.sh` copies `$COVE` and an empty executable `protoc-gen-cove` into a directory of its own and sets `COVE_HOME`, since the plugin is looked for beside `cove`.

**The grid,** one loop over commands and kinds of program. Each cell must succeed and leave the module at the place given:

| | project | single file |
|---|---|---|
| `check`, `check --index`, `deps`, `query show`, `fmt --check` | `build/generated/` | the cache directory |
| `build`, `emit` | `build/generated/` | `cove-out/generated/` |
| `run` | `build/generated/` | the cache directory |
| `test`, `check --tests` | `build/generated/` | not possible |

**When `protoc` runs,** counted in `runs.log`:

| Change since the last run | Runs |
|---|---|
| none; `touch` of a schema; another profile; a test build | 0 |
| the schema's text, or that of one it imports | 1 for each module made from it |
| the generated file is edited or deleted | 1 |
| the stand-in or the plugin is replaced | 1 for each module |
| a file of an imported schema's name appears in an earlier directory | 1 for each module made from the hidden one |
| eight checks at once in an empty project, then one more | the last: 0, and no error in any |

**Errors,** each with its place:

| Case | Expected |
|---|---|
| no `protoc`; `$PROTOC` names no file; no plugin | one error at each import line that names what is missing |
| an error in the schema; in one it imports, on `COVE_PATH` | at its line and column, then the import's error |
| an error after a tab | the caret is below the right character |
| every row of the Names table | as there |
| `import generate prot a;`, `import generate proto;` | unknown generator; expected module name |
| a warning in a schema of `source/` | shown by the first and the second run; an error with `-Werror` |
| a warning in a schema on `COVE_PATH` | not shown |
| `--unsaved` with a schema's text | errors at the places in that text, under the schema's path. The next check without it uses the saved text |

**Other readers:**

- An unused `import generate` line warns with `--warn-unused-imports`, and the fix removes the whole line.
- `cove fmt` writes the line with single spaces, and `cove fmt --sort-imports` sorts it by its path. `cove fmt --libraries` leaves the generated file as it is.
- `check --watch` runs again after a schema on `COVE_PATH` with an error is corrected, and after a missing schema is created in `source/`.
- `check --index` has a `header` line for each schema and no `importable` line for a generated module.
- In `test_vscode.sh`: the completion of `import generate proto a::b { | }` lists the module's names, and that of `import generate proto a|` is empty. A generated file starts no check.

**With a real `protoc`:** a new part `import` of `tests/protoc_gen_cove.sh`, run through `check_protoc`, which prints a `SKIP` line where `protoc` is missing. It puts `cove` and the built plugin into one directory. It runs a project whose schema has a message of another schema, a `Timestamp`, and a file named `switch.proto`, and compares the program's output.

---

## Verification

- `make test ONLY='project/test_generate project/test_vscode project/test_watch project/test_index* project/test_fmt project/test_module_search_path project/test_pkg_config protoc-gen-cove* errors/* docs*'`, with `protoc` on `PATH`.
- `make test` once, and `make test-checked` once on the finished branch.
- Size, counted as in the other plans: the added lines of `git diff -U0 main -- src` that are not blank, comment or a closing `*/`, less the removed ones.
- By hand in VS Code, with a real `protoc`: type an error into an open `.proto` file, correct it, and use Go to Definition on a message.
- Timing: `cove deps` on a file with 50 schemas takes at most 15 ms when nothing changed.
- `make docs`.

---

## Documentation Impact

- **`docs/spec/2-modules.md`:** a new section 2.9, Generated modules, with the rules and the Names table; the line in the list of forms at the top; a link from 2.6.
- **`docs/rationale/generated-modules.md`,** with its entries in `docs/rationale.md` and `mkdocs.yml`: the line beside what it runs, why, cost, not chosen.
- **`docs/std/protobuf.md`:** "Generating a module" starts with the import line. Running `protoc` by hand comes second, for projects that check the module in. Remove "Generating as part of a build" from "What is left out".
- **`docs/build/projects.md`:** a section Generated modules beside Packages: `$PROTOC`, the plugin, the place of the files, when `protoc` runs. **`docs/build/commands.md`:** Watching. **`docs/build/editor-index.md`:** `header` lines also name schemas. **`docs/build/container-images.md`:** the packages `protobuf-compiler` and `libprotobuf-dev`, which a job installs itself.
- **`docs/editors/checking-and-navigation.md`, `limits.md`:** errors in schemas, and what Non-Goals leaves out.
- **`docs/tour/modules.md`** (one paragraph), **`docs/from-c/text-memory-and-containers.md`** line 34, **`README.md`** (features), **`docs/releases.md`** (New in the language).
- **`ROADMAP.md`** lines 5, 128 and 333.
- **`architecture/1-import-pre-pass.md`:** a heading Generated modules. **`7-driver.md`:** `choose_target` for `deps`, and the watch list. **`9-editor-support.md`:** the two rules of step 13.
- **`CLAUDE.md`:** `make plugin`. **`tests/CLAUDE.md`:** the stand-in.
- **`.agents/ssot/generated-modules.md`:** the decisions above as plan choices, the gaps below, and the open points that are now answered. **`protobuf.md`** and the two lines in `README.md`.

A `cove` block that holds the line stays a fragment in every document: `make test` compiles a labelled block, and that would need `protoc`.

---

## Potential Challenges

- **Other branches touch the same files.** `sort-imports` changes `imports.cpp` and `module_graph.cpp`, and replaces an action in the extension. Start from a `main` that has it.
- **A search directory with a `:` in its path** cannot be given to `protoc`, which splits there. `protoc`'s own error is shown. Record it as a gap.
- **Ubuntu 24.04 has `protoc` 3.21,** which was not tried. It knows every flag that is used. The new part of `tests/protoc_gen_cove.sh` shows it where that version is installed.
- **A check that is killed during a run** leaves `<pid>.tmp` in `generated/`. A run takes about 4 ms, and `cove clean` removes what is left.

---

## Critical Files

- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp), lines 72 to 190 and 380 to 500: the search and the loader.
- [src/backend/cc.cpp](../src/backend/cc.cpp), lines 60 to 230 and 676: dependency files, records, `pkg_config`.
- [src/sema/module_names.cpp](../src/sema/module_names.cpp), lines 285 to 410: the precedent for a file written during a run.
- [src/support/source.h](../src/support/source.h): `write_source`, `files_digest`, `unsaved_paths`.
- [tools/protoc-gen-cove/source/model.cove](../tools/protoc-gen-cove/source/model.cove), `name_segment`: how the plugin names a module.
- [editors/vscode/check.js](../editors/vscode/check.js), `registerCheckOnSave`.
- [docs/conventions.md](../docs/conventions.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **A second plan, `generated-modules-in-the-editor`.** This plan is useful without it, and the editor says nothing wrong until then. It would hold three parts:
    - Completion of schema paths after `import generate proto`, from new lines of the index.
    - Import suggestions for names that a generated module declares, with the right line.
    - Go to Definition from a generated name to its place in the `.proto` file. The plugin would write each declaration's line into the module, as a comment in a fixed form.
- **Renaming a `.proto` file** does not change the import lines. The next check reports them.
- **Registered generators, ProtoJSON, a `.proto` parser of Cove's own.**
- **Building without `protoc` from files that are already in `build/generated/`.** Who wants that checks the module in, by `protoc --cove_out=source`, and writes `import a::b;`.
- **Checking the version of `protoc`.**

---

## Notes

[^measured]: The prototype was built from `130c7c96a` and tried with protoc 37.1. It ran a project and a single file with a
    message of a schema on `COVE_PATH` and a `Timestamp`, `cove test`, `--watch`, `fmt`, `--unsaved`, eight checks at
    once, and every error of this plan but the two named under the steps. The count is net: 435 lines added and 75
    removed, of which 70 only move in `cc.cpp`. The budget adds 20 lines for the two messages and the review. No part
    of the extension was written, so its budget is an estimate.

[^readers]: Found by `grep -rn 'in_source_root' src`, 16 uses in 10 files outside `src/modules/` and `program.h`. Each treats "not in the
    source root" as "not the user's code": warnings, fixes, rewrites, strict C visibility. A generated module imports
    only std and other generated modules, so the last makes no difference.

[^race]: An editor's check takes no lock, so it can write while a build runs. Two runs can then leave the module of one
    and the record of the other. Without the digest of the text, a module from an old schema could stand beside a record
    that calls it current. With it, the next run makes the module again.

[^batch]: Measured with protoc 37.1 on a Ryzen 9 7900, 50 schemas that each import `timestamp.proto`. One run for each
    took 0.20 s, 4 ms a schema, of which 2 ms is only starting `protoc`. One run for all took 0.018 s. But
    `--dependency_out` takes a single schema a run, and without it Cove would have to read `.proto` files itself to know
    what they import. So a first build of 50 schemas costs about 0.15 s more, once. With nothing changed, 50 schemas
    cost about 5 ms in all. An ordinary check takes 60 ms.

[^transitive]: Rejected: letting the plugin write `import generate proto …`. Modules that are checked in would then need
    `protoc` in every build. Also rejected: making the user list every schema, as `protoc` asks. The module's import
    lines already say it. A schema that is imported but whose types no field uses is not generated, since no module
    imports it.
