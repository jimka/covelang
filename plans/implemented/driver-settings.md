---
depends-on: [shared-c-names]
---

# Driver Settings — Implementation Plan

## Overview

Three small cleanups that take code out of the driver and the checker, one commit each:

1. The five settings a second `Program` needs become one struct, `BuildSettings`, which is copied whole.
2. `generate_c` ([src/main.cpp:717](../src/main.cpp#L717)) takes the command line's `Options` in place of five of its nine parameters.
3. The checks for a missing `Program::c_reader` go, as the reader is always set where they stand.

Nothing a user sees changes: generated C, diagnostics, index, formatted text and exit statuses stay byte-identical.

**Size budget (hard), `src/`:** at most **75** added lines, and at least **20** more lines removed than added. The estimate is 63 added and 94 removed. All lines count, comments and blank lines too. If a limit is missed, stop and report.

Line numbers are those of `feature/shared-c-names` at c4a749a4.

---

## Architecture Decisions

### `Program` inherits `BuildSettings`

`struct Program : BuildSettings` keeps every reader as it is: `program.target_arch` still compiles.[^inherit] The precedent for a struct that takes its fields from another is `FunctionWriter : DeclarationWriter` ([src/sema/fixes.cpp:351](../src/sema/fixes.cpp#L351)).

`BuildSettings` holds what a second program must share with the first to load and read modules the same way. Settings that only the command's own program uses stay in `Program`: `warn_c_names`, `warn_unused_imports`, `index_entry_only`, `keep_cpu_copies`.

### `Options` is the request

`Options` ([src/main.cpp:176](../src/main.cpp#L176)) already says which command runs, and `check_mode_options` already rejects an option that does not fit the command. So `generate_c` takes `Options`, and there is no new `Request` type.[^request]

The four callers pass the same values as before:

| Caller | Command | Passed today | From `opts` |
|---|---|---|---|
| `build`, `build_project` | any but `test` and `--tests` | derived from `opts` | the same expressions |
| `build_and_run` | `run` | `false`, null, empty, empty, null | the same: `--index`, `--extract`, `--names` belong to `check` only, and the command is not `fmt` |
| `test_project` | `test`, or `check --tests` | `check`, `opts.index`, `opts.extract`, `opts.names`, null | the same: the command is never `fmt` |

`cove query` sets `opts.command` to `check` and `opts.index` to its stream before the check runs, so it needs nothing of its own.

### `c_reader` is never null after `generate_c` has started

`generate_c` sets `Program::c_reader` before its first stage and clears it after the last one. It is the only caller of `resolve_names`, `check_types` and `emit_program`. `ModuleNames::read_modules` sets it for the program it reads. `names.cpp`, `c_printer.cpp` and two places of `check_constant.cpp` already use it without a check. The other places now do the same.

The field stays a pointer, because a `Program` exists before its reader does.

---

## Internal Structure

In `src/program.h`, directly above `Program`. The field comments move with their fields, unchanged:

```cpp
/**
 * The settings of a build that decide how its modules are found and read, set by the driver. A program read beside the
 * build's own, as check_unloaded_files and ModuleNames load one, takes them whole.
 */
struct BuildSettings {
    bool project_build = false;
    bool strict_c_visibility = false;
    std::string target_arch;
    std::string target_triple;
    std::string target_problem;
};

struct Program : BuildSettings {
```

The two copies:

```cpp
static_cast<cove::BuildSettings &>(scan) = program;  // check_unloaded_files
static_cast<BuildSettings &>(listed) = _program;     // ModuleNames::read_modules
```

`generate_c`:

```cpp
bool generate_c(cove::Program &program, const Options &opts, const cove::CcCommand &cmd, const std::string &c_dir,
                std::vector<std::string> &c_files) {
    bool check_only = opts.command == "check";  // go on past a body's syntax error, and write no C
    bool format = opts.command == "fmt";        // stop once the bodies are parsed
```

---

## Ordered Implementation Steps

Build the base first, for the comparison: `make PROFILE=release`, then copy `build/release/cove` to a directory of your own.

1. **`BuildSettings`** (`src/program.h`, `src/main.cpp`, `src/sema/module_names.cpp`).
   - Add the struct, move the five fields with their comments, and derive `Program` from it.
   - Replace the five assignments at main.cpp:1017–1021 and those at module_names.cpp:451–455 with the copies above.
   - In `ARCHITECTURE.md`, stage 8, change "`check_unloaded_files` copies it into its scan" to "`check_unloaded_files` copies it into its scan with the other `BuildSettings`".
   - Check: `grep -rnE '(scan|listed)\.(target_|strict_|project_)' src` finds nothing. Commit.

2. **`generate_c` takes `Options`** (`src/main.cpp`).
   - Change the signature as above. In the body, `index`, `extract` and `names` become `opts.index`, `opts.extract` and `opts.names`; `format != nullptr` becomes `format`, and `*format` becomes `opts.format`.
   - In the doc comment, replace the `@param` entries of the five parameters with one for `opts`. It says in one line each what `check`, `--index`, `--extract`, `--names` and `fmt` change.
   - The four callers pass `(program, opts, cmd, <c dir>, c_files)`. `test_project` keeps its local `check`, which it uses elsewhere.
   - In `ARCHITECTURE.md`, stage 7, the text names the old parameters. "`generate_c`'s `extract`" and "`generate_c`'s `index`" go, as `Options::extract` and `Options::index` stand beside them. "runs `generate_c` with `format`, which skips" becomes "runs `generate_c`, which for `fmt` skips". "`generate_c`'s `check_only`" stays, as the local keeps that name.
   - Check: `grep -n 'generate_c(' src/main.cpp` shows one definition and four calls, each with `opts` second. Commit.

3. **No checks for a missing reader.** In each place below, remove the check and what runs only without a reader:

   | Place | Change |
   |---|---|
   | `src/program.h:385` | The comment says: set by `generate_c`, and by `ModuleNames` for a program it reads, before the first stage, so no stage tests it |
   | `src/sema/tests.cpp:288` | Drop the second half of the condition |
   | `src/sema/check_macros.cpp:260`, `:320`, `:501` | Remove the whole `if` with its fallback |
   | `src/sema/check_macros.cpp:437` | Drop the last condition |
   | `src/sema/check_macros.cpp:733` (`macro_value`) | Return the address of the answer; drop "null without libclang" from its comment. It still returns a pointer, as its callers have a null case of their own |
   | `src/sema/check_c_names.cpp:124` | `if (!declared)` |
   | `src/sema/check_constant.cpp:596` | Keep only `question.blocking == nullptr` |
   | `src/sema/check_type.cpp:898` (`macro_member`) | Take the answer by reference, remove the `if`, and use `.`; drop "null when libclang cannot be asked" from its comment |
   | `src/sema/check_expr.cpp:1208` | Keep only `type == nullptr`, and return `type` as it is |

   Do not touch `src/sema/resolve.cpp:1893`, the last such check.[^resolve]

   Check: `grep -rnE 'c_reader (==|!=) nullptr' src` finds only `resolve.cpp`. Commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h`, `src/main.cpp`, `src/sema/module_names.cpp` |
| Modify | `src/sema/tests.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_c_names.cpp`, `src/sema/check_constant.cpp`, `src/sema/check_type.cpp`, `src/sema/check_expr.cpp` |
| Modify | `ARCHITECTURE.md` |

---

## Verification

No new tests: no behaviour is added. `$T` is a directory of your own outside the repository, with the base compiler as `$T/before` and the new one as `$T/after`. Set `COVE_HOME` to the worktree's `lib` and `XDG_CACHE_HOME` to a directory in `$T`.

1. **Same output.** Run both compilers in the same copy of each program of `tests/run`, `tests/errors` and `tests/diagnostics`, with the program's `flags`:

   ```sh
   for dir in tests/run/*/ tests/errors/*/ tests/diagnostics/*/; do
       [ -f "$dir/main.cove" ] || continue
       flags=(); [ -f "$dir/flags" ] && read -ra flags < "$dir/flags"
       for side in before after; do
           out=$T/out-$side/$dir; mkdir -p "$out"; rm -rf "$T/src"; cp -r "$dir" "$T/src"
           (cd "$T/src"
            "$T/$side" emit "${flags[@]}" -d out main.cove > emit.txt 2>&1; echo "exit $?" >> emit.txt
            "$T/$side" check --index "${flags[@]}" main.cove > index.txt 2>&1; echo "exit $?" >> index.txt
            "$T/$side" fmt --print main.cove main.cove > fmt.txt 2>&1; echo "exit $?" >> fmt.txt)
           mv "$T/src"/{emit,index,fmt}.txt "$out"; [ ! -d "$T/src/out" ] || mv "$T/src/out" "$out/c"
       done
   done
   find "$T"/out-* -name '*.cache' -delete
   diff -r "$T/out-before" "$T/out-after" && echo same
   ```

   Then compare `cove check --tests --index`, stdout and stderr, in one copy of `tests/std`.
2. **Speed.** `cove check --tests` in that copy, warm, the median of 7 runs of each compiler in turn: no slower, within the spread of the runs.
3. **Targeted checks:** `make test ONLY='errors/* diagnostics/* project/test_check project/test_cove_test project/test_mocks project/test_options project/test_c_* project/test_target* project/test_extract project/test_fmt project/test_index* project/test_query project/test_scripts project/test_unseen_c project/test_vscode'`.
4. `make lint`, and the size: `git diff --shortstat feature/shared-c-names -- src`.

---

## Potential Challenges

- **`feature/import-bindings` runs at the same time** and changes other functions of `tests.cpp`, `check_macros.cpp`, `check_expr.cpp` and `check_constant.cpp`. Step 3 stays inside the lines named, so a rebase has at most small conflicts.
- **The copy must name the base struct.** `scan = program` without the cast would copy the whole program, which does not compile, as `Program` owns its modules.

---

## Critical Files

- [src/main.cpp](../src/main.cpp): `Options`, `OPTION_USES`, `check_mode_options`, `generate_c` and its callers.
- [src/program.h](../src/program.h): `Program`.
- [src/sema/module_names.cpp](../src/sema/module_names.cpp): `ModuleNames::read_modules`.
- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `FunctionWriter`, the precedent.

---

## Non-Goals

- **Attribute words marked by the parser.** One of the two scans is `words` in `index.cpp`, which `import-bindings` is changing. Replacing only the other would leave two rules. It goes into a later plan.
- **`DeclGroup::decls` as one pointer.** It is still true that the list never holds more than one, but `resolve.cpp` and `index.cpp` read it in 15 places. It fits the later plan for smaller syntax tree records, which changes the same struct.
- **The check in `resolve.cpp`** and the results `generate_c` leaves in `Program` (`indexed`, `formatted`).

---

## Notes

[^inherit]: A member, `program.settings.target_arch`, would change about 20 readers, one of them in `index.cpp`, which `import-bindings` is changing, and would say nothing more. The cast and the copy were compiled with clang 20 and `-Wall -Wextra`, and clang-tidy's default checks report nothing.

[^request]: The report proposed a `Request` value with one form per command, at about 35 added lines. It would repeat what `Options` holds and `check_mode_options` checks, and every caller would have to build it from `Options`. `Options` and `generate_c` are both local to `main.cpp`, so passing `Options` makes no new dependency.

[^resolve]: `resolve.cpp` belongs to `feature/import-bindings`, which runs in parallel. The check there does no harm: it is always false. A later plan that changes `resolve.cpp` removes it.
