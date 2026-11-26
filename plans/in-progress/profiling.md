---
depends-on: [debug-info]
---

# Profiling — Implementation Plan

## Overview

Cove programs are profiled with Linux perf and viewed in VS Code, with no change to the compiler. `perf record --call-graph dwarf` samples a build, which has DWARF 4 debug information by default once [plans/debug-info.md](debug-info.md) is in. `perf script` prints each sample's stack with the `.cove` file and line of every frame. A new converter, `tools/perf2cpuprofile.py`, turns that text into a Chrome/V8 `.cpuprofile` file. VS Code opens it in its built-in profile viewer, a table of functions with their times, and puts each sampled line's time above that line in the `.cove` source.

The work is the converter (Python 3, standard library only), its installation as `cove-perf2cpuprofile` beside `cove`, a test that runs it on a recorded `perf script` text with no perf needed, three small Dockerfile changes so that the build and CI's test stage have it, and a new documentation page, `docs/profiling.md`. The page covers the steps, WSL's broken `/usr/bin/perf`, permissions, sanitizers and the limits.

**Budget: 0 lines in `src/`. At most 90 lines of code in `tools/perf2cpuprofile.py`**, not counting blank lines, comments and docstrings, and at most 170 lines in total with them. One line and its comment in the [Makefile](../Makefile#L101-L106), and three changes of about seven lines in the [Dockerfile](../Dockerfile). Tests and documents are extra. A prototype of this design came to 84 code lines and 160 in total.[^prototype]

Line numbers are those of `main` at `8cd0038`, before `debug-info` is implemented.

---

## Architecture Decisions

### No compiler work: perf, then a converter, then VS Code (the user's, 2026-11-26)

The user chose this over a `cove profile` command, instrumentation, eBPF and external viewers. Profiling uses perf with DWARF call-graph unwinding on Cove's ordinary builds. A small converter turns `perf script` output into a `.cpuprofile`, which VS Code's built-in viewer opens. Nothing here depends on the `vscode-extension` plan.[^research]

### The converter reads `perf script` text and asks no other tool

The converter reads the output of this exact command on its standard input and writes the `.cpuprofile` to its standard output:

```sh
perf script -F time,ip,sym,srcline --full-source-path -i build/perf.data | cove-perf2cpuprofile > build/app.cpuprofile
```

perf finds each frame's file and line itself, inlined frames included (perf's `--inline` is on by default). With DWARF 4 those lines are right, so the converter needs neither the executable nor a symbolizer. `--full-source-path` makes the paths absolute, which VS Code needs to open them.[^text-only]

### The precedent for a Python tool is `tools/mkdocs/hooks.py`

[tools/mkdocs/hooks.py](../tools/mkdocs/hooks.py) is the repo's only Python. The converter copies its shape: license header, module docstring, annotated module constants with a comment on each regular expression, typed functions with docstrings whose `"""` stand on their own lines, and private helpers named with a leading `_`. It differs in being a script with a shebang and a `main()`, since it runs as a command.

### Names: Cove's spelling for functions of `.cove` files, C's for the rest

A frame's function name is turned into a Cove name only when perf gives the frame a source file ending in `.cove`. The converter then removes a copy's suffix (`__inline__`, `__always_inline__`, `__va__`) and replaces every `__` with `::`. Any other frame keeps its name, because C names may contain `__`. For every frame, a compiler clone's suffix after a C name (`.constprop.0`, `.part.0`, `.isra.0`, `.cold`, `.lto_priv.0`) is dropped first.

| Symbol in the executable | Frame's file | Shown as | Why |
|---|---|---|---|
| `geo__Vec__weight` | `geo.cove` | `geo::Vec::weight` | a method of `impl Vec` in module `geo` |
| `geo__twice__inline__`, `geo__twice__always_inline__` | `geo.cove` | `geo::twice` | copies merge with the function (spec 7.5) |
| `geo__sum` above `geo__sum__va__` | `geo.cove` | `geo::sum`, twice in a row | the wrapper, then the va_list variant that holds the body (spec 7.6) |
| `box__max__int`, `box__Stack__push__int` | `box.cove` | `box::max::int`, `box::Stack::push::int` | a generic's copy: the type arguments follow as more parts |
| `geo__sum.constprop.0` | `geo.cove` | `geo::sum` | the clone suffix goes first |
| `__GI___qsort_r` | `./stdlib/qsort.c` | `__GI___qsort_r` | C: unchanged |
| `clib__helper` | `/work/hello/clib/helper.c` | `clib__helper` | C, even with `__` |
| `geo__fib` | none (built with `--no-debug-info`) | `geo__fib` | no file, so no way to tell Cove from C |

The C name does not say where the module path ends and the type arguments begin, so a generic copy's arguments read as more `::` parts. The table in `docs/profiling.md` says so.[^names]

### Each function's node stands at its first sampled line; every other line is a node below it

A `.cpuprofile` is a tree of nodes, each with a function name, a file URL and a line, and VS Code's code lens above a line shows the time of the nodes at that line.[^lenses] The converter builds:

- one node per function per call path, with the function's file and its **first line**: the smallest line any frame of that function reports anywhere in the profile, whether it was running there or calling from there;
- below the innermost function of a sample, a node named `<name>:<line>` for the line the sample ended on, unless that line is the function's first line, in which case the sample counts on the function's own node.

So the lens at a function's first line reads that line's own time and the function's total, and the lens at each other sampled line reads that line's time. A function's definition line is not in `perf script`'s output, so the first sampled line stands in for it.[^first-line]

| Samples of `geo::Vec::weight` (lines it reported) | Function node | Nodes below it | Lens at line 11 | Lens at line 12 |
|---|---|---|---|---|
| 700 at 11, 300 at 12 | line 11, 700 hits | `geo::Vec::weight:12`, 300 hits | self 700, total 1000 | self 300, total 300 |
| 300 at 12, called only from line 12 | line 12, 300 hits | none | none | self 300, total 300 |

### Frames with no absolute path have no URL and no line

A frame whose source is `??:0`, `:0`, `libz.so.1[433fd9]`, missing, or a relative path such as glibc's `./stdlib/./stdlib/qsort.c` gets the URL `""` and line number `-1`, and never a line node. Such frames still take part in the tree by name. If no frame of the whole input has an absolute path, the converter still writes the profile and prints `no frame has a source path: run perf script with --full-source-path` on standard error.

### Every sample counts as the mean interval

Each sample gets the same time, the run's span divided by the number of intervals: `(last time − first time) / (samples − 1)` in microseconds, rounded, at least 1. The profile's times therefore split the run's length in the proportion of the sample counts, as `perf report` does, whatever the threads or pauses did.[^equal-weights] Samples of every thread and process in the input go into one tree, in the input's order.

### The converter is installed as `cove-perf2cpuprofile`

`make install` installs `tools/perf2cpuprofile.py` as `$(PREFIX)/bin/cove-perf2cpuprofile`, mode 755, so it is on the `PATH` beside `cove` and works in any project directory. In a clone without an install it runs as `tools/perf2cpuprofile.py`, which is executable in git too. The Dockerfile's build stage copies the file so that `make install` finds it; the published images therefore hold it but have no Python and no perf, which `docs/profiling.md` says.[^install]

### The test needs no perf: a recorded text and its expected profile

`tests/run.sh` runs the converter on `tests/profile/perf-script.txt`, a `perf script` text in perf's exact format, and compares the result with `tests/profile/expected.cpuprofile`, both formatted by `python3 -m json.tool`. It also checks that empty input fails. Both checks run only when `python3` is on the `PATH`, as the website check runs only with `MKDOCS`. The Dockerfile's test stage installs `python3` and copies the converter, so CI runs them.[^ci]

---

## Public API

```text
cove-perf2cpuprofile                 (installed name)
tools/perf2cpuprofile.py             (in the repository)

stdin:  the text of `perf script -F time,ip,sym,srcline --full-source-path -i <perf.data>`
stdout: the .cpuprofile, compact JSON
stderr: the usage or "no samples in the input", status 1; the --full-source-path warning, status 0
any argument: prints the usage, status 1
```

The `.cpuprofile` is the format Chrome's profiler and Node's `--cpu-prof` write: `{"nodes": [...], "startTime": µs, "endTime": µs, "samples": [node ids], "timeDeltas": [µs]}`, each node `{"id", "callFrame": {"functionName", "scriptId", "url", "lineNumber", "columnNumber"}, "hitCount", "children": [ids]}`. `lineNumber` is 0-based and `-1` when unknown. Node 1 is the root, `(root)`.

---

## Implementation

`tools/perf2cpuprofile.py` starts with `#!/usr/bin/env python3`, then the three-line license header of [tools/mkdocs/hooks.py:1-3](../tools/mkdocs/hooks.py#L1-L3), a blank line, and a module docstring that says what the file does and points to `docs/profiling.md`. It needs Python 3.9 or later (`tuple[...]` and `re.Pattern[str]` as types, the `:=` operator).

Module constants, exactly:

```python
USAGE: str = (
    "usage: perf script -F time,ip,sym,srcline --full-source-path -i perf.data | cove-perf2cpuprofile > out.cpuprofile"
)
# A sample's first line: perf prints the time as `%5lu.%06lu: `, after any other fields; group 1 is the time.
HEADER: re.Pattern[str] = re.compile(r"^[^\t].*?(\d+\.\d+): *$")
# A frame, innermost first: a tab, the address and the function; group 1 is the function.
FRAME: re.Pattern[str] = re.compile(r"^\t *[0-9a-f]+ (.+)$")
# The frame's source line, when perf found one: two spaces, the path, `:` and the line; group 1 the path, 2 the line.
SRCLINE: re.Pattern[str] = re.compile(r"^  (.*):(\d+)(?: \(inlined\))?$")
# The suffix of an inline copy, an always-inline copy or a va_list variant (spec 7.5, 7.6).
COPY_SUFFIX: re.Pattern[str] = re.compile(r"__(?:inline|always_inline|va)__$")
# A C name followed by a compiler clone's suffix, such as `.constprop.0` or `.cold`; group 1 is the name.
CLONE: re.Pattern[str] = re.compile(r"^([A-Za-z_]\w*)\.")
MICROSECONDS: int = 1_000_000  # per second: perf prints seconds, a .cpuprofile counts microseconds

Function = tuple[str, str]  # a function's shown name and its file's URL, "" when unknown
Frame = tuple[Function, int]  # a frame's function and its line, 0 when unknown
```

`HEADER` accepts leading spaces because perf pads the seconds to five characters (`  100.000000: ` early after boot), and anything before the time, in case a user adds `comm` or `tid`. The `C++` names perf prints, such as `foo(int) [clone .constprop.0]`, do not match `CLONE` and stay whole.

The functions, in file order:

```python
def _frame(symbol: str, path: str, line: int) -> Frame
def _read_samples(text: TextIO) -> list[tuple[float, list[Frame]]]
def _first_lines(samples: list[tuple[float, list[Frame]]]) -> dict[Function, int]
class _Tree:
    nodes: list[dict[str, Any]]
    def _child(self, parent: int, name: str, url: str, line: int) -> int
    def add_sample(self, frames: list[Frame], first: dict[Function, int]) -> int
def main() -> None
```

`_frame` applies the naming rule, then the URL rule:

```python
    if clone := CLONE.match(symbol):
        symbol = clone[1]

    if path.endswith(".cove"):
        symbol = COPY_SUFFIX.sub("", symbol).replace("__", "::")

    if not path.startswith("/"):
        return (symbol, ""), 0

    return (symbol, pathlib.PurePosixPath(path).as_uri()), line
```

`_read_samples` reads line by line, each with its `\n` stripped. A `HEADER` line starts a sample with its time. A `FRAME` line, inside a sample, appends a frame `[symbol, "", 0]`. A `SRCLINE` line, after a frame, sets that frame's path and line. Any other line is ignored. Frames are kept as lists until the sample is read, then turned into `Frame`s with `_frame`. `_first_lines` maps each `Function` to the smallest non-zero line of its frames.

`_Tree._child` finds or makes the child of node `parent` keyed by `(parent, name, url, line)` and returns its id. A new node's id is `len(nodes) + 1`, its `lineNumber` is `line - 1` (so `-1` for an unknown line), its `columnNumber` 0, and its `scriptId` a string number given to each URL when first seen, `"0"` for `""`. It is appended to its parent's `children`. The constructor makes the root with `_child(0, "(root)", "", 0)`; parent 0 means none.

`add_sample` walks the frames outermost first:

```python
        node = 1

        for function, _ in reversed(frames):
            node = self._child(node, *function, first.get(function, 0))

        if frames and frames[0][1] and frames[0][1] != first[frames[0][0]]:
            (name, url), line = frames[0]
            node = self._child(node, f"{name}:{line}", url, line)

        self.nodes[node - 1]["hitCount"] += 1

        return node
```

`main` rejects any argument with `sys.exit(USAGE)`, reads the samples, and exits with `no samples in the input`, a newline and `USAGE` when there are none. It builds the tree from every sample, computes the step, and writes the profile with `json.dump` (compact) to standard output. Then it prints the `--full-source-path` warning when no `Function` in the first-line map has a URL. The step:

```python
    # Each sample counts as the mean interval, so times share the run's length as perf report shares its samples;
    # at least 1 µs, the format's unit, so that no sample counts as no time.
    step = max(1, round((samples[-1][0] - samples[0][0]) * MICROSECONDS / max(1, len(ids) - 1)))
    start = round(samples[0][0] * MICROSECONDS)
```

with `"startTime": start`, `"endTime": start + step * len(ids)`, `"samples": ids` and `"timeDeltas": [0] + [step] * (len(ids) - 1)`. The script ends with `if __name__ == "__main__": main()`.

---

## Ordered Implementation Steps

1. **Create `tests/profile/perf-script.txt`** with the text of `## Addendum: The test input`. Frame lines start with one tab character, source lines with two spaces, sample headers with two spaces. Check: `grep -c $'^\t' tests/profile/perf-script.txt` prints 59, and `grep -c '^  [0-9]*\.[0-9]*: *$' tests/profile/perf-script.txt` prints 11.
2. **Create `tools/perf2cpuprofile.py`** as `## Implementation` says, and `chmod 755` it. Check: `python3 tools/perf2cpuprofile.py </dev/null; echo $?` prints `no samples in the input`, the usage and `1`.
3. **Create `tests/profile/expected.cpuprofile`**: `python3 tools/perf2cpuprofile.py <tests/profile/perf-script.txt | python3 -m json.tool >tests/profile/expected.cpuprofile`. Then check it against every row of `## Expected Behaviour`, the node table in particular, by reading it; fix the converter, not the expectation, where they differ.
4. **[tests/run.sh](../tests/run.sh)**: add to the header comment, after the `tests/project/` line (line 14):

   ```sh
   #   tests/profile/  with python3, tools/perf2cpuprofile.py must turn perf-script.txt into expected.cpuprofile and fail on no input
   ```

   Insert this block between the documents loop (`done`, line 203) and the website comment (line 205), with a blank line on each side:

   ```sh
   # The profile converter (docs/profiling.md) on a recorded `perf script` text, so it needs no perf; with python3 only,
   # as the converter is Python.
   if command -v python3 >/dev/null; then
       if python3 tools/perf2cpuprofile.py <tests/profile/perf-script.txt >"$TMP/profile" 2>"$TMP/stderr" &&
           diff <(python3 -m json.tool "$TMP/profile") tests/profile/expected.cpuprofile >>"$TMP/stderr"; then
           pass=$((pass + 1))
       else
           report_failure profile/convert
       fi

       if ! python3 tools/perf2cpuprofile.py </dev/null >/dev/null 2>"$TMP/stderr" && grep -q 'no samples' "$TMP/stderr"; then
           pass=$((pass + 1))
       else
           report_failure profile/no-samples
       fi
   fi
   ```

   Check: `make test` passes, two more tests than before. Changing one `geo__` to `geo_` in a scratch copy of the input makes `profile/convert` fail.
5. **[Makefile](../Makefile)**: in `install` (lines 102–106), after the line that installs `cove` (line 104), add `install -m 755 tools/perf2cpuprofile.py $(DESTDIR)$(PREFIX)/bin/cove-perf2cpuprofile`. The comment above (line 101) becomes `# Installs cove as $(PREFIX)/bin/cove, the profile converter as $(PREFIX)/bin/cove-perf2cpuprofile (docs/profiling.md) and the standard library as $(PREFIX)/lib/cove, replacing an earlier one.`, wrapped at 120 columns. Check: `make PROFILE=release DESTDIR=/tmp/x install && /tmp/x/usr/local/bin/cove-perf2cpuprofile </dev/null` prints `no samples in the input`.
6. **[Dockerfile](../Dockerfile)**:
   - build stage, after `COPY lib ./lib` (line 25): `COPY tools/perf2cpuprofile.py ./tools/`, since `make install` needs it.
   - test stage, before `RUN useradd --create-home tester` (line 56): `RUN apt-get update && apt-get install -y --no-install-recommends python3 && rm -rf /var/lib/apt/lists/*`, written in the multi-line style of the other `apt-get` runs, with a comment `# python3 runs the profile converter's test.`
   - test stage, after `COPY --chown=tester tests ./tests` (line 60): `COPY --chown=tester tools/perf2cpuprofile.py ./tools/`.

   Check: `docker build --target test .` passes, if Docker is available; otherwise say so in the implementation notes.
7. **Write `docs/profiling.md`** and make the other document edits of `## Documentation Impact`, `CLAUDE.md` included. Check: `make docs` passes with `--strict`, and `make test` passes (the page's fences all name a language).
8. **Run `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tools/perf2cpuprofile.py` |
| Create | `tests/profile/perf-script.txt` |
| Create | `tests/profile/expected.cpuprofile` |
| Create | `docs/profiling.md` |
| Modify | `tests/run.sh` |
| Modify | `Makefile` |
| Modify | `Dockerfile` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/build.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The samples S1 to S11 are those of `## Addendum: The test input`, one millisecond apart. Everything here is checked by `make test` through `expected.cpuprofile`, except the last four rows of the second table.

The profile of the test input, node by node (`lineNumber` is 0-based, `-1` when unknown):

| id | parent | functionName | url | lineNumber | scriptId | hitCount | from |
|---|---|---|---|---|---|---|---|
| 1 | | `(root)` | | -1 | 0 | 0 | |
| 2 | 1 | `_start` | | -1 | 0 | 0 | all; no source line, `:0` and `??:0` are alike |
| 3 | 2 | `__libc_start_call_main` | | -1 | 0 | 0 | all; relative path |
| 4 | 3 | `main` | `file:///work/hello/source/main.cove` | 28 | 1 | 0 | first line 29 of 29, 31, 33 |
| 5 | 4 | `main::spin` | `…/main.cove` | 14 | 1 | 0 | first line 15 |
| 6 | 5 | `geo::Vec::weight` | `file:///work/hello/source/geo.cove` | 10 | 2 | 1 | S1 ends on the first line, 11 |
| 7 | 6 | `geo::Vec::weight:12` | `…/geo.cove` | 11 | 2 | 1 | S2 |
| 8 | 5 | `geo::sum` | `…/geo.cove` | 28 | 2 | 0 | S3, the wrapper |
| 9 | 8 | `geo::sum` | `…/geo.cove` | 28 | 2 | 0 | S3, the `__va__` variant |
| 10 | 9 | `geo::sum:32` | `…/geo.cove` | 31 | 2 | 1 | S3 |
| 11 | 5 | `geo::twice` | `…/geo.cove` | 25 | 2 | 2 | S4 (`__always_inline__`) and S5 (`__inline__`) merge |
| 12 | 5 | `geo::pick::double` | `…/geo.cove` | 19 | 2 | 1 | S6, a generic copy |
| 13 | 4 | `geo::fib` | `…/geo.cove` | 37 | 2 | 0 | S7, recursion keeps three levels |
| 14 | 13 | `geo::fib` | `…/geo.cove` | 37 | 2 | 0 | S7 |
| 15 | 14 | `geo::fib` | `…/geo.cove` | 37 | 2 | 1 | S7 ends on the first line, 38 |
| 16 | 4 | `std::string::String::append_growing` | `file:///usr/local/lib/cove/std/string.cove` | 160 | 3 | 0 | S8 |
| 17 | 16 | `__memcpy_avx512_unaligned_erms` | | -1 | 0 | 1 | S8, relative path |
| 18 | 4 | `__GI___qsort_r` | | -1 | 0 | 0 | S9, S10; C keeps `__` |
| 19 | 18 | `msort_with_tmp` | | -1 | 0 | 0 | S9, S10 |
| 20 | 19 | `[unknown]` | | -1 | 0 | 1 | S9, a kernel address |
| 21 | 19 | `main::compare` | `…/main.cove` | 7 | 1 | 0 | S10 |
| 22 | 21 | `zlib_crc` | | -1 | 0 | 1 | S10, `.constprop.0` dropped, `libz.so.1[433fd9]` |
| 23 | 4 | `clib__helper` | `file:///work/hello/clib/helper.c` | 11 | 4 | 1 | S11, C with a path keeps its name |

Every node's `columnNumber` is 0. The rest of the profile: `"startTime": 100000000`, `"endTime": 100011000`, `"samples": [6, 7, 10, 11, 11, 12, 15, 17, 20, 22, 23]`, `"timeDeltas": [0, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000]`.

Other cases:

| Input | Expected | Covered by |
|---|---|---|
| empty, or only lines that are not samples | status 1; stderr `no samples in the input`, then the usage; nothing on stdout | `profile/no-samples` |
| any command-line argument | status 1, the usage on stderr | by hand |
| one sample | a profile with one sample, `timeDeltas` `[0]`, `endTime` = `startTime` + 1 | by hand |
| a text with no absolute path (no `--full-source-path`) | the profile, every URL `""`, and the warning on stderr, status 0 | by hand |
| `perf record` without `--call-graph` | one frame per sample; a flat profile under the root | by hand |
| a real profile of a release build, opened in VS Code | the table lists `geo::Vec::weight` and its lines; clicking a row opens the `.cove` line, with times above the sampled lines | by hand, `## Verification` |

---

## Verification

- `make && make test` pass, with `profile/convert` and `profile/no-samples` among the tests.
- Budget: `tools/perf2cpuprofile.py` has at most 90 lines that are not blank, comments or docstrings, and at most 170 lines; `git diff main -- src` is empty.
- `make docs` passes with `--strict`.
- End to end, on this machine, with debug information by default (the `debug-info` plan) and the perf at `/usr/lib/linux-tools/6.8.0-149-generic/perf`, since `/usr/bin/perf` is broken here:
  1. In a scratch directory, `cove init hot`, and give it a module `geo` with a `struct Vec` whose `impl Vec` method `double weight() const` loops over a sum, a generic function, an exported `inline` function and a function with a named variadic parameter, all called in a loop from `main` for about a second.
  2. `cove build --release`, then `perf record -F 997 --call-graph dwarf -o build/perf.data -- build/release/hot`.
  3. `perf script -F time,ip,sym,srcline --full-source-path -i build/perf.data | cove-perf2cpuprofile > build/hot.cpuprofile` (or `tools/perf2cpuprofile.py` before installing). It prints nothing on stderr.
  4. Open `build/hot.cpuprofile` in VS Code (`code build/hot.cpuprofile` from a WSL shell opens a WSL window). The table shows `geo::Vec::weight` with most of the time; clicking it opens `geo.cove` with times above its sampled lines. Repeat with `cove build` (debug, `-O0`) and with `--cc clang`. Record in the implementation notes what VS Code showed, or that VS Code could not be run.
- Optional: with `ms-vscode.vscode-js-profile-flame` installed, the profile's flame view shows the same stacks.

---

## Documentation Impact

`docs/profiling.md` is new, with a `nav` entry. The others link to it rather than repeat it. The spec, the rationale and the tour cover language features and stay unchanged, as for the `lto`, `asserts` and `debug-info` plans.

### `docs/profiling.md`, new

Title `# Profiling Cove Programs`. Every fence names its language (`sh`, `console`, `toml`, `text`); the page has no whole-file `cove` block. Sections and their content:

1. **Introduction.** Cove has no profiler of its own and needs none: every build carries debug information that names `.cove` files and lines ([cove.project](build.md#coveproject)), perf samples the program, `cove-perf2cpuprofile` turns perf's text into a `.cpuprofile`, and VS Code shows it, with Cove names and a time above each sampled line.
2. **What you need.**
    - Linux perf: Debian and Ubuntu `linux-tools-generic`. Python 3.9 or later for the converter. VS Code, whose built-in profile viewer opens `.cpuprofile` files.
    - `make PROFILE=release install` installs the converter as `cove-perf2cpuprofile`; in a clone it is `tools/perf2cpuprofile.py`.
    - WSL: `/usr/bin/perf` looks for the tools of the running kernel, which no package provides for WSL's kernel, and fails with `WARNING: perf not found for kernel …-microsoft`. Run the perf that `linux-tools-generic` installed directly; `ls /usr/lib/linux-tools/*/perf` finds it, such as `/usr/lib/linux-tools/6.8.0-149-generic/perf`.
    - Permissions: perf profiles your own programs in user space when `kernel.perf_event_paranoid` is 2 or less. Some distributions set a higher value; `sudo sysctl kernel.perf_event_paranoid=2` lowers it until the next reboot.
    - The container images hold neither perf nor Python ([Container images](build.md#container-images)): profile on your own machine.
3. **Recording a profile.** The four commands, in a project directory:

    ```sh
    cove build --release
    perf record -F 997 --call-graph dwarf -o build/perf.data -- build/release/hello
    perf script -F time,ip,sym,srcline --full-source-path -i build/perf.data | cove-perf2cpuprofile > build/hello.cpuprofile
    code build/hello.cpuprofile
    ```

    Then, one sentence each: profile the release build, which is what ships and has debug information too; `-F 997` samples 997 times a second, a prime so that sampling does not fall into step with a periodic timer; `--call-graph dwarf` walks the stack through the debug information, because optimized C has no frame pointers; program arguments follow the program; record the executable, not `cove run`, which would also record the compilers; the files go in `build/`, which `cove init`'s `.gitignore` ignores; convert before editing the source, as the lines are those of the recorded build.
4. **Reading it in VS Code.** The viewer opens as a table of functions with their own ("self") and total time. Clicking a row opens its file at its line, and VS Code then shows times above the sampled lines of that file (`Clear` removes them). Each function's row stands at its first sampled line and holds that line's own time; each other line a sample ended on is a row `name:line` below it. A flame chart needs the extension *Flame Chart Visualizer for JavaScript Profiles* (`ms-vscode.vscode-js-profile-flame`). Times are the run's length shared out in proportion to the samples, as `perf report` counts them; samples of several threads go into one tree. Then the names table of `## Architecture Decisions` (the "Why" column may be shortened), with the sentence that a generic copy's type arguments read as more `::` parts and that `[unknown]` is time in the kernel, which perf does not name for an unprivileged user.
5. **Optimized code, debug builds and sanitizers.**
    - Inlined functions still appear as frames of their own, since perf reads the inlining from the debug information; with optimization, a line's code may be moved or merged, so time can land on a neighbouring line.
    - The debug profile (`-O0`) profiles code that does not ship; use it only to see unoptimized code line by line.
    - Sanitizers slow a program unevenly, so never profile with them. To check a program with them instead, with reports that name `.cove` lines:

        ```toml
        [profile.debug]
        cflags = ["-O0", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        ldflags = ["-fsanitize=address,undefined"]
        ```

        A report reads like `source/main.cove:5:14: runtime error: signed integer overflow: …`; the line is Cove's, the column the generated C's. For tests, see [Testing](build.md#testing).
6. **Limits.**
    - `perf script` looks up each address's line through addr2line, which is slow on executables with much debug information: a small Cove program converts 3,832 samples in 0.14 s, but 223 samples of a 33 MB executable took 11 s. A shorter run or a lower `-F` helps.
    - DWARF unwinding copies 8 KB of stack per sample, so `perf.data` grows by about 8 MB a second at `-F 997`, and a stack deeper than that copy is cut short; `--call-graph dwarf,65528` copies the most perf allows.
    - A function's row stands at its first sampled line, not its definition. A line that only calls other functions gets no time of its own.
    - Without debug information (`--no-debug-info`, `debug_info = false`) frames keep their C names and have no lines; so do C libraries without debug information.
    - `perf report --stdio --sort sym,srcline` gives the same lines as text, with C names.

### `mkdocs.yml`

In `nav`, after `- Building Cove programs: build.md`, add `- Profiling Cove programs: profiling.md`.

### `README.md`

- In the documentation table (line 85), add after the last row: `| Find where a program spends its time | [Profiling Cove programs](docs/profiling.md) |`.
- In the install block (line 96), the comment becomes `# installs /usr/local/bin/cove, cove-perf2cpuprofile and the standard library; set PREFIX to change`.

### `docs/build.md`

In **Finding modules** (line 44), after "`make PROFILE=release install` copies `cove` to `/usr/local/bin`", add ", with the profile converter `cove-perf2cpuprofile` ([Profiling](profiling.md)),".

### `docs/from-c.md`

In "Reading and debugging the generated C" (line 254), after the sentence the `debug-info` plan adds there ("Every build includes the debug information they need, …"), add: "perf shows where a program spends its time, by `.cove` line, through [a converter for VS Code](profiling.md)."

### `CLAUDE.md`

1. **User documentation** (line 5): after "`docs/build.md` the tooling reference," add "`docs/profiling.md` profiling with perf and VS Code,".
2. **`make PROFILE=release install`** (line 13): after "installs `cove`" add ", `tools/perf2cpuprofile.py` as `cove-perf2cpuprofile`".
3. **`make test`** (line 14): after "`tests/deps/*.expected` checks `cove deps`;" add " with `python3`, `tools/perf2cpuprofile.py` must turn `tests/profile/perf-script.txt` into `tests/profile/expected.cpuprofile` (both through `python3 -m json.tool`) and fail on empty input;".
4. **`Dockerfile`** (line 16): after "`--target test` running `tests/run.sh` against the installed compiler as an unprivileged user" add ", with `python3` for the converter's test".
5. **Decisions already made**: after the "Debug information" bullet the `debug-info` plan adds (after "Asserts", line 70), add:

   ```text
   - Profiling (user decisions, 2026-11-26): no compiler work; perf with `--call-graph dwarf` on ordinary builds, then `tools/perf2cpuprofile.py` from `perf script` text to a `.cpuprofile` for VS Code's built-in viewer (`docs/profiling.md`); kept apart from the VS Code extension. Plan choices, not the user's: the converter reads only `perf script -F time,ip,sym,srcline --full-source-path` and asks no symbolizer; Cove names (`__` to `::`, copy suffixes dropped) only for frames of `.cove` files, compiler clone suffixes dropped everywhere; a function's node at its first sampled line and each other sampled line a `name:line` node below the innermost function; every sample weighted by the mean interval; installed as `cove-perf2cpuprofile`; tested on a recorded text when `python3` is present.
   ```

---

## Potential Challenges

- **Tabs and trailing spaces in the test input.** An editor may turn the frame lines' tabs into spaces; `FRAME` then matches nothing and every sample is empty. Step 1's `grep -c $'^\t'` check catches it. Trailing spaces after the headers may be dropped; `HEADER` does not need them.
- **perf's text format may change between versions.** The fixture follows perf 6.8. A later perf that prints differently fails to convert, not silently: no samples gives an error, and missing source lines give the warning.
- **VS Code's viewer cannot be run in CI.** The node table is the contract; VS Code is checked by hand.
- **Overlap with `feature/vector-types`.** Its `git diff --stat main...feature/vector-types` touches `docs/build.md` (the compile-command, single-file and cache paragraphs, lines 214–250) and `docs/from-c.md` (lines 37 and the porting tables), but not line 44 of `docs/build.md` or line 254 of `docs/from-c.md`, which this plan edits. It does not touch `README.md`'s documentation table, `mkdocs.yml`, the Makefile, the Dockerfile, `tests/run.sh` or `CLAUDE.md`. Its new mangled forms (`float_x4`) only change how a generic copy over a vector reads (`box::max::float_x4`).

---

## Critical Files

- [tools/mkdocs/hooks.py](../tools/mkdocs/hooks.py): the precedent for Python in `tools/`.
- [tests/run.sh:205-213](../tests/run.sh#L205-L213): the optional website check that the converter's check copies.
- [Makefile:101-106](../Makefile#L101-L106) and [Dockerfile:15-62](../Dockerfile#L15-L62): install and the images.
- [plans/debug-info.md](debug-info.md): the debug information this relies on, and its perf check.
- [docs/build.md](../docs/build.md): the page style and the anchors `#coveproject`, `#testing`, `#container-images`.
- [docs/spec.md](../docs/spec.md) sections 3.6, 7.5, 7.6 and 8.5: the C names the converter reads back.

---

## Non-Goals

- **A `cove profile` command or any change to `src/`.** The user chose a separate converter.
- **The VS Code extension.** A separate plan; profiling needs nothing from it.
- **Function definition lines.** `perf script` does not print them; finding them would need a symbolizer and the executable at conversion.
- **Times on call lines.** Only the line a sample ends on gets a node; a call site's line is used only for the function's first line.
- **One tree per thread or process, and real per-sample times.** Samples share one tree and equal weights.
- **Telling module path from type arguments in generic copy names.** That needs the compiler's knowledge.
- **Other viewers and formats** (Firefox Profiler, speedscope, hotspot, collapsed stacks) and **other tools** (callgrind, heaptrack, coverage).
- **Making perf faster on large executables.** Documented as a limit.

---

## Addendum: The test input

`tests/profile/perf-script.txt`, in the format of perf 6.8's `perf script -F time,ip,sym,srcline --full-source-path`, made from a recording of a Cove program with names, addresses and paths replaced. Each sample starts with a header line of two spaces and the time, ends with a blank line, and lists its frames innermost first. Each frame line starts with one tab character, then spaces, the address and the symbol. A source line, when present, starts with two spaces.

```text
  100.000000: 
	    55d0c0de1460 geo__Vec__weight
  /work/hello/source/geo.cove:11 (inlined)
	    55d0c0de12fe main__spin
  /work/hello/source/main.cove:16 (inlined)
	    55d0c0de12fe main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.001000: 
	    55d0c0de1472 geo__Vec__weight
  /work/hello/source/geo.cove:12 (inlined)
	    55d0c0de12fe main__spin
  /work/hello/source/main.cove:16 (inlined)
	    55d0c0de12fe main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.002000: 
	    55d0c0de1890 geo__sum__va__
  /work/hello/source/geo.cove:32 (inlined)
	    55d0c0de1890 geo__sum
  /work/hello/source/geo.cove:29 (inlined)
	    55d0c0de12fe main__spin
  /work/hello/source/main.cove:19 (inlined)
	    55d0c0de12fe main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start
  :0

  100.003000: 
	    55d0c0de12a0 geo__twice__always_inline__
  /work/hello/source/geo.cove:26 (inlined)
	    55d0c0de12a0 main__spin
  /work/hello/source/main.cove:18 (inlined)
	    55d0c0de12a0 main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.004000: 
	    55d0c0de11c9 geo__twice__inline__
  /work/hello/source/geo.cove:26
	    55d0c0de1288 main__spin
  /work/hello/source/main.cove:17 (inlined)
	    55d0c0de1288 main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.005000: 
	    55d0c0de1435 geo__pick__double
  /work/hello/source/geo.cove:20
	    55d0c0de1270 main__spin
  /work/hello/source/main.cove:15 (inlined)
	    55d0c0de1270 main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.006000: 
	    55d0c0de17a9 geo__fib
  /work/hello/source/geo.cove:38
	    55d0c0de165c geo__fib
  /work/hello/source/geo.cove:41
	    55d0c0de165c geo__fib
  /work/hello/source/geo.cove:41
	    55d0c0de1269 main
  /work/hello/source/main.cove:33
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.007000: 
	    7f275cd8e8c4 __memcpy_avx512_unaligned_erms
  ./string/../sysdeps/x86_64/multiarch/memmove-vec-unaligned-erms.S:317
	    55d0c0de1a10 std__string__String__append_growing
  /usr/local/lib/cove/std/string.cove:161
	    55d0c0de1238 main
  /work/hello/source/main.cove:31
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.008000: 
	ffffffff88000be0 [unknown]
	    7f275ccd9867 msort_with_tmp
  ./stdlib/./stdlib/qsort.c:221 (inlined)
	    7f275ccd9c1c __GI___qsort_r
  ./stdlib/./stdlib/qsort.c:393
	    55d0c0de1238 main
  /work/hello/source/main.cove:31
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

  100.009000: 
	    7f275d0433fd zlib_crc.constprop.0
  libz.so.1[433fd9]
	    55d0c0de1468 main__compare
  /work/hello/source/main.cove:8
	    7f275ccd9867 msort_with_tmp
  ./stdlib/./stdlib/qsort.c:221 (inlined)
	    7f275ccd9c1c __GI___qsort_r
  ./stdlib/./stdlib/qsort.c:393
	    55d0c0de1238 main
  /work/hello/source/main.cove:31
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start
  ??:0

  100.010000: 
	    55d0c0de1b00 clib__helper
  /work/hello/clib/helper.c:12
	    55d0c0de1210 main
  /work/hello/source/main.cove:29
	    7f275ccba1c9 __libc_start_call_main
  ./csu/../sysdeps/x86/libc-start.c:58
	    55d0c0de1394 _start

```

---

## Notes

[^prototype]: Written for this plan in a scratch directory, in the conventions' style (types, docstrings, blank lines), and run on the test input above, on a 1,011-sample release recording and a 3,832-sample debug recording of a Cove program with a method, a generic copy, an inline function, an `[[inline]]` call, a named variadic function, recursion and `qsort` with a Cove comparator. It produced the node table of `## Expected Behaviour` and converted the 60,000-line debug text in 0.25 s. The research's earlier prototype, which ran `perf script` and `llvm-symbolizer` itself, was 88 code lines.

[^research]: The research report compared eBPF, instrumentation, the Firefox Profiler, speedscope, hotspot, samply and Marketplace perf extensions (Soft Forge Perf Analyser with 3 installs, Zovo Flame Graph with 4), and rejected `cove profile` as coupling `cove` to perf for 120 or more lines. `.cpuprofile` needs no install, carries any function names and opens in a viewer VS Code already has. Nothing found while planning changes that.

[^text-only]: The research prototype ran `perf script` with `--no-inline` and symbolized every address with `llvm-symbolizer`, because binutils 2.42 misreads DWARF 5's file table (sourceware PR 30783). With the DWARF 4 of the `debug-info` plan, perf's own `srcline`, which uses binutils' addr2line, names the right files: on a gcc LTO release build it gave `geo.cove:11` for `geo::Vec::weight` and `main.cove:16` for its inlined caller. Reading only text keeps the converter free of a second tool (`llvm-symbolizer` comes with LLVM, not with gcc), lets it convert a text recorded elsewhere, and lets the test use a recorded text instead of executables. The cost is perf's slow lookups on large executables, which `docs/profiling.md` lists as a limit: with perf 6.8, `perf script` with `srcline` took 0.14 s for 3,832 samples of a 19 kB Cove executable, and 10.7 s for 223 samples of cove's own 33 MB debug build, about 19 ms per address in it, almost all waiting on addr2line. Without `--full-source-path`, perf prints only the file's name.

[^names]: Cove names never contain `__` (spec 3.6), so in a `.cove` file each `__` of a symbol is a separator. Symbols of C files may contain `__` (glibc's `__GI___qsort_r`), so the file decides. A copy's suffix is dropped so that a function's ordinary code, its inline copy and its always-inline copy count as one function; the va_list variant becomes `geo::sum` too, so a named-variadic function shows as two `geo::sum` levels, its wrapper above its body. Dropping a clone suffix merges gcc's clones with their function; with inlining on, perf usually names frames from the debug information, which has no suffix, but frames named from the symbol table keep it (`perf script --no-inline` printed `geo__sum.constprop.0`). Telling a generic copy's module path from its type arguments would need a map from the compiler, which the user ruled out.

[^lenses]: Read in the source of VS Code's viewer (microsoft/vscode-js-profile-visualizer, `packages/vscode-js-profile-core`). `model.ts` keys a location by function name, URL, script id, line and column, and sums the time of every node at a location. `cpuProfileAnnotations.ts` gives one code lens per file line, summing the locations on that line, and skips a line whose self and total time are both zero. The `positionTicks` of a node only count ticks and add no time, so they never make a lens; this is why the research's measured run in VS Code 1.144 needed a node per line.

[^first-line]: With the function node at its first sampled line and that line's samples counted on the function node itself, the lens at that line shows the line's own time and the function's total, with nothing counted twice. The research prototype put the function at its definition line, which only `llvm-symbolizer` gave it, and a node for every sampled line; without the definition line, a line node at the function's own line would share a lens with the function node and add its time to the function's total. Measured on the release recording: `geo::Vec::weight`'s first line was its hot line, 11, so its 737 samples sat on the function's row, with 27 on `geo::Vec::weight:12`.

[^equal-weights]: VS Code gives each sample the time to the next one. Real gaps would give a sample before a pause, or before another thread's sample, the wrong share. The mean interval keeps the proportions of the sample counts and the run's length as the total. On the release recording at `-F 997` it was 998 µs.

[^install]: Keeping the converter as a repository tool would spare the build stage's `COPY` line, but a user who installed Cove would then need the clone's path in every project. Leaving it out of the images would take a step in the Dockerfile's runtime stage to delete it; a script that cannot run where perf cannot either costs nothing.

[^ci]: CI builds the Dockerfile's `test` stage (`.github/workflows/ci.yml`), whose image has no Python (Ubuntu 24.04's `clang-18` only recommends `python3`, and the images install without recommends) and no `tools/`. Without the two lines, CI would skip the converter's test.

---

## Implementation Notes

Implemented on `feature/profiling`, started from `feature/vscode-extension` at `7e9b924`, which already holds `debug-info`, `cove-check` and `vscode-extension`.

- **The test image already had `python3`.** The `vscode-extension` plan added the test stage's `RUN apt-get … python3` for `test_vscode.sh`, so step 6's second bullet adds no second `RUN`: the comment above the existing one now names the converter's test first. Step 6's two `COPY` lines are as planned. The `.dockerignore` that `vscode-extension` made an allowlist needs `!tools/perf2cpuprofile.py`, or the build stage's `COPY` finds no file; the plan predates the allowlist.
- **The website and README entries come after the editors page.** `vscode-extension` added `docs/editors.md` after `build.md` in `nav` and as the README table's last row. The README row goes after it as the plan says (the last row); the `nav` entry goes after it too, rather than between `build.md` and `editors.md`, so both lists keep one order.
- **`expected.cpuprofile` was written before the converter.** Step 3 generates it from the converter and then checks it by reading. To keep the test first, a scratch script wrote it from the node table of `## Expected Behaviour` and the profile's other fields, in the key order of `## Public API`, formatted by `python3 -m json.tool`; the converter's first run matched it byte for byte. The committed file is the same either way.
- **The converter has 88 code lines, within the 90, and 200 lines in total, past the 170.** Counted without blank lines, comments and docstrings. A first draft with the conventions' Google-style `Args:` and `Returns:` sections came to 94 code lines and 211 in total; to fit, `main`'s profile is built on three lines, `_read_samples` splits the whole text on `"\n"` instead of stripping each line, and `_first_lines` keeps only functions with a line (`line < first.get(function, line + 1)`), as `## Implementation` words it ("the smallest non-zero line"). `add_sample` reads `first.get` for a function with no line and indexes `first` only for a frame with one, and the `--full-source-path` warning looks at the functions with a line, which are the ones with a URL (`??:0` and `:0` frames have neither). The draft then also cut the docstrings to prose summaries to reach 170; the audit's first round flagged that as trading the conventions for the budget, so the sections are back, and the 30 lines past 170 are docstring lines and the comment lines that explain `HEADER`'s one-frame form (audit fixes below), the overrun `worker.md` allows for the conventions' comments.
- **perf's path.** The plan's `/usr/lib/linux-tools/6.8.0-149-generic/perf` no longer exists here; verification used `/usr/lib/linux-tools-6.8.0-151/perf` (perf 6.8.12, `kernel.perf_event_paranoid` 2, not changed). As asked, `docs/profiling.md` names no version: it tells WSL users to run the versioned binary that `ls /usr/lib/linux-tools*/perf` lists, `/usr/lib/linux-tools-<version>/perf`, and gives an alias that picks the newest.
- **`make docs`** was checked with `mkdocs build --strict` from the pinned virtual environment of the main checkout (`build/docs-venv`), not a new one in the worktree; it built with no warning.
- **Verification, end to end** (step 8), with a scratch project `hot`: a module `geo` with `struct Vec` and `double weight() const` in `impl Vec`, a generic `pick<T>`, an exported `inline` function `twice` and `int sum(int count, ...args)`, called in a loop from `main`, built by this branch's `cove`.
    - `cove build --release` (gcc 13, LTO), `perf record -F 997 --call-graph dwarf`, then `perf script … --full-source-path | tools/perf2cpuprofile.py`: 948 samples, mean interval 989 µs, nothing on stderr, `perf script` in about 0.15 s. Under `main`: `geo::Vec::weight` at its first sampled line 10 with 858 of the samples, with `geo::Vec::weight:15` (731), `:13` (104) and `:14` (19) below it; `geo::pick::double` (30), `geo::sum` (22), `main:12` and `main:13`.
    - `cove build` (debug, `-O0`): `geo::Vec::weight` 893 of 1,139 samples with four line nodes, `geo::pick::double` with a line node, and `geo::sum` twice in a row, the wrapper above the va_list variant that holds the body, with the variant's lines 38, 39 and 43 below it.
    - `cove build --release --cc clang`: `geo::Vec::weight` 175 of 195 samples, `geo::sum` beside it.
    - `twice` drew no sample in any build: the copy is a multiply, inlined into `main`.
    - VS Code could not be run: this session has no display and no `code` on its `PATH`, so opening `build/hot.cpuprofile` in VS Code's viewer and its line lenses stay to be checked by hand, as `## Verification` step 4 describes.
    - The sanitizer example of `docs/profiling.md`, with `-fsanitize=undefined` only (so that nothing aborts), printed `source/main.cove:7:5: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'`, as the page says a report reads.
    - `make PROFILE=release DESTDIR=… install` installed `bin/cove-perf2cpuprofile`, mode 755, which printed `no samples in the input` and the usage on empty input, status 1.
- **Docker:** `docker build --target test .` passed, 359 tests as in `make test` here, the converter's two among them (before the audit added `profile/flat`); the build stage installed `cove-perf2cpuprofile`. The image was removed afterwards.
- **Audit, round 1, fixes.**
    - *`perf record` without `--call-graph`* (the `## Expected Behaviour` row "one frame per sample; a flat profile under the root", checked by hand) gave `no samples in the input`: without a call graph, perf 6.8 prints the sample's one frame on the header line, `  100.000000:      55d0c0de1460 geo__Vec__weight`, and `HEADER` wanted the line to end after the time. The rule restored: a header line starts a sample, and whatever frame perf prints on it is the sample's innermost frame. `HEADER` now takes an optional address and function after the time (group 2), and `_read_samples` starts the sample with that frame, so the source line after it attaches as after a frame line. The other readers of `HEADER` are none; a callchain header has no group 2 and starts an empty sample as before, so `expected.cpuprofile` is unchanged. Test first: `tests/profile/flat-script.txt`, three samples in that layout, one of them a kernel `[unknown]`, and `tests/profile/flat.cpuprofile`, written from the expected tree (the function at line 11, a `:12` node below it, `[unknown]` beside it) before the fix, checked as `profile/flat` in `tests/run.sh`, which failed and then passed; a real recording without `--call-graph` now converts.
    - *Docstrings*: as above, the `Args:` and `Returns:` sections are restored and the total-line overrun recorded instead.
    - *The gdb frame filter's names* (`editors/vscode/debugger/cove_gdb.py`, `cove_name`, from `vscode-extension`, after the plan was written) turn every name that does not start with `_` and holds `__` into a Cove name, whatever its file, and keep clone suffixes. The converter keeps the plan's rule, Cove names only for frames of `.cove` files and clone suffixes dropped everywhere, since only the file tells Cove from C (`clib__helper` in a C file); it shares the filter's copy-suffix regular expression. So gdb's stack and the profile can name a C function `a__b` differently (`a::b` in gdb), a gap CLAUDE.md already lists for the filter.
- **After the audit: `HEADER` and perf's times and default fields** (fixed at the user's request).
    - *An unpadded time lost its first digit.* perf prints the seconds as `%5lu`, so from 10,000 s after boot (2.8 hours) the header starts with a digit, which `HEADER`'s leading `[^\t]` consumed: `1126782.247812` read as `126782.247812`, and a recording across a power-of-ten second (`9999999.999` to `10000000.001`) got a step of 1 µs instead of 1 ms. The plan's own regex had it; neither fixture had an unpadded time. The rule restored: the time is the first `<digits>.<digits>:` of a line that does not start with a tab, read from its first digit. `HEADER` now starts `^[^\t]*?`, which still rejects tab-led frame lines.
    - *A decimal period read as a frame* (round 3's advisory on round 1's fix). Without `-F`, perf prints the period and event name after the time (`          1 cycles:Pu: `), and the optional frame group took the period for an address and the event for the function, so `perf script` without `-F` gave a wrong profile where it failed before. The rule restored: a frame on the header line is perf's address column, a space and the address right-aligned in 16 columns, then the function; anything else after the time makes the line no header, and a text whose headers are all rejected fails with `no samples`, the loud failure `## Potential Challenges` asks for. `HEADER` now requires `: ` then 17 columns of spaces and hex digits followed by a space (`(?=[ 0-9a-f]{17} )`) before the frame; perf's period takes 10 columns, and the 17 then reach into the event name, whose letters are not all hex. The same `:` followed by a space or the end also stops a source line whose path ends in `<digits>.<digits>` (`  /x/v1.2:34 (inlined)`, round 2's advisory) from reading as a header.
    - Test first: `flat-script.txt`'s three times became `9999999.999000`, `10000000.000000` and `10000000.001000`, unpadded and across a power of ten, with `flat.cpuprofile`'s `startTime` and `endTime` changed to match, and the new `default-script.txt`, two samples of `perf script` without `-F` (one with a call chain, one without), is checked as `profile/default`, which must find no samples. Both failed before the change (`startTime` 999999999000, and a profile instead of the error) and pass after; `expected.cpuprofile` is unchanged. On the real recordings, the flat one's `startTime` is now 1126782247812, both convert as before (932 and 942 samples), and the real `perf script` output without `-F` fails with `no samples in the input`.
