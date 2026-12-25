# One Path for the Questions About C — Implementation Plan

## Overview

Cove asks libclang about C through `CReader::ask` ([src/sema/c_headers.h:472](../src/sema/c_headers.h#L472)), which keeps every answer in one cache. Three questions still go through [src/backend/c_probe.cpp](../src/backend/c_probe.cpp), a file written when each question started a separate compiler:

1. **Which lines a module's `#if`s keep.** It has its own parse, its own cache file (`cove-c-kept.cache`) and its own check of that file.
2. **What C knows of a name nothing declares.** All names are asked in one batch, and the answers go through three `Program` fields.
3. **A Cove enum's underlying type.** The checker asks through a callback that `src/main.cpp` passes in.

This plan makes each an ordinary question, asked where its answer is needed, and deletes `c_probe.cpp` and `c_probe.h`.

It also fixes a silent wrong result. With `#if __has_include("extra.h")` in a `.cove` file, creating `extra.h` in a `-I` directory changes nothing until `cove clean`. `__has_embed` does the same. So does the list of names that `cove check --names` prints, which completion and the notes on unknown names read. All three were run on the current release build.[^stale]

**Size budget (hard), `src/`:** at most **340** added lines, and at least **250** more lines removed than added. All lines count: code, comments, blank lines and lines with only a brace. The estimate is 310 added and 610 removed. `## Verification` has the command. If a limit is passed, stop and report.

---

## Architecture Decisions

### The `#if` question comes after the headers are read

`read_declarations` ([src/sema/module_names.cpp:163](../src/sema/module_names.cpp#L163)) lexes every module and calls `reader.read()`. Then, in its existing loop over the modules, it decides one module's lines directly before it parses that module's declarations.

The new order holds because nothing between the old place and the new one reads the kept or skipped lines:

| Reader | Reads the lines | Effect of the new order |
|---|---|---|
| `CReader::read` | no: it uses only import sections | none |
| Import section and module graph | no: they are done before lexing | none |
| `parse_module_declarations` | this module's tokens only | the module is decided just before |
| `collect_declarations`, `collect_tests`, the bodies, `cove fmt`, the index's `skip` lines, the printer | yes, after the loop | none |
| `ModuleNames::read_modules` (the names lists) | through `read_declarations` | none |
| `check_unloaded_files` (`cove test`) | yes, without reading headers today | must read them first, see below |
| `--watch`'s file list | no: it lists files | the headers are in `Context::files`, also after a header error |

Deciding inside the loop matters for speed. libclang keeps one parsed C file at a time, so the parser's first questions about the module reuse the parse that the `#if` question made.[^order]

### A marker declaration after each directive tells what is kept

The question's text is a marker, then each preprocessor line of the module followed by one more marker. A marker is a declaration, `extern int __cove_kept_<i>__;`. The lines after directive `i` (counted from 1) are kept exactly when marker `i` exists in libclang's answer.

```c
extern int __cove_kept_0__;
#ifdef FAST
extern int __cove_kept_1__;
#else
extern int __cove_kept_2__;
#endif
extern int __cove_kept_3__;
```

Without `-DFAST`, markers 0, 2 and 3 exist, so the lines after `#else` and after `#endif` are kept. A `#pragma` is written as an empty line, as today. Each directive is indented to its column in the source, so libclang's columns are the source's.[^markers]

### Two forms of the question: one to keep, one with places

- The **plain form** holds no line numbers. Moving the directives down a line gives the same text, so the kept answer still serves.
- The **placed form** has `#line <n>` before each directive, with `n` its line in the `.cove` file. libclang then reports errors at the source's own lines. Its answer is never kept across runs.

`CReader::decide_lines` asks the plain form first. It asks the placed form when the plain answer has a problem. It asks only the placed form when the directives reach the macro `__LINE__`, whose value the plain form would get wrong.

| Directives | Asked | Kept across runs |
|---|---|---|
| `#ifdef FAST` … `#endif` | plain | yes |
| `#if 1`, `#error one`, `#error two`, `#endif` | plain, then placed: two errors, each at its line | the plain answer only |
| `#if __LINE__ > 5` | placed | no |
| `#if HERE`, with a header's `#define HERE __LINE__` | placed | no |
| `#if __has_include("extra.h")` | plain | no |

### An answer that depends on a missing file is not kept

A module whose own directives test for a file is asked in every run. `tested_names` ([src/sema/c_headers.cpp:546](../src/sema/c_headers.cpp#L546)), the rule the header cache already uses for a header's text, decides that. The answer is kept only when `tested_names` returns true and finds no test.

| Own directive | `tested_names` | Kept |
|---|---|---|
| `#if defined(__AVX2__)` | true, no test | yes |
| `#ifdef __has_include` | true, no test: it asks whether the test exists | yes |
| `#if __has_include("extra.h")` | true, one test | no |
| `#if __has_include(CONFIG)` | false | no |
| `#if __has_embed("logo.bin")` | false | no |
| `#error "missing dependency"` | false, for the word `dependency` | no, which only costs a question |

Asking again is exact in every directory, the compiler's own included. It costs one question, about 35 ms with a large set of headers. No module of `lib/std` or `tests/std` has such a test.[^not-looked-up]

A macro that comes from a header needs no rule here. An edit of the header, or a new header found first, changes `ContextRecord::digest`, which every answer is kept under. A header that hides `__has_include` in a macro keeps its whole C file out of the cache already.

### The names lists learn of a module's own tests

`ModuleNames` keeps what the importable modules declare, with a stamp of what the reading looked up (`CReader::lookups` and `unknown_lookup_dirs`). Those two know only the headers' lookups. `note_own_tests` therefore records a module's own tests in the same two members, `_looks` and `_unknown_lookups`, under the key `_path`, the in-memory C file. No context's record reads that key.

`read_modules` also has to leave its own `c_dir` out of the stamped directories, as it leaves out `_c_dir`, because cove writes there while it asks.

### `ask` makes the directory of the generated C

libclang keeps a parsed set of headers for the next question only when the main file exists on disk. `ask` creates that file, but not its directory. Today the write of `cove-c-kept.cache` happens to create the directory early in a first `cove check`. Without it, a cold `cove check --tests` of `tests/std` took 22.9 s in place of about 15 s.[^directory]

So `ask` creates the directory before it creates the file. The directory stays, empty, as `build/` already holds it after a build.

### `cove test` reads the headers of files it does not load

`check_unloaded_files` ([src/main.cpp:1019](../src/main.cpp#L1019)) loads the files that hold a `[[test]]` or `[[bench]]` mark but that no test build loads. It calls `reader.read()` when some loaded module has a preprocessor line, then `decide_lines` for each module, then `reader.save()`. This is rare, and the sections come from the shared header cache when warm.

It never turns a passing `cove test` into a failing one, but for a name that an `import c` list gives and no header has.[^unloaded]

### One function answers for a name nothing declares

`c_name_answer(program, module, path)` in `src/sema/names.cpp` asks `CReader::name_question` for a path that name resolution placed nowhere, and gives nullopt for any other path. Its readers today search `Program::c_name_answers`, and all of them move:

| Reader | Today | After |
|---|---|---|
| `Checker::c_name_type`, `holds_undeclared`, the check of a macro's arguments, `lower_named` | `Checker::c_answer` (5 calls) | `c_name_answer` |
| `report_names` for an Unknown finding | `answers.at(…).at(…)` | `c_name_answer` |
| `report_untold` | the map, by the callee's name | `c_name_answer`, by the callee's path |
| `Indexer::builtin_names` | the map, by name | `c_name_answer` |
| `report_unknown`, for the header to import | `Program::c_library_headers` | `MacroAnswer::note` of the same question |

`unknown_names`, `probe_c_names`, `Checker::c_answer` and the fields `c_name_answers`, `c_names_problem` and `c_library_headers` go. The only problem that means "cannot tell" is `UNPARSED_FLAGS`, so the messages use that constant.

### The checker asks for an enum's type itself

`decide_enum` ([src/sema/check_constant.cpp:956](../src/sema/check_constant.cpp#L956)) calls `_program.c_reader->ask`, as the checker does elsewhere. `EnumQuestion`, `EnumAnswer`, `EnumTypeAnswers` and `Checker::_answers` go. The text is unchanged. `attributes_text` moves from the backend's `c_printer` to `src/sema/types`, beside `c_integer_text`.

### Precedent

All three follow `CReader::returns` and `CReader::name_question` ([src/sema/c_headers.cpp:5353](../src/sema/c_headers.cpp#L5353)): a function that writes C and hands it to `HeaderReader::ask`, with `keep = false` where the answer reads something the cache cannot check.

### Intended changes of output

Everything else stays byte-identical.

1. A test for a missing file is decided anew, in every command.
2. An error in an indented directive has the column of its place in the source: `  #error one` gives column 4, not 2.
3. With flags libclang cannot parse, a file with an `#if` gets the message a file without one gets, `libclang cannot parse C with the build's C flags`, without a place. The flags are at fault, not the line.
4. A header that does not compile is reported without the file's own `#error` lines, which come in the next run.
5. An error in one module's directives no longer hides the directive and declaration errors of the other modules.
6. A header error in a file that `cove test` does not load is reported also where the file's mark is not under an `#if`.
7. `cove-c-kept.cache` is no longer written.

---

## Public API

`src/sema/c_headers.h`:

```cpp
struct MacroAnswer {
    // … as today, and:

    /** An error of the question's own C, at its place there, with `#line` applied. */
    struct Error {
        unsigned line = 0;
        unsigned column = 0;
        std::string text;
    };

    /** Every error of the question, in order; empty in an answer an earlier run kept, which has only `problem`. */
    std::vector<Error> errors;

    /** The conditionals question (CReader::decide_lines): `1` at `i` when marker `i` exists, else `0`; else empty. */
    std::string kept;
};

class CReader {
    /**
     * Ask which lines the conditionals of `module` keep, after its C file, and drop the others (drop_skipped_lines).
     * Asks nothing for a module without a conditional or an `#error`. Needs `read` first.
     *
     * @returns false after reporting libclang's errors at their places.
     */
    bool decide_lines(Module &module);
};
```

Removed there: `CReader::kept_lines`, `directive_chunks`, and `headers_source` from the header (it stays in the `.cpp`, in an unnamed namespace).

`src/sema/names.h`:

```cpp
/**
 * libclang's answer for `path`, a name that name resolution placed nowhere (NameProblem::Unknown), asked after
 * `module`'s C file; nullopt for any other path (spec 2.4).
 */
std::optional<CAnswer> c_name_answer(const Program &program, const Module &module, const NamePath &path);
```

Removed there: `unknown_names`.

Changed signatures:

```cpp
bool read_declarations(Program &program, CReader &reader);  // src/sema/module_names.h
bool check_types(Program &program);                         // src/sema/check.h
void Checker::decide_enum_types();                          // src/sema/check_internal.h
std::string attributes_text(const Attributes &attrs);       // src/sema/types.h, from src/backend/c_printer.h
```

---

## Internal Structure

`src/sema/c_headers.cpp`. The names of the locals are free; the order of the calls is not.

```cpp
/** Note the files `text`, a module's own directives, tests for, for lookups; true if it tests for none. */
bool HeaderReader::note_own_tests(const std::string &text) {
    std::set<Look> tests;
    bool told = tested_names(text, directory_of(_path), tests);
    bool none = tests.empty();
    _looks[_path].merge(tests);

    if (!told) {
        _unknown_lookups.insert(_path);
    }

    return told && none;
}

bool CReader::decide_lines(Module &module) {
    // `first`: the first token that is a conditional directive or an `#error` (first_decided of c_probe.cpp).
    // None: return true.
    HeaderReader &reader = _state->reader;
    std::string plain = conditionals_question(module, false);
    bool keep = reader.note_own_tests(plain);
    bool reads_line = std::ranges::any_of(c_identifiers(plain), [&](std::string_view name) {
        return names_through(module, std::string(name)).contains("__LINE__");
    });
    const MacroAnswer *answer = reads_line ? nullptr : &reader.ask(module, plain, {}, nullptr, false, keep);

    if (answer == nullptr || !answer->problem.empty()) {
        answer = &reader.ask(module, conditionals_question(module, true), {}, nullptr, false, false);
    }

    if (!answer->problem.empty()) {
        // error(module.file->path, line, column, text) for each of answer->errors; with none, one error at `first`:
        // "Cove needs libclang to tell which lines '#if' keeps, and libclang reports: <problem> (spec 2.4)".
        // Then stop_since(<error_count() before>) and return false.
    }

    // kept[i] = marker i + 1 exists, for each of module.directive_lines; then drop_skipped_lines(module, kept).
    return true;
}
```

`src/sema/names.cpp`:

```cpp
std::optional<CAnswer> c_name_answer(const Program &program, const Module &module, const NamePath &path) {
    // nullopt unless a finding of `module` has this `path` and NameProblem::Unknown (the test in Checker::c_answer).
    const std::string &problem = program.c_reader->name_question(module, path.segments[0].name).problem;

    return problem.empty()                 ? CAnswer::Known
           : problem == BUILTIN_NOT_CALLED ? CAnswer::Builtin
           : problem == UNPARSED_FLAGS     ? CAnswer::CannotTell
                                           : CAnswer::Unknown;
}
```

---

## Ordered Implementation Steps

Build with `make PROFILE=release` after each step from 1 on. Each step compiles.

0. **Keep the old compiler for comparison.** Before the first edit, run `make PROFILE=release` in the worktree and copy the binary: `cp build/release/cove build/release/cove-old`. It stays in the same directory, so it finds the same `lib/`. Record the times of `## Verification`, Times, with it.

1. **Move `attributes_text`.** Cut it from [src/backend/c_printer.cpp:1021](../src/backend/c_printer.cpp#L1021) and [c_printer.h:69](../src/backend/c_printer.h#L69) into `src/sema/types.cpp` and `types.h`, beside `c_integer_text`. Add `#include "modules/imports.h"` to `types.cpp` for `join_path`. Check: `grep -rn 'attributes_text(const' src` finds one definition and one declaration, both in `src/sema/types.*`.

2. **Enum question.** In `src/sema/check_constant.cpp`:
    - Add a function in the unnamed namespace that writes the text `enum_underlying` writes ([src/backend/c_probe.cpp:273](../src/backend/c_probe.cpp#L273)), from the definition, the values and the head. Copy the text exactly, since the cache key holds it, and move its comment.
    - In `decide_enum`, when nothing blocks, ask it with `_program.c_reader->ask(*module, text, written.tags, nullptr, true)`. Set `tag.underlying` and `tag.enum_typed_constants` by the rules at the end of `enum_underlying`: the too-large type, and the `libclang gives no underlying type of '…': …` reason.
    - Drop the parameter of `decide_enum_types` and of `check_types`, the member `_answers`, and `EnumQuestion`, `EnumAnswer` and `EnumTypeAnswers` in `src/sema/check.h` with the includes only they need.
    - In `src/main.cpp`, delete the `enum_type` lambda and call `cove::check_types(program)`. Delete `enum_underlying` from `c_probe.{h,cpp}`.
    - Check: `grep -rnE 'EnumQuestion|EnumAnswer|EnumTypeAnswers|enum_underlying' src` finds nothing.

3. **Name question.**
    - Add `c_name_answer` to `src/sema/names.{h,cpp}`. Delete `unknown_names`.
    - `report_names` calls `report_unknown` and `report_untold` without the answers map. `report_unknown` gets its `CAnswer` from `c_name_answer` with `*finding.path`, uses `UNPARSED_FLAGS` for the reason of `CannotTell`, and takes the header from the note of `name_question(module, name)`, as `probe_c_names` does ([c_probe.cpp:223](../src/backend/c_probe.cpp#L223)), only when the finding is not a type.
    - `report_untold` takes the program and the module, and asks `c_name_answer` with `*finding.callee` only when the callee has no `c_decl`.
    - Replace the calls of `Checker::c_answer` in `src/sema/check_expr.cpp` and `src/sema/check_type.cpp`, then delete it.
    - `Indexer::builtin_names` ([src/sema/index.cpp:566](../src/sema/index.cpp#L566)) becomes one loop over the findings that asks `c_name_answer` for each Unknown one.
    - Delete the three fields from [src/program.h:410](../src/program.h#L410) on, and the batch in `src/main.cpp:778-786` with its comment. Delete `probe_c_names`.
    - Reword the comment of `CAnswer` in `src/program.h` and of `INCLUDE_HEADER` in `src/sema/c_headers.h`, which name `probe_c_names`.
    - Check: `grep -rnE 'unknown_names|probe_c_names|c_name_answers|c_names_problem|c_library_headers|c_answer\(' src` finds nothing.

4. **The conditionals question, beside the old one.** In `src/sema/c_headers.{h,cpp}`:
    - Add `MacroAnswer::errors` and `MacroAnswer::kept`.
    - In `read_answer` ([src/sema/c_headers.cpp:4421](../src/sema/c_headers.cpp#L4421)), read the column with the line. Where `error_lines.insert(line)` stands, also append to `errors`. In the loop over `tops`, set `kept[i]` to `1` for a variable named `__cove_kept_<i>__`, growing the string with `0`.
    - In `encoded` and `decoded`, add a line `kept <text>`, `-` for empty, as the `accesses` line does. Do not write `errors`. Add the line to the doc comment of `encoded`.
    - In `ask`, before `std::ofstream(_path)`, create `_path`'s parent directory when `preamble` is true, ignoring an error.
    - Add `conditionals_question(module, placed)` in the unnamed namespace, `HeaderReader::note_own_tests` and `CReader::decide_lines`. Include `parse/parser.h` for `drop_skipped_lines`.
    - Note in the comments of `_looks` and `_unknown_lookups` that `_path` stands for the modules' own directives.

5. **Switch the callers.**
    - `read_declarations`: after lexing, return false unless `ok && reader.read()`. In the loop, for each module, call `reader.decide_lines(*module)`. When it fails, set `ok` to false and go on with the next module without parsing this one. Otherwise bind and parse as today. Drop the parameters `cmd` and `c_dir`, here, in `module_names.h` and at both callers.
    - `ModuleNames::read_modules`: after `files.erase(_c_dir)`, add `files.erase(c_dir)`. Reword the comment at `c_dir`, which speaks of kept `#if` answers.
    - `check_unloaded_files`: replace the call of `decide_conditionals` with `reader.read()`, only when some module of `scan` has `directive_lines`, then `decide_lines` for every module, then `reader.save()`. Decide every module even after one failed. In place of the insert of `scan.preprocessed_files`, insert `cove::files_read(scan)` into `program.preprocessed_files`, whatever the result.
    - Reword the comments that name the old order: `generate_c`'s, `check_unloaded_files`'s, `read_declarations`'s, `drop_skipped_lines`'s in `parser.h`, `Program::preprocessed_files`'s, `report_unloaded_marks`'s in `tests.h`.

6. **Delete the old path.** Remove `src/backend/c_probe.cpp`, `src/backend/c_probe.h` and their includes; `HeaderReader::kept_lines`, `CReader::kept_lines` and `directive_chunks`. Move `headers_source` into an unnamed namespace and out of the header. Include `sema/c_headers.h` in `module_names.cpp` if it no longer comes through another header. Check: `grep -rnE 'c_probe|kept_lines\(|directive_chunks|decide_conditionals|c-kept' src` finds nothing. The local vector `kept_lines` in `drop_skipped_lines` stays.

7. **Tests.** As `## Expected Behaviour` says:
    - `tests/project/test_unseen_c.sh`: set `XDG_CACHE_HOME=$PWD/xdg` at the top, as `test_c_probe.sh` does. Replace the two checks of `cove-c-kept.cache` with one that an unchanged second `cove check` rewrites no `*.answers` file, and that one of them holds a line `kept` with a `1`. Add the table of missing files.
    - `tests/project/test_c_probe.sh`: `caches` lists only the `*.answers` files. The first check then asks for at least one file in place of exactly two, and the check after the header's edit for at least one changed file. Let the header comment say that both questions share one cache.
    - `tests/project/test_check.sh`: drop the filter of `cove-c-kept.cache` in `outputs` and the two `! -name` tests. Send the errors of `find` to `/dev/null`, as `build/` may not exist.
    - Add `tests/diagnostics/conditional_errors/` with `main.cove` and `expected.txt`.
    - Delete `tests/diagnostics/conditionals_unavailable/`. [tests/project/test_target.sh:25](../tests/project/test_target.sh#L25) checks the message that file now gets.

8. **Documents**, as `## Documentation Impact` says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Delete | `src/backend/c_probe.cpp` |
| Delete | `src/backend/c_probe.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/main.cpp` |
| Modify | `src/parse/parser.h` (comment) |
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.cpp` (not `read_exports` or `drop_unlisted`) |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check.h` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/module_names.cpp` |
| Modify | `src/sema/module_names.h` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/names.h` |
| Modify | `src/sema/tests.h` (comment) |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/types.h` |
| Create | `tests/diagnostics/conditional_errors/main.cove` |
| Create | `tests/diagnostics/conditional_errors/expected.txt` |
| Delete | `tests/diagnostics/conditionals_unavailable/` |
| Modify | `tests/project/test_unseen_c.sh` |
| Modify | `tests/project/test_c_probe.sh` |
| Modify | `tests/project/test_check.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/conditional-code.md` |
| Modify | `docs/build/commands.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `.agents/ssot/preprocessor.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/enum-types.md` |
| Modify | `.agents/ssot/generated-c.md` |
| Modify | `.agents/ssot/tests.md` |

---

## Expected Behaviour

### A file that appears later

One table-driven test in `test_unseen_c.sh`. Each row runs, creates or changes the file, and runs again without cleaning. "Run" is `cove run` on a single file that prints `has` or `no`.

| The file has | Command | Change | Before | After |
|---|---|---|---|---|
| `#if __has_include("extra.h")`, `-I inc` | run | create `inc/extra.h` | `no` | `has` |
| the same | run | delete it again | `has` | `no` |
| `#if __has_include(EXTRA)`, with `EXTRA` from an imported header | run | create the file | `no` | `has` |
| `#if __has_embed("extra.bin")`, `--embed-dir=$PWD/inc` | run | create `inc/extra.bin` with one byte | `no` | `has` |
| `#ifdef FAST`, with `flags.h` imported and found in `inc2` | run | create `inc1/flags.h` with `#define FAST`, where `-I inc1` comes before `-I inc2` | `no` | `has` |
| `#if __has_include("later.h")` around a function of a module no one imports | `cove check --names source/main.cove` | create `inc/later.h` | function not listed | listed |
| the same around a `[[test]]` in a file no test loads | `cove test` | create `inc/later.h` | passes | `… is not a test file` |

The existing test that flips `#define FAST` in `source/flags.h` covers an edited header.

### Errors in directives

`tests/diagnostics/conditional_errors/main.cove` holds the first six rows at places of its own, so one `expected.txt` checks all of them. The last two rows would hide the others, and need no test of their own.

| Directive | Error |
|---|---|
| `#error one` on line 5 under `#if 1` | `5:2: error: one` |
| `  #error two`, indented by two | column 4 |
| `#error three \` and `  more` | at the line of the `#` |
| `#error` under `#if 0` | none |
| `#if __LINE__ == <its own line>` around an `#error` | reported |
| `#if FOO(1)` with no macro `FOO` | `function-like macro 'FOO' is not defined`, at `FOO` |
| `#if 1` without `#endif` | `unterminated conditional directive`, at the `#if` |
| a stray `#endif` | `#endif without #if` |

### Unchanged

- Moving the directives by a line rewrites no `*.answers` file (`test_c_probe.sh`).
- `#pragma` lines in a function body under `-fopenmp` decide nothing (`test_unseen_c.sh`).
- `memcpy` without its header gets the note that names `string.h`. A builtin used without a call, or as a type, keeps its error.
- A Cove enum gets the same underlying type, or the same reason.

---

## Verification

**Size**, against the commit the branch starts from:

```sh
git diff --numstat main...feature/c-questions-one-path -- src |
    awk '{ a += $1; d += $2 } END { print "added", a, "net", a - d }'
```

Added is at most 340, net at most -250.

**Same output.** `build/release/cove-old` is the compiler of step 0. For each `tests/run/*/main.cove` and `tests/diagnostics/*/main.cove`, with the test's `flags` file, run in the test's directory with both compilers, each with its own `XDG_CACHE_HOME`:

- `emit -d <out>`, then `diff -r` of the two directories without `cove-c-kept.cache`, and `diff` of the two stderr texts;
- `check --index`, then `diff` of the two outputs.

Do the same once for a copy of `tests/std` with `cove check --tests --index`. Only the intended changes above may differ. Do each twice, with a cold and with a warm cache.

**Times.** On a copy of `tests/std`, with an `XDG_CACHE_HOME` of its own and nothing else running, take the median of 5 runs of `cove check --tests` with each compiler:

| Run | How | Measured before[^times] | Limit |
|---|---|---|---|
| Warm | second and later runs | 1.45 s | not above the old median by more than 3 % |
| Cold | `rm -rf build "$XDG_CACHE_HOME"` first | 15.2 s | not above the old median by more than 3 % |
| Warm, after one `#if` line of `source/math_test.cove` is changed | change it before each run | about 2.2 s | below the old median |

If the cold time passes its limit, stop and report. Do not add a second parse path.

**Targeted checks:**

```sh
make test ONLY='project/test_unseen_c project/test_c_probe project/test_c_names project/test_enum_types project/test_mocks project/test_check project/test_c_header_cache project/test_index* project/test_watch project/test_cove_test project/test_target project/test_fmt project/test_build project/test_extract project/test_vscode diagnostics/* errors/* run/* format/*'
```

`make lint` for the changed sources.

**Invariants:**

- `grep -rn 'backend/' src/sema` finds only `backend/cc.h` in `module_names.h`.
- `grep -rn 'c-kept' src tests docs/build docs/rationale ARCHITECTURE.md` finds only the sentence about old files in `docs/build/compiling.md`.

---

## Documentation Impact

No language rule changes. No page under `docs/std/` or `docs/api/` changes.

- **`docs/spec/2-modules.md`, 2.4**, the paragraph on `#define` (line 122): with flags libclang cannot parse, the build stops with an error; drop "at the file's first conditional or `#error`".
- **`docs/rationale/conditional-code.md`**, Cost: one question to libclang after the module's C file, kept in the answers cache until the module's preprocessor lines, its C file, the compiler or the flags change. A module that tests for a file with `__has_include` or `__has_embed`, or reads `__LINE__` there, is asked in every run.
- **`docs/build/commands.md`**, lines 121 and 127: the question comes after the headers are read; the answers are in the answers cache; remove the `#if` cache from the files `cove check` writes, and add that it may leave the empty directory of the generated C.
- **`docs/build/compiling.md`**, The C header cache: the answers file also holds the `#if` answers, with the exception above. Line 198 adds `cove-c-kept.cache` to the files older versions left.
- **`ARCHITECTURE.md`**, items 5 (Backend; remove the C questions there), 6 (C headers; `decide_lines`, both forms, `note_own_tests`, `MacroAnswer::kept` and `errors`), and the sentences of items 2, 3, 4, 7 and 8 that name a removed function or field. Find them with `grep -nE 'decide_conditionals|probe_c_names|unknown_names|enum_underlying|EnumAnswer|EnumQuestion|EnumTypeAnswers|c_name_answers|c_names_problem|c_library_headers|kept_lines|directive_chunks|c-kept|c_probe' ARCHITECTURE.md`; afterwards only the local `kept_lines` may be left.

`.agents/ssot/`:

- **`preprocessor.md`**: remove the known gap on the conditionals cache; it is closed. Rewrite the three plan choices of unseen-c-types for the new question. Add one gap: a file test in a module's own directive that a `##` pastes together (`CAT(__has_, include)("x.h")`) is not seen, so its answer is kept, as for a header; and `__FILE__` in such a test names the question, not the module's file.
- **`c-headers.md`**: at the end of the Shared header cache entry, the `#if` answers are in the shared answers files. The known gap on directories that the header cache does not check (the compiler's own, `-isystem`, `-iquote`, `-idirafter`) **stays**: it is about names that headers include or test. Add that a module's own `#if` test does not have it, as it is asked in every run, but that the names list stamps such a test only in the directories the cache checks, and does not know `--embed-dir`.
- **`checked-names.md`**: the entries The question and The header to import name `c_name_answer` and the answer's note.
- **`enum-types.md`**: the entry on asking libclang needs a change only where it names a removed function.
- **`generated-c.md`**: `cove test`'s scan keeps no cache of its own; the sentence on both caches of the generated C's directory names none any more; `ask` creates the directory.
- **`tests.md`**: the entry of plan `shared-header-cache` names `test_c_probe.sh`; bring it in line with step 7 where it speaks of two caches.

---

## Potential Challenges

- **Cold time.** An `#if` question builds a parse that later questions reuse, about 35 ms against 20 ms for the old parse. Asking just before the module's own parse is what makes up for it; keep the question inside the loop.
- **An answer's references.** `HeaderReader::ask` returns references into an `unordered_map`, which stay valid when more answers are added. `answer` in `decide_lines` may be held across the second call.
- **`Module::c_context` must be set.** `names_through` and `ask` read it, so `decide_lines` before `read` would crash. `check_unloaded_files` skips `read` only when no module has a preprocessor line, and then `decide_lines` returns before it asks.
- **Discarded names.** `check_destructuring_assignment` erases the finding of a `_`. `c_name_answer` then gives nullopt, and the callers treat that as `Unknown`, as today.
- **A parallel plan.** `check-repeated-work` edits `read_exports` and `drop_unlisted` in `c_headers.cpp`, and `write_c_docs` in `index.cpp`. This plan touches neither.

---

## Critical Files

- [src/backend/c_probe.cpp](../src/backend/c_probe.cpp): all that is moved or removed.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `tested_names` (546), `read_answer` (4421), `ask` (4557), `kept_lines` (4630), `encoded` (4696), `decoded` (4749), `name_question` (5353).
- [src/sema/module_names.cpp](../src/sema/module_names.cpp): `read_declarations` (163), `read_modules`, `stamp`.
- [src/parse/parser.cpp:125](../src/parse/parser.cpp#L125): `drop_skipped_lines`, unchanged.
- [src/sema/names.cpp](../src/sema/names.cpp) and [src/sema/check_constant.cpp:928](../src/sema/check_constant.cpp#L928).
- [tests/CLAUDE.md](../tests/CLAUDE.md), Targeted checks.

---

## Non-Goals

- **The tests of `c_reader` against null** in `src/sema`. They guard a case that cannot happen, but removing them touches files that other plans of this series change.
- **`--watch` and a header added outside `source/`.** `.agents/ssot/watch.md` records that such a file starts no run by itself. The next run now gets the right answer.
- **The system directories in the header cache's check.** It would need the compiler's include search list.
- **One text for all questions about a macro call**, and the other findings of `research/compiler-simplification/c-side.md`.

---

## Notes

[^stale]: Run on 2026-12-25 with `build/release/cove` at 973a9e41. `cove run --cflag -I<dir> s.cove` with `#if __has_include("extra.h")` printed `no`, and `no` again after `extra.h` was made. With `#if __has_embed("extra.bin")` and `--embed-dir`, it printed `no` twice, and `has` once another flag changed the cache's key. `cove check --names` left out a function under `#if __has_include("later.h")` after the header was made, and listed it once the cache was deleted. The cause is that `cove-c-kept.cache` and the stamps of the names lists hold only files that were read, not files that were looked for.

[^order]: The question ran before the headers were read "so that every later stage, the headers' reading included, sees the lines the build compiles". That was needed while a module's own `#define` and `#include` lines were part of the C file libclang reads. Since 2026-12-03 a `.cove` file can hold neither, and `HeaderReader::context` builds the C file from import lines alone. A search of `c_headers.cpp` for uses of `Module::tokens`, `skipped` and `directive_lines` found only `directive_chunks`, which this plan deletes. Pass 1 of the parser asks its oracle about headers and import qualifiers, never about another module's tokens. Deciding all modules in a loop of its own before parsing was rejected: libclang's parse would be thrown away at each change of module and built again.

[^markers]: Tried with libclang 20 through its C interface, with the options `question_unit` uses, on nested conditionals, several `#error`s, an unterminated `#if`, a stray `#endif`, `__has_include` and `__LINE__`. The markers were those of the kept lines each time, and `#line <n>` without a file name kept the question's own file name, by which `read_answer` tells its errors from a header's. The old way, `clang_getSkippedRanges`, needs line arithmetic and a parse with other options. Mapping the plain form's lines back to the source was the other way to place errors; it needs a table of starts, and still gives `__LINE__` a wrong value.

[^not-looked-up]: The other way is to put what the tests find into the answer's key, as the header cache does with `found_digest`. It would save the question, but `found_digest` does not look in the compiler's own directories, so `#if __has_include(<liburing.h>)` would stay wrong after the package is installed. The 35 ms are for a first question with 14 glibc headers; a further question about the same C file takes about 1 ms.

[^directory]: Measured with `build/debug-test` read-only, so that `build/debug-test/c` could not be made: 22.9 s, against 14.9 to 17.4 s for cold runs with it. A program without any `#if` has this cost in its first `cove check` today, when all its headers are named by absolute paths; it goes with this change.

[^unloaded]: For a passing run, every marked file has its marks on skipped lines, so it has a conditional, and today's question already parses the headers of that file and of all it imports, and reports their errors. New is only `drop_unlisted`'s error for a listed name that no header brings, which that file's own build reports too. A run with a mark on a kept line fails today as well; it may now show a header's error first.

[^times]: On 2026-12-25, release build, one check at a time, machine nearly idle. Warm: 1.39, 1.52 and 1.45 s. Cold: 15.2, 15.6, 17.4 and 14.9 s. With `cove-c-kept.cache` deleted, which is what a changed `#if` line costs today: 2.15 and 2.22 s, as all 19 modules with conditionals are asked again.

---

## Implementation Notes

- **The placed form uses empty lines, not `#line`** (pending review). The plan puts `#line <n>` before each directive. clang ignores a `#line` inside a group it skips, so an `#elif` or `#else` after skipped lines had a wrong line: with `#if 0` on line 2 and `#elif FOO(1)` on line 7, the compiler of step 0 reports the error at line 5, and it decides `#elif __LINE__ == 6` on line 6 as false. The plan's form would have kept both faults. The placed form now puts each directive on its own line of the file by empty lines. So it needs a line for the marker: a decided directive on the line directly after another has none for the first one's marker. No line stands between the two, so only the index's `skip` run can tell, and only in a file that reads `__LINE__` in its directives (a known gap in `.agents/ssot/preprocessor.md`). This adds an intended change of output: such an error now has its place, and such an `__LINE__` its value.
- **Markers are numbered from 0 by the directive they follow**, and there is no marker before the first directive, which nothing would read. `#pragma` and `#warning` lines are left out of the question, as they decide nothing; the lines after one are kept as those before it.
- **`conditional_errors`** also holds the two cases above.
- **Every error in a file's directives is reported**, also past the 19 at which the old parse stopped.
- **Times** of `cove check --tests` on a copy of `tests/std`, the two compilers run alternately on a machine with other builds, user and system CPU time, fastest and median. Warm (12 runs): 1.33 and 1.38 s before, 1.33 and 1.37 s after. Cold (5 runs): 15.31 and 16.03 s before, 15.38 and 15.86 s after. After a changed `#if` line (6 runs): 1.93 and 2.07 s before, 1.39 and 1.49 s after.
