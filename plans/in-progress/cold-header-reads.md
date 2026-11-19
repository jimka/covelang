# Cold C Header Reads — Implementation Plan

## Overview

Two changes make `cove` read C headers through libclang less often and a little faster when it must:

1. `cove run file.cove` keeps its header cache across runs, in `$XDG_CACHE_HOME/cove/run/<digest>.cache`. Today the cache is lost on every run. `cove run` builds in a new temporary directory each time, so its cache file is deleted with that directory, and the key would not match anyway: the key holds libclang's flags, and `-I <temporary C dir>` is one of them.[^run-temp]
2. The second libclang parse of each header context, the macro-probe parse, gets no probe for a predefined or command-line macro (`__GNUC__`, `-DNAME`). Such a macro has no file, so its type is never used. A context has about 390 of them, so the probe parse of a small context costs about half as much.

The first change lives in `src/main.cpp` (`build_and_run` and a new `run_cache_path`) and in [read_c_headers](src/sema/c_headers.h#L55), which takes the cache path as a parameter. The second is a few lines in [visit_macro_name](src/sema/c_headers.cpp#L150). Project builds and single-file `emit` and `build` keep their cache where it is now, `<c dir>/cove-c-headers.cache`. Visibility, the cache key and the per-file digests work as before. The only key change is that the generated C's own directory is left out of the flags it records.

Measured on current main (release build, gcc 13.3, details in [Addendum: Measurements](#addendum-measurements)):

| Command | Program | Before | After |
|---|---|---|---|
| `cove run`, second and later runs | `import std::libc;` | 111 ms | 74 ms |
| `cove run`, second and later runs | all 12 `std::libc::<topic>` | 362 ms | 252 ms |
| `cove emit`, cache cold | `import std::libc;` | 56 ms | 53.5 ms |
| `cove emit`, cache cold | all 12 `std::libc::<topic>` | 117 ms | 97 ms |
| `cove emit`, cache warm | either | 19–20 ms | unchanged |

**Budget: at most 55 lines added to `src/`, counting comments and blank lines (about 25 lines of code), and no new source file.** The lasting `cove run` cache gives most of the benefit. The probe change costs about five lines and changes no result. Sharing libclang work across modules is out of scope: measured, it gives nothing or changes semantics (see `## Non-Goals`).

---

## Decisions Made by the User

1. `cove run` keeps its cache in `$XDG_CACHE_HOME/cove/run/` (default `~/.cache/cove/run/`), one file per source path (2026-11-19).
2. Single-file `emit` and `build` keep their cache where it is, in the output directory (2026-11-19, the recommendation).
3. No cleanup of old run-cache files; document that deleting the cache directory is safe (2026-11-19).

## Architecture Decisions

### `cove run` keeps its cache under `$XDG_CACHE_HOME/cove/run/`

`build_and_run` passes `run_cache_path(opts.entry)` to the build. That path is `<cache home>/cove/run/<text_digest of the entry's absolute, lexically normal path>.cache`. The cache home is `$XDG_CACHE_HOME` when it is set and absolute, else `$HOME/.cache` when `HOME` is set and not empty.[^xdg] Without either, the path is empty, and the cache stays in the temporary C directory, as today.

| Environment | Cache file of `cove run /src/a/main.cove` |
|---|---|
| `XDG_CACHE_HOME=/c` | `/c/cove/run/<digest of /src/a/main.cove>.cache` |
| `XDG_CACHE_HOME=rel`, `HOME=/h` | `/h/.cache/cove/run/<digest>.cache` (a relative value is ignored) |
| `XDG_CACHE_HOME` unset, `HOME=/h` | `/h/.cache/cove/run/<digest>.cache` |
| neither set | `<temporary dir>/cove-out/cove-c-headers.cache`, deleted after the run |

One file per source file, named after its path, and not after the key: old files are replaced rather than piling up whenever cove or a header changes.[^per-entry] The precedent for a directory taken from the environment is [library_dirs](src/modules/module_graph.cpp#L365), which reads `COVE_PATH` and `COVE_HOME` with `std::getenv` and makes the paths absolute. The cache file's format, key and checks are those of [c-header-cache.md](plans/implemented/c-header-cache.md), unchanged.

### `read_c_headers` takes the cache path; empty means the C directory

`read_c_headers(program, cflags, c_dir, cache_path)` writes and reads `cache_path`, or `<c_dir>/cove-c-headers.cache` when `cache_path` is empty. `generate_c` and `build` in `src/main.cpp` pass the path through. Only `build_and_run` passes a non-empty one. `build_project` and the single-file `emit` and `build` pass `""`, so their cache stays beside the generated C, where `docs/build.md` and `cove clean` expect it.[^single-file-dir]

### The generated C's directory is left out of the cache key

`HeaderReader::cache_key` writes an empty part in place of each flag equal to `c_dir`, the value after the `-I` that `make_cc_command` puts first. With this rule, a `cove run` in `/tmp/cove-run-AbC123/` and the next one in `/tmp/cove-run-XyZ789/` get the same key. Every other flag stays in the key. Leaving the directory out cannot let a stale cache through.[^c-dir-key]

### A cache directory that cannot be created turns the cache off

`HeaderReader::save_cache` returns true without writing when `create_directories` of the cache file's directory fails. A `cove run` with `HOME=/` (common for a non-root user in a container) then works as today, without a cache. A failed write in a directory that exists is still reported as "cannot write", as it is now.[^mkdir-off]

### No probe for a macro without a file

`visit_macro_name` skips a macro whose expansion location has no file. A predefined macro, a command-line `-D` and a built-in macro have none. `read_declaration` looks a macro's file up in `_lines_of` or `_private_lines_of`, and neither map has a null key. A macro without a file therefore always goes to `program.c_macros`, and its type is never read. The probes of the other macros are unchanged, so every recorded type stays the same.[^probe-exact]

---

## Public API

`src/sema/c_headers.h`:

```cpp
/**
 * … What was read is kept in `cache_path`, or in `cove-c-headers.cache` in `c_dir`, which the next run reads instead
 * of the headers when nothing it depends on changed. …
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros.
 * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does.
 * @param cache_path - the cache file; empty for `cove-c-headers.cache` in `c_dir`.
 * @returns …(unchanged)
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir,
                    const std::string &cache_path);
```

---

## Internal Structure

`run_cache_path`, in the anonymous namespace of `src/main.cpp`, just before `build_and_run`:

```cpp
/**
 * Where `cove run` keeps the C header cache of `entry`, as it builds in a new temporary directory each time:
 * `<cache home>/cove/run/<digest of entry's absolute path>.cache`, the cache home being `$XDG_CACHE_HOME` if it is
 * absolute, else `$HOME/.cache`, as the XDG base directory rules say.
 *
 * @returns the path, or "" without either variable, which keeps the cache in the temporary C directory.
 */
std::string run_cache_path(const std::string &entry) {
    const char *xdg = std::getenv("XDG_CACHE_HOME");
    const char *home = std::getenv("HOME");
    fs::path base = xdg != nullptr && fs::path(xdg).is_absolute() ? fs::path(xdg)
                    : home != nullptr && *home != '\0'             ? fs::path(home) / ".cache"
                                                                   : fs::path();
    std::error_code ec;
    fs::path source = fs::absolute(entry, ec).lexically_normal();

    if (base.empty() || ec) {
        return "";
    }

    return (base / "cove" / "run" / (cove::text_digest(source.string()) + ".cache")).string();
}
```

`HeaderReader::cache_key`, replacing `parts.insert(parts.end(), _args.begin(), _args.end());` at [c_headers.cpp:724](src/sema/c_headers.cpp#L724):

```cpp
    // The generated C's directory is left out: `cove run` builds in a new one each time, and nothing has been written
    // there when the headers are read.
    for (const char *arg : _args) {
        parts.emplace_back(arg == _c_dir ? "" : arg);
    }
```

`visit_macro_name` at [c_headers.cpp:150](src/sema/c_headers.cpp#L150):

```cpp
/**
 * `clang_visitChildren`'s callback: append each object-like macro a file defines to the `std::vector<std::string>` in
 * `names`. A predefined or command-line macro has no file, so read_declaration never uses its type, and it gets no
 * probe.
 */
CXChildVisitResult visit_macro_name(CXCursor cursor, CXCursor /*parent*/, CXClientData names) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    if (clang_getCursorKind(cursor) == CXCursor_MacroDefinition && clang_Cursor_isMacroFunctionLike(cursor) == 0 &&
        clang_Cursor_isMacroBuiltin(cursor) == 0 && file != nullptr) {
        static_cast<std::vector<std::string> *>(names)->push_back(take(clang_getCursorSpelling(cursor)));
    }

    return CXChildVisit_Continue;
}
```

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.h`**: add the `cache_path` parameter to `read_c_headers` ([line 55](src/sema/c_headers.h#L55)) and update its comment as in `## Public API`: lines 45–46 say the cache is kept in `cache_path`, or in `cove-c-headers.cache` in `c_dir`, and a new `@param cache_path` line follows `@param c_dir`.
   Check: `grep -n "cache_path" src/sema/c_headers.h` shows the parameter and its `@param`.

2. **`src/sema/c_headers.cpp`, `HeaderReader`**:
   - The constructor ([line 70](src/sema/c_headers.cpp#L70)) takes `const std::string &cache_path` after `c_dir`. It initializes `_cache_path(cache_path.empty() ? c_dir + "/" + CACHE_FILE : cache_path)` and a new member `_c_dir(c_dir)`. Its comment adds: "and keep the cache in `cache_path`, or in the C directory when it is empty".
   - Declare `std::string _c_dir;  // the generated C's directory, left out of the cache key (cache_key)` after `_cache_path` ([line 112](src/sema/c_headers.cpp#L112)).
   - `read_c_headers` ([line 961](src/sema/c_headers.cpp#L961)) takes `cache_path` and passes it to the constructor.
   Check: `grep -n "HeaderReader reader(" src/sema/c_headers.cpp` shows four arguments.

3. **`HeaderReader::cache_key`** ([line 724](src/sema/c_headers.cpp#L724)): replace the insertion of `_args` with the loop in `## Internal Structure`. Add to the function's comment ([line 709](src/sema/c_headers.cpp#L709)): "libclang's flags without the generated C's directory".
   Check: `grep -n "_c_dir" src/sema/c_headers.cpp` shows the member, its initializer and the comparison.

4. **`HeaderReader::save_cache`** ([line 910](src/sema/c_headers.cpp#L910)): after `create_directories(…, ec)`, add a blank line, the comment `// The cache only saves time, so a directory that cannot be made, as under a HOME of /, turns it off.` and `if (ec) { return true; }` (braced, on separate lines). The rest of the function is unchanged.

5. **`visit_macro_name`** ([line 150](src/sema/c_headers.cpp#L150)): replace it with the version in `## Internal Structure`. Update the probe wording in two comments: in the class comment of `HeaderReader` ([line 65](src/sema/c_headers.cpp#L65)), "with a probe per object-like macro" becomes "with a probe per object-like macro a file defines". In the comment of `type_macros` ([line 306](src/sema/c_headers.cpp#L306)), "with a probe per macro after it" becomes "with a probe per macro a file defines after it".
   Check: build `cove`, then `cove emit` a program that imports `std::libc` with the old and the new binary into two directories. `diff -r -x cove-c-headers.cache` of the two prints nothing.

6. **`src/main.cpp`**:
   - Add `#include "support/source.h"` after `#include "support/diag.h"` ([line 18](src/main.cpp#L18)), for `text_digest`.
   - `generate_c` ([line 282](src/main.cpp#L282)) takes `const std::string &cache_path` after `c_dir` and passes it to `read_c_headers`. Its comment gets `@param cache_path - the C header cache file; empty for the one in c_dir.`
   - `build` ([line 311](src/main.cpp#L311)) takes `const std::string &cache_path` after `out_dir` and passes it to `generate_c`. Its comment becomes "Generate C into `out_dir`, with the C header cache in `cache_path` (empty for the one in `out_dir`), and, if `exe` is not empty, compile it."
   - `build_project` ([line 365](src/main.cpp#L365)) passes `""` to `generate_c`; `run_program`'s single-file `build` call ([line 439](src/main.cpp#L439)) passes `""`.
   - Add `run_cache_path` from `## Internal Structure` before `build_and_run` ([line 331](src/main.cpp#L331)). `build_and_run` calls `build(opts, program, (dir / SINGLE_FILE_C_DIR).string(), run_cache_path(opts.entry), exe)` ([line 345](src/main.cpp#L345)).
   - In the help text's `environment:` list, add after the `COVE_HOME` line ([line 50](src/main.cpp#L50)): `  XDG_CACHE_HOME  where 'cove run' on a file keeps its C header cache (default: ~/.cache)`. Indent the descriptions of `COVE_PATH`, `COVE_HOME` and `PKG_CONFIG` to the new entry's column, so the list stays aligned.
   Check: `grep -n "generate_c(\|build(opts" src/main.cpp` shows every call with the new argument.

7. **`tests/run.sh`**: after `trap 'rm -rf "$TMP"' EXIT` ([line 19](tests/run.sh#L19)), add the comment `# cove run keeps its header cache under XDG_CACHE_HOME; the tests must not read or fill the developer's.` and `export XDG_CACHE_HOME="$TMP/cache"`.
   Check: `make test`, then `ls ~/.cache/cove` shows nothing new (compare with a listing taken before).

8. **`tests/project/test_c_header_cache.sh`**: append the section below, which pins the cases of `## Expected Behaviour` that a script can check. It reuses the file's `warns` and `stamp` helpers; `stamp` reads `$cache` when called.

   ```bash
   # `cove run` on a file keeps its cache in $XDG_CACHE_HOME/cove/run, one file per source file, although each run
   # builds in a new temporary directory: the second run reads it and leaves it alone.
   mkdir solo solo2
   printf '[[nodiscard]] static inline int solo_get(void) { return 0; }\n' >solo/solo.h
   printf 'import c "solo.h";\nint main() { solo_get(); return 0; }\n' >solo/main.cove
   cp solo/solo.h solo/main.cove solo2/
   export XDG_CACHE_HOME=$PWD/xdg
   test "$(warns solo_get "$COVE" run solo/main.cove)" = yes
   test "$(find xdg/cove/run -name '*.cache' | wc -l)" = 1
   cache=$(find xdg/cove/run -name '*.cache')
   before=$(stamp)
   test "$(warns solo_get "$COVE" run solo/main.cove)" = yes
   test "$(stamp)" = "$before"

   # An edit of the header is seen, and another file gets a cache of its own.
   printf 'static inline int solo_get(void) { return 0; }\n' >solo/solo.h
   test "$(warns solo_get "$COVE" run solo/main.cove)" = no
   test "$(warns solo_get "$COVE" run solo2/main.cove)" = yes
   test "$(find xdg/cove/run -name '*.cache' | wc -l)" = 2

   # A relative XDG_CACHE_HOME is ignored for $HOME/.cache, and a home where no directory can be made means no cache.
   XDG_CACHE_HOME=rel HOME=$PWD/home "$COVE" run solo/main.cove
   test ! -e rel
   test "$(find home/.cache/cove/run -name '*.cache' | wc -l)" = 1
   err=$(env -u XDG_CACHE_HOME HOME=/dev/null "$COVE" run solo/main.cove 2>&1 >/dev/null)
   [[ $err != *"cannot write"* ]]
   ```

   Check: `make test` passes. Run the section once with main's `cove` as `$COVE`: it must fail at the second `test "$(stamp)" = "$before"`, because each of main's runs has another key. That failure shows the section pins the fix.

9. **`docs/build.md`**, section "The C header cache" ([line 153](docs/build.md#L153)):
   - In the second bullet ([line 158](docs/build.md#L158)), "every `-I`" becomes "every `-I` but the generated C's directory".
   - In [line 162](docs/build.md#L162), replace "`cove run file.cove` generates its C in a temporary directory, so it reads the headers every time, and two files that share `cove-out/` replace each other's cache." with: "`cove run file.cove` generates its C in a new temporary directory, so it keeps the cache in `$XDG_CACHE_HOME/cove/run/` instead, or in `~/.cache/cove/run/` when `XDG_CACHE_HOME` is unset or not absolute: one file per source file, named by a digest of its absolute path. Nothing removes these files; deleting the directory is always safe. When that directory cannot be created, as with a `HOME` of `/`, `cove run` reads the headers every time. Two files that share `cove-out/` replace each other's cache."
   - In the first paragraph of the section ([line 155](docs/build.md#L155)), after "`cove-out/` or `-d DIR` for a single file", add "; see below for `cove run`".

10. **`CLAUDE.md`**, architecture item 6:
    - "is kept in `<c dir>/cove-c-headers.cache`;" becomes "is kept in `<c dir>/cove-c-headers.cache` (for `cove run` on a file, in `$XDG_CACHE_HOME/cove/run/`, named by a digest of the file's path, `run_cache_path` in `src/main.cpp`);".
    - "libclang's flags," in the key's list becomes "libclang's flags without the C directory,".
    - "with a probe per object-like macro after the headers" becomes "with a probe per object-like macro that a file defines (not a predefined or command-line one) after the headers".

11. **`lib/std/README.md`** ([line 43](lib/std/README.md#L43)): re-measure with the new release build, `cove emit` with the cache removed before each run, and replace "about 14 ms for `std::libc::io`, 87 ms for all twelve, against 35 ms for `std::libc`" with the new figures. The method is that of the old figures: the header-reading time, cold emit minus warm emit. Add after that sentence: "`cove run` keeps the cache across runs."

12. **`NOTES.md`**, `## Decisions`: after the bullet "libclang's saved ASTs are no cache" ([line 121](NOTES.md#L121)), add: "**Cold header reads are not shared across modules.** Parsing the twelve `std::libc::<topic>` contexts in twelve threads took 120–126 ms against 83–85 ms one after the other, and reparsing a context with a precompiled preamble saved 1–2 ms of 11 ms, so each context is still parsed on its own (cold-header-reads.md). One translation unit for every module would change what a header declares and which header brings a file, so it was not tried."

13. **Build and test**: `make`, which runs clang-tidy as an error gate, then `make test`, then the checks in `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/main.cpp` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |
| Modify | `lib/std/README.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

1. `cove run solo/main.cove` twice, with `XDG_CACHE_HOME=$PWD/xdg`: the first run reads the headers and writes one file in `xdg/cove/run/`. The second reads that file, leaves it untouched and gives the same diagnostics (the `[[nodiscard]]` warning). Script-testable.
2. After an edit of a header the file includes, the next `cove run` sees the edit (the warning goes away) and rewrites the cache. Script-testable.
3. Two source files with the same content in different directories get two cache files. Script-testable.
4. `XDG_CACHE_HOME=rel` is ignored: the cache goes to `$HOME/.cache/cove/run/`, and no `rel` directory is created. Script-testable.
5. `HOME=/dev/null` with `XDG_CACHE_HOME` unset: `cove run` succeeds, prints no "cannot write", and keeps no cache. Script-testable.
6. Neither variable set: `cove run` works as today, with its cache in the temporary directory. Manual: `env -u XDG_CACHE_HOME -u HOME cove run f.cove`.
7. Project builds and single-file `emit` and `build` keep the cache in `<c dir>/cove-c-headers.cache`, with the same behaviour as today. The existing sections of `test_c_header_cache.sh` pass unchanged. Script-testable.
8. Without probes for macros that have no file, every recorded name has the same type as before. The generated C is byte-identical to the old binary's, and a command-line macro used as a member (`-Dmemb=a`, existing test) is still left to C. Script-testable through the existing suite; the byte comparison is manual (step 5).
9. Two `cove run`s of the same file at once both succeed. If their cache writes interleave, the cache's digest line makes the next run ignore the file and write it again.[^concurrent] Manual.

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`.
- `grep -n "read_c_headers(" src/` shows the definition and one call, each with four arguments.
- `git diff --stat main -- src/` shows at most 55 inserted lines.
- `ls ~/.cache/cove/run 2>/dev/null | wc -l` is the same before and after `make test`.
- Manual benchmark, with the programs of the addendum and a release build: `cove run` of the `std::libc` program, second and later runs, is about 74 ms (before: 111 ms); `cove emit` of the twelve-topic program with no cache is about 97 ms (before: 117 ms).
- Manual: for the `std::libc` and twelve-topic programs, `cove emit` with main's binary and with the new one, then `diff -r -x cove-c-headers.cache` of the two outputs prints nothing.

---

## Documentation Impact

- `docs/build.md`, "The C header cache": the `cove run` cache location, the key without the C directory, and what happens when the directory cannot be made (step 9).
- `cove help`: the `XDG_CACHE_HOME` line (step 6).
- `CLAUDE.md` architecture item 6 (step 10), `lib/std/README.md` cost figures (step 11) and `NOTES.md` decisions (step 12).
- `docs/spec.md` does not mention the cache and is unchanged.

---

## Potential Challenges

- **`arg == _c_dir` compares a `const char *` with a `std::string`**: that uses `std::string`'s `operator==`, which compares contents; do not compare pointers.
- **The new test section exports `XDG_CACHE_HOME`**: keep it at the end of `test_c_header_cache.sh`, so the earlier project sections run as before.
- **`fs::absolute` can fail**: use the `std::error_code` overload as shown, and return `""` on failure, which keeps today's behaviour.
- **clang-tidy may flag the nested conditional in `run_cache_path`**: if it does, split it into an `if`/`else if` assigning `base`, without changing the rule.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader`, `cache_key` (line 713), `load_cache` (line 741), `save_cache` (line 894), `visit_macro_name` (line 150), `read_declaration` (line 227), `type_macros` (line 309).
- [src/main.cpp](src/main.cpp): `make_cc_command` (line 237, which puts `-I <c dir>` first), `generate_c` (line 282), `build` (line 311), `build_and_run` (line 332).
- [src/modules/module_graph.cpp:365](src/modules/module_graph.cpp#L365): `library_dirs`, the precedent for reading a directory from the environment.
- [plans/implemented/c-header-cache.md](plans/implemented/c-header-cache.md): the cache's key, format and checks, which this plan keeps.
- [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh): the helpers and style of the new test section.
- [docs/build.md](docs/build.md), section "The C header cache".

---

## Non-Goals

- **Sharing libclang work across modules.** Threads were slower, a precompiled preamble saved 1–2 ms per context, and one translation unit for every module would change what each module sees.[^shared]
- **Folding the probe parse into the first parse.** The probes need the macro names, which only the first parse gives, and a preamble reparse is not meaningfully cheaper (addendum).
- **A cache entry per header context**, so that editing one header re-reads only the contexts that include it. It helps a cache that changed, not a cold one, and it is the separate gap already listed in `NOTES.md`.
- **Moving the cache of single-file `emit` and `build` to `$XDG_CACHE_HOME`.** Their cache already lasts in `cove-out/` or `-d DIR`.[^single-file-dir]
- **Removing old files from `~/.cache/cove/run/`.** There is one file per source file ever run, about 100–150 KB for a `std::libc` program. Deleting the directory is always safe, and `docs/build.md` says so.
- **Probing fewer macros under strict visibility**, such as those of public files a header reaches, which strict visibility does not record. It needs `read_declaration`'s lookup in the callback for a gain only in source-root modules.
- **The C compile of `cove run`**, now most of its time (252 ms of the twelve-topic run). Its empty topic objects are the subject of `plans/skip-empty-modules.md`.

---

## Addendum: Measurements

Setup: release build of main at `5d2a8d2` (clang++ 18, libclang 18), gcc 13.3 as the C compiler, WSL2 on 10 cores. Each figure is the median of 15–21 runs. Programs: `none` has no import, `libc` has `import std::libc;`, `topics` imports all twelve `std::libc::<topic>` modules; each prints with `printf`. The "after" figures come from a prototype of this plan built in a scratch copy of the tree.

| Command | none | libc | topics |
|---|---|---|---|
| `cove emit`, no cache (before) | 15.5 ms | 56–61 ms | 117–130 ms |
| `cove emit`, cache warm | 14.5 ms | 19.4 ms | 20.5 ms |
| `cove emit`, no cache, without probes for fileless macros | | 53.5 ms | 97.0 ms |
| `cove run` (before: always cold) | 39–48 ms | 111–119 ms | 349–362 ms |
| `cove run`, cache in `$XDG_CACHE_HOME`, second run | 39.9 ms | 73.9 ms | 252.5 ms |
| `cove run`, first run, without fileless probes | 39.5 ms | 108.2 ms | 328.8 ms |
| `cove build -d`, cache warm (before) | 45 ms | 72.5 ms | 254 ms |

`cove run` with a warm cache matches a warm `cove build`, so the run cache removes the whole header-read cost. The rest of `cove run` is the C compile and the program itself.

libclang alone, from a small C program that does what `HeaderReader::parse` does:

| Context | First parse | Probe parse | Probes | Probe parse, fileless macros skipped | Second parse, no probes |
|---|---|---|---|---|---|
| all 14 `std::libc` headers | 13.4 ms | 17.5 ms | 1568 | 15.5 ms (1180 probes) | 10.7 ms |
| `stdio.h` | 5.2 ms | 5.3 ms | 592 | 3.8–5.1 ms (204) | 3.1 ms |
| `assert.h` | 3.6 ms | 4.4 ms | 464 | 2.4 ms (76) | 1.8 ms |
| empty file | 3.0 ms | | | | 1.2 ms |

A parse costs about 1.4 ms however small its context, and the first of a process about 3 ms. For the twelve topics, this fixed cost and the predefined-macro probes are most of the cold time, which is why skipping those probes saves 20 ms there and only 2.4 ms for `std::libc`.

Rejected ways of sharing work:

- **Twelve threads**, one topic context each with its own `CXIndex`: 120–126 ms, against 83–85 ms one after the other.
- **A precompiled preamble** (`CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_CreatePreambleOnFirstParse`, then `clang_reparseTranslationUnit` with the probes appended): the reparse took 9–10 ms against 11 ms for a fresh parse of all of `std::libc`, and the first parse did not get cheaper. This matches the note in `NOTES.md` that a saved AST costs about 80 % of a parse to visit.
- **One translation unit for every module** was not measured: it changes semantics.[^shared]

For the probe change, the prototype's cache for `libc` and `topics` held the same tags, members, names and types as main's once type indexes were resolved (3038 and 4700 entries), and the test suite passed (225 tests).

---

## Implementation Notes

- **Size, accepted by the user on 2026-11-19.** `git diff --shortstat main -- src` shows 59 inserted and 15 deleted lines (net +44) against the budget of 55 inserted lines; code lines alone (no comments or blank lines) are +27 / −7, net +20, against "about 25". The first implementation followed the plan's Public API and inserted 88 lines (code +45 / −17): threading `cache_path` through `read_c_headers`, `HeaderReader`, `generate_c` and `build` rewrote every signature and call on the way. After the audit, the user asked to simplify first and then accept what remains, which is still 4 lines over the budget, all comments and blank lines.
- **`Program::c_header_cache` instead of a `cache_path` parameter** (deviation from `## Public API` and steps 1, 2 and 6, to simplify). `build_and_run` sets the field to `run_cache_path(opts.entry)` before it builds, and `HeaderReader`'s constructor uses it when it is not empty, else `<c_dir>/cove-c-headers.cache`. The precedent is `Program::strict_c_visibility`, which the driver also sets and `read_c_headers` reads. So `read_c_headers`, `generate_c`, `build`, `build_project` and `run_program` keep their signatures and calls. Invariant: only `build_and_run` sets the field, and a `Program` lives for one command, so project builds and single-file `emit` and `build` still keep the cache beside the C.
- **`run_cache_path`** (to simplify, and the user's decision on a relative `HOME`). It tries `XDG_CACHE_HOME`, then `HOME` followed by `.cache`, in one loop, and takes each only if it is absolute: a relative or empty `HOME` now leaves the cache in the temporary directory, as a relative `XDG_CACHE_HOME` is ignored. It calls `fs::absolute` without an error code, as `library_dirs` does; it throws only when the current directory is gone, in which case `load_program` has already failed for a relative entry.
- **`save_cache`** returns `ec || write_file(…)` instead of an `if (ec)` block: the same rule in fewer lines. Kept as the plan's footnote `[^mkdir-off]` decided: a cache directory that exists but cannot be written still fails `cove run` with "cannot write", and `docs/build.md` now says so.
- **`visit_macro_name` no longer tests `clang_Cursor_isMacroBuiltin`** (the user's decision, after the audit found it redundant): a built-in macro has no file either. With main's binary and this branch, for the `std::libc` and twelve-topic programs under strict and transitive visibility with `--cflag -DFOO=3`, and for a header that redefines `__SIZE_MAX__` and wraps `__LINE__` and `FOO` in macros, the generated C was identical under `diff -r -x cove-c-headers.cache`. The caches held the same entries once tag and type indexes were resolved (3040, 4713 and about 5050 entries).
- **The `cache_key` comment** now says why leaving the C directory out of the key is safe for each case: for `cove run`, no header is found in the C directory before the C is written, and every other cache lives inside that directory.
- **Known gap, not fixed: spelling the path differently changes the key.** `cove run p/main.cove` and `cove run main.cove` inside `p/` share one cache file (the absolute path), but the key holds the source root as spelled (`-I p`, `-I .`), so alternating spellings read the headers again each time. A stale cache is never read. Making the source root absolute in `load_program` would fix it, but it changes visible output: libclang's errors in a header found through that `-I` would print an absolute path (`tests/errors/c_header_syntax` prints `./bad.h:2:20`). The user asked for that fix only if nothing visible changed, so the gap is recorded in `docs/build.md` and `CLAUDE.md`.
- **Tests.** After the header edit, the section now checks that the cache was rewritten (`test "$(stamp)" != "$before"`) and that a relative `HOME` creates nothing. The `HOME=/dev/null` run must succeed with nothing on stderr; with the `ec ||` removed from `save_cache`, it fails at that line (checked).
- **Step 8's check against main.** With main's `cove`, the new section fails earlier than the plan predicted, at `test "$(find xdg/cove/run -name '*.cache' | wc -l)" = 1`: main never writes under `$XDG_CACHE_HOME`, so there is no cache file to stamp. It still fails, so the section pins the fix.
- **Measurements** (release builds of main and of this branch, run back to back while other builds shared the machine, medians of 15–21 runs, repeated after the simplification with the same results within noise). Header-reading time, cold `cove emit` minus warm: `std::libc::io` 14.5 → 13 ms, `std::libc` 38–39 → 37–39 ms, all twelve topics 100 → 78–80 ms. `lib/std/README.md`, `docs/build.md` and `CLAUDE.md` now give 13, 78 and about 37 ms. `cove run`, second and later runs: `std::libc` 114 → 76 ms, all twelve topics 363–369 → 266–269 ms.
- **Manual checks.** `env -u XDG_CACHE_HOME -u HOME cove run` works and writes nothing under `~/.cache` (expected behaviour 6). Two `cove run`s of the twelve-topic program at once, three times over, all succeeded and left one cache file, which the next run used (expected behaviour 9).

---

## Notes

[^run-temp]: `build_and_run` ([main.cpp:332](src/main.cpp#L332)) makes a directory with `mkdtemp`, builds in `<dir>/cove-out` and removes the directory afterwards. `make_cc_command` puts `-I <c dir>` among the C compiler's flags, which libclang gets too, and `HeaderReader::cache_key` hashes every flag. Two runs therefore never share a key, even if the cache file survived. `docs/build.md` already says "`cove run file.cove` generates its C in a temporary directory, so it reads the headers every time".

[^xdg]: The XDG base directory rules say a relative `XDG_CACHE_HOME` is invalid and must be ignored, and that the default is `$HOME/.cache`. Putting the cache beside the source file was the other option the brief named. It was not chosen because `cove run` would then write into the source directory, which it does not do today.

[^per-entry]: Naming the file by the key instead would let two programs with the same headers and flags share one file. But a new cove build changes the key, so a compiler developer would get a new file per program on every rebuild, and nothing would ever replace the old ones. Naming by the entry path keeps one file per program. The key inside the file still decides whether it is used, so a file written for other flags is read, found stale and rewritten.

[^c-dir-key]: A project and a single-file `emit` or `build` keep the cache inside the C directory itself, so they only ever read a cache written with the same C directory, and for them nothing changes. For `cove run`, the C directory does not exist yet when the headers are read: `build_and_run` creates only its parent, and `emit_program` writes the C after `read_c_headers`. So no header can be found there. A header found somewhere else is listed in the cache with the digest of its content, as before. The remaining risk is the documented gap of a header that would now be found where none was before.

[^single-file-dir]: Single-file `emit` and `build` write to `cove-out/` or `-d DIR`, which persists, so their cache already lasts. Moving it would leave a user's `rm -rf cove-out` without effect on the cache, change what `docs/build.md` documents, and make every `cove emit` of `tests/run.sh` write to the cache directory. Two files sharing `cove-out/` still replace each other's cache, as documented.

[^mkdir-off]: `docker run --user 1000` with no home gives `HOME=/`, where `/.cache` cannot be created. Today a `cove run` there works without a cache; without this rule, `write_file` would report "cannot write" and the run would fail. For a project, a C directory that cannot be created now skips the cache silently, but `emit_program` fails on it right after with its own error, so the outcome is unchanged. A write that fails in a directory that exists (a full disk, a read-only `~/.cache`) is still an error, because `write_file` reports it; making that silent too would need a second write function for a rare case.

[^probe-exact]: `read_declaration` ([c_headers.cpp:227](src/sema/c_headers.cpp#L227)) gets a macro's file with `clang_getExpansionLocation`, the same call the new filter uses. `visit_inclusion` fills `_lines_of` only with files from `clang_getInclusions` (depth above 0), and `attribute_files_strictly` fills `_private_lines_of` from `#include` directives, so no null file is ever a key. A macro without a file therefore reaches the `c_macros` branch, which ignores `_macro_types`. Each probe is a separate declaration, so removing some changes no other probe's result. The removed probes all come first, since predefined and command-line macros are defined before any file is read.

[^concurrent]: `write_file` truncates and rewrites the file in place, so two runs writing at once can interleave. `load_cache` rejects a file whose first line is not the digest of the rest, so a mixed or half-written file is read as a miss, and the run that finds it reads the headers and writes the file again.

[^shared]: In one translation unit for every module, a module's context would follow other modules' headers that are not below it. Their macros change which `#if` branches of its headers are taken. With transitive visibility, a file that an unrelated module's header included first would no longer be attributed to this module's header line. Macro probes would see the macros of every header, not only those of the context. And a header that fails only after another one would stop builds that work today. Spec 2.2, 2.4 and 2.5 define visibility per module context, so this design cannot keep them without re-creating each context's preprocessor state.
