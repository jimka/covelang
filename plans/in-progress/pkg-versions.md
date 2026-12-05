# Package Version Requirements — Implementation Plan

## Overview

An `import c … pkg` string may state a version requirement, as pkg-config writes one: `pkg "simdutf >= 9.5"`. The import pre-pass checks the string's form ([src/modules/imports.cpp:325](../src/modules/imports.cpp#L325), `parse_name_strings`). `Program::link_items` ([src/modules/module_graph.cpp:679](../src/modules/module_graph.cpp#L679)) groups the requirements of each package by name. The driver passes them all, as written, to one pkg-config run per flag kind ([src/main.cpp:478](../src/main.cpp#L478), `add_package_flags`; [src/backend/cc.cpp:592](../src/backend/cc.cpp#L592), `cove::pkg_config`). pkg-config decides whether the installed version meets them, and its stderr, which names the installed version, is shown as today. Cove's own error names the package and the requirements. The name part keys the `[pkg.<name>]` table and the "each package listed once" rule. A table's flags are given by hand, so no version is checked for it.

The rule applies to every `pkg` clause (user decision, 2026-12-05). `std::text::simdutf::raw` switches to `pkg "simdutf >= 9.5"`. `make test` and `test_vscode.sh` then stop probing `pkg-config --atleast-version=9.5 simdutf` and rely on cove's own error instead, so the version lives in one place. The plan also updates spec 2.4, `docs/build.md`, `docs/from-c.md`, `docs/std/text.md`, ARCHITECTURE.md items 1, 5 and 7, and the two ssot files, and it closes the first known gap of `.agents/ssot/std-simdutf.md`.

**Budget:** at most 65 added lines of code under `src/` (diff `+` lines that are neither blank nor comment-only), at most 110 added lines under `src/` in all. Estimate: about 55 code lines and 90 in all, comments and blanks included.

---

## Architecture Decisions

### The string is passed to pkg-config as written, after a form check

A `pkg` string is either a package name, or a name, a comparison and a version, separated by single spaces. The comparison is one of `>=`, `<=`, `=`, `!=`, `<`, `>`. A name and a version are non-empty and hold no space, tab, `,`, `<`, `>`, `=` or `!`. Anything else is an error at the string's place. A string that passes is handed to pkg-config unchanged.[^as-written]

| `pkg` string | Result |
|---|---|
| `"simdutf"` | package `simdutf`, no version |
| `"simdutf >= 9.5"` | package `simdutf`, requirement passed as written |
| `"gtk+-3.0 != 3.24.1"` | package `gtk+-3.0` |
| `"--version"` | package `--version` (stays a package, as the existing test has it) |
| `"simdutf>=9.5"` | error: no spaces[^no-spaces] |
| `"simdutf >="` | error: no version[^silent-fail] |
| `"simdutf  >= 9.5"` | error: two spaces |
| `"simdutf => 9.5"` | error: `=>` is no comparison |
| `"simdutf >= 9.5, zlib"` | error: a `,` and a third space |

The error, reported with `error` (not `fatal`) at the string token's `Loc`, so the scan goes on and the pre-pass stops before pkg-config runs:

```text
'simdutf>=9.5' is not a package requirement: write a package name, like "libpng", or a name, a comparison (>=, <=, =, !=, < or >) and a version, separated by single spaces, like "libpng >= 1.6" (spec 2.4)
```

Precedent: the import list's own string and name checks in the same scanner, which report with `error(loc, …)` at the token and go on ([src/modules/imports.cpp:281](../src/modules/imports.cpp#L281), `parse_name_list`).

### The package name is the text before the first space

`requirement_package(requirement)` returns the requirement up to its first space, or all of it. Only the checked strings reach it, so that is the name. `link_items`, the `[pkg.<name>]` lookup and the error message use the name; `cove deps` keeps printing the strings as written ([src/modules/module_graph.cpp:815](../src/modules/module_graph.cpp#L815)), so it shows `pkg "simdutf >= 9.5"`.

### Every requirement of a package goes to one pkg-config run

`LinkItem` gets `requirements`: for a package, each distinct string the program's `pkg` clauses give it, as written, in `link_items` order (importers first). The item keeps its place, the first place any import names the package, as today. `pkg_config` takes the list and runs `$PKG_CONFIG <option> -- <requirement>…`.[^one-run]

| `pkg` clauses (main imports raw) | pkg-config arguments after `--` |
|---|---|
| main `"simdutf >= 9.5"`, raw `"simdutf >= 9.5"` | `"simdutf >= 9.5"` |
| main `"simdutf < 10"`, raw `"simdutf >= 9.5"` | `"simdutf < 10"` `"simdutf >= 9.5"` |
| main `"simdutf"`, raw `"simdutf >= 9.5"` | `"simdutf"` `"simdutf >= 9.5"` |

Two different requirements are both passed, never compared by Cove: pkg-config fails if the installed version misses either.[^no-rule]

### The error names the package and its version requirements

pkg-config's stderr comes first, as today; it names the installed version when one is installed.[^pkg-config-text] Cove's line follows. With no version in any requirement it is unchanged:

```text
cannot get the flags of package 'fake' from pkg-config; install its development files, or give its flags in a [pkg.fake] table in cove.project
```

With versions it names each requirement that has one (`join_list`, [src/main.cpp:390](../src/main.cpp#L390)):

```text
cannot get the flags of package 'simdutf' from pkg-config for 'simdutf >= 9.5'; install its development files in a version that meets it, or give its flags in a [pkg.simdutf] table in cove.project
cannot get the flags of package 'simdutf' from pkg-config for 'simdutf < 10' and 'simdutf >= 9.5'; install its development files in a version that meets them all, or give its flags in a [pkg.simdutf] table in cove.project
```

The wording holds whether pkg-config failed because the package is missing or because its version misses a requirement; pkg-config's own lines above say which.[^no-modversion]

### A `[pkg.<name>]` table checks no version

The table is looked up by the package name and replaces pkg-config as today, so no requirement is checked. `docs/build.md` and the spec say so.

### `make test` and `test_vscode.sh` rely on cove's error

`tests/run.sh` drops its `pkg-config --atleast-version=9.5 simdutf` probe. It runs the simdutf project as now; when the first (debug) run fails and its stderr holds `cannot get the flags of package 'simdutf'`, it prints a SKIP line carrying cove's line and stops the loop. Any other failure stays a failure. `test_vscode.sh` replaces its probe with `cove check` on a one-file program that imports `std::text::simdutf::raw`, and leaves the binding's modules out only when that check's stderr holds the same text.[^probe]

---

## Public API

```cpp
// src/modules/imports.h, after join_path
/** The package a checked `pkg` requirement names: its text up to the first space, "simdutf" for "simdutf >= 9.5". */
std::string requirement_package(const std::string &requirement);
```

```cpp
// src/program.h, LinkItem (operator== removed: link_items now matches by name and kind)
struct LinkItem {
    /** The library's name, or the package's, which keys its [pkg.<name>] table. */
    std::string name;

    /** For a package, each requirement its `pkg` clauses give, once each, as written: {"simdutf >= 9.5"}. */
    std::vector<std::string> requirements;

    /** True for a package of a `pkg` clause, false for a library of a `link` clause. */
    bool is_package = false;
};
```

```cpp
// src/backend/cc.h
bool pkg_config(const std::string &option, const std::vector<std::string> &requirements,
                std::vector<std::string> &flags);
```

```cpp
// src/main.cpp (file-local)
bool add_package_flags(const cove::LinkItem &package, const cove::Project &project, std::vector<std::string> &cflags,
                       std::vector<std::string> &libs);
```

---

## Implementation

The form check, in the anonymous namespace of `src/modules/imports.cpp`, before `class ImportScanner` (add `<array>` and `<string_view>` includes):

```cpp
/** The comparisons a package requirement may use, those pkg-config reads (spec 2.4). */
constexpr std::array<std::string_view, 6> PACKAGE_COMPARISONS = {">=", "<=", "=", "!=", "<", ">"};

/** True if `word` can be a requirement's name or version: not empty, and no space, tab, ',' or comparison character. */
bool is_requirement_word(std::string_view word) { … find_first_of(" \t,<>=!") == npos … }

/** True if `text` is a package name, or a name, a comparison and a version separated by single spaces (spec 2.4). */
bool is_package_requirement(std::string_view text) {
    size_t first = text.find(' ');
    // no space: is_requirement_word(text)
    size_t second = text.find(' ', first + 1);
    // second != npos first, so that substr(second + 1) is never substr(0)
    return second != npos && is_requirement_word(text.substr(0, first)) &&
           std::ranges::find(PACKAGE_COMPARISONS, text.substr(first + 1, second - first - 1)) != PACKAGE_COMPARISONS.end() &&
           is_requirement_word(text.substr(second + 1));
}
```

`link_items`' `add` lambda, by name and kind instead of `operator==`:

```cpp
auto add = [&](const std::vector<std::string> &texts, bool is_package) {
    for (const std::string &text : texts) {
        std::string name = is_package ? requirement_package(text) : text;
        auto item = std::ranges::find_if(items, [&](const LinkItem &i) { return i.name == name && i.is_package == is_package; });
        // not found: push_back {name, {}, is_package} and point item at it
        // a package: append text to item->requirements unless it is there already
    }
};
```

---

## Ordered Implementation Steps

1. **`src/modules/imports.cpp`: the form check.** Add `PACKAGE_COMPARISONS`, `is_requirement_word` and `is_package_requirement` as in _Implementation_. Give `parse_name_strings` ([line 325](../src/modules/imports.cpp#L325)) a last parameter `bool requirements = false` and update its doc comment ("with `requirements`, each string must be a package requirement"). In its loop, take `Loc loc = _tok.loc;` before `expect_plain_string`, and when `requirements` and `!is_package_requirement(names.back())`, `error(loc, …)` with the message of _The string is passed to pkg-config as written_. In `parse_c_header` ([line 223](../src/modules/imports.cpp#L223)) pass `true`, and change `what` to `"a package string, like \"libpng\" or \"libpng >= 1.6\", after 'pkg'"`; `reject_import_clause` keeps the default `false`. Check: `grep -n 'parse_name_strings(' src/modules/imports.cpp` shows one call with `true`.
2. **`src/modules/imports.h` and `imports.cpp`: `requirement_package`.** Declare it after `join_path` ([imports.h:166](../src/modules/imports.h#L166)) and define it after `join_path`'s definition ([imports.cpp:518](../src/modules/imports.cpp#L518)): `return requirement.substr(0, requirement.find(' '));`. Update the doc of `Import::packages` ([imports.h:75](../src/modules/imports.h#L75)) to "the pkg-config requirements, as written, {"p", "q >= 1.2"}".
3. **`src/program.h`: `LinkItem`** ([line 187](../src/program.h#L187)) as in _Public API_; update `link_items`' doc ([line 365](../src/program.h#L365)): "each package once by name, with every requirement the program gives it". Check: `grep -rn 'LinkItem' src` shows no `==` on it.
4. **`src/modules/module_graph.cpp`: `link_items`** ([line 679](../src/modules/module_graph.cpp#L679)): rewrite `add` as in _Implementation_.
5. **`src/backend/cc.h` and `cc.cpp`: `pkg_config`** ([cc.h:94](../src/backend/cc.h#L94), [cc.cpp:592](../src/backend/cc.cpp#L592)): take `requirements`; insert `option` and `"--"`, then every requirement. Doc: "`requirements` - the package's requirements, as written, all given to one run".
6. **`src/main.cpp`: `add_package_flags`** ([line 471](../src/main.cpp#L471)): take the `LinkItem`; look up the table by `package.name`; call `pkg_config` with `package.requirements`; build the error of _The error names the package and its version requirements_: collect `'<r>'` for each requirement other than `package.name`, then `" for " + join_list(…)` and `" in a version that meets it"` or `"… meets them all"`, both empty when none has a version. `join_list` is defined above it ([line 390](../src/main.cpp#L390)). Update the call at [line 577](../src/main.cpp#L577) to pass `item`. Update the doc comment.
7. **`lib/std/text/simdutf/raw.cove`** ([line 9](../lib/std/text/simdutf/raw.cove#L9)): `import c "simdutf_c.h" pkg "simdutf >= 9.5";`. Add to its header comment that the line requires 9.5, from which simdutf promises the output sizes the module documents.
8. **`tests/run.sh`** ([lines 174–195](../tests/run.sh#L174)): remove the `if pkg-config …` wrapper and the `else` branch; inside the loop, between the passing branch and `report_failure`, add
    ```sh
    elif [ -z "$options" ] && grep -q "cannot get the flags of package 'simdutf'" "$TMP/stderr"; then
        report_skip simdutf "std::text::simdutf is not tested: $(sed -n "s/^cove: error: \(cannot get the flags of package 'simdutf'.*\)/\1/p" "$TMP/stderr"); 'make simdutf' builds it (docs/build.md)"
        break
    ```
    with a comment that the debug run, the first, fails this way where pkg-config finds no simdutf that meets `raw`'s import line. Update the comment above the block and the header line ([line 14](../tests/run.sh#L14)): "a SKIP line instead when cove reports that pkg-config cannot give simdutf as `std::text::simdutf::raw` requires it". Check: `grep -n atleast tests/run.sh` finds nothing.
9. **`tests/project/test_vscode.sh`** ([line 1463](../tests/project/test_vscode.sh#L1463)): replace the `pkg-config` probe: write `simdutf-probe.cove` (`import std::text::simdutf::raw;` and an empty `main`) in `process.cwd()`, run `childProcess.spawnSync(process.env.COVE, ['check', <its absolute path>])`, and set `simdutf = !probe.stderr.toString().includes("cannot get the flags of package 'simdutf'")`. Update the comment. Check: `grep -n atleast tests/project/test_vscode.sh` finds nothing.
10. **Tests:** add `tests/diagnostics/pkg_requirements/` and extend `tests/project/test_pkg_config.sh` as _Expected Behaviour_ lists.
11. **Documents:** as _Documentation Impact_ lists, `CLAUDE.md` included.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.cpp` |
| Modify | `src/modules/imports.h` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/main.cpp` |
| Modify | `lib/std/text/simdutf/raw.cove` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `tests/project/test_pkg_config.sh` |
| Create | `tests/diagnostics/pkg_requirements/main.cove` |
| Create | `tests/diagnostics/pkg_requirements/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/std/text.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/pkg-config-packages.md` |
| Modify | `.agents/ssot/std-simdutf.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

**Form check** (`tests/diagnostics/pkg_requirements/`, automated). `main.cove`:

```cove
// A pkg string is a package name, or a name, a comparison and a version separated by single spaces (spec 2.4).
import c "stdio.h" pkg "zlib>=1.2";
import c "stdio.h" pkg "zlib >=";
import c "stdio.h" pkg "zlib  >= 1.2";
import c "stdio.h" pkg "zlib => 1.2";
import c "stdio.h" pkg "zlib >= 1.2, png";
import c "stdio.h" pkg "zlib >= 1.2", "zlib", "gtk+-3.0 != 3.24.1";

int main() { return 0; }
```

`expected.txt` has five lines, `main.cove:<line>:24: error: '<string>' is not a package requirement: …` for lines 2 to 6, with the full message of the first decision, and nothing for line 7. The pre-pass stops at these errors, so pkg-config never runs.

**pkg-config arguments and errors** (`tests/project/test_pkg_config.sh`, automated; put these before its `command -v pkg-config … || exit 0` line, so they run without pkg-config):

- A fake `$PKG_CONFIG` that appends `$@`, one per line, to a log and prints the fake flags: with `pkg "fake >= 1.0"` in `path/fake.cove` and `pkg "fake < 2"` on `main.cove`'s import, `cove run` prints `a is 3`, and the log holds two runs, `--cflags`, `--`, `fake < 2`, `fake >= 1.0` and the same for `--libs` (main, the importer, first).
- The same two requirements, written twice in one clause (`pkg "fake >= 1.0", "fake >= 1.0"`): each appears once per run.
- `cove deps` prints `import c "fake.h" link "m" pkg "fake >= 1.0"`, and asks no pkg-config.
- The `[pkg."fake"]` table with `PKG_CONFIG=/nonexistent/pkg-config` and `pkg "fake >= 1.0"`: `cove run` prints `a is 3` (the table is keyed by the name; no version check).
- A fake `$PKG_CONFIG` that prints `Package 'fake' has version '1.0', required version is '>= 2'` on stderr and exits 1, with `pkg "fake >= 2"`: `fails "cannot get the flags of package 'fake' from pkg-config for 'fake >= 2'; install its development files in a version that meets it, or give its flags in a [pkg.fake] table in cove.project"`, and `$stderr` holds pkg-config's line.
- With `pkg "fake >= 2"` in `path/fake.cove` and `pkg "fake < 1"` on `main.cove`'s import and the same failing fake: the message says `for 'fake < 1' and 'fake >= 2'` and `meets them all`.
- The existing `fails "cannot get the flags of package 'fake' from pkg-config; install its development files, …"` with `/nonexistent/pkg-config` and a bare `pkg "fake"` keeps passing unchanged.

**With the real pkg-config** (after the `exit 0` line, `pc/fake.pc` has `Version: 1.0`):

- `pkg "fake >= 1.0"`: `cove run` prints `a is 3`.
- `pkg "fake >= 2.0"`: fails with `for 'fake >= 2.0'`, and `$stderr` holds `1.0`, the installed version both pkgconf and freedesktop pkg-config print.

**simdutf** (manual, on a machine without simdutf, and in CI with it):

- Without simdutf, `make test` prints `SKIP simdutf: std::text::simdutf is not tested: cannot get the flags of package 'simdutf' from pkg-config for 'simdutf >= 9.5'; …` and no failure; `test_vscode.sh` passes, leaving the binding out.
- With simdutf 9.5.1 (`make simdutf`, or the CI image), both simdutf runs pass and `test_vscode.sh` checks the binding's doc comments.

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`, run as the project's memory notes require (through the guard).
- `grep -rn 'atleast' tests/` finds nothing.
- `grep -rn '\[pkg\.' docs/build.md` still shows the table rows, and the new row for a version.
- Size: `git diff feature/std-number-parsing -- src | grep -E '^\+' | grep -vE '^\+\+\+' | grep -vE '^\+\s*($|//|/\*|\*)' | wc -l` is at most 65; the same without the last `grep -vE` is at most 110.
- Manual: in a scratch directory, `printf 'import c "zlib.h" pkg "zlib >= 99";\n\nint main() { return 0; }\n' >m.cove && cove build m.cove` shows pkg-config's lines naming zlib's installed version, then `cannot get the flags of package 'zlib' from pkg-config for 'zlib >= 99'; install its development files in a version that meets it, or give its flags in a [pkg.zlib] table in cove.project`.

---

## Documentation Impact

- **`docs/spec.md` 2.4** ([line 120](../docs/spec.md#L120)): after "names pkg-config packages", add the form: "A package string is the package's name, or its name, a comparison and a version separated by single spaces, as pkg-config writes a requirement: `pkg "libpng >= 1.6"`; the comparison is `>=`, `<=`, `=`, `!=`, `<` or `>`, and any other form is an error." Change "Each package is listed once, however many imports name it, so pkg-config runs once for its compile flags and once for its link flags." to say each package is listed once by its name, and each of the two runs gets every requirement the program's imports state for it; pkg-config decides whether the installed version meets them, and when it cannot give the flags the error names the package and the requirements. After "then pkg-config is not asked", add "and no version is checked".
- **`docs/build.md` Packages** ([line 114](../docs/build.md#L114)): one sentence on the form with the simdutf example; a table row `no [pkg.fake]`, `pkg "fake >= 2"`, `fake.pc` at 1.0 → error; a paragraph: every requirement goes to the same two runs, in link order, as `pkg-config --cflags -- 'fake >= 1.0' 'fake < 2'`; the error texts of both forms (replace the one quoted at [line 127](../docs/build.md#L127)); a table's flags are given by hand and no version is checked; the table is named by the package name, `[pkg.simdutf]`, never with the requirement. In the simdutf paragraph ([line 129](../docs/build.md#L129)) say its import line requires `simdutf >= 9.5`, so an older one is that error; at [line 140](../docs/build.md#L140) say `make test` otherwise prints a SKIP line with cove's error.
- **`docs/from-c.md`** ([line 73](../docs/from-c.md#L73)): after the `pkg "libpng"` sentence, "`pkg "libpng >= 1.6"` also requires a version, which pkg-config checks."
- **`docs/std/text.md`** ([line 75](../docs/std/text.md#L75)): "It needs simdutf 9.5 or later, found by pkg-config" becomes "Its import line requires `simdutf >= 9.5` of pkg-config, so an older simdutf is an error that names the requirement".
- **`ARCHITECTURE.md`** item 1 (line 5): after the sentence on `Import::path_locs`, add that a `pkg` string's form is checked as it is read (`is_package_requirement`, from `parse_name_strings`), and that `requirement_package` gives its name. Item 5 (line 9, at `Program::link_items()`): a package is one `LinkItem` per name, with every `requirements` string, its flags from `[pkg.<name>]` or from pkg-config given them all. Item 7 (line 11, at `cove::pkg_config`): it runs `$PKG_CONFIG` with every requirement of the package after `--`.
- **`.agents/ssot/pkg-config-packages.md`**: a decision paragraph, user decision 2026-12-05: an `import c … pkg` string may state a minimum version, for every package check from import lines. Plan choices (plan `pkg-versions`, 2026-12-05, not the user's): pkg-config's syntax with single spaces and the form error; the name keys the table and the once rule; every requirement passed to the same runs, none compared by Cove; the two error forms; a table checks no version; `make test` and `test_vscode.sh` rely on cove's error instead of their probes. Update the summary line at the top.
- **`.agents/ssot/std-simdutf.md`**: remove the first known gap (line 15); in the plan choices, replace the `pkg-config --atleast-version=9.5 simdutf` probe with "`raw`'s import requires `simdutf >= 9.5`; `tests/run.sh` prints its SKIP line when the first run reports cove's package error, and `test_vscode.sh` checks one file importing `raw` the same way".
- **`CLAUDE.md`** (Building and testing): the `make test` item's "when `pkg-config --atleast-version=9.5 simdutf` succeeds, and otherwise `make test` prints a `SKIP simdutf:` line saying why" becomes "unless cove reports that pkg-config cannot give simdutf as `std::text::simdutf::raw`'s import line requires it, when `make test` prints a `SKIP simdutf:` line with cove's error"; the `make simdutf` item's "only when pkg-config finds simdutf" becomes "only when cove can get the package's flags".
- **`.agents/ssot/README.md`**: the pkg-config line becomes "`import c "h" pkg "p >= 1.2";`; flags from `[pkg.<name>]`, else from pkg-config, given every requirement of the package".

---

## Potential Challenges

- `substr` past `npos`: `text.substr(second + 1)` with `second == npos` is `substr(0)`, the whole text; test `second != npos` first in the `&&` chain, as the snippet does.
- `tests/run.sh`'s `sed` pattern holds single quotes inside double quotes; keep the quoting of the snippet, and check the SKIP line by hand on a machine without simdutf.
- `cove check <file>` in `test_vscode.sh` runs from a project directory; pass the probe's absolute path, which names a single file, and check that its stderr, not its status, decides.

---

## Critical Files

- [src/modules/imports.cpp](../src/modules/imports.cpp): `parse_c_header`, `parse_name_strings`, `parse_name_list` (the precedent for errors at a token).
- [src/modules/module_graph.cpp:679](../src/modules/module_graph.cpp#L679): `Program::link_items`.
- [src/main.cpp:471](../src/main.cpp#L471): `add_package_flags`, and `make_cc_command` below it.
- [src/backend/cc.cpp:592](../src/backend/cc.cpp#L592): `pkg_config`.
- [tests/project/test_pkg_config.sh](../tests/project/test_pkg_config.sh): its fake-pkg-config section is the pattern for the new checks.
- [.agents/ssot/pkg-config-packages.md](../.agents/ssot/pkg-config-packages.md), [.agents/ssot/std-simdutf.md](../.agents/ssot/std-simdutf.md).

---

## Non-Goals

- **No version check for a `[pkg.<name>]` table:** its flags are the user's; documented instead.
- **No place in the package error:** it stays `error_general`, as today, since pkg-config runs for the program's packages after the pre-pass and several import lines may give one package requirements; the message names the package and every requirement.
- **No version comparison in Cove:** pkg-config's comparison rules decide, and two requirements that no version meets are pkg-config's failure.
- **No check that a `[pkg."…"]` table name is a bare package name:** a table named with a requirement is a table for a package no module names, ignored as such tables already are; when pkg-config then fails, the error names the right table, `[pkg.simdutf]`.

---

## Notes

[^as-written]: pkg-config parses a package argument as a list of requirements, `name [op version]`, and fails with its own message when the installed version misses one. Passing the string unchanged keeps one comparison implementation, pkg-config's, which matches how `.pc` files' own `Requires:` lines are checked. Cove checks the form only so that a string pkg-config would read differently from how it looks, or fail on without a word, is caught at its place.

[^no-spaces]: pkgconf 1.8.1 reads `zlib>=99` as a package named `zlib>=99` and reports it not found; freedesktop pkg-config splits operators without spaces. Requiring the spaces gives the string one meaning under both, and is the form both print in their messages.

[^silent-fail]: Checked with pkgconf 1.8.1: `pkg-config --libs -- "zlib >="` exits 1 and prints nothing, so without the form check the developer would see only Cove's line, with no reason.

[^one-run]: Checked with pkgconf 1.8.1: `pkg-config --libs -- "zlib >= 1.2" "zlib >= 1.0"` prints `-lz` once, and `"zlib >= 1.2" "zlib < 1"` fails naming `zlib < 1`. One run per flag kind keeps the existing rule that pkg-config runs twice per package.

[^no-rule]: A rule such as "the strictest wins" would mean comparing versions in Cove, a second implementation of pkg-config's rules, and an error for two different requirements would reject a program that asks `simdutf >= 9.6` beside std's `>= 9.5`.

[^pkg-config-text]: pkgconf prints `Package 'zlib' has version '1.3', required version is '>= 99'`; freedesktop pkg-config prints `Requested 'zlib >= 99' but version of zlib is 1.3`. Both name the package, the requirement and the installed version, and cove already shows pkg-config's stderr before its own line.

[^no-modversion]: Running `pkg-config --modversion` after a failure would let Cove's line name the installed version itself, at one more run and more code, to repeat what pkg-config's line above already says. It was left out for that reason.

[^probe]: The version then lives only in `raw.cove`'s import line. Deciding on cove's error text, not on the exit status, keeps a real failure of the binding a failure: only the package error turns into a SKIP. The run that fails this way is the run `make test` makes anyway, so no extra run is added there.

---

## Implementation Notes

- `PACKAGE_COMPARISONS` is `std::to_array<std::string_view>({…})` rather than `std::array<std::string_view, 6>`, so the count is not a number written by hand.
- `is_package_requirement` tests the comparison with `std::ranges::count(…) == 1` instead of `std::ranges::find(…) != end()`, and `link_items` takes the new item from `items.insert(items.end(), …)` instead of `push_back` and `std::prev`; both keep one statement to a line, which brings the code under `src/` to exactly the budget's 65 added lines (100 in all). The new `LinkItem` names `.requirements = {}`, since clang-tidy's missing-field-initializers check is an error gate.
- The doc of `Import::packages` reads "the pkg-config requirements, as written (spec 2.4)" without the `{"p", "q >= 1.2"}` example, which would have passed 120 columns.
- `cove emit` and `cove check` on a single file ask pkg-config too, so `test_vscode.sh`'s probe and the diagnostics test see the same behaviour as `cove build`; the diagnostics test's errors stop the pre-pass before pkg-config runs, as planned.
