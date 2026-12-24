# An `Example:` Section in Every Public Doc Comment — Implementation Plan

## Overview

Every public function of `lib/std` gets an `Example:` section in its doc comment, directly beneath `Cost:`. Every public struct, enum and variable gets one too, and so does every C function that `std::libc` and `std::posix` document. Hover, completion and the API reference then show how to use a name where the reader looks it up.

This plan is the first of a chain. It adds the rule, the checker, and the examples of six pilot modules, so that the user can judge the shape on real text before the rest is written. The pilot is `std::pool`, `std::mem`, `std::fs`, `std::os`, `std::libc::ctype` and `std::posix::wait`: 92 examples.

The examples run. `tools/docs/gen_api.py --examples` already writes each example as a module of one project ([tools/docs/gen_api.py:1456](../../tools/docs/gen_api.py#L1456)), and `check_api_examples` already builds that project ([tests/run.sh:864](../../tests/run.sh#L864)). This plan makes the project a test build, so an example whose `assert` is wrong fails with its file and line.

**Budget,** each a hard limit:

| Part | Lines |
| --- | --- |
| `tools/docs/gen_api.py`, doctests included | 140 added, 25 removed |
| `tests/run.sh` | 25 added |
| `tests/project/test_api_docs.sh` | 80 added |
| Doc comments in `lib/std` (92 examples) | 1,600 added |
| Documents written by hand, decision files included | 130 added |
| `docs/api/` | generated, not counted |

Nothing under `src/` or `editors/` changes.

---

## Architecture Decisions

### Decided by the user (2026-12-24)

- A function's doc comment has a section beneath `Cost:` with a usage example.
- Types, variables and similar declarations have something similar.
- Only public functions need one. A `static` or `_` function needs none.
- The C names of `std::libc` and `std::posix` get examples too: "I would like a developer to have everything in front of him, instead of having to constantly go to a separate documentation source."
- Longer hovers are acceptable, so nothing is trimmed or hidden.
- Examples run, not only compile, so that a wrong claimed result fails.

Everything below is a plan choice, open to change.

### The precedent is the `Cost:` section

[plans/implemented/doc-cost-section.md](doc-cost-section.md) added a required section to the same layout. This plan follows it: the rule in `docs/conventions.md`, the check in `layout_faults`, then std in groups of modules. It differs in one point: a list of finished modules in the checker, `EXAMPLE_MODULES`, makes the section required module by module.[^modules-list]

### Which declarations need an example

"Public" means listed on a module's API page, which `Reference.entries` holds. The kind of the declaration decides:

| Declaration | Example | What it shows |
| --- | --- | --- |
| Function, method, static function of an impl | required | a call and its result |
| Function of a trait | required | a call on a type of the library that implements the trait |
| Function of a trait impl | optional | hover shows the trait function's; one of its own only where its use differs |
| Struct, union | required | its life cycle: create, use, free |
| Enum | required | a value passed or tested |
| Variable | required | one typical use |
| Module, trait | required today, unchanged | a whole file |
| Doc statement that names a C function or function-like macro | required | a call; for a family, one member is enough |
| Any other doc statement: a C type, constant, `errno` code | optional | |
| Typedef | optional | written where the use is not obvious, which is the author's judgment |
| Field, enumerator, constant | none expected | |
| `static` or `_` declaration, or one in a target file | none expected | |

A trait function's example appears on hover of each impl's function under "From `Trait::name`:", which says why its type may be another one.

### Three forms, told apart exactly

An example's form follows from its text and from what it documents. The checker never tries one form and then another.

| Form | Used when | What the check builds |
| --- | --- | --- |
| Statements | the default | the imports, then a function that holds the statements |
| Program | the example has the line `int main() {` | the file, with that `main` as the function to run |
| Whole file | a module's or trait's example without that line | the file as it is, compiled and not run |

A statement example opens with one paragraph of `import` lines, then a blank line, then statements:

```text
/**
 * …
 * Cost:
 * A compare; reusing a slot, a read of the free link, …
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import std::pool { Pool, Handle };
 * import std::error { Error };
 *
 * Pool<int> scores = {};
 * defer scores.free();
 *
 * Handle<int> ada, Error e = scores.add(90);
 *
 * assert(!e.failed());
 * assert(*scores.at(ada) == 90);
 * ```
 */
```

A program is for an example that must declare something, such as `qsort`'s comparison function or a thread's `Task`. Its `main` takes no parameters and has no `return`, since the check runs it as a `void` function.[^main]

### An example that cannot run says so in its label

`Example (not run):` replaces `Example:` where running the example would end or replace the process, wait for something outside the program, or need a network or a privilege. Such an example is compiled only. The label is visible to the reader and exact for the check.[^label]

Every other example runs, those that touch files, the environment, signals raised by the example itself, child processes and `stdout` included. `os::exec` is the pilot's one example that is not run.

### Each example runs in its own directory, under AddressSanitizer and UBSan

- Each example that runs is one `[[test]]`, so it has a process of its own. An environment variable or a signal handler it sets reaches no other example.
- Each starts in an empty directory of its own, `scratch/example_<n>`. Two examples may both write `notes.txt`.
- An example removes the files it makes. The check fails when one is left.
- The project is built with `-fsanitize=address,undefined`, so an example that leaks a block or reads out of bounds fails.[^sanitizers]

### What the check states, and what it cannot

The layout check finds: a missing required example, a label without a fence, a wrong position, a statement example that does not open with its imports, and an example that does not hold the documented name as a word. For a doc statement, one of its names is enough.

The check cannot tell:

- whether the example shows the usual way to use the name;
- whether a typedef's use is obvious;
- whether an import is needed by the example, as an unused import only warns under an option this check does not pass;
- a leak of a block that LeakSanitizer can still reach, or of a text short enough to need no block (`String` keeps 22 bytes inline).

`docs/conventions.md` lists these four.

---

## Implementation

Every snippet here comes from a prototype that ran outside the repository. It passed the generator's doctests, and it built, ran and checked nine hand-written examples beside today's 93.

### Constants of `gen_api.py`, after `COST`

```python
EXAMPLE: str = "Example:"
NOT_RUN: str = "Example (not run):"
ORDER: tuple[str, ...] = (*SECTIONS, COST, EXAMPLE)
MAIN: str = "int main() {"
EXAMPLE_MODULES: tuple[str, ...] = (
    "std::fs",
    "std::libc::ctype",
    "std::mem",
    "std::os",
    "std::pool",
    "std::posix::wait",
)
```

`EXAMPLE_MODULES` names exact modules, not their submodules, one per line, sorted.

### The layout

- `labelled_paragraphs` joins either label to the fence after it. At its end it adds the fault `<label> is not followed by a fence`, and `part_faults` loses its own copy of that fault.
- `layout_faults` maps `NOT_RUN` to `EXAMPLE` when it looks a paragraph's label up, as it maps `Cost:` with text on its line. `ORDER` then gives "comes twice" and "comes before" with no more code. One line adds `a note comes before Example:`, when `COST` is in `items` and the paragraph before is not the `Cost:` one.
- `part_faults` takes either label where it takes `Example:` today.
- `examples()` returns a third value per block: whether the label is `EXAMPLE`, so whether it runs.

### Two new functions

```python
def example_faults(text: str, names: list[str], whole: bool, required: bool) -> list[str]:
    blocks = examples(text)
    faults = [f"no {EXAMPLE} section"] if required and not blocks else []

    for _, code, _ in blocks:
        head = code[:code.index("")] if "" in code else []
        words = set(re.findall(r"\w+", "\n".join(code)))
        faults += [f"the example names none of {', '.join(names)}"] if not words & set(names) else []
        faults += ["the example does not open with a paragraph of imports, then its statements"] \
            if not (whole or MAIN in code or head and head[0].startswith("import ")) else []

    return faults


def example_module(code: list[str], whole: bool) -> tuple[list[str], bool]:
    if MAIN in code:
        return ["void example() {" if line == MAIN else line for line in code], True

    if whole:
        return code, False

    start = code.index("")

    return [*code[:start], "void example() {", *(line and "    " + line for line in code[start + 1:]), "}"], True
```

`example_module` returns the module's lines and whether it has a function `example` to run. The function's first line takes the place of the blank line after the imports. So line `n` of `example_<k>.cove` is always line `fence + n - 1` of the source file.

| Fence | Module |
| --- | --- |
| `import m;`, blank, `m::f();` | `import m;`, `void example() {`, `    m::f();`, `}` |
| `import m;`, blank, `int main() {`, `    m::f();`, `}` | `import m;`, blank, `void example() {`, `    m::f();`, `}` |
| a trait's `import m;`, blank, `impl …` | unchanged, not run |

`doc_faults` calls `example_faults` for each function, struct, union, enum and trait it already visits, for each module-level variable, and for each doc statement. `required` is true when all of these hold:

- the module is in `EXAMPLE_MODULES`;
- the declaration's place is that of one of the module's `entries`;
- the declaration is no trait and no function of a trait impl (`FileData.implements`);
- for a doc statement, one of its entries is a function or a function-like macro, by the shapes `c_doc_faults` reads.

A variable's doc comment also goes through `part_faults` with the kind `"variable"`, which gives it a type's layout.

### The project that `write_examples` writes

```text
cove.project             cflags and ldflags with -fsanitize=address,undefined, under [build]
source/example_<n>.cove  "// <file>:<fence line>", then example_module's lines, as today's first line
source/examples_test.cove  imports std::fs, std::libc::assert and every example_<n>, and holds the tests
scratch/example_<n>/     empty, one for each example that runs
```

`source/main.cove` is no longer written. `examples_test.cove` holds one test per example that runs:

```cove
[[test]]
void run_12() {
    assert(!fs::set_current_dir("scratch/example_12").failed());
    example_12::example();
}
```

`write_examples` removes an earlier run's `source/` and `scratch/`. It finds the whole files by place: the module doc comment at line 1, column 1, and each `interface` record's doc comment.

### The check in `tests/run.sh`

`check_api_examples` runs three commands in `$work/examples` where it runs `cove build` today:

```bash
"$COVE" fmt --check &&
    "$COVE" test -Werror -j "$JOBS" "${STRICT_C[@]}" &&
    ! find scratch -mindepth 2 | grep .
```

- `cove fmt --check` holds each example to the layout of `docs/conventions.md`, and names the files that differ.
- Both output streams go to one file. On a failure, its lines that do not start with `ok ` become `$work/stderr`.
- The loop that names each example's doc comment reads `(example|run)_[0-9]+` in place of `example_[0-9]*\.cove`, so a failing test, an unformatted file and a leftover file are each traced to their doc comment.

A wrong result then reads:

```text
FAIL examples_test::run_65 (105 ms): Aborted
source/example_65.cove:12: example: assertion failed: *scores.at(ada) == 91
example_65 is the example whose fence opens at lib/std/pool.cove:207
```

---

## Ordered Implementation Steps

1. **The rule.** In [docs/conventions.md](../../docs/conventions.md):
    - [A function's doc comment](../../docs/conventions.md#L365): six parts, `Example:` fifth, after `Cost:` and before the notes; the sample comment gets one; the cases table gets rows for a trait's function, a trait impl's function and an example that is not run.
    - [Modules, types and traits](../../docs/conventions.md#L434): a public struct, union, enum or variable of a library has an `Example:`, with what each shows; a typedef may.
    - [C names](../../docs/conventions.md#L481): a function's statement has one, a family's shows one member; the `sin` sample gets one.
    - [Examples and Markdown](../../docs/conventions.md#L523): replace the bullet that says every example is a whole file by the three forms, the two labels, and these rules: results shown with `assert`; aim for at most 12 lines; no network beyond the machine itself, no privilege; remove the files it makes; hold in a container as well as on a desktop.
    - [Libraries shipped with Cove](../../docs/conventions.md#L630): who needs one, what `make test` checks, and the four things it cannot tell.
    - The page's [`tally.cove`](../../docs/conventions.md#L8): an `Example:` on `struct Tally` and on `most`.

    Check: `make test ONLY='docs/conventions.md'` passes. Compile and run the two `tally` examples by hand in a temporary project.
2. **The generator's constants and layout.** Change `labelled_paragraphs`, `layout_faults`, `examples` and `part_faults` as above, with a doctest for each new fault. Leave `EXAMPLE_MODULES` empty, `()`, in this step. Check: `python3 -B -m doctest tools/docs/gen_api.py` prints nothing.
3. **The generator's check.** Add `example_faults` and `example_module` with doctests, and the calls in `doc_faults`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove` prints no fault, with `PKG_CONFIG_PATH` naming `build/simdutf/lib/pkgconfig`.
4. **The project.** Rewrite the end of `write_examples`, and update the module docstring's paragraph on `--examples`.
5. **The check.** Change `check_api_examples` and its comment. Change the comment at [tests/run.sh:86](../../tests/run.sh#L86), which says that no generated program is built with ASan: the examples are, and `abort_on_error=1` makes a report end them by `SIGABRT`, which fails the test. Add `Pool::add`'s example first, the one shown above, since `cove test` fails when a project has no test. Check: `make test ONLY='api/examples'` passes.
6. **The generator's own test.** In [tests/project/test_api_docs.sh](../../tests/project/test_api_docs.sh), `step`'s example ([line 108](../../tests/project/test_api_docs.sh#L108)) does not open with imports and does not name `step`, so rewrite it as a valid statement example that keeps a `*`, a `<`, an indented line and a blank line. Update the greps at lines 421, 438 and 555 to 558 to match. Then add the cases of [Expected Behaviour](#expected-behaviour) marked "fixture". The required cases need a fixture module in the list: add its name to the copied `gen_api.py` with `sed`.
7. **The pilot's examples.** Write each module's examples, then add the module to `EXAMPLE_MODULES`. After each module, run `gen_api.py --doc-format build/release/cove <module>` and `make test ONLY='api/examples'`. Order and counts:

    | Module | Functions | Structs, enums, variables | Notes |
    | --- | --- | --- | --- |
    | `std::pool` | 9 | 2 | |
    | `std::mem` | 5 | 4 | `Index`'s two functions are a trait's; `heap` and `failing` are variables |
    | `std::fs` | 20 | 4 | files in the example's own directory |
    | `std::os` | 19 | 3 | `exec` is not run; `fork`'s child ends with `_exit` |
    | `std::libc::ctype` | 19 | | doc statements |
    | `std::posix::wait` | 7 | | doc statements; children end with `_exit` |

    A one-line `/** … */` comment, such as a struct's, becomes a block. The example must show the function documented: `Pool::remove`'s shows that the slot is reused, not only that `remove` can be called.
8. **The decision files and the other documents.** See [Documentation Impact](#documentation-impact).
9. **The API pages.** Run `make PROFILE=release api-docs`. Check: `make test ONLY='api*'` passes.
10. **Measure.** Record in the plan's implementation notes the time of `api/examples` and the drop of MemAvailable while it runs, for the later plans.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_api_docs.sh` |
| Modify | `lib/std/pool.cove`, `lib/std/mem.cove`, `lib/std/fs.cove`, `lib/std/os.cove` |
| Modify | `lib/std/libc/ctype.cove`, `lib/std/posix/wait.cove` |
| Modify | `docs/conventions.md`, `docs/std/README.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `.agents/ssot/README.md`, `code-conventions.md`, `std-doc-comments.md`, `c-name-docs.md`, `api-reference.md` (all in `.agents/ssot/`) |
| Modify | `docs/api/`, by `make api-docs` |

## Expected Behaviour

"Doctest" cases go in `gen_api.py`, "fixture" cases in `test_api_docs.sh`, "by hand" cases are tried once and undone.

| Case | Result | Tested by |
| --- | --- | --- |
| `Example:` after `Cost:`, before `See:` | no fault | doctest |
| `Example (not run):` in the same place | no fault | doctest |
| `Example:` before `Cost:` | `Example: comes before Cost:` | doctest |
| A note between `Cost:` and `Example:` | `a note comes before Example:` | doctest |
| `Example:` and `Example (not run):` in one comment | `Example: comes twice` | doctest |
| A label followed by text | `Example: is not followed by a fence` | doctest |
| A blank line between the label and its fence | the fault of today | doctest, exists |
| Statements with no imports, or no blank line after them | `the example does not open with a paragraph of imports, then its statements` | doctest |
| An example for `pop` that only calls `push` | `the example names none of pop` | doctest |
| A family `sinf, sinl` whose example calls `sinf` | no fault | doctest |

Whether an example is required, in a module of `EXAMPLE_MODULES`:

| Declaration without an example | Fault `no Example: section` | Tested by |
| --- | --- | --- |
| Public function, method, trait function | yes | fixture |
| Trait impl's function, with or without a comment | no | fixture |
| `static` or `_` function | no | fixture |
| Public struct, enum, variable | yes | fixture |
| `_` struct, typedef, field, enumerator | no | fixture |
| Doc statement of a function or a function-like macro | yes | fixture |
| Doc statement of a constant or a type | no | fixture |
| Any of these in a module not listed | no | fixture |

What `--examples` writes and the check reports:

| Example | Result | Tested by |
| --- | --- | --- |
| Statements | wrapped, one test, one scratch directory | fixture |
| Program | `main` renamed, one test | fixture |
| `Example (not run):` | wrapped and imported, no test | fixture |
| A module's or a trait's | unchanged and imported, no test | fixture |
| A wrong `assert` | `api/examples` fails, naming the assertion and the doc comment | by hand |
| A `List` pushed to and never freed | `api/examples` fails with LeakSanitizer's report | by hand |
| A file left behind | `api/examples` fails, naming the file and the doc comment | by hand |
| An unused must-use result, or a statement `cove fmt` would change | `api/examples` fails | by hand |

## Verification

- `python3 -B -m doctest tools/docs/gen_api.py`, then `make test ONLY='api* tools project/test_api_docs project/test_vscode docs/conventions.md docs/std/README.md'`.
- `grep -c 'Example (not run):' lib/std/os.cove` gives 1, and 0 for the five other pilot modules.
- Hover in VS Code on `Pool::add`, `mem::failing`, `isdigit`, `waitpid` and a `uint32_t`'s `as_size()`: the example is shown as highlighted code beneath the cost, and `as_size`'s stands under "From `Index::as_size`:".
- The API pages of `std::pool` and `std::os` show the examples, with `Example (not run):` on a line of its own.
- One full `make test` at the end. The change touches nothing under `src/`, so `make test-checked` is not needed.
- **Budget:** compare `git diff --numstat main` with the table in the Overview, `docs/api/` left out.

## Documentation Impact

- `docs/conventions.md`: step 1.
- [docs/std/README.md:150](../../docs/std/README.md#L150), the "Doc comments" rule: one sentence saying that a public function, type and variable has an example that `make test` runs, linking the conventions. While the chain is unfinished, say which modules have them.
- `tests/CLAUDE.md`: the paragraph on `api/examples` says that the examples are built; it now says that they are formatted, compiled and run, and how one opts out.
- `.agents/ssot/code-conventions.md`: the user's decisions of 2026-12-24, with the quotation; the decision that every `Example:` block compiles (line 22) now adds that a function's, type's and variable's runs; the plan choice of a whole file with no wrapping rule (line 50) is replaced by the three forms; the `api/examples` paragraph (line 64) is brought up to date.
- `.agents/ssot/std-doc-comments.md`, `c-name-docs.md` and `api-reference.md`: one line each, linking `code-conventions.md`. `c-name-docs.md` also records which statements need one.
- `.agents/ssot/README.md`: "Example" in the index line of code conventions.
- The spec, the tour, the rationale and the README do not change: the language does not.

## Potential Challenges

- **An example that is right in the developer's shell and wrong in CI.** CI runs the check inside `docker build`, without a terminal and with other limits. Keep to what POSIX or the module's own text promises, and do not assert a machine's value, such as `cpu_count()`'s; assert `> 0`.
- **LeakSanitizer in a container.** It ran correctly in a `docker build` step and in `docker run` with `ubuntu:24.04` when this plan was written, so the CI stage needs no option.
- **A locale or time zone.** `ctype`'s examples hold in the C locale, which a program starts in.
- **Merge conflicts in the chain.** `EXAMPLE_MODULES` has one module per line, and each module has its own API page, so two plans conflict in one place at most: keep both lines.

## Critical Files

- [plans/implemented/doc-cost-section.md](doc-cost-section.md): the precedent.
- [tools/docs/gen_api.py](../../tools/docs/gen_api.py): `labelled_paragraphs`, `layout_faults`, `examples`, `part_faults`, `doc_faults`, `c_doc_faults`, `write_examples`.
- [tests/run.sh](../../tests/run.sh): `check_api_examples`, `report_gen_api_failure`, `STRICT_C`, `API_INPUTS`.
- [tests/project/test_api_docs.sh](../../tests/project/test_api_docs.sh).
- [docs/conventions.md](../../docs/conventions.md), [WRITING.md](../../WRITING.md).
- [docs/build/testing.md](../../docs/build/testing.md#testing): how `cove test` judges a test.

## Non-Goals

- **The other modules.** Later plans write them, each against the tip of this one once the user has judged the pilot. The last one deletes `EXAMPLE_MODULES`, which makes the rule hold for every module.
- **Examples that need another build's names.** 157 doc statements, 92 of them for functions or function-like macros, name only what Cove's default flags hide, most of them names that `_GNU_SOURCE` declares. The check would report such an example as a compile error, so none slips through. The first later `std::posix` plan adds a build with those flags.
- **Target files.** Their public names are documented by the base file on the API page. Hover on such a name on a target with its own file shows that file's comment, without an example; record this in `.agents/ssot/code-conventions.md` as a known gap.
- **Keywords, attributes and builtins** in `src/lex/words.h`, which the user did not name.
- **A limit on an example's length** outside module doc comments, since longer hovers are acceptable.
- **`docs/std/` guide pages,** which keep their own examples.

## Implementation Notes

Deviations, each open to the user's review:

- **Removed lines of `gen_api.py`:** 37 against the budget's 25. `write_examples`, `examples` and the loop of `doc_faults` change in place, so their old lines count as removed. The added lines are at the limit, 140.
- **Two faults the plan does not list.** `Example:` directly under the cost's paragraph, with no blank line, is `no blank line before Example:`: such an example would have run while no check saw its place. A label with text on its own line, as `Example: x()`, is `Example: is not followed by a fence`.
- **`example_faults` checks every declaration's example,** a typedef's, a field's and a `static` function's included, though it requires none of them. `--examples` writes those too, and an example with no blank line would have stopped it with a Python error.
- **`--examples` stops at a layout fault,** as writing the pages and `--check` do, for the same reason. `api/examples` then prints the fault's line.
- **`api/examples` says which step failed.** `cove fmt --check` and `find` print only file names, so a line after them says what is wrong with the files.
- **The fixture module in the list is not a new one.** The copied `gen_api.py` lists `std::geo` and `std::bind`, which already hold every kind of declaration; `std::geo` gained two variables.
- **One more file changed, `tests/project/test_impl_grid.sh`.** It runs the generator on a fixture whose trait `Elem` had an example that never named the trait, which is now a fault. The full test run found it, and one line of the fixture names it now.
- **Results are tested in a statement of their own.** The examples never call inside `assert`, since a release build drops it, and `docs/conventions.md` says so.
- **More than 12 lines.** Several examples are longer, as a child process or a file must be made and removed; `AllocatorFunctions` has the longest, a whole counting allocator.
- **Two user decisions of 2026-12-24 came during the work** and are in `code-conventions.md` and `c-name-docs.md`: no required example for C types, constants and `errno` codes for now, and a separate plan for the examples of keywords, attributes and builtins.

The audit's first round found two examples that broke a rule of `docs/conventions.md`, that an example claims and asserts only what is promised, and both now keep it:

- `wait_any`'s comment said that children are reported in the order they end. `waitpid(-1)` promises no order, and neither does the comment now.
- `Dir`'s example counted the character devices of `/dev` by `readdir`'s kinds. A rootless container mounts each device over a regular file, whose kind `readdir` reports. It now counts the directories of `/`. The other examples that name a file of `/dev` read its kind by `metadata`, which follows the mount.

With them, the check looks for the documented name past the example's imports, and the examples of `Allocator`, `wait4` and `_tolower` show better what sets each apart.

The cases tried by hand, each undone, with what `make test ONLY='api/examples'` printed:

| Case | Printed |
| --- | --- |
| `Pool::at_mut`'s last `assert` compares with 96 | `FAIL examples_test::run_139 (95 ms): Aborted`, `source/example_139.cove:13: example: assertion failed: *scores.at(ada) == 96`, `example_139 is the example whose fence opens at lib/std/pool.cove:308` |
| `mem::heap`'s example without `defer named.free();` | `FAIL examples_test::run_90 (669 ms): Aborted after the test returned`, then LeakSanitizer's `Direct leak of 16 byte(s) in 1 object(s) allocated from:` with the stack down to `source/example_90.cove:10` |
| `Metadata`'s example without its `fs::remove` | `scratch/example_12/notes.txt`, `the examples left the files named above behind`, `example_12 is the example whose fence opens at lib/std/fs.cove:100` |
| The result of that `fs::remove` unused | `source/example_12.cove:13:5: error: result of 'fs::remove()' is unused; cast it to (void) to discard it (spec 6) [-Werror]` and the example's place |
| `assert(info.size==9);` | `source/example_12.cove`, `cove fmt would change the examples named above, or cannot parse them` and the example's place |

Hover was checked by calling `docTextOf` of `editors/vscode/index.js`, the function that hover and completion show, on the index of a program that uses `Pool::add`, `mem::failing`, `isdigit`, `waitpid` and a `uint32_t`'s `as_size()`. Each text holds the example under its cost, and `as_size`'s stands under "From `Index::as_size`:". It was not looked at in VS Code itself.

**Measured** on 24 cores, run alone: `api/examples` takes 17.2 s, 33 s of processor time for the whole `make test` call, and MemAvailable drops by about 860 MB, within the heavy class's 1,000 MB. Two later runs while other work ran took about 50 s.

## Notes

[^modules-list]: `Cost:` became required in one last step, after all of std was rewritten. This chain is longer, so a finished module needs protection while the others are written. The list also gives each later plan its worklist: add the module, and `--doc-format` names every declaration without an example. It is a stage of the work and not a feature, so the last plan removes it.

[^main]: A Cove `main` falls off its end as C's does. The test build renames a `main` outside a test file, but it reports two modules that both have one as a collision of the C name `main`, which was tried. Renaming the function in the copy that is built needs no change to the compiler. The alternative, letting statement examples hold declarations and splitting them, would need the script to parse Cove.

[^label]: Two other marks were considered. An info string on the fence, as Rust's `no_run`, is invisible in hover and on the page, so the reader would not learn that the result was never checked. A rule by module or by called function would make the check guess.

[^sanitizers]: Measured on 24 cores with 1,500 synthetic examples in eight shapes (containers, strings, maps, libc, sockets, files). One `cove test` of all of them took 9.0 s without the sanitizers and 11.7 s with them. With today's 93 whole files added, formatting took 3 to 6 s and the sanitized test run 17 to 18 s at `-j 13`, about 115 s of processor time, with a drop in available memory of 1.2 to 1.3 GB. The index that `gen_api.py` reads first adds 7 s, as today. Five examples to a file took 2.6 s in place of 9, but then an example that lacks an import passes when a neighbour in its file has it. So each example keeps a file of its own. At the pilot's size the check stays within the 1,000 MB of `tests/run.sh`'s heavy class.
