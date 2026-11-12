---
depends-on: [simplify-compiler]
---

# Module Search Path, System Modules and C Library Linking — Implementation Plan

## Overview

Three changes to how Cove finds modules and links programs. First, `import foo;` looks in the source root, then in each directory of the colon-separated `COVE_PATH` environment variable, then in a system directory. The first match wins. Second, the top-level module name `std` is reserved: `import std::…` looks only in the system directory. Third, a C import can name libraries to link, `import c "zlib.h" link "z";`. Cove then links `-lz` into every program that contains that module, in project and single-file builds. A `zlib.cove` on `COVE_PATH` holding just that line becomes a binding module: importing it is all a program needs.

The search lives in the import pre-pass ([src/modules/module_graph.cpp:163](src/modules/module_graph.cpp#L163), `ModuleLoader::find_or_add`). The `link` clause is parsed in [src/modules/imports.cpp:58](src/modules/imports.cpp#L58). The driver passes the extra include directories and the libraries to the C compiler in `make_cc_command` ([src/main.cpp:179](src/main.cpp#L179)). Generated module headers are renamed from `<prefix>.h` to `<prefix>.cove.h`, so a binding module may share its name with its C header, and the check that forbade that is deleted ([src/backend/emit_c.cpp:512](src/backend/emit_c.cpp#L512)). The spec (sections 2, 2.2, 2.4, new 2.6, 7.4), `docs/build.md`, `docs/tour.md`, `CLAUDE.md` and `NOTES.md` change in the same work.

**Size budget: at most 80 added lines of code in `src/`, about 125 with doc comments and blank lines.** Deleting `check_header_names` removes about 18 code lines, so `src/` grows by about 60 code lines net. Tests and docs are not counted. This plan builds on `simplify-compiler`, which must be merged first. Every `src/` line number below refers to the tree after that merge (branch `feature/simplify-compiler` at `30eec14`).

---

## Architecture Decisions

### The search is a list of directories inside `ModuleLoader`

`ModuleLoader` keeps one list, `_dirs`: the source root, then the library directories (`COVE_PATH` entries, then the system directory). `find_or_add` tries `<dir>/<a>/<b>.cove` in each directory in order and takes the first file that exists. An import whose first segment is `std` tries only the last directory, the system directory. The module is still named by its import path, so a module found on `COVE_PATH` gets the same name and mangling it would have in the source root.[^one-list]

The rule, with a source root `source/`, `COVE_PATH=/opt/a:lib` and system directory `/usr/local/lib/cove`:

| Import | Files that exist | Result |
|---|---|---|
| `import extra;` | `lib/extra.cove`, `/usr/local/lib/cove/extra.cove` | `lib/extra.cove`: `COVE_PATH` comes before the system directory |
| `import net::greet;` | `source/net/greet.cove`, `/opt/a/net/greet.cove` | `source/net/greet.cove`: the source root comes first |
| `import std::text;` | `source/std/text.cove`, `lib/std/text.cove`, `/usr/local/lib/cove/std/text.cove` | the system directory's file: `std` looks nowhere else |
| `import std::text;` | `source/std/text.cove` only | error: `cannot find module 'std::text' (looked for '/usr/local/lib/cove/std/text.cove')` |

The same search applies to every import, whichever directory the importing module came from, as with Java's class path. Precedent: the single-root lookup it replaces, [src/modules/module_graph.cpp:179](src/modules/module_graph.cpp#L179).

### Library directories are computed once, before a project command changes directory

`cove::library_dirs()` reads `COVE_PATH` and `COVE_HOME` and returns absolute paths. `main()` stores the result in `Options::library_dirs` before `run_project` changes to the project directory. A relative entry such as `COVE_PATH=lib` therefore means `lib` under the directory `cove` was started in, in a project as for a single file.[^before-chdir] Empty entries (`a::b`, a trailing `:`) are skipped. Precedent: `run_project` captures `start_dir` before the same `chdir` ([src/main.cpp:355](src/main.cpp#L355)), and `make_cc_command` reads `CC` with `std::getenv` ([src/main.cpp:181](src/main.cpp#L181)).

### The system directory is `COVE_HOME`, else `../lib/cove` beside the executable

When `COVE_HOME` is set and not empty, it is the system directory itself, holding `std/…`. Otherwise the system directory is `<directory of the cove executable>/../lib/cove`, so an install at `/usr/local/bin/cove` uses `/usr/local/lib/cove`. The executable is found through `/proc/self/exe`, which is Linux's link to the running program. Elsewhere `COVE_HOME` must be set, which is recorded as a known gap.[^system-dir]

The repo gets no `lib/` directory and no `std` modules, and the Makefile does not change: the tests set `COVE_HOME` to a fixture directory, and one test checks the default layout by copying the binary.[^no-repo-std]

### A `std` entry file is rejected

`ModuleLoader::module_path_of` ([src/modules/module_graph.cpp:55](src/modules/module_graph.cpp#L55)) rejects an entry file whose module name starts with `std`, such as `cove deps source/std/text.cove --root source`. The message is `'<file>' cannot be a module: the name 'std' is reserved for system modules`. A file under `std/` in the source root or on `COVE_PATH` is otherwise just never found, with no diagnostic.[^std-entry]

### Each search directory that supplied a module becomes a `-I` directory

`Program::root` becomes `Program::module_dirs`: the source root, then each library directory that supplied a module, in the order first used. `make_cc_command` passes `-I <dir>` for each, after `-I <c dir>`. A binding module's companion C headers, such as a `zlib_extra.h` next to `zlib.cove`, are found that way. A program that uses only its source root gets exactly today's flags.[^supplied-only]

### `link` is a contextual keyword after the header string

The grammar is `import c "header.h" [link "name" (, "name")*] ;`. `link` is recognised only in that position, the way `as` is recognised after a module path ([src/modules/imports.cpp:82](src/modules/imports.cpp#L82)). Each name is a plain non-empty string literal, stored without quotes in `Import::libs`. Cove does not check the names further; a wrong one fails at the link.

| Source | `Import::libs` |
|---|---|
| `import c "zlib.h" link "z";` | `{"z"}` |
| `import c "openssl/ssl.h" link "ssl", "crypto";` | `{"ssl", "crypto"}` |
| `import c "stdio.h";` | `{}` |
| `import c "zlib.h" link z;`, `… link "";`, `… link "z",;` | error: `expected a library name string, like "z", after 'link'` |

The header string goes through the same helper, so `import c "";` is now rejected with the existing message `expected a plain "header.h" string after 'import c'` instead of reaching the C compiler as `#include ""`.

### Libraries link once each, importers first, before `[build] libs`

`Program::link_libs()` walks `build_order` from the end, which visits importers before the modules they import, and collects each module's link names in import order. A name already collected is skipped, so each library appears once, at its first position. Precedent: `Program::c_headers()` ([src/modules/module_graph.cpp:281](src/modules/module_graph.cpp#L281)), which collects headers the same way.

The link line is `<[build] ldflags> <profile ldflags> -l<link_libs…> -l<[build] libs…> -lm`. Libraries named by modules come before `[build] libs`, and `-lm` stays last.[^link-order]

| Modules | Link libraries |
|---|---|
| `main` imports `ssl`; `ssl.cove`: `import crypto; import c "openssl/ssl.h" link "ssl";`; `crypto.cove`: `import c "openssl/crypto.h" link "crypto";` | `-lssl -lcrypto` |
| `main`: `import ab; import c "ab.h" link "a";`; `ab.cove`: `import c "ab.h" link "a", "b";` | `-la -lb` (main's `a` first; ab's `a` is a duplicate) |
| the same, plus `[build] libs = ["c"]` | `-la -lb -lc -lm` |

Incremental builds need no change: the link names are part of `CcCommand::ldflags`, which the `obj/command` stamp records, so a change of names compiles every object again and relinks ([src/backend/cc.cpp:268](src/backend/cc.cpp#L268)).[^incremental]

### Generated module headers are named `<prefix>.cove.h`

A module named `zlib` would generate `zlib.h` in the C directory. That file shadows the real `<zlib.h>`, because the C directory is the first `-I` directory. `check_header_names` ([src/backend/emit_c.cpp:512](src/backend/emit_c.cpp#L512)) rejects that today, which would make the binding module `zlib.cove` with `import c "zlib.h"` an error. Module headers are therefore renamed to `<prefix>.cove.h` (`zlib.cove.h`, `net__greet.cove.h`). No C header ends in `.cove.h`, and `cove_types.h` cannot match either, so `check_header_names` and its call are deleted.[^header-rename] The `.c` files and objects keep their names.

### `cove deps` prints link names

`print_module_graph` prints a C import as `import c "ab.h" link "a", "b"`, the way it was written. Output for imports without `link` is unchanged.

### Header visibility is a spec change only

Spec 2.2 and 2.4 say a module's `import c` headers are visible in that module and in the modules that import it directly, and no further. Nothing in `src/` changes: every header already goes into the shared `cove_types.h`, so the generated C sees every header everywhere. `CLAUDE.md` records that as a known gap until headers are read through libclang.

---

## Public API

```cpp
// src/modules/imports.h, in struct Import, after `header`
/** For `import c "h" link "a", "b";`, the libraries to link, {"a", "b"} (spec 2.4). Empty otherwise. */
std::vector<std::string> libs;
```

```cpp
// src/program.h, struct Program: replaces `std::string root;`
/**
 * The source root, then each other search directory that supplied a module, in the order first used (spec 2.6).
 * The C compiler searches each for headers.
 */
std::vector<std::string> module_dirs;

// after c_headers()
/** The libraries named by `import c … link` (spec 2.4), each once, importers' libraries before their imports'. */
std::vector<std::string> link_libs() const;
```

```cpp
// src/modules/module_graph.h
/**
 * The directories searched for modules after the source root: each COVE_PATH entry, then the system directory
 * (spec 2.6). Each is absolute, so the list stays valid after a project command changes directory.
 */
std::vector<std::string> library_dirs();

/** (existing doc, plus:) @param library_dirs - searched in order after `root`, from library_dirs(). */
bool load_program(const std::string &entry_path, const std::string &root, const std::vector<std::string> &library_dirs,
                  Program &program);
```

```cpp
// src/main.cpp
struct Options {
    // … existing fields …
    /** From cove::library_dirs(), read before a project command changes directory. */
    std::vector<std::string> library_dirs;
};

/** (doc: replace @param root with)
 * @param program - the loaded program: each of its module_dirs is searched for C headers, and its link_libs() are
 * linked before the project's libs.
 */
cove::CcCommand make_cc_command(const Options &opts, const cove::Project &project, const cove::Profile &profile,
                                const std::string &c_dir, const cove::Program &program);
```

---

## Internal Structure

`ModuleLoader` replaces `fs::path _root` with `std::vector<fs::path> _dirs` (the root first, then `library_dirs`). `module_path_of` uses `_dirs.front()` where it used `_root`. The search in `find_or_add` replaces lines 179–193:

```cpp
// After the existing segment validation:
std::string relative = join_path(import.path, "/") + std::string(SOURCE_EXTENSION);

// A std module comes only from the system directory, the last one searched (spec 2.6).
size_t first = import.path.front() == STD_SEGMENT ? _dirs.size() - 1 : 0;
std::string looked;

for (size_t i = first; i < _dirs.size(); i++) {
    fs::path file = (_dirs[i] / relative).lexically_normal();

    if (fs::is_regular_file(file)) {
        // record _dirs[i].string() in _program.module_dirs unless already there
        return add_module(import.path, file);
    }

    looked += (looked.empty() ? "'" : ", '") + file.string() + "'";
}

error(import.loc, "cannot find module '" + name + "' (looked for " + looked + ")");

return nullptr;
```

`library_dirs()`, in `module_graph.cpp` after `Program::c_headers()`:

```cpp
// splits COVE_PATH on ':' with std::getline over an std::istringstream, skipping empty entries,
// and pushes fs::absolute(entry).lexically_normal().string() for each; then:
fs::path system = home != nullptr && *home != '\0' ? fs::absolute(home)
                                                   : fs::read_symlink(SELF_EXE, ec).parent_path() / "../lib/cove";
dirs.push_back(system.lexically_normal().string());
```

`Program::link_libs()` iterates `std::views::reverse(build_order)`, then each module of a component, then `module->imports.imports`, then `import.libs`, pushing each name not yet in the result. The order inside a component (sorted by name) is kept.

New constants at the top of `module_graph.cpp`, each with a comment on its origin:

```cpp
/** The reserved top-level module segment: `std::…` modules come only from the system directory (spec 2.6). */
constexpr std::string_view STD_SEGMENT = "std";

/** Linux's link to the running executable; the default system directory is found relative to it. */
constexpr const char *SELF_EXE = "/proc/self/exe";
```

---

## Ordered Implementation Steps

1. **Parse the `link` clause** — `src/modules/imports.h`, `src/modules/imports.cpp`.
   - Add `Import::libs` after `header` ([src/modules/imports.h:40](src/modules/imports.h#L40)) as in Public API.
   - Update the grammar comment ([src/modules/imports.cpp:13](src/modules/imports.cpp#L13)) to `import c "header.h" [link "name" (, "name")*] ;`.
   - Add `std::string expect_plain_string(const char *what)` beside `expect_identifier` (line 110). It calls `fatal(_tok.loc, std::string("expected ") + what)` unless `_tok.text.size() >= 3 && _tok.text.front() == '"'`, then returns the text without its quotes and advances.
   - Rewrite `parse_c_header` (lines 58–68): set the kind, advance, `import.header = expect_plain_string("a plain \"header.h\" string after 'import c'")`. If `_tok` is the identifier `link`, then `do { advance(); import.libs.push_back(expect_plain_string("a library name string, like \"z\", after 'link'")); } while (_tok.is(","));`.
   - Check: `make` passes, including clang-tidy.

2. **Program fields** — `src/program.h`.
   - Replace `std::string root;` (line 37) with `module_dirs`, and declare `link_libs()` after `c_headers()` (line 54), as in Public API.
   - Check: none yet; the build is broken until steps 3 and 4 update the users of `Program::root`.

3. **Search path, `std`, link list and `deps` output** — `src/modules/module_graph.h`, `src/modules/module_graph.cpp`.
   - Header: declare `library_dirs()` and add the `library_dirs` parameter to `load_program` (line 21), as in Public API.
   - Add `STD_SEGMENT` and `SELF_EXE` beside `SOURCE_EXTENSION` (line 17). Add `<cstdlib>`, `<ranges>` and `<sstream>` includes.
   - `ModuleLoader`: the constructor (line 34) takes `std::vector<fs::path> dirs`; replace `_root` (line 197) with `_dirs`, documented "The source root, then the library directories, in search order."
   - `module_path_of` (line 55): use `_dirs.front()` for `_root`. After the segment loop, if `segments.front() == STD_SEGMENT`, report `"'" + file.string() + "' cannot be a module: the name 'std' is reserved for system modules"` with `error_general` and return false.
   - `find_or_add` (line 163): replace lines 179–193 with the search in Internal Structure. On a match, append `_dirs[i].string()` to `_program.module_dirs` if `std::ranges::find` does not find it there.
   - Add `Program::link_libs()` after `Program::c_headers()` (line 281), with the doc comment from Public API. Add `library_dirs()` after it.
   - `load_program` (line 297): take `library_dirs`; set `program.module_dirs = {root_path.string()}` in place of `program.root` (line 305); build the loader's list as `root_path` followed by each library directory.
   - `print_module_graph` (line 324): after the import text, for a C import print ` link "a", "b"`: `" link \""` before the first name, `", \""` before each later one, and `"\""` after each.
   - Check: `make`; `build/debug_checked/cove deps tests/run/cycle/main.cove` still matches `tests/deps/cycle.expected`.

4. **Driver** — `src/main.cpp`.
   - Add `Options::library_dirs` (after `program_args`, line 67).
   - In `main()`, set `opts.library_dirs = cove::library_dirs();` just before the final `return project_mode ? …` (line 423), after the `init` early return.
   - `run_program` (lines 321–322): pass `opts.library_dirs` to both `load_program` calls.
   - `make_cc_command` (line 179): take `const cove::Program &program` instead of `root`; start `cflags` as `{C_STANDARD_FLAG, "-I", c_dir}` and append `"-I", dir` for each of `program.module_dirs`. Replace the `project.libs` loop (lines 197–199) with one loop over `program.link_libs()` followed by `project.libs`, each pushed as `"-l" + lib`. `-lm` stays last. Update the doc comment.
   - Call sites: `build` (line 241) and `build_project` (lines 289–290) pass `program` instead of `program.root`.
   - `USAGE` (line 23): add after the options block:
     ```
     environment:
       COVE_PATH   directories searched for modules after the source root, separated by ':'
       COVE_HOME   the system directory, which holds the std modules (default: <cove's directory>/../lib/cove)
     ```
   - Check: `make`; `make test` passes.

5. **Rename module headers and delete the clash check** — `src/backend/emit_c.cpp`.
   - Add `constexpr const char *MODULE_HEADER_SUFFIX = ".cove.h";` after `TYPES_HEADER` (line 18), documented: "Suffix of each module's generated header. No C header ends in it, so a module may share its name with a C header it imports (spec 7.4)."
   - Use it in place of `".h"` at lines 488, 492 and 558.
   - Delete `check_header_names` (lines 511–529, with its doc comment) and its call at the start of `emit_program` (lines 533–535).
   - Check: `grep -n 'mangle_prefix + "\.h' src/backend/emit_c.cpp` and `grep -rn check_header_names src` print nothing; `make test` passes.

6. **Tests** — see Expected Behaviour for what each asserts.
   - `tests/run.sh`: after `set -u`, add `unset COVE_PATH COVE_HOME` with the comment `# The developer's own module search path must not change the results.`
   - Fixture files under `tests/project/fixture/` (shared by both new scripts, unused by the others):
     - `path/extra.cove`: `import c "stdio.h";` and `void hello()` printing `hello from extra`.
     - `path/net/greet.cove`: `void hello() {}` (shadowed by `source/net/greet.cove`).
     - `path/std/text.cove`: `void hello() {}` (never found: `std` comes only from the system directory).
     - `path/ab.cove`: the single line `import c "ab.h" link "a", "b";`.
     - `path/ab.h`: `int a(void);`.
     - `home/std/text.cove`: `import c "stdio.h";` and `void hello()` printing `hello from std`.
     - `clib/a.c`: `int b(void);` and `int a(void)` returning `b() + 1`. `clib/b.c`: `int b(void)` returning `2`.
   - `tests/project/test_module_search_path.sh` and `tests/project/test_link.sh`, as sketched in Expected Behaviour. Use `here=$(pwd -P)` for absolute paths in expected messages.
   - `tests/errors/import_link_name/main.cove`: `import c "stdio.h" link stdio;` followed by an empty `int main()`; `expect`: `expected a library name string`.
   - Check: `make test`.

7. **Documentation** — see Documentation Impact for the text of each change.
   - Check: `grep -n 'relative to the source root' docs/spec.md` prints nothing; the tour's examples still compile (`make test` covers those under `tests/run/`).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/project/fixture/path/extra.cove` |
| Create | `tests/project/fixture/path/net/greet.cove` |
| Create | `tests/project/fixture/path/std/text.cove` |
| Create | `tests/project/fixture/path/ab.cove` |
| Create | `tests/project/fixture/path/ab.h` |
| Create | `tests/project/fixture/home/std/text.cove` |
| Create | `tests/project/fixture/clib/a.c` |
| Create | `tests/project/fixture/clib/b.c` |
| Create | `tests/project/test_module_search_path.sh` |
| Create | `tests/project/test_link.sh` |
| Create | `tests/errors/import_link_name/main.cove` |
| Create | `tests/errors/import_link_name/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases are automated in `make test`. The two project scripts run in a fresh copy of the fixture, as the existing ones do.

**`test_module_search_path.sh`** exports `COVE_PATH=/nonexistent::path` and `COVE_HOME=home`, makes `source/std/text.cove` a copy of `path/std/text.cove`, and writes a `source/main.cove` that imports `net::greet`, `extra` and `std::text` and calls `hello()` from each.

1. `cove run` prints `hello from greet`, `hello from extra`, `hello from std`. This shows the source root shadowing `path/net/greet.cove`, `extra` coming from `COVE_PATH`, and `std::text` coming from `home/` although `source/std/` and `path/std/` both hold one.
2. Relative entries come from the start directory: `(cd source && export COVE_PATH=../path COVE_HOME=../home && prints … "$COVE" run)` prints the same three lines.
3. `cove deps` output contains `$here/path/extra.cove` and `$here/home/std/text.cove`.
4. With `COVE_HOME=nohome`, `cove build` fails with `cannot find module 'std::text' (looked for '$here/nohome/std/text.cove')`.
5. After replacing `import extra;` with `import absent;`, `cove build` fails with `cannot find module 'absent' (looked for 'source/absent.cove', '/nonexistent/absent.cove', '$here/path/absent.cove', '$here/home/absent.cove')`. The empty `COVE_PATH` entry is skipped. Restore the import afterwards.
6. `cove deps source/std/text.cove --root source` fails with `'std' is reserved for system modules`.
7. Default system directory: copy `$COVE` to `inst/bin/cove` and `home/std` to `inst/lib/cove/std`. With `COVE_HOME` unset, `"$here/inst/bin/cove" run` prints the three lines of case 1. A symlink would not do: `/proc/self/exe` resolves it to the real binary.

**`test_link.sh`** builds `clib/liba.a` and `clib/libb.a` with `cc -c` and `ar rcs`. `liba` calls into `libb`, so a static link needs `-la` before `-lb`. It exports `COVE_PATH=path`, appends `[build]` with `ldflags = ["-Lclib"]` and `libs = ["c"]` to `cove.project`, and writes a `source/main.cove` with `import ab;`, `import c "ab.h" link "a";` and `import c "stdio.h";` that prints `a is %d` with `a()`.

8. `cove run` prints `a is 3`. This links two static libraries in importer-first order and finds `ab.h` through the `-I` for `path/`.
9. The link line in `build/debug/obj/command` ends with ` -Lclib -la -lb -lc -lm` (`grep -qE -- ' -Lclib -la -lb -lc -lm$'`): main's `a` first, ab's `b` next, ab's `a` dropped as a duplicate, then `[build] libs`, then `-lm`.
10. Single file: `cove run source/main.cove --cflag -Lclib` prints `a is 3`.
11. `cove deps` output contains the line `    import c "ab.h" link "a", "b"`.

**`tests/errors/import_link_name`**

12. `import c "stdio.h" link stdio;` fails with `expected a library name string, like "z", after 'link'`.

**Unchanged behaviour**, covered by the existing suite:

13. A program that uses only its source root gets the same compile and link commands as before. `tests/project/test_incremental.sh` and `tests/deps/cycle.expected` pass unchanged.
14. `tests/errors/unknown_module` still fails with `cannot find module 'nothere'`. The message now also lists the default system directory.

---

## Verification

- `make` builds with the clang-tidy gate and no warnings.
- `make test` passes: the 14 cases above, plus every existing test.
- `grep -rn check_header_names src` and `grep -n 'mangle_prefix + "\.h' src/backend/emit_c.cpp` print nothing.
- `grep -rn 'program\.root' src` prints nothing.
- Line count: `git diff --stat main -- src` shows at most about 125 insertions, and `cloc --diff` (or a count of non-blank, non-comment added lines) at most 80 code lines.
- Manual check of the motivating case, if zlib's development files are installed: a directory `~/covelib` with `zlib.cove` holding `import c "zlib.h" link "z";`, and a program that does `import zlib;` and prints `zlibVersion()`. `COVE_PATH=~/covelib cove run prog.cove` prints the version.

---

## Documentation Impact

**`docs/spec.md`**
- Section 2, first paragraph (line 24): "named by its path relative to the source root" becomes "named by its path relative to the directory it is found in (2.6)". Add `import c "zlib.h" link "z";        // C header and library, see 2.4` to the example block.
- 2.2 (line 46): after "Imports are not transitive", add "The exception is C headers: a module's `import c` headers are also visible in the modules that import it directly, but no further (2.4)."
- 2.4 (line 55): the first bullet says the header's declarations are visible in the module and in the modules that import it directly. Add a bullet: `import c "header.h" link "a", "b";` also links the libraries `a` and `b` into every program that contains the module. Each library is linked once. Libraries named by importing modules come before those named by the modules they import, so a module that wraps a static library imports the modules wrapping the libraries it uses. Give the binding-module example (`zlib.cove` holding `import c "zlib.h" link "z";`, and a user that does `import zlib;` and calls `deflate`).
- New 2.6 **Finding modules**, after 2.5: the three places in order (source root; each `COVE_PATH` directory, colon-separated, empty entries skipped, relative entries taken from the directory `cove` starts in; the system directory, `COVE_HOME` or `<cove's directory>/../lib/cove`); first match wins; the same search for every import wherever the importing module was found; `std` reserved, with `import std::…` searching only the system directory and an entry file named `std::…` an error. Include the four-row table from Architecture Decisions.
- 7.4 (line 420): name the generated header, "plus a generated header `<prefix>.cove.h`".

**`docs/build.md`**
- Layout (line 33): "Module names are paths relative to `source/`" gains "or to the `COVE_PATH` or system directory a module is found in (see Finding modules)".
- New section **Finding modules** after Layout: the search order, `COVE_PATH`, `COVE_HOME`, `std`, and a binding-module example directory, pointing to spec 2.6 and 2.4.
- cove.project example (line 45) and table (line 58): `libs` are "linked after the libraries that `import c … link` names".
- The compile commands (lines 98–104): `-I` follows `-I <c dir>` for the source root and then each other directory that supplied a module. `<ldflags>` are `[build] ldflags`, the profile's `ldflags`, `-l<name>` for each `link` library (importers first, each once), then `-l<name>` for each of `libs`. The single-file command links the `link` libraries too.

**`docs/tour.md`**
- Line 317 (Calling C from Cove): add "`import c "zlib.h" link "z";` also links the library, so a module holding that line is all its users need to import."
- Line 318 (Calling Cove from C): "C code includes the header (`geo.cove.h`)".

**`CLAUDE.md`**
- Architecture 1: the import pre-pass looks each import up in the source root, each `COVE_PATH` directory, then the system directory (`COVE_HOME`, else `<cove's dir>/../lib/cove`), first match wins, `std::` only in the system directory (spec 2.6); `Program::module_dirs` records the directories that supplied a module, for `-I`.
- Architecture 5: the generated header is `<prefix>.cove.h`; the link line adds `Program::link_libs()` before `[build] libs`.
- Architecture 6: `import c "h" link "a";` also names libraries to link (spec 2.4).
- Architecture 7: `main()` computes `library_dirs()` before a project command changes directory.
- Known gaps, appended: C header visibility (spec 2.2, 2.4) is not enforced, because every header goes into `cove_types.h`; the default system directory is found through `/proc/self/exe`, so other systems need `COVE_HOME`; link order follows the module graph, so a static library that needs another one must be named after it by the same import or by a module it imports.
- Decisions already made: one bullet on the search order, `std` reserved for the system directory, and `link` libraries linked once, importers first.

**`NOTES.md`**
- "What is left" (line 16): add an item for linking C libraries through pkg-config (`link pkg "sdl2"`, asking pkg-config by default, with project overrides such as `[pkg.sdl2] cflags = [...] libs = [...]` in `cove.project`) and a `[build] path` key for project-local module directories.

---

## Potential Challenges

- **`simplify-compiler` not merged yet.** Implement this plan on top of it; on plain `main`, `Module::deps` and `Program::root` sit at other lines and `run_program` does not exist.
- **Physical versus logical paths in tests.** `fs::absolute` uses the physical working directory, so the scripts compare against `$(pwd -P)`, not `$PWD`.
- **`library_dirs()` called too late.** It must run in `main()` before `run_project` changes directory, or relative `COVE_PATH` entries resolve against the project directory. Case 2 catches that.
- **A library module importing a name the project also defines.** Every import searches the source root first, so a project's `source/util.cove` shadows a library's own `util.cove`. This is the class-path rule the user chose; the spec states it.
- **First-seen deduplication versus static libraries.** If an importer names a library that a dependency names later in its list, the library lands before the dependency's earlier one. That is harmless for shared libraries. For static ones, `[build] ldflags` can add the missing order.

---

## Critical Files

- [src/modules/module_graph.cpp](src/modules/module_graph.cpp): `ModuleLoader`, `Program::c_headers()` (the precedent for `link_libs`), `print_module_graph`.
- [src/modules/imports.cpp](src/modules/imports.cpp): `ImportScanner`, the `as` handling at line 82 (the precedent for `link`).
- [src/main.cpp](src/main.cpp): `make_cc_command`, `run_program`, `run_project` (the `start_dir` precedent), `main`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): header names at lines 488, 492, 558 and `check_header_names`.
- [src/backend/cc.cpp](src/backend/cc.cpp): `command_stamp` and `compile_incrementally`, which already make a change of link names relink.
- [tests/project/lib.sh](tests/project/lib.sh), [tests/project/test_settings.sh](tests/project/test_settings.sh): the helpers and the shape of a project test.
- [docs/spec.md](docs/spec.md) section 2, [docs/build.md](docs/build.md).
- [plans/simplify-compiler.md](plans/simplify-compiler.md): the tree this plan builds on.

---

## Non-Goals

- **pkg-config** (`link pkg "sdl2"`, with defaults from pkg-config and `[pkg.<name>]` overrides in `cove.project`). This is future work, recorded in `NOTES.md`.
- **Reading C headers through libclang.** It comes after this feature; until then header visibility is not enforced.
- **A `[build] path` key** for project-local module directories. Its place in the search order would be a new decision. Recorded in `NOTES.md`.
- **`from x import y as z`.** This is a planned syntax that is not part of this plan.
- **A real `std` library, a `lib/` directory in the repo, or an install target.** The tests use fixture directories.
- **Linking a library without a header** (`link` on its own). `[build] libs` and `ldflags` cover it.
- **Library order beyond the module graph**, such as repeating a static library or resolving circular static dependencies.
- **A default system directory on systems without `/proc/self/exe`.** `COVE_HOME` covers them.

---

## Notes

[^one-list]: One ordered list with a "start at the last entry" rule for `std` keeps the search to a single loop. A separate code path for `std`, or a `Module` field naming the directory it came from, would add code that nothing else reads. The error message lists every path tried, so it explains the `std` rule and the shadowing order without a special message. It keeps the existing format, `(looked for '…')`, so `tests/errors/unknown_module` still matches.

[^before-chdir]: `run_project` changes to the project directory before loading the program ([src/main.cpp:366](src/main.cpp#L366)). Reading `COVE_PATH` inside `load_program` would resolve `COVE_PATH=lib` against the project directory in a project but against the start directory for a single file. Making the entries absolute once, in `main()`, gives one meaning in both modes, at the cost of absolute paths for library modules in diagnostics and in `cove deps`.

[^system-dir]: The user proposed this layout, which follows Go's `GOROOT`. `COVE_HOME` names the system directory itself rather than an install prefix, so a test or a developer can point it at any directory without building a `lib/cove` tree. `argv[0]` was not used because it holds only the name when `cove` is found through `PATH`. `/proc/self/exe` costs one call; macOS would need `_NSGetExecutablePath`, which is left out because nothing in the repo builds there today. If the link cannot be read, the system directory becomes the relative `../lib/cove`, which finds nothing and shows up in "looked for" messages.

[^no-repo-std]: The user proposed a repo `lib/` with a small `std` module, plus Makefile and `tests/run.sh` changes to set `COVE_HOME`. That was replaced with fixture directories, because a `std` module in the repo would need its own design (what `std` contains), and nothing in `tests/run/` needs `std`. The default-location case is still tested by copying the binary into an `inst/bin` and `inst/lib/cove` layout.

[^std-entry]: Without the check, `cove deps source/std/text.cove --root source` would load a module named `std::text` from the source root, and an `import std::text;` elsewhere in that program would find it through the loader's name table, which contradicts "only from the system directory". Rejecting the entry costs three lines. Warning about every unreachable `std/` file in the source root or on `COVE_PATH` would need a directory scan, so those files are simply never looked at.

[^supplied-only]: Passing every search directory as `-I` would be one line shorter but would put unused directories, including ones that do not exist, ahead of system headers on every compile. It would also change the compile command, and so force a full rebuild, whenever `COVE_PATH` changes, even when no module came from it. Recording only the directories that supplied a module keeps today's command for programs that use only the source root.

[^link-order]: GNU ld resolves a static library only against symbols needed by what precedes it, so a library must come after everything that uses it. Objects always come first on the link line. Among libraries, importers first means a binding module that wraps a library comes before the binding modules it imports for that library's own dependencies (`ssl` before `crypto`). `[build] libs` are the project's general-purpose libraries (such as `pthread`), which module-named libraries may use, so they follow. `-lm` is the C library's math part and stays last as before. First-seen deduplication matches `c_headers()`. Keeping the last occurrence instead fixes one ordering case and breaks the mirror one, so neither rule is complete without repeating libraries, which the user's "deduplicated" ruled out.

[^incremental]: `command_stamp` ([src/backend/cc.cpp:214](src/backend/cc.cpp#L214)) writes the compile and the link command into `obj/command`. When it differs, `stale_compiles` recompiles every object, and the fresh objects are newer than the executable, so `needs_link` relinks. `tests/project/test_incremental.sh` already exercises this path with `libs = ["m"]`, which changes `ldflags` the same way a new `link` name does, so no new incremental test is added.

[^header-rename]: The clash check only caught headers named in `import c`. A module named after a header that another C header includes, or that a module `#include`s, was shadowed silently. The `.cove.h` suffix removes the whole class of clash, and the check with it, for a net reduction in code. A module header is included only by the generated `.c` files and by user C code calling into Cove, so the rename touches three lines in `emit_c.cpp` plus one constant and two doc mentions. Without the rename, the user's own example (`zlib.cove` importing `"zlib.h"`) would fail with "module 'zlib' would generate 'zlib.h', which clashes with an imported C header", which was confirmed with the current compiler. A subdirectory for module headers (`#include "cove/zlib.h"`) was considered too; it needs a directory created and still leaves `cove/x.h` as a possible clash.

---

## Implementation Notes

- **Size.** The branch adds 167 lines to `src/` (61 removed), about 98 code lines without lone closing braces and 115 with them, against a budget of 80 code lines and about 125 with comments. The net growth, about 60 lines, matches the plan's estimate; the overrun is in the added line count before the `check_header_names` deletion. The plan's code sketches were followed closely, so the budget estimate was the thing that was low.
- **Long lines.** `emit_program` writes the module header through a local `fs::path header` to stay within 120 columns.
