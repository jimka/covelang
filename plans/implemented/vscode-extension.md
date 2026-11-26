---
depends-on: [debug-info, line-mapping-fixes, cove-check]
---

# VS Code Extension — Implementation Plan

## Overview

Cove gets one VS Code extension, in a new directory `editors/vscode/`. It colours `.cove` files and `cove` fences in Markdown with a TextMate grammar, runs `cove check` when a `.cove` file is saved and shows its errors and warnings, lets breakpoints be set in `.cove` files, gives tasks a problem matcher for cove's diagnostics, and makes gdb and LLDB, under the C/C++ extension and CodeLLDB, show std's types readably, and gdb show Cove names in the call stack. Debugging stays with those existing debuggers, which already stop on Cove lines through `#line`.

The extension is plain JavaScript and JSON with no npm package, and the debugger scripts are Python that gdb and LLDB run. Two build scripts live in a new `tools/vscode/`: `gen_grammar.py` writes the grammar from the keyword table of [src/lex/lexer.cpp:18](../src/lex/lexer.cpp#L18), and `package_vsix.py` writes the installable `.vsix` file with Python's standard library. `make vscode` runs both. A new project test, `tests/project/test_vscode.sh`, checks the grammar is up to date, the package, the diagnostics parser and the debugger scripts, and skips each debugger it cannot find. A new page, `docs/editors.md`, tells users how to install and use it. Nothing in `src/` changes.

**Budget (hard), in code lines (no blank lines, comments or docstrings), with the prototype's count in brackets:** JavaScript at most 150 (143), the two debugger scripts at most 160 (150), the two build scripts at most 235 (224), hand-written JSON at most 110 (104), and at most 25 lines across the Makefile, the Dockerfile, `.gitignore` and `tests/run.sh`. With comments and blank lines that is about 280 lines of JavaScript, 345 of debugger scripts and 345 of build scripts. `src/` gets 0 lines. The generated grammar (about 320 lines), the test and the documents are not counted. Every file in the addenda was built and run for this plan.[^prototype]

Line numbers are those of `main` at `8cd0038`.

---

## Architecture Decisions

### Made by the user (2026-11-26)

- One VS Code extension with no dependencies: no npm package at run time or at build time.
- It holds the language definition and its configuration; a generated standalone TextMate grammar (not an injection into C's grammar); breakpoints in `.cove` files for the existing C/C++ (cpptools) and CodeLLDB debuggers; a problem matcher for cove's diagnostics; gdb and LLDB pretty-printers for std types; and a gdb frame decorator that shows Cove names in place of mangled `a__b__f` names.
- Debugging uses the existing debuggers through `#line`: no debug adapter of Cove's own, no rewriting of the debug information.

Every other choice below is this plan's and may be changed.

### The website's tooling is the precedent; `editors/` is new

The documentation website is the closest precedent: the content lives in `docs/`, its build helpers in [tools/mkdocs/](../tools/mkdocs/hooks.py), and the [Makefile:119-126](../Makefile#L119-L126) has a target for it. The extension follows that shape: the files VS Code loads in `editors/vscode/`, the scripts that build them in `tools/vscode/`, and a `make vscode` target. `editors/` is a new top-level directory because nothing in the repository is shipped to an editor yet; a later editor (Neovim, Helix) gets a sibling directory.[^layout]

### The grammar is generated from the lexer's keyword table, committed, and checked by `make test`

`tools/vscode/gen_grammar.py` reads the words of `KEYWORDS` in `src/lex/lexer.cpp` and prints the grammar on stdout. Every keyword must be in exactly one of its colour classes, and every word of a class must be a keyword; otherwise the generator stops with a message that names the words. So a keyword added to the lexer fails `make test` until someone gives it a colour.

| Change to `KEYWORDS` | Generator output |
|---|---|
| none | the grammar, identical to the committed file |
| `"defer"` added | `tools/vscode/gen_grammar.py: give each keyword one class in KEYWORD_CLASSES; no class: ['defer'], not keywords: [], in two classes: []`, exit 1 |
| `"compose"` removed | the same message with `not keywords: ['compose']` |

The words that are keywords only in context (`export` before `import`, and `as`, `link`, `pkg`, `c` inside an import) and the operators are written in the generator. The generated file, `editors/vscode/syntaxes/cove.tmLanguage.json`, is committed, so the extension directory works as it is and colour changes show in review; `make test` regenerates it and compares.[^grammar-source]

The grammar is the research's standalone grammar with three changes: `int128_t`, `uint128_t` and `__int128` are coloured as types, `struct`, `union` and `enum` get a class of their own, and the class check above.[^score]

### `make vscode` packages the extension with Python's standard library

`tools/vscode/package_vsix.py EXTENSION_DIR LICENSE OUT` writes a zip file holding `extension.vsixmanifest`, `[Content_Types].xml`, the repository's `LICENSE` as `extension/LICENSE.txt`, and every file of `editors/vscode/` under `extension/`, skipping `__pycache__`. The manifest's identity, version and description come from `package.json`. `make vscode` first regenerates the grammar when the lexer or the generator is newer, then writes `build/cove.vsix`.[^packaging]

### The extension runs in the workspace's machine

`package.json` sets `"extensionKind": ["workspace"]`. In a VS Code window connected to WSL the extension then runs in WSL, beside `cove`, gdb, LLDB and the files, and `context.extensionPath` is a WSL path that gdb and LLDB can read. The grammar, language configuration and breakpoint setting are declarations, which VS Code applies in the Windows window from the extension's manifest. Users install the `.vsix` from a terminal of the WSL window, or with "Install from VSIX…" in that window.[^remote]

### Check on save is wired here

The `cove-check` plan exists and expects this plan to run `cove check` on save, so `check.js` does. On each save of a `.cove` file, in a trusted workspace, with `cove.checkOnSave` on (the default), it runs `cove.path` (default `cove`) with no shell:

| Saved file | Command | Working directory |
|---|---|---|
| `proj/source/main.cove`, with `proj/cove.project` | `cove check` | `proj` |
| `proj/source/a/b_test.cove` | `cove check --tests` | `proj` |
| `proj/other/c.cove` (outside `source/`) | `cove check c.cove` | `proj/other` |
| `loose/z.cove`, no `cove.project` above it | `cove check z.cove` | `loose` |

The first project directory found going up from the file decides. A save stops the same target's check if it still runs. When a check ends, its diagnostics replace everything the previous check of the same target reported, in any file: saving `lib.cove` after fixing the error that saving `main.cove` showed there clears it. A check of the test build therefore replaces the program's diagnostics and the reverse.[^check-kinds]

Each line `path:line:col: severity: message` of cove's stderr becomes a diagnostic; the source excerpt and caret lines after it are ignored. `note` becomes Information. The path is relative to the working directory. cove counts the column in bytes from 1, VS Code in UTF-16 units from 0, so the column is converted through the text of that line as saved: in `    int é = x;`, cove's column 14 is VS Code's character 12. The range covers the word that starts there, or one character.

A check that exits with a status other than 0 and reports no located diagnostic (a cove without the `check` command prints its usage and exits 2, an unlocated `cove: error:` line, a crash) shows a warning message with the first line of stderr, and leaves the diagnostics as they were. A cove that cannot start shows one warning message naming the `cove.path` setting.[^check-errors]

### The debugger scripts are added to cppdbg and CodeLLDB launches by the extension

`debug.js` registers a debug configuration provider for type `cppdbg` (the C/C++ extension) and one for type `lldb` (CodeLLDB). While the extension is active, each launch configuration of those types gets the commands that load the scripts:

| Type | Field | Added commands |
|---|---|---|
| `cppdbg` with `MIMode` absent or `gdb` | `setupCommands` | `-enable-pretty-printing`, `-enable-frame-filters`, `-interpreter-exec console "source <extension>/debugger/cove_gdb.py"`, each with `ignoreFailures: true` |
| `lldb` | `initCommands` | `command script import "<extension>/debugger/cove_lldb.py"` |

A configuration with no `type` (F5 with no `launch.json`, which asks the debugger extension to make one) and a `cppdbg` one with `MIMode: "lldb"` are returned unchanged. The extension activates on opening a `.cove` file or in a workspace that contains a `cove.project`, so it does not touch launches in workspaces without Cove.[^activation]

On the command line, users load the scripts themselves with `source` or `command script import`, as `docs/editors.md` shows. Nothing is embedded in the executable.[^cli-scripts]

### The printers cover `Str`, `String`, `Vec`, `SmallVec` and `Error`

The printers match the C name of the struct: `std__string__Str`, `std__string__String`, `std__error__Error`, and every instance whose name starts `std__vec__Vec__` or `std__vec__SmallVec__`. Each reads the fields of `lib/std/string.cove`, `vec.cove` and `error.cove` as they are at `8cd0038`:

| Value | gdb `print` and LLDB summary |
|---|---|
| `Str view = "hello";` | `"hello" (len 5)` |
| a `String` holding `short` (inline: bit 0 of `_alloc` clear, length in `_tag`) | `"short" (len 5, inline)` |
| a `String` holding 40 bytes (heap: bit 0 of `_alloc` set; `_ptr`, `_len`, `_cap`) | `"a string that is too long to stay inline" (len 40, cap 55)` |
| a `Vec<int>` of 0, 10, …, 50 | `len 6, cap 8`, then the elements `{0, 10, 20, 30, 40, 50}` |
| a `SmallVec<int, Cap4>` holding 7 (inline: `_cap` 0, elements in `_small`) | `len 1, cap 0`, then `{7}` |
| a `SmallVec<int, Cap4>` of 6 elements (heap: elements in `_heap`) | `len 6, cap 8`, then the elements |
| `Error ok = {};` | `success` |
| `Error bad = { 2, 1 };` / `{ 3, 9999 }` | `code 2, domain ERRNO` / `code 3, domain 9999` |

A string shows at most 200 bytes, then `...`; bytes that are not UTF-8 show as `\x..` escapes; memory that cannot be read shows `<unreadable>`. A container lists at most 1,000 elements. `Pool<T>` needs no printer of its own: its `_slots` is a `Vec` and prints through the `Vec` printer. `Handle<T>` prints as `{_id = 1}`, which is already clear.[^printer-choice]

### The frame decorator spells mangled names with `::`

The gdb frame filter `cove` decorates every frame. A function name that starts with `_`, or holds no `__`, stays as it is. Any other loses a copy suffix (`__inline__`, `__always_inline__`, `__va__`) and has each `__` replaced by `::`:

| C name | Shown |
|---|---|
| `main__Point__sum` | `main::Point::sum` |
| `std__string__String__append__inline__` | `std::string::String::append` |
| `std__vec__Vec__push__int` | `std::vec::Vec::push::int` |
| `main` | `main` |
| `__libc_start_call_main` | `__libc_start_call_main` |

The decorator also returns the source file as an absolute path. gdb's machine interface leaves out the full path of a decorated frame, and without an absolute path VS Code cannot open the frame's source.[^frame-names]

### Each feature is a file of its own, which leaves room for the editor index

`extension.js` only calls `registerCheckOnSave(context)` from `check.js` and `registerDebugSetup(context)` from `debug.js`. `check.js` also exports `checkTarget` and `parseDiagnostics`. The editor-index plan adds an `index.js` with its providers and one call in `activate`, and can reuse `checkTarget` and `parseDiagnostics` when it runs `cove check --index`.

### One project test checks everything that runs without VS Code

`tests/project/test_vscode.sh` runs in a copy of the project fixture, like every project test, and finds the repository from its own path. It checks, in order:

1. the generator's output is byte for byte the committed grammar;
2. every JSON file of the extension parses, and the package lists the manifest, the content types, the license and each extension file;
3. with `node` on `PATH`: each JavaScript file parses, and `checkTarget` and `parseDiagnostics` give the results of the tables above, with `vscode` replaced by a stub;
4. it builds a single-file program with std's types (debug information is on by default, so it needs no flag), then, with `gdb`: the backtrace's first frame is `printers::Point::sum` and each printer prints its row of the table above;
5. with `lldb` on `PATH`: the same values through the LLDB summaries.

The Docker `test` stage installs `python3` and copies `LICENSE`, `src/lex/lexer.cpp`, `editors/` and `tools/vscode/`, so CI runs parts 1 and 2. It has no node, gdb or LLDB, so part 3, part 5 and the gdb checks of part 4 are skipped there, as `test_pkg_config.sh` skips without pkg-config ([tests/project/test_pkg_config.sh:46](../tests/project/test_pkg_config.sh#L46)).[^test-scope]

### Documents may use `json` fences

`docs/editors.md` shows `launch.json` and `tasks.json`. `json` joins the fence languages that [tests/run.sh:59](../tests/run.sh#L59) accepts and `CLAUDE.md` lists.

### License headers

The `.js` and `.py` files of `editors/vscode/` and `tools/vscode/` and the new test start with the three-line license header, in `//` comments for JavaScript. JSON has no comments, so the JSON files carry none, as `tools/mkdocs/requirements.txt` carries none.

---

## Public API

The command line of the repository:

```text
make vscode     # regenerates editors/vscode/syntaxes/cove.tmLanguage.json if stale, then writes build/cove.vsix
```

The extension's identity, settings and contributions (`editors/vscode/package.json`, whole file in the addendum):

```text
id                      covelang.cove, version 0.1.0 (name and publisher are placeholders, see Open Questions)
setting cove.path       string, default "cove", scope machine-overridable, restricted in untrusted workspaces
setting cove.checkOnSave boolean, default true
language                cove (.cove); cove.project associated with the language id toml
grammars                source.cove; markdown.cove.codeblock injected into Markdown
breakpoints             language cove
problem matcher         $cove: path:line:col: [fatal ]error|warning|note: message, paths relative to the workspace folder
```

The JavaScript modules:

```js
// extension.js
function activate(context) {}                       // module.exports = { activate }

// check.js
function registerCheckOnSave(context) {}
function checkTarget(file) {}                       // returns { key, cwd, args }
function parseDiagnostics(cwd, text) {}             // returns Map<absolute path, vscode.Diagnostic[]>
// module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics }

// debug.js
function registerDebugSetup(context) {}             // module.exports = { registerDebugSetup }
```

---

## Ordered Implementation Steps

1. **Create `tools/vscode/gen_grammar.py`** from *Addendum: tools/vscode/gen_grammar.py*. Check: `python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp >/dev/null` exits 0, and run on a copy of `lexer.cpp` with `"defer",` added after `"uint128_t",` it prints the message of the table in *Architecture Decisions* and exits 1.
2. **Create `editors/vscode/syntaxes/cove.tmLanguage.json`** with `python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > editors/vscode/syntaxes/cove.tmLanguage.json`. Check: the file starts with `"$comment": "Generated by tools/vscode/gen_grammar.py`, and has about 320 lines.
3. **Create the extension's other files** from the addenda: `editors/vscode/package.json`, `language-configuration.json`, `syntaxes/cove.markdown.json`, `extension.js`, `check.js`, `debug.js`, `debugger/cove_gdb.py` and `debugger/cove_lldb.py`. Check: `node --check` passes on each `.js` file, `python3 -m py_compile` on each `.py` file (then delete the `__pycache__` it writes), and `python3 -m json.tool` on each `.json` file.
4. **Create `tools/vscode/package_vsix.py`** from its addendum. Check: `python3 tools/vscode/package_vsix.py editors/vscode LICENSE /tmp/x.vsix && python3 -m zipfile -l /tmp/x.vsix` lists 12 entries: the manifest, `[Content_Types].xml`, `extension/LICENSE.txt` and nine extension files.
5. **[Makefile](../Makefile)**: after the `docs-serve` target (line 124) add the block below (each recipe line starts with a tab), and add `vscode` to `.PHONY` (line 126). Check: `make vscode` writes `build/cove.vsix`; `touch src/lex/lexer.cpp && make vscode` regenerates the grammar, and `git diff --stat editors/` shows no change.

   ```make
   # The VS Code extension (docs/editors.md): the grammar, generated from the lexer's keywords when they change, and
   # the package, written with Python's standard library, without npm or the network.
   GRAMMAR := editors/vscode/syntaxes/cove.tmLanguage.json

   $(GRAMMAR): src/lex/lexer.cpp tools/vscode/gen_grammar.py
   	python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > $@.tmp && mv $@.tmp $@

   vscode: $(GRAMMAR)
   	python3 tools/vscode/package_vsix.py editors/vscode LICENSE $(ROOT_BUILDDIR)/cove.vsix
   ```

6. **Create `tests/project/test_vscode.sh`** from its addendum. Check: `make test` passes `project/test_vscode`. With gdb installed, change `"_tag"` to `"_len"` in `StringPrinter` and the test fails at the `(len 5, inline)` line; undo it. Change `int128_t` to `int256_t` in the grammar file and the test fails at the `cmp`; regenerate it.
7. **[.gitignore](../.gitignore)**: after `/tools/mkdocs/__pycache__/` (line 4) add `/editors/vscode/debugger/__pycache__/`, which LLDB's import writes when the scripts are loaded from the repository.
8. **[Dockerfile](../Dockerfile)**, the `test` stage (lines 54–62): before `RUN useradd`, add the `RUN` below; replace `COPY --chown=tester README.md ./` with `COPY --chown=tester README.md LICENSE ./`; after the `docs` copy add the three copies below. Check: `docker build --target test .` passes, if Docker is at hand; otherwise leave the check to CI and say so in the implementation notes.

   ```dockerfile
   # python3 runs the VS Code extension's checks (tests/project/test_vscode.sh); without node, gdb or LLDB here, that
   # test skips its other parts.
   RUN apt-get update \
       && apt-get install -y --no-install-recommends python3 \
       && rm -rf /var/lib/apt/lists/*
   ```

   ```dockerfile
   COPY --chown=tester src/lex/lexer.cpp ./src/lex/
   COPY --chown=tester editors ./editors
   COPY --chown=tester tools/vscode ./tools/vscode
   ```

9. **[tests/run.sh](../tests/run.sh)**: add `json` to the fence languages, on line 59 (`…|yaml|dockerfile|json)$/`) and in the message on line 182 (`…, text, yaml, dockerfile or json`). Check: `grep -c json tests/run.sh` prints 2.
10. **Create `docs/editors.md`** from *Addendum: docs/editors.md*, and add `  - Editors and debugging: editors.md` after `  - Building Cove programs: build.md` in [mkdocs.yml:76](../mkdocs.yml#L76). Check: `make docs` builds with `--strict`, and `make test` passes the fences of `docs/editors.md`.
11. **Make the other document edits** in *Documentation Impact*. Check: `make test` and `make docs` pass.
12. **Run *Verification*.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/package.json` |
| Create | `editors/vscode/language-configuration.json` |
| Create | `editors/vscode/extension.js` |
| Create | `editors/vscode/check.js` |
| Create | `editors/vscode/debug.js` |
| Create | `editors/vscode/syntaxes/cove.tmLanguage.json` (generated) |
| Create | `editors/vscode/syntaxes/cove.markdown.json` |
| Create | `editors/vscode/debugger/cove_gdb.py` |
| Create | `editors/vscode/debugger/cove_lldb.py` |
| Create | `tools/vscode/gen_grammar.py` |
| Create | `tools/vscode/package_vsix.py` |
| Create | `tests/project/test_vscode.sh` |
| Create | `docs/editors.md` |
| Modify | `Makefile` |
| Modify | `Dockerfile` |
| Modify | `.gitignore` |
| Modify | `tests/run.sh` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The rows reuse the tables of *Architecture Decisions*.

| Case | Expected | Covered by |
|---|---|---|
| the committed grammar against the generator | identical bytes | `test_vscode.sh`, part 1 |
| a keyword with no class, a class word that is no keyword, a word in two classes | the generator's message naming each, exit 1; no grammar | by hand, step 1 |
| the package | the 12 entries of step 4 | `test_vscode.sh`, part 2 |
| the saved files of the check-on-save table | the command and directory of each row | `test_vscode.sh`, part 3 (three rows) |
| `source/main.cove:2:14: error: no x` on `    int é = x;` | an Error from line 1, character 12 to 13, 0-based, message `no x` | `test_vscode.sh`, part 3 |
| `source/main.cove:1:5: note: here` on `int main() {` | an Information on `main`, characters 4 to 8 | `test_vscode.sh`, part 3 |
| a source excerpt line `    2 \|     int é = x;` | ignored | `test_vscode.sh`, part 3 |
| each row of the printer table | that text, in gdb and LLDB | `test_vscode.sh`, parts 4 and 5 (the heap `SmallVec` in gdb only); the `9999` row by hand |
| a break in `Point::sum` of `printers.cove` | `#0  printers::Point::sum (` in gdb's backtrace | `test_vscode.sh`, part 4 |
| the other rows of the frame-name table | as the table says | by hand, in VS Code's call stack |
| opening a `.cove` file | language Cove, the extension active, colours | by hand |
| a gutter click on a `.cove` line | a breakpoint is set; without the extension VS Code refuses | by hand |
| saving with `cove.path` naming a cove that has `check` and an error in the file | the error underlined, in the Problems view, source `cove` | by hand |
| saving again after fixing it | the diagnostic gone | by hand |
| `cove.path` naming a file that does not exist | one warning: `cove check: spawn … ENOENT (setting cove.path)` | by hand |
| a cove without `check` | one warning, `cove check: usage: cove [<command> [options] …`; diagnostics unchanged | by hand |
| an untrusted workspace, or `cove.checkOnSave` false | no check runs | by hand |
| F5 on a `cppdbg` launch with gdb | stops on a `.cove` breakpoint; call stack shows `main::Point::sum`; Variables show the printer table's texts | by hand (checked in the prototype) |
| F5 on a CodeLLDB launch | the same stops and values; the call stack keeps mangled names | by hand (checked in the prototype) |
| F5 with no `launch.json` | the C/C++ extension's own choice of configuration, unchanged | by hand |
| a task with `"problemMatcher": "$cove"` running `cove build` with an error | the error in the Problems view at its `.cove` line | by hand |
| a VS Code window on Windows connected to WSL | the extension listed under "WSL: …" as installed there; all the rows above hold | by hand, *Verification* |

---

## Verification

- `make` and `make test`: every test passes, `project/test_vscode` among them, with gdb installed so part 4 runs. Note in the implementation notes whether node and LLDB were found.
- LLDB part by hand when no `lldb` is installed: CodeLLDB ships one. In a copy of `tests/project/fixture`, `PATH=$(echo ~/.vscode-server/extensions/vadimcn.vscode-lldb-*/lldb/bin):$PATH COVE=<repo>/build/debug_checked/cove bash -e <repo>/tests/project/test_vscode.sh` passes; the prototype passed this with CodeLLDB 1.11.4's LLDB.
- Budget: count the code lines of `editors/vscode/*.js`, `editors/vscode/debugger/*.py`, `tools/vscode/*.py` and the three hand-written JSON files against the limits in *Overview*; `git diff --stat main -- src` prints nothing.
- `make docs` builds with `--strict`.
- In VS Code, on the user's own setup (Windows, a window connected to WSL), with the C/C++ extension and CodeLLDB installed in WSL and a release `cove` on `PATH` or in `cove.path`:
    1. `make vscode`, then in the WSL window's terminal `code --install-extension build/cove.vsix`. The Extensions view lists Cove under "WSL: …", not under "Local".
    2. Open `tests/project/fixture` as a folder: `source/main.cove` is coloured, with `import`, `impl` and `self` distinct from C's colours.
    3. Click the gutter on a line of `main`: a red dot stays.
    4. Add `int x = nosuch;` to `main`, save: `nosuch` is underlined with cove's message. Remove it and save: the diagnostic goes.
    5. Add the `cppdbg` example of `docs/editors.md` to `.vscode/launch.json`, build with `cove build`, press F5: it stops at the breakpoint; the call stack shows Cove names. Repeat with the CodeLLDB example.
    6. Open a Markdown file with a `cove` fence: the fence is coloured.
    7. Uninstall with `code --uninstall-extension covelang.cove`.
- Write in the implementation notes which of these steps passed, so that the untested Remote-WSL case is either confirmed or reported.

---

## Documentation Impact

`docs/editors.md` is the user page. The spec, the rationale and `docs/std/` describe the language and library, which do not change. `docs/build.md` stays the reference for commands; `docs/editors.md` links its "Checking" section, which the cove-check plan adds.

- **`mkdocs.yml`** (line 76): the nav entry of step 10.
- **`README.md`**: in the Documentation table, after the `Building Cove programs` row (line 85), add `| Set up VS Code, or debug a program | [Editors and debugging](docs/editors.md) |`. In the Install block (lines 93–99), after the `make docs` line, add `make vscode                   # writes build/cove.vsix, the VS Code extension (docs/editors.md)`.
- **`docs/tour.md`**: in "Where next", after the `Building programs` bullet (line 763), add `- [Editors and debugging](editors.md): the VS Code extension, diagnostics on save, and debugging in gdb and LLDB.`
- **`docs/from-c.md`**: at the end of the paragraph of "Reading and debugging the generated C" (line 254), add: `For VS Code, and for readable std values and Cove names in gdb, see [editors and debugging](editors.md).`
- **`CLAUDE.md`**:
    1. The first bullet (line 5): after "`docs/build.md` the tooling reference," add "`docs/editors.md` the VS Code extension and debugging,".
    2. The fence-language bullet (line 7): add `json` after `dockerfile`.
    3. The license-header bullet (line 8): "`tests/project/*.sh` and `tools/`)" becomes "`tests/project/*.sh`, `tools/` and the `.js` and `.py` files of `editors/`)", and after "documents carry none" add "; JSON files, which have no comments, carry none either".
    4. After the `make docs` bullet of "Building and testing" (line 15), add: "- `make vscode` writes `build/cove.vsix`, the VS Code extension of `editors/vscode/` (`docs/editors.md`), with Python's standard library and no npm: it regenerates `editors/vscode/syntaxes/cove.tmLanguage.json` from the lexer's `KEYWORDS` (`tools/vscode/gen_grammar.py`, which stops when a keyword has no colour class) when that is stale, then packages it (`tools/vscode/package_vsix.py`). `tests/project/test_vscode.sh` checks that the committed grammar is current, the package, `check.js` with node, and the debugger scripts with gdb and LLDB, skipping what is not installed. A change to the lexer's keywords updates `KEYWORD_CLASSES` and the grammar in the same change, and a change to the fields of `Str`, `String`, `Vec`, `SmallVec` or `Error` updates `editors/vscode/debugger/`."
    5. In the `Dockerfile` bullet (line 16), after "`--target test` running `tests/run.sh` against the installed compiler as an unprivileged user" add ", with `python3` for `test_vscode.sh`".
    6. After architecture item 8 (line 29), add item 9: "9. **Editor support** (`editors/vscode/`, `tools/vscode/`, `docs/editors.md`): one VS Code extension of plain JavaScript and JSON, `extensionKind` workspace, so it runs in WSL beside cove. `extension.js` calls each feature's `register…(context)`: `check.js` runs `cove check` (with `--tests` for a saved `*_test.cove`) on save in a trusted workspace (`checkTarget`, `parseDiagnostics`, which converts cove's byte columns to UTF-16), and `debug.js` adds `debugger/cove_gdb.py` (printers of `Str`, `String`, `Vec`, `SmallVec`, `Error` by C name, and the frame filter `cove`, which spells `a__b__f` as `a::b::f` and returns absolute file names) to `cppdbg` launches and `debugger/cove_lldb.py` (the same printers) to CodeLLDB's. The grammar is generated and committed; the problem matcher `$cove` is for tasks."
    7. Known gaps (line 31), at the end: "Editor support: the grammar guesses where it cannot resolve (a CamelCase name is a type, a name before `(` a function, a lower-case typedef, a function-like macro or a function pointer may be coloured wrongly); check on save sees saved files only, a check of the test build replaces the project's program diagnostics and the reverse, and diagnostics of a file outside the workspace stay until the next check of their target; the frame filter cannot tell type arguments from names (`std::vec::Vec::push::int`), and CodeLLDB keeps mangled names; the printers know std's layouts as they are, and `test_vscode.sh` notices a change of layout only where gdb or LLDB is installed; a launch of a C program while the extension is active also gets the scripts, so a C function named `a__b` shows as `a::b`; the problem matcher resolves relative paths against the workspace folder, so a project in a subfolder needs its own `fileLocation`."
    8. Decisions already made: after the "Null-safe access" bullet (line 72), add: "- Editor support (user decisions, 2026-11-26): one VS Code extension with no dependencies (no npm at run or build time) holding the language definition, a generated standalone TextMate grammar (semantic colours later, from the editor index), breakpoints in `.cove` files for cpptools and CodeLLDB, a problem matcher, gdb and LLDB printers for std types and a gdb frame decorator for Cove names; debugging through `#line` with existing debuggers, no debug adapter and no DWARF rewriting. Plan choices, not the user's: `editors/vscode/` and `tools/vscode/`, the grammar generated from the lexer's `KEYWORDS` and committed with a `make test` check, packaging with Python's `zipfile`, `extensionKind` workspace, check on save with `--tests` for a saved test file and each check replacing its target's diagnostics, the scripts added through debug configuration providers only while the extension is active, printers for `Str`, `String`, `Vec`, `SmallVec` and `Error`, the name `cove` and publisher `covelang` as placeholders until the user chooses."

---

## Potential Challenges

- **The plans this one depends on.** Without debug-info, `test_vscode.sh` part 4 finds no symbols, since the single-file build gets no `-g`; without cove-check, a save shows the usage warning; `docs/editors.md` links `build.md#checking`, which `make docs --strict` rejects until cove-check adds that section. Implement this plan after them, as the frontmatter says.
- **A Remote-WSL window was never tested.** The prototype ran in a VS Code 1.144 on Linux. If the extension ends up installed on the Windows side, a save shows `spawn cove ENOENT` and breakpoints still work; the fix is installing from the WSL window, as `docs/editors.md` says.
- **gdb asks about debuginfod in batch mode.** The test turns it off with `set debuginfod enabled off` first; without that, the prompt's text lands in `gdb.out`, which is harmless but noisy.
- **LLDB cannot read memory of a non-dumpable process.** A debuggee started with a preloaded library that calls `prctl(PR_SET_DUMPABLE, 0)` shows `<read memory … failed>`; this only happens with such crash guards, not in normal use.
- **`feature/vector-types` overlaps in documents only.** `git diff --stat main...feature/vector-types` touches `CLAUDE.md` (architecture items and the known-gaps line, which this plan also edits), `README.md` (the feature list, line 68, away from this plan's lines), `docs/tour.md` (line 465) and `docs/from-c.md` (lines 34, 121, 173). Whichever lands second merges `CLAUDE.md` by hand. It adds no keyword (vector types are written with the attribute `[[vector(n)]]` and swizzles are member names), so the grammar's class check stays quiet; gdb and LLDB print `vector_size` types natively.
- **The profiling and multiline-mapping plans.** Neither touches these files. VS Code opens profiling's `.cpuprofile` natively. With multiline-mapping, a C compiler's diagnostic still carries the C's column, which the problem matcher shows as it is.
- **cpptools' `MIMode`** is `gdb` on Linux by default; a user who sets `miDebuggerPath` to another gdb still gets the scripts, since only `MIMode: "lldb"` is excluded.

---

## Critical Files

- [src/lex/lexer.cpp:18-31](../src/lex/lexer.cpp#L18-L31): `KEYWORDS`, the generator's source.
- [lib/std/string.cove:17-44](../lib/std/string.cove#L17-L44), [lib/std/vec.cove:59-64](../lib/std/vec.cove#L59-L64), [lib/std/vec.cove:153-161](../lib/std/vec.cove#L153-L161), [lib/std/error.cove:13-25](../lib/std/error.cove#L13-L25): the layouts the printers read.
- [tools/mkdocs/hooks.py](../tools/mkdocs/hooks.py): the precedent for Python in `tools/`, its header, docstrings and typed constants.
- [Makefile:107-126](../Makefile#L107-L126): the docs targets the new target sits beside.
- [Dockerfile:54-62](../Dockerfile#L54-L62): the test stage.
- [tests/project/test_pkg_config.sh:46](../tests/project/test_pkg_config.sh#L46) and [tests/project/lib.sh](../tests/project/lib.sh): the skip idiom and the helpers.
- [tests/run.sh:57-60](../tests/run.sh#L57-L60): the fence languages.
- [plans/cove-check.md](cove-check.md): the command, its output format and exit statuses, and its "Checking" section of `docs/build.md`.
- [plans/debug-info.md](debug-info.md): debug information on by default, which the test and the launch examples rely on.

---

## Non-Goals

- **Publishing** to the Visual Studio Marketplace or Open VSX: not for now (user decision, 2026-11-26). The final name and publisher are still open, see *Open Questions*.
- **Go to definition, hover, references, outline, semantic colours and completion:** the editor-index plan, which adds `index.js` beside `check.js`.
- **Checks while typing, on open, or of unsaved text:** `cove check` reads saved files; the index plan decides unsaved text.
- **Cove names in CodeLLDB's call stack:** LLDB has no simple hook for renaming frames.
- **Printers for `Handle`, `Pool`, `Arena`, `Builder`, `Utf8` and vector types:** they print clearly as plain structs or through the `Vec` printer.
- **Loading the scripts without setup** through a `.debug_gdb_scripts` section in the executable: it needs compiler code and meets gdb's auto-load safe path.
- **Installing the scripts with `make install`:** command-line users source them from the repository or the installed extension.
- **`launch.json` snippets or a `debuggers` contribution:** `docs/editors.md` shows the configurations.
- **A colour-accuracy check in `make test`:** it needs VS Code's TextMate engine, which is an npm package.
- **Other editors:** the grammar is TextMate and the CLI is editor-neutral; nothing is packaged for them.
- **Profiling:** the profiling plan; VS Code opens `.cpuprofile` without help.

---

## Open Questions

- **The extension's name and publisher.** `package.json` uses `"name": "cove"` and `"publisher": "covelang"`, so the id is `covelang.cove`, as placeholders. A local install works with any values, but changing them later makes VS Code treat the new package as another extension, so the old one must be uninstalled. Whether `cove` clashes with an existing extension or language was not searched.
- **Publishing** (decided by the user, 2026-11-26): not for now. The extension is only packaged as a local `.vsix`; publishing waits for the name and publisher above.

---

## Addendum: tools/vscode/gen_grammar.py

```python
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Writes the TextMate grammar of the VS Code extension, editors/vscode/syntaxes/cove.tmLanguage.json, to stdout.

Usage: gen_grammar.py src/lex/lexer.cpp > editors/vscode/syntaxes/cove.tmLanguage.json

The keywords come from the lexer's KEYWORDS table, and each must belong to exactly one class below, so a keyword added
to the lexer stops the generator, and with it `make test`, until it has a colour. Everything else is regular
expressions in the Oniguruma syntax VS Code uses.
"""

import json
import re
import sys
from pathlib import Path

# The scope of each class of keyword, and its words. The scope names are TextMate's conventional ones, which themes
# colour.
KEYWORD_CLASSES: dict[str, set[str]] = {
    "keyword.control.cove": set("break case continue default do else for goto if return switch while".split()),
    "keyword.other.cove": {"import", "impl", "trait", "compose"},
    "storage.type.primitive.cove": set(
        "void bool char short int long float double signed unsigned _Bool _BitInt _Complex _Decimal128 _Decimal32 "
        "_Decimal64 _Imaginary __int128 int128_t uint128_t".split()
    ),
    "storage.type.cove": {"struct", "union", "enum"},
    "storage.modifier.cove": set(
        "alignas auto const constexpr extern inline register restrict static static_assert thread_local typedef "
        "volatile _Alignas _Atomic _Noreturn _Static_assert _Thread_local".split()
    ),
    "keyword.other.operator.cove": {"sizeof", "alignof", "typeof", "typeof_unqual", "_Alignof", "_Generic"},
    "constant.language.cove": {"true", "false", "nullptr"},
    "variable.language.cove": {"self", "Self"},
}

ID: str = r"[A-Za-z_]\w*"
# Type arguments after a name, with one level of nesting, on one line: `<int>`, `<T, Box<U>>`, `<T: ops::Ord>`.
ARGS: str = r"<(?=[A-Za-z_])(?:[\w\s*,:+]|<[\w\s*,:+]*>)+>"


def read_keywords(lexer: Path) -> set[str]:
    """
    Read the words of the KEYWORDS table of the lexer's source.

    Args:
        lexer: src/lex/lexer.cpp.

    Raises:
        SystemExit: if the table is missing.

    Returns:
        Each keyword the lexer knows.
    """
    table = re.search(r"KEYWORDS = std::to_array<std::string_view>\(\{(.*?)\}\);", lexer.read_text(), re.DOTALL)

    if table is None:
        sys.exit(f"{lexer}: no KEYWORDS table")

    return set(re.findall(r'"(\w+)"', table[1]))


def check_classes(keywords: set[str]) -> None:
    """
    Stop with a message unless every keyword is in exactly one class and every word of a class is a keyword.

    Args:
        keywords: the lexer's keywords.
    """
    classified = [word for words in KEYWORD_CLASSES.values() for word in words]
    unclassified = keywords - set(classified)
    stale = set(classified) - keywords
    repeated = {word for word in classified if classified.count(word) > 1}

    if unclassified or stale or repeated:
        sys.exit(
            "tools/vscode/gen_grammar.py: give each keyword one class in KEYWORD_CLASSES"
            f"; no class: {sorted(unclassified)}, not keywords: {sorted(stale)}, in two classes: {sorted(repeated)}"
        )


def words(names: set[str]) -> str:
    """
    A regular expression matching any of the words, longest first, so that no word matches only part of another.
    """
    return r"\b(?:" + "|".join(sorted(names, key=lambda w: (-len(w), w))) + r")\b"


def keyword_patterns(keywords: set[str]) -> list[dict]:
    """
    The patterns of the keywords: a tag keyword with its tag name, then each class.
    """
    tag = {
        "match": r"\b(struct|union|enum)\s+(" + ID + r")(?!\s*::|\w)",
        "captures": {"1": {"name": "storage.type.cove"}, "2": {"name": "entity.name.type.cove"}},
    }

    return [tag] + [{"match": words(names), "name": scope} for scope, names in KEYWORD_CLASSES.items()]


def name_patterns(keywords: set[str]) -> list[dict]:
    """
    The patterns of names, the first that matches winning. Without resolution, the case of a name and what follows it
    decide: CamelCase is a type, as Cove's naming convention has it, and a name before `(` is a function.
    """
    return [
        # .member: a method before ( or type arguments and (, else a field, whatever its case
        {
            "match": r"(?:(?<=\.)|(?<=->))\s*(" + ID + r")(?=\s*(?:" + ARGS + r")?\s*\()",
            "captures": {"1": {"name": "entity.name.function.member.cove"}},
        },
        {
            "match": r"(?:(?<=[^.]\.)|(?<=^\.)|(?<=->))\s*(" + ID + ")",
            "captures": {"1": {"name": "variable.other.property.cove"}},
        },
        # before ::, a type by the naming convention, else a module
        {"match": r"\b([A-Z]\w*)(?=\s*(?:" + ARGS + r")?\s*::)", "name": "entity.name.type.cove"},
        {"match": r"\b(" + ID + r")(?=\s*::)", "name": "entity.name.namespace.cove"},
        {"match": r"\b" + ID + r"_t\b(?!\s*\()", "name": "entity.name.type.cove"},
        {"match": r"\b[A-Z](?=\w*[a-z])\w*\b(?!\s*\()|\b[A-Z]\b(?!\s*\()", "name": "entity.name.type.cove"},
        {"match": r"\b" + ID + r"(?=\s*(?:" + ARGS + r")?\s*\()", "name": "entity.name.function.cove"},
        # an all-capitals name where only a type can be, else a constant
        {
            "match": r"\b[A-Z_][A-Z0-9_]+\b(?=\s+\*{0,2}[A-Za-z_]|\s*\*+\s*\)|\s+\*+\w)",
            "name": "entity.name.type.cove",
        },
        {"match": r"\b[A-Z][A-Z0-9_]+\b", "name": "variable.other.constant.cove"},
        # a lower-case name that starts a declaration: `name x =`, `name *x;`
        {
            "match": r"^\s*(?!" + words(keywords) + r")(" + ID + r")(?=(?:\s+\*{0,2}|\s*\*{1,2})[A-Za-z_]\w*\s*[=;(\[])",
            "captures": {"1": {"name": "entity.name.type.cove"}},
        },
        {"match": r"\b" + ID + r"\b", "name": "variable.other.cove"},
    ]


def grammar(keywords: set[str]) -> dict:
    """
    The whole grammar.
    """
    string_escape = r"\\(?:x[0-9A-Fa-f]+|[0-7]{1,3}|u[0-9A-Fa-f]{4}|U[0-9A-Fa-f]{8}|.|$)"
    placeholder = r"%%|%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|j|z|t|L)?[diouxXfFeEgGaAcspn]"

    return {
        "$comment": "Generated by tools/vscode/gen_grammar.py from src/lex/lexer.cpp; do not edit.",
        "name": "Cove",
        "scopeName": "source.cove",
        "patterns": [{"include": f"#{name}"} for name in ("comments", "import", "directive", "code")],
        "repository": {
            "code": {
                "patterns": [
                    {"include": f"#{name}"}
                    for name in ("comments", "strings", "numbers", "attribute", "keywords", "names", "operators")
                ]
            },
            "comments": {
                "patterns": [
                    {"name": "comment.block.documentation.cove", "begin": r"/\*\*(?!/)", "end": r"\*/"},
                    {"name": "comment.block.cove", "begin": r"/\*", "end": r"\*/"},
                    {"name": "comment.line.double-slash.cove", "begin": r"//", "end": r"$"},
                ]
            },
            "strings": {
                "patterns": [
                    {
                        "name": "string.quoted.double.cove",
                        "begin": r'(?:u8|[uUL])?"',
                        "end": r'"|$',
                        "patterns": [
                            {"name": "constant.character.escape.cove", "match": string_escape},
                            {"name": "constant.other.placeholder.cove", "match": placeholder},
                        ],
                    },
                    {
                        "name": "string.quoted.single.cove",
                        "begin": r"(?:u8|[uUL])?'",
                        "end": r"'|$",
                        "patterns": [{"name": "constant.character.escape.cove", "match": r"\\."}],
                    },
                ]
            },
            "numbers": {"name": "constant.numeric.cove", "match": r"(?<![\w.])(?:\d|\.\d)(?:[eEpP][+-]|[\w.]|'\w)*"},
            "import": {
                "begin": r"^\s*(?:(export)\s+)?(import)\b",
                "end": r";|(?=^\s*(?:import|impl|struct|trait)\b)",
                "beginCaptures": {"1": {"name": "keyword.control.export.cove"}, "2": {"name": "keyword.control.import.cove"}},
                "endCaptures": {"0": {"name": "punctuation.terminator.statement.cove"}},
                "patterns": [
                    {"include": "#comments"},
                    {"include": "#strings"},
                    {"match": r"\b(?:as|link|pkg)\b(?!\s*(?:::|;|,|\}))|\bc\b(?=\s*\")", "name": "keyword.control.import.cove"},
                    {
                        "begin": r"\{",
                        "end": r"\}",
                        "patterns": [
                            {"include": "#comments"},
                            {"match": r"\bas\b", "name": "keyword.control.import.cove"},
                            {"match": r"\b[A-Z_][A-Z0-9_]+\b", "name": "variable.other.constant.cove"},
                            {"match": r"\b[A-Z]\w*\b|\b\w+_t\b", "name": "entity.name.type.cove"},
                            {"match": ID, "name": "variable.other.cove"},
                        ],
                    },
                    {"match": ID, "name": "entity.name.namespace.cove"},
                ],
            },
            "directive": {
                "begin": r"^\s*(#\s*[a-z_]*)",
                "end": r"(?<!\\)$",
                "name": "meta.preprocessor.cove",
                "beginCaptures": {"1": {"name": "keyword.control.directive.cove"}},
                "patterns": [{"match": r"\\$", "name": "constant.character.escape.cove"}, {"include": "#code"}],
            },
            "attribute": {
                "begin": r"\[\[",
                "end": r"\]\]",
                "name": "meta.attribute.cove",
                "patterns": [
                    {"include": "#comments"},
                    {"include": "#strings"},
                    {"include": "#numbers"},
                    {"match": ID, "name": "entity.other.attribute-name.cove"},
                ],
            },
            "keywords": {"patterns": keyword_patterns(keywords)},
            "names": {"patterns": name_patterns(keywords)},
            "operators": {
                "patterns": [
                    {"match": r"\?\?|\?\.(?!\d)", "name": "keyword.operator.null-safe.cove"},
                    {"match": r"::", "name": "punctuation.separator.namespace.cove"},
                    {
                        "match": r"<<=|>>=|\.\.\.|->|\+\+|--|<<|>>|[<>=!+\-*/%&|^]=?|&&|\|\||[~?]",
                        "name": "keyword.operator.cove",
                    },
                ]
            },
        },
    }


def main() -> None:
    """
    Print the grammar for the lexer named on the command line.
    """
    if len(sys.argv) != 2:
        sys.exit("usage: gen_grammar.py src/lex/lexer.cpp")

    keywords = read_keywords(Path(sys.argv[1]))
    check_classes(keywords)
    print(json.dumps(grammar(keywords), indent=2))


if __name__ == "__main__":
    main()
```

---

## Addendum: tools/vscode/package_vsix.py

```python
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Packages the VS Code extension as a .vsix file, with Python's standard library only: no vsce, npm or network.

Usage: package_vsix.py editors/vscode LICENSE build/cove.vsix

A .vsix is a zip file holding the extension's files under `extension/`, a manifest `extension.vsixmanifest` and the
content types `[Content_Types].xml`, which VS Code reads when it installs the file.
"""

import json
import sys
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape

MANIFEST: str = """<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="{name}" Version="{version}" Publisher="{publisher}" />
    <DisplayName>{display}</DisplayName>
    <Description xml:space="preserve">{description}</Description>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{engine}" />
      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace" />
    </Properties>
    <License>extension/LICENSE.txt</License>
  </Metadata>
  <Installation><InstallationTarget Id="Microsoft.VisualStudio.Code" /></Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
    <Asset Type="Microsoft.VisualStudio.Services.Content.License" Path="extension/LICENSE.txt" Addressable="true" />
  </Assets>
</PackageManifest>
"""

CONTENT_TYPES: str = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json" />
  <Default Extension=".js" ContentType="application/javascript" />
  <Default Extension=".py" ContentType="text/plain" />
  <Default Extension=".txt" ContentType="text/plain" />
  <Default Extension=".vsixmanifest" ContentType="text/xml" />
</Types>
"""


def manifest(package: dict) -> str:
    """
    The vsixmanifest for the extension that package.json describes.
    """
    return MANIFEST.format(
        name=escape(package["name"]),
        version=escape(package["version"]),
        publisher=escape(package["publisher"]),
        display=escape(package["displayName"]),
        description=escape(package["description"]),
        engine=escape(package["engines"]["vscode"]),
    )


def main() -> None:
    """
    Write the .vsix named on the command line.
    """
    if len(sys.argv) != 4:
        sys.exit("usage: package_vsix.py EXTENSION_DIR LICENSE OUT.vsix")

    source, license_file, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    package = json.loads((source / "package.json").read_text())
    out.parent.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as vsix:
        vsix.writestr("extension.vsixmanifest", manifest(package))
        vsix.writestr("[Content_Types].xml", CONTENT_TYPES)
        vsix.write(license_file, "extension/LICENSE.txt")

        for file in sorted(source.rglob("*")):
            if file.is_file() and "__pycache__" not in file.parts:
                vsix.write(file, "extension/" + file.relative_to(source).as_posix())


if __name__ == "__main__":
    main()
```

---

## Addendum: editors/vscode/package.json

```json
{
  "name": "cove",
  "publisher": "covelang",
  "displayName": "Cove",
  "description": "Cove language support: highlighting, diagnostics on save, breakpoints, and std's types and Cove names in gdb and LLDB",
  "version": "0.1.0",
  "license": "SEE LICENSE IN LICENSE.txt",
  "private": true,
  "engines": { "vscode": "^1.90.0" },
  "main": "./extension.js",
  "extensionKind": ["workspace"],
  "categories": ["Programming Languages", "Debuggers", "Linters"],
  "capabilities": {
    "untrustedWorkspaces": {
      "supported": "limited",
      "description": "Checking runs cove, which runs pkg-config and passes the project's C flags to libclang, so it waits until the workspace is trusted.",
      "restrictedConfigurations": ["cove.path"]
    }
  },
  "activationEvents": ["onLanguage:cove", "workspaceContains:**/cove.project"],
  "contributes": {
    "languages": [
      { "id": "cove", "aliases": ["Cove", "cove"], "extensions": [".cove"], "configuration": "./language-configuration.json" },
      { "id": "toml", "filenames": ["cove.project"] }
    ],
    "grammars": [
      { "language": "cove", "scopeName": "source.cove", "path": "./syntaxes/cove.tmLanguage.json" },
      {
        "scopeName": "markdown.cove.codeblock",
        "path": "./syntaxes/cove.markdown.json",
        "injectTo": ["text.html.markdown"],
        "embeddedLanguages": { "meta.embedded.block.cove": "cove" }
      }
    ],
    "breakpoints": [{ "language": "cove" }],
    "problemMatchers": [
      {
        "name": "cove",
        "owner": "cove",
        "source": "cove",
        "fileLocation": ["autoDetect", "${workspaceFolder}"],
        "pattern": {
          "regexp": "^([^\\s:][^:]*):(\\d+):(\\d+): (?:fatal )?(error|warning|note): (.*)$",
          "file": 1,
          "line": 2,
          "column": 3,
          "severity": 4,
          "message": 5
        }
      }
    ],
    "configuration": {
      "title": "Cove",
      "properties": {
        "cove.path": {
          "type": "string",
          "default": "cove",
          "scope": "machine-overridable",
          "description": "The cove compiler that checks saved files: a name on PATH or an absolute path. A release build is about twenty times faster than build/debug_checked/cove."
        },
        "cove.checkOnSave": {
          "type": "boolean",
          "default": true,
          "description": "Run `cove check` when a .cove file is saved, and show its errors and warnings."
        }
      }
    }
  }
}
```

---

## Addendum: editors/vscode/language-configuration.json and syntaxes/cove.markdown.json

`language-configuration.json`: comments, brackets, auto-closing pairs (not `<`, which is also less-than), indentation, and the continuation of `/** … */` comments.

```json
{
  "comments": { "lineComment": "//", "blockComment": ["/*", "*/"] },
  "brackets": [["{", "}"], ["[", "]"], ["(", ")"]],
  "autoClosingPairs": [
    { "open": "{", "close": "}" }, { "open": "[", "close": "]" }, { "open": "(", "close": ")" },
    { "open": "\"", "close": "\"", "notIn": ["string", "comment"] },
    { "open": "'", "close": "'", "notIn": ["string", "comment"] },
    { "open": "/**", "close": " */", "notIn": ["string"] }
  ],
  "surroundingPairs": [["{", "}"], ["[", "]"], ["(", ")"], ["\"", "\""], ["'", "'"], ["<", ">"]],
  "wordPattern": "(-?\\d*\\.\\d\\w*)|([A-Za-z_][\\w]*)",
  "indentationRules": { "increaseIndentPattern": "^.*(\\{|\\()[^\"'`})]*$", "decreaseIndentPattern": "^\\s*[})]" },
  "onEnterRules": [
    { "beforeText": { "pattern": "^\\s*/\\*\\*(?!/)([^*]|\\*(?!/))*$" }, "afterText": { "pattern": "^\\s*\\*/$" }, "action": { "indent": "indentOutdent", "appendText": " * " } },
    { "beforeText": { "pattern": "^\\s*/\\*\\*(?!/)([^*]|\\*(?!/))*$" }, "action": { "indent": "none", "appendText": " * " } },
    { "beforeText": { "pattern": "^\\s*\\* ([^*]|\\*(?!/))*$" }, "action": { "indent": "none", "appendText": "* " } }
  ]
}
```

`syntaxes/cove.markdown.json`: colours a Markdown fence that names `cove` with the Cove grammar.

```json
{
  "scopeName": "markdown.cove.codeblock",
  "injectionSelector": "L:text.html.markdown",
  "patterns": [{
    "begin": "(^|\\G)(\\s*)(`{3,}|~{3,})\\s*(?i:(cove))(\\s+[^`~]*)?$",
    "end": "(^|\\G)(\\2|\\s{0,3})(\\3)\\s*$",
    "name": "markup.fenced_code.block.markdown",
    "beginCaptures": { "3": { "name": "punctuation.definition.markdown" }, "4": { "name": "fenced_code.block.language.markdown" } },
    "endCaptures": { "3": { "name": "punctuation.definition.markdown" } },
    "patterns": [{
      "begin": "(^|\\G)(\\s*)(.*)",
      "while": "(^|\\G)(?!\\s*([`~]{3,})\\s*$)",
      "contentName": "meta.embedded.block.cove",
      "patterns": [{ "include": "source.cove" }]
    }]
  }]
}
```

---

## Addendum: editors/vscode/extension.js

```js
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The Cove extension's entry point (docs/editors.md). Each feature lives in a file of its own and registers itself
// here; the extension needs no package beyond VS Code's API and Node's own modules.
'use strict';

const { registerCheckOnSave } = require('./check');
const { registerDebugSetup } = require('./debug');

/**
 * Start every feature. VS Code disposes what they register, through `context`, when the extension stops.
 *
 * @param context - the extension's context.
 */
function activate(context) {
    registerCheckOnSave(context);
    registerDebugSetup(context);
}

module.exports = { activate };
```

---

## Addendum: editors/vscode/check.js

```js
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Diagnostics on save: `cove check` on the saved file's project, or on the file alone, with its errors and warnings
// shown in the editor and the Problems view (docs/build.md, Checking).
'use strict';

const childProcess = require('child_process');
const fs = require('fs');
const path = require('path');
const vscode = require('vscode');

/** A located diagnostic of cove: path, line, column in bytes from 1, severity and message, one per line. */
const DIAGNOSTIC = /^([^\s:][^:]*):(\d+):(\d+): (error|warning|note): (.*)$/gm;

/** cove's severities as VS Code's. */
const SEVERITIES = {
    error: vscode.DiagnosticSeverity.Error,
    warning: vscode.DiagnosticSeverity.Warning,
    note: vscode.DiagnosticSeverity.Information,
};

/**
 * Check each .cove file when it is saved, in a trusted workspace, unless `cove.checkOnSave` is off. A save replaces
 * what the last check of the same target reported, and stops that check if it is still running.
 *
 * @param context - the extension's context.
 */
function registerCheckOnSave(context) {
    const collection = vscode.languages.createDiagnosticCollection('cove');
    const checks = new Map(); // target key -> { child, files }: the running check, and the files the last one reported

    const onSave = document => {
        const enabled = vscode.workspace.getConfiguration('cove').get('checkOnSave');

        if (enabled && vscode.workspace.isTrusted && document.languageId === 'cove' && document.uri.scheme === 'file') {
            runCheck(checkTarget(document.uri.fsPath), collection, checks);
        }
    };

    const stopAll = () => {
        for (const check of checks.values()) {
            check.child?.kill();
        }
    };

    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(onSave), { dispose: stopAll });
}

/**
 * What a check of a saved file runs. A file under a project's `source/` checks the project, in the project's
 * directory, and a test file (`*_test.cove`) checks its test build; any other file is checked alone, in its directory.
 *
 * @param file - the saved file's absolute path.
 * @returns `key`, the same for every file of one target, `cwd` and cove's arguments, `args`.
 */
function checkTarget(file) {
    for (let dir = path.dirname(file); dir !== path.dirname(dir); dir = path.dirname(dir)) {
        if (!fs.existsSync(path.join(dir, 'cove.project'))) {
            continue;
        }

        if (file.startsWith(path.join(dir, 'source') + path.sep)) {
            const tests = file.endsWith('_test.cove');

            return { key: dir, cwd: dir, args: tests ? ['check', '--tests'] : ['check'] };
        }

        break;
    }

    return { key: file, cwd: path.dirname(file), args: ['check', path.basename(file)] };
}

/**
 * Run one check, replacing the target's running one, and show its diagnostics when it ends. A check that fails without
 * a located diagnostic, such as a cove without the check command, is reported in a message instead.
 *
 * @param target - what to check, from checkTarget.
 * @param collection - the extension's diagnostics.
 * @param checks - the state of each target.
 */
function runCheck(target, collection, checks) {
    const check = checks.get(target.key) ?? { child: null, files: [] };
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    const child = childProcess.spawn(cove, target.args, { cwd: target.cwd });
    const stderr = [];

    check.child?.kill();
    check.child = child;
    checks.set(target.key, check);
    child.stderr.on('data', chunk => stderr.push(chunk));

    // A cove that cannot start reports here, and its close event then finds the check no longer current.
    child.on('error', error => {
        if (check.child === child) {
            check.child = null;
            vscode.window.showWarningMessage(`cove check: ${error.message} (setting cove.path)`);
        }
    });

    child.on('close', status => {
        if (check.child !== child) {
            return; // a later save replaced this check
        }

        check.child = null;

        const text = Buffer.concat(stderr).toString();
        const found = parseDiagnostics(target.cwd, text);

        if (status !== 0 && found.size === 0) {
            vscode.window.showWarningMessage(`cove ${target.args.join(' ')}: ${text.split('\n')[0] || `status ${status}`}`);

            return;
        }

        for (const file of check.files) {
            collection.delete(vscode.Uri.file(file));
        }

        for (const [file, diagnostics] of found) {
            collection.set(vscode.Uri.file(file), diagnostics);
        }

        check.files = [...found.keys()];
    });
}

/**
 * The located diagnostics in cove's output, by absolute file. A range covers the word at the reported column, or one
 * character; cove counts bytes, VS Code UTF-16 units, so the column is converted with the line's text.
 *
 * @param cwd - the directory the paths are relative to.
 * @param text - cove's stderr.
 * @returns a Map from each file to its diagnostics, in cove's order.
 */
function parseDiagnostics(cwd, text) {
    const found = new Map();
    const lines = new Map(); // file -> its lines, read once

    for (const match of text.matchAll(DIAGNOSTIC)) {
        const file = path.resolve(cwd, match[1]);

        if (!lines.has(file)) {
            lines.set(file, readLines(file));
        }

        const line = Number(match[2]) - 1;
        const lineText = lines.get(file)[line] ?? '';
        const start = Buffer.from(lineText).subarray(0, Number(match[3]) - 1).toString().length;
        const word = /^\w+/.exec(lineText.slice(start));
        const range = new vscode.Range(line, start, line, start + (word ? word[0].length : 1));
        const diagnostic = new vscode.Diagnostic(range, match[5], SEVERITIES[match[4]]);
        diagnostic.source = 'cove';

        if (!found.has(file)) {
            found.set(file, []);
        }

        found.get(file).push(diagnostic);
    }

    return found;
}

/**
 * The lines of a file as saved, or none when it cannot be read.
 *
 * @param file - an absolute path.
 * @returns the file's lines, without their line ends.
 */
function readLines(file) {
    try {
        return fs.readFileSync(file, 'utf8').split('\n');
    } catch {
        return [];
    }
}

module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics };
```

---

## Addendum: editors/vscode/debug.js

```js
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Debugging: Cove needs no debug adapter of its own, since #line makes gdb and LLDB stop on Cove lines. This file adds
// the debugger scripts in debugger/ to the C/C++ extension's and CodeLLDB's launches.
'use strict';

const path = require('path');
const vscode = require('vscode');

/**
 * Load debugger/cove_gdb.py into every launch of the C/C++ extension with gdb (type `cppdbg`), and
 * debugger/cove_lldb.py into every CodeLLDB launch (type `lldb`), while the extension is active.
 *
 * @param context - the extension's context, which also gives the scripts' directory.
 */
function registerDebugSetup(context) {
    const gdbScript = path.join(context.extensionPath, 'debugger', 'cove_gdb.py');
    const lldbScript = path.join(context.extensionPath, 'debugger', 'cove_lldb.py');

    context.subscriptions.push(
        vscode.debug.registerDebugConfigurationProvider('cppdbg', {
            resolveDebugConfiguration: (_folder, config) => withGdbScript(config, gdbScript),
        }),
        vscode.debug.registerDebugConfigurationProvider('lldb', {
            resolveDebugConfiguration: (_folder, config) => withLldbScript(config, lldbScript),
        }),
    );
}

/**
 * A cppdbg launch configuration that also turns on gdb's pretty-printers and frame filters and loads the gdb script.
 * An empty configuration, which asks the C/C++ extension to make one, and one for another debugger stay as they are.
 *
 * @param config - the launch configuration.
 * @param script - the absolute path of cove_gdb.py.
 * @returns the configuration, changed in place.
 */
function withGdbScript(config, script) {
    if (!config.type || (config.MIMode ?? 'gdb') !== 'gdb') {
        return config;
    }

    config.setupCommands = [
        ...(config.setupCommands ?? []),
        { text: '-enable-pretty-printing', ignoreFailures: true },
        { text: '-enable-frame-filters', ignoreFailures: true },
        { text: `-interpreter-exec console "source ${script}"`, ignoreFailures: true },
    ];

    return config;
}

/**
 * A CodeLLDB launch configuration that also loads the LLDB script; an empty configuration stays as it is.
 *
 * @param config - the launch configuration.
 * @param script - the absolute path of cove_lldb.py.
 * @returns the configuration, changed in place.
 */
function withLldbScript(config, script) {
    if (!config.type) {
        return config;
    }

    config.initCommands = [...(config.initCommands ?? []), `command script import "${script}"`];

    return config;
}

module.exports = { registerDebugSetup };
```

---

## Addendum: editors/vscode/debugger/cove_gdb.py

```python
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
gdb support for Cove programs: Cove names in backtraces, and the values of std's Str, String, Vec, SmallVec and Error.

Load it with `source cove_gdb.py`; the VS Code extension adds that command to every cppdbg launch. The printers read
the fields of lib/std/string.cove, vec.cove and error.cove, so a change to those layouts changes this file too.
"""

import re
from collections.abc import Iterator

import gdb
import gdb.printing
from gdb.FrameDecorator import FrameDecorator

# The suffixes of the copies the backend prints (inline, always-inline, va_list variant), left out of a frame's name.
COPY_SUFFIX: re.Pattern[str] = re.compile(r"__(?:inline|always_inline|va)__$")
# How many bytes of a string a value shows: enough to recognize it, little enough to read even from a broken value.
SUMMARY_BYTES: int = 200
# How many elements of a container a value lists: a panel stays fast on a large or corrupted length.
CHILDREN_MAX: int = 1000
# The domains std reserves for an Error, by number (lib/std/error.cove).
DOMAINS: dict[int, str] = {1: "ERRNO", 2: "STD"}


def cove_name(name: str) -> str:
    """
    The Cove spelling of a mangled C name, `std__vec__Vec__push__int` as `std::vec::Vec::push::int`; any name that
    starts with `_` or holds no `__` stays as it is.
    """
    if name.startswith("_") or "__" not in name:
        return name

    return COPY_SUFFIX.sub("", name).replace("__", "::")


def quoted(pointer: gdb.Value, length: int) -> str:
    """
    The first bytes of a string as a quoted literal.

    Args:
        pointer: the address of the first byte.
        length: how many bytes the string has.

    Returns:
        At most SUMMARY_BYTES bytes in quotes, then `...` if there are more, or `<unreadable>`.
    """
    count = min(length, SUMMARY_BYTES)

    try:
        raw = bytes(gdb.selected_inferior().read_memory(pointer, count)) if count else b""
    except gdb.MemoryError:
        return "<unreadable>"

    return '"' + raw.decode("utf-8", "backslashreplace") + '"' + ("..." if length > count else "")


class StrPrinter:
    """
    std::string::Str: its bytes and length.
    """

    def __init__(self, value: gdb.Value) -> None:
        self.value: gdb.Value = value

    def to_string(self) -> str:
        length = int(self.value["len"])

        return f"{quoted(self.value['data'], length)} (len {length})"


class StringPrinter:
    """
    std::string::String: its bytes, length and, on the heap, capacity. Bit 0 of `_alloc` marks the heap layout.
    """

    def __init__(self, value: gdb.Value) -> None:
        self.value: gdb.Value = value

    def to_string(self) -> str:
        if int(self.value["_alloc"]) & 1:
            length = int(self.value["_len"])

            return f"{quoted(self.value['_ptr'], length)} (len {length}, cap {int(self.value['_cap'])})"

        length = int(self.value["_tag"])

        return f"{quoted(self.value['_small'].address, length)} (len {length}, inline)"


class ElementsPrinter:
    """
    std::vec::Vec and SmallVec: their length and capacity, and their elements as an array. A SmallVec whose `_cap` is 0
    keeps its elements inline in `_small`, else in the block `_heap`.
    """

    def __init__(self, value: gdb.Value) -> None:
        self.value: gdb.Value = value

    def first(self) -> gdb.Value:
        """
        The address of the first element.
        """
        names = [field.name for field in self.value.type.strip_typedefs().fields()]

        if "_data" in names:
            return self.value["_data"]

        return self.value["_small"][0].address if int(self.value["_cap"]) == 0 else self.value["_heap"]

    def to_string(self) -> str:
        return f"len {int(self.value['_len'])}, cap {int(self.value['_cap'])}"

    def children(self) -> Iterator[tuple[str, gdb.Value]]:
        first = self.first()

        for i in range(min(int(self.value["_len"]), CHILDREN_MAX)):
            yield f"[{i}]", (first + i).dereference()

    def display_hint(self) -> str:
        return "array"


class ErrorPrinter:
    """
    std::error::Error: success, or its code and domain.
    """

    def __init__(self, value: gdb.Value) -> None:
        self.value: gdb.Value = value

    def to_string(self) -> str:
        code = int(self.value["code"])
        domain = int(self.value["domain"])

        return "success" if code == 0 else f"code {code}, domain {DOMAINS.get(domain, domain)}"


class CoveFrame(FrameDecorator):
    """
    A frame shown with the Cove name of its function.
    """

    def function(self) -> str | int | None:
        name = super().function()

        return cove_name(name) if isinstance(name, str) else name

    def filename(self) -> str | None:
        # gdb's MI leaves out the fullname of a decorated frame, so VS Code opens the source only by an absolute path.
        symtab = self.inferior_frame().find_sal().symtab

        return symtab.fullname() if symtab else super().filename()


class CoveNames:
    """
    The frame filter that decorates every frame with CoveFrame.
    """

    name: str = "cove"
    priority: int = 100  # gdb runs filters from the highest priority; no other filter is expected
    enabled: bool = True

    def filter(self, frames: Iterator[FrameDecorator]) -> Iterator[FrameDecorator]:
        return map(CoveFrame, frames)


def std_printers() -> gdb.printing.RegexpCollectionPrettyPrinter:
    """
    The printers of std's types, chosen by the C name of the struct.
    """
    printers = gdb.printing.RegexpCollectionPrettyPrinter("cove")
    printers.add_printer("Str", "^std__string__Str$", StrPrinter)
    printers.add_printer("String", "^std__string__String$", StringPrinter)
    printers.add_printer("Vec", "^std__vec__(Small)?Vec__", ElementsPrinter)
    printers.add_printer("Error", "^std__error__Error$", ErrorPrinter)

    return printers


gdb.printing.register_pretty_printer(None, std_printers(), replace=True)
gdb.frame_filters[CoveNames.name] = CoveNames()
```

---

## Addendum: editors/vscode/debugger/cove_lldb.py

```python
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
LLDB support for Cove programs: the values of std's Str, String, Vec, SmallVec and Error.

Load it with `command script import cove_lldb.py`; the VS Code extension adds that command to every CodeLLDB launch.
The summaries read the fields of lib/std/string.cove, vec.cove and error.cove, so a change to those layouts changes
this file too.
"""

import lldb

# How many bytes of a string a value shows: enough to recognize it, little enough to read even from a broken value.
SUMMARY_BYTES: int = 200
# How many elements of a container a value lists: a panel stays fast on a large or corrupted length.
CHILDREN_MAX: int = 1000
# The domains std reserves for an Error, by number (lib/std/error.cove).
DOMAINS: dict[int, str] = {1: "ERRNO", 2: "STD"}


def field(value: lldb.SBValue, name: str) -> int:
    """
    The unsigned value of the field `name` of `value`.
    """
    return value.GetChildMemberWithName(name).GetValueAsUnsigned()


def quoted(value: lldb.SBValue, address: int, length: int) -> str:
    """
    The first bytes of a string as a quoted literal.

    Args:
        value: any value of the process that holds the string.
        address: the address of the first byte.
        length: how many bytes the string has.

    Returns:
        At most SUMMARY_BYTES bytes in quotes, then `...` if there are more, or `<unreadable>`.
    """
    count = min(length, SUMMARY_BYTES)

    if count == 0:
        return '""'

    error = lldb.SBError()
    raw = value.GetProcess().ReadMemory(address, count, error)

    if not error.Success():
        return "<unreadable>"

    return '"' + raw.decode("utf-8", "backslashreplace") + '"' + ("..." if length > count else "")


def str_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::string::Str: its bytes and length.
    """
    length = field(value, "len")

    return f"{quoted(value, field(value, 'data'), length)} (len {length})"


def string_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::string::String: its bytes, length and, on the heap, capacity. Bit 0 of `_alloc` marks the heap layout.
    """
    if field(value, "_alloc") & 1:
        length = field(value, "_len")

        return f"{quoted(value, field(value, '_ptr'), length)} (len {length}, cap {field(value, '_cap')})"

    length = field(value, "_tag")
    small = value.GetChildMemberWithName("_small").GetLoadAddress()

    return f"{quoted(value, small, length)} (len {length}, inline)"


def elements_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::vec::Vec and SmallVec: their length and capacity.
    """
    raw = value.GetNonSyntheticValue()

    return f"len {field(raw, '_len')}, cap {field(raw, '_cap')}"


def error_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::error::Error: success, or its code and domain.
    """
    code = value.GetChildMemberWithName("code").GetValueAsSigned()
    domain = field(value, "domain")

    return "success" if code == 0 else f"code {code}, domain {DOMAINS.get(domain, domain)}"


class Elements:
    """
    The elements of a std::vec::Vec or SmallVec as children. A SmallVec whose `_cap` is 0 keeps its elements inline in
    the array `_small`, else in the block `_heap`.
    """

    def __init__(self, value: lldb.SBValue, _: dict) -> None:
        self.value: lldb.SBValue = value
        self.address: int = 0
        self.item: lldb.SBType = lldb.SBType()
        self.count: int = 0
        self.update()

    def update(self) -> bool:
        data = self.value.GetChildMemberWithName("_data")

        if not data.IsValid():
            data = self.value.GetChildMemberWithName("_small" if field(self.value, "_cap") == 0 else "_heap")

        if data.GetType().IsArrayType():
            self.address = data.GetLoadAddress()
            self.item = data.GetType().GetArrayElementType()
        else:
            self.address = data.GetValueAsUnsigned()
            self.item = data.GetType().GetPointeeType()

        self.count = min(field(self.value, "_len"), CHILDREN_MAX)

        return False  # LLDB asks again at the next stop, so the children are never stale

    def num_children(self) -> int:
        return self.count

    def has_children(self) -> bool:
        return True

    def get_child_index(self, name: str) -> int:
        return int(name.strip("[]"))

    def get_child_at_index(self, index: int) -> lldb.SBValue:
        return self.value.CreateValueFromAddress(f"[{index}]", self.address + index * self.item.GetByteSize(), self.item)


def __lldb_init_module(debugger: lldb.SBDebugger, _: dict) -> None:
    """
    Register the summaries and the children in the category `cove`, chosen by the C name of the struct.
    """
    elements = '-x "^(struct )?std__vec__(Small)?Vec__"'

    for command in (
        f'type summary add -w cove -F {__name__}.str_summary -x "^(struct )?std__string__Str$"',
        f'type summary add -w cove -F {__name__}.string_summary -x "^(struct )?std__string__String$"',
        f'type summary add -w cove -F {__name__}.error_summary -x "^(struct )?std__error__Error$"',
        f"type summary add -e -w cove -F {__name__}.elements_summary {elements}",
        f"type synthetic add -w cove -l {__name__}.Elements {elements}",
        "type category enable cove",
    ):
        debugger.HandleCommand(command)
```

---

## Addendum: tests/project/test_vscode.sh

```sh
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")
ext=$repo/editors/vscode

# The committed grammar is what the generator makes from the lexer's keywords.
python3 "$repo/tools/vscode/gen_grammar.py" "$repo/src/lex/lexer.cpp" | cmp - "$ext/syntaxes/cove.tmLanguage.json"

# Every JSON file parses, and the package holds the manifest, the license and each of the extension's files.
python3 -c 'import json, sys; [json.load(open(f)) for f in sys.argv[1:]]' $(find "$ext" -name '*.json')
python3 "$repo/tools/vscode/package_vsix.py" "$ext" "$repo/LICENSE" cove.vsix
listed=$(python3 -m zipfile -l cove.vsix)

for entry in extension.vsixmanifest '[Content_Types].xml' extension/LICENSE.txt $(cd "$ext" && find . -type f ! -path '*/__pycache__/*' | sed 's|^\./|extension/|'); do
    [[ $listed == *"$entry "* ]]
done

# check.js, without VS Code: which command a save runs, and where a diagnostic lands, its byte column read as UTF-16.
if command -v node >/dev/null; then
    for file in "$ext"/*.js; do
        node --check "$file"
    done

    mkdir -p proj/source loose
    touch proj/cove.project
    printf 'int main() {\n    int \xc3\xa9 = x;\n}\n' >proj/source/main.cove
    EXT=$ext node - <<'END'
const assert = require('assert');
const Module = require('module');
const load = Module._load;
Module._load = (request, ...rest) => request !== 'vscode' ? load(request, ...rest) : {
    DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2 },
    Range: class { constructor(...at) { this.at = at; } },
    Diagnostic: class { constructor(range, message, severity) { Object.assign(this, { range, message, severity }); } },
};
const { checkTarget, parseDiagnostics } = require(`${process.env.EXT}/check.js`);
const proj = `${process.cwd()}/proj`;
assert.deepStrictEqual(checkTarget(`${proj}/source/main.cove`).args, ['check']);
assert.deepStrictEqual(checkTarget(`${proj}/source/a/b_test.cove`).args, ['check', '--tests']);
assert.deepStrictEqual(checkTarget(`${proj}/other/c.cove`), { key: `${proj}/other/c.cove`, cwd: `${proj}/other`, args: ['check', 'c.cove'] });
const found = parseDiagnostics(proj, 'source/main.cove:2:14: error: no x\n    2 |     int é = x;\nsource/main.cove:1:5: note: here\n');
const [error, note] = found.get(`${proj}/source/main.cove`);
assert.deepStrictEqual([error.range.at, error.message, error.severity], [[1, 12, 1, 13], 'no x', 0]);
assert.deepStrictEqual([note.range.at, note.severity], [[0, 4, 0, 8], 2]);
END
fi

# The values of std's types and the Cove names of frames, through the debugger scripts. Each part needs its debugger.
cat >printers.cove <<'END'
import std::string { Str, String };
import std::vec { Vec, SmallVec, Cap4 };
import std::error { Error };

struct Point {
    int x;
    int y;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

int main() {
    Str view = "hello";
    String small = {};
    String big = {};
    Vec<int> numbers = {};
    SmallVec<int, Cap4> few = {};
    SmallVec<int, Cap4> many = {};
    Error ok = {};
    Error bad = { 2, 1 };
    Point p = { 3, 4 };

    (void)small.append("short");
    (void)big.append("a string that is too long to stay inline");

    for (int i = 0; i < 6; i++) {
        (void)numbers.push(i * 10);
        (void)many.push(i);
    }

    (void)few.push(7);

    return p.sum() + (int)view.len + ok.code + bad.code - 14;
}
END
"$COVE" build printers.cove -o printers

if command -v gdb >/dev/null; then
    gdb -batch -nx -ex 'set debuginfod enabled off' -ex "source $ext/debugger/cove_gdb.py" -ex 'break printers__Point__sum' \
        -ex run -ex 'bt 2' -ex up -ex 'p view' -ex 'p small' -ex 'p big' -ex 'p numbers' -ex 'p few' -ex 'p many' \
        -ex 'p ok' -ex 'p bad' ./printers >gdb.out 2>&1
    grep -q '^#0  printers::Point::sum (' gdb.out
    grep -qF '= "hello" (len 5)' gdb.out
    grep -qF '= "short" (len 5, inline)' gdb.out
    grep -qF '= "a string that is too long to stay inline" (len 40, cap ' gdb.out
    grep -qF '= len 6, cap 8 = {0, 10, 20, 30, 40, 50}' gdb.out
    grep -qF '= len 1, cap 0 = {7}' gdb.out
    grep -qF '= len 6, cap 8 = {0, 1, 2, 3, 4, 5}' gdb.out
    grep -qF '= success' gdb.out
    grep -qF '= code 2, domain ERRNO' gdb.out
fi

if command -v lldb >/dev/null; then
    PYTHONDONTWRITEBYTECODE=1 lldb -b -o "command script import $ext/debugger/cove_lldb.py" -o 'b printers__Point__sum' -o run -o 'frame select 1' \
        -o 'frame variable view small big numbers few ok bad' ./printers >lldb.out 2>&1
    grep -qF 'view = "hello" (len 5)' lldb.out
    grep -qF 'small = "short" (len 5, inline)' lldb.out
    grep -qF 'big = "a string that is too long to stay inline" (len 40, cap ' lldb.out
    grep -qF 'numbers = len 6, cap 8 {' lldb.out
    grep -qF 'few = len 1, cap 0 {' lldb.out
    grep -qF '[5] = 50' lldb.out
    grep -qF 'ok = success' lldb.out
    grep -qF 'bad = code 2, domain ERRNO' lldb.out
fi
```

---

## Addendum: docs/editors.md

Write this page as it stands. Its fences are `sh` and `json` only, and it has no whole-file `cove` block.

````markdown
# Editors and Debugging

Cove comes with a VS Code extension, in `editors/vscode/` of the repository. It colours `.cove` files and `cove` blocks in Markdown, checks each `.cove` file you save with `cove check` and shows its errors and warnings, lets you set breakpoints in `.cove` files, and makes gdb and LLDB show std's types readably and Cove names in the call stack. It has no dependencies and needs no network. Debugging uses the debuggers you already have: the generated C carries `#line` directives, and every build includes debug information ([building programs](build.md#coveproject)), so gdb and LLDB stop on Cove lines.

## Installing the extension

Build the package in the repository, then install it:

```sh
make vscode                                # writes build/cove.vsix; needs only python3
code --install-extension build/cove.vsix
```

The extension runs where your files and `cove` are. If VS Code runs on Windows with your code in WSL, run both commands in the terminal of a VS Code window connected to WSL, so that the extension is installed in WSL; the Extensions view then lists Cove under "WSL". "Install from VSIX…" in the Extensions view's menu of that window does the same. To update, build and install again; to remove the extension, run `code --uninstall-extension covelang.cove`.

Debugging also needs Microsoft's C/C++ extension (`ms-vscode.cpptools`) with gdb, or CodeLLDB (`vadimcn.vscode-lldb`), installed in the same place.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `cove.path` | `cove` | The `cove` that checks saved files: a name on `PATH` or an absolute path |
| `cove.checkOnSave` | `true` | Check each `.cove` file when it is saved |

Point `cove.path` at a release build (`make PROFILE=release`, then `build/release/cove`, or an installed `cove`): the default `build/debug_checked/cove` checks with sanitizers and is about twenty times slower.

## Errors and warnings on save

When you save a `.cove` file, the extension runs [`cove check`](build.md#checking) and shows what it reports in the editor and in the Problems view. Which check runs depends on the file:

| Saved file | Runs, in |
|---|---|
| a file under `source/` of a project | `cove check`, in the project directory |
| a test file, `source/…/name_test.cove` | `cove check --tests`, in the project directory |
| any other `.cove` file | `cove check name.cove`, in the file's directory |

Each check replaces what the last check of the same project, or of the same single file, reported. So after you save a test file you see the errors of the test build, and after you save another file those of the program. `cove check` reads files as saved, so unsaved changes in other files are not seen. A check that cannot run, such as one with a `cove` older than the `check` command, shows a message instead.

Checks run only in a workspace you trust, since `cove check` runs pkg-config and passes your project's C flags to libclang.

## Building from VS Code

The extension defines the problem matcher `$cove`, which reads cove's errors and those of the C compiler, so a task's errors appear in the Problems view. A build task in `.vscode/tasks.json`:

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "cove build",
      "type": "shell",
      "command": "cove build",
      "problemMatcher": "$cove",
      "group": { "kind": "build", "isDefault": true }
    }
  ]
}
```

The matcher reads paths relative to the workspace folder, which is where they are when the project is the folder you opened. A C compiler's error carries the column of the generated C, not of your line.

## Debugging in VS Code

Click in the gutter of a `.cove` file to set a breakpoint, as in C. A launch configuration in `.vscode/launch.json` starts the program that `cove build` writes, `build/debug/<name>`, `<name>` being the project's name in `cove.project`. One configuration for the C/C++ extension with gdb, and one for CodeLLDB:

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Debug with gdb",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "MIMode": "gdb",
      "preLaunchTask": "cove build"
    },
    {
      "name": "Debug with CodeLLDB",
      "type": "lldb",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "preLaunchTask": "cove build"
    }
  ]
}
```

The extension adds the commands that load its debugger scripts to every such configuration, so you write nothing else. In conditions and the Watch view, `.` works as in Cove: `self.x == 3`, `shape.size` through a pointer.

## What the debugger shows

std's types show their contents instead of their fields:

| Value | Shown as |
|---|---|
| `Str` | `"hello" (len 5)` |
| `String`, short enough to stay inline | `"short" (len 5, inline)` |
| `String` on the heap | `"a longer text…" (len 40, cap 55)` |
| `Vec<T>`, `SmallVec<T, C>` | `len 6, cap 8`, and the elements, which you can open |
| `Error` | `success`, or `code 2, domain ERRNO` |

A string shows at most 200 bytes and a container its first 1,000 elements. A `Pool<T>` shows its slots through the `Vec` it holds.

With gdb, the call stack shows Cove names: `geo::Shape::area` for the C function `geo__Shape__area`, and `std::string::String::append` for its inline copy. A copy of a generic function shows its type arguments as further names, `std::vec::Vec::push::int`. CodeLLDB shows the C names.

## gdb and LLDB on the command line

Load the scripts yourself, from the repository or from the installed extension (in WSL, `~/.vscode-server/extensions/covelang.cove-0.1.0/debugger/`):

```sh
gdb -ex 'source editors/vscode/debugger/cove_gdb.py' build/debug/hello
lldb -o 'command script import editors/vscode/debugger/cove_lldb.py' build/debug/hello
```

A `source` line with the script's absolute path in `~/.gdbinit` loads it in every gdb session. In gdb, `bt` then shows Cove names and `print` std's values; in LLDB, `frame variable` shows std's values.

## Limits

- A method call is not debugger syntax: `v.sum()` does not evaluate, while the C function does, `geo__Vec2__sum(&v)`.
- A promoted member needs the composed field's path: `circle.base.id`, not `circle.id`.
- `??` and `?.` are not debugger syntax, and the temporaries they and multiple return values use show among the locals as `cove_…__`.
- C macros cannot be evaluated.
- Only the types in the table above have printers; others show their fields.
- The colours come from a grammar, which guesses where it would need to resolve names: a CamelCase name is coloured as a type and a name before `(` as a function, so a lower-case typedef, a function-like macro or a function pointer can get the wrong colour.

## Other editors

The VS Code extension is the only one so far. `cove check` works from any editor that can run a command on save and read `path:line:column: severity: message` lines, and the grammar in `editors/vscode/syntaxes/cove.tmLanguage.json` is a TextMate grammar, which several editors read.
````

---

## Notes

[^prototype]: Every file in the addenda was written in a scratch copy of the layout at `8cd0038` and run there. The grammar scored as the research's did (next note). `package_vsix.py` wrote an 18.7 kB `.vsix` that a private VS Code 1.144 installed with `code --install-extension` into a scratch extensions directory. In that VS Code, with the installed files as the extension, in a scratch project: the extension activated, a gutter click set a breakpoint on line 14, a save ran `cove.path` (a stub printing one diagnostic) as `cove check` in the project directory and the diagnostic covered `self` at 14:16, the C/C++ extension 1.35.6 with gdb 15.1 stopped there with the frames `main::Point::sum(…)` and `main()` and absolute source paths and showed the printer table's values, and CodeLLDB 1.11.4 showed the same values with the frames `main__Point__sum` and `main`. `test_vscode.sh` passed with gdb 15.1, with node 25, and with CodeLLDB's LLDB on `PATH`, with `--cflag -g` added to its build because debug-info is not merged yet; it failed when an expected column or printer text was changed. The code-line counts in *Overview* are of these files.

[^layout]: The research proposed `editors/vscode/`. `tools/vscode/` for everything was considered: `tools/` holds build helpers, and a shipped extension is a product, not a helper. One directory holding both the extension and its build scripts would make the packer filter its own scripts out.

[^grammar-source]: The lexer's table is the only list of keywords in the repository, and the research's generator read it the same way. The punctuators are few and stable, and the operator rule must order them for TextMate, so they are written in the generator. Generating the grammar at package time instead of committing it was considered: it needs no check, but then the extension directory does not work as it is (`code --extensionDevelopmentPath=editors/vscode`), and colour changes never show in review.

[^score]: The research scored grammars against the compiler's own token classes on all 396 `.cove` files of `tests/` and `lib/` at `030b979`, with VS Code's TextMate engine and the Dark+ theme: the standalone grammar was 99.4 % right and 0.35 % wrong, five rules layered on C's grammar 97.1 % and 0.69 %, C's grammar alone 88.0 % and 2.04 %. This plan's generator, run with that scorer and oracle, gave the same 99.4 % and 0.35 % (142 wrong of 40,531 tokens); its changes do not move it, since those files use no 128-bit type and `struct`, `union` and `enum` keep their colour. The scorer needs the npm packages `vscode-textmate` and `vscode-oniguruma`, so it stays out of the repository. The remaining wrong colours need name resolution (function-like macros such as `va_arg`, lower-case typedefs, function pointers), which the index's semantic colours will supply.

[^packaging]: The research packaged its prototype the same way (`mkvsix.py`, a hand-written manifest and Python's `zipfile`), and a real VS Code installed and ran it. `vsce`, Microsoft's packager, is an npm package and is ruled out by the user's decision. `zip` is not installed on this machine, while Python 3 already builds the website. The file is named without a version, so `make vscode` always writes the same path; the version is in the manifest.

[^remote]: VS Code runs a workspace extension's code in the remote (WSL) extension host and applies its declarative contributions in the local window. The research installed its prototype with the WSL server's `code` into a private directory, and this plan's prototype ran in a Linux VS Code; neither ran a Windows window connected to WSL, which is how the user works, so *Verification* checks that by hand.

[^check-kinds]: The cove-check plan leaves the choice to the editor: run `cove check --tests` beside `cove check`, or only when a test file is saved. Running both on every save would double the time and show each shared module's diagnostics twice. Replacing by target, rather than keeping one collection per kind, means a diagnostic is never shown twice and never outlives the next check of its project; the cost is that saving an ordinary file hides the errors only the test build had, until a test file is saved again.

[^check-errors]: A usage error prints `USAGE` and exits 2 ([src/main.cpp:679-683](../src/main.cpp#L679-L683)). Errors without a place print `cove: error: …` ([src/support/diag.cpp:45](../src/support/diag.cpp#L45)). Neither would show as a diagnostic, so a message is the only way the user learns that checking failed. On spawn failure Node emits `error`, and may emit `close` after it; the `error` handler marks the check finished, so a `close` shows no second message.

[^activation]: The provider must not change a launch with no `type`: such a configuration asks the C/C++ extension to make one, and an added `setupCommands` field would make it look filled in. The research's prototype registered on `onDebugResolve:cppdbg`, which activates the extension in every workspace that debugs C; activating only on Cove files and projects keeps C-only workspaces untouched.

[^cli-scripts]: A `.debug_gdb_scripts` section would let gdb load the printers by itself, but needs compiler code (the budget for `src/` is 0) and gdb refuses scripts outside its auto-load safe path unless the user configures it, so it saves no setup.

[^printer-choice]: The research's printers were written for a planned `String` layout and test its `_tag` against a length; at `8cd0038` the heap layout is marked by bit 0 of `_alloc` instead, so they were rewritten and checked against a program using both layouts. `SmallVec`'s two layouts are told apart by `_cap` 0, as its methods do. `Error` gains the names of std's two domains because the numbers alone mean little.

[^frame-names]: The rule cannot tell a type argument from a name, so a generic copy shows as `std::vec::Vec::push::int`, and a nested instance keeps its `_end` marker. The research found the absolute-path trap only through a screenshot: with a decorated frame, cpptools could not open the source. The prototype's machine-interface output (`-stack-list-frames`) showed `func="main::Point::sum"` with an absolute `file` and no `fullname`, and the stack frames VS Code received carried the absolute source path.

[^test-scope]: The research also proposed gdb batch runs on the line-mapping cases; those belong to the line-mapping plans, which test with `__LINE__` and need no debugger. A JavaScript test of the debug provider would need VS Code, so it is checked by hand. The Docker image could also get gdb, but ptrace inside a BuildKit build depends on the builder's security settings, and a test that may break CI for reasons outside Cove is worse than a skipped one.

## Implementation Notes

- **`.dockerignore` gains `!editors/` and `!tools/vscode/`.** The plan's Dockerfile step copies `editors/` and `tools/vscode/` into the test stage, but `.dockerignore` is an allowlist of what the build context holds, which the plan did not list among its files, so the first `docker build --target test .` failed with `"/tools/vscode": not found`. The two lines go in the tooling commit with the Dockerfile; with them, the four files the plan budgets (Makefile, Dockerfile, `.gitignore`, `tests/run.sh`) add 24 lines and `.dockerignore` 2 more. `docker build --target test .` then passed: 357 tests, `project/test_vscode` among them with parts 1, 2 and the build of part 4 (no node, gdb or LLDB in the image).
- **The test also checks an unlocated error.** As the implementer's brief asked, `test_vscode.sh` part 3 asserts that `parseDiagnostics` finds nothing in `cove: error: no *_test.cove files in source/`, the line `cove check --tests` prints with status 1 in a project without test files, so `check.js` shows it as a warning message and leaves the diagnostics alone. The test's build of `printers.cove` had no `--cflag -g` to drop: debug information is on by default.
- **CLAUDE.md's decision bullet records the user's later decisions.** The plan's text listed the name `cove` and publisher `covelang` among the plan's choices; since the plan was written the user decided not to publish (a local `.vsix` only) and to keep both placeholders, so the bullet gives these as user decisions of 2026-11-26.
- **Verification's step 4 needs a Cove error.** `int x = nosuch;` gets no diagnostic from `cove check`, since an unresolved unqualified name is assumed to come from C and only the C compiler would reject it. The VS Code run below used `int bad_use = p.nosuch;` (`'struct Point' has no member named 'nosuch'`) and, in a test file, `test::nosuch_t();`.
- **Audit round 1: the `Vec` printers no longer take a method's results struct.** The plan matched "every instance whose name starts `std__vec__Vec__` or `std__vec__SmallVec__`", but the results struct of a copy of `pop`, `std__vec__Vec__pop__int__ret` (spec 6.2, `<copy name>__ret`), starts the same way, so a destructuring temporary of `pop()` printed a Python exception in gdb and a false `len 0, cap 0` in LLDB. The rule the fix restores: the elements printers apply to the instance structs of `Vec` and `SmallVec` only. Its readers are the two registrations, gdb's `add_printer` and LLDB's summary and synthetic provider, which now share one pattern, `^(struct )?std__vec__(Small)?Vec__(?!.*__ret$)` (gdb's without the `struct ` part); LLDB's own type regexes have no lookahead, so LLDB applies it through `--recognizer-function` (`is_elements`), and nothing else matches by name. `--recognizer-function` needs LLDB 16 or later (CodeLLDB 1.11.4 has 19, Ubuntu 24.04 18); on an older LLDB the two registrations fail inside `HandleCommand` and `Vec` and `SmallVec` show their fields, where the plan's `-x` form worked on any version. An instance's name ends in its last type argument's form, which ends in `__ret` only for a struct named `ret`; that case prints as a plain struct and is listed in CLAUDE.md's known gaps. The test, strengthened first and failing in gdb before the fix, pops from a `SmallVec` and checks the temporary prints `{_0 = 60, _1 = true}` in gdb and `_0 = 60` in LLDB, with the other printer rows unchanged. The same round added one-line docstrings to the 19 methods of the debugger scripts the addenda left without one (CODE_CONVENTIONS.md); the debugger scripts are now 154 code lines of 160.
- **After the audit, by the user's choice: libraries, and test part 3 completed.** The final audit round found that a library (a project without `source/main.cove`, which `docs/build.md` supports and `tests/std` is) got `cove: error: cannot find entry file 'source/main.cove'` as a warning at every save of a non-test file, and no diagnostics; the plan's check-on-save table had no row for it. The rule now: a saved file under `source/` checks the test build (`--tests`) when it is a test file or the project has no `source/main.cove`, else the program; the key and directory stay the project's, so both checks still replace each other's diagnostics. Its one reader is `runCheck`, through `args`. A library with neither `source/main.cove` nor a test file has nothing cove can check, and `--tests` fails there with an unlocated error; as the user asked, that degrades quietly and is documented rather than detected: a failure without a located diagnostic is now shown once per target, and the same first line again stays quiet until a check succeeds (status 0, or located diagnostics) or fails with other text (`check.failure`, compared before the warning and reset by every check that ends). Its readers are the warning in `runCheck` and nothing else; the diagnostics rule is unchanged (an unlocated failure still leaves them as they were). A spawn failure (`cove.path` not found) still warns at every save, as the plan has it. `docs/editors.md` gains the library row and the once-only sentence, and CLAUDE.md the rule, the known gap and the decision. Tests first, each failing before its fix: part 3 now asserts the whole `{ key, cwd, args }` of the two project rows, the single-file row in a fresh temporary directory with no `cove.project` above it (the fixture's root has one, so the plan's `loose` directory could not test that row), and the library row; and it drives `registerCheckOnSave` through a fuller `vscode` stub and the real cove in a library with no tests: two saves give one warning, a save after a test file is added gives none, and a save after it is removed warns again. JavaScript is now **152 code lines of 150, 2 over the budget**: the once-only rule replaces the old warning's 4 code lines with 8 (the `failure` value, its test and warning, the store, the early return), and the library rule adds none.
- **Line numbers.** The plan's line numbers are of `main` at `8cd0038`; on this branch's start point the Makefile's docs targets, the Dockerfile's test stage, `tests/run.sh`'s fence languages (lines 63 and 188) and the documents' anchors had moved by a few lines, with the same text, so each edit went in at the text the plan names.
- **What was verified, and where.** `make` and `make test` (357 passed), `make docs` with `--strict`, `make vscode` (also after `touch src/lex/lexer.cpp`, with no change under `editors/`), and step 1's two generator failures (`defer` added, `compose` removed). node v25.9.0 and gdb 15.1 were found; `lldb` is not on `PATH`, so `test_vscode.sh` was also run with CodeLLDB 1.11.4's LLDB on `PATH`, and passed. Step 6's two mutations (`_tag` read as `_len` in `StringPrinter`, `int256_t` in the grammar) and a wrong expected column each failed the test at the line the plan names. Budget, in code lines: JavaScript 148 of 150 (152 after the library fix above), debugger scripts 154 of 160 (150 before the audit's fix), build scripts 234 of 235, hand-written JSON 104 of 110, `src/` 0.
- **VS Code, in a private Linux VS Code 1.144** (its own `--user-data-dir` and `--extensions-dir` in the session scratchpad, under a private X server, offline): `build/cove.vsix` installed with `code --install-extension` beside copies of the C/C++ extension 1.35.6 and CodeLLDB 1.11.4, and a test script in the extension host, run with the installed extension's directory as the development path, with `cove.path` naming this branch's cove, found: `main.cove` has language `cove` and the extension is active; a gutter breakpoint is set on line 12; a save with `p.nosuch` gives the Error `'struct Point' has no member named 'nosuch'` on `nosuch` (26:21–27), and the save after removing it clears it; the same in `point_test.cove` ran `cove check --tests` and gave and cleared its error; cove ran as `check` and `check --tests` in the project directory; a `cppdbg` launch stopped at the breakpoint with frames `main::Point::sum(…)` and `main()` and absolute `.cove` paths, and showed every printer-table value; a CodeLLDB launch showed the same values with the frames `main__Point__sum` and `main`. Not checked: the colours (by eye), the warning messages for a missing cove and for an unlocated error, an untrusted workspace, a task with `$cove`, and F5 without `launch.json`. **The Remote-WSL steps of *Verification* (a Windows window connected to WSL) were not run**: they need the user's own VS Code, which this work did not touch, so that case is still untested.
