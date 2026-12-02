---
depends-on: [editor-accuracy-debugger]
---

# Cove Names in the Tools — Implementation Plan

## Overview

The debugger scripts, the profile converter and `std::bench` tell the developer things they do not know:

- **The profile converter guesses Cove names.** [tools/perf2cpuprofile.py:54-55](../tools/perf2cpuprofile.py#L54) turns every `__` into `::` for a frame of a `.cove` file. The result is `geo::pick::double` for a copy of `geo::pick<double>`, `x` for `geo::x` (an `[[export("x")]]` function) and `main` for `main::main`. gdb shows the true names from the names file, so the two tools disagree. `_first_lines` ([:83](../tools/perf2cpuprofile.py#L83)) stands in for the definition line, which perf does not print, with the first sampled line.
- **The names file lists copies under stripped names.** [src/backend/c_statements.cpp:517-521](../src/backend/c_statements.cpp#L517) records each definition under `ordinary_copy_name`, so gdb takes the suffixes `__inline__`, `__always_inline__` and `__va__` off with a regex ([editors/vscode/debugger/cove_gdb.py:26](../editors/vscode/debugger/cove_gdb.py#L26), [:70](../editors/vscode/debugger/cove_gdb.py#L70)). A C function that ends in `__va__` then shows another function's name.
- **The names file follows the profile key, not the binary.** [src/main.cpp:613](../src/main.cpp#L613) writes it only with debug information. `debug_info = false` with `--cflag -g` gives DWARF but no names file, and perf and gdb name functions from the symbol table, which every build has.
- **The debugger scripts fail silently on Python 3.9.** `str | None` in a function's annotation ([cove_gdb.py:37](../editors/vscode/debugger/cove_gdb.py#L37), [cove_lldb.py:29](../editors/vscode/debugger/cove_lldb.py#L29)) raises at load. [editors/vscode/debug.js:49](../editors/vscode/debug.js#L49) loads gdb's script with `ignoreFailures`, so the launch looks like one without a names file.
- **An inline `SmallVec` shows `cap 0`.** Its capacity is the length of `_small` ([lib/std/vec.cove:171](../lib/std/vec.cove#L171)), but the printers print `_cap` ([cove_gdb.py:166](../editors/vscode/debugger/cove_gdb.py#L166), [cove_lldb.py:133](../editors/vscode/debugger/cove_lldb.py#L133)).
- **`std::bench` says "the compiler removed the work" from a time threshold.** [lib/std/bench.cove:74](../lib/std/bench.cove#L74) prints it for any variant whose median sample took under 1 µs. In a comparison both variants share the count the first to reach 10 ms fixed ([:121](../lib/std/bench.cove#L121)), so a variant 10^4 times faster than the other is told its work was removed. So is a variant whose first iteration alone took 10 ms. `next()` knows when calibration stopped at its cap of 2^40 iterations and does not record it.

This plan makes the names file the one source of Cove names for every tool:

- every build of an executable writes it;
- it lists each printed copy under its own C name, with the line where the function's definition starts;
- the converter and gdb read it by the object that holds each frame's code.

`std::bench` records why each variant's calibration ended and reports from that. The user allowed the converter to read the names file and the file to carry the definition line (2026-12-01). That replaces the profiling decision "no compiler work".

**Size budget (hard).** By `## Verification`'s formula, net code lines: `src/` at most **+10** (estimate +2), the Python and JavaScript of `tools/` and `editors/vscode/` at most **+25** (estimate +13), `lib/std/bench.cove` at most **+15** (estimate +9). Together at most +50, with comments and docstrings about +90. Tests, fixtures and documents are not counted.[^budget]

---

## Decisions Made by the User

- **Profiling, 2026-12-01:** `tools/perf2cpuprofile.py` may read `<executable>.cove-names`, and the names file may gain the definition line. This replaces "no compiler work" in [.agents/ssot/profiling.md](../.agents/ssot/profiling.md).
- **The names file is written whatever the profile key says** (the brief of this series, from the review's group 12).
- Unchanged: profiling through perf and VS Code's viewer, kept apart from the extension (2026-11-26); debugging through `#line` with existing debuggers, no debug adapter ([.agents/ssot/editor-support.md](../.agents/ssot/editor-support.md)); benchmarks through `std::bench`, 21 samples, the median and its spread, two variants with interleaved samples ([.agents/ssot/benchmarks.md](../.agents/ssot/benchmarks.md)).

---

## Architecture Decisions

### The names file: one line per printed function and instance, with its definition line

`<executable>.cove-names` keeps its tab-separated lines and gains a fourth field, the definition line. The precedent is the file as [editor-accuracy-debugger](implemented/editor-accuracy-debugger.md) made it.

- Each function definition the backend prints is listed under the C name it is printed with:
    - the function itself;
    - an inline copy (`__inline__`) and an always-inline copy (`__always_inline__`);
    - a generic copy, an always-inline generic copy included;
    - a named variadic function's wrapper and its `va_list` variant (`__va__`).
- The Cove name is `cove_function_name`'s, as today. Every copy of one function has the same Cove name and line.
- **A function's line** is where its definition starts, the line `#line` gives its head: `function.group->loc.line`, the line `out.sync(function.group->loc)` writes ([c_statements.cpp:523](../src/backend/c_statements.cpp#L523)).
- **A type line's line** is where its generic struct's definition starts, `def.loc.line` ([emit_c.cpp:434](../src/backend/emit_c.cpp#L434)), so every line has the same four fields.[^four-fields]

| C name | Line in the file |
|---|---|
| `names__count` (the wrapper) | `function	names__count	names::count	32` |
| `names__count__va__` | `function	names__count__va__	names::count	32` |
| `names__biggest__double__always_inline__` | `function	names__biggest__double__always_inline__	names::biggest<double>	28` |
| `std__vec__Vec__int` | `type	std__vec__Vec__int	std::vec::Vec<int>	<line of struct Vec<T>>` |

A generic that only `[[inline]]` calls reach has no ordinary copy, so it has no `names__biggest__double` line. `ordinary_copy_name` stays only for a mock's hook, which tests the ordinary copy's hook from an always-inline copy too. It moves into [src/backend/mocks.cpp](../src/backend/mocks.cpp), its one caller's file.

### Every build of an executable writes the names file

`write_debug_names` loses its `debug_info` parameter and the branch that removes the file. Every build of an executable writes it: `build`, `cove run` of a file, a project's build and a test build.[^always]

### A frame's names come from the names file of the object that holds its code

A C name means a Cove function only in the executable that Cove built, so each tool looks a frame up in the names file beside the object holding its code. A name the file does not list, and every name without a file, is shown as C names it.

- **The converter** reads perf's `dso` field, the path of the executable or library each frame belongs to. The documented command becomes `perf script -F time,ip,sym,dso,srcline --full-source-path`. perf prints the dso after the symbol in parentheses: `55d0c0de1460 geo__Vec__weight (/work/hello/build/release/hello)`. A dso that is not an absolute path (`[unknown]`, `[kernel.kallsyms]`) has no names file.
- **gdb's frame filter** reads the file of `gdb.solib_name(pc) or gdb.current_progspace().filename`: the shared library that holds the frame's address, else the main executable.
- **The printers** keep the main executable's file: the containers' types are the program's.

| Frame | dso | Names file lists it | Shown as |
|---|---|---|---|
| `geo__pick__double` | the program | `geo::pick<double>`, line 20 | `geo::pick<double>` |
| `geo__twice__inline__` | the program | `geo::twice`, line 25 | `geo::twice` |
| `main` | the program | `main::main`, line 27 | `main::main` |
| `clib__helper` (a C file of the project) | the program | no | `clib__helper` |
| `geo__sum.constprop.0` | the program | `geo__sum`: `geo::sum` | `geo::sum` |
| `__GI___qsort_r` | libc | no file | `__GI___qsort_r` |

A compiler clone's suffix (`.constprop.0`, `.cold`) is still taken off everywhere before the lookup. No C identifier holds a `.`, so this rule is C's, not a guess at Cove's names.

### A function's row stands at its definition line, or has none

The profile's function node for a function the names file lists stands at its definition line. A function it does not list has no line (`lineNumber` -1). Every line the innermost frame's sample ended on that is not the function's definition line is a `name:line` node below the function, as other lines are today. `_first_lines` is deleted.[^c-rows]

| Innermost frame | Function's definition line | The sample counts on |
|---|---|---|
| `geo::pick<double>` at line 20 | 20 | the node `geo::pick<double>` (line 20) |
| `geo::Vec::weight` at line 11 | 10 | `geo::Vec::weight:11`, below `geo::Vec::weight` (line 10) |
| `clib__helper` at line 12 | unknown | `clib__helper:12`, below `clib__helper` (no line) |
| `__memcpy…` with a relative path | unknown | `__memcpy…`, no URL and no line, as today |

### The converter says what it could not do

Each of these is printed once to standard error, after the profile, as the missing-path note is today ([perf2cpuprofile.py:195](../tools/perf2cpuprofile.py#L195)):

- no frame names a dso: `no frame names its executable: run perf script with -F time,ip,sym,dso,srcline --full-source-path`;
- a dso that has frames with a `.cove` source line but no readable names file: `<dso>: no names file <dso>.cove-names, so its functions keep their C names`, one line per such dso, sorted;
- the existing `no frame has a source path` note, unchanged.

A `.cove` source line proves that Cove built that dso, so the second note is a fact, not a guess.

### `std::bench` calibrates each variant on its own and records why calibration ended

- Each variant gets its own count, `_n[v]`. Calibration runs variant 0's samples until it ends, then variant 1's. The measured samples then take turns from variant 0, as today.[^own-count]
- When a variant's calibration ends, `_capped[v]` records whether it ended at the cap, 2^40 iterations without a sample of 10 ms, rather than at a sample of 10 ms or more.
- `print_result` reports from that record:

| Calibration ended | Median sample | Printed |
|---|---|---|
| at the cap | any | `no time: 2^40 iterations took under 10 ms, so the compiler removed the work or the loop ignores n; pass its inputs and results to bench::keep` |
| at a sample of 10 ms or more | under 1 µs | `too short to time: a median sample of count <n> took <t> ns, though a calibration sample of that count took 10 ms or more` |
| at a sample of 10 ms or more | 1 µs or more | the median and spread, and in a comparison the second's multiple of the first, as today |

The cap message names both causes it cannot tell apart: a loop whose time does not grow with the count either lost its work to the optimizer or does not run the count `next()` returned. The second row is what a slow first iteration gives: its one-iteration sample took 10 ms and fixed the count at 1. As today, a variant without a time leaves the other variant of its comparison without a multiple.

### The debugger scripts load on Python 3.9, and gdb's failing to load is visible

- Both scripts start, after their docstring, with `from __future__ import annotations`, so no annotation is evaluated at load. Python 3.9 is the stated minimum, for `str.removeprefix` (cove_lldb.py:98).
- debug.js gives gdb's `source` command `ignoreFailures: false`. A gdb that cannot load the script, one built without Python for instance, then stops the launch with gdb's own message. The two `-enable-…` commands keep `ignoreFailures: true`.[^stop-launch]
- CodeLLDB prints a failed `command script import` to its Debug Console, so `withLldbScript` is unchanged.

### An inline `SmallVec` shows its inline capacity

A `SmallVec` whose `_cap` is 0 shows `len <n>, cap <length of _small>, inline`, as an inline `String` shows `inline`. A `Vec` and a `SmallVec` on the heap keep `len <n>, cap <_cap>`. The printers keep telling `Vec` from `SmallVec` by their fields: the names file has already said the value is one of the two.[^smallvec-fields]

| Value | Before | After |
|---|---|---|
| `SmallVec<int, Cap4>` with one element, inline | `len 1, cap 0` | `len 1, cap 4, inline` |
| `SmallVec<int, Cap4>` with six elements, on the heap | `len 6, cap 8` | `len 6, cap 8` |
| `Vec<int>` with six elements | `len 6, cap 8` | `len 6, cap 8` |

---

## Public API

```cpp
// src/program.h, struct Program, and src/backend/instances.h, class Instances
/** ... `function` or `type`, the C name, the Cove name and the definition line, each printed copy under its own C name. */
std::vector<std::array<std::string, 4>> debug_names;
```

```cpp
// src/backend/c_printer.h
/** Emit a function definition under `head` and C name `c_name`, its body mapped by `#line`, and list it in the names file. */
void emit_function_definition(CWriter &out, const Decl &function, const std::string &head, const std::string &c_name);

/** List the definition of `function` printed as `c_name` in the names file, with its Cove name and definition line. */
void note_function_name(const Decl &function, const std::string &c_name);
```

`ordinary_copy_name` leaves c_printer.h and becomes file-local in mocks.cpp.

```cpp
// src/main.cpp
/** Write `exe`'s names file, `<exe>.cove-names`, from `program.debug_names`; false after reporting a failure. */
bool write_debug_names(const cove::Program &program, const std::string &exe);
```

```python
# tools/perf2cpuprofile.py
Function = tuple[str, str, int]  # a function's shown name, its file's URL ("" when unknown), its definition line (0)

@functools.lru_cache(maxsize=None)
def _names(dso: str) -> dict[str, tuple[str, int]]:
    """Each function's Cove name and definition line by its C name, from the names file beside `dso`; empty when
    `dso` is no absolute path or has no readable names file."""
```

```cove
// lib/std/bench.cove, struct Bench: `_calibrating` and the one `_n` replaced
int _calibrated;                    // variants whose count calibration has chosen, which run one after another
bool _capped[VARIANTS_MAX];         // whether each variant's calibration ended at 2^40 iterations, not at 10 ms
size_t _n[VARIANTS_MAX];            // each variant's iterations per sample
```

---

## Ordered Implementation Steps

1. **Tests first** (they fail before the code):
    - [tests/project/test_debug_info.sh](../tests/project/test_debug_info.sh):
        - Every expected line gains its line field. Lines 38-39: `net__greet__hello` at 7 and `main` at 4 of the fixture.
        - Lines 130-134: `names__Box__pick__int__long` 13, `names__Sq__names__Area__area` 23, `names__count` 32; the std lines and the `type` lines as `grep -qxE` with `[0-9]+`.
        - Replace `names__biggest__double` by `names__biggest__double__always_inline__` at 28, add `names__count__va__` at 32, and add `! grep -q $'^function\tnames__biggest__double\t'`.
        - Lines 50, 63 and 71 now expect the file, with the `net__greet__hello` line.
    - [tests/project/test_vscode.sh](../tests/project/test_vscode.sh):
        - Line 2359 expects `= len 1, cap 4, inline = {7}`, line 2376 `few = len 1, cap 4, inline {`.
        - Before the debugger parts, a check that each of `cove_gdb.py`, `cove_lldb.py` and `perf2cpuprofile.py` parses with `ast.parse(text, feature_version=(3, 9))`, and that both debugger scripts hold the line `from __future__ import annotations`.
    - [tests/std/source/bench_test.cove](../tests/std/source/bench_test.cove): `compare_alternates` becomes `compare_calibrates_each_then_alternates`. It counts how often `variant()` differs from the previous sample's, starting from 0, and checks 43: one change to variant 1's calibration, one back to variant 0, then 41 in the 42 measured turns.
    - [tests/project/test_bench.sh](../tests/project/test_bench.sh):
        - Lines 103 and 218 match the new `no time: 2^40 iterations took under 10 ms, …` text.
        - New R13: a `start("cold")` benchmark whose first iteration busy-waits 20 ms on `timespec_get` and whose iterations each `keep(&i)` prints `cold +too short to time: a median sample of count 1 took [0-9]+ ns, though a calibration sample of that count took 10 ms or more`.
        - New R14: `compare("slow", "fast")`, slow busy-waiting 1 ms per iteration and fast one `keep(&i)`. Both lines match `$measured`, the second with its multiple.
    - The profile fixtures, as `## Expected Behaviour` gives them:
        - add `(dso)` to every frame of `tests/profile/perf-script.txt` and `flat-script.txt`;
        - write `tests/profile/hello.cove-names`;
        - rewrite `expected.cpuprofile` and `flat.cpuprofile` from the node tables;
        - [tests/run.sh](../tests/run.sh) (line 214): copy `hello.cove-names` to `$TMP/bin/hello.cove-names`, and convert each script through `sed "s|(/work/hello/build/release/hello)|($TMP/bin/hello)|"`;
        - add `profile/unnamed` (the script unchanged: a `no names file` note, `"functionName":"geo__Vec__weight"` in the output, status 0) and `profile/no-dso` (the dso fields taken off by `sed 's/ ([^()]*)$//'`, which also takes off the harmless ` (inlined)` of source lines: the `-F time,ip,sym,dso,srcline` note);
        - update the header comment, lines 15-17.

2. **The names file's lines.** In [src/backend/c_statements.cpp](../src/backend/c_statements.cpp):
    - Add `note_function_name` after the anonymous namespace (line 515). It pushes `{"function", c_name, cove_function_name(*function.sym), std::to_string(function.group->loc.line)}` when `function.sym` is not null.
    - `emit_function_definition` (line 517) takes `c_name` and calls it in place of the block at lines 518-521.
    - Change `debug_names` to `std::array<std::string, 4>` in [src/program.h:311](../src/program.h#L311) and [src/backend/instances.h:56](../src/backend/instances.h#L56), with their comments. `emit_program`'s move at [emit_c.cpp:1201](../src/backend/emit_c.cpp#L1201) is unchanged.
    - Check: `grep -n 'ordinary_copy_name' src/backend/c_statements.cpp` finds nothing.

3. **The callers pass the printed name.** In [src/backend/emit_c.cpp](../src/backend/emit_c.cpp):
    - line 758 passes `inline_copy_name(*sym, always)`;
    - line 830 `copy.c_name`;
    - line 914 `va_variant_name(*decl.sym)`;
    - line 919 `decl_name(decl)`;
    - line 922 `inline_copy_name(*decl.sym, true)`;
    - `emit_va_wrapper` (line 876) calls `note_function_name(function, function.sym->c_name)` before it writes;
    - `emit_instance_definition` (line 433) adds `std::to_string(def.loc.line)`.
    - Check: `make`.

4. **`ordinary_copy_name` for mocks only.** Move its definition from [c_printer.cpp:807-815](../src/backend/c_printer.cpp#L807) into the anonymous namespace of [mocks.cpp](../src/backend/mocks.cpp) (lines 14-44). Delete its declaration at [c_printer.h:98-102](../src/backend/c_printer.h#L98), and update `emit_function_definition`'s declaration at line 175. Its comment now names only a mock's hook. Check: `grep -rn ordinary_copy_name src/` finds only mocks.cpp.

5. **Always written.** In [src/main.cpp](../src/main.cpp), `write_debug_names` (line 613) loses `debug_info`, the `ignored` error code and the removing branch. Each line it writes has four fields. Update its comment at line 607 and the four calls at lines 644, 727, 766 and 821. Check: `make`, then step 1's test_debug_info.sh passes.

6. **gdb.** In [cove_gdb.py](../editors/vscode/debugger/cove_gdb.py):
    - add `from __future__ import annotations`;
    - delete `COPY_SUFFIX`, `import re` and `cove_name`;
    - `read_names` unpacks four fields and keeps the Cove name;
    - `CoveFrame.function` looks the name up, unchanged, in `names_of(gdb.solib_name(self.inferior_frame().pc()) or gdb.current_progspace().filename)["function"]`;
    - `ElementsPrinter.to_string` prints `len <n>, cap <_small's length>, inline` for a value with `_small` whose `_cap` is 0. The length is `self.value["_small"].type.range()[1] + 1`;
    - update the module docstring (names by the frame's object; Python 3.9).

7. **LLDB.** In [cove_lldb.py](../editors/vscode/debugger/cove_lldb.py):
    - add `from __future__ import annotations`;
    - `read_names` unpacks four fields;
    - `elements_summary` prints `len <n>, cap <_small's GetNumChildren()>, inline` when `raw` has a valid `_small` and `_cap` is 0.

8. **The launch.** [debug.js:49](../editors/vscode/debug.js#L49): `ignoreFailures: false` on the `source` command. Update the comment of `withGdbScript` to say so.

9. **The converter.** In [tools/perf2cpuprofile.py](../tools/perf2cpuprofile.py):
    - `USAGE` and the docstring: the `dso` field, and Cove names from the names file.
    - `HEADER` (line 24) and `FRAME` (line 26): the function becomes `(.+?)`, followed by an optional ` \(([^()]*)\)`, the dso. Update their comments.
    - Delete `COPY_SUFFIX`. Add `_names` and `import functools`.
    - `_frame(symbol, dso, path, line)`: take the clone suffix off, then `name, definition = _names(dso).get(symbol, (symbol, 0))`. Return `(name, "", 0), 0` for a path that is not absolute, else `(name, url, definition), line`.
    - `_read_samples` keeps each raw frame as `[symbol, dso, path, line]` (`dso` "" when perf printed none). Before converting, it prints the two new notes of `### The converter says what it could not do`.
    - Delete `_first_lines`. `add_sample(frames)` makes each function's node at its definition line, then a `name:line` node for the innermost frame when its line is not 0 and differs from the definition line.
    - `main` drops `first`, and its source-path note tests the converted frames' URLs.
    - Check: the four old and two new `profile/*` checks of tests/run.sh pass.

10. **`std::bench`.** In [lib/std/bench.cove](../lib/std/bench.cove):
    - The fields of `### std::bench calibrates each variant on its own and records why calibration ended`.
    - `REMOVED_NS` becomes `SHORT_NS`, commented as the median sample under which the clock outweighs the work.
    - `start` and `compare` initialise `._n = { 1, 1 }` and drop `._calibrating`.
    - In `next()`, with `v` the running sample's variant:
        - a measured sample when `_calibrated == _variants`, as today but divided by `_n[v]`;
        - else, at the end of calibration (`elapsed >= SAMPLE_NS || self._n[v] >> ITERATION_BITS != 0`), set `_capped[v] = elapsed < SAMPLE_NS` and `_calibrated++`;
        - else `_n[v] *= 2`.
        - The next variant is `_calibrated < _variants ? _calibrated : (_variant + 1) % _variants`, and the call returns `_n[_variant]`.
    - `print_result`: the table's three rows, in that order, the `too short` line with `b._n[v]` and the median sample's ns.
    - Update `print_result`'s doc comment.
    - Check: `cove test` in `tests/std`.

11. **Documents and decision files**, as `## Documentation Impact` lists them. Then `make` once, and `make test` once through the guarded wrapper.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h`, `src/backend/instances.h`, `src/backend/c_printer.h`, `src/backend/c_printer.cpp`, `src/backend/c_statements.cpp`, `src/backend/emit_c.cpp`, `src/backend/mocks.cpp`, `src/main.cpp` |
| Modify | `editors/vscode/debugger/cove_gdb.py`, `editors/vscode/debugger/cove_lldb.py`, `editors/vscode/debug.js`, `tools/perf2cpuprofile.py` |
| Modify | `lib/std/bench.cove` |
| Create | `tests/profile/hello.cove-names` |
| Modify | `tests/profile/perf-script.txt`, `tests/profile/flat-script.txt`, `tests/profile/expected.cpuprofile`, `tests/profile/flat.cpuprofile`, `tests/run.sh` |
| Modify | `tests/project/test_debug_info.sh`, `tests/project/test_vscode.sh`, `tests/project/test_bench.sh`, `tests/std/source/bench_test.cove` |
| Modify | `docs/profiling.md`, `docs/editors.md`, `docs/build.md`, `docs/std/bench.md`, `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | `.agents/ssot/profiling.md`, `.agents/ssot/benchmarks.md`, `.agents/ssot/editor-support.md`, `.agents/ssot/debug-information.md`, `.agents/ssot/generated-c.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

### The names file (test_debug_info.sh, automated)

| Build | Result |
|---|---|
| `cove build` of the fixture | `function	net__greet__hello	net::greet::hello	7`, `function	main	main::main	4` |
| `--no-debug-info`, `debug_info = false`, a single file with `--no-debug-info` | the file is written, with the same lines |
| `names.cove` | the lines of the first table above; `names__Box__pick__int__long` at 13 and `names__Sq__names__Area__area` at 23; no `names__biggest__double` line; three `type` lines |
| a test build | `function	names_test__passes	names_test::passes	<line>`, checked with `grep -qxE` and `[0-9]+`, as the function's `[[test]]` line and its head are separate lines |

### gdb and LLDB (test_vscode.sh, where each is installed)

| Case | Result |
|---|---|
| `bt` in `printers__twice__always_inline__` | `printers::twice`, from that copy's own line |
| `bt` in `std__vec__Vec__push__int` | `std::vec::Vec<int>::push` |
| `p few`, an inline `SmallVec<int, Cap4>` | gdb `len 1, cap 4, inline = {7}`, LLDB `few = len 1, cap 4, inline {` |
| `p many`, a `SmallVec` on the heap | `len 6, cap 8 = {0, 1, 2, 3, 4, 5}`, unchanged |
| a C program's `a__b`, no names file | `a__b`, unchanged |
| gdb without Python, in VS Code | the launch stops with gdb's message (manual) |

### The converter (tests/run.sh, automated)

`tests/profile/hello.cove-names` (tab-separated; the converter reads only `function` lines):

```text
function	geo__Vec__weight	geo::Vec::weight	10
function	geo__fib	geo::fib	37
function	geo__pick__double	geo::pick<double>	20
function	geo__sum	geo::sum	28
function	geo__sum__va__	geo::sum	28
function	geo__twice__always_inline__	geo::twice	25
function	geo__twice__inline__	geo::twice	25
function	main	main::main	27
function	main__compare	main::compare	7
function	main__spin	main::spin	14
function	std__string__String__append_growing	std::string::String::append_growing	155
type	std__vec__Vec__int	std::vec::Vec<int>	40
```

In `perf-script.txt`, the program's frames (every `geo__…`, `main…`, `std__…`, `clib__helper`, `_start`) get ` (/work/hello/build/release/hello)`. The libc frames get ` (/usr/lib/x86_64-linux-gnu/libc.so.6)`, `zlib_crc.constprop.0` ` (/usr/lib/x86_64-linux-gnu/libz.so.1)` and `[unknown]` ` ([unknown])`. The frame lines are otherwise unchanged.

`expected.cpuprofile`, nodes in id order. "Line" is the Cove line, `lineNumber` + 1, or "none" for -1. The URLs are those of today's file; the times and `timeDeltas` are unchanged.

| Id | Name | File | Line | Hits | Children |
|---|---|---|---|---|---|
| 1 | `(root)` | | none | 0 | 2 |
| 2 | `_start` | | none | 0 | 3 |
| 3 | `__libc_start_call_main` | | none | 0 | 4 |
| 4 | `main::main` | main.cove | 27 | 0 | 5, 15, 19, 21, 26 |
| 5 | `main::spin` | main.cove | 14 | 0 | 6, 9, 12, 14 |
| 6 | `geo::Vec::weight` | geo.cove | 10 | 0 | 7, 8 |
| 7 | `geo::Vec::weight:11` | geo.cove | 11 | 1 | |
| 8 | `geo::Vec::weight:12` | geo.cove | 12 | 1 | |
| 9 | `geo::sum` | geo.cove | 28 | 0 | 10 |
| 10 | `geo::sum` | geo.cove | 28 | 0 | 11 |
| 11 | `geo::sum:32` | geo.cove | 32 | 1 | |
| 12 | `geo::twice` | geo.cove | 25 | 0 | 13 |
| 13 | `geo::twice:26` | geo.cove | 26 | 2 | |
| 14 | `geo::pick<double>` | geo.cove | 20 | 1 | |
| 15 | `geo::fib` | geo.cove | 37 | 0 | 16 |
| 16 | `geo::fib` | geo.cove | 37 | 0 | 17 |
| 17 | `geo::fib` | geo.cove | 37 | 0 | 18 |
| 18 | `geo::fib:38` | geo.cove | 38 | 1 | |
| 19 | `std::string::String::append_growing` | string.cove | 155 | 0 | 20 |
| 20 | `__memcpy_avx512_unaligned_erms` | | none | 1 | |
| 21 | `__GI___qsort_r` | | none | 0 | 22 |
| 22 | `msort_with_tmp` | | none | 0 | 23, 24 |
| 23 | `[unknown]` | | none | 1 | |
| 24 | `main::compare` | main.cove | 7 | 0 | 25 |
| 25 | `zlib_crc` | | none | 1 | |
| 26 | `clib__helper` | helper.c | none | 0 | 27 |
| 27 | `clib__helper:12` | helper.c | 12 | 1 | |

`samples`: `[7, 8, 11, 13, 13, 14, 18, 20, 23, 25, 27]`.

`flat.cpuprofile`, from `flat-script.txt` with the program's dso on both `geo__Vec__weight` lines and ` ([unknown])` on the kernel's:

| Id | Name | Line | Hits | Children |
|---|---|---|---|---|
| 1 | `(root)` | none | 0 | 2, 4 |
| 2 | `geo::Vec::weight` | 10 | 0 | 3, 5 |
| 3 | `geo::Vec::weight:11` | 11 | 1 | |
| 4 | `[unknown]` | none | 1 | |
| 5 | `geo::Vec::weight:12` | 12 | 1 | |

`samples`: `[3, 4, 5]`.

| Other input | Result |
|---|---|
| `perf-script.txt` with its dso path unchanged (`profile/unnamed`) | C names (`geo__Vec__weight`), status 0, and on standard error `/work/hello/build/release/hello: no names file /work/hello/build/release/hello.cove-names, so its functions keep their C names` |
| the script without dso fields (`profile/no-dso`) | C names, and `no frame names its executable: run perf script with -F time,ip,sym,dso,srcline --full-source-path` |
| no input, `default-script.txt` | `no samples`, unchanged |

### `std::bench`

| Benchmark | Output | Test |
|---|---|---|
| an empty loop (`removed`) | `removed  no time: 2^40 iterations took under 10 ms, so the compiler removed the work or the loop ignores n; pass its inputs and results to bench::keep` | test_bench.sh |
| `compare("none", "work")`, none an empty loop | `none` the same line; `work` measured, with no multiple | test_bench.sh R12 |
| a first iteration of 20 ms, then one `keep` each (`cold`) | `cold  too short to time: a median sample of count 1 took <t> ns, though a calibration sample of that count took 10 ms or more` | test_bench.sh R13 |
| `compare("slow", "fast")`, 1 ms against one `keep` | both measured, `fast` with a multiple of about `1e-06x` | test_bench.sh R14 |
| `compare("a", "b")`, the variants each sample runs | `0…0 1…1 0 1 0 1 … 0 1`: 43 changes | bench_test.cove |
| `start` | the last 21 samples share one count | bench_test.cove, unchanged |

---

## Verification

- `make` builds. `make test` passes once, through the guarded wrapper.
- `grep -rn 'COPY_SUFFIX\|_first_lines\|replace("__", "::")' tools/ editors/` finds nothing.
- `grep -rn 'debug_info' src/main.cpp | grep -c write_debug_names` gives 0.
- Manual, in VS Code: a cppdbg launch with a gdb built without Python stops with gdb's message. A profile of a project opens with `geo::pick<double>`-style names, and clicking a Cove function's row opens its definition line.
- Size, with `BASE` this branch's start (`feature/editor-accuracy-debugger`):
    - `git diff -U0 "$BASE"...HEAD -- src/ lib/std/bench.cove | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: added less removed, at most +10 for `src/` and +15 for `bench.cove`, run separately.
    - The same over `tools/ editors/vscode/`, with `#` in place of `//` and docstring lines left out by eye: at most +25.

---

## Documentation Impact

- **docs/profiling.md:**
    - Line 3: functions with Cove names from the names file.
    - Line 25: the `perf script` command with `dso`.
    - Line 35: convert before you rebuild, since perf reads the lines from the executable and the converter the names file beside it.
    - Line 39: a Cove function's row stands at its definition line; a C function's has no line, and each line its samples ended on is a row below it.
    - Lines 43-56: the names come from the names file beside each frame's executable. The table loses its "Frame's file" column, and its rows become those of `### A frame's names come from …`: `box::max<int>` and `box::Stack<int>::push` for the generic rows, `main::main`, `clib__helper` as a C function the file does not list, and `geo__fib` built with `--no-debug-info` shown as `geo::fib`, with no line. Delete the sentence on a generic copy's C name (line 56) and keep the `[unknown]` one.
    - Line 76 (Limits): replace the first-sampled-line limit by the C-function rule, and add the two notes the converter prints.
- **docs/editors.md:**
    - Line 357: every build writes the names file, which lists each copy under its own C name; gdb looks a frame up in the file beside the object that holds it.
    - The printers table (line 349): an inline `SmallVec` shows `len 1, cap 4, inline`.
    - "Debugging in VS Code" (line 312): gdb or LLDB with Python 3.9 or later; a gdb that cannot load its script stops the launch with its message.
- **docs/build.md:98:** take the names-file sentences out of the `debug_info` paragraph into one of their own after it. Every build of an executable writes the file, with or without debug information. It holds the Cove name and definition line of each function and copy, under its own C name, and of each instance, for the debugger scripts and the profile converter ([Profiling](profiling.md)).
- **docs/std/bench.md:**
    - "How it measures" (lines 88-100): calibration per variant, one after another; the variants take turns once both are calibrated, each at its own count; the `no time` and `too short to time` lines as the table gives them.
    - `compare`'s row (line 81) is unchanged.
- **ARCHITECTURE.md:**
    - Item 5: `note_function_name` and the lines under each printed copy's own C name with the definition line; `ordinary_copy_name` only for mocks.
    - Item 7: `write_debug_names` after every build of an executable.
    - Item 9: gdb's lookup by the frame's object, no `cove_name`, four fields; the converter is not a stage and gets no paragraph.
- **CLAUDE.md ("Building and testing"):** the profile checks convert with `hello.cove-names` beside the recorded executable's path, and check the `no names file` and missing-dso notes. tests/run.sh's header says the same.
- **.agents/ssot/profiling.md:**
    - Summary line: perf, then the converter, with names and definition lines from the names file.
    - Decisions: the 2026-12-01 decision replaces "no compiler work".
    - Plan choices: the `dso` field, the lookup by the frame's dso, a clone's suffix taken off as a C rule, a C function's row without a line, the two notes. The `__` to `::` rule and "only for frames of `.cove` files" are gone.
- **.agents/ssot/benchmarks.md:** plan choices. Each variant has its own count, calibrated one after another, the measured samples in turns. `no time` only at the cap, `too short to time` under 1 µs otherwise. These replace "the first variant to reach 10 ms fixing the count" and the 1 µs "no time" line.
- **.agents/ssot/editor-support.md:13:**
    - every build writes the file;
    - each printed copy is listed under its own C name, with the definition line;
    - gdb's lookup is by the frame's object;
    - Python 3.9 is the minimum, and a failed `source` stops a gdb launch;
    - an inline `SmallVec`'s `inline` capacity.
- **.agents/ssot/debug-information.md:11** and **generated-c.md:7:** the names file is written by every build of an executable, whatever debug information says.
- **.agents/ssot/README.md:** the Profiling line, `perf, then tools/perf2cpuprofile.py for VS Code's viewer, with names and definition lines from the names file`.

---

## Potential Challenges

- **perf's `dso` text.** perf prints the dso's full path in parentheses after the symbol, `[unknown]` for the kernel to an unprivileged user. Match only a final `(…)` without parentheses inside, so a symbol never loses text.
- **The fixture's dso path.** `/work/hello` does not exist on the test machine. tests/run.sh rewrites only the parenthesised dso, so the srcline paths, and the URLs in the expected files, stay `/work/hello/…`.
- **Duplicates.** A generic copy or an inline copy is printed in several translation units. `write_debug_names`' `std::set` writes each line once, and every copy of a function has the same four fields.
- **gdb's `solib_name`** returns `None` for an address in the main executable, hence the `or` with the progspace's file name.
- **`std::bench`'s turn order.** `compare_calibrates_each_then_alternates` counts changes from 0, so it holds for any calibration length of at least one sample per variant, which every calibration has.

---

## Critical Files

- [plans/implemented/editor-accuracy-debugger.md](implemented/editor-accuracy-debugger.md): the names file's design and its implementation notes 1, 4 and 8, the precedent.
- [src/backend/c_statements.cpp:486-527](../src/backend/c_statements.cpp#L486): `cove_function_name`, `emit_function_definition`.
- [src/backend/emit_c.cpp:427-436](../src/backend/emit_c.cpp#L427), [:751-830](../src/backend/emit_c.cpp#L751), [:876-923](../src/backend/emit_c.cpp#L876): the instance record and every definition printer.
- [src/main.cpp:606-645](../src/main.cpp#L606): `write_debug_names` and `build`.
- [tools/perf2cpuprofile.py](../tools/perf2cpuprofile.py) and [tests/profile/](../tests/profile/).
- [editors/vscode/debugger/cove_gdb.py](../editors/vscode/debugger/cove_gdb.py), [cove_lldb.py](../editors/vscode/debugger/cove_lldb.py), [debug.js](../editors/vscode/debug.js).
- [lib/std/bench.cove](../lib/std/bench.cove), [docs/std/bench.md](../docs/std/bench.md).

---

## Non-Goals

- **Names files of shared libraries.** Cove builds only executables. The lookup by object is ready for one, and a library without a file shows C names.
- **Cove names of the functions Cove generates that are no Cove function**, such as a mock's adapters or a test build's runner. They are not listed and keep their C names, their true symbols.
- **Reading names files of the earlier three-field format.** It exists only on the unmerged stack this plan builds on.
- **A file name in the names file.** The converter takes a function's file from its frames' source lines, which `#line` maps to the same `.cove` file as its definition.
- **Renaming frames in LLDB**, which has no hook for it ([.agents/ssot/editor-support.md](../.agents/ssot/editor-support.md)).

---

## Notes

[^budget]: Estimates, by the formula's count. `src/`: `note_function_name` +6 and the block it replaces −3 in c_statements.cpp, the callers' names and the wrapper's note +5 in emit_c.cpp, the removing branch −6 in main.cpp, `ordinary_copy_name` moved 0, the `std::array` types 0: about +2. Python and JavaScript: `_names` +12, `_first_lines` −7, the `.cove` branch and `COPY_SUFFIX` −3, the notes +6, `import functools` +1, so the converter about +9; gdb about 0 (−4 for `re`, `COPY_SUFFIX` and `cove_name`, +4 for the future import, the object lookup and the inline capacity); LLDB +3; debug.js 0. `bench.cove`: `_capped` +1, `next()` +2, `print_result` +6: about +9.

[^four-fields]: A `type` line could have stayed at three fields, since no reader uses its line. One format for every line keeps each reader to one unpacking, `kind, c_name, cove, line`, and costs one `std::to_string` in the backend.

[^always]: The names file depends on the symbols, not on DWARF: perf takes a frame's function name from the symbol table and gdb shows it without debug information too. Tying the file to `debug_info` made a build with `debug_info = false` and `--cflag -g` debuggable without Cove names, and a `--no-debug-info` profile showed C names for no reason. The earlier removal of a stale file is no longer needed, since every build rewrites it.

[^c-rows]: The converter cannot know a C function's definition line: perf prints none, and asking a symbolizer is outside the converter's plan choices. The first sampled line is not the definition, so standing a C function's row there showed a guess as a fact. With no line, the row still holds the function's total, and each sampled line is its own row, as any line other than the definition is for a Cove function.

[^own-count]: The review proposed recording why the shared calibration ended. With one count for both variants, a variant much faster than the other still gets samples too short to time, and could only be told so. Each variant calibrating its own count measures it instead, and one record per variant then says why each calibration ended. Calibrating the variants in turns, each to its own count, would need a rule for the turns of a variant already calibrated. One after another needs none, and the calibration samples are thrown away anyway, so their order does not reach the result. The decided interleaving of the measured samples is unchanged.

[^stop-launch]: A failed `source` with `ignoreFailures: true` leaves no trace a user sees, which looked the same as a binary without a names file. Stopping the launch names the cause in gdb's words, and a gdb without Python cannot run the extension's frame filter or printers anyway. The alternative, a launch that goes on and a warning in VS Code, needs the extension to learn the command's result, which the C/C++ extension does not report to a configuration provider.

[^smallvec-fields]: The review proposed choosing the `SmallVec` branch by the Cove name. The scripts reach a value's fields only once the names file has named its type a `Vec` or `SmallVec` instance, and the two layouts are std's, so the fields `_data` and `_small` tell the two apart exactly. Using the name would mean a second lookup in LLDB's summary and children, which LLDB calls apart from the recognizer.

---

## Implementation Notes

1. **gdb tells an inline `SmallVec` by `_data`, not `_small`.** Step 6 says "a value with `_small` whose `_cap` is 0". `_small` is a member of an anonymous union, which gdb's `Type.fields()` does not name, so testing for it never matched and `p few` kept `cap 0`. `ElementsPrinter.to_string` tests the absence of `_data`, as `first()` already does to tell `SmallVec` from `Vec`. LLDB's `GetChildMemberWithName("_small")` finds the member through the union, so `elements_summary` follows the plan.
2. **The converter prints its notes from `main`, after the profile.** Step 9 has `_read_samples` print the two new notes before converting, while `### The converter says what it could not do` says each is printed after the profile, as the source-path note is. Printing them in `_read_samples` would also print `no frame names its executable` for empty input before `no samples`. `_read_samples` returns the frames as perf printed them (`RawFrame`: symbol, dso, path, line), `main` converts them, and `_notes` gives all three notes after the profile is written.
3. **test_debug_info.sh removes the names file before each build without debug information**, so the checks of lines 50, 63 and 71 prove that build wrote the file rather than finding an earlier build's.
4. **The test of the Python 3.9 floor** parses all three scripts with `feature_version=(3, 9)` and requires `from __future__ import annotations` in the two debugger scripts only: `str | None` in an annotation parses in 3.9 and fails only when evaluated, and the converter evaluates no such annotation.
5. **docs/editors.md's printers table** reads "`Vec<T>`, `SmallVec<T, C>` on the heap" above the new inline `SmallVec` row, so the two rows do not overlap.
6. **Size**, by `## Verification`'s formula against the start point `90b6635`: `src/` +35 −35, net 0 (budget +10); `lib/std/bench.cove` +26 −15, net +11 (budget +15); `tools/` and `editors/vscode/` +106 −70 with comments, about +24 without docstring lines by eye (budget +25).
7. **gdb looks a frame up by its linkage name, a clone's suffix taken off** (the audit's advisory 1, made a fix by the coordinator's decision of 2026-12-02). Step 6 kept gdb's lookup by `FrameDecorator.function()`, unchanged, though `### A frame's names come from …` takes a clone's suffix off everywhere. Testing it showed more: without debug information gdb names a frame by its symbol and reads `a__b` as Ada would, `a.b`, so a `--no-debug-info` build, which now has a names file, showed no Cove name at all, clone or not. `linkage_name` reads `Frame.name()` with `print demangle` off, the only way gdb's Python API gives the object's spelling of a minimal symbol, and restores the setting; `CLONE` takes the suffix off as the converter's does. The invariant: the frame filter looks up exactly the C names the names file lists, the object's own spelling; a name the file does not list still shows as gdb names it, so C++ frames keep their demangled names. test_vscode.sh builds a gcc `-O2 --no-debug-info` program whose `scale` becomes `clones__scale.constprop.0` and expects `clones::scale` in `bt`; it failed before the fix with `clones.scale.constprop`.
