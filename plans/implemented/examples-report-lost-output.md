# Example Programs Report Lost Output — Implementation Plan

## Overview

Four of the example programs in `docs/examples/` exit with status 0 when their output could not be written, for example because the disk is full: `topwords`, `route`, `dups` and `timeit`. A fifth, `mandelbrot`, does fail, but its message hides the cause. Readers copy these programs, so this plan corrects them and adds the rule to the code conventions.

Each of the four programs tests `stdout.flush()` at the end of `main`. `mandelbrot` keeps the `Error` of its large write. One command added to each page's `console` block shows the behaviour, and `make test` already runs those blocks.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. The programs: at most 40 lines of growth together, blank lines and comments included (9 in each of four, 1 in `mandelbrot`). Prose: at most 25 words on each example page and 90 words in the conventions.

---

## Architecture Decisions

### The examples change, `std` does not

This is the user's decision (2026-12-30). Writes stay `[[discardable]]`, which means that a caller may ignore their `Error` without a warning. `flush()` and `close()` keep giving `error::EARLIER_FAILURE` when only an earlier write failed.

### One test of `stdout.flush()` at the end of `main`

A plan choice. `printf` puts text in a buffer, so a failure may show only when the buffer is written. `flush()` writes the rest, and also reports a failure of any earlier write. One test at the end therefore covers every write. The precedents are `primes`, which returns `file.flush()` ([docs/examples/primes.md:163](docs/examples/primes.md#L163)), and [docs/rationale/the-standard-library.md:43](docs/rationale/the-standard-library.md#L43).

The four programs get the same block, except for the program's name.[^one-block] The message names standard output, because the programs' other messages name an input file or a command.

### `mandelbrot` returns the write's `Error` first

A plan choice. `save` keeps the `Error` of the write, always closes the file, and returns the write's `Error` if there is one, else the close's. The name `closed` follows the examples in [lib/std/io.cove:720](lib/std/io.cove#L720).

### The `console` blocks are the tests

A plan choice. `check_transcript` ([tests/run.sh:761](tests/run.sh#L761)) runs the commands of every page in `docs/examples/` and compares output, standard error included. A command that writes to `/dev/full`, a Linux file on which every write fails as on a full disk, needs nothing new.

### The rule covers programs that are run for their output

A plan choice. The rule becomes one item under Errors and warnings in [docs/conventions/functions-and-errors.md:55](docs/conventions/functions-and-errors.md#L55). It lets a short example that shows something else leave the test out, so the programs in the book, the tour, the guide to `std` and the README stay as they are.[^survey]

---

## Internal Structure

The block for `topwords`, `route`, `dups` and `timeit`, here with `topwords`' name:

```cove
    // Some of the output may still wait to be written, or be lost.
    Error printed = stdout.flush();

    if (printed.failed()) {
        stderr.printf("topwords: standard output: %s\n", printed.message());

        return 1;
    }

```

The new end of `save` in `mandelbrot`:

```cove
    file.printf("P6\n%zu %zu\n255\n", picture.width, picture.height);
    e = file.write(bytes_of<Color>(picture.pixels));
    Error closed = file.close();

    return e.failed() ? e : closed;
```

---

## Ordered Implementation Steps

Line numbers are those of `main` at `031a0fa67`. Another plan may change other lines of `topwords` and `timeit`; find the places by their text.

1. **Add the failing commands.** Add these lines at the end of each page's `console` block, before its closing fence:

    `docs/examples/topwords.md` (line 239):

    ```console
    $ cove run topwords.cove rhyme.txt > /dev/full; echo $?
    topwords: standard output: No space left on device
    1
    ```

    `docs/examples/route.md` (line 289):

    ```console
    $ cove run route.cove roads.txt Oslo Bergen > /dev/full; echo $?
    route: standard output: No space left on device
    1
    ```

    `docs/examples/dups.md` (line 244):

    ```console
    $ cove run dups.cove photos > /dev/full; echo $?
    dups: standard output: No space left on device
    1
    ```

    `docs/examples/timeit.md` (line 182):

    ```console
    $ cove run timeit.cove -n 2 true > /dev/full; echo $?
    timeit: standard output: No space left on device
    1
    ```

    `docs/examples/mandelbrot.md` (line 251):

    ```console
    $ cove run mandelbrot.cove -w 300 /dev/full; echo $?
    mandelbrot: /dev/full: No space left on device
    1
    ```

    Check: `make test ONLY='docs/examples/*'` fails the `:console` check of these five pages. The first four print `0` and no message; `mandelbrot` prints `an earlier read or write failed`. `primes` passes.

2. **Add the block to the four programs,** each with its own name in the message, directly before the last `return` of `main`:

    | Page | Before the line |
    | --- | --- |
    | `docs/examples/topwords.md` | 220, `return 0;` |
    | `docs/examples/timeit.md` | 166, `return 0;` |
    | `docs/examples/dups.md` | 223, `return search.failed ? 1 : 0;` |
    | `docs/examples/route.md` | 269, `return found && !e.failed() ? 0 : 1;` |

    The `return` lines stay as they are.

3. **Change `save` in `docs/examples/mandelbrot.md`** (lines 157 to 159) as shown in Internal Structure. Check: `make test ONLY='docs/examples/*'` passes.

4. **Say it in the prose** below each `console` block:

    - `topwords.md`, line 241, at the end of the paragraph: "`/dev/full` acts like a full disk: `topwords` fails and says why, instead of losing the words in silence."
    - `timeit.md`, line 184, at the end of the paragraph: "`/dev/full` acts like a full disk: `timeit` fails and says why, instead of losing the times in silence."
    - `dups.md`, line 246: replace "when something could not be read" by "when something could not be read or the output could not be written". Add at the end: "`/dev/full` acts like a full disk."
    - `route.md`, line 291: replace "The exit status is 1 when there is no way." by "The exit status is 1 when there is no way, or when the output could not be written. `/dev/full` acts like a full disk."
    - `mandelbrot.md`, line 253, at the end of the paragraph: "`/dev/full` acts like a full disk."

5. **Add the rule** to `docs/conventions/functions-and-errors.md`, under Errors and warnings, after the item that begins "Results must be used", wrapped like its neighbours:

    > - A program that people run for its output tests `stdout.flush()` before it returns from `main`. If that failed, it says why on `stderr` and returns a failure status. Its writes may ignore their `Error`, since `flush()` reports an earlier failure too. Without the test, a full disk loses the output and the program still reports success. Output through a `FileWriter` is tested with the writer's own `flush()`. A short example that shows something else may leave the test out. The [example programs](../examples.md) follow this rule.

6. **Record the decisions.**

    - `.agents/ssot/docs-writing.md`, at the end of the paragraph "Example programs (user decisions, 2026-12-30)" (line 40): "The programs report output that was not written: the four that print test `stdout.flush()`, and `mandelbrot` keeps the `Error` of its write; the examples were changed, not `std` (user decision, 2026-12-30)."
    - `.agents/ssot/docs-writing.md`, a new paragraph after line 58: "Plan choices of `plans/implemented/examples-report-lost-output.md`, not the user's and open to change: the same block at the end of `main` in the four programs, whose message names standard output; and a command that writes to `/dev/full` in the transcript of each changed page, which is its test."
    - `.agents/ssot/code-conventions.md`, at the end of `## Decisions` (before line 46): "A program that people run for its output tests standard output before it ends (user decision, 2026-12-30). That a short example may leave the test out, and the rule's place under Errors and warnings, are choices of `plans/implemented/examples-report-lost-output.md`, open to change."

7. **Run the checks** in Verification.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `docs/examples/topwords.md` |
| Modify | `docs/examples/route.md` |
| Modify | `docs/examples/dups.md` |
| Modify | `docs/examples/timeit.md` |
| Modify | `docs/examples/mandelbrot.md` |
| Modify | `docs/conventions/functions-and-errors.md` |
| Modify | `.agents/ssot/docs-writing.md` |
| Modify | `.agents/ssot/code-conventions.md` |

---

## Expected Behaviour

The first two rows are the bugs. Rows marked "page" are tested by the pages' `console` blocks; the others were tried by hand with the changed programs while this plan was written.

| Case | Today | After | Tested by |
| --- | --- | --- | --- |
| `topwords`, `route`, `dups` or `timeit` prints to `/dev/full` | no message, status 0 | `<name>: standard output: No space left on device`, status 1 | page |
| `mandelbrot -w 300 /dev/full` | `an earlier read or write failed`, status 1 | `No space left on device`, status 1 | page |
| Output that can be written | printed, status 0 | the same | page |
| `route` to a town that no road leads to | its message, status 1 | the same | page |
| `dups` finds no copies, output to `/dev/full` | status 0 | the same, as nothing was lost | by hand |
| `topwords -n 30000` with a list larger than the buffer, to `/dev/full` | status 0 | the message above, status 1 | by hand |

---

## Verification

- `make test ONLY='docs/examples/* docs/conventions/* site'` passes. It compiles the programs with `-Werror`, runs the transcripts and builds the website, which checks the new link.
- Each program stays within 300 lines. The longest, `route`, gets 274.
- `python3 tools/docs/prose_check.py docs/examples/*.md docs/conventions/functions-and-errors.md` lists no paragraph over 150 words and no new sentence over 40.
- `git diff --stat main -- src lib tests` prints nothing.

---

## Critical Files

- [docs/examples/primes.md](docs/examples/primes.md): the program that already reports lost output.
- [tests/run.sh:761](tests/run.sh#L761): `check_transcript`, which runs the `console` blocks.
- [docs/std/io.md:200](docs/std/io.md#L200): what `flush()` and `close()` report.
- [WRITING.md](WRITING.md): the rules for the prose.

---

## Non-Goals

- Any change to `src/`, `lib/` or `tests/`.
- `primes`, which is right already. Its message does not name standard output, but it reads no file that could be meant instead.
- The programs of the book, the tour, the guide to `std` and the README.
- The loop over `args.rest()` in `timeit` and `Slice<char> bytes` in `topwords`, which the plan `std-argument-lists-and-text-slices` handles.
- A line in `docs/releases.md`, since nothing changes in Cove or `std`.

---

## Notes

[^one-block]: A separate variable, `printed`, lets the block be the same everywhere: `route` still needs its `e` for the exit status after the block.
    Shorter forms were tried on paper and dropped. Folding the flush into `topwords`' existing error message needs a line that swaps the file name for "standard output". Returning `stdout.flush()` from `route`'s `print_way` is one line, but the message would then blame the file of roads. Using `report` in `dups` would make its comment, that the search goes on without the path, wrong.

[^survey]: About 100 whole-file programs in the documents print and return without testing standard output.
    Most teach one feature, and the test would distract from it. The larger programs of the book, such as the small grep, are lessons too, for readers who are new to programming in Cove.

---

## Implementation Notes

- **The record in `.agents/ssot/docs-writing.md`.** Step 6 gave a sentence that marked the test of `stdout.flush()` and the kept `Error` of `mandelbrot` as the user's decision. Architecture Decisions calls both plan choices. So only the change of the examples instead of `std` is recorded as the user's, and the other two are in the paragraph of plan choices.
