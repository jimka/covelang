# pkg-config Packages for C Bindings — Implementation Plan

## Overview

A binding module can name a pkg-config package next to its header: `import c "png.h" pkg "libpng";`. Every program that contains the module then compiles with the package's compile flags and links with its link flags, which come from `pkg-config --cflags` and `pkg-config --libs`. A project can give a package's flags itself in a `[pkg.<name>]` table in `cove.project`, and then pkg-config is not asked. This follows the user's decision of 2026-11-12: pkg-config is the default, and a project can override it in `cove.project` without writing a `.pc` file. A pkg-config package is a library described by a `.pc` file that the `pkg-config` tool reads.

The work is in the import scanner ([src/modules/imports.cpp:58](src/modules/imports.cpp#L58)), the program's list of link libraries ([src/modules/module_graph.cpp:326](src/modules/module_graph.cpp#L326)), the project reader ([src/project/project.cpp:128](src/project/project.cpp#L128)), a new `pkg_config` beside `run_process` in [src/backend/cc.cpp:222](src/backend/cc.cpp#L222), and the driver's `make_cc_command` ([src/main.cpp:194](src/main.cpp#L194)). The package flags go into the existing `CcCommand`, so libclang ([src/sema/c_headers.cpp:50](src/sema/c_headers.cpp#L50)), every compile and the link see them with no change there.

**Budget: `src/` grows by at most 100 lines of code and 150 lines in total** (insertions minus deletions; the total counts comments and blank lines). About 30 total lines are in `project.cpp`, 40 in `main.cpp`, 40 in `cc.{h,cpp}`, and the rest are small edits. Tests and docs are extra: one new project script, one error test, and edits to two existing scripts.

---

## Architecture Decisions

### Decisions made by the user

1. (2026-11-12) "When maybe adding it, we should have sane defaults, but allow project local values, possibly declared inside cove.project instead of separate .pc files." So a named package's flags come from pkg-config by default, and a project can give them in `cove.project` instead.
2. (2026-11-14) A `[pkg.<name>]` table's keys are `cflags` and `ldflags`, matching `[build] cflags` and `[build] ldflags`, not `libs`.
3. (2026-11-14) Accepted as proposed: `pkg "p"` is its own clause after `link`; an unused `[pkg.<name>]` table is ignored and an empty one means no flags; `$PKG_CONFIG` is honoured; nothing is cached across runs; the Non-Goals below stand.

### `pkg` is a second clause of `import c`, after `link`

The grammar becomes `import c "header.h" [link "name" (, "name")*] [pkg "name" (, "name")*] ;`. `pkg`, like `link`, is a contextual keyword: an identifier compared by text after the header string.[^pkg-syntax] An import may have both clauses, `link` first; `pkg` before `link` is the existing error `expected ';' after import`.[^fixed-order]

| Source | Result |
|---|---|
| `import c "png.h" pkg "libpng";` | packages `{libpng}` |
| `import c "gtk/gtk.h" pkg "gtk+-3.0", "libpng";` | packages `{gtk+-3.0, libpng}` |
| `import c "foo.h" link "foo" pkg "glib-2.0";` | libraries `{foo}`, packages `{glib-2.0}` |
| `import c "foo.h" pkg "glib-2.0" link "foo";` | error: `expected ';' after import` |
| `import c "stdio.h" pkg stdio;` | error: `expected a package name string, like "libpng", after 'pkg'` |

The precedent is the `link` clause ([src/modules/imports.cpp:63](src/modules/imports.cpp#L63), planned in [module-search-path.md](plans/implemented/module-search-path.md)). Both clauses are read by one helper, `ImportScanner::parse_name_strings`.

### A package takes the place a `link` library would have

`Program::link_libs()` becomes `Program::link_items()`, which returns libraries and packages in one list of `LinkItem`s, in the order `link_libs` uses today: importing modules before the modules they import, and within one import its `link` libraries before its packages. Each item appears once. A library and a package with the same name are different items.[^interleave]

The driver turns the list into link flags in that order: a library becomes `-l<name>`, a package becomes its link flags. Each package's compile flags are added to the compile flags in the same order.

### Package flags go between the `-I` directories and the user's flags

| Flags | Order |
|---|---|
| compile | `-std=c2x -I <c dir>`, `-I` for each module directory, **each package's compile flags**, `[build] cflags`, the profile's `cflags`, each `--cflag` |
| link | `[build] ldflags`, the profile's `ldflags`, **each link item's flags** (`-l<lib>` or the package's link flags), `-l<name>` for each `[build] libs`, `-lm` |

The user's flags come last, so a `-D` or `-O` of theirs wins over a package's. The compile flags are the ones libclang reads headers with ([src/main.cpp:315](src/main.cpp#L315) passes `cmd.cflags` to `generate_c`), so a header in a package's include directory is found by `cove` itself as well as by the C compiler.

### A `[pkg.<name>]` table replaces pkg-config for that package

`cove.project` accepts any number of `[pkg.<name>]` sections, each with the list keys `cflags` and `ldflags` (user decision 2). Both hold flags as pkg-config prints them: `ldflags = ["-L/opt/png/lib", "-lpng16"]`. A table's `ldflags` take the package's place among the link items, not the place of `[build] ldflags`.[^raw-flags] The name is the text after `pkg.`, with surrounding double quotes removed, so a name with `.` or `+` can be written as TOML wants it.[^quoted-name]

| Section header | Package |
|---|---|
| `[pkg.libpng]` | `libpng` |
| `[pkg."gtk+-3.0"]` | `gtk+-3.0` |
| `[pkg.]`, `[pkg.""]` | error: unknown section |

When the program names a package, the driver looks up its table:

| `cove.project` | pkg-config | Flags |
|---|---|---|
| `[pkg.fake]` with `cflags = ["-Iinc"]`, `ldflags = ["-Lclib", "-la"]` | not run | `-Iinc`; `-Lclib -la` |
| `[pkg.fake]` with no keys | not run | none |
| no `[pkg.fake]` | finds `fake.pc` | what `pkg-config --cflags fake` and `--libs fake` print |
| no `[pkg.fake]` | no `fake.pc`, or not installed | error naming `fake` and `[pkg.fake]` |
| (single file: no `cove.project`) | as the two rows above | |

A missing key in a table is `[]`. A table for a package that no module names is accepted and unused.[^unused-table] The section header creates the table, so an empty table counts as present.

### pkg-config is run through `run_process`, its output read from a temporary file

`cove::pkg_config(option, package, flags)` in `src/backend/cc.cpp` runs `$PKG_CONFIG` (default `pkg-config`, split into words like `--cc`) with `option` and `package`, sending its output to a fresh temporary file from `mkstemp`. It reads and deletes the file with `take_log` ([src/backend/cc.cpp:131](src/backend/cc.cpp#L131)), splits the text on whitespace with `split_command`, and appends the words to `flags`.[^temp-file] On a nonzero status it copies the output to stderr, so pkg-config's own message is shown, and returns false. The driver then reports the error. `$PKG_CONFIG` is the variable meson and autoconf honour for picking the tool.[^pkg-config-env]

The run captures stdout and stderr together, as compile logs do. pkg-config writes nothing to stderr when it succeeds, so this is left as a documented gap.

### Each package is asked once per `cove` run

`link_items()` lists each package once, and `make_cc_command` runs once per command, so a run asks pkg-config twice per package (`--cflags`, then `--libs`). Nothing is cached across runs.[^no-cache] `deps` and `clean` never ask, because they return before `make_cc_command`. A changed `.pc` file changes the compile or link command, so the incremental build's command stamp ([src/backend/cc.cpp:214](src/backend/cc.cpp#L214)) compiles every object again.

### The failure message names the package and the table

When pkg-config fails for package `fake`, `cove` prints pkg-config's output, then:

```
cove: error: cannot get the flags of package 'fake' from pkg-config; install its development files, or give its flags in a [pkg.fake] table in cove.project
```

The same message covers a missing package and a missing `pkg-config` (then the output says the program was not found). The build stops before any module is parsed.

### `cove deps` prints the `pkg` clause

`print_module_graph` prints ` pkg "a", "b"` after ` link "…"`, as written in the source, so `deps` still shows each import whole.

---

## Public API

`src/modules/imports.h`, in `struct Import` after `libs`:

```cpp
/** For `import c "h" … pkg "p", "q";`, the pkg-config packages whose flags the program needs, {"p", "q"} (spec 2.4). */
std::vector<std::string> packages;
```

`src/program.h`, before `struct Program`:

```cpp
/** A library or a pkg-config package that an `import c` names (spec 2.4). */
struct LinkItem {
    std::string name;

    /** True for a package of a `pkg` clause, false for a library of a `link` clause. */
    bool is_package = false;

    bool operator==(const LinkItem &) const = default;
};
```

`src/program.h`, replacing `link_libs()` (lines 71–72):

```cpp
/**
 * The libraries of `import c … link` and the packages of `pkg` (spec 2.4), each once, importers' before their
 * imports', and within one import its libraries before its packages.
 */
std::vector<LinkItem> link_items() const;
```

`src/project/project.h` (add `#include <map>`):

```cpp
/** A `[pkg.<name>]` table: a pkg-config package's flags, used instead of asking pkg-config. */
struct Package {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
};

// in struct Project, after `release`:
/** The `[pkg.<name>]` tables, by package name. */
std::map<std::string, Package> packages;
```

`src/backend/cc.h`, after `split_command`:

```cpp
/**
 * Ask pkg-config for a package's flags: run `$PKG_CONFIG` (default `pkg-config`) with `option` and `package`.
 *
 * @param option - "--cflags" or "--libs".
 * @param flags - receives the flags it prints, split on whitespace.
 * @returns false after copying the tool's output to stderr if it fails or cannot be started.
 */
bool pkg_config(const std::string &option, const std::string &package, std::vector<std::string> &flags);
```

`src/main.cpp` (anonymous namespace), changed and new:

```cpp
bool add_package_flags(const std::string &name, const cove::Project &project, std::vector<std::string> &cflags,
                       std::vector<std::string> &libs);

bool make_cc_command(const Options &opts, const cove::Project &project, const cove::Profile &profile,
                     const std::string &c_dir, const cove::Program &program, cove::CcCommand &cmd);
```

---

## Internal Structure

`ImportScanner::parse_name_strings`, used for both clauses:

```cpp
/** Parse an optional `keyword "name" (, "name")*` clause into `names`; `what` describes a name in the error. */
void parse_name_strings(const char *keyword, const char *what, std::vector<std::string> &names) {
    if (_tok.kind != TokenKind::Identifier || _tok.text != keyword) {
        return;
    }

    do {
        advance();
        names.push_back(expect_plain_string(what));
    } while (_tok.is(","));
}
```

`make_cc_command`'s new middle part, between the `-I` loop and the loop over the user's `cflags`. The order of statements gives the flag order of the table above:

```cpp
std::vector<std::string> libs;   // each link item's flags, in order

for (const cove::LinkItem &item : program.link_items()) {
    if (item.is_package && !add_package_flags(item.name, project, cmd.cflags, libs)) {
        return false;
    }

    if (!item.is_package) {
        libs.push_back("-l" + item.name);
    }
}
```

After the profile's `ldflags`, append `libs`, then `-l<name>` for each of `project.libs`, then `-lm`.

`add_package_flags`: find `name` in `project.packages`. If found, append the table's `cflags` to `cflags` and its `ldflags` to `libs`, and return true. Else return true if `cove::pkg_config("--cflags", name, cflags) && cove::pkg_config("--libs", name, libs)`; otherwise report the message of "The failure message names the package and the table" with `cove::error_general` and return false.

`pkg_config`, after the anonymous namespace in `cc.cpp` so it can call `take_log`:

```cpp
const char *tool = std::getenv("PKG_CONFIG");
std::vector<std::string> argv = split_command(tool != nullptr && *tool != '\0' ? tool : "pkg-config");
argv.insert(argv.end(), {option, package});

// A unique name for the output; if mkstemp fails, the child reports the file it cannot open.
std::string output = (fs::temp_directory_path() / "cove-pkg-config-XXXXXX").string();
int fd = mkstemp(output.data());
// close fd if >= 0, run_process(argv, output), text = take_log(output)
// status != 0: fputs(text, stderr), return false; else append split_command(text) to flags
```

Project reader, `src/project/project.cpp`:

```cpp
/** The prefix of a `[pkg.<name>]` section header. */
constexpr std::string_view PKG_SECTION_PREFIX = "pkg.";

/** The package a `[pkg.<name>]` or `[pkg."<name>"]` section is for, or "" for any other section. */
std::string package_name(const std::string &section);
```

- `read_line` ([line 189](src/project/project.cpp#L189)): a section is also known when `package_name(section)` is not empty, and then `project.packages.try_emplace(package_name(section))` creates the table. The unknown-section message becomes `unknown section [<s>]; the sections are [project], [build], [profile.debug], [profile.release] and [pkg.<name>]`.
- `apply_key` ([line 128](src/project/project.cpp#L128)): when `package_name(section)` is not empty, add `section + ".cflags"` and `section + ".ldflags"` to the `lists` map, pointing at that table's fields, before the lookup. The existing checks then give `unknown key 'libs' in [pkg.fake]` and `'ldflags' must be a list of strings, like ["-Wall"]`.

---

## Ordered Implementation Steps

1. **Parse the `pkg` clause** — `src/modules/imports.h`, `src/modules/imports.cpp`.
   - Add `Import::packages` after `libs` ([src/modules/imports.h:46](src/modules/imports.h#L46)) as in Public API.
   - Grammar comment ([src/modules/imports.cpp:14](src/modules/imports.cpp#L14)): `import c "header.h" [link "name" (, "name")*] [pkg "name" (, "name")*] ;`.
   - Add `parse_name_strings` (Internal Structure) before `expect_identifier`. Replace the `link` block in `parse_c_header` (lines 63–68) with `parse_name_strings("link", "a library name string, like \"z\", after 'link'", import.libs);` followed by `parse_name_strings("pkg", "a package name string, like \"libpng\", after 'pkg'", import.packages);`.
   - Check: `make`; `tests/errors/import_link_name` still passes (`make test`).

2. **Link items and `deps` output** — `src/program.h`, `src/modules/module_graph.cpp`.
   - Add `LinkItem` before `struct Program` and replace `link_libs()` with `link_items()` (lines 71–72), as in Public API.
   - Rewrite `Program::link_libs()` ([src/modules/module_graph.cpp:326](src/modules/module_graph.cpp#L326)) as `link_items()`: same loops; for each import, add `LinkItem{lib, false}` for each of `import.libs`, then `LinkItem{package, true}` for each of `import.packages`, each only if `std::ranges::find(items, item) == items.end()`.
   - `print_module_graph` (lines 406–408): replace the `libs` loop with a local lambda `print_names(keyword, names)` that prints `" " + keyword + " \""` before the first name, `", \""` before each later one and `"\""` after each; call it with `"link", import.libs`, then `"pkg", import.packages`.
   - Check: the build breaks only in `main.cpp` (`link_libs` is used only there); `grep -rn link_libs src` lists only `src/main.cpp`.

3. **Project tables** — `src/project/project.h`, `src/project/project.cpp`.
   - Add `#include <map>`, `struct Package` and `Project::packages` as in Public API.
   - Add `PKG_SECTION_PREFIX` after `EXPECTED_LINE` and `package_name` before `apply_key`, then change `read_line` and `apply_key` as in Internal Structure.
   - Check: `make`.

4. **Ask pkg-config** — `src/backend/cc.h`, `src/backend/cc.cpp`.
   - Declare `pkg_config` after `split_command` in `cc.h`, as in Public API.
   - Define it after `split_command` in `cc.cpp` (outside the anonymous namespace, which ends at line 220), as in Internal Structure. Add `#include <cstdlib>`.
   - Check: `make` (clang-tidy).

5. **Driver** — `src/main.cpp`.
   - Add `add_package_flags` before `make_cc_command`, with a doc comment: it appends package `name`'s flags from its `[pkg.<name>]` table if `project` has one, else from pkg-config, and returns false after reporting the error.
   - `make_cc_command` ([src/main.cpp:194](src/main.cpp#L194)): return `bool`, fill the new `cove::CcCommand &cmd` parameter, and add the link-item loop of Internal Structure after the `module_dirs` loop (line 206–208). Replace the loop over `{program.link_libs(), project.libs}` (lines 216–220) with: append `libs`, then `"-l" + lib` for each of `project.libs`. Keep `-lm` last. Update the doc comment: package flags, and "@returns false after reporting that a package's flags could not be found".
   - `build` (line 265) and `build_project` (line 313): declare `cove::CcCommand cmd;` and fail when `make_cc_command` returns false, before calling `generate_c` (`build` returns false, `build_project` returns `EXIT_COMPILE_ERROR`).
   - `USAGE` environment block (lines 47–49): add `  PKG_CONFIG  the pkg-config program for 'import c … pkg' (default: pkg-config)`.
   - Check: `make`; `grep -rn link_libs src` prints nothing; `make test` passes.

6. **Tests** — see Expected Behaviour for what each asserts.
   - `tests/run.sh` line 13: `unset COVE_PATH COVE_HOME PKG_CONFIG`.
   - Create `tests/project/test_pkg_config.sh` (cases 1–9).
   - `tests/project/test_project_file.sh`: update the unknown-section message on lines 9–10, and add cases 10–12 with the `bad` helper.
   - Create `tests/errors/import_pkg_name/main.cove` and `expect` (case 13).
   - Check: `make test`.

7. **Documentation** — the text of each change is in Documentation Impact.
   - Check: `grep -rn link_libs CLAUDE.md docs` prints nothing; `grep -n 'pkg "libpng"' docs/spec.md docs/build.md docs/tour.md` finds each file.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/main.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/project/test_pkg_config.sh` |
| Modify | `tests/project/test_project_file.sh` |
| Create | `tests/errors/import_pkg_name/main.cove` |
| Create | `tests/errors/import_pkg_name/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases are automated in `make test`. None needs a real installed package.

**`tests/project/test_pkg_config.sh`** sources `lib.sh`, sets `here=$(pwd -P)`, builds `clib/liba.a` and `clib/libb.a` as `test_link.sh` does (`liba` calls `libb`, so a static link needs `-la` before `-lb`), and exports `COVE_PATH=path`. It writes:

- `inc/fake.h`: `int a(void);` — in a directory that is not on any `-I`, so the header is found only through the package's flags.
- `path/fake.cove`: `import c "fake.h" link "m" pkg "fake";`
- `source/main.cove`: `import fake;`, `import c "stdio.h" link "c";`, and a `main` that prints `a is %d` with `a()`.

Override, no pkg-config needed (`PKG_CONFIG=/nonexistent/pkg-config` for each command):

1. With `[pkg."fake"]`, `cflags = ["-Iinc"]`, `ldflags = ["-Lclib", "-la", "-lb"]` appended to `cove.project`, `cove run` prints `a is 3`. `cove` itself reads `fake.h`, so the table's `-Iinc` reached libclang, and the program links, so its `ldflags` reached the link.
2. The compile line in `build/debug/obj/command` contains ` -Iinc ` (`grep -q -- ' -Iinc '`), and the link line ends with ` -lc -lm -Lclib -la -lb -lm` (`grep -qE -- ' -lc -lm -Lclib -la -lb -lm$'`): main's library `c` first, then fake's library `m`, then fake's package, then the final `-lm`.
3. After rewriting `cove.project` to only `[project]` and `name = "app"`, `cove build` fails with `cannot get the flags of package 'fake' from pkg-config; install its development files, or give its flags in a [pkg.fake] table in cove.project`.

With pkg-config: the script runs `command -v pkg-config >/dev/null || exit 0` here, so a machine without it skips cases 4–9. It writes `pc/fake.pc` (unquoted heredoc, so `$here` expands) with `Name: fake`, `Description: a package for the tests`, `Version: 1.0`, `Cflags: -I$here/inc`, `Libs: -L$here/clib -la -lb`, and exports `PKG_CONFIG_PATH=$here/pc`.

4. `cove run` prints `a is 3`.
5. The compile line contains ` -I$here/inc `, and the link line ends with ` -lc -lm -L$here/clib -la -lb -lm`.
6. Single file: `cove run source/main.cove` prints `a is 3`.
7. `cove deps` output contains the line `    import c "fake.h" link "m" pkg "fake"`.
8. A table wins over pkg-config: with `[pkg.fake]` and `cflags = ["-Iinc"]`, `ldflags = ["-Lclib", "-la", "-lb"]` appended again, `cove build` succeeds and the link line ends with ` -lc -lm -Lclib -la -lb -lm` (relative `-Lclib`, not pkg-config's absolute one).
9. Missing package: after `sed -i 's/pkg "fake"/pkg "nosuch"/' path/fake.cove`, `cove build` fails with `cannot get the flags of package 'nosuch'`. The unused `[pkg.fake]` table is not an error.

**`tests/project/test_project_file.sh`**

10. The existing `[profile.fast]` case expects `unknown section [profile.fast]; the sections are [project], [build], [profile.debug], [profile.release] and [pkg.<name>]`.
11. `bad pkg.fake 'libs = []' "unknown key 'libs' in [pkg.fake]"`.
12. `bad pkg. 'ldflags = []' 'unknown section [pkg.]; the sections are …'` (the full message of case 10 with `pkg.`).

**`tests/errors/import_pkg_name`**

13. `import c "stdio.h" pkg stdio;` followed by an empty `int main() {}` fails with `expected a package name string, like "libpng", after 'pkg'`.

**Unchanged behaviour**, covered by the existing suite:

14. A program with no `pkg` clause gets the same commands as before: `tests/project/test_link.sh` still finds ` -Lclib -la -lb -lc -lm` at the end of its link line, and its `deps` check passes.
15. `cove deps` and `cove clean` never run pkg-config.

---

## Verification

- `make` builds with the clang-tidy gate and no warnings.
- `make test` passes: cases 1–15 and every existing test.
- `grep -rn link_libs src CLAUDE.md docs` prints nothing.
- Size: `git diff --numstat main -- src` sums to at most 150 added minus deleted lines, and the added lines that are neither blank nor comments are at most 100.
- Manual check of the motivating case, if libpng's development files are installed: a directory `~/covelib` with `png.cove` holding `import c "png.h" pkg "libpng";`, and `prog.cove` doing `import png;`, `import std::libc;` and printing `png_get_libpng_ver(nullptr)`. `COVE_PATH=~/covelib cove run prog.cove` prints the version.

---

## Documentation Impact

**`docs/spec.md`**
- Section 2's example block (line 32): add `import c "png.h" pkg "libpng";    // C header and pkg-config package, see 2.4` after the `link` line.
- 2.4, after the `link` bullet (line 57), a new bullet: `import c "header.h" pkg "p", "q";` names pkg-config packages. Every compile of a program that contains the module gets each package's compile flags (`pkg-config --cflags`), which also apply when `cove` reads the headers, and the link gets its link flags (`pkg-config --libs`) in the place a `link` library named there would take. Each package is asked once. An import may have both clauses, `link` first. A project may give a package's flags in `cove.project` instead, and then pkg-config is not asked (docs/build.md). A binding for a library that ships a `.pc` file is then one line: `png.cove` holding `import c "png.h" pkg "libpng";`.

**`docs/build.md`**
- Finding modules, binding-module paragraph (line 41): add "A library that ships a pkg-config file is named by its package instead: `import c "png.h" pkg "libpng";` (see Packages)."
- The `cove.project` example (lines 45–57): add a commented `[pkg.libpng]` table with `cflags = ["-I/opt/png/include"]` and `ldflags = ["-L/opt/png/lib", "-lpng16"]`.
- The key table (after line 68): a row `[pkg.<name>]` | `cflags`, `ldflags` | lists of flags, as pkg-config prints them | without the table, pkg-config's.
- New section **Packages** after the key table: the lookup table of "A `[pkg.<name>]` table replaces pkg-config for that package"; that a table's `ldflags` take the package's place in the link order (after `[build] ldflags` and the profile's, among the `link` libraries), not the place of `[build] ldflags`; quoting a name with `.` or `+` (`[pkg."gtk+-3.0"]`); `$PKG_CONFIG` picks the tool and `PKG_CONFIG_PATH` is passed through as usual (a relative entry is taken from the project directory, where `cove` runs it); the failure message; a single file has no `cove.project`, so it always asks pkg-config; each package is asked once per run, and a changed `.pc` file makes the next build compile everything; pkg-config output is split on whitespace, so a flag with an escaped space is not supported.
- The compile commands (line 110): `<cflags>` are each package's compile flags, then `[build] cflags`, then the profile's, then each `--cflag`. In `<ldflags>`, "`-l<name>` for each `link` library named by `import c … link` (importers first, each once)" becomes "for each library of `import c … link`, `-l<name>`, and for each package of `pkg`, its link flags (importers first, each once, an import's libraries before its packages)".
- Single-file paragraph (line 112): the command gets the packages' compile flags before the `--cflag`s and their link flags among the `-l<link>` flags, ordered as in a project.

**`docs/tour.md`** (line 320): after the `link "z"` sentence, add "`import c "png.h" pkg "libpng";` gets the include directories and libraries from pkg-config instead, and a project can give them in `cove.project`."

**`CLAUDE.md`**
- Architecture 5: "linking `Program::link_libs()` before `[build] libs`" becomes "linking `Program::link_items()` (a `link` library as `-l<name>`, a `pkg` package as its flags from `[pkg.<name>]` or pkg-config, `add_package_flags` in `src/main.cpp`) before `[build] libs`".
- Architecture 6, last sentence: "`import c "h" link "a";` also names libraries to link, and `pkg "p"` pkg-config packages, whose compile flags go to libclang and every compile and whose link flags take a `link` library's place (spec 2.4)."
- Architecture 7: "reads `cove.project` (…, including `[pkg.<name>]` tables)", and "`cove::pkg_config` in `src/backend/cc.cpp` runs `$PKG_CONFIG`".
- Decisions, the module-search bullet: add "`pkg` packages take a `link` library's place in that order; their flags come from `[pkg.<name>]` in cove.project, else from pkg-config, asked once per package per run."
- Known gaps: pkg-config's output is split on whitespace (no escaped spaces) and its stderr is read with its stdout.

**`NOTES.md`**: item 4 of What is left (line 30) becomes only "A `[build] path` key for project-local module directories."; add a Settled bullet for the `pkg` clause and `[pkg.<name>]` tables.

**`lib/std/README.md`**: no change; no `std` module needs a package.

---

## Potential Challenges

- **pkg-config drops `-I` and `-L` of system directories** from its output. The tests use directories under the test's copy of the fixture, which are never system directories.
- **`VAR=value func` in the test script**: for a bash function, the assignment lasts for the call and reaches the commands it runs. Use `PKG_CONFIG=/nonexistent/pkg-config prints …` and `… fails …` as written in Expected Behaviour.
- **`mkstemp` changes its argument in place**: pass `output.data()` of a non-const `std::string`, and close the descriptor before `run_process`, which opens the file again in the child.
- **A failing `pkg_config` must stop the build before `generate_c`**: otherwise libclang reports a missing header first and hides the real cause. Both callers check `make_cc_command`'s result first.
- **The unknown-section message changes**: update the existing expectation in `test_project_file.sh` in the same step.

---

## Critical Files

- [src/modules/imports.cpp](src/modules/imports.cpp) — the `link` clause, the precedent for `pkg`.
- [src/modules/module_graph.cpp:326](src/modules/module_graph.cpp#L326) — `link_libs`, the order `link_items` keeps.
- [src/main.cpp:185](src/main.cpp#L185) — `make_cc_command` and its two callers.
- [src/project/project.cpp](src/project/project.cpp) — the line reader; `apply_key`'s `lists` map is where the table keys go.
- [src/backend/cc.cpp](src/backend/cc.cpp) — `run_process`, `take_log`, `split_command`.
- [tests/project/test_link.sh](tests/project/test_link.sh) — the static libraries and the link-line check that the new script copies.
- [plans/implemented/module-search-path.md](plans/implemented/module-search-path.md) — where `link` and its ordering were decided.

---

## Non-Goals

- **Static linking through pkg-config (`--static`)**: a project that needs it writes the flags in a `[pkg.<name>]` table.
- **Per-module or per-profile package flags**: like `[build] cflags`, a package's compile flags apply to every compile of the program, in every profile.
- **Version constraints** (`pkg "glib-2.0 >= 2.56"`) and other pkg-config options: the clause names packages only.
- **Merging a table with pkg-config's output**: a table replaces pkg-config for its package.
- **Overrides for a single file**: it has no `cove.project`; `--cflag` and a `.pc` file on `PKG_CONFIG_PATH` remain.
- **Caching pkg-config's answers across runs.**[^no-cache]
- **Rejecting an unused `[pkg.<name>]` table.**[^unused-table]

---

## Notes

[^pkg-syntax]: NOTES.md once sketched `link pkg "sdl2"`. A separate `pkg` clause is shorter and says what it is: a package supplies compile flags as well as link flags, so it is not a kind of `link`. It also keeps `link`'s list of plain names unchanged.

[^fixed-order]: Accepting both orders, or repeated clauses, would need a loop and a rule for repeats. Requiring `link` first costs nothing and gives a clear error for the other order. Both clauses are allowed together for a library without a `.pc` file whose headers need another package's include directory (`link "foo" pkg "glib-2.0"`).

[^interleave]: Putting all packages after all `link` libraries would be about as short, but would break spec 2.4's rule that an importing module's libraries come before those of the modules it imports, which a static library needs. Pkg-config packages are usually shared libraries, where the order rarely matters, but one rule for both clauses is simpler to state. A separate `Program::packages()` would repeat `link_libs`'s loops and lose the order between the two kinds.

[^raw-flags]: The table supplies what a `.pc` file would, whose `Cflags:` and `Libs:` fields hold flags. Library names alone could not express the motivating case of a library in a non-standard directory (`-L/opt/png/lib`). The plan first proposed `libs`, mirroring pkg-config's `--libs` and NOTES.md's sketch; the user chose `ldflags` (2026-11-14), which matches `[build] ldflags` in holding flags and avoids `libs` meaning flags here but library names in `[build] libs`. The one difference from `[build] ldflags` is position: `[build] ldflags` go before every library, while a package's `ldflags` take its place among the link items.

[^quoted-name]: In TOML, `[pkg.gtk+-3.0]` is not a valid header and `[pkg.glib-2.0]` names the nested table `glib-2` → `0`; the TOML spelling is `[pkg."glib-2.0"]`. The line reader takes the whole header text as the section name, so removing one pair of quotes is enough to accept the TOML spelling. The unquoted spelling is accepted too, because rejecting it would need a character check that buys nothing.

[^unused-table]: A project may keep a table for a binding it imports only on some branches or machines. Reporting an unused table would need the reader to know the program's packages, which it loads later. A misspelled package name in a table header is the cost: the table is then ignored, and pkg-config is asked.

[^temp-file]: `run_process` already sends a child's output to a file, and compile logs are read back with `take_log`, so this reuses both. A pipe would need its own fork and read loop. `popen` would go through a shell, where a package name from a module's source would need quoting.

[^pkg-config-env]: Honouring `$PKG_CONFIG` costs one `getenv`. It lets a cross build pick a target's pkg-config, as meson, autoconf and Cargo's pkg-config crate allow, and it lets the tests run the failure case without changing `PATH`, which the C compiler also needs.

[^no-cache]: pkg-config answers in milliseconds, and a run asks it twice per package. A cache across runs would have to notice changes to `.pc` files and to `PKG_CONFIG_PATH`, which is more code than the calls cost.

---

## Implementation Notes

- **Start point.** The branch starts at `feature/incremental-staleness` (435c9b6), which changed `src/backend/cc.cpp` after the plan was drafted. Only line numbers moved: `take_log` and `split_command` are still there and the anonymous namespace still ends before `run_process`, so `pkg_config` sits after `split_command` as planned; the command stamp is still `obj/command`, which the tests read. No other drift.
- **Case 12.** The plan's `bad pkg. 'ldflags = []' …` puts the section header `[pkg.]` on line 3, but `bad` expects its message about line 4, so the case is `bad build '[pkg.]' …`, with `[pkg.]` as line 4. A second case, `bad build '[pkg.""]' …`, covers the other spelling the plan's table lists as an error.
- **Package link flags go straight into `cmd.ldflags`.** The plan collects each link item's flags in a local `libs` and appends it after the profile's `ldflags`. The profile's `ldflags` are appended right after `[build] ldflags` instead, before the loop over link items, which then passes `cmd.ldflags` to `add_package_flags` and pushes `-l<name>` onto it. The flag order is the plan's; the change saves three lines toward the budget (see Size).
- **A failed `mkstemp` is reported (at the user's request, 2026-11-14).** `pkg_config` first closed `mkstemp`'s descriptor unconditionally to save lines toward the budget, leaving a failure to show up only as pkg-config's own message about the file. It now reports "cannot create a temporary file for pkg-config's output" and fails, like `build_and_run`'s `mkdtemp`; the user accepted the lines this adds over the budget.
- **`link_items` uses a local lambda** `add(names, is_package)` for the two kinds of names, instead of two copies of the find-and-append loop.
- **Size.** `git diff --numstat 435c9b6 -- src`: 195 insertions, 40 deletions (net +155), of which 92 net lines are code (neither blank nor comment), against the budget of 150 and 100: the reported `mkstemp` failure above takes the total 5 over, which the user accepted. Before that fix it was net +148 and 87 code lines; the first working version was net +155, and appending the profile's `ldflags` early plus the unchecked `close(mkstemp(…))` (now replaced) brought it under then.
- **Two test lines beyond Expected Behaviour**, from the audit. Case 3 passed with the real pkg-config too, as no `fake.pc` is on its path then, so it now also checks that stderr names `/nonexistent/pkg-config`, which pins both `$PKG_CONFIG` and the copying of the tool's output. Case 15 was not covered by the existing suite, which has no `pkg` import, so `PKG_CONFIG=/nonexistent/pkg-config cove deps` now runs after case 3 and must succeed. One advisory was fixed as well: a blank line before the two-line `known` in `read_line`, as the conventions require.
- **Round-2 advisories fixed at the coordinator's request.** `pkg_config` passes `--` before the package name, which the plan did not, so a name that starts with `-` (`pkg "--version"`) is a package pkg-config cannot find rather than one of its options, whose output became link flags; the test checks that `--version` fails with the failure message. `test_pkg_config.sh` now also covers several packages in one clause (a second `other.pc`) and a package that two imports name, whose compile and link flags each appear once. `pkg` before `link` is tested as `tests/errors/import_pkg_before_link`, beside `import_pkg_name`, as the project tests parse errors in `tests/errors`. The docs say exactly when pkg-config runs (twice per package without a table) and that `[build] libs` follow the packages' link flags too. A failed `mkstemp` is still not reported: reporting it as `build_and_run` reports `mkdtemp` would add about five lines, past the budget of 150.
- **Manual check.** With libpng's development files installed, `png.cove` holding `import c "png.h" pkg "libpng";` in a `COVE_PATH` directory and `prog.cove` printing `png_get_libpng_ver(nullptr)`, `cove run prog.cove` printed `1.6.43`. A single file naming `pkg "nosuch"` printed pkg-config's own message and then the failure message, as did `PKG_CONFIG=/nope` (`/nope: No such file or directory`), and no `cove-pkg-config-*` file was left in the temporary directory.
