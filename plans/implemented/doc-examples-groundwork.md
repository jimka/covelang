# Groundwork for the Remaining Examples — Implementation Plan

## Overview

Every public declaration of `lib/std` gets an `Example:` section that `make test` checks. The pilot ([implemented/doc-example-section.md](doc-example-section.md)) wrote 92 of them. This plan prepares the checker and the rules for the other 1,421. It then writes the two of `std::posix::poll`, one of which only `-D_GNU_SOURCE` declares.

The plans of the chain:

| Phase | Plans, carried out at the same time | Examples |
| --- | --- | --- |
| 0 | `doc-examples-groundwork`, this one | 2 |
| 1 | [`doc-examples-containers`](../doc-examples-containers.md), [`doc-examples-libc`](../doc-examples-libc.md), [`doc-examples-posix-files`](../doc-examples-posix-files.md) | 225, 233, 207 |
| 2 | [`doc-examples-math`](../doc-examples-math.md), [`doc-examples-posix-network`](../doc-examples-posix-network.md), [`doc-examples-text`](../doc-examples-text.md) | 211, 211, 166 |
| 3 | [`doc-examples-system`](../doc-examples-system.md) | 166 |
| 4 | [`doc-examples-required`](../doc-examples-required.md) | none; the rule holds everywhere |

The seven plans of phases 1 to 3 are the group plans. They follow [How a group plan is carried out](#how-a-group-plan-is-carried-out), which stands here once.

**Budget,** each a hard limit:

| Part | Lines |
| --- | --- |
| `tools/docs/gen_api.py`, doctests included | 50 added, 15 removed |
| `tests/run.sh` | 35 added, 20 removed |
| `tests/project/test_api_docs.sh` | 35 added |
| `lib/std/posix/poll.cove` | 45 added |
| Documents written by hand, decision files included | 90 added |
| `docs/api/` | generated, not counted |

Nothing under `src/` or `editors/` changes.

---

## Architecture Decisions

### Decided by the user (2026-12-24)

- The shape of the pilot's examples is right. Longer examples are fine.
- The checks of layout and name cover optional examples too.
- The pilot's budget overruns are accepted.
- "Continue with the remaining examples."

Everything below is a plan choice, open to change.

### The precedent is the pilot

This plan extends the pilot's functions in [tools/docs/gen_api.py:849](../../tools/docs/gen_api.py#L849) and [tests/run.sh:886](../../tests/run.sh#L886), and adds no second mechanism.

### Examples of hidden names go into a second project

Cove's default flags hide the names of 92 doc statements for functions, all in `std::posix`. `-D_GNU_SOURCE` declares every one of them. The index already says so: each entry of such a statement has `?` in place of its parameter count.

`gen_api.py --examples COVE DIR` writes the examples of those statements into `DIR/gnu`, a project whose C flags add `-D_GNU_SOURCE`. All others stay in `DIR`. The check builds and runs both.[^two-projects]

| Statement | Its entries in the default index | Project |
| --- | --- | --- |
| `[[doc(poll)]];` | `3` | `DIR` |
| `[[doc(ppoll), optional]];` | `?` | `DIR/gnu` |
| `[[doc(FP_FAST_FMA, FP_FAST_FMAF), optional]];`, if given an example | `?`, `?` | `DIR/gnu`, where it fails to compile: no name slips through unbuilt |

The example does not mention the flag. The doc comment's note directly below already names it.

### Two names have no example, and a table says why

`std::posix::in::bindresvport6` and `std::posix::stat::getumask` are declared by glibc and defined nowhere, so a program that calls them does not link. A table `NO_EXAMPLE` in `gen_api.py` names them with the reason, as `NO_EXAMPLE` of [src/lex/words.h:2240](../../src/lex/words.h#L2240) does for two attributes. A later plan adds an entry only when no example can hold.

### Deprecated functions may be shown

glibc marks 20 of the documented functions deprecated, such as `sigblock`, `readdir_r` and `getwd`. The strict C flags turn clang's warning about them into an error. `api/examples` therefore passes `-Wno-error=deprecated-declarations`: the warning is still printed, and fails nothing.

### The test-file form is enough for `std::test`

`mock`, `unmock`, `expect_abort` and `skip` were tried in the existing test-file form, and pass. `check`, `equal` and the other checks work as plain statements. No new form is needed.

One hole is closed. `cove test` never runs a `[[bench]]` function, and always runs a `[[test]]` one. A test file whose label says otherwise becomes a fault.

### `api/examples` stays one check, with a memory class of its own

Measured with 1,423 runnable examples (the pilot's, repeated): the check takes about 60 s run alone, and available memory drops by 1.2 GB. The `heavy` class allows 1,000 MB. A new class `examples` allows 1,400 MB, and 2,500 MB for a sanitized cove.[^measured]

---

## How a group plan is carried out

The seven group plans link here. Each gives only its worklist, its hazards and its budget.

### Order of work

1. Branch from the tip of `feature/doc-examples-groundwork`, or from the tip of the previous phase.
2. Take one module at a time. Add it to `EXAMPLE_MODULES`, one line, sorted. From then on `api/examples` and `api-docs` fail until the module has all its examples; a missing example of a hidden name fails only `api/posix-gnu`. The names still without an example are then printed by

    ```sh
    export PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig    # where make simdutf put it
    python3 -B tools/docs/gen_api.py --doc-format build/release/cove std::list
    python3 -B tools/docs/gen_api.py --doc-format --cflag -D_GNU_SOURCE build/release/cove std::posix::in
    ```

    The second form is for `std::posix`, and also lists the hidden names.
3. Read the declaration's doc comment and body before writing its example. Write the example beneath `Cost:`, and before any note.
4. After each module, run `make test ONLY='api/examples'`. For `std::posix`, run `api/posix-gnu` too.
5. Do the [comment review](#the-comment-review).
6. Run `make PROFILE=release api-docs`, and commit `docs/api/` in a commit of its own.

### What an example shows

- It follows [Examples and Markdown](../../docs/conventions.md#examples-and-markdown). Copy the shape of the pilot: [lib/std/pool.cove](../../lib/std/pool.cove), [lib/std/os.cove](../../lib/std/os.cove), [lib/std/posix/wait.cove](../../lib/std/posix/wait.cove).
- It answers "when would I use this one?", with names from a small real situation, not `foo` and `x`.
- **Near-identical functions do not get copies of one template.** For each, first name the one fact that sets it apart from its neighbours, then write the example that shows the fact. When a family shares a doc statement, one example shows the member that says most.

    | Name | The fact its example shows |
    | --- | --- |
    | `fmax` | a NaN argument is ignored |
    | `fmaximum` | a NaN argument gives NaN, and -0.0 is below 0.0 |
    | `List::remove` | the order is kept |
    | `List::swap_remove` | the last element takes the gap |
    | `recvfrom` | the sender's address comes with the data |

- A function whose neighbour differs only in type, such as `std::math`'s `Vec3f::length_all` and `Vec3d::length_all`, uses another situation and values that suit the type.
- An obsolete or dangerous function, such as `strcpy` or `tmpnam`, is shown in its safe use: the size tested first, or the file opened with `"wx"`. A comment names a better function only where the doc comment does.

### Which examples do not run

Each group plan lists its `Example (not run):` names. No other name gets that label. A function that ends or replaces its process runs in a child made by `fork` where that is its usual use, as for `_exit` and the `exec` functions.

If a name on no list turns out not to run safely, label it so, and add the name and the reason to the plan's Implementation Notes.

### What must not be asserted

- The text of an error message, which the C library and the locale decide.
- The number of processors, the user's name, the host's name, or any other value of one machine.
- That a permission is refused: root is refused nothing.
- That a file such as `/etc/services` exists. A minimal container has none.
- That the kernel has a newer or optional call. Where a container may refuse it, test the result as a program would, and assert only in the branch where it worked.
- Iteration order, capacity after growth, a random value or a hash value, unless the doc comment promises it.
- A floating-point result bit for bit, unless it is exact by definition, as `sqrt(9.0)` and `1.5 + 0.25` are.
- The size or precision of `long double`, which differs on Arm and RISC-V.
- An upper bound on elapsed time.

### Traps of the harness, all tried

- `cove test` sets an `alarm` as the test's time limit, so the first `alarm()` of an example returns about 15, not 0.
- The harness keeps its results file open. `closefrom` and `close_range` must start at a descriptor that the example opened itself.
- `setsid` and `setpgid` belong in a child process: the runner ends a test that hangs by its process group.
- Standard input is at its end, so `getchar()` gives `EOF`.
- Strict C flags apply. A `char *` array cannot hold string literals; write `(char[]){ "sh" }`.
- A null argument that glibc declares non-null does not compile.
- A declaration declares one name (spec 7.3), so `char a[2], b[2];` is an error.
- `cove fmt --check` allows four spaces before a trailing comment, except in an aligned group.

### The comment review

The check proves the code, not the comments. Five comments of the keyword examples were false although every `assert` held. So each comment in an example must say one of these three things, and nothing else:

1. what an `assert` of the same example tests;
2. what the function's own doc comment, the spec, C23, POSIX or the Linux manual page named in its `See:` promises;
3. what a value or a piece of the example's own code stands for in its situation.

| Comment | Allowed? |
| --- | --- |
| `// a slope of 10 at 30 degrees` | yes, 3 |
| `// other work goes here, while the child runs` | yes, 3 |
| `// fmax would answer 2.25` | yes, 2: C23 says that `fmax` ignores a NaN |
| `// children are reported in the order they end` | no: `waitpid` promises no order |
| `// compiles to one shift` | no: nothing says so for every build |
| `// no allocation` on a `String` of 5 bytes | only if the doc comment says so |

When the last example is written, print every comment beside its place, and read each against that list:

```sh
python3 -B tools/docs/gen_api.py --examples build/release/cove build/examples
find build/examples -name 'example_*.cove' -exec awk \
    'FNR == 1 { place = $2; next } /\/\// { print place ": " $0 }' {} + | grep '^lib/std/list.cove'
```

A comment that fits none of the three is corrected or removed. The plan's audit receives the same command and does the same reading on its own. The Implementation Notes give the number of comments read and of those changed.

### A bug in std found on the way

The worker changes no behaviour of std, and no fact of a doc comment. It writes an example that holds for the documented behaviour. If none can hold, it adds the name to `NO_EXAMPLE` with the reason. Either way, the finding goes into the plan's Implementation Notes and the worker's report, for the user to decide.

### Conflicts between branches

Two group plans meet in two places only:

- **`EXAMPLE_MODULES`:** keep the lines of both sides, sorted.
- **`docs/api/`:** never merge it by hand. When rebasing, drop the branch's `docs/api/` commit, run `make PROFILE=release api-docs` at the new tip, and commit the result.

No group plan edits a document outside its own plan file. `doc-examples-required` updates the documents once.

---

## Internal Structure

These snippets come from a prototype that ran outside the repository. It passed the doctests, `test_api_docs.sh`, `api/examples` with both projects, `api/word-examples` and `api/posix-gnu`.

In `Reference.write_examples`:

```python
blocks: dict[bool, list[tuple[str, bool, list[str], bool]]] = {False: [], True: []}  # by whether hidden
...
    hidden = {docs.get(at) for at, places, _ in self.c_doc_statements(path)
              if all(self.files[path].c_docs[place][1] == "?" for place in places)}
...
        blocks[doc in hidden] += [...]    # as today
...
write_project(out, blocks[False])
shutil.rmtree(out / "gnu", ignore_errors=True)

if blocks[True]:
    write_project(out / "gnu", blocks[True], ', "-D_GNU_SOURCE"')
```

`write_project` gets a third parameter, `cflags: str = ""`, which it puts after the sanitizer flag in `cflags`, not in `ldflags`. `gnu` is not written when it would be empty, since `cove test` fails on a project with no test.

After `EXAMPLE_MODULES`:

```python
# The declarations that no example can show, by module and heading, and why.
NO_EXAMPLE: dict[str, str] = {
    "std::posix::in::bindresvport6": "glibc declares it and defines no such function, so a call does not link",
    "std::posix::stat::getumask": "glibc declares it and defines no such function, so a call does not link",
}
```

In `tests/run.sh`, the subshell of `check_api_examples` and the loop that names each example's place move into a function `example_project DIR`, which returns 1 after filling `$work/stderr`. Then:

```bash
elif example_project "$work/examples" &&
    { [ ! -d "$work/examples/gnu" ] || example_project "$work/examples/gnu"; }; then
```

## Ordered Implementation Steps

1. **The hidden names.** Change `write_project` and `write_examples` in `tools/docs/gen_api.py` as above, and the module docstring's sentence on `--examples`. Check: `python3 -B -m doctest tools/docs/gen_api.py` prints nothing.
2. **`NO_EXAMPLE`.** Add the table. In `doc_faults` ([line 1523](../../tools/docs/gen_api.py#L1523)), `needs` is false for a declaration or statement whose `<module>::<heading>` is a key; a declaration's heading is that of its entry in `by_place`. An entry of the table that has an example is a fault: `has an example, but NO_EXAMPLE lists it`.
3. **The label of a test file.** In `example_faults` ([line 773](../../tools/docs/gen_api.py#L773)), when `is_test(code)` holds and the label's "runs" differs from "a line starts with `[[test]]`", add the fault `the label is wrong: cove test runs [[test]], and never [[bench]]`. Add two doctests.
4. **The check.** In `tests/run.sh`:
    - add `example_project` and the call for `gnu`;
    - add `--cflag -Wno-error=deprecated-declarations` after `"${STRICT_C[@]}"` there;
    - add `[examples]=2500` and `[examples]=1400` to the two `PEAK_MB` lines ([109](../../tests/run.sh#L109), [116](../../tests/run.sh#L116)), with the measured figures in the comment;
    - start `api/examples` ([line 1208](../../tests/run.sh#L1208)) in that class. `api/word-examples` stays `heavy`.

    Check: `make test ONLY='api/word-examples'` passes.
5. **The generator's test.** In [tests/project/test_api_docs.sh](../../tests/project/test_api_docs.sh), give the statement of `NOT_HERE` ([line 418](../../tests/project/test_api_docs.sh#L418)) an example, and add the cases marked "fixture" below. Check: `make test ONLY='project/test_api_docs'` passes.
6. **`std::posix::poll`.** Add it to `EXAMPLE_MODULES`. Write `poll`'s example: a pipe with nothing to read gives 0 with a timeout of 0; after a byte is written, a timeout of -1 gives 1 and `POLLIN`. Write `ppoll`'s: a `struct timespec` of 1 ms and no descriptors gives 0. Check: `make test ONLY='api/examples api/posix-gnu'` passes.
7. **The documents.** See [Documentation Impact](#documentation-impact).
8. **The API pages.** Run `make PROFILE=release api-docs`. Check: `make test ONLY='api*'` passes.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_api_docs.sh` |
| Modify | `lib/std/posix/poll.cove` |
| Modify | `docs/conventions.md`, `docs/std/README.md`, `tests/CLAUDE.md` |
| Modify | `.agents/ssot/code-conventions.md` |
| Modify | `docs/api/`, by `make api-docs` |

## Expected Behaviour

| Case | Result | Tested by |
| --- | --- | --- |
| Example of a statement whose every name is hidden | written to `DIR/gnu/source`; `DIR/gnu/cove.project` has `-D_GNU_SOURCE` in `cflags` only | fixture |
| Example of a statement with a declared name | written to `DIR/source` | fixture |
| No hidden example | no `DIR/gnu` | fixture |
| `DIR/gnu` left by an earlier run, no hidden example now | removed | fixture |
| A name in `NO_EXAMPLE`, without an example | no fault | fixture, by adding `std::bind::SQ` with `sed` |
| A name in `NO_EXAMPLE`, with an example | `has an example, but NO_EXAMPLE lists it` | fixture |
| `[[bench]]` under `Example:` | the label fault | doctest |
| `[[test]]` under `Example (not run):` | the label fault | doctest |
| `[[test]]` under `Example:`, `[[bench]]` under `Example (not run):` | no fault | doctest |
| A wrong `assert` in `ppoll`'s example | `api/examples` fails and names `lib/std/posix/poll.cove` and the fence's line | by hand |
| An example that calls `sigblock` | clang warns, `api/examples` passes | by hand |

## Verification

- `python3 -B -m doctest tools/docs/gen_api.py`.
- `make test ONLY='api* tools project/test_api_docs project/test_impl_grid project/test_vscode docs/conventions.md docs/std/README.md'`.
- `git diff --numstat` against the budget, `docs/api/` left out.
- No full `make test` here: `doc-examples-required` runs it once, on the tip of the chain.

## Documentation Impact

- **`docs/conventions.md`,** Examples and Markdown ([line 581](../../docs/conventions.md#L581)):
    - Not run: "need a network, a terminal or a privilege" replaces "need a network or a privilege".
    - A new bullet with the three things a comment may say.
    - A new bullet: near-identical functions each show what sets them apart.
    - "What must not be asserted" in one sentence more: no error text, no refused permission, no file that a minimal container lacks.
- **`docs/conventions.md`,** Libraries shipped with Cove: the check cannot tell whether a comment is true, a fifth item of the list at [line 744](../../docs/conventions.md#L744). `make test` builds the examples of names that only `-D_GNU_SOURCE` declares with that flag. `NO_EXAMPLE` lists the names that can have none.
- **`docs/std/README.md`** ([line 157](../../docs/std/README.md#L157)): add `std::posix::poll` to the modules that have examples.
- **`tests/CLAUDE.md`:** the second project, the memory class and the deprecated functions, in the sentence on `api/examples`.
- **`.agents/ssot/code-conventions.md`:** the four user decisions above under "Example section"; the plan choices of this plan; `getumask` and `bindresvport6` as known gaps.

## Potential Challenges

- **A second glibc may define or declare other names.** The table and the hidden set come from glibc 2.39, which CI's Ubuntu 24.04 also has. A name that another glibc lacks fails with the C compiler's error and the example's place.
- **`std` under `-D_GNU_SOURCE`.** The `gnu` project compiles `std::fs` and `std::libc::assert` with that flag. This was tried and works.

## Critical Files

- [implemented/doc-example-section.md](doc-example-section.md) and [implemented/keyword-examples.md](keyword-examples.md), with their Implementation Notes.
- [tools/docs/gen_api.py](../../tools/docs/gen_api.py), [tests/run.sh](../../tests/run.sh), [tests/project/test_api_docs.sh](../../tests/project/test_api_docs.sh).
- [docs/conventions.md](../../docs/conventions.md), [WRITING.md](../../WRITING.md).

## Non-Goals

- **Examples for C types, constants and `errno` codes,** by the user's decision.
- **A check of the comments' truth.** It needs a reader; the review above is that reader.
- **A way to check only some modules' examples.** One run of the whole check takes at most a minute.

## Implementation Notes

Deviations, each open to the user's review:

- **`ppoll`'s example is a program that shows the signal mask,** not a wait of 1 ms with no descriptors. The mask is what sets `ppoll` apart from `poll`: a blocked signal that arrives just before the wait ends it. The `struct timespec` stands in it too, as the limit. `lib/std/posix/poll.cove` therefore gains 54 lines against 45.
- **Removed lines:** 19 of `gen_api.py` against 15, 21 of `tests/run.sh` against 20. Lines changed in place count as removed.
- **`example_faults` applies `NO_EXAMPLE`,** not `doc_faults`. Its two callers pass the declaration's `<module>::<heading>`, so the rule stands once.
- **`-Wno-error=deprecated-declarations` holds for `api/word-examples` too,** as both modes share `example_project`.
- **Two sentences of "How a group plan is carried out" are corrected** after the review, as seven plans follow them. A comment may also say what the example's own code stands for, as comments of the pilot in `std::os` and `std::mem` do. And a hidden name without an example fails only `api/posix-gnu`.
- **clang's warning about a deprecated function shows only in a failing run or a build by hand.** "Still printed" in the plan is not true of a run that passes, whose output `tests/run.sh` drops.

The review had no blocking finding. Three of its remarks are left as they are:

- An entry of `NO_EXAMPLE` whose declaration is gone is reported by nothing.
- A `gnu` project whose examples are all `Example (not run):` would hold no test, on which `cove test` fails. `ppoll`'s runs, so this does not happen.
- For a test file with both `[[test]]` and `[[bench]]`, the label fault does not say which label is right: it is `Example:`.

For the group plans, found while working:

- An example of a statement that hides every name is numbered from 1 again in `gnu`. The place that a failure names is right all the same; go by it, not by the number.
- `api/examples` stops at the first of its two projects that fails, so a fault in `gnu` shows only once the first project passes.
- A layout fault in any module of `lib/` stops `api/examples` before it builds anything.
- The default index hides the same 92 names, and `-D_GNU_SOURCE` declares them all, for x86-64, AArch64 and RISC-V 64. This was read with `--target=`, on glibc 2.39.

The cases tried by hand, each undone, with what `make test ONLY='api/examples'` printed:

| Case | Printed |
| --- | --- |
| `ppoll`'s last `assert` compares with 2 | `FAIL examples_test::run_1 (164 ms): Aborted`, `source/example_1.cove:27: example: assertion failed: stopping == 2`, `example_1 is the example of lib/std/posix/poll.cove:125` |
| An example that calls `sigblock` | `ok   api/examples (19.0 s)`; the same project built by hand prints clang's `1 warning generated.` and passes, and without the new flag stops at `error: 'sigblock' is deprecated` |
| An example on `getumask` | `lib/std/posix/stat.cove:493: getumask: has an example, but NO_EXAMPLE lists it` |
| The same, its entry taken out of `NO_EXAMPLE` | ``undefined reference to `getumask'`` and `example_2 is the example of lib/std/posix/stat.cove:480` |

The comment review read the 5 comments of the two new examples and changed none.

**Measured** on 24 cores with a load of about 3, by `make test FRESH=1 ONLY='api/examples'`: the check takes 18.1 s, 33 s of processor time for the whole call, and MemAvailable drops by about 610 MB, with 94 examples that run in the two projects.

## Notes

[^two-projects]: Building every example with `-D_GNU_SOURCE` was rejected. An example that needs the flag, where its doc comment does not say so, would then pass, and `strerror_r` has another type under it. Reading the index a second time with the flag, to find the hidden names, costs 7 s and adds nothing: the default index marks them.

[^measured]: Release cove, 24 cores, `-j 13`, 2026-12-24, with a cold header cache: the generator about 14 s, `cove fmt --check` 14.6 s, `cove test` 31.8 s (133 s of processor time). MemAvailable fell from 10,608 to 9,401 MB. cove itself takes 800 MB, as its memory grows with the modules of a project. The debug_checked cove takes 1.9 GB and about 40 s for `fmt`, 53 s for `check --tests`. Smaller projects were measured: 500 examples take 13.8 s and 915 MB, so three of them take about as long as one of 1,423. That would keep the `heavy` class at the price of a batch size to maintain. The full check run while other work used the machine took two to three times as long.
