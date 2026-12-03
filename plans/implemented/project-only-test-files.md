---
depends-on: [editor-import-completion, editor-import-list-reasons]
---

# Project-Only Test Files — Implementation Plan

## Overview

Test files exist only in projects. A `*_test` module is a test file only when it is found in a project's source root, `source/`. In a single file's build it is an ordinary module, whatever its name. Today the compiler disagrees with itself here. `is_test_module` ([src/sema/tests.cpp:327](../src/sema/tests.cpp#L327)) accepts any `*_test` module of the source root, and a single file's source root is its own directory. So `cove check x_test.cove` accepts `[[test]]` marks, and its index marks `x_test` as a test file, while `cove test x_test.cove` and `cove check --tests x_test.cove` say a single file has no test files ([src/main.cpp:372](../src/main.cpp#L372), [src/main.cpp:444](../src/main.cpp#L444)).

After this change one rule decides test-file-ness everywhere. The driver records whether the build is a project's (`Program::project_build`). `add_module` ([src/modules/module_graph.cpp:334](../src/modules/module_graph.cpp#L334)) sets a new field, `Module::is_test_module`, from that flag, the module's place and its name. Every compiler user of the rule reads that field: `[[test]]` marks, the test-build rejections, `main` renaming and the helper warning. The `importable` index lines are marked by the same function. In the VS Code extension, `importItems` ([editors/vscode/completion.js:160](../editors/vscode/completion.js#L160)) judges a file that no index lists by its name only when the file is under a project's `source/`. The spec, `docs/build.md`, `docs/editors.md`, `docs/rationale.md`, ARCHITECTURE.md and two ssot files say so.

The plan is implemented on top of `feature/editor-import-list-reasons`, which is being reworked. Paths and line numbers below are as on `feature/editor-import-completion` at 2e624437. `editors/vscode/completion.js`, `tests/project/test_vscode.sh` and `.agents/ssot/tests.md` change on that branch, so re-check their line numbers when you implement the plan. Find the places by the quoted text.

**Size budget (hard).** Counted by `## Verification`'s size formula. Tests and documents are not counted.[^budget]

- `src/`: at most **6 code lines** of net growth, about **12** with doc comments and blank lines.
- `editors/vscode/`: at most **2 code lines** of net growth, about **4** in all.

---

## Decisions Made by the User

- 2026-12-03: test files exist only in projects. A `*_test` module is a test file only in a project's source root (`source/`). In a single-file build it is an ordinary module, so `[[test]]` there is an error (spec 7.8's existing "in a file that is no test file"). The `--tests` and `cove test` messages stay as they are and become true. A single-file check's `importable` lines mark nothing. Spec 7.8 changes "a module of the source root" to say a project's source root. The user chose this over making `cove test <file>` work for a single file.
- Standing (CLAUDE.md, 2026-11-30): diagnostics and editor features are exact, or say plainly that they cannot tell.

The rest of this plan is plan choices.

---

## Architecture Decisions

### The driver says whether the build is a project's

`Program` gets `bool project_build`. `run_loaded` ([src/main.cpp:1100](../src/main.cpp#L1100)) sets it to `project != nullptr` before `load`, beside `strict_c_visibility` and the warning flags (lines 1108-1112). `check_unloaded_files` copies it into its `scan` program, as it copies the target and the visibility (lines 968-971).

Only the driver knows whether it is building a project. The loader sees a root directory, and the root's name is no proof.[^not-root] The precedent is `Program::strict_c_visibility`: a fact about the build, set by the driver in `run_loaded`, read by later stages, and copied into the scan.

### One rule, decided when a module is added

A new function in `src/modules/module_graph.cpp`, `test_module(program, name, in_source_root)`, is the rule:

```cpp
return program.project_build && in_source_root && name.ends_with(TEST_MODULE_SUFFIX);
```

`add_module` stores the result in `Module::is_test_module`, next to `in_source_root`. `importable_modules` ([src/modules/module_graph.cpp:767](../src/modules/module_graph.cpp#L767)) calls the same function for each line's mark, for loaded modules and for paths found by the walk alike. That function replaces the copy of the rule written out in the lambda there.

The precedent is `Module::in_source_root` ([src/program.h:176](../src/program.h#L176)), set in `add_module` ([src/modules/module_graph.cpp:339](../src/modules/module_graph.cpp#L339)) and read by later stages.

| Build | File | Test file |
|---|---|---|
| `cove test` or `cove check --tests` in a project | `source/geo_test.cove` | yes |
| `cove check` in a project whose `main.cove` imports `geo_test` | `source/geo_test.cove` | yes, as before |
| a project, `extra` on `COVE_PATH` | `extra/tool_test.cove` | no, as before: not in the source root |
| `cove check x_test.cove` | `x_test.cove` | no: a single file |
| `cove emit main.cove`, `main.cove` importing `scores_test` | `scores_test.cove` beside it | no: a single file's build |
| `cove check --root source source/geo_test.cove` in a project directory | `source/geo_test.cove` | no: a file named on the command line is a single file |

### The checks of test files read the field

In `src/sema/tests.cpp`, the five calls `is_test_module(…)` (lines 48, 80, 91, 434, 449) read `Module::is_test_module` instead. The function `is_test_module` and its constant `TEST_MODULE_SUFFIX` (lines 24-25, 327-329) are deleted, together with the declaration in [src/sema/tests.h:16-17](../src/sema/tests.h#L16). `module_graph.cpp`'s `TEST_MODULE_SUFFIX` stays, the only copy.[^field-not-param]

`Module::is_test_file` does not change. It marks the entries of a test build, and a test build exists only in a project already.[^is-test-file]

### The mark's error names a project's source root

`report_marks`' message ([src/sema/tests.cpp:164](../src/sema/tests.cpp#L164)) ends `at the file scope of a *_test.cove file in a project's source root (spec 7.8)` in place of `… in the source root (spec 7.8)`. With the old wording, a lone `x_test.cove`, which is a `*_test.cove` file in its own source root, would be told that it is no test file.

### The extension judges a file by its name only inside a project

`importItems`' `testFile` takes a file's own `importable` line's mark, as now. Without a line, a file is a test file when it is under a project's `source/` and its name ends in `_test`. `checkTarget(file).key !== file` is the test for "under a project's `source/`": `checkTarget` ([editors/vscode/check.js:154](../editors/vscode/check.js#L154)) is what chooses a project build or a single-file check for the file, so the extension and cove agree by construction.[^fallback-reach]

---

## Internal Structure

`src/program.h`, in `Module` after `in_source_root` (line 176):

```cpp
    /**
     * A test file (spec 7.8): a module of a project's source root whose name ends in `_test`, in every build of the
     * project, never in a single file's build; set by add_module (test_module). is_test_file marks a test build's entries.
     */
    bool is_test_module = false;
```

`src/program.h`, in `Program` after `is_test_build()` (line 245):

```cpp
    /** Built from a project's `source/`, not from a file named on the command line: only a project has test files (spec 7.8); set by the driver. */
    bool project_build = false;
```

(Wrap the doc comment at 120 columns as the file does.)

`src/modules/module_graph.cpp`, after `TEST_MODULE_SUFFIX` (line 40), inside the anonymous namespace:

```cpp
/** Whether a module named `name`, found in the source root or not, is a test file: only in a project's build (spec 7.8). */
bool test_module(const Program &program, const std::string &name, bool in_source_root) {
    return program.project_build && in_source_root && name.ends_with(TEST_MODULE_SUFFIX);
}
```

`importable_modules`' lambda:

```cpp
        found.emplace(name, Importable{.file = file, .test_file = test_module(program, name, in_root)});
```

`editors/vscode/completion.js`, `importItems`:

```js
    // A test file of a project's source root (spec 7.8), which alone is offered the others: by the mark of its own
    // line, else, for a file under a project's source/ that the index does not list yet, by its module name. A file
    // outside a project is none.
    const testFile = index?.importable.find(m => m.file === file)?.test
        ?? (checkTarget(file).key !== file && /(?:^|\/)[^./]*_test\.[^/]*$/.test(file));
```

---

## Ordered Implementation Steps

1. **Compiler tests first.** Write them and see each fail with the unchanged compiler (`build/debug_checked/cove`):
    - Create `tests/errors/lone_test_file/main.cove`, `import scores_test;`, a blank line, then `int main() {`, `    return 0;`, `}`.
    - Create `tests/errors/lone_test_file/scores_test.cove`, `import std::test;`, a blank line, then `[[test]] void adds() {`, `}`.
    - Create `tests/errors/lone_test_file/expect` with the one line `scores_test.cove' is not a test file`.
    - In [tests/project/test_cove_test.sh](../tests/project/test_cove_test.sh), after `fails "'test' takes no file" "$COVE" test source/limits_test.cove` (line 370), add:

        ```sh
        # A project's test file checked alone is an ordinary module: only a project has test files (spec 7.8).
        fails "source/limits_test.cove:20:3: error: [[test]] marks an exported function 'void name()' with a body, at \
        the file scope of a *_test.cove file in a project's source root (spec 7.8): 'source/limits_test.cove' is not a \
        test file" "$COVE" check source/limits_test.cove
        ```

        Line 20 of `limits_test.cove`, as the script writes it at line 27, holds its first mark, `[[test]] void clamps() {`.
    - In the same file, line 434, change `marks="a *_test.cove file in the source root (spec 7.8)"` to `marks="a *_test.cove file in a project's source root (spec 7.8)"`.
    - In [tests/project/test_index.sh](../tests/project/test_index.sh), lines 268-271: change the comment to `# A single file's source root is its directory, so its other files are modules an import could name; only a project has test files, so none is marked (spec 7.8).` (wrapped at 120 columns), and the check to `grep -qx 'importable|three_test.cove|three_test|0' one.idx`.

    Check: `cove emit tests/errors/lone_test_file/main.cove -d /tmp/x` exits 0 today. Run `bash` on the two scripts through the guarded wrapper; each fails at its new line.
2. **`src/program.h`**: add `Module::is_test_module` and `Program::project_build` as `## Internal Structure` shows. Also change `Importable::test_file`'s doc comment ([src/modules/module_graph.h:66](../src/modules/module_graph.h#L66)) to `Whether it is a test file of a project's source root (spec 7.8), which an editor offers only in a test file.`
3. **`src/modules/module_graph.cpp`**: add `test_module` after line 40. In `add_module` (line 334), after `module->in_source_root = in_source_root;`, add `module->is_test_module = test_module(_program, module->name, in_source_root);`. In `importable_modules` (line 767), replace `in_root && name.ends_with(TEST_MODULE_SUFFIX)` with `test_module(program, name, in_root)`. Check: `grep -n 'TEST_MODULE_SUFFIX' src/modules/module_graph.cpp` shows the constant and one use, in `test_module`.
4. **`src/main.cpp`**: in `run_loaded`, after the `warn_unused_imports` line (1112), add a blank line, `// Only a project has test files (spec 7.8).` and `program.project_build = project != nullptr;`. In `check_unloaded_files`, after `scan.strict_c_visibility = program.strict_c_visibility;` (line 971), add `scan.project_build = program.project_build;`.
5. **`src/sema/tests.cpp`** and **`src/sema/tests.h`**: delete `TEST_MODULE_SUFFIX` with its doc comment (tests.cpp lines 24-25 and the blank line after), `is_test_module`'s definition (lines 327-329 and the blank line after) and its declaration with its doc comment (tests.h lines 16-17 and the blank line after). Replace the five calls: `!is_test_module(*sym.module)` becomes `!sym.module->is_test_module` (lines 48, 91); `!is_test_module(*hidden->module)` becomes `!hidden->module->is_test_module` (line 80); `is_test_module(*module)` becomes `module->is_test_module` (lines 434, 449). Change the message at line 164 to `"body, at the file scope of a *_test.cove file in a project's source root (spec 7.8)"`. Check: `grep -rn 'is_test_module(' src/` finds nothing. Rebuild with `make`; step 1's tests pass.
6. **`editors/vscode/completion.js`**: replace the comment and `testFile` line in `importItems` (lines 158-160) with the five lines of `## Internal Structure`. In `importItems`' doc comment (lines 141-143), change `a test file of the source root, unless the document is one (spec 7.8)` to `a test file of a project's source root, unless the document is one (spec 7.8)`.
7. **`tests/project/test_vscode.sh`**: replace the lone-file block (lines 1151-1157, from `// A file checked alone has its directory as its source root` to the `['y_test Module']` assertion) with the block below. Write it before step 6 and see its second assertion fail with the unchanged extension.

    ```js
    // Only a project has test files (spec 7.8): a file checked alone marks no module, so `y_test` is offered to
    // `x_test.cove` as any module is, and a file outside a project that its index does not list is no test file by its
    // name either. No check prints the second index, since a file's own check lists it; it pins the extension's rule.
    const looseTests = `${process.cwd()}/loose-tests`;
    fs.mkdirSync(looseTests, { recursive: true });
    const looseStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    looseStore.update(checkTarget(`${looseTests}/x_test.cove`),
        'importable\tx_test.cove\tx_test\t0\nimportable\ty_test.cove\ty_test\t0');
    assert.deepStrictEqual(kinds(impItems('import ', `${looseTests}/x_test.cove`)), ['y_test Module']);
    looseStore.update(checkTarget(`${looseTests}/w_test.cove`), 'importable\ty_test.cove\ty_test\t1');
    assert.deepStrictEqual(kinds(impItems('import ', `${looseTests}/w_test.cove`)), []);
    ```

    The project case beside it (lines 1144-1148, `fresh_test.cove`, which the test build's index does not list) keeps passing: it is under `imp/source/` with a `cove.project`.
8. **Spec** ([docs/spec.md:910](../docs/spec.md#L910)), 7.8's first paragraph: replace `a module of the source root whose name ends in `_test`, such as `scores_test` from `scores_test.cove`.` with `a module of a project's source root, `source/` (2.6), whose name ends in `_test`, such as `scores_test` from `source/scores_test.cove`. Only a project has test files: in the build of a single file, every module is an ordinary one whatever its name, so a mark there is an error.`
9. **`docs/build.md`**:
    - Testing rules, after the dot-name bullet (lines 711-712), add a bullet: `- Only a project has test files. A single file named on the command line, and every module its build loads, is no test file whatever its name, so `cove check x_test.cove` reports a `[[test]]` in it with `'x_test.cove' is not a test file`, and `cove test` and `cove check --tests` take no file.` Wrap it at 120 columns with a two-space continuation indent, as the list around it is.
    - The editor index's `importable` paragraph (line 470): replace `and `1` for a test file of the source root ([spec 7.8](spec.md#78-tests)), which an editor offers only in a test file, else `0`.` with `and `1` for a test file of a project's source root ([spec 7.8](spec.md#78-tests)), which an editor offers only in a test file, else `0`, so a single file's check marks none.`
10. **`docs/editors.md`** (line 280): change `nor the test files of the source root, except in a test file` to `nor the test files of a project's source root, except in a test file`.
11. **`docs/rationale.md`**, Tests' **Not chosen** list (after line 1146), add: `- Test files in a single file's build, run by `cove test x_test.cove`: a test build gathers every test file under a project's `source/`, and a single file has no such set, so a `*_test` module there is an ordinary one.`
12. **ARCHITECTURE.md**:
    - Item 1 (line 5): replace `a source-root test file marked (`Importable::test_file`)` with `a test file of a project's source root marked (`Importable::test_file`, by `test_module`, the rule by which `add_module` sets `Module::is_test_module`)`.
    - Item 8 (line 13): replace `and `is_test_module` a module of the source root whose name ends in `_test`.` with `and `Module::is_test_module`, which `add_module` sets by `test_module`, marks a module of a project's source root whose name ends in `_test`: `run_loaded` sets `Program::project_build` for a project, and `check_unloaded_files` copies it into its scan, so a single file has no test files.`
    - Item 9 (line 14): replace `by its own `importable` line's mark, else by its name, as every file is in its own check's source root,` with `by its own `importable` line's mark, else, for a file under a project's `source/` (`checkTarget`), by its name, a file outside a project being none,`.
13. **`.agents/ssot/tests.md`**: at the end of `## Decisions`, add `Test files only in projects (user decision, 2026-12-03, `plans/project-only-test-files.md`): a `*_test` module is a test file only in a project's source root, `source/`; in a single file's build it is an ordinary module, so `[[test]]` there is an error, `cove test` and `cove check --tests` take no file, and a single file's check marks no `importable` line; chosen over making `cove test <file>` work for a single file.` At the end of `## Plan choices`' first paragraph, add `; the driver records a project's build in `Program::project_build`, and `add_module` sets `Module::is_test_module` by `test_module`, which `importable_modules` shares, the one rule every check of a test file reads`. In the summary line (line 3), change `of `*_test.cove` files` to `of a project's `*_test.cove` files`, and do the same in the Tests line of [.agents/ssot/README.md:55](../.agents/ssot/README.md#L55).
14. **`.agents/ssot/editor-completion.md`**: in Decisions, after `since spec 7.8 lets a test file import a helper test module.` add ` Of 2026-12-03 too (`plans/project-only-test-files.md`): only a project has test files, so a single file's check marks no module and a file outside a project is never offered test files as one.` In Plan choices, replace `(by the document's own line's mark, else its name)` with `(by the document's own line's mark, else, for a file under a project's `source/` (`checkTarget`), its name)`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/sema/tests.h` |
| Modify | `editors/vscode/completion.js` |
| Create | `tests/errors/lone_test_file/main.cove` |
| Create | `tests/errors/lone_test_file/scores_test.cove` |
| Create | `tests/errors/lone_test_file/expect` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `docs/rationale.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/editor-completion.md` |

---

## Expected Behaviour

**Compiler** (unit, `tests/run.sh` and `tests/project/*.sh`):

- A lone `main.cove` that imports `scores_test`, whose `scores_test.cove` beside it holds `[[test]] void adds() {}`: `cove emit main.cove` fails, not by a signal, with `scores_test.cove:3:3: error: [[test]] marks an exported function 'void name()' with a body, at the file scope of a *_test.cove file in a project's source root (spec 7.8): '<dir>/scores_test.cove' is not a test file` (`tests/errors/lone_test_file`). Before the change it succeeds.
- In the fixture project, `cove check source/limits_test.cove` checks the file alone and fails with `source/limits_test.cove:20:3: error: [[test]] marks …: 'source/limits_test.cove' is not a test file` (`test_cove_test.sh`). Before the change it succeeds with no output.
- A single file's `cove check --index one.cove`, with `three_test.cove` beside it: `importable|three_test.cove|three_test|0` (`test_index.sh`).
- Unchanged: in a project, `cove check --tests --index` marks `source/main_test.cove|main_test|1` and `source/net/greet_test.cove|net::greet_test|1`, and a `COVE_PATH` module `tool_test` gets `0` (`test_index.sh`, lines 1297-1317); every `cove test` case of `test_cove_test.sh` gives what it gave, with the new wording of the mark's error; `cove check --tests loose/one.cove` still fails with `'--tests' needs a project; a single file has no test files` (`test_check.sh`, line 198).

**Extension** (unit, `tests/project/test_vscode.sh`, step 7):

- A lone `x_test.cove` whose own check prints `x_test … 0` and `y_test … 0`: after `import ` the list is `y_test Module`, offered as an ordinary module.
- A lone `w_test.cove` whose index has no line of its own and marks `y_test` with `1`: the list is empty, since `w_test.cove` is outside a project and so no test file. Before the change it holds `y_test Module`.
- Unchanged: `imp/source/fresh_test.cove`, under a project's `source/` and not listed by the test build's index, is offered `geo_test`; `imp/source/helper.cove` is not.

**Manual** (VS Code): open a lone `x_test.cove` with `import std::test;` and `[[test]] void adds() {}` in a folder with no `cove.project`. The mark gets the error `… in a project's source root (spec 7.8): 'x_test.cove' is not a test file` on save.

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` passes once, run through the guarded wrapper (`guarded-test.sh`, the project's memory note), with one heavy run at a time.
- Step 1's tests fail before steps 2-5 and pass after them. Step 7's second assertion fails before step 6 and passes after it.
- `grep -rn 'is_test_module(' src/` finds nothing; `grep -rn '"_test"' src/` finds only `module_graph.cpp`'s `TEST_MODULE_SUFFIX`.
- `grep -rn 'test.cove file in the source root' src/ tests/ docs/` finds nothing.
- Size: with `BASE` the commit the implementing branch started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: `+` lines minus `-` lines at most 6, and near 12 with the comment and blank lines kept. The same over `editors/vscode/*.js`: at most 2, near 4.
- Manual: the `## Expected Behaviour` manual case.

---

## Documentation Impact

- `docs/spec.md` 7.8: the definition of a test file names a project's source root and says a single file has none (step 8). No other spec section defines test files; 7.9 refers to 7.8.
- `docs/build.md`: a Testing bullet, and the `importable` line's mark (step 9). The `--tests` row and the Checking paragraph (line 248) already say `--tests` needs a project.
- `docs/editors.md` line 280 (step 10); `docs/rationale.md` Tests, Not chosen (step 11).
- No tour, `docs/from-c.md`, README or `docs/std/test.md` change. They place test files under `source/` already and say nothing of single files.
- ARCHITECTURE.md items 1, 8 and 9 (step 12); `.agents/ssot/tests.md`, `.agents/ssot/README.md` and `.agents/ssot/editor-completion.md` (steps 13-14).

---

## Potential Challenges

- **Line numbers after `editor-import-list-reasons`.** That branch edits `completion.js`, `test_vscode.sh` and `tests.md`, so find each place by its quoted text, not its line.
- **Mark line in `limits_test.cove`.** If another plan has changed the heredoc at `test_cove_test.sh` line 27, run the unchanged check once and put its first mark's line in step 1's expectation.
- **A project build that imports a `*_test` module from `main.cove`** keeps accepting its marks, as before. That case is not part of this change.

---

## Critical Files

- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `TEST_MODULE_SUFFIX` (line 40), `add_module` (line 334, the precedent `in_source_root` at line 339), `importable_modules` (line 760).
- [src/program.h](../src/program.h): `Module::in_source_root` and `Module::is_test_file` (lines 175-179), `Program::is_test_build` (line 245).
- [src/main.cpp](../src/main.cpp): `run_loaded` (line 1100, the precedent `strict_c_visibility` at line 1108), `check_unloaded_files` (lines 957-971), `load` (line 1072).
- [src/sema/tests.cpp](../src/sema/tests.cpp): `mark_problem` (line 45), `replaced_function` (line 71), `check_test_build` (line 84), `report_marks` (line 156), `collect_tests` (line 426).
- [editors/vscode/completion.js](../editors/vscode/completion.js): `importItems` (line 136); [editors/vscode/check.js](../editors/vscode/check.js): `checkTarget` (line 154).
- [docs/spec.md](../docs/spec.md) 7.8 (line 908).

---

## Non-Goals

- **`cove test <file>` or `cove check --tests <file>`.** The user chose project-only test files instead. Both keep their messages.
- **Renaming `Module::is_test_file`.** It keeps its meaning, a test build's entry, and its readers (statics, `warn_c_names`, the parser, the index's `test` lines) are reached only in a project's test build.

---

## Notes

[^budget]: Estimated net code lines in `src/`: the two fields 2, `run_loaded` 1 and the scan 1, `test_module` 3 and its call in `add_module` 1; minus `tests.cpp`'s constant 1 and `is_test_module` 3, and the declaration in `tests.h` 1. That is +3. With the doc comments (5 lines for the fields, 1 for `test_module`, 1 in `run_loaded`) minus the deleted ones (2) and blank lines, about +11. In `editors/vscode/`: the `testFile` line becomes two, +1, and its comment gains a line.

[^not-root]: A single file may name `source` as its root: `cove check --root source source/geo_test.cove` in a project directory is a single file's build with the same root string as the project's. Only `run_loaded` knows that `project` is null there. Passing the flag as an argument to `load_program`, `load_tests` and `load_files` was considered; it would change three signatures and `ModuleLoader`'s constructor to carry what `Program` already carries for the other facts of the build.

[^field-not-param]: The other way to give the checks the rule is to pass `Program` to `is_test_module`. `mark_problem` and `replaced_function` have no `Program` and would need one, and `importable_modules`, in stage 1, would call a function of the tests stage. A field set when the module is added keeps the rule in one function of the stage that makes modules. Each check reads the answer, as each reads `in_source_root`.

[^is-test-file]: `Module::is_test_file` is set only by `load_entries` with `tests` true, which `load_tests` calls for `cove test` and `cove check --tests`. Both are rejected for a single file by `OPTION_USES` and `check_mode_options` before anything loads. So that field already holds only in a project, and it needs no change.

[^fallback-reach]: For a single file, the answering index is its own check's (`checkTarget(file).key` is the file), and that check lists its entry with an `importable` line. So a file with no line of its own is in practice under a project's `source/`, as a new file the project's last index has not seen. The `checkTarget` test makes the rule hold without relying on that. It also stays right if a lone file ever gets an index that does not list it.

---

## Implementation Notes

- **Documents' whole test files (audit round 1, BLOCKING; plan flaw).** `## Documentation Impact` said the tour and `docs/std/test.md` need no change, but `tests/run.sh` compiled every whole-file `cove` block of the documents as a single file (`cove emit <file> --root <tree>`), so the four labelled test files (`docs/rationale.md` `clamp_test.cove`, `docs/tour.md` `geo_test.cove`, `docs/std/test.md` `score_test.cove`, `docs/std/bench.md` `find_test.cove`) became errors under the new rule. The plan did not cover this; `tests/run.sh` now checks a block whose path ends in `_test.cove` in a project made of the document's tree so far (`source/` holding a copy, a `cove.project` beside it) with `cove check --tests -Werror`, its test build; the labels stay. Invariant restored: each labelled whole file compiles without warnings, by the rule that decides test-file-ness everywhere; the readers are only that loop of `tests/run.sh`, and the other blocks keep `cove build` or `cove emit`. Folded into the code commit, as the functionality needs it. The CLAUDE.md sentence on `make test` (`cove build` … else `cove emit`) was a question for the user, who approved changing it (the last note).
- **Doc comments wrapped.** `test_module`'s one-line doc comment and `Program::project_build`'s would pass 120 columns as written in `## Internal Structure`, so both are block comments, and `Module::is_test_module`'s takes a third line. `src/` grows +15 lines in all (+3 code), against "about 12" (6 code).
- **The mark's error says why outside a project (user decision, 2026-12-03, "Continue as recommended"; final audit round, BLOCKING).** With only `report_marks`' wording changed, `cove check source/a_test.cove` in a project said `… a *_test.cove file in a project's source root (spec 7.8): 'source/a_test.cove' is not a test file`, a wrong cause, as the file is one; the real one is that the build is a single file's. `mark_problem` now takes the `Program` and, when `!program.project_build`, ends the problem with `, as the build is of a single file named on the command line, and only a project's build has test files`, true for a lone file, a module it imports and a project's file named on the command line. Invariant: a mark's error names the condition its symbol actually fails; its readers are `accept_marks` and `report_marks`, and a project's build keeps the bare text (pinned in `test_cove_test.sh`). The user approved a small rise of the `src/` budget for it: `src/` is now +6 net code lines (the hard budget, unchanged) and +19 in all, against "about 12". The same decision has CLAUDE.md's `make test` sentence name the documents' `_test.cove` path.
