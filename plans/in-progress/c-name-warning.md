# C Name Warnings — Implementation Plan

## Overview

A new setting makes cove warn at each use of a **C name** in the user's own modules. A C name is a name that name resolution binds to a declaration or macro of a C header (`NamePath::c_decl`), unqualified (`printf`, `NULL`, `size_t`) or through a module (`libc::printf`). The point is to show where a program still uses C rather than Cove and std. The setting is off by default. `warn_c_names = true` under `[build]` in `cove.project` turns it on for a project, and `--warn-c-names` turns it on for one command, also for a single file.

Two kinds of C name stay quiet. A name a module's own `import c` headers bring does not warn in that module, since it wraps C on purpose. A name that a Cove module passes on by a list, as `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` in std::io does, does not warn either. So `FILE` through std::io and `int32_t` through std::types are quiet, while `printf`, `memcpy`, `NULL`, `assert` and `malloc` through std::libc warn.

The warning is printed where `NamePath::c_decl` is set, in `Resolver::bind_c_name` ([src/sema/resolve.cpp:516-541](../src/sema/resolve.cpp#L516-L541)). The header reader ([src/sema/c_headers.cpp:1053-1097](../src/sema/c_headers.cpp#L1053-L1097)) records two new sets per module, its own header names and the names it passes on by a list. The driver ([src/main.cpp](../src/main.cpp)) and the project reader ([src/project/project.cpp:172-180](../src/project/project.cpp#L172-L180)) carry the setting into `Program`.

**Budget: at most 55 net lines of code in `src/`**, not counting blank lines and comments, and at most 100 lines in total with them (insertions minus deletions). The estimate is about 48 code lines: 17 in `c_headers.cpp`, 20 in `resolve.cpp`, 6 in `main.cpp`, 3 in `program.h` and 2 in the project files. Tests and docs are extra: two diagnostics tests, one project test, and edits to `docs/build.md`, `docs/from-c.md` and `CLAUDE.md`.

Line numbers are those of `main` at `fcb1040`.

---

## Architecture Decisions

### Decisions made by the user (2026-11-28)

1. A compile flag turns the warnings on; they are off by default.
2. **Passed-on names are exempt.** A C name that a Cove module passes on by name in an `export import` list does not warn: std::io's `FILE`, `stdin`, `stdout`, `stderr`, `EOF`, `size_t`, and std::types::integer's `int32_t`, `size_t` and the rest. Direct uses of `printf`, `memcpy`, `NULL`, `assert` and `malloc` still warn.
3. **Own headers are exempt.** A module is not warned about names from its own `import c` headers, only about C names it reaches through other modules.

Everything below that is not in this list is a plan choice, open to change.

### The warning is printed in `bind_c_name`, the one place `c_decl` is set

`Resolver::bind_c_name` ([src/sema/resolve.cpp:523](../src/sema/resolve.cpp#L523)) is the only code that sets `NamePath::c_decl`, for value names and type names alike. It warns there, right after setting `c_decl`, when `c_decl` is not null and the use is not exempt. The message follows the must-use warning's shape ([src/sema/check.cpp:318](../src/sema/check.cpp#L318)) and goes through the same `warning()` of [src/support/diag.h](../src/support/diag.h). A pass over the resolved names after resolution cannot do the job, because `bind_c_name` erases the `m::` of `m::name` before it returns.[^why-in-resolver]

`bind_c_name` must therefore keep three things before it erases the module segment: the location of the whole name, its spelling as written, and, for `m::name`, the module `m` names. The warning points at the first segment and quotes the spelling as written.

### A use warns only in a checked module

The Resolver gets a `bool warn_c_names` from `resolve_names` ([src/sema/resolve.cpp:1014-1021](../src/sema/resolve.cpp#L1014-L1021)), true for a module when all three hold:

- `Program::warn_c_names` is on;
- the module is in the source root (`Module::in_source_root`), so std and `COVE_PATH` libraries are never checked;
- the module is not a test file (`Module::is_test_file`).[^test-files]

### Which uses are exempt

Each module gets two new sets, filled by `read_c_headers`:

- `Module::c_own` (a `CDeclarations`): what the module's own `import c` headers bring, a copy of `c_exported` taken before re-exports are folded in. Filled only when `Program::warn_c_names` is on and the module is in the source root, the only modules that read it.
- `Module::c_listed` (an `std::unordered_set<std::string>`): the C names the module passes on through an `export import` with a list, plus, for each module it re-exports whole, that module's `c_listed`. Filled for every module, folded until nothing grows, in the same loop as `c_exported`.

A use of the C name `n` in module `M` is exempt in these cases:

| Written | Exempt when |
|---|---|
| `n` | `M.c_own` has `n`, or `M.c_listed` has `n`, or the target of any of `M`'s imports has `n` in its `c_listed` |
| `m::n` | the module `m` names has `n` in its `c_listed` |

So one quiet path is enough: a name that a file reaches both through a list and through a whole module does not warn.[^any-path] A module's own list counts like its own headers: a module that passes `FILE` on by a list does not warn about its own uses of `FILE`.[^own-list]

| Module `main` imports | Use | Warns? | Why |
|---|---|---|---|
| `std::io` | `FILE`, `stdout`, `io::FILE` | no | std::io lists them in `export import std::libc::io { … }` |
| `std::types` | `int32_t`, `size_t`, `types::int32_t` | no | std::types re-exports std::types::integer whole, which lists them |
| `std::types` and `std::libc` | `int32_t` | no | the path through std::types is quiet |
| `std::libc` only | `int32_t`, `printf`, `NULL`, `assert`, `libc::printf` | yes | std::libc passes nothing on by a list |
| `std::libc::io { printf }` (a plain list) | `printf` | yes | only an `export import` list passes a name on |
| (its own `import c "own.h";`) | `own_count` | no | `main`'s own header |
| `wrap`, which has `import c "wrap.h";` | `wrap_make`, `wrap::wrap_make` | yes | `wrap`'s header, not `main`'s |
| `wrap`, which has `export import std::libc::io { FILE };` | `wrap::FILE`, `FILE` | no | `wrap` lists it |

Inside `wrap`, `wrap_make` and `FILE` are quiet: the first is its own header's, the second its own list's.

### What is a use follows what resolution records

Only names `bind_c_name` binds to a declaration or macro warn. Uses that resolution does not bind to a `CName` never warn: a C name no visible header declares (one from a header reached only through `#include`, which `c_decl` leaves null), C struct tags and members (`struct tm`, `p.tm_year`), an impl head or `T::f` on a C typedef, attributes (`[[gnu::cleanup(free)]]`), names inside a macro's expansion and the names of an `import c` list. A C name inside a macro's argument is an ordinary Cove expression, so `NULL` in `assert(p != NULL)` warns, as `assert` does.

The resolver visits each name once, so each use warns once. Warnings are not deduplicated by `diag.cpp` (only errors are), and they need not be.

### The message

`'<name as written>' is a C name, not a Cove declaration (warn_c_names)`, at the first segment of the name:

```text
main.cove:11:5: warning: 'printf' is a C name, not a Cove declaration (warn_c_names)
main.cove:13:5: warning: 'libc::printf' is a C name, not a Cove declaration (warn_c_names)
```

`-Werror` makes these warnings errors, as it does every cove warning.[^werror]

### The setting copies `c_visibility` and the profile booleans

The precedent is `c_visibility` ([src/main.cpp:702-707](../src/main.cpp#L702-L707), [src/project/project.cpp:167](../src/project/project.cpp#L167)): a `[build]` key, an option, and a `Program` field the driver sets in `run_program` before loading. Being a boolean, the key goes in `apply_key`'s `bools` map beside `debug_info` ([src/project/project.cpp:172-180](../src/project/project.cpp#L172-L180)), which already rejects a value other than `true` or `false`. The option copies `--no-debug-info`: a field of `Options` and one `else if` in `parse_options` ([src/main.cpp:237-250](../src/main.cpp#L237-L250)).

The setting is on when the option is given or the project's key is `true`. There is no option to turn it off for one command.[^no-off]

| `cove.project` `[build] warn_c_names` | Command line | Warnings |
|---|---|---|
| not set | none | off |
| `true` | none | on |
| not set | `--warn-c-names` | on |
| (single file: not read) | `--warn-c-names` | on |
| (single file: not read) | none | off |

Every command that resolves names honours it: `build`, `run`, `emit`, `check` and `test`. The VS Code extension runs `cove check` in the project directory, so it shows the warnings when the project sets the key, with no change to the extension.[^vscode]

### The header cache is unchanged

`c_own` and `c_listed` are derived from `c_exported` after the headers are read or loaded from `cove-c-headers.cache`, so the cache's contents and key stay as they are.

---

## Public API

`src/program.h`, `struct Module`, after `CDeclarations c_exported;` ([line 56](../src/program.h#L56)):

```cpp
/** What its own `import c` headers bring, before re-exports: names warn_c_names leaves quiet here; filled only then. */
CDeclarations c_own;

/**
 * The C names it passes on through an `export import` list, and those that each module it re-exports whole passes on
 * so: names warn_c_names leaves quiet in its importers.
 */
std::unordered_set<std::string> c_listed;
```

`src/program.h`, `struct Program`, after `bool strict_c_visibility = false;` ([line 134](../src/program.h#L134)):

```cpp
/** Warn at each use of a C name in the source root's modules, test files excepted (warn_c_names); set by the driver. */
bool warn_c_names = false;
```

`src/project/project.h`, `struct Project`, after `std::string c_visibility;` ([line 47](../src/project/project.h#L47)):

```cpp
bool warn_c_names = false;
```

`src/main.cpp`, `struct Options`, after `bool warnings_as_errors = false;` ([line 140](../src/main.cpp#L140)):

```cpp
bool warn_c_names = false;
```

Private changes in `src/sema/resolve.cpp`:

```cpp
Resolver(Module &module, const ImplTable &impls, TypeTable &types, bool warn_c_names);
bool is_quiet_c_name(const Module *through, const std::string &name) const;
bool _warn_c_names;
```

New private function in `src/sema/c_headers.cpp`, in the anonymous namespace after `merge_reexported`:

```cpp
bool add_listed(Module &module, const Import &import);
```

---

## Implementation

### `add_listed` in `src/sema/c_headers.cpp`

```cpp
/**
 * Add to `module.c_listed` the C names `import` passes on through its list, or, when it re-exports its target whole,
 * the names the target passes on so (warn_c_names); none for a plain import.
 *
 * @returns true if `module.c_listed` gained a name.
 */
bool add_listed(Module &module, const Import &import) {
    if (!import.is_export || import.target == nullptr) {
        return false;
    }

    size_t before = module.c_listed.size();

    // An `export import` without a list, `{ * }` included, passes its target on whole (spec 2.2, 2.5).
    if (import.names.empty()) {
        module.c_listed.insert(import.target->c_listed.begin(), import.target->c_listed.end());
    }

    for (const ImportedName &name : import.names) {
        if (import.target->c_exported.has(name.name)) {
            module.c_listed.insert(name.name);
        }
    }

    return module.c_listed.size() != before;
}
```

A listed Cove name (std::io's `Error`) is not in the target's `c_exported`, so it is not added.

### `read_c_headers` in `src/sema/c_headers.cpp`

Three edits, in order:

1. In the first loop ([line 1057](../src/sema/c_headers.cpp#L1057)), after `drop_macros(module->c_exported);` at [line 1066](../src/sema/c_headers.cpp#L1066), take the copy. At this point `c_exported` holds only the module's own headers' names, since the fold comes later:

    ```cpp
    // Before the fold below adds what the module re-exports: its own headers' names (warn_c_names).
    if (program.warn_c_names && module->in_source_root) {
        module->c_own = module->c_exported;
    }
    ```

2. In the fold loop ([line 1075-1077](../src/sema/c_headers.cpp#L1075-L1077)), after `grew = merge_reexported(module->c_exported, import) || grew;`, add:

    ```cpp
    grew = add_listed(*module, import) || grew;
    ```

    The call comes first in the `||`, so it always runs, as `merge_reexported`'s does. Its result joins `grew`, so the loop repeats until `c_listed` stops growing too: a module may re-export a module whose `c_listed` grows later in the same pass.

3. Extend the comment above the fold loop ([line 1070-1071](../src/sema/c_headers.cpp#L1070-L1071)) with one sentence: `c_listed` gathers, the same way, what each module passes on by a list.

### `bind_c_name` and its helper in `src/sema/resolve.cpp`

```cpp
bool bind_c_name(NamePath &path, bool as_type) {
    const CDeclarations *c = path.is_qualified() ? c_exports_naming(path) : &_module.c_visible;

    if (c == nullptr) {
        return false;
    }

    // What a warning needs from the name as written, before `m::` is dropped (warn_c_names).
    Loc loc = path.loc();
    std::string spelling = path.spelling();
    const Module *through = path.is_qualified() ? _scope.module_bindings.at(path.segments[0].name) : nullptr;

    path.segments.erase(path.segments.begin(), path.segments.end() - 1);

    // … the existing lines up to and including `path.c_decl = …;` stay as they are …

    if (path.c_decl != nullptr && _warn_c_names && !is_quiet_c_name(through, name)) {
        warning(loc, "'" + spelling + "' is a C name, not a Cove declaration (warn_c_names)");
    }

    return true;
}

/**
 * True for a use of the C name `name` that warn_c_names leaves quiet: through `m::`, one module m passes on by a list;
 * unqualified, one this module's own headers bring, or that it or a module it imports passes on by a list.
 *
 * @param through - the module of `m::name`, or null for an unqualified name.
 */
bool is_quiet_c_name(const Module *through, const std::string &name) const {
    if (through != nullptr) {
        return through->c_listed.contains(name);
    }

    auto lists = [&](const Import &import) { return import.target != nullptr && import.target->c_listed.contains(name); };

    return _module.c_own.has(name) || _module.c_listed.contains(name) ||
           std::ranges::any_of(_module.imports.imports, lists);
}
```

`_scope.module_bindings.at(…)` cannot throw: `c_exports_naming` returned non-null, which it does only when the binding exists. `name` is the existing local `const std::string &name = path.segments[0].name;`, read after the erase.

`resolve_names` passes the flag:

```cpp
for (const auto &module : program.modules) {
    // Only the user's own modules are checked, test files excepted (warn_c_names).
    bool warn = program.warn_c_names && module->in_source_root && !module->is_test_file;
    Resolver(*module, program.impls, program.types, warn).run();
}
```

`_warn_c_names` is a `bool` member after `_types`, set by the constructor, with the comment `/** Warn at each use of a C name that is not quiet (warn_c_names). */`.

### The driver in `src/main.cpp`

- `USAGE`: under `options:`, after the `--c-visibility V` line, add `  --warn-c-names    warn at each use of a C name in the source's modules, own headers and listed names excepted`; add `[--warn-c-names]` after `[--c-visibility V]` in the `cove test` usage line.
- `parse_options`: `} else if (arg == "--warn-c-names") { opts.warn_c_names = true; }` next to `--no-debug-info`.
- `run_program`, after `program.strict_c_visibility = …;` ([line 707](../src/main.cpp#L707)):

    ```cpp
    // Either the command line or the project turns the warnings on; nothing turns the project's off.
    program.warn_c_names = opts.warn_c_names || (project != nullptr && project->warn_c_names);
    ```

### The project reader in `src/project/project.cpp`

Add `{"build.warn_c_names", &project.warn_c_names}` to the `bools` map ([line 172](../src/project/project.cpp#L172)). The comment of `struct Project` in `project.h` needs no change.

---

## Ordered Implementation Steps

1. **`src/program.h`**: add `Module::c_own`, `Module::c_listed` and `Program::warn_c_names` as in `## Public API`. Check: `make` builds.
2. **`src/project/project.h`, `src/project/project.cpp`**: add `Project::warn_c_names` and its `bools` entry. Check: `make`; a `cove.project` with `[build]` and `warn_c_names = "yes"` fails with `'warn_c_names' must be true or false`.
3. **`src/main.cpp`**: add `Options::warn_c_names`, the option, the two usage lines and the assignment in `run_program`. Check: `build/debug_checked/cove emit --warn-c-names tests/run/<any>/main.cove -d <a scratch directory>` is accepted (no warnings yet).
4. **`src/sema/c_headers.cpp`**: add `add_listed` after `merge_reexported` ([line 587-605](../src/sema/c_headers.cpp#L587-L605)) and the three edits to `read_c_headers`. Check: `make`; `make test` still passes (nothing reads the sets yet).
5. **`src/sema/resolve.cpp`**: the constructor parameter and member, the captures and the warning in `bind_c_name`, `is_quiet_c_name` after `bind_c_name`, and the flag in `resolve_names`. Check: `grep -n "warn_c_names" src/sema/resolve.cpp` shows the member, the condition in `bind_c_name` and the computation in `resolve_names`.
6. **`tests/diagnostics/c_name_warnings/`**: the test of `## Expected Behaviour`, cases 1-11, with a `flags` file holding `--warn-c-names`. Write `expected.txt` from the cases, then compare with the run; the lines must be exactly the warnings listed, in the order cove prints them (module by module, each in source order). Check: `make test` passes it.
7. **`tests/diagnostics/c_name_warnings_off/`**: case 12, no `flags` file, an empty `expected.txt`. Check: `make test`.
8. **`tests/project/test_c_names.sh`**: cases 13-17, with the license header. Check: `make test`.
9. **Docs**: `docs/build.md`, `docs/from-c.md` and `CLAUDE.md` as `## Documentation Impact` says. Check: `make test` (fences, website with `mkdocs build --strict`).
10. **Budget**: `git diff --numstat main -- src/` sums to at most 100 inserted minus deleted lines, and at most 55 without blank and comment lines.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Create | `tests/diagnostics/c_name_warnings/main.cove` |
| Create | `tests/diagnostics/c_name_warnings/wrap.cove` |
| Create | `tests/diagnostics/c_name_warnings/own.h` |
| Create | `tests/diagnostics/c_name_warnings/wrap.h` |
| Create | `tests/diagnostics/c_name_warnings/flags` |
| Create | `tests/diagnostics/c_name_warnings/expected.txt` |
| Create | `tests/diagnostics/c_name_warnings_off/main.cove` |
| Create | `tests/diagnostics/c_name_warnings_off/expected.txt` |
| Create | `tests/project/test_c_names.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All cases are automated. Cases 1-11 are one diagnostics test, `tests/diagnostics/c_name_warnings/`, run as `cove emit main.cove --warn-c-names`. Its files (test files carry no license header):

- `own.h`: `int own_count(void);`
- `wrap.h`: `void wrap_make(void);`
- `wrap.cove` (the warnings of case 11 are at 8:5 and 9:5):

    ```cove
    import c "wrap.h";
    import std::libc;
    export import std::libc::io { FILE };

    void wrap_twice() {
        wrap_make();
        FILE *f = nullptr;
        int32_t n = 2;
        printf("%d\n", n);
        (void)f;
    }
    ```

- `main.cove` (line numbers as in the table below):

    ```cove
    import c "own.h";
    import std::io;
    import std::types;
    import std::libc;
    import wrap;

    int main() {
        FILE *f = stdout;
        int32_t n = own_count();
        size_t s = 0;
        printf("%d\n", n);
        void *p = NULL;
        libc::printf("x\n");
        io::FILE *g = f;
        types::int32_t m = 1;
        assert(n > 0);
        wrap_make();
        wrap::wrap_make();
        wrap::FILE *h = f;
        return 0;
    }
    ```

`cove emit` writes C but does not compile it, so the unused variables do not matter. A check of the current compiler's `cove check --index` on these files showed every C name above bound to a header declaration or macro (`NamePath::c_decl`), `assert`, `NULL`, `libc::printf`, `io::FILE` and `types::int32_t` included.

| # | Module, line: use | Reached through | Expected |
|---|---|---|---|
| 1 | main, 11: `printf` | std::libc, whole | `main.cove:11:5: warning: 'printf' is a C name, not a Cove declaration (warn_c_names)` |
| 2 | main, 12: `NULL` | std::libc (a macro) | warning at 12:15, `'NULL'` |
| 3 | main, 16: `assert` | std::libc (a function-like macro) | warning at 16:5, `'assert'` |
| 4 | main, 13: `libc::printf` | `m::name` through std::libc | warning at 13:5, `'libc::printf'` |
| 5 | main, 8 and 14: `FILE`, `stdout`, `io::FILE` | std::io's list | no warning |
| 6 | main, 9, 10, 15: `int32_t`, `own_count`, `size_t`, `types::int32_t` | std::types (whole) → std::types::integer's list, also std::libc for `int32_t`; `own_count` from `own.h` | no warning |
| 7 | main, 17: `wrap_make` | wrap's own header | warning at 17:5, `'wrap_make'` |
| 8 | main, 18: `wrap::wrap_make` | `m::name` through wrap, not listed | warning at 18:5, `'wrap::wrap_make'` |
| 9 | main, 19: `wrap::FILE` | wrap's list | no warning |
| 10 | wrap, 6 and 7: `wrap_make`, `FILE` | wrap's own header; wrap's own list | no warning |
| 11 | wrap, 8 and 9: `int32_t`, `printf` | std::libc only | warnings at 8:5, `'int32_t'`, and 9:5, `'printf'` |

So `expected.txt` holds exactly eight warnings, all with the same message shape.

Further cases:

| # | Setup | Expected |
|---|---|---|
| 12 | `tests/diagnostics/c_name_warnings_off/main.cove`: `import std::libc;` and a `main` calling `printf("hi\n");`; no `flags` file | no diagnostic (empty `expected.txt`) |
| 13 | project with `[build]` `warn_c_names = true`, `source/main.cove` calling `printf` through `import std::libc;`; `cove check` | succeeds, stderr has `'printf' is a C name` (what the VS Code extension runs) |
| 14 | same project without the key: `cove check`, then `cove check --warn-c-names` | first prints no such warning; second does |
| 15 | key set, plus `-Werror` | `cove check -Werror` fails with `'printf' is a C name, not a Cove declaration (warn_c_names) [-Werror]` |
| 16 | key set; `path/cwrap.cove` calls `printf` through `import std::libc;`, `source/main.cove` imports `cwrap`, `COVE_PATH=path` | no warning for `path/cwrap.cove`: only source-root modules are checked |
| 17 | key set; `source/util.cove` and `source/util_test.cove` both call `printf` through `import std::libc;`, the test file imports `util`, `import std::test;`, and has one `[[test]] void prints() {}`; `cove check --tests` | a warning in `util.cove`, none in `util_test.cove` |
| 18 | `[build]` `warn_c_names = "yes"` | `cove check` fails with `'warn_c_names' must be true or false` (case of the project test too) |

`tests/project/test_c_names.sh` covers cases 13-18 in that order, using `fails` from `lib.sh` for 15 and 18 and `[[ … ]]` on captured stderr for the others.

---

## Verification

- `make` (clang-tidy gate, sanitizers) and `make test`: every existing test still passes, which also shows that the warnings are off by default (no existing `expected.txt` gains a line), plus the three new tests.
- `grep -rn "warn_c_names" src/` lists only `program.h`, `project.h`, `project.cpp`, `main.cpp`, `c_headers.cpp` and `resolve.cpp`.
- The budget check of step 10.
- Manual, in VS Code with the extension installed: in a project whose `cove.project` sets `warn_c_names = true`, save a file that calls `printf`; the Problems view shows the warning at `printf`.

---

## Documentation Impact

- **`docs/build.md`**:
    - In the `cove.project` example ([line 54-59](../docs/build.md#L54-L59)), after `c_visibility`, add `warn_c_names = true          # warn at each use of a C name (default false)`, aligned with the other comments.
    - In the key table ([line 80](../docs/build.md#L80)), after the `c_visibility` row: `` | `[build]` | `warn_c_names` (applies to the modules in `source/`) | `true` or `false` | `false` | ``.
    - After the `c_visibility` paragraph ([line 96](../docs/build.md#L96)), a paragraph: `warn_c_names = true` makes cove warn at each use of a C name in a module of `source/`, so you can find where a program still uses C rather than Cove and std. A C name is one that resolves to a declaration or macro of a C header, unqualified (`printf`, `NULL`, `size_t`) or through a module (`libc::printf`). Two kinds stay quiet: names a module's own `import c` headers bring, which it wraps on purpose, and names a module passes on by a list in `export import`, such as std::io's `FILE` and `stdout` or std::types' `int32_t` and `size_t`, when any of the file's imports reaches them that way. Test files, and modules from `COVE_PATH` and the system directory, are not checked. Names Cove leaves to the C compiler without a declaration, C struct tags and members, attributes and the names inside a macro's expansion never warn. `--warn-c-names` turns the warnings on for one command, and is the only way for a single file. `-Werror` makes them errors. The VS Code extension runs `cove check`, which reads `cove.project`, so it shows them when the project sets the key.
    - In the options table ([line 139-141](../docs/build.md#L139-L141)), after `--c-visibility V`: `` | `--warn-c-names` | warn at each use of a C name, as `warn_c_names = true` does; for a single file, the only way to turn the warnings on | ``.
- **`docs/from-c.md`**: in "Calling C from Cove" ([line 60-69](../docs/from-c.md#L60-L69)), a last bullet: **Finding the C you still use.** `warn_c_names = true` in `cove.project`, or `--warn-c-names`, warns at each C name your modules use, except their own headers' names and those a module passes on by a list, such as std::io's `FILE` ([cove.project](build.md#coveproject)).
- **`CLAUDE.md`**:
    - Architecture item 3, after the sentence on `NamePath::c_decl` binding: with `Program::warn_c_names` (`--warn-c-names`, `[build] warn_c_names`), `bind_c_name` warns at each C name it binds in a module of the source root that is not a test file, unless `is_quiet_c_name` finds it in the module's `c_own`, its `c_listed` or an import target's `c_listed`, or for `m::name` in m's `c_listed`.
    - Architecture item 6, after the sentence on `Module::c_exported` folding re-exports: `Module::c_listed`, folded in the same loop by `add_listed`, holds the C names a module passes on through an `export import` list or through a whole re-export of a module that does, and `Module::c_own` a copy of a source-root module's `c_exported` before the fold, taken only with `warn_c_names`.
    - Architecture item 7: the option and key, set on `Program::warn_c_names` in `run_program`, the option or the key turning it on.
    - Known gaps: a C name no visible header declares, C tags and members, an impl head or `T::f` on a C typedef, attributes and names in macro expansions do not warn under `warn_c_names`; a single file in VS Code gets no such warnings, as the extension passes no option.
    - Decisions already made: a bullet "C name warnings (user decisions, 2026-11-28)" with the three decisions of this plan, followed by "Plan choices, not the user's and open to change (`plans/implemented/c-name-warning.md`)": source-root modules only, test files excepted; any quiet path wins; a module's own list counts as its own; `m::name` quiet only when m passes the name on by a list; `-Werror` applies; no option to turn the key off; the message text.
- The spec is unchanged: the warning is a tool diagnostic and changes no rule of the language. The VS Code extension and `docs/editors.md` are unchanged.

---

## Potential Challenges

- **`bind_c_name` erases the module segment before `c_decl` is known**: take `loc`, `spelling` and `through` before the `erase`, as the snippet shows.
- **The fold must count `c_listed` growth**: if `add_listed`'s result does not join `grew`, a whole re-export of a module that is folded later misses names; keep `add_listed(…)` on the left of `|| grew`.
- **`std::types` reaches `int32_t` through a whole re-export of a module with a list**: `std::types.c_listed` only gets `int32_t` because whole re-exports copy the target's `c_listed`; case 6 tests it.
- **Warning order in `expected.txt`**: modules are resolved in `program.modules` order; take the order from the first run, after checking that the set of lines matches cases 1-11 exactly.
- **clang-tidy**: the lambda in `is_quiet_c_name` and the capture `const Module *through` follow the file's existing style; `std::ranges::any_of` is already used there (`<algorithm>` is included).

---

## Critical Files

- [src/sema/resolve.cpp:446-565](../src/sema/resolve.cpp#L446-L565): `lookup_file_scope`, `c_exports_naming`, `bind_c_name`, `resolve_value_name`; and [line 230-262](../src/sema/resolve.cpp#L230-L262), `resolve_type_name`, the other caller of `bind_c_name`.
- [src/sema/c_headers.cpp:567-605](../src/sema/c_headers.cpp#L567-L605) (`merge`, `drop_macros`, `merge_reexported`, the precedent for `add_listed`) and [line 1053-1097](../src/sema/c_headers.cpp#L1053-L1097) (`read_c_headers`).
- [src/program.h:45-63](../src/program.h#L45-L63) (`Module`'s C fields) and [line 133-134](../src/program.h#L133-L134).
- [src/main.cpp:699-707](../src/main.cpp#L699-L707): `run_program`, the precedent for setting a `Program` field from option and project.
- [src/project/project.cpp:165-181](../src/project/project.cpp#L165-L181): `apply_key`'s maps.
- [src/sema/check.cpp:318](../src/sema/check.cpp#L318): the must-use warning, the precedent for the message.
- [src/modules/imports.h](../src/modules/imports.h): `Import::is_export`, `names`, `target`, `passes_on`.
- [lib/std/io.cove](../lib/std/io.cove), [lib/std/types.cove](../lib/std/types.cove), [lib/std/types/integer.cove](../lib/std/types/integer.cove): the list re-exports the tests rely on.
- `tests/diagnostics/reexport_unlisted_c/` and `tests/project/test_c_visibility.sh`: the shape of the new tests.

---

## Non-Goals

- **Suppressing one use** (an attribute or a pragma): a module that wants a C name quiet wraps it, imports its header itself or passes it on by a list.
- **An option that turns the project's key off for one command**: nobody asked for one, and it can be added like `--no-debug-info` later.
- **Warning about C names resolution does not bind** (no declaration, tags, members, impl heads on C types, attributes, macro expansions, `import c` lists): the warning follows `NamePath::c_decl`, as the user defined it.
- **Checking std, `COVE_PATH` libraries and test files.**
- **A setting in the VS Code extension**: the project key reaches `cove check` already.
- **A summary or count of the warnings.**

---

## Notes

[^why-in-resolver]: The editor index ([src/sema/index.cpp:461](../src/sema/index.cpp#L461)) shows the limit of a later pass: it reads `NamePath::c_decl` after resolution, and CLAUDE.md records that "the module before `::` of a C name (`io::printf`) has no record, since resolution drops it". A later pass could not tell `libc::printf`, which warns, from `printf` reached another way, nor find the module whose list would make `io::FILE` quiet. Warning in `bind_c_name` also prints the warnings in source order within a module, with the other resolution diagnostics.

[^test-files]: Test files are left out because they name C functions by necessity: `test::mock(time, fake_time)` mocks a C function by its name (spec 7.9), and a test may print or compare with C freely without that being code the program ships. The helper modules a test imports are ordinary source-root modules and are checked. `Module::is_test_file` is set only in a test build (`load_tests` in [src/modules/module_graph.cpp:68](../src/modules/module_graph.cpp#L68)); other builds never load a test file.

[^any-path]: The brief proposed this rule. It matches how `c_visible` is built: a name visible through several imports has one entry, kept from the first merge, so resolution does not record which import supplied it. Deciding by the path that happened to merge first would make the warning depend on import order. Checking every import's `c_listed` is order-free and costs one set lookup per import, only for a C name that is about to warn.

[^own-list]: A module that writes `export import std::libc::io { FILE };` makes `FILE` part of its own interface, as std::io does; its importers are quiet about `FILE`, and warning in the module itself would ask it to stop using a name it publishes. The rule costs one `contains` in `is_quiet_c_name`.

[^werror]: Every cove warning becomes an error under `-Werror` through `set_warnings_as_errors` ([src/support/diag.cpp:73-88](../src/support/diag.cpp#L73-L88)); a separate rule for these warnings would need a second switch. A project that wants `-Werror` in CI while it still uses C leaves `warn_c_names` off there, or turns the warnings into a gate on purpose once it has moved off C.

[^no-off]: `c_visibility` has an option with a value because it has two modes; `warn_c_names` is a boolean that only the project or the command line turns on, so the simplest form is one option that turns it on. The profile booleans' `--no-debug-info` is the precedent should an off switch be wanted.

[^vscode]: `editors/vscode/check.js` runs `cove check --index` (and `--tests`) with fixed arguments in the project directory ([check.js:85](../editors/vscode/check.js#L85)), so `cove.project` is read and its key applies. Its diagnostic pattern already accepts `warning`. A single file opened outside a project gets no warnings, since the extension passes no option; CLAUDE.md's known gaps record it.

---

## Implementation Notes

- **The manual VS Code step of `## Verification` was not performed.** The worker ran under the constraint not to install anything into the user's VS Code. What the extension reads is covered by `tests/project/test_c_names.sh` case 13: `cove check` in a project whose `cove.project` sets `warn_c_names = true` prints the warning at `source/main.cove:2:14`, in the `file:line:col: warning:` form `check.js`'s pattern accepts. Seeing it in the Problems view stays a manual check for the user.
- No deviation from the plan otherwise. The lambda in `is_quiet_c_name` is written over three lines to stay within 120 columns, and line numbers were those of `b252e5f`, which differs from `fcb1040` only in `plans/`.
- **Own headers no longer exempt (the user's change, 2026-11-28).** After trying the flag, the user expected `printf` to warn in a module that writes `import c "stdio.h"` itself, as in `tests/run/generics`, and dropped user decision 3: the compiler cannot tell a module that wraps C on purpose from one that calls C directly. `Module::c_own` and its copy in `read_c_headers` are gone, `is_quiet_c_name` asks only the `c_listed` sets, and a module's own `export import` list still leaves its own uses of the listed names quiet (plan choice 3, which is list-based). The diagnostics test now expects `own_count` in `main` and `wrap_make` in `wrap` to warn; the advisory about transitive visibility hiding an own header's name from `c_own` no longer applies, so its known-gap clause is removed.
