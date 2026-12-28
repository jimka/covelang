---
depends-on: [close-reports-failed-writes]
---

# Rewind Returns an Error — Implementation Plan

## Overview

C's `rewind` writes what is still buffered, clears the stream's error indicator (the flag that any failed read or write sets), and returns nothing. `File::rewind()` ([lib/std/io.cove:1859](lib/std/io.cove#L1859)) does the same. So on a full disk, `write("abc"); rewind(); close()` reports success and the text is lost.

After this change `File::rewind()` returns an `Error`, as `File::seek` does (user decision, 2026-12-28). It reports a failed move and an earlier failed read or write. The known gap `rewind-hides-a-failed-write` is closed.

**Budget.** `src/`: 0 lines. `lib/`: a net growth of at most 10 lines of code, and at most 25 with comments and blank lines. A trial came to 7 and 17, before the short comment changes in step 4. Tests: at most 35 net lines, before the removed gap case is counted.

The work starts from 6b1ed149f, the tip of `feature/close-reports-failed-writes`, or from `main` once that branch is merged. Line numbers are those of 6b1ed149f.

---

## Architecture Decisions

### `rewind()` is `seek` to the start, then the stream's memory cleared

The precedents are `File::seek` ([lib/std/io.cove:1792](lib/std/io.cove#L1792)), which returns `fseek`'s failure, and `File::close` ([lib/std/io.cove:1930](lib/std/io.cove#L1930)), which reads `_earlier_failure()` before a call that destroys the information. `rewind()` uses both, and no longer calls C's `rewind`. It stays `inline`, and costs `fseek`, `ferror` and `clearerr`.

### The move's own failure comes first, and then nothing is cleared

As in `close()` and `flush()`, C's own failure comes first, since its `errno` has the reason. `EARLIER_FAILURE` is returned only when the move succeeds.

| What happened | `rewind()` returns | Indicators after | Position after |
| --- | --- | --- | --- |
| the move works, no earlier failure | success | cleared | the start |
| the move works, an earlier read or write failed | `EARLIER_FAILURE` | cleared | the start |
| the move fails: buffered bytes cannot be written | `errno`, such as `ENOSPC` | not cleared; the failed write has set the error indicator | not promised, as after a failed `seek` |
| the move fails: the stream cannot seek, such as a pipe | `ESPIPE` | not cleared | unchanged |

An earlier failure is therefore reported once by `rewind()`, and the stream is then ready to use. A failed move clears nothing, so `(void)file.rewind(); file.close()` still reports a write that failed inside the `rewind()`.[^keep]

### `seek()` and `clear_error()` keep their behaviour

- **`seek()`** hides nothing. A failed write inside `fseek` is returned, and it sets the error indicator. A `seek` that works leaves the indicator set, so `close()` still reports an earlier failure.[^trial]
- **`clear_error()`** still returns nothing. Forgetting a failure is what the caller asks of it. Its doc comment now says that `flush()`, `close()` and `rewind()` then no longer report it.

### One form in the examples

Every example names the result `moved`, as `seek`'s example does, and adds it to the first `assert` after it. This adds no line:

```cove
io::Error moved = file.rewind();
char line[16];
io::Str header, io::Error read = file.read_line(line);
assert(!moved.failed() && !read.failed());
```

Never write `assert(!file.rewind().failed())`: a release build drops the `assert`, and the call with it.

---

## Public API

```cove
// std::io, impl File; was `inline void rewind();`
inline Error rewind();
```

A bare `file.rewind();` now gives the must-use warning. A program that does not need the result writes `(void)file.rewind();`.

---

## Internal Structure

```cove
inline Error rewind() {
    Error moved = self.seek(0, FROM_START);

    if (moved.failed()) {
        return moved;
    }

    Error earlier = self._earlier_failure();    // before clearerr, which forgets it
    clearerr(self);

    return earlier;
}
```

Its doc comment, above the `Example:`:

```text
Moves to the start, writing what is still buffered first, and then clears the end-of-file and error indicators.

It reports an earlier failure too, as `close()` does, since it forgets it. When the move itself fails, as on a
pipe or when the buffered bytes cannot be written, it clears nothing, so `close()` still reports a failed write.
C's `rewind` returns nothing and clears them either way.

Returns:
- `Error`: errno's `Error` when the move fails, `EARLIER_FAILURE` in `STD` when an earlier read or write of this
  stream failed, or success. After `EARLIER_FAILURE` the stream is at its start, ready to use.

Cost:
C's `fseek`, whose cost the C library and the kernel decide, `ferror` and `clearerr`.
```

---

## Ordered Implementation Steps

Before each command, `export PKG_CONFIG_PATH=/home/jika/cpp/covelang/build/simdutf/lib/pkgconfig`, and give `make` the argument `DOCS_VENV=/home/jika/cpp/covelang/build/docs-venv`. Before a build, `free -m` must show over 6 GB available.

1. **Build the compiler:** `make PROFILE=release` in the worktree.
2. **Write the failing test,** `a_dropped_rewind_leaves_its_failure_to_close`, in [tests/std/source/io_test.cove](tests/std/source/io_test.cove) before `contents` (line 295), with `(void)full.rewind();`, which compiles before and after the fix. Check: `make test ONLY='std?debug'` fails in this test only.
3. **Change `rewind`** in [lib/std/io.cove](lib/std/io.cove), lines 1833 to 1861, code and doc comment, as [Internal Structure](#internal-structure) shows.
4. **Correct the other comments.**
    - `close` (line 1896): "`clear_error()` and `rewind()` make it forget, and `rewind()` hides a failure to write what was still buffered." becomes "`clear_error()` makes it forget, and so does `rewind()`, which reports the failure itself."
    - `flush` (line 1865): "It goes on reporting one until `clear_error()` or `rewind()`." becomes "It goes on reporting one until `clear_error()`, or a `rewind()` that moves."
    - `_earlier_failure` (line 1937): "for `flush` and `close`" becomes "for `flush`, `close` and `rewind`", and "since both are `inline`" becomes "since all three are `inline`".
    - `clear_error` (line 1951): add the sentence "`flush()`, `close()` and `rewind()` then no longer report an earlier failure."
    - [lib/std/error.cove:90](lib/std/error.cove#L90), the comment of `EARLIER_FAILURE`: "std::io's `flush` and `close` give it" becomes "std::io's `File` gives it".
5. **Update the examples** to the one form above. Rewrap or realign what no longer fits in 120 columns.
    - `lib/std/io.cove`, lines 370, 412, 458, 509, 591, 633, 1363, 1447, 1485, 1522, 1560, 1590, 1639, 1693, 1744, and `rewind`'s own at 1851; `lib/std/string.cove`, lines 226 and 268.
    - Line 1744 (`read_exact`) has no `assert` of success to join. Put `assert(!moved.failed());` on a line of its own before its last `assert`.
    - Leave `lib/std/libc/io.cove` alone: its examples show C's `rewind`.
    - Check: `grep -nE '^ *\* *[a-z]+\.rewind\(\)' lib/std/io.cove lib/std/string.cove` prints nothing.
6. **Update the tests.**
    - `io_test.cove`, lines 29, 297, 360, 377, 395 and 1036: `test::succeeded(file.rewind());`.
    - Add the two other tests of [Expected Behaviour](#expected-behaviour).
    - [tests/diagnostics/std_io_must_use/expected.txt](tests/diagnostics/std_io_must_use/expected.txt), a new first line: `main.cove:17:10: warning: result of 'rewind()' is unused; cast it to (void) to discard it (spec 6)`. Its `main.cove` stays as it is.
7. **Close the gap.** Remove the case `rewind-hides-a-failed-write` from [tests/gaps/std-io.txt](tests/gaps/std-io.txt) and its entry from [.agents/ssot/std-io.md](.agents/ssot/std-io.md) (line 27).
8. **Regenerate the API reference:** `make PROFILE=release api-docs`. Check: `make test ONLY='std?debug std?--release fmt/std api-docs api/examples diagnostics/std_io_must_use gaps/*'` passes. Steps 2 to 8 are one commit.
9. **The documents,** as [Documentation Impact](#documentation-impact) lists them. Check: `make test ONLY='docs/std/* docs/rationale/the-standard-library.md docs/from-c/files* tools site'` passes. One commit.
10. **The ssot.** One commit. Check: `make test ONLY='gaps/names'` passes.
    - `std-io.md`, Decisions: `File::rewind()` returns an `Error`, as `File::seek` does (user decision, 2026-12-28).
    - `std-io.md`, Plan choices: the move's failure comes first and then clears nothing; an earlier failure is reported once and cleared; `rewind` is `seek`, `_earlier_failure` and `clearerr`.
    - `std-io.md`, Decisions, first paragraph: "(`flush` and `close` also call `ferror`, since 2026-12-28)" gains "and `rewind` is `fseek`, `ferror` and `clearerr`". In the plan choices of `close-reports-failed-writes` (line 23): "since both callers are `inline`" becomes "since its callers are `inline`", and "until `clear_error()` or `rewind()`" becomes "until `clear_error()` or a `rewind()` that moves".
    - `errors.md` (line 13): "which `File::flush` and `File::close` give" becomes "which `File::flush`, `File::close` and `File::rewind` give".

Commit messages carry no AI co-author line. Nothing changes under `src/`, so no `make test-checked` is needed. The full `make test` is the stack's one run at its end.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove`, `lib/std/string.cove`, `lib/std/error.cove` |
| Modify | `tests/std/source/io_test.cove`, `tests/diagnostics/std_io_must_use/expected.txt`, `tests/gaps/std-io.txt` |
| Modify | `docs/api/std/io.md`, `docs/api/std/string.md`, `docs/api/std/error.md`, by `make api-docs` only |
| Modify | `docs/std/io.md`, `docs/std/README.md`, `docs/rationale/the-standard-library.md`, `docs/from-c/files-processes-and-networking.md` |
| Modify | `.agents/ssot/std-io.md`, `.agents/ssot/errors.md` |

---

## Expected Behaviour

On `/dev/full` opened by the existing helper `open_full()`, where every write that reaches the system fails with `ENOSPC`. The first row is the bug. All rows were run against glibc in a trial of the fix.

| Calls | Today | After |
| --- | --- | --- |
| write 15 bytes; `(void)rewind()`; `close()` | `close()` succeeds | `EARLIER_FAILURE` from `close()` |
| write 15 bytes; `rewind()` | returns nothing | `ENOSPC` |
| write 4,096 bytes, which fails; `rewind()`; `rewind()`; `close()` | `close()` succeeds | `EARLIER_FAILURE`; success; success |
| write 4,096 bytes, which fails; `seek(0, io::FROM_START)`; `close()` | success; `EARLIER_FAILURE` | the same |
| standard input a pipe, read to its end; `rewind()` | clears the end-of-file indicator | `ESPIPE`, and the indicator stays |

Three unit tests:

- **`a_dropped_rewind_leaves_its_failure_to_close`:** row 1. It fails on today's code.
- **`rewind_reports_a_failure_once`:** row 2, then `close()` gives `EARLIER_FAILURE`; and row 3 on a second stream.
- **`seek_leaves_an_earlier_failure_to_close`:** row 4. It passes today, and pins what must stay.

The pipe row was checked by hand with a small program. The changed calls in the existing tests cover a `rewind()` that succeeds.

---

## Verification

- The checks in each step. The test of step 2 must be seen to fail before the fix.
- `git diff --stat 6b1ed149f -- lib` stays within the budget.
- `grep -rnw rewind docs/book` prints nothing: the book does not use it.

---

## Documentation Impact

Leave everything else on these pages as it is. The spec, the tour, the README and the book do not mention `rewind`.

**[docs/std/io.md](docs/std/io.md)**

- Line 181, the bullet on the error indicator, becomes: "A stream's error indicator stays set until `clear_error()`, or a `rewind()` that moves. So once a read or write on a stream has failed, end of file on it is reported as an error, with whatever `errno` then holds. `flush()`, `close()` and `rewind()` give `error::EARLIER_FAILURE` in `error::STD` then, unless C's own call fails, whose `errno` they give. `rewind()` gives it once, as it then clears the indicator; when it cannot move, it clears nothing. Call `clear_error()` after handling an error to go on with the stream."
- Line 188: "and in every `flush()` and `close()`" becomes "and in every `flush()`, `close()` and `rewind()`, which also calls `clearerr`".

**[docs/std/README.md](docs/std/README.md)**, line 78: "a file's `flush` and `close`, which also ask `ferror`" becomes "a file's `flush`, `close` and `rewind`, which also ask `ferror`".

**[docs/rationale/the-standard-library.md](docs/rationale/the-standard-library.md)**

- **Why.** (line 57): "`File`'s `flush` and `close` ask one thing more" becomes "`File`'s `flush`, `close` and `rewind` ask one thing more". After that sentence, add: "C's `rewind` returns nothing and clears the indicator, so Cove's calls `fseek`, which reports its failure, and `clearerr`."
- **Cost.** (line 59): "except one `ferror` in each `flush` and `close`" becomes "except one `ferror` in each `flush`, `close` and `rewind`".

**[docs/from-c/files-processes-and-networking.md](docs/from-c/files-processes-and-networking.md)**, a row after line 27:

```text
| `rewind(f)`, which hides a failed write | `io::Error e = f.rewind();`, or `(void)f.rewind();` after only reading; `f.clear_error()` where the stream cannot seek, such as a terminal | [The standard library](../rationale/the-standard-library.md) |
```

---

## Potential Challenges

- **`docs/api/` conflicts on a rebase.** Do not merge it by hand: run `make PROFILE=release api-docs` again.
- **Line numbers move** as `io.cove` is edited. Do step 5 by searching for `.rewind();`, with its list as the check.

---

## Critical Files

- [lib/std/io.cove:1792](lib/std/io.cove#L1792): `seek`, and `close` and `_earlier_failure` at 1930 and 1946, the precedents.
- [plans/implemented/close-reports-failed-writes.md](plans/implemented/close-reports-failed-writes.md): the rule this change extends.
- [docs/conventions.md](docs/conventions.md) and [WRITING.md](WRITING.md): the layouts of doc comments and the prose rules.

---

## Non-Goals

- **Making `rewind` `[[discardable]]`.** The user chose the must-use warning.
- **Changing C's `rewind`** in `std::libc::io`. It is C's function, and its documentation stays.
- **Reporting a `FileWriter`'s failure.** Its failed `write(2)` does not set the stream's indicator; its own `flush()` reports it.

---

## Notes

[^keep]: The alternative was to clear the indicators always, as C does. A dropped `rewind()` would then lose the failure again. The price is a stream that cannot seek: C's `rewind(stdin)` clears the end of file on a terminal, and Cove's now returns `ESPIPE` and clears nothing. `clear_error()` is the call for that, and the From C to Cove row says so.

[^trial]: Run against glibc on `/dev/full`, opened to append, to write and to read and write: `fseek` with 3 bytes buffered returns -1 with `ENOSPC` and leaves `ferror` set; after a failed write of 4,096 bytes or more it returns 0 and leaves `ferror` set.
