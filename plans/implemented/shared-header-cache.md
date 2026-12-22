# Shared C Header Cache — Implementation Plan

## Overview

What libclang read from a module's C file is kept today in `cove-c-headers.cache`, one file in each directory of generated C, and libclang's answers to questions in `cove-c-macros.cache` beside it ([src/sema/c_headers.cpp:37](src/sema/c_headers.cpp#L37), [:40](src/sema/c_headers.cpp#L40)). The key of both, `HeaderReader::cache_key` ([:3038](src/sema/c_headers.cpp#L3038)), holds every `-I` flag, so two programs never share it. Every new program, every check of `make test` and every std run therefore reads std's headers cold: 1.2 to 1.4 s for a program importing `std::io`, 26 to 28 s for std's `cove test`, where a warm read takes 0.1 s and 0.9 s (`research/check-speed.md`, sections 2, 3 and 6).

This plan moves the cache to one directory that every cove process shares, `$XDG_CACHE_HOME/cove/c-headers/` (else `$HOME/.cache/cove/c-headers/`). Each module C file gets a file of its own there, a *section file*, and so do its answers. The key leaves out the `-I` directories. In their place, each section records every name its headers include or test with `__has_include`, and a reader takes the section only when each of those names finds the same files in its own `-I` directories (a *lookup check*). Writes are atomic renames, the directory is pruned to 1 GiB, and cache failures never fail a run. `tests/run.sh` already gives all checks of a run one `XDG_CACHE_HOME`, so they share the cache. `make test` also keeps the cache for its next run with the same run stamp. The work is in [src/sema/c_headers.cpp](src/sema/c_headers.cpp), with `cache_home` moving from [src/main.cpp:572](src/main.cpp#L572) to [src/support/source.cpp](src/support/source.cpp). No language rule changes, so the spec is untouched; the cache is documented in `docs/build/compiling.md`.

**Budget (hard): `src/` grows by at most 135 code lines and at most 230 lines in all** (insertions minus deletions, by the formula in `## Verification`; code lines are lines that are neither blank nor comments, lines holding only a brace included). Estimate: about 125 code lines, 205 in all. That is about 95 for the lookup check (`include_dirs`, `has_include_looks`, `note_unit`, `looks_of`, `found_digest`, the record fields and the changes to `parse`, `load_context` and `save_cache`), about 35 for the directory, atomic writes and pruning, and about 10 for the answers. About 45 lines go: `load_cache`, `make_c_dir`, the single-file save, and the `-I` parsing of `name_unsaved_headers`. Tests and documents are extra.

---

## Architecture Decisions

### One shared directory, a file per C file and a file per C file's answers

The cache lives in `<cache home>/cove/c-headers/`, where `cache_home()` is the function `cove run` already uses for its build directories ([src/main.cpp:572](src/main.cpp#L572)). Each context gets a section file, and each context's answers an answers file:

| File | Name | Holds |
|---|---|---|
| section file | `<text_digest(key + "\n" + context key)>.section` | the predefined macros, the lookups, then the section `context_section` writes today |
| answers file | `<ContextRecord::digest>.answers` | `answer <digest>` and encoded lines per answer, as `cove-c-macros.cache` holds them today |

A *context* is a module's C file: the command-line lines, then the `import c` headers of every module it imports, then its own. The section format inside is the one `plans/implemented/per-context-header-cache.md` built: self-contained sections, read in module order, each with its files and their digests. This plan only splits that file into one file per section, which is what lets programs share sections.[^precedent]

When there is no cache home, or `<cache home>/cove/c-headers` cannot be created, the cache files go into the generated C's directory instead, with the same names. Neither `cove-c-headers.cache` nor `cove-c-macros.cache` is written any more. The `#if` cache, `cove-c-kept.cache` (`src/backend/c_probe.cpp`), stays where it is.[^kept]

### The key leaves out every `-I` directory; a lookup check replaces it

`cache_key` leaves out every `-I dir` and `-Idir` flag and adds the values of `CPATH` and `C_INCLUDE_PATH`, which libclang reads.[^cpath] Everything else stays: libclang's version, the cove executable's digest, and every other flag, `-W` flags included. The macro flags are lines of the context key, as today.

What a `-I` directory decides is checked per section instead. A *lookup* is a pair: the directory of the file that holds the `#include` (empty for the module's C file), and the name the `#include` or `__has_include` asks for. For each lookup, `found_digest` lists the paths that exist among the lookup's directory, then each `-I` directory of the reader's flags in order. A section is read only when the digest of that list is the one its writer got. The section's files must also still have their digests, as today.

| Writer | Reader | Lookup | Writer found | Reader found | Result |
|---|---|---|---|---|---|
| `p1` (`-I p1/c -I p1 -I lib`) | `p2` (`-I p2/c -I p2 -I lib`) | `("", "stdio.h")` | nothing | nothing | section read: `stdio.h` comes from the system directories for both |
| `p1` | `p3`, which has `p3/stdio.h` | `("", "stdio.h")` | nothing | `p3/stdio.h` | parsed: `p3`'s own header comes first |
| `split` (`-I inc1 -I inc2`) | the same, after `inc1/_dup.h` is added | `("split", "_dup.h")` | `inc2/_dup.h` | `inc1/_dup.h`, `inc2/_dup.h` | parsed: the new file comes first |
| `p4` with `sub/a.h` including `"b.h"`, found in `p4` | the same, after `p4/sub/b.h` is added | `("p4/sub", "b.h")` | `p4/b.h` | `p4/sub/b.h`, `p4/b.h` | parsed: the including file's directory comes first |

Paths are compared as libclang spells them, so a relative `-I` gives relative paths. Two programs whose own headers are found through `source/x.h` and `./x.h` do not share that section, while their std sections, which find nothing in either, do.[^spelling] The lookups use every name the parses of the context included or tested, so a lookup a parse did not need only costs a needless parse, never a wrong read.[^superset]

The digest of the found paths also joins `ContextRecord::digest`, so an answer is kept per C file *and* per lookup result. A `__has_include` that changes without changing any file read cannot then reuse an answer given under the other result.

### `__has_include` names come from each header's text

`note_contents`, which already reads each file's text for its digest, also scans it for `__has_include` and `__has_include_next` followed by `(`, and adds each `<name>` or `"name"` as a lookup from that file's directory. An occurrence not followed by `(`, as in `#ifdef __has_include`, is not a test and is skipped. A test whose argument is neither, as `__has_include(HEADER)`, names a file the text does not spell. Its file goes into `_unknown_lookups`, and a context that read such a file is not written to the cache and keeps its answers for the run only.[^has-include]

| Text | Lookup |
|---|---|
| `#if __has_include(<linux/close_range.h>)` in `/usr/include/x86_64-linux-gnu/bits/unistd_ext.h` | `("/usr/include/x86_64-linux-gnu/bits", "linux/close_range.h")` |
| `#if defined __has_include && __has_include ("cfg.h")` in `inc/a.h` | `("inc", "cfg.h")`; the first occurrence is skipped |
| `#if __has_include(CONFIG)` in `inc/b.h` | none: `inc/b.h` joins `_unknown_lookups` |

### One place records what a parse read

`note_unit(unit)` replaces the three loops that call `note_contents` per file: in `parse` ([:2984](src/sema/c_headers.cpp#L2984)), `read_alone_keys` ([:2937](src/sema/c_headers.cpp#L2937)) and `assert_file` ([:3581](src/sema/c_headers.cpp#L3581)). It notes each file `clang_getInclusions` lists (digest and `__has_include` names, `note_contents`), and records each `CXCursor_InclusionDirective` of the unit as a lookup of its including file, by `clang_getCursorSpelling` (the name after macro expansion) from that file's directory. The three loops keep only what they collect for themselves. `note_contents` is then called only by `note_unit`, so no parse can note a file without its lookups.

The module's C file is the in-memory file, `_path`. Its own `#include` lines are left out of `_looks`, since every context has a different list. `looks_of` adds them per context instead: one `("", header)` per header line, and `("", "assert.h")` when the context has a system `assert`. A `-include` flag's file is included from no file (`file_of` gives null). It is a lookup from `"."`, the directory clang searches first for it, kept under `_looks[""]`, which every context reads.

A section's lookups are thus `looks_of(lines, record)`: the lookups of each file in `record.files`, those of `_looks[""]`, and the header lines'.

### The in-memory file is written by its bare name

`_path` is `<c dir>/cove-c-headers.c`, and the probe structs that `read_macros` declares are placed in it. A section writes that path as `cove-c-headers.c` (`HEADERS_FILE`) and reads it back as this run's `_path`. That way a section holds nothing of the generated C's directory.[^in-memory]

### The `-W` flags stay in the key

A `-W` flag can change what headers mean. clang's driver turns `-Wwrite-strings`, one of `make test`'s strict flags, into `-fconst-strings`, which makes a string literal `const char[N]`. A shared directory keeps each flag set's sections side by side, so a strict build and a plain check cost one cold read per C file per run, not one per check.[^w-flags]

### The cove executable stays in the key

The key keeps the digest of `/proc/self/exe` (`reader_identity`). A narrower identity would keep the cache across about one `src/` change in five, and only by a digest of the code that writes sections, which a running cove cannot compute.[^identity]

### Answers are kept per C file and merged

`answers_of(digest)` loads `<digest>.answers` the first time a question about that C file is asked. `save_answers` writes each answers file to which this run added an answer, with every answer it loaded and every new one. An empty digest, when the cache is off or the context is not cached, keeps the answers for the run only. This replaces `_cached`, `_encoded` and `_asked`, and `load_answers`'s call at the end of `CReader::read` goes.[^answers]

### Writes are atomic, and the cache never fails a run

Each file is written to `<file>.<pid>.tmp` and renamed over the file, so a reader sees a whole old file or a whole new one. Two writers of the same file leave one of the two whole versions, and two writers of one answers file can lose the other's new answers, which a later run asks again. No lock is taken.[^atomic] A cache file that cannot be read, written or renamed is skipped without a message: `save_cache` and `CReader::save` return nothing, and `CReader::read` no longer fails for the cache.[^silent]

### The directory is pruned to 1 GiB, oldest write first

After a run that wrote a cache file, `prune_cache` sums the sizes of the `.section`, `.answers` and `.tmp` files of the cache directory. When the sum is over `CACHE_LIMIT`, 1 GiB, it removes the files with the oldest modification time until the sum is at most `CACHE_KEEP`, 768 MiB. Reading a file does not touch it. Other files of the directory, such as the generated C in the fallback, are never removed.[^limit]

### `make test` keeps the cache per run stamp

All checks of a run already share `XDG_CACHE_HOME="$TMP/cache"` ([tests/run.sh:188](tests/run.sh#L188)), so they share the cache with no change. When the result cache is on (`make test`), `tests/run.sh` links `$XDG_CACHE_HOME/cove/c-headers` to `$TEST_CACHE/c-headers-<run hash>`, removing the other `c-headers-*` directories. The next run with the same run stamp starts warm: a branch that changes `lib/` or tests but not `src/`, `tests/run.sh` or the machine. `make test-checked` and the Docker image's test stage keep a cache for their own run only.[^run-stamp]

The scripts that assert what the cache holds or that a run leaves it alone set their own `XDG_CACHE_HOME`, as parallel checks write into the shared one.

---

## Public API

```cpp
// src/support/source.h, moved from src/main.cpp unchanged
/**
 * The cache home of the XDG base directory rules: `$XDG_CACHE_HOME`, else `$HOME/.cache`, each only if absolute; ""
 * when neither is.
 */
std::string cache_home();

// src/sema/c_headers.h, class CReader
void save();  // was `bool save()`; the cache never fails a run
```

`Program::c_headers_digest` ([src/program.h:428](src/program.h#L428)) is removed: only `c_headers.cpp` read it, and `HeaderReader::_key` holds the same value.

---

## Internal Structure

### Constants and records (`c_headers.cpp`)

`CACHE_FILE` and `ANSWERS_FILE` ([:37](src/sema/c_headers.cpp#L37), [:40](src/sema/c_headers.cpp#L40)) are replaced by:

```cpp
constexpr std::string_view SECTION_SUFFIX = ".section";
constexpr std::string_view ANSWERS_SUFFIX = ".answers";
constexpr std::string_view TEMP_SUFFIX = ".tmp";
constexpr std::uintmax_t CACHE_LIMIT = std::uintmax_t{1} << 30;  // prune_cache: 1 GiB
constexpr std::uintmax_t CACHE_KEEP = CACHE_LIMIT / 4 * 3;       // what pruning leaves, so the next runs need none

/** A lookup: the directory searched before the -I ones ("" for none) and the name asked for (found_digest). */
using Look = std::pair<std::string, std::string>;
```

`ContextRecord` ([:414](src/sema/c_headers.cpp#L414)) gains:

```cpp
std::set<Look> looks;    // what its parses looked up: looks_of's, or its section's
std::string found;       // found_digest(looks)
bool parsed = false;     // this run parsed it, so save_cache writes its section
bool cached = true;      // false when a file it read tests a name it does not spell (_unknown_lookups)
```

`HeaderReader` members: `_cache_path`, `_cache_text`, `_sections`, `_parsed_any`, `_cached`, `_encoded` and `_asked` go. These come in:

```cpp
std::string _cache_dir;                  // the shared directory, else the generated C's (constructor)
std::vector<std::string> _include_dirs;  // the -I directories of the flags, in order (include_dirs)
std::map<std::string, std::set<Look>> _looks;   // by including file, "" for none: what this run's parses looked up
std::set<std::string> _unknown_lookups;  // files with a __has_include of a name they do not spell
std::unordered_map<std::string, bool> _exists;  // found_digest's, by path, once a run
struct AnswerFile {
    std::map<std::string, std::string> answers;  // by question digest: the lines encoded gives
    bool grown = false;                          // this run added one
};
std::unordered_map<std::string, AnswerFile> _answer_files;  // by ContextRecord::digest (answers_of)
bool _wrote = false;  // this run wrote a cache file, so save_answers prunes
```

### The constructor ([:478](src/sema/c_headers.cpp#L478))

After `_args` is built: `_include_dirs = include_dirs(cflags)`. `_cache_dir` is `<cache_home()>/cove/c-headers` when `cache_home()` is not empty and `std::filesystem::create_directories` gives no error, else `c_dir`. `_key = cache_key()`. The command line's own `__has_include` tests go into `_looks[""]`: `has_include_looks(_command_line, "", _looks[""])`.

`include_dirs(cflags)`, a free function, takes the `-I` parsing out of `name_unsaved_headers` ([:2765](src/sema/c_headers.cpp#L2765)). Each `-Idir` gives `dir`, and each `-I` the next flag. `name_unsaved_headers` then loops over `_include_dirs`.

### `cache_key` ([:3038](src/sema/c_headers.cpp#L3038))

```cpp
for (size_t i = 0; i < _args.size(); ++i) {
    std::string_view arg = _args[i];
    i += arg == "-I" ? 1 : 0;  // its directory too: found_digest checks the -I directories
    if (!arg.starts_with("-I")) {
        parts.emplace_back(arg);
    }
}
for (const char *variable : {"CPATH", "C_INCLUDE_PATH"}) {  // libclang's driver adds their directories
    const char *value = std::getenv(variable);
    parts.emplace_back(value == nullptr ? "" : value);
}
```

The `arg == _c_dir` blanking goes: the generated C's directory is only ever an `-I` flag.

### Lookups

```cpp
/** Add to `out` each name `text` tests with `__has_include` or `__has_include_next`, as a lookup from `dir`; false
 *  when one tests a name the text does not spell. */
bool has_include_looks(std::string_view text, const std::string &dir, std::set<Look> &out);
```

For each occurrence of `__has_include`: step over `_next` if it follows, then blanks. No `(` means skip it. After `(` and blanks, `<` reads up to `>`, `"` reads up to `"`, and anything else returns false. `note_contents` calls it with `directory_of(name)` and adds the file to `_unknown_lookups` on false. `note_contents` also returns at once for a file `_files` already holds, so each file is scanned once a run. `directory_of(path)` is `path`'s parent, or `"."` when it has none.

```cpp
void HeaderReader::note_unit(CXTranslationUnit unit) {
    std::vector<CXFile> files;
    clang_getInclusions(unit, visit_included_file, &files);  // moved up from :3551
    for (CXFile file : files) note_contents(unit, file);
    for (CXCursor directive : children_of(clang_getTranslationUnitCursor(unit), CXCursor_InclusionDirective)) {
        CXFile from = file_of(directive);
        std::string includer = from == nullptr ? "" : take(clang_getFileName(from));
        if (includer != _path) {  // looks_of gives the module's C file's own lines per context
            _looks[includer].emplace(from == nullptr ? "." : directory_of(includer),
                                     take(clang_getCursorSpelling(directive)));
        }
    }
}
```

All three units that call it are parsed with `CXTranslationUnit_DetailedPreprocessingRecord`, which inclusion directive cursors need. A check of libclang 20 (2026-12-22) gave the cursors for every file, an `#include_next` and a `-include` flag's file (from no file), with the spelling after macro expansion for `#include H`.

`looks_of(lines, record)` returns the union of `_looks[f]` for each `f` of `record.files` and `""`, plus `("", import->header)` per header line, plus `("", "assert.h")` when `record.asserts`.

`found_digest(looks)`: for each lookup, its directory (when not empty) and then each of `_include_dirs`, the path `dir + "/" + name` is appended with a newline when `source_exists` (memoized in `_exists`); after each lookup, an extra newline. The result is `text_digest` of that text. `source_exists` counts a text `--unsaved` gave, which libclang reads as the file.

### `parse` and `read_exports`

After `parse` fills `_record->files` ([:3010](src/sema/c_headers.cpp#L3010)), it sets `looks = looks_of(lines, *_record)`, `found = found_digest(looks)`, `parsed = true`, and `cached` to whether no file of `record.files` is in `_unknown_lookups`. It no longer sets `_parsed_any`. `context_digest` ([:3155](src/sema/c_headers.cpp#L3155)) appends `record.found` to its text and returns "" when `!record.cached`. `read_exports` is unchanged: `load_context` reads the lookups from the section, and `parse` computes them.

### Section file and `load_context` ([:3118](src/sema/c_headers.cpp#L3118))

A section file holds these lines, in order:

1. the digest of everything after this line;
2. `_key`;
3. one `pmacro <0|1> <name>` per predefined macro, sorted by name, as `save_cache` writes them today;
4. `looks <count> <found digest>`, then two lines per lookup, its directory (an empty line for none) and its name;
5. the section `context_section` gives today, from `files <n>` on.

`section_path(key)` is `_cache_dir + "/" + text_digest(_key + "\n" + key) + SECTION_SUFFIX`. `load_context(key, out)`:

- returns false when `_key` is empty, the file cannot be read, the first line is not the digest of the rest, or the second is not `_key`;
- reads the `pmacro` lines into `_program.predefined_macros` and `c_macros` as `load_cache` does today ([:3078](src/sema/c_headers.cpp#L3078)), but only when `predefined_macros.macros` is still empty (a parse or an earlier section filled it with the same macros, as they depend only on the key);
- reads the lookups and returns false when `found_digest` of them is not the stored digest;
- then goes on as today: the files and their digests, `read_entries`, and `record.looks` and `record.found` set from the section.

`load_cache` ([:3061](src/sema/c_headers.cpp#L3061)) goes, and so does its call at [:4458](src/sema/c_headers.cpp#L4458).

`context_section` writes each place's file through `place_word(file)` (`_path` gives `HEADERS_FILE`) at [:3467](src/sema/c_headers.cpp#L3467), [:3484](src/sema/c_headers.cpp#L3484), [:3485](src/sema/c_headers.cpp#L3485), [:3522](src/sema/c_headers.cpp#L3522) and [:3524](src/sema/c_headers.cpp#L3524). `read_entries` reads them through `place_file(in)` (`HEADERS_FILE` gives `_path`) at [:3212](src/sema/c_headers.cpp#L3212), [:3280](src/sema/c_headers.cpp#L3280), [:3281](src/sema/c_headers.cpp#L3281), [:3307](src/sema/c_headers.cpp#L3307) and [:3308](src/sema/c_headers.cpp#L3308).

### `save_cache` ([:3403](src/sema/c_headers.cpp#L3403)), `save_answers` ([:4179](src/sema/c_headers.cpp#L4179)) and pruning

`save_cache()` returns nothing. When `_key` is not empty, it writes one section file for each context of `_program.c_contexts` whose record has `parsed && cached`. Contexts read from a section are not written. `write_cache_file(path, text)` writes `text_digest(text) + text`. It makes `_cache_dir` (the fallback may not exist yet), writes `<path>.<getpid()>.tmp`, renames it over `path`, removes the temporary file on any failure, and sets `_wrote` on success. It reports nothing. `make_c_dir` ([:3433](src/sema/c_headers.cpp#L3433)) goes.

`answers_of(digest)` loads `<_cache_dir>/<digest>.answers` into a new `AnswerFile` on first use. It checks the digest line and a second line equal to `digest`, then reads `answer <q>` and the lines up to the next one, as `load_answers` ([:4153](src/sema/c_headers.cpp#L4153)) does today. An empty digest loads nothing. `ask` ([:3939](src/sema/c_headers.cpp#L3939)) looks the question up in `answers_of(record.digest).answers`. A new answer that `encoded` gives lines for is added there, and the file is marked `grown`. `save_answers()` writes each grown file with a non-empty digest (`"\n" + digest + "\n"`, then each `answer <q>` and its lines) through `write_cache_file`, then calls `prune_cache()` when `_wrote`.

`prune_cache()` iterates `_cache_dir` with the `std::error_code` forms of `directory_iterator` and its `increment`, as other processes add and remove files meanwhile. It keeps the entries whose extension is `.section`, `.answers` or `.tmp`, with their sizes and modification times. When the total is over `CACHE_LIMIT`, it sorts them oldest first and removes files until the total is at most `CACHE_KEEP`.

---

## Ordered Implementation Steps

1. **Move `cache_home`.** Move `cache_home` with its doc comment from [src/main.cpp:568](src/main.cpp#L568) to `src/support/source.cpp`, and declare it in `src/support/source.h` after `write_file`. In [src/main.cpp:102](src/main.cpp#L102), the help line becomes `XDG_CACHE_HOME  where cove keeps its C header cache, and 'cove run' on a file its build (default: ~/.cache)`. Check: `grep -n "cache_home" src/main.cpp` shows only the call in `run_build_dir`.
2. **Key and directories.** In `c_headers.cpp`, add the constants, `Look`, `include_dirs`, `directory_of` and the members of `## Internal Structure`. Change the constructor, `cache_key` and `name_unsaved_headers` as described there. Check: `grep -n "_c_dir ?" src/sema/c_headers.cpp` gives nothing.
3. **Lookups.** Add `has_include_looks`, move `visit_included_file` up before `note_contents`, add the early return and the scan to `note_contents`, and add `note_unit`, `looks_of` and `found_digest`. In `parse`, `read_alone_keys` and `assert_file`, call `note_unit(unit)` once where each loop called `note_contents`, and drop that call from the loops. Add the `ContextRecord` fields, set them in `parse`, and extend `context_digest`. Check: `grep -c "note_contents(" src/sema/c_headers.cpp` is 2, the definition and `note_unit`'s call.
4. **Section files.** Rewrite `load_context` and `save_cache`, add `section_path`, `write_cache_file`, `place_word` and `place_file`, and remove `load_cache` and `make_c_dir`. In `CReader::read` ([:4455](src/sema/c_headers.cpp#L4455)), drop the `load_cache` and `load_answers` calls and return true after `save_cache()`. Remove `Program::c_headers_digest` and its uses. Check: `grep -rn "c_headers_digest\|make_c_dir\|load_cache\|CACHE_FILE\b" src` gives nothing.
5. **Answers and pruning.** Add `AnswerFile`, `answers_of` and `prune_cache`, rewrite `ask`'s cache lines and `save_answers`, and remove `load_answers` and `ANSWERS_FILE`. `CReader::save` becomes `void`, and in [src/main.cpp:696](src/main.cpp#L696) `done` calls `reader.save()` and returns `result`. Update the doc comments of `CReader`'s constructor, `read` and `save` in [src/sema/c_headers.h:377](src/sema/c_headers.h#L377), naming the shared directory. Check: `make` and `make lint` pass, and `grep -rn "cove-c-macros.cache\|cove-c-headers.cache" src` gives nothing.
6. **Tests.** Add `header_cache()` to `tests/project/lib.sh`: `echo "$XDG_CACHE_HOME/cove/c-headers"`. Rewrite `tests/project/test_c_header_cache.sh` as `## Expected Behaviour` lists, with `export XDG_CACHE_HOME=$PWD/xdg` as its first command after `source`. Update the other scripts as the table in `## Files to Create / Modify / Delete` says. Check: `make test ONLY=project` through the guard.
7. **`tests/run.sh`.** After the result cache's `cache_dir` is set ([tests/run.sh:260](tests/run.sh#L260)), when `cache_dir` is not empty: remove `$TEST_CACHE/c-headers-*` but this run hash's, make `$TEST_CACHE/c-headers-$run_hash` and `$XDG_CACHE_HOME/cove`, and link `$XDG_CACHE_HOME/cove/c-headers` to the first. Add `$TEST_CACHE` to the paths the `CACHE_AUDIT` line prints ([tests/run.sh:245](tests/run.sh#L245)), as the run stamp keys that directory. Write a comment saying both. Check: two `make test ONLY=tests/run/auto_deref FRESH=1` runs in a row; the second run's check is faster, and `ls build/release/test-results` shows one `c-headers-*`.
8. **Documents.** As `## Documentation Impact` says. Check: `make docs`, and `python3 tools/docs/prose_check.py docs/build/compiling.md`.
9. **Measure.** As `## Verification` says, and record the numbers in the plan's Implementation Notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` (`CReader` doc comments, `save`) |
| Modify | `src/program.h` (remove `c_headers_digest`) |
| Modify | `src/support/source.h`, `src/support/source.cpp` (`cache_home`) |
| Modify | `src/main.cpp` (`cache_home` moved, help line, `done`) |
| Modify | `tests/project/lib.sh` (`header_cache`) |
| Modify | `tests/project/test_c_header_cache.sh` (own `XDG_CACHE_HOME`, new paths, cases of `## Expected Behaviour`) |
| Modify | `tests/project/test_check.sh`: own `XDG_CACHE_HOME`. `outputs` and the two `find build…` checks allow only `cove-c-kept.cache`, and the header cache checks read `header_cache`. The single-file case checks that every file the check wrote under `cache` is under `cove/c-headers/`, and that `cove run` leaves those as they were |
| Modify | `tests/project/test_debug_info.sh`: own `XDG_CACHE_HOME`; `cache` stamps `header_cache` |
| Modify | `tests/project/test_index.sh`: `test -s …/cove-c-headers.cache` at lines 172 and 972 becomes `ls "$(header_cache)"/*.section >/dev/null`; the `facts` loop (line 1406) runs `index` with `XDG_CACHE_HOME=$PWD/facts-xdg`, and `caches` stamps that directory |
| Modify | `tests/project/test_target_files.sh`: line 95 becomes `ls "$(header_cache)"/*.section >/dev/null` |
| Modify | `tests/project/test_unseen_c.sh`: lines 97 to 103 run with `XDG_CACHE_HOME=$PWD/xdg` and touch and stat `"$(header_cache)"/*.answers` |
| Modify | `tests/run.sh` (link per run stamp, audit path) |
| Modify | `tests/CLAUDE.md` |
| Modify | `docs/build/compiling.md`, `docs/build/commands.md`, `docs/build/projects.md`, `docs/build/container-images.md`, `docs/rationale/checked-names-and-calls.md`, `docs/rationale/macro-calls.md` |
| Modify | `ARCHITECTURE.md` (items 5, 6, 7) |
| Modify | `.agents/ssot/c-headers.md`, `.agents/ssot/tests.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All rows are cases of `tests/project/test_c_header_cache.sh`, with its own `XDG_CACHE_HOME`; `stamp` is `stamps "$(header_cache)"`, the cache's files with their times.

| # | Setup | Run | Expected |
|---|---|---|---|
| 1 | `p1/main.cove` and `p2/main.cove`, each `import c "stdio.h";` and `int main() { return 0; }` | `emit p1/main.cove -d p1/c`, stamp, `emit p2/main.cove -d p2/c` | p2 writes no cache file: the stamp is unchanged |
| 2 | `p3` as `p2`, plus `p3/stdio.h` with `[[nodiscard]] int own_get(void);`, and `main` calls `own_get();` | `emit p3/…`, then `emit p1/…` | p3 warns that `own_get()`'s result is unused; p1 then emits without errors or warnings |
| 3 | the `split` case of today (b.h includes `"_dup.h"`, found in `-I inc2`) | add `inc1/_dup.h` with `[[nodiscard]] int dup_get(void); int dup_new(void);` and emit | warns at `dup_get()` and no longer says `dup_new` is not declared, at once; the comment about the user's decision of 2026-12-03 goes with the old case |
| 4 | `sub/a.h` with `#include "b.h"`, `b.h` in the program's directory with `int b_get(void);`, `main` imports `"sub/a.h"` and calls `b_get();` | emit; add `sub/b.h` with `[[nodiscard]] int b_get(void);`; emit | the first emit does not warn, the second does |
| 5 | `h.h`: `#if __has_include("extra.h")`, `[[nodiscard]]`, `#endif`, `int base(void);`; `main` calls `base();` | emit; create an empty `extra.h` beside `main.cove`; emit | the first does not warn, the second does |
| 6 | as 5 with `#define EXTRA "extra.h"` and `__has_include(EXTRA)` | emit | no `.section` file holds a line naming `base` (`grep -l`), and creating `extra.h` makes the next emit warn |
| 7 | `solo/main.cove` imports only `stdio.h` | `cove run solo/main.cove`, stamp, `(cd solo && cove run main.cove)` | the second run writes no cache file |
| 8 | in `$(header_cache)`: `0.section`, sparse, 2 GiB (`truncate -s 2G`), dated 2000; `1.section`, 1 KB, dated 2001; `keep.txt` dated 2000 | emit a program not emitted before | `0.section` is gone, `1.section` and `keep.txt` remain, and the program's sections are there |
| 9 | none | `env -u XDG_CACHE_HOME HOME=rel cove emit x/main.cove -d x/c` | `x/c` holds `.section` files, and `rel` does not exist |
| 10 | `HOME=/dev/null`, as today | `cove run solo/main.cove` | succeeds and prints nothing (the cache goes to the run's temporary directory) |
| 11 | four programs of rows 1, 2 and 4 | emit all four at once (`&`, `wait`), twice | every emit gives its expected warnings, and no `.tmp` file is left |
| 12 | `cp.h` in `a/` and a different `cp.h` in `b/`, `main` imports `"cp.h"` | emit with `CPATH=$PWD/a`, then `CPATH=$PWD/b` | each emit reads its own `cp.h` (one has a `[[nodiscard]]` function the program calls) |
| 13 | today's warm-equals-cold cases (tags, macro places, unused imports, `mixed`, `va`, `returns`) | as today, with "remove the cache" meaning `rm -rf "$(header_cache)"` plus `mixed/c/*.cache` | as today |
| 14 | today's "edited or cut short" case | append a byte to each `.section` file and emit; then cut each to 100 bytes and emit | each time, the rewritten files equal the saved ones (`diff -r`) |

---

## Verification

- `make`, `make lint` and `make PROFILE=release` pass, and `make test` passes through the guard, including every script of the table above. `make docs` passes.
- The greps of steps 1 to 5, and `grep -rn "cove-c-headers.cache\|cove-c-macros.cache\|c_headers_digest" src docs tests ARCHITECTURE.md .agents` gives nothing.
- Timings with the release cove, each as the median of three, recorded in the Implementation Notes:
    - `emit tests/run/auto_deref/main.cove` into a new `-d`, with a cache that `tests/run/type_argument_inference` filled: expected 0.25 to 0.4 s (1.21 s cold today);
    - the same emit again: at most 0.10 s (0.09 s today, so the lookup check costs at most about 10 ms);
    - `cove test` in a copy of `tests/std`, after a run in another copy: the time to its first compile, expected about 1 s (26 to 28 s cold);
    - a full `make test FRESH=1` after a `src/` change, before and after the plan: wall time and the summed check time from the run's lines.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/shared-header-cache -- src | awk '{a+=$1; d+=$2} END {print "net", a-d}'
    added=$(git diff -U0 main...feature/shared-header-cache -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)')
    removed=$(git diff -U0 main...feature/shared-header-cache -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)')
    echo "net code $((added - removed))"
    ```

---

## Documentation Impact

- **`docs/build/compiling.md`, "The C header cache"** ([:153](docs/build/compiling.md#L153)): rewrite the section by WRITING.md. Say:
    - where the cache lives (`$XDG_CACHE_HOME/cove/c-headers/`, else `$HOME/.cache/cove/c-headers/`, else the directory of the generated C), and that every program, project and check of the user shares it;
    - the file per module C file and the one for its answers;
    - what must be unchanged for a section to be read: cove and libclang; the flags but the `-I` ones, and `CPATH` and `C_INCLUDE_PATH`; the header list and visibility; each file's content; what each `#include` and `__has_include` name finds in the `-I` directories and in the including file's directory;
    - that a header using `__has_include` with a macro is read every time;
    - writes by rename, so parallel runs are safe, and the cache never fails a run;
    - the 1 GiB bound, oldest written first, and that `cove clean` leaves the cache, which `rm -rf ~/.cache/cove/c-headers` clears.

    The limits paragraph keeps only the gap of `.agents/ssot/c-headers.md` below and `/proc/self/exe`. "Two files that share `cove-out/`" and the two-spellings limit for std's sections go.
- **`docs/build/commands.md`**: the tree at line 79 drops `cove-c-headers.cache`. Line 125 says a check writes the header cache's files, shared with every build, and the build's `#if` cache. Line 140 stays.
- **`docs/build/projects.md`** lines 25 and 26: `c/` holds the generated C and `cove-generated`, and the header cache is linked to the shared one.
- **`docs/build/container-images.md`** line 16: a project's header cache falls back to `build/<profile>/c/` when the container's home cannot hold it.
- **`docs/rationale/checked-names-and-calls.md`** line 29 and **`docs/rationale/macro-calls.md`** line 31: `cove-c-macros.cache` becomes "the answers cache, a file per module C file", linking to the section above.
- **`ARCHITECTURE.md`**: in item 6 (line 10), rewrite the sentences on `<c dir>/cove-c-headers.cache`, `load_cache`, `save_cache`, `make_c_dir`, `Program::c_headers_digest`, `cove-c-macros.cache`, `load_answers` and `save_answers`. Name the new pieces: the shared directory and its fallback, `section_path`, the section file's lines, `note_unit`, `_looks`, `looks_of`, `found_digest`, `_unknown_lookups`, `place_word` and `place_file`, `answers_of`, `write_cache_file` and `prune_cache`. In item 5 (line 9), `cove-c-macros.cache` becomes the answers cache. In item 7 (line 11), `cache_home` is in `src/support/source.cpp`, and `cove check` keeps the shared header cache.
- **`.agents/ssot/c-headers.md`**: the known gap "The cache does not notice a header that would now be found…" becomes: the cache checks each name the C file's headers include or test with `__has_include` in the `-I` directories and the including file's directory, but not in the C compiler's own system directories nor in `-isystem`, `-iquote` and `-idirafter` ones. A header newly installed in one of those, ahead of the one that supplied a name, is not noticed until a file the section lists or the header list changes; `make test` keeps its cache per run stamp, which holds the installed packages and `/usr/local`. The gap "When the header cache cannot be used…" says "libclang's flags but `-I`". Add a plan-choices bullet "Shared header cache (`plans/shared-header-cache.md`, 2026-12-22)" with the decisions of this plan.
- **`.agents/ssot/tests.md`** and **`tests/CLAUDE.md`**: the goal is the user's decision of 2026-12-22 (make checks actually faster). The run-wide sharing, the `make test` cache per run stamp in `build/release/test-results/c-headers-<hash>`, and the scripts with their own `XDG_CACHE_HOME` are plan choices. The README index line for tests gains "a C header cache shared by a run's checks".

---

## Potential Challenges

- **A test asserting "unchanged" on the run's shared cache is flaky,** as parallel checks write into it: such assertions use a private `XDG_CACHE_HOME`, as step 6 and the file table say.
- **Two programs whose lookups differ for one header list overwrite each other's section file,** each parsing in turn: correct, only slower; row 2 then row 1 again exercises it.[^thrash]
- **`directory_iterator` throws on errors in its range-for form:** use the `std::error_code` constructor and `increment(ec)`.
- **`note_unit` walks each unit's top-level cursors once more:** if the measured warm or cold time grows by more than 10 ms on `auto_deref`, record it in the Implementation Notes before trimming anything.
- **`visit_included_file` is defined after `parse`:** it moves up with `note_unit`, unchanged.
- **The first line of each section file is a digest of the rest,** as today. A reader that finds a file renamed in halfway still sees one whole version.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader` ([:472](src/sema/c_headers.cpp#L472)), `note_contents` ([:1435](src/sema/c_headers.cpp#L1435)), `read_exports` ([:2685](src/sema/c_headers.cpp#L2685)), `context` ([:2738](src/sema/c_headers.cpp#L2738)), `name_unsaved_headers` ([:2765](src/sema/c_headers.cpp#L2765)), `parse` ([:2948](src/sema/c_headers.cpp#L2948)), `cache_key` to `read_entries` ([:3038](src/sema/c_headers.cpp#L3038) to [:3311](src/sema/c_headers.cpp#L3311)), `save_cache` and `context_section` ([:3403](src/sema/c_headers.cpp#L3403)), `assert_file` ([:3563](src/sema/c_headers.cpp#L3563)), `ask` ([:3939](src/sema/c_headers.cpp#L3939)), the answers ([:4153](src/sema/c_headers.cpp#L4153)), `CReader::read` ([:4455](src/sema/c_headers.cpp#L4455)).
- `plans/implemented/per-context-header-cache.md`, the precedent: section format, `Words`, `ContextRecord::digest`.
- [src/main.cpp:572](src/main.cpp#L572) `cache_home` and [:864](src/main.cpp#L864) `run_build_dir`, the precedent for the location.
- [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh) and [tests/run.sh:186](tests/run.sh#L186) to [:262](tests/run.sh#L262).
- `research/check-speed.md`, sections 2, 3, 6.2 to 6.4 and 7(b).

---

## Non-Goals

- **The compiler's own system directories, `-isystem`, `-iquote` and `-idirafter`,** are not searched by the lookup check. A header newly installed in one of them stays the known gap above, narrowed from today's. Asking clang's driver for its list would cost a process per cold run.
- **The `#if` cache** (`cove-c-kept.cache`) stays per build directory: missing, it costs about 10 ms.
- **The `-W` flags and the cove executable** stay in the key (decisions above).
- **Old `cove-c-headers.cache` and `cove-c-macros.cache` files** in existing build directories are not removed; `cove clean` removes them.
- **A setting for the size bound** is not added.
- **Faster cold reading** (`research/check-speed.md`, e3), the core limit (e1) and `posix_spawn` (e2) are separate plans.

---

## Notes

[^precedent]: `plans/implemented/per-context-header-cache.md` made each module C file a self-contained section, found by the digest of its key and checked by its files' digests, so that sections could be read in any combination. Splitting them into files is the smallest change that lets two programs share them. `cache_home` and `run_build_dir` already put `cove run`'s builds under the XDG cache home, so the shared cache follows that rule rather than a new variable.

[^kept]: Removing only `cove-c-kept.cache` from a warm `tests/run/auto_deref` emit took it from 0.09 to 0.10 s (2026-12-22, release cove at 265c251d). Removing only the header cache took it to 0.67 s, only the answers cache to 0.61 s, both to 1.21 s. That is why the answers are shared too.

[^cpath]: Checked on 2026-12-22 with a small libclang 20 program: `CPATH=dir` and `C_INCLUDE_PATH=dir` each made `#include "own.h"` find `dir/own.h`. Today's documents list a change of `CPATH` as a limit of the cache; keying on both closes that part of it.

[^spelling]: A section's places and file list hold paths as libclang spells them. A reader whose flags spell the same header another way would give other places, so equal spellings are part of what makes a read exact. The documents' current limit, that `cove run p/main.cove` and `cove run main.cove` inside `p/` read the headers again, thus remains for a program's own headers and goes for std's.

[^superset]: The lookups of a file are those of every parse of this run that read it, whichever branch of an `#if` each took. An `#include_next` is checked from the first `-I` directory, not from after the one it started from. Each extra lookup only makes the check stricter. The two `-I` lists, the writer's and the reader's, give the same found list only if they put the same existing files in the same order, so a plain `#include` and an `#include_next` both resolve as they did. A lookup from the including file's directory covers a header added beside the including one, which clang searches first for `"…"`. For `<…>` the extra lookup is needless but harmless.

[^has-include]: Surveyed on 2026-12-22: no `__has_include` with a macro argument in `/usr/include` or in clang 20's own headers. std's headers test one name, `<linux/close_range.h>` in `bits/unistd_ext.h` (`research/check-speed.md`, 6.4). An occurrence in a comment is scanned too, which can only add lookups or, at worst, keep one C file out of the cache.

[^in-memory]: `research/check-speed.md` 6.3 found the sections of two programs byte-identical once the generated C's directory was masked. That directory appears only as `_path`, the file of the probe structs and their members. No header can be named `cove-c-headers.c` without a directory, since clang names every header it finds by its search directory, and a `-include` of a file of that name would clash with cove's own in-memory file anyway.

[^w-flags]: `clang-20 -### -fsyntax-only` with each `-W` flag of `tests/run.sh`'s `STRICT_C` and a few more added nothing to the cc1 command but the flag itself, except `-Wwrite-strings` (adds `-fconst-strings`) and `-Wframe-larger-than=` (adds `-fwarn-stack-size`). A test with `_Generic(("x"), char *: 1, const char *: 2)` confirmed that `-Wwrite-strings` changes the literal's type. Dropping the other `-W` flags from the key would save one cold read per C file per run in `make test`, and would need a list of flags whose effect clang's driver may change. `research/check-speed.md` found strict and plain sections identical for `auto_deref` only because none of its sections types a string macro.

[^identity]: In the merges since 2026-11-20, 117 of the 149 that changed `src/` changed a file compiled into the header reader or what it calls (`research/check-speed.md` 6.3). A version number bumped by hand instead of the digest would give stale, wrong sections the first time someone forgets it.

[^answers]: `ContextRecord::digest` already holds the key, the context's key and its files with their digests, so a file per digest needs no other key. Merging keeps the answers other programs asked about a shared C file, such as std's modules' own questions, which every program importing them asks again. A file per key, read and written whole by every program, would have been a few lines shorter, but every check would rewrite it and lose more of the others' answers.

[^atomic]: `lock_build`'s `flock` ([src/project/test_runner.cpp:399](src/project/test_runner.cpp#L399)) is the precedent for locking, but a lock would make parallel checks wait on each other's reads and writes. A rename is atomic within one directory, so readers never wait and never see half a file.

[^silent]: The caches only save time. No test relies on the header cache's `cannot write` error. A cache in a shared directory can also be removed by another process, as `tests/run.sh` does when the run stamp changes, which must not fail a check.

[^limit]: Measured sizes (`research/check-speed.md` 6.2): 3.4 MB for a program importing `std::io`, 29 MB for all of std per key. `make test` uses about six keys per run stamp (strict and plain debug, release, UBSan, the host's wider instruction sets, the cross targets), plus the contexts of programs with headers of their own: a few hundred MB. A user's cache holds a few keys. Pruning by write time needs no write on read, so the tests that check that a warm run leaves the cache alone keep working. A key that an upgrade of cove left behind is written last before the upgrade, so it goes first.

[^run-stamp]: The run stamp holds the cove executable, `tests/run.sh`, the environment, dpkg's status and the files of `/usr/local` and of the `PKG_CONFIG_PATH` packages (`tests/run.sh` `run_stamp`), so it changes whenever a header could newly be found in a system directory, the gap the lookup check leaves. `lib/` is not in it, so a branch that changes only std starts warm. `research/check-speed.md` section 7 found 30 % of branches change `lib/` but not `src/`. Each of std's runs in `make test` has flags no other check has, so without the kept directory each reads its headers cold, 25 to 27 s, even with run-wide sharing. An earlier "seed" of the cache was measured and dropped (`.agents/ssot/tests.md`, 2026-12-22) because its keys never matched across programs; removing the `-I` directories from the key is what makes them match.

[^thrash]: Keeping both versions would need the lookups' result in the file name, which the reader cannot compute before it has read the section's lookups. Programs with a header that shadows a system one are rare, and each overwrite is only a cold read.

---

## Implementation Notes

- **Size (pending user review):** `src/` grows by 206 code lines and 333 lines in all by the plan's formula (+338 −132 code lines), against the budget of 135 and 230: 71 code lines (53 %) over, a little past the half of the budget at which a worker stops; the audit's fixes are what took it past, and the run went on so that the audit could finish. The first pass came to 191; the two audit rounds' lookup fixes added 29, and simplifications took 14 back: a plain set of grown answers files in place of a struct, the names a file tests kept in `_looks` as lookups from no directory rather than in a map of their own, and a temporary file renamed whatever its write gave, as a file cut short fails its digest line. The plan's estimate left out the members, constants and includes (about 35 code lines) and counted the new functions tighter than the conventions' braces and blank lines allow; `prune_cache` was trimmed to one `stat` per file. Question: accept the overrun, or name what to cut — chose to keep it, because every piece the plan lists is there once and no rule is written twice.
- **The command line's own `__has_include` through a macro:** the plan puts the command line's tests into `_looks[""]` but did not say what a `-D` macro whose value tests a name it does not spell does. Such a run keeps no cache at all (`_key` empty), as every context reads the command line, which is the context rule applied to the one file all contexts share.
- **`prune_cache`** reads each file's size and modification time with one POSIX `stat` instead of `directory_entry::file_size` and `last_write_time`, so one error check covers both; times compare by seconds, ties by size and path.
- **More files named the old caches** than the plan's table lists: `tests/project/test_c_probe.sh` (its own `XDG_CACHE_HOME`; `caches` lists the `#if` cache and the answers files; a header's edit now adds two entries, the rewritten `#if` cache and a new answers file, as the old answers file stays under its old digest), `src/backend/c_probe.h`'s doc comment, `docs/rationale/checked-macro-calls.md`, `docs/rationale/exact-parameters.md`, and `.agents/ssot/checked-names.md`, `macro-calls.md` and `enum-types.md`; the plan's last grep covers them.
- **`test_c_header_cache.sh`:** row 4's included header is `_b.h`, not `b.h`, as strict visibility hides a public sub-header's names in a single-file emit; row 6 greps the cache for `p6/h.h` rather than `base`, as row 5's sections, under the same context key, name `base`; the warm-equals-cold cases remove the cache before their cold run, since the shared cache would otherwise make the "cold" run warm; the old `cove run` per-build-directory case became rows 7, 9 and 10.
- **`__has_include` shims:** the plan's survey found no `__has_include` with a macro argument, but newlib's `sys/cdefs.h` defines `__has_include(x)` as `0` under `#ifndef __has_include`, and C++ headers (fmt, vulkan-hpp, LLVM's) define the same or wrap it in a macro. A C file that reads such a header is never cached, which costs a parse per run and never a wrong read.
- **Test-first:** the first draft of the code came before the rewritten `test_c_header_cache.sh`; the script was then run against main's release cove, where it fails at its first assertion (no section file), and passes on the branch.
- **`make docs`** does not run in the worktree, whose `build/docs-venv` links the main tree's venv, older than the worktree's `tools/mkdocs/requirements.txt`; `build/docs-venv/bin/mkdocs build --strict` passed.
- **Questions settled by the orchestrator as the plan recommends (pending user review):** the compiler's own system directories and `-isystem`, `-iquote` and `-idirafter` stay unchecked, recorded as the narrowed gap; cache read and write failures are silent; a fixed 1 GiB cap, oldest written first; `make test` keeps the cache per run stamp between runs, `make test-checked` only within its run; the cove binary's digest stays in the key; old per-directory cache files are left for `cove clean`.

### Measurements (2026-12-22, release cove, median of three)

| What | Branch | main (release cove of 10:22) |
|---|---|---|
| `emit tests/run/auto_deref/main.cove`, new `-d`, empty cache | 1.26 s | 1.30 s |
| the same, after `tests/run/type_argument_inference` filled the cache | 0.12 s (plan: 0.25 to 0.4) | 1.30 s |
| the same emit again | 0.10 s (plan: at most 0.10) | 0.10 s |
| first `cove run` of a program importing `std::io`, empty cache | 1.43 s | 1.45 s |
| first `cove run` of another such program, after the first | 0.25 s | 1.43 s |
| `cove check --tests` in a copy of `tests/std`, empty cache (reads what `cove test` reads before its first compile) | 24.9 s | 25.0 s |
| the same in a second copy, after the first | 1.6 s | 26.7 s |

`note_unit`'s extra walk of each unit's top-level cursors costs nothing measurable: cold and warm `auto_deref` emits are as fast as main's.

### Audit round 1 fixes

Round 1 found that the lookup check missed three ways a header finds a file, while the documents claimed it covered them. Each fix states its invariant, and `test_c_header_cache.sh` gained a case that failed on the round-1 cove before the fix:

- **A name a macro tests is looked up from every file's directory.** Invariant: for every name any file of a C file tests with `__has_include`, and for every directory a file of that C file lies in, the section holds that lookup, since clang tests the name where the macro holding the test is used, which can be another file than the one that spells it. Case `p11`: `x/def.h` defines `HAVE_FOO` as `__has_include("foo.h")`, `y/use.h` uses it, and a new `y/foo.h` must be noticed. The case runs `cove check`, as `cove emit` warned on the round-1 cove too, through a path not traced, while `cove check` did not.
- **A macro that stands for `__has_include` keeps the C file out of the cache.** Invariant: a file whose text has `__has_include` not followed by `(` on a line that `#define`s is a file that tests names Cove cannot tell (`_unknown_lookups`). Case `p12`.
- **`CPATH` and `C_INCLUDE_PATH` directories are searched, not keyed by value.** Invariant: `found_digest` looks every name up in each directory libclang's driver adds from these variables, after the `-I` ones, so a header created in one is noticed; the key no longer holds the values, which the lookups now cover. Case `q`: a `stdio.h` added to a `CPATH` directory must be read.

### Audit round 2 fixes

- **`C_INCLUDE_PATH`'s value is back in the key.** Invariant: two runs share a section only when each header it lists is a system header in both or in neither, since clang drops a system header's errors and `CName::system` is stored. `-isystem` flags are in the key by value, and `C_INCLUDE_PATH`'s directories are system ones in the same way, so its value joins the key; its directories stay in `_include_dirs`, so a header created in one is still noticed. `-I` and `CPATH` directories are both user directories, searched in that order, which `found_digest` records. Case `r`: a section written with a directory in `C_INCLUDE_PATH` is not read with it in `CPATH`, where its header's error shows.
- **A `#define` continued with `\` is one line to the alias scan.** Invariant: the scan judges an occurrence of `__has_include` by its logical line, as the preprocessor does, stepping back over each line that ends in `\`. Case `p13`.
- The comments of `_include_dirs`, `found_digest`, `name_unsaved_headers` and `cache_key` now name the `CPATH` and `C_INCLUDE_PATH` directories.

### Audit round 3, the last the cap allows

Round 3 closed `C_INCLUDE_PATH` and the comments, and left the alias scan partial: a `#define` continued by `\` with blanks or a CR after it, or through a comment, still hides an alias, and a direct `__has_include` whose `(` follows a comment or a line break (found later, there since the first pass) is not seen either. All share one cause, a scan of raw text rather than of the preprocessor's tokens. The rounds being spent, these are recorded as a gap in `.agents/ssot/c-headers.md`, in the Limits of `docs/build/compiling.md` and in `has_include_names`'s doc comment, and the narrower claims no longer say more than the code does. Pending user review: close the gap by scanning libclang's tokens of each file that spells `__has_include` (about the size of the text scan it replaces), or keep the gap line — chose the gap line, because the cap was reached and such headers are rare.

### Full make test (2026-12-22)

`make test FRESH=1` through the guard on the first pass, rebased on main 9caf3bce: 722 passed, 0 failed, 0 skipped, in 9 min 44 s, its checks' times summing to 1,229 s. The baseline, main's last release run with all 14 std runs (the sanitized-o1 worktree's `final-fast.log`), was 713 passed in 9 min 10 s, summing to 1,540 s. The wall time did not fall because the run's new stamp started with an empty cache and the std runs, each under flags of its own, stay about 50 s each; the summed time fell by a fifth. The run stamp's cache held 904 MB after the one run, against the plan's expectation of a few hundred MB and close to the 1 GiB cap at which pruning starts. The run stamp also changed once between the full run and a later targeted run, which removed the kept cache; the cause was not found.

After the audit, `make test FRESH=1` through the guard again: 722 passed, 0 failed, 0 skipped, in 10 min 33 s, the checks' times summing to 1,322 s. That run had at most 2.1 GB to share among its checks (MemFree less 2 GB under WSL, with other sessions' work on the machine), so its wall time compares with neither run above. Its run stamp's cache held 905 MB at the end.

### The text scan replaced by libclang's tokens (2026-12-22)

The gap audit round 3 left, a `__has_include` test hidden from the text scan by a comment or a `\` line break, was closed by the orchestrator's decision under the project's exactness rule rather than recorded: `has_include_names` now reads libclang's tokens (`clang_tokenize`, comments kept) of each file whose text, once `\` line breaks are removed (`unspliced`), holds one of its hints, and of the in-memory file's `-D` lines in `note_unit`, which replaces the constructor's scan of the command line. Three more audit rounds of the fix found where the raw tokens and the preprocessor read a file differently, or where a file is looked up in a way the tokens cannot tell, and each now returns false, with a row in `test_c_header_cache.sh`'s `splits` loop that failed before: a `/*` in a `#warning` or `#error`, a `<…>` name holding a literal's or a comment's start (also after `%:include`), `__has_embed` and `#embed`, a `<…>` test name whose words clang expands (in a macro's definition or arguments), a `??` (trigraphs before C23), the pragma words `dependency` and `include_alias`, and a macro of clang's own command line that spells a test (`-Wp,-D`, `--define-macro`). The last round's regression, a module path or header name holding `dependency` turning the cache off through the in-memory file's header lines, is fixed by reading only its first `_command_line.size()` bytes. A test that `##` pastes together stays a recorded gap, pending user review: libclang does not report it, and closing it means walking each conditional's macro expansions. Size, pending user review: the fix adds 90 code lines (+122 −32) and 123 lines in all to `src/`, so the branch now grows `src/` by 296 code lines and 459 in all against 5b054aba, against the budget of 135 and 230; the aim of no growth was not met, as each audit round's case needed its own rule.

### Include tests made uncached rather than tracked (2026-12-22)

By the orchestrator's decision, the token reading of `has_include_names`, its hints, the lookups from no directory that `looks_of` multiplied by each file's directory and the tokenizing of `<command line>` macros are gone, as each audit round had added a rule per case. The decision as given, to keep no C file whose headers spell `__has_include` at all, was measured first and would have dropped nearly every C program from the cache: clang 20's own `stddef.h`, `stdint.h`, `stdarg.h`, `limits.h`, `float.h` and `inttypes.h` test `__has_include_next(<…>)`, and glibc's `unistd.h` always includes `bits/unistd_ext.h`, which tests `__has_include ("linux/close_range.h")`. So one shape stays tracked, and everything else is not kept: `tested_names` reads each file's text, once its `\` line breaks are removed, and adds a lookup from the file's directory for each plain test on an `#if` or `#elif` line after no macro call (`("name")` or `(<name>)`, the name holding no `'`, `"`, `\`, `?`, `//` or `/*`), passes an ask after `defined` or on an `#ifdef` line, and returns false for any other test and for the words `embed`, `__has_embed`, `dependency`, `include_alias` and the trigraph `??/` anywhere, comments and strings included. A C file one of whose files it returns false for is not kept; flags whose text, `-D` lines included, spells a test or such a word turn the cache off in `cache_key`. Of std's 295 header files on this machine, the seven that test names all keep their sections; of 4,370 C headers under `/usr/include` (C++ trees left out), 23 are no longer kept, mostly for a comment's `dependency` or `embed` (`elf.h`, `dlfcn.h`, glib, GTK, freetype) and newlib's `__has_include` shim, which costs those programs a parse per run and is never wrong. Among them are GLib's `gatomic.h` and `gmain.h`, whose comments say "dependency", so no GLib or GTK program is kept, and glibc's `bits/statx.h`, whose comment names `__has_include` and which `sys/stat.h` includes under `_GNU_SOURCE`. Pending user review: accept that cost, or tell comments apart, which needs reading literals and the raw text of `#error` and `#warning`, as the token reading had come to — chose to accept it, as the decision prefers a word list to parsing and the cost is a parse per run, never a wrong read. Counting `??` anywhere, as the token reading did, would have dropped 25 more, `png.h`, `GL/gl.h` and GLib's `gmacros.h` among them, for `??` in comments; only `??/` joins lines, and a test's name holding a `?` is not plain, which covers the other trigraphs.

`test_c_header_cache.sh`: p11, p12 and p13 became rows of the `splits` loop, which now keeps the first two rows (tests a `\` line break splits) and asserts every other row is not kept: a test behind a comment, a `-D` flag's test, tests in macros' definitions, a test in a macro call's arguments, a comment's `embed`, `__has_embed`, `#embed`, a trigraph and the `-Wp,-D` and `--define-macro` flags; the rows that only exercised the token reading (`\` with a blank or CR in a macro, a `/*` in `#warning`, `%:include`) went. `p1` now imports `unistd.h` too and asserts that `stddef.h`'s and `bits/unistd_ext.h`'s sections are kept.

The gap stays one line, pending user review: a test that a macro's expansion forms, by `##` (`CAT(__has_, include)("foo.h")`) or as a `<…>` name in the arguments of a call a macro's expansion opens, is not seen. No short word list closes it: the pieces of a pasted word can be split anywhere, and keeping every file that spells `##` out of the cache would drop glibc's `sys/cdefs.h` and with it every C program.

Size: `src/` now grows by 251 code lines and 399 in all against 5b054aba (+384 −133 code lines), from 296 and 459 before this change, against the budget of 135 and 230; this change removed 45 code lines and 60 in all, the three audit rounds below included (240 and 374 before them). Pending user review: the remaining overrun is the plan's own pieces (the shared directory, atomic writes, pruning, the answers files, the lookups and the `CPATH` and `C_INCLUDE_PATH` directories) as the first pass and audit rounds 1 and 2 left them.

Audit round 1 of this change found two shapes the text check read otherwise than clang, a regression and two overclaims, each now fixed with a `splits` row that failed before: a test after a `*/` on its line, where a comment continues the directive of the line before (`#if /*` then `#ifdef */ __has_include("extra.h")`, which clang reads as an `#if`), returns false; a word followed by a comment or a form feed or vertical tab before its `(` counts as a macro call (`ID/**/(__has_include(<extrax.h>))`); a `--config` file, whose `-D` flags the removed scan of `<command line>` macros had caught and whose flags the key never held, turns the cache off; and the documents now say "most" C programs, naming `dlfcn.h`, `elf.h`, GLib and `sys/stat.h` under `_GNU_SOURCE` as not kept. A path word in the flags, such as `-isystem /opt/embed/include`, turning the cache off was left as documented, as it only costs time.

Audit round 2 found two more shapes and an overclaim, fixed with `splits` rows: a call opener the scan's ASCII words do not read (a macro named `F$`, a UTF-8 or `\N{…}` name, a NUL before `(`) hid a `<…>` test's expanded words, so a test after a `$`, `\`, control or non-ASCII byte on its line now returns false; a test of an absolute name, which `found_digest` looked up under each directory rather than at its own path, is no longer plain; and the gap line now names a pragma word that `##` pastes together in a `_Pragma` too. Its advisory, flags that make clang read module maps (`-fmodules`, `-fmodule-map-file=`, `-fimplicit-module-maps`) or a VFS overlay, now turns the cache off as `--config` does.

Audit round 3, the last, found two more, both fixed with `splits` rows: an ask after `defined` was skipped on any line, while clang reads `defined` only at the top level of an `#if` or `#elif`, so inside a call, where a `##` can paste it away, or on a `#define` or `-D` line, the test was made unseen; the ask now counts only on an `#if` or `#elif` line after no macro call, and one in a call a macro's expansion opens joins the gap line. And MSVC's rules (`-fms-compatibility`, a Windows MSVC target), under which clang looks a quoted name up from every file of the include stack, which the removed lookups from every file's directory had covered for tests by accident and which `#include` lookups never were, now turn the cache off, by the words `ms-compat`, `msvc`, `windows` and `win32` in the flags.

### User review (2026-12-22)

The user accepted the branch as it stands: 251 code lines against the budget of 135, the one gap line for a test or pragma word that a macro's expansion forms, and the C headers whose hint words in comments leave them uncached. The six questions settled as recommended stand as the user's decisions: system, `-isystem`, `-iquote` and `-idirafter` directories unchecked; silent read and write failures; the fixed 1 GiB cap, oldest written first; `make test` keeping the cache per run stamp; the cove binary's digest in the key; old per-directory cache files left for `cove clean`. The cap stays at 1 GiB, although one `make test` stamp fills about 905 MB.
