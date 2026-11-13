---
depends-on: [c-header-import]
---

# Single-File Output Clash — Implementation Plan

## Overview

`cove run c.cove` fails at link time with `cannot open output file /tmp/cove-run-XXXXXX/c: Is a directory`. `build_and_run` ([src/main.cpp:277](src/main.cpp#L277)) makes a temporary directory, puts the generated C in its subdirectory `c` and names the executable after the file's stem ([src/main.cpp:287](src/main.cpp#L287), [:290](src/main.cpp#L290)). For a file whose stem is `c`, both paths are `<tmp>/c`: the C is written first, so the linker finds a directory where the executable should go.

The fix gives `cove run` the same names `cove build` already uses for a single file: the generated C goes to `cove-out` and the executable is the stem. One named constant in [src/main.cpp](src/main.cpp) holds `cove-out` for both commands. Nothing a user can see changes: `cove build` keeps its paths, and `cove run`'s temporary directory is not documented and is deleted after the run. A regression test goes in [tests/project/test_build.sh](tests/project/test_build.sh).

Budget: at most 4 lines added and 2 lines changed in `src/` (1 line of code, a 2-line doc comment and a blank line added; 2 call sites changed). Tests: 3 lines. No documentation change.

---

## Architecture Decisions

### `cove run` uses `cove build`'s layout, with the C in `cove-out`

`build_and_run` passes `<tmp>/cove-out` as the C directory instead of `<tmp>/c`. The executable stays `<tmp>/<stem>`, so the program's `argv[0]` is unchanged. This follows the single-file `cove build` default ([src/main.cpp:366](src/main.cpp#L366), [:369](src/main.cpp#L369)), which already writes the C to `cove-out` and the executable to the stem, and never clashes.[^why-no-clash]

The precedent for keeping the two outputs apart is the project rule: the project names `c` and `obj` are rejected because they would clash with `build/<profile>/c` and `build/<profile>/obj` ([src/project/project.cpp:269](src/project/project.cpp#L269)). A single file cannot be renamed by the user's choice of project name, so the fix picks a directory name no stem can take instead of rejecting stems.[^alternatives]

### One constant for the single-file C directory

The literal `"cove-out"` becomes `SINGLE_FILE_C_DIR`, next to the other driver constants ([src/main.cpp:52](src/main.cpp#L52) to [:59](src/main.cpp#L59)). Its doc comment states the rule the fix rests on: a stem is a valid module name segment, and a segment has no `-`. Both call sites use the constant, so `run` and `build` cannot drift apart. The usage text ([src/main.cpp:40](src/main.cpp#L40)) keeps its literal `cove-out`, because it is prose.

---

## Implementation

The constant, placed after `C_STANDARD_FLAG` ([src/main.cpp:59](src/main.cpp#L59)):

```cpp
/**
 * The directory for a single file's generated C: the default of `emit` and `build`, and inside `run`'s temporary
 * directory. The executable is named after the file, a valid module name segment, which never contains `-`.
 */
constexpr const char *SINGLE_FILE_C_DIR = "cove-out";
```

The two call sites after the change:

```cpp
// build_and_run, src/main.cpp:290
if (build(opts, program, (dir / SINGLE_FILE_C_DIR).string(), exe)) {

// run_program, src/main.cpp:369
return build(opts, program, opts.out_dir.empty() ? SINGLE_FILE_C_DIR : opts.out_dir, exe) ? 0 : EXIT_COMPILE_ERROR;
```

---

## Ordered Implementation Steps

1. **Regression test first.** In [tests/project/test_build.sh](tests/project/test_build.sh), insert after line 10 (the project `run` check) and before line 23 (which breaks `greet.cove` on purpose):

   ```bash
   # A single file named like a generated directory: its executable must not clash with the generated C.
   cp source/main.cove source/c.cove
   prints "hello from greet" "$COVE" run source/c.cove
   ```

   `source/c.cove` imports `net::greet` from its own directory, `source/`, the default source root. The project build at line 24 does not see the file, because only modules reachable from `source/main.cove` are loaded. Check: `make test` fails on `project/test_build` with `Is a directory` in its output.

2. **Constant.** In [src/main.cpp](src/main.cpp), add `SINGLE_FILE_C_DIR` with its doc comment after `C_STANDARD_FLAG` (line 59), separated by a blank line as the other constants are.

3. **`cove run`.** In `build_and_run`, line 290, replace `(dir / "c").string()` with `(dir / SINGLE_FILE_C_DIR).string()`.

4. **`cove build` and `cove emit`.** In `run_program`, line 369, replace `"cove-out"` with `SINGLE_FILE_C_DIR`. Check: `grep -n '"cove-out"\|"c")' src/main.cpp` prints nothing.

5. **Build and test.** `make` (the clang-tidy gate) and `make test` pass, `project/test_build` included.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/main.cpp` |
| Modify | `tests/project/test_build.sh` |

---

## Expected Behaviour

Each case runs from a directory holding the named file, a program that prints `hi`.

| Command | Before | After | Test |
|---|---|---|---|
| `cove run c.cove` | link error: `.../c: Is a directory` | prints `hi` | `test_build.sh` |
| `cove run obj.cove`, `cove run main.cove`, `cove run cove_types.cove` | prints `hi` | prints `hi` | manual |
| `cove build c.cove` | writes `./c` and `./cove-out/` | unchanged | manual |
| `cove emit c.cove` | writes `./cove-out/c.c` | unchanged | manual |
| `cove build cove-out.cove` | error: `'cove-out' is not a valid module name segment` | unchanged | manual |
| `cove build c.cove -o x -d x` | link error: `x: Is a directory` | unchanged (see Non-Goals) | — |

---

## Verification

- `make` builds with no clang-tidy finding.
- `make test` passes; `project/test_build` covers `cove run source/c.cove`.
- Manual, in an empty directory with `c.cove` holding `import c "stdio.h";` and a `main` that prints `hi`: `cove run c.cove` prints `hi`, and `cove build c.cove && ./c` prints `hi`.
- `grep -n 'SINGLE_FILE_C_DIR' src/main.cpp` shows the definition and two uses.

---

## Critical Files

- [src/main.cpp](src/main.cpp): `build_and_run` (line 277), `run_program` (line 339), the constants (lines 52–59).
- [src/modules/module_graph.cpp:29](src/modules/module_graph.cpp#L29): `is_valid_module_segment`, the rule that keeps `-` out of every stem; [:85](src/modules/module_graph.cpp#L85) applies it to the entry file.
- [src/project/project.cpp:269](src/project/project.cpp#L269): `project_name_error`, the project-mode precedent.
- [tests/project/test_build.sh](tests/project/test_build.sh) and [tests/project/lib.sh](tests/project/lib.sh): the test and its `prints` helper.

---

## Non-Goals

- **Paths the user chooses.** `cove build c.cove -o x -d x` names the same path twice. The linker's message, `cannot open output file x: Is a directory`, already says what is wrong.
- **An existing directory named like the executable.** `cove build app.cove` next to a module directory `app/` (for `import app::util;`) fails the same way, because the default executable `./app` is that directory. This is not generated output; avoiding it would change where `cove build` writes the executable, a user-visible change left to the user.
- **Projects.** `build/<profile>/<name>` cannot clash with `c` or `obj`, because those project names are already rejected ([src/project/project.cpp:275](src/project/project.cpp#L275)), both by `cove init` and when `cove.project` is read.

---

## Notes

[^why-no-clash]: Every name the executable can take is a valid module name segment: the entry file's stem is checked by `is_valid_module_segment` when the program is loaded, which allows only letters, digits and `_` ([src/modules/module_graph.cpp:29](src/modules/module_graph.cpp#L29)). `cove-out` contains `-`, so no stem equals it; `cove build cove-out.cove` is rejected with `'cove-out' is not a valid module name segment`. Nothing else is written next to the executable: the generated files go inside the C directory, and the single-file compile is one `cc … -o <exe>` call ([src/backend/cc.cpp](src/backend/cc.cpp), `compile_and_link`) that leaves no objects behind. The fix was checked by hand: `cove emit c.cove -d <tmp>/cove-out`, then `cc -std=c2x -I <tmp>/cove-out -I . <tmp>/cove-out/*.c -o <tmp>/c -lm` builds a program that prints `hi`.

[^alternatives]: Rejected options. Rejecting a file named `c.cove`, as projects reject the name `c`, would refuse a legal program for a reason internal to `cove run`. Writing the C straight into the temporary directory also works, because every generated file has an extension and no stem does, but it leaves `run` and `build` with different layouts and rests on a weaker rule. Moving the executable to a subdirectory such as `bin/` needs an extra `create_directories`.
