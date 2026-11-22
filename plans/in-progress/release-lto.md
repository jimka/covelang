# Release LTO — Implementation Plan

## Overview

A project's release build (`cove build --release`, `cove run --release`) compiles and links with link-time optimization by default. Link-time optimization (LTO) lets the C compiler optimize across object files at link time, so a call into another module can be inlined although each module's C file is compiled on its own.[^measured] A new boolean key in each profile, `lto = true` / `lto = false`, switches it; when it is on, Cove adds `-flto=auto` to the compile command and to the link command, on top of whatever `cflags` and `ldflags` the project sets. The release default is `true`, the debug default `false`. A single file has no profiles and never uses LTO.

The change touches the `cove.project` reader ([src/project/project.cpp](../src/project/project.cpp), [src/project/project.h:13](../src/project/project.h#L13)), which learns the bare values `true` and `false`, and `make_cc_command` in [src/main.cpp:238](../src/main.cpp#L238), which adds the flag. The command stamp `obj/command` already holds both commands, so changing the key compiles every object again and relinks with no new code ([src/backend/cc.cpp:240](../src/backend/cc.cpp#L240)).

**Budget: at most 30 lines of code in `src/`** (about 45 with the doc comments and blank lines the conventions require). Estimate: reader 17, profile struct 3, driver 6.

Line numbers are those of `main` at 8e643f7. If another plan has landed first and moved a line (`const-self` and the std plans edit `docs/rationale.md` and `CLAUDE.md`), find each passage by its words.

---

## Architecture Decisions

### The flag goes into `CcCommand` in `make_cc_command`

`make_cc_command` already assembles every flag of both commands from the project, the profile and the command line ([src/main.cpp:238-276](../src/main.cpp#L238-L276)); it appends `-flto=auto` to `cmd.cflags` and puts it first in `cmd.ldflags` when `profile.lto` is true. That function is the precedent for every other build setting, and everything downstream follows from `CcCommand`: the compile and link commands, the command stamp, and the libclang flags.

### Place in the commands: after the `-I` options, before every user flag

- Compile: `-std=c2x -I <c dir> -I source [-I <dir>…] -flto=auto <package cflags> <[build] cflags> <profile cflags> <--cflag…>`.
- Link: `<objects> -o <exe> -flto=auto <[build] ldflags> <profile ldflags> <libraries> -lm`.

A later flag of the user's then wins, as both compilers read the last `-flto` they see, so `cflags = ["-flto=thin"]` refines the setting.[^order]

### `lto` is a bare `true` or `false`, read as a third kind of value

`read_value` accepts the words `true` and `false` after `=` and marks the value with a new `Value::is_bool`; the word itself is kept as the one item. `apply_key` gets a third map, `bools`, beside its `strings` and `lists` maps, holding `profile.debug.lto` and `profile.release.lto`, and rejects a value of the wrong kind in the style the two other maps already use ([src/project/project.cpp:143-191](../src/project/project.cpp#L143-L191)).[^bool-reader]

| Line in `cove.project` | Section | Result |
|---|---|---|
| `lto = true` | `[profile.release]` | `release.lto = true` |
| `lto = false` | `[profile.debug]` | `debug.lto = false` |
| `lto = "yes"` | `[profile.release]` | error `'lto' must be true or false` |
| `lto = true` | `[build]` | error `unknown key 'lto' in [build]` |
| `name = true` | `[project]` | error `'name' must be a string, like "text"` |
| `cflags = false` | `[build]` | error `'cflags' must be a list of strings, like ["-Wall"]` |
| `lto = yes` | `[profile.release]` | error `expected a "string", a [list], true or false after '='` |
| `lto = truex` | `[profile.release]` | error `unexpected text after the value` |

### `lto` is allowed in both profiles

`[profile.debug] lto = true` costs one map entry, so both profiles accept the key. A single file passes `cove::Profile{}` ([src/main.cpp:317](../src/main.cpp#L317)), whose `lto` defaults to `false`, so single-file builds stay as they are with no code.

### libclang sees the flag too

`generate_c` reads the C headers with `cmd.cflags` ([src/main.cpp:390](../src/main.cpp#L390)), so libclang also gets `-flto=auto`. libclang 18 accepts it without a diagnostic. The flag joins the header cache's key, so changing `lto` reads the headers again once; docs/build.md lists it among the key's flags.[^libclang]

---

## Public API

```cpp
// src/project/project.h
/** One build profile's settings, from `[profile.debug]` or `[profile.release]`. */
struct Profile {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;

    /** Compile and link with link-time optimization, `-flto=auto`, added before the profile's own flags. */
    bool lto = false;
};

struct Project {
    …
    Profile debug{.cflags = {"-g", "-O0"}, .ldflags = {}, .lto = false};
    Profile release{.cflags = {"-O2"}, .ldflags = {}, .lto = true};
    …
};
```

`cove.project` gains the key `lto` in `[profile.debug]` (default `false`) and `[profile.release]` (default `true`).

---

## Implementation

`read_value`, right after its first `skip_blanks(text);` ([src/project/project.cpp:84](../src/project/project.cpp#L84)):

```cpp
    // A bare `true` or `false`, the only value that is not a string or a list.
    for (std::string_view word : {"true", "false"}) {
        if (text.starts_with(word)) {
            text.remove_prefix(word.size());
            value.is_bool = true;
            value.items = {std::string(word)};

            return "";
        }
    }
```

`apply_key` ([src/project/project.cpp:143](../src/project/project.cpp#L143)), following the `strings` pattern:

```cpp
    std::map<std::string, bool *> bools = {{"profile.debug.lto", &project.debug.lto},
                                           {"profile.release.lto", &project.release.lto}};
    …
    if (bools.contains(path) && !value.is_bool) {
        return "'" + key + "' must be true or false";
    }

    if (bools.contains(path)) {
        *bools[path] = value.items[0] == "true";

        return "";
    }
```

`make_cc_command`, between the `module_dirs` loop and the `link_items()` loop ([src/main.cpp:250-253](../src/main.cpp#L250-L253)):

```cpp
    // Before the package and user flags, so that a later -flto=… or -fno-lto of the user's wins.
    if (profile.lto) {
        cmd.cflags.emplace_back(LTO_FLAG);
        cmd.ldflags.insert(cmd.ldflags.begin(), LTO_FLAG);
    }
```

---

## Ordered Implementation Steps

1. **[src/project/project.h](../src/project/project.h)** — add `bool lto = false;` with its doc comment to `Profile` (line 13), and write `.lto = false` and `.lto = true` in the `debug` and `release` initializers (lines 35–36), every field named as the existing initializers do. Check: `grep -n 'lto' src/project/project.h` shows three lines.
2. **[src/project/project.cpp](../src/project/project.cpp)** —
   - Add `bool is_bool = false;` to `Value` (line 24) and change its doc comment to: "The value of `key = value`. A string is one item with `is_list` false; `true` or `false` is one item with `is_bool` true."
   - Change `read_value`'s doc comment (line 77) to "Read the value after `=`: a string, a single-line list of strings, which may end with a comma, or a bare `true` or `false`."
   - Insert the `true`/`false` loop from `## Implementation` after the first `skip_blanks(text);` in `read_value`.
   - Change the non-list error at line 101 to `"expected a \"string\", a [list], true or false after '='"`.
   - In `apply_key`, add the `bools` map after the `lists` map, insert the two `bools` checks right after the `section.empty()` check (line 162–164), and change the strings test at line 166 to `strings.contains(path) && (value.is_list || value.is_bool)`. The list test at line 184 (`!value.is_list`) already rejects a bool.
   - Leave `read_line` unchanged: `lto` lives in the existing `[profile.debug]` and `[profile.release]` sections.
   Check: `make` builds with clang-tidy clean.
3. **[src/main.cpp](../src/main.cpp)** — after `C_STANDARD_FLAG` (line 63) add
   ```cpp
   /** Link-time optimization for a profile with `lto`; `=auto` runs the link's jobs in parallel, and gcc and clang both accept it. */
   constexpr const char *LTO_FLAG = "-flto=auto";
   ```
   Insert the `if (profile.lto)` block from `## Implementation` between the `module_dirs` loop and the `link_items()` loop of `make_cc_command`. Add to `make_cc_command`'s doc comment, at `@param profile`: "with `lto`, `-flto=auto` goes before the package and user flags of both commands". Check: `grep -n LTO_FLAG src/main.cpp` shows the constant and two uses.
4. **[tests/project/test_lto.sh](../tests/project/test_lto.sh)** — new test, below.
5. **[tests/project/test_project_file.sh](../tests/project/test_project_file.sh)** — add `bad` lines after the existing ones (around line 25):
   ```bash
   bad profile.release 'lto = "yes"' "'lto' must be true or false"
   bad build 'lto = true' "unknown key 'lto' in [build]"
   bad project 'name = true' "'name' must be a string, like \"text\""
   bad build 'cflags = false' "'cflags' must be a list of strings, like [\"-Wall\"]"
   ```
   Change the existing `bad project 'name = demo'` line (line 19) to expect `"expected a \"string\", a [list], true or false after '='"`. In the "Every key" file (line 50 on), add `lto = true` under `[profile.debug]` and `lto = false` under `[profile.release]`.
6. **Documentation** — the edits in `## Documentation Impact`.
7. Run `make && make test`. Check: all tests pass, including `test_lto.sh`, `test_settings.sh` and `test_incremental.sh`, which build the release profile.

`tests/project/test_lto.sh` (the fixture's `cove.project` is `[project]` and `name = "app"`; its program has two objects, `main.o` and `net__greet.o`):

```bash
source "$(dirname "$0")/lib.sh"

# lto_lines PROFILE: how many of the profile's two stored commands, compile and link, hold -flto=auto.
lto_lines() {
    grep -c -- ' -flto=auto' "build/$1/obj/command" || true
}

# Release compiles and links with LTO by default; debug does not.
prints "hello from greet" "$COVE" run --release
[ "$(lto_lines release)" -eq 2 ]
prints "hello from greet" "$COVE" run
[ "$(lto_lines debug)" -eq 0 ]

# Custom release cflags replace -O2 but keep LTO.
cat >>cove.project <<'END'
[profile.release]
cflags = ["-O1"]
END
"$COVE" build --release
[ "$(lto_lines release)" -eq 2 ]

# lto = false removes it, and the changed commands compile both objects again.
echo 'lto = false' >>cove.project
before=$(stamps build/release/obj)
prints "hello from greet" "$COVE" run --release
[ "$(lto_lines release)" -eq 0 ]
[ "$(comm -13 <(echo "$before") <(stamps build/release/obj) | grep -c '\.o ')" -eq 2 ]

# The debug profile may turn it on.
printf '[profile.debug]\nlto = true\n' >>cove.project
prints "hello from greet" "$COVE" run
[ "$(lto_lines debug)" -eq 2 ]
```

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Create | `tests/project/test_lto.sh` |
| Modify | `tests/project/test_project_file.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All are covered by project tests (`make test`); none needs manual checks.

| Setup | Command | Compile command | Link command |
|---|---|---|---|
| no profile keys | `cove build --release` | `… -I source -flto=auto -O2 -c …` | `… -o build/release/app -flto=auto -lm` |
| no profile keys | `cove build` | no `-flto` | no `-flto` |
| `[profile.release] cflags = ["-O1"]` | `cove build --release` | `… -flto=auto -O1 …` | `… -flto=auto …` |
| `[profile.release] lto = false` | `cove build --release` | no `-flto` | no `-flto` |
| `[profile.debug] lto = true` | `cove build` | `… -flto=auto -g -O0 …` | `… -flto=auto …` |
| any | `cove build x.cove` (single file) | no `-flto` | — |

- Changing `lto` between two builds of one profile changes `obj/command`, so every object of that profile compiles again and the program relinks.
- The reader's errors are the table under "`lto` is a bare `true` or `false`".
- With `--cflag -fno-lto`, the compile command ends in `-fno-lto` while the link keeps `-flto=auto`; the user should set `lto = false` instead (documented, not tested).

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`.
- `grep -c -- '-flto=auto' build/release/obj/command` in any project after `cove build --release` prints `2`.
- `git diff main -- src/` adds at most 30 lines of code, not counting blank lines and comments.

---

## Documentation Impact

This is a tooling change: [docs/build.md](../docs/build.md) is the reference that documents the key. The spec, tour, from-c table, README feature list and `docs/std/` do not cover build profiles and are unchanged.[^docs-scope]

- **docs/build.md, example `cove.project`** (line 58–59): under `[profile.release]`, add `lto = true                    # link-time optimization, the default; false turns it off`, aligned with the other comments.
- **docs/build.md, value sentence** (line 66): "A value is a `"string"` … or a list of strings on one line, which may end with a comma" gains "or the bare word `true` or `false`".
- **docs/build.md, key table** (lines 75–76): add the row `` | `[profile.debug]`, `[profile.release]` | `lto` (compile and link with `-flto=auto`) | `true` or `false` | `false`, `true` | `` after the two profile rows.
- **docs/build.md, after "A profile key replaces that profile's default rather than adding to it."** (line 79): a paragraph saying that `lto` is separate from `cflags`, so release `cflags` of your own keep link-time optimization; that link-time optimization lets the C compiler inline a call into another module, which compiling one C file per module otherwise prevents (about 1.85x on small cross-module functions in hot loops, with gcc 13 and clang 18), at the cost of a slower relink after a change to one module (about twice as long on a 40-module project) since the whole program is optimized again; that `lto = false` turns it off, as a C compiler without `-flto` (such as tcc) needs; that a single file never uses it.
- **docs/build.md, compile commands** (line 137): "`<cflags>` are `-flto=auto` when the profile's `lto` is on, then each package's compile flags, …" and "`<ldflags>` are `-flto=auto` when the profile's `lto` is on, then `[build] ldflags`, …".
- **docs/build.md, incremental builds** (line 149): "the compile or link command changed, as when `lto` or a flag changes: …".
- **docs/build.md, header cache key** (line 164): add "`-flto=auto` when the profile's `lto` is on" to the list of flags given to libclang.
- **docs/rationale.md, Inlining "Why"** (line 331): after "a function in another `.c` file is invisible", add ", except to link-time optimization, which a project's release build uses ([building programs](build.md#coveproject)) but a debug build and a single file do not".
- **CLAUDE.md, item 7 Driver** (line 24): after "including `[pkg.<name>]` tables" add "and each profile's boolean `lto`, which `make_cc_command` turns into `-flto=auto` before the user's flags of both commands".

---

## Potential Challenges

- **`-Wmissing-field-initializers` on designated initializers.** Name `.lto` in both `Project` initializers, as the existing ones name `.ldflags = {}`.
- **`apply_key` grows past the conventions' ~30-line split point.** Keep the `bools` checks in it beside the `strings` and `lists` checks it mirrors; it stays a flat list of lookups.[^apply-key]
- **A C compiler without LTO support** (tcc, or gcc built without the LTO plugin) fails a release build. The documented answer is `lto = false`; no detection.[^no-detect]
- **`grep -c` exits 1 when it counts 0**, which `|| true` in `lto_lines` absorbs.

---

## Critical Files

- [src/main.cpp:228-276](../src/main.cpp#L228-L276) — `make_cc_command`, the precedent for adding build flags.
- [src/project/project.cpp:76-191](../src/project/project.cpp#L76-L191) — `read_value` and `apply_key`, the precedent for value kinds and their errors.
- [src/backend/cc.cpp:239-244](../src/backend/cc.cpp#L239-L244) — `command_stamp`, why a changed key rebuilds.
- [tests/project/test_pkg_config.sh:32-33](../tests/project/test_pkg_config.sh#L32-L33) — precedent for checking flags in `build/<profile>/obj/command`.
- [tests/project/lib.sh](../tests/project/lib.sh) — `prints`, `fails`, `stamps`.

---

## Non-Goals

- **A command-line override** (`--no-lto`, `--lto`): not requested; `lto = false` in `cove.project` and the user's own `-flto…` flags cover it.
- **LTO for single files**: they have no profiles and `--release` is rejected for them.
- **A unity (single-file) build mode**: rejected by the user.
- **Detecting whether the C compiler supports `-flto`**: `-flto=auto` works on gcc 13 and clang 18; any other compiler opts out with `lto = false`.
- **General TOML booleans or other value kinds** for other keys: only `lto` takes a boolean.

---

## Notes

[^measured]: Measured on a Cove project with small cross-module functions in hot loops: `-flto` gave 1.84–1.87x with gcc 13 and clang 18, the same as marking the functions `inline`. Full-build time was about unchanged; a one-module rebuild of a 40-module synthetic project took 0.79 s instead of 0.37 s, since the link re-optimizes the whole program.

[^order]: Placing the flag after the `-I` options keeps the include list together in the printed command and in docs/build.md. Placing it before the user flags, rather than after them, lets a user refine it (`-flto=thin`, `-flto=8`) without turning `lto` off; gcc and clang both take the last `-flto` option.

[^bool-reader]: The user chose the spelling `lto = true` / `lto = false`. Reading bare `true`/`false` in `read_value` costs about eight lines and keeps the reader a TOML subset. A quoted `lto = "true"` would need no reader change but is not TOML's boolean and was not the user's spelling. `Value::is_bool` only marks the kind; the word itself stays the value's one item, as a string's text does, so `Value` needs no separate field for the boolean's value.

[^libclang]: Checked with `c-index-test-18 -test-load-source local t.c -std=c2x -flto=auto -Werror`: no diagnostic. Adding the flag after `generate_c` instead would keep it out of libclang and the cache key, but would split flag assembly between two functions; a one-time header re-read after changing `lto` is cheap.

[^docs-scope]: CLAUDE.md asks a feature change to update the spec, tour, rationale, from-c table, README feature list and std pages "where they cover it". Only the rationale's Inlining section says a function in another `.c` file is invisible to the compiler, which LTO now qualifies; the other documents do not mention profiles or release builds (README line 92 is about installing the compiler itself).

[^apply-key]: Splitting `apply_key` into one function per value kind would add lines and separate the three maps that together say which keys exist. The added checks repeat the existing `strings` shape line for line.

[^no-detect]: The brief reports that `-flto=auto` was checked to compile and link without warnings on gcc 13 and clang 18, the compilers Cove targets (C23 `auto` and `typeof_unqual` already need gcc 13 or clang 18).

---

## Implementation Notes

- **One more reader test.** Step 5 lists four new `bad` lines; `tests/project/test_project_file.sh` also has `bad profile.release 'lto = truex' "unexpected text after the value"`, so that every row of the reader's error table under "`lto` is a bare `true` or `false`" is pinned by a test (`lto = yes` is covered by the changed `name = demo` line, which gives the same message).
- **Size.** `src/` gains 28 lines of code and loses 4, within the budget of 30.
- **Audit round 1: the flag's place is tested.** The plan's test script counted the lines of `obj/command` that hold `-flto=auto`, so a flag after the user flags would still pass. `test_lto.sh` now also checks that the compile command reads `-I source -flto=auto -O2` (and `-flto=auto -O1` with release `cflags` of the user's) and that the link command reads `-flto=auto -lm`. Audit round 2 found that the fixture has no link flags, so that last check could not tell the flag's insertion at the front from one at the end; the `-O1` step now also sets `[build] ldflags` and the profile's `ldflags`, and the test checks `-flto=auto -L. -Lsource -lm` (a `push_back` in place of the insertion fails it). The rule it pins is that `-flto=auto` comes right after the `-I` options in the compile command, before the user's cflags, and first in the link flags, before the user's ldflags. Only `make_cc_command` assembles those commands, and nothing reads their order, so the change is to the test alone.
