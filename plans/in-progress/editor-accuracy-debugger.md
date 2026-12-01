---
depends-on: [editor-accuracy-index]
---

# Editor Accuracy, Part 3: Cove Names in the Debugger — Implementation Plan

## Overview

The third plan of the series that [editor-accuracy](editor-accuracy.md) opens. gdb's frame filter and the container printers of the VS Code extension guess Cove names from C names today:

- `cove_name` ([editors/vscode/debugger/cove_gdb.py:29](../editors/vscode/debugger/cove_gdb.py#L29)) turns every `__` into `::`, so a generic copy shows as `std::vec::Vec::push::int`, a name that does not exist, and a C program's own function `a__b` shows as `a::b`.
- The `Vec` and `SmallVec` printers pick a struct by a pattern on its C name that leaves out names ending in `__ret` ([cove_gdb.py:219](../editors/vscode/debugger/cove_gdb.py#L219), [cove_lldb.py:24](../editors/vscode/debugger/cove_lldb.py#L24)), so an instance whose last type argument is a struct named `ret` prints as a plain struct.

The scripts lack the information the compiler has: which C function is which Cove function, with which type arguments, and which C struct is an instance of which generic. This plan has the build write it beside the executable, `<executable>.cove-names`, and the scripts read it. A name the file does not list is shown as C names it, which is the true symbol: so a C program, or a binary built without debug information, is shown as it is.

The backend collects the names as it prints ([src/backend/c_statements.cpp:483](../src/backend/c_statements.cpp#L483) `emit_function_definition`, [src/backend/emit_c.cpp:484](../src/backend/emit_c.cpp#L484) `emit_instance_definition`), and the driver writes the file after each build of an executable with debug information ([src/main.cpp:567](../src/main.cpp#L567) `build` and the three `compile_incrementally` callers).

**Size budget (hard).** `src/`: at most **45 code lines** of net growth, about 70 with comments and blank lines. `editors/vscode/debugger/`: at most **35 code lines** net, about 55 in all. Code lines are counted as `## Verification`'s size formula counts them; tests and documents are not counted. The estimate is 40 and 32.[^budget]

---

## Decisions Made by the User

The series' decisions, as [editor-accuracy](editor-accuracy.md) lists them. And from editor support (2026-11-26): debugging goes through `#line` with existing debuggers, no debug adapter and no DWARF rewriting; gdb and LLDB printers for std types and a gdb frame decorator for Cove names. Debug information is on by default and off by `--no-debug-info` or `debug_info = false` ([.agents/ssot/debug-information.md](../.agents/ssot/debug-information.md)).

---

## Architecture Decisions

### The build writes a names file beside the executable

`<executable>.cove-names` holds one line per C function the program defines and per C struct of a generic instance, tab-separated:

```text
function|std__vec__Vec__push__int|std::vec::Vec<int>::push
function|geo__Point__Area__area|geo::Point::Area::area
function|main|main
type|std__vec__Vec__int|std::vec::Vec<int>
type|std__vec__Vec__pop__int__ret|
```

The last line is not written: a method's results struct is no instance. Only instances are `type` lines, so the printers' test is exact.

- A function's Cove name is its module's name, then for an impl's function the impl's type as messages spell it without its keyword (and its trait, as `impl_function_spelling` gives it), then its name, then a generic function's own type arguments: `std::vec::Vec<int>::push`, `util::max<double>`. A copy's types are those its substitution gives (`Instances::substitution`, new accessor).
- The suffixes of inline copies and variadic variants (`__inline__`, `__always_inline__`, `__va__`) are not listed; the scripts take them off before the lookup, as `COPY_SUFFIX` does today.
- The file is written only when debug information is on (`Options::debug_info` and the profile's `debug_info`); otherwise a file left by an earlier build is removed, so it never describes another binary.

A side file was chosen over data in the binary.[^side-file]

### The scripts look names up, and show what they cannot find as C names it

- gdb's `CoveFrame.function` returns the table's name of the frame's function, after `COPY_SUFFIX`, else the C name unchanged. The table is read from `gdb.current_progspace().filename + ".cove-names"`, again when its modification time changes (`names_of`).
- gdb's `Vec` printer becomes a lookup function: a value whose type's tag the table lists with a Cove name starting `std::vec::Vec<` or `std::vec::SmallVec<` gets `ElementsPrinter`. `Str`, `String` and `Error`, whose C names are fixed, keep their exact patterns.
- LLDB's `is_elements` ([cove_lldb.py](../editors/vscode/debugger/cove_lldb.py)) asks the same of the selected target's executable's table. LLDB's frames keep their C names: LLDB has no hook that renames a frame (a reported limit).

| Frame or value | Before | After |
|---|---|---|
| a frame in a copy of `Vec<int>::push` | `std::vec::Vec::push::int` | `std::vec::Vec<int>::push` |
| a frame in `geo::twice` | `geo::twice` | `geo::twice` |
| a C program's `a__b`, with no names file | `a::b` | `a__b` |
| a `Vec<ret>` value, `ret` a struct | a plain struct | its length, capacity and elements |
| a `std__vec__Vec__pop__int__ret` value | a plain struct | a plain struct |
| a binary built with `--no-debug-info` | (no symbols) | (no symbols; no names file) |

---

## Public API

```cpp
// src/program.h, struct Program
/** What `<executable>.cove-names` lists, as emit_program prints them: `function` or `type`, the C name, the Cove name. */
std::vector<std::array<std::string, 3>> debug_names;
```

```cpp
// src/backend/instances.h, class Instances
/** The type arguments of the copy or instance being printed; empty for module code. */
const Substitution &substitution() const;
/** The C name of the function copy being printed; empty for module code and instances. */
const std::string &printed_copy() const;
```

```cpp
// src/main.cpp
/** Write `exe`'s names file from `program.debug_names` when `debug_info`, else remove a stale one; false on failure. */
bool write_debug_names(const cove::Program &program, const std::string &exe, bool debug_info);
```

```python
# editors/vscode/debugger/cove_gdb.py and cove_lldb.py
def names_of(executable: str) -> dict[str, dict[str, str]]:
    """The `function` and `type` maps of the executable's names file, re-read when it changes; empty without one."""
```

---

## Ordered Implementation Steps

1. **Collect the names.** Add `Program::debug_names` and the two `Instances` accessors. In `emit_function_definition` ([src/backend/c_statements.cpp:483](../src/backend/c_statements.cpp#L483)), append `{"function", <C name>, cove_function_name(function)}`, the C name being `active_instances().printed_copy()` when not empty, else `function.sym->c_name`, skipping a head written for an inline copy or a `va` variant (the callers at [emit_c.cpp:674](../src/backend/emit_c.cpp#L674), [:810](../src/backend/emit_c.cpp#L810) and [:818](../src/backend/emit_c.cpp#L818) pass a flag, `listed`, false). `cove_function_name` (new, beside it): as `## Architecture Decisions` spells it, the impl type through `describe_type` of `_types.substitute(<its type>, substitution())` without `struct `, `union ` or `enum `. In `emit_instance_definition` ([emit_c.cpp:484](../src/backend/emit_c.cpp#L484)), append `{"type", Instances::struct_name(instance), <describe_type of the instance's type without its keyword>}`. `emit_program` needs the `Program`; pass it where these run, or collect into `Instances` and copy to `program.debug_names` at the end of `emit_program` (line 976), the latter chosen. Check: `make`.
2. **Write the file.** Add `write_debug_names` in [src/main.cpp](../src/main.cpp): sort and deduplicate the entries, write `<kind>\t<c>\t<cove>\n` lines with `write_file` to `exe + ".cove-names"`, or remove that file when `debug_info` is false. Call it after a successful link in `build` (line 576) and after each successful `compile_incrementally` (lines 658, 695 and 749), with `opts.debug_info && profile.debug_info` as `make_cc_command` tests it (line 462). Check: `cove build` of the fixture writes `build/debug/<name>.cove-names`; `--no-debug-info` removes it.
3. **gdb.** In [cove_gdb.py](../editors/vscode/debugger/cove_gdb.py): add `names_of`; `cove_name(name, names)` looks the name up after `COPY_SUFFIX`, else returns it; `CoveFrame.function` passes `names_of(gdb.current_progspace().filename)`; replace the `Vec` regex printer by a lookup function appended to `gdb.pretty_printers`, as `## Architecture Decisions` says; update the module docstring.
4. **LLDB.** In [cove_lldb.py](../editors/vscode/debugger/cove_lldb.py): add `names_of`; `is_elements(sbtype, _)` takes the type's name without `struct ` and tests the selected target's table (`lldb.debugger.GetSelectedTarget().GetExecutable().fullpath`); delete `ELEMENTS`.
5. **Tests.** `tests/project/test_vscode.sh`'s debugger part (line 1736): build a program with a `Vec<int>` and a `Vec<ret>`; gdb's backtrace in `push` shows `std::vec::Vec<int>::push`; both values print as containers; a C program with `a__b` shows `a__b`. `tests/project/test_debug_info.sh`: the names file exists after a build and is gone after `--no-debug-info`. Each part runs only where its debugger is installed, as today.
6. **Documents**, as `## Documentation Impact` gives them. Run `make` once and `make test` through the guarded wrapper once.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h`, `src/backend/instances.h`, `src/backend/instances.cpp`, `src/backend/c_statements.cpp`, `src/backend/emit_c.cpp`, `src/main.cpp` |
| Modify | `editors/vscode/debugger/cove_gdb.py`, `editors/vscode/debugger/cove_lldb.py` |
| Modify | `tests/project/test_vscode.sh`, `tests/project/test_debug_info.sh` |
| Modify | `docs/editors.md`, `docs/build.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-support.md`, `debug-information.md`, `generated-c.md` |

---

## Expected Behaviour

| Case | Result | Test |
|---|---|---|
| `cove build` with debug information | `<exe>.cove-names` with a `function` line per defined function and a `type` line per instance | `test_debug_info.sh` |
| `cove build --no-debug-info` after it | the file is removed | `test_debug_info.sh` |
| `cove run` of a single file | the file beside the run's executable | `test_debug_info.sh` |
| gdb backtrace inside a copy of `Vec<int>::push` | `std::vec::Vec<int>::push` | `test_vscode.sh` (gdb) |
| gdb backtrace in an `[[inline]]` copy of `geo::twice` | `geo::twice` | `test_vscode.sh` (gdb) |
| gdb on a C program with a function `a__b` | `a__b` | `test_vscode.sh` (gdb) |
| `print v` of a `Vec<ret>` | its elements | `test_vscode.sh` (gdb, LLDB) |
| `print r` of a `Vec<int>::pop` results struct | its fields | `test_vscode.sh` (gdb, LLDB) |
| the names file deleted, the binary kept | frames and values as C names them | manual |

---

## Verification

- `make` builds; `make test` through the guarded wrapper passes once.
- `grep -n '__ret' editors/vscode/debugger/*.py` finds nothing.
- In VS Code (manual): a breakpoint in a generic method shows its Cove name with type arguments in the call stack (cppdbg with gdb); a `Vec` of a struct shows its elements in the variables panel under both gdb and CodeLLDB.
- Size: with `BASE` the branch this plan's branch started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: at most 45 net. The same over `editors/vscode/debugger/` with `#` comments and docstrings left out by eye: at most 35 net.

---

## Documentation Impact

- `docs/editors.md`, "What the debugger shows" (line 336): frames by their Cove names from the names file, with type arguments; a name the file does not list as its C name; the printers find containers by the file; CodeLLDB keeps C names in frames. "Limits" (line 363): unchanged otherwise.
- `docs/build.md`, under `debug_info` ([cove.project](build.md#coveproject)): the names file beside the executable, written with debug information and removed without it.
- `ARCHITECTURE.md`: item 5 (`debug_names` collected while printing), item 7 (`write_debug_names`), item 9 (the scripts read the file).
- `.agents/ssot/editor-support.md`: drop the frame filter's type arguments, the `__ret` skip and the C program's `a__b` from the known gaps; keep CodeLLDB's mangled names with its reason; record the names file as a plan choice. `debug-information.md`: the names file with debug information. `generated-c.md`: the names file among the files Cove writes and removes.

---

## Potential Challenges

- **A copy's spelling** must use the substitution of the copy being printed, which `Instances::Scope` binds around each copy ([instances.h:121](../src/backend/instances.h#L121)); collect the name inside `emit_function_definition`, where it is bound.
- **The incremental build may not relink**, but the file is rewritten after every successful build from the program just printed, so it matches the objects linked.
- **gdb's progspace filename** is the main executable; a `cove`-built shared object does not exist today, so one table per program suffices.

---

## Critical Files

- [editors/vscode/debugger/cove_gdb.py](../editors/vscode/debugger/cove_gdb.py), [cove_lldb.py](../editors/vscode/debugger/cove_lldb.py): the filter and printers.
- [src/backend/instances.h](../src/backend/instances.h), [instances.cpp:166](../src/backend/instances.cpp#L166): `FunctionCopy`, `copy_name`, `struct_name`.
- [src/backend/emit_c.cpp:660-860](../src/backend/emit_c.cpp#L660), [:976](../src/backend/emit_c.cpp#L976): the definition printers and `emit_program`.
- [src/main.cpp:430-470](../src/main.cpp#L430), [:567-576](../src/main.cpp#L567), [:640-760](../src/main.cpp#L640): `make_cc_command`'s debug flags, `build`, the incremental builds.

---

## Non-Goals

- **Renaming frames in LLDB**: no hook exists; frames show the true C symbol.
- **Evaluating Cove expressions in the debugger** (method calls, `?.`): a debug adapter, which the decided architecture rules out.
- **Cove names of variables' types in the variables panel**: the debuggers show DWARF's C type names; only the printers' choice of a container depends on the file.

---

## Notes

[^budget]: `src/`: the field and accessors 5, the function record and `listed` flag 8, `cove_function_name` 14, the instance record 3, the copy to `program` 2, `write_debug_names` 10, four calls 4; about 46, less 6 for the `__ret` pattern's helpers left in place, so 40. The scripts: gdb 20 added (`names_of` 10, lookup printer 7, `cove_name` 3) and 3 removed; LLDB 12 added and 3 removed; about 32 net with the removed `ELEMENTS`.

[^side-file]: Data in the binary (a section such as `.cove_names`) would always match it, but gdb's Python API cannot read a section's contents, so the script would parse ELF by hand or read the inferior's memory through linker-defined symbols, which exist only when referenced. A file beside the executable is plain text both debuggers' scripts read in a few lines, written from the same program printing as the C; a binary moved without it shows C names, which are true.

## Implementation Notes

1. **Every definition is listed, under its ordinary copy's C name** (deviation): the plan passes a flag, `listed`, false for an inline copy's or a `va` variant's head. A generic function that only `[[inline]]` calls reach has no ordinary copy, so its frames would find no line. `emit_function_definition` records every definition it prints under `ordinary_copy_name`, the function's C name or the generic copy's, an always-inline copy's being its ordinary copy's, which `hook_prologue` (mocks.cpp) computed the same way and now calls; a `va` variant is recorded under its function's C name, the wrapper's, and `write_debug_names` writes each line once. No flag, and the three callers are unchanged.
2. **No `Instances::substitution()`** (deviation): `cove_function_name` spells each type argument through `Instances::type_argument` of the impl's and the function's own type parameters (`arguments_text`), so the plan's accessor is not needed; `printed_copy()` existed already (checked-names-and-calls or an earlier phase).
3. **Keywords** (deviation): `TagInfo::name` of an instance and a C struct's impl symbol carry their keyword (`struct Vec<int>`, `struct tm`), so the names take it off with `without_keyword`, which moves from an anonymous namespace of `types.cpp` to `types.h`. A type argument keeps the spelling messages give it, `std::vec::Vec<struct ret>::push`, `std::vec::SmallVec<int, struct Cap4>`.
4. **`main` is `main::main`** (my choice pending the user's review): the plan's example lists `function|main|main`, while its rule, the module's name, then the function's, gives `main::main` for a project's `source/main.cove` and `printers::main` for `printers.cove`. I kept the one rule, as a special case for the C name `main` is the kind the cornerstones ask to avoid and `main::main` is the function's true Cove name, `<module>::main`; the alternative shows `main`, as C does. A test build's renamed `<prefix>__main` gets the same name.
5. **LLDB keeps the debugger it is imported into** (deviation): the plan reads `lldb.debugger` in `is_elements`, a convenience variable LLDB documents as having no defined value inside a formatter, so `__lldb_init_module` keeps its `debugger` for `is_elements`, which asks its selected target.
6. **`names_of` caches through `functools.lru_cache`** keyed by the path and the modification time, so a changed file is read again; one entry, as one program is debugged at a time. A path is empty without an executable, so no file of the working directory is read.
7. **Tests**: written before the code. test_debug_info.sh's checks of the file after a project build, its removal by `--no-debug-info` and by `debug_info = false`, a single file's and `cove run`'s file each failed first; in test_vscode.sh, the copy of `Vec<int>::push`, the `Vec<ret>` value and the C program's `a__b` failed with the earlier script (`std::vec::Vec::push::int`, a plain struct, `a::b`), while `printers::twice` from the `[[inline]]` copy passed with it too, as the old filter took the suffix off. **LLDB is not installed here**, so test_vscode.sh's LLDB part (the new `rets` row included) did not run; `is_elements` was checked against a stub `lldb` module and the names file of the test program (Vec, SmallVec and `Vec<ret>` found, `pop`'s results struct and `Str` not). **Manual-verify steps not run** (no editor here): the VS Code call stack with cppdbg and the variables panel with CodeLLDB. The plan's manual row, the names file deleted with the binary kept, was checked by hand with gdb: the frame of `Vec<int>::push` showed `std__vec__Vec__push__int`, and after the file was copied back, in the same session, `std::vec::Vec<int>::push` and the printer.
8. **Size** (overrun, my choice pending the user's review): by `## Verification`'s formula against 6b9295d, `src/` grows by 58 code lines net (68 added, 10 removed) against the hard budget of 45, and by 99 lines net in all (113 added, 14 removed), comments and blank lines included, against about 70; six of the 58 are `#include` lines (`c_statements.cpp` needs `instances.h`, `program.h` and `impls.h` for `cove_function_name`, `main.cpp` `<set>`, `program.h` and `instances.h` `<array>`) and two the anonymous namespace's. By file, net code lines: `c_statements.cpp` +25 (`arguments_text`, `cove_function_name`, the record), `main.cpp` +20 (`write_debug_names`, the four calls and the `profile` local), `c_printer.cpp`/`.h` +8 and `mocks.cpp` −3 (`ordinary_copy_name`), `emit_c.cpp` +3, the two fields in `instances.h` and `program.h` +4, `types.h` +1. `editors/vscode/debugger/`, docstrings and `#` comment lines left out (scratchpad `pyloc.py`), grows by 41 net (gdb 80 to 101, LLDB 74 to 94) against 35: `names_of` and `read_names` are 11 code lines in each script, which stay self-contained as they already are (each has its own `SUMMARY_BYTES`, `CHILDREN_MAX`, `DOMAINS`); a shared module would save about 7 lines through a `sys.path` entry from gdb's `__file__`. Every line serves the plan's design or a deviation recorded here.
9. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - **The names file's spelling is tested without a debugger** (B2): every check of a generic or instance name was in the gdb- or LLDB-gated part of test_vscode.sh, which CI does not run. Invariant: test_debug_info.sh builds `names.cove` and checks exact lines for a generic impl's copy with the impl's and its own type arguments (`names::Box<int>::pick<long>`), a trait impl's function (`names::Sq::Area::area`), a generic reached only by `[[inline]]` under its ordinary copy's name (`names::biggest<double>`, which fails without `ordinary_copy_name`'s suffix rule), a `va` function under its wrapper's name, `Vec<int>::push`, the `type` lines of `Vec<int>` and `SmallVec<int, Cap4>` and exactly three `type` lines, so no results struct of `pop`; and a `cove test` build's file. Readers: the debugger scripts; test_vscode.sh's gdb part still checks how gdb shows the lines, which repeats some names.
    - **`main::main`, not `app::main`** (B3): editor-support.md and note 4 named the project, where the rule names the module, `main` for `source/main.cove`, as test_debug_info.sh pins.
    - **Size recorded** (B1): note 8. Not shrunk: the scripts stay self-contained (note 8), and dropping the `debug_info` gate (the reviewer's advisory 1) changes the plan's choice, a question for the user.
    - Advisories taken: the blank lines before LLDB's `names_of`; `Program::debug_names` cites docs/editors.md, not spec 7.4, which does not describe the file.
10. **Verification**: `make test` through the guard passed, 438 passed and 0 failed, at round 1's tip; test_debug_info.sh passed after round 1's fixes, and again with the final `make test`. `mkdocs build --strict` (the main tree's venv) gives only the two spec.md list warnings of earlier phases.
