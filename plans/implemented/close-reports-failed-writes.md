---
depends-on: [std-error-and-dir-helpers, book-larger-programs]
---

# Close and Flush Report Failed Writes — Implementation Plan

## Overview

`File::close()` ([lib/std/io.cove:1921](lib/std/io.cove#L1921)) returns success when an earlier write to the file failed and C's `fclose` finds nothing more to write. The writes are `[[discardable]]`, so a program can lose data and never hear of it. `File::flush()` ([lib/std/io.cove:1884](lib/std/io.cove#L1884)) has the same hole.

After this change, both also report an earlier failure on the stream, with a new code, `error::EARLIER_FAILURE`, whose text is `an earlier read or write failed`. The Book of Cove, the `std::io` guide and the rationale are brought in line, and the book no longer tells its reader to test each write of a long text.

**Budget.** `src/`: 0 lines. `lib/`: a net growth of at most 10 lines of code, and at most 35 lines with comments and blank lines. A trial of this plan's code came to 8 and 27. Tests: at most 65 lines. `docs/book/writing-files.md` must get shorter.

The work starts from `main` once `feature/macro-table-length` (95452000c) is merged, else from that commit. Line numbers here are those of 95452000c.

---

## Architecture Decisions

### `close()` and `flush()` read the stream's error indicator

C keeps one flag per stream, the *error indicator*, which any failed read or write sets and `ferror` reads. The precedent is `fs::Dir::close()` ([lib/std/fs.cove:439](lib/std/fs.cove#L439)), which reports a failure that ended the walk as well as one of `closedir`.

- `flush()` calls `fflush`, then reads the indicator.
- `close()` reads the indicator first, since `fclose` frees the stream, and then calls `fclose`.
- Both stay `inline`, and the cost is one `ferror` per call.

The rule lives in one place, a method `_earlier_failure()`, which both call. It cannot be `static`: a spec 7.5 error refuses a static function in an `inline` one. A leading `_` marks it internal, as on `FileWriter::_flush_and_write` ([lib/std/io.cove:546](lib/std/io.cove#L546)).

### C's own failure comes first

When `fclose` or `fflush` itself fails, `errno` holds the reason, so that `Error` is returned. `EARLIER_FAILURE` is returned only when C's call succeeds.[^order]

### A new code, `EARLIER_FAILURE`

The indicator says that a call failed, not which one or why. `errno` may have changed since, so it is not read. `UNKNOWN` would be true but useless: `Cannot write diary.txt: unknown error`. The new code gives:

```text
Cannot write diary.txt: an earlier read or write failed
```

It is 13 in domain `STD`, the next free code. It costs one enumerator and one entry in `message`'s table.[^reason] The text names reads too, because the flag does not tell the two apart.

### A failed read is reported too

`close()` after a failed read gives `EARLIER_FAILURE`, unless the program cleared the failure.[^reads] The usual code is not affected:

| Code | Effect |
| --- | --- |
| `defer (void)file.close();` | none: the result is dropped |
| a failed read, then `(void)file.close(); return read;` | none: the read's own error is returned |
| a read loop that stops at the end of the file, then `return file.close();` | none: end of file does not set the indicator |
| a failed read, `file.clear_error();`, more reads, `file.close()` | success, if nothing failed after it |
| a failed read that the program ignored, then `file.close()` | `EARLIER_FAILURE`, where it was success |

`clear_error()` and `rewind()` clear the indicator, as in C, and with it what `close()` would report. The doc comment of `close()` says so.

### `flush()` goes on reporting

`flush()` does not clear the indicator, so every later `flush()`, and `close()`, reports the failure until `clear_error()` or `rewind()`. `FileWriter::flush()` keeps its failure in the same way. The bytes are gone: after a failed `fflush`, glibc empties the buffer, so a second `flush()` that said success would be wrong.

### What has the same root, and what does not

A query for every caller, and a search for `fclose`, `fflush` and `ferror` in `lib/std`, gave this:

| Code | Decision |
| --- | --- |
| `File::close`, `File::flush`, on any stream: opened files, `temp_file()`, `stdout`, `stderr` | fixed here |
| `FileWriter` | unchanged: it keeps its first failure, with its reason, and `flush()` must be used |
| `Fd::write`, `Fd::close` | unchanged: a descriptor has no buffer and no indicator, and each write returns its own failure |
| `fs::write_file` | unchanged: it uses an `Fd` and returns the first failure of write and close |
| `fflush` in `std::os`, before a program starts, and in `std::test`, before output or an abort | unchanged: these calls report nothing |

`FileWriter` writes past the stream with `write(2)`, which does not set the indicator. So `file.close()` does not report a `FileWriter`'s failure; the doc comment and the guide say so.

---

## Public API

```cove
// std::error, after INVALID_TIME
EARLIER_FAILURE = 13,    // an earlier read or write of a stream failed; std::io's `flush` and `close` give it

// std::io, impl File; signatures unchanged
inline Error flush();
inline Error close();

// internal
inline Error _earlier_failure();
```

---

## Internal Structure

```cove
inline Error flush() {
    return fflush(self) == EOF ? error::from_errno() : self._earlier_failure();
}

inline Error close() {
    Error earlier = self._earlier_failure();    // before fclose, which frees the stream

    return fclose(self) == EOF ? error::from_errno() : earlier;
}

inline Error _earlier_failure() {
    return error::from_std(ferror(self) != 0 ? error::EARLIER_FAILURE : 0);
}
```

`_earlier_failure` stands after `close`. The doc comments, with each `Example:` left as it is:

- **`flush`**, first paragraph: "Writes buffered output, as `fflush` does, and reports an earlier failure too, as `close()` does. It goes on reporting one until `clear_error()` or `rewind()`." Returns: "errno's `Error` when `fflush` fails, `EARLIER_FAILURE` in `STD` when an earlier read or write of this stream failed, or success." Cost: "C's `fflush`, whose cost the C library and the kernel decide, and `ferror`."
- **`close`**, a second paragraph: "It reports an earlier failure too, so a program that only needs to know whether its file was written tests this result alone. The stream remembers that a read or write failed, not which or why: test the call itself for the reason. After `clear_error()` or `rewind()` it no longer remembers. `FileWriter::flush()` reports a writer's failures, which this may miss." Returns: as `flush`, with `fclose`. Cost: "C's `ferror` and `fclose`, whose cost the C library and the kernel decide."
- **`_earlier_failure`**: "What the stream's error indicator says of the calls before, for `flush` and `close`: C's `fflush` and `fclose` succeed after a write that failed and left nothing in the buffer. Not `static`, since both are `inline`." Returns: "`EARLIER_FAILURE` in `STD` when the indicator is set, or success." Cost: "C's `ferror`."

Write `FileWriter::flush()` in full: a bare `flush()` in `close`'s comment would link to `File::flush` in the API reference.

---

## Ordered Implementation Steps

Before each command, `export PKG_CONFIG_PATH=/home/jika/cpp/covelang/build/simdutf/lib/pkgconfig`, and give `make` the argument `DOCS_VENV=/home/jika/cpp/covelang/build/docs-venv`. Before a build, `free -m` must show over 6 GB available.

1. **Build the compiler:** `make PROFILE=release` in the worktree.
2. **Add the code.** In [lib/std/error.cove](lib/std/error.cove): the enumerator after line 89, `[EARLIER_FAILURE] = "an earlier read or write failed",` after line 254, and the text at the end of the list in `message`'s doc comment (line 214). In [tests/std/source/error_test.cove](tests/std/source/error_test.cove): the import (line 12), a line for the text in `messages_of_std_codes`, and, on line 130, 14 instead of 13, since 13 now has a text. Check: `make test ONLY='std?debug'` passes.
3. **Write the failing tests** in [tests/std/source/io_test.cove](tests/std/source/io_test.cove), as [Expected Behaviour](#expected-behaviour) lists them, and change line 215 to `test::check(out.close().is(error::EARLIER_FAILURE, error::STD));`. Check: `make test ONLY='std?debug'` fails, in `close_and_flush_report_an_earlier_failed_write`, `close_reports_a_failure_of_any_of_many_short_lines` and `reading_a_stream_opened_for_writing_is_ebadf` only. The third new test passes already: it pins what must stay.
4. **Fix `flush` and `close`** in [lib/std/io.cove](lib/std/io.cove), as [Internal Structure](#internal-structure) shows. Then `make PROFILE=release api-docs`. Check: `make test ONLY='std?debug std?--release fmt/std api-docs api/examples run/std_io gaps/std-io'` passes. Steps 2 to 4 are one commit, with `docs/api/`.
5. **The guide, the rationale and From C to Cove,** as [Documentation Impact](#documentation-impact) lists them. Check: `make test ONLY='docs/std/io.md docs/rationale/the-standard-library.md docs/from-c/files* tools site'` passes.
6. **The book,** as [The book's text](#the-books-text) gives it. Checks: `wc -w docs/book/writing-files.md` is below 614, and `make test ONLY='docs/book/* site'` passes. Steps 5 and 6 are one documentation commit.
7. **The ssot.** In [.agents/ssot/std-io.md](.agents/ssot/std-io.md), Decisions: `File::close()` also reports earlier failed writes on the file (user decision, 2026-12-28). In its Plan choices: `flush()` follows the same rule; a failed read counts too; C's own failure comes first; `_earlier_failure` holds the rule; a `FileWriter`'s failed `write(2)` does not reach it. In the sentence "every wrapper is its one C call and a test of the result", add `flush` and `close`, which also call `ferror`, as exceptions. In [.agents/ssot/errors.md](.agents/ssot/errors.md), Plan choices: `EARLIER_FAILURE` (13) and why it is not `UNKNOWN`. Check: `make test ONLY='gaps/names'` passes. One commit.

Commit messages carry no AI co-author line. Nothing changes under `src/`, so no `make test-checked` is needed. The full `make test` is the stack's one run at its end.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove`, `lib/std/error.cove` |
| Modify | `tests/std/source/io_test.cove`, `tests/std/source/error_test.cove` |
| Modify | `docs/api/std/io.md`, `docs/api/std/error.md`, by `make api-docs` only |
| Modify | `docs/std/io.md`, `docs/rationale/the-standard-library.md`, `docs/from-c/files-processes-and-networking.md` |
| Modify | `docs/book/writing-files.md`, `docs/book/reading-a-whole-file.md`, `docs/book/directories.md` |
| Modify | `.agents/ssot/std-io.md`, `.agents/ssot/errors.md` |

---

## Expected Behaviour

The bugs, on `/dev/full` opened with `io::APPEND`, where every write that reaches the system fails with `ENOSPC`. All of this was run against glibc, today's code and a trial of the fix:

| Calls, each write's `Error` dropped | Today | After |
| --- | --- | --- |
| write 4,096 bytes; `close()` | success | `EARLIER_FAILURE` |
| write 4,096 bytes; `flush()`; `close()` | success; success | `EARLIER_FAILURE`; `EARLIER_FAILURE` |
| write 100 bytes; `close()` | `ENOSPC` | `ENOSPC` |
| write 100 bytes; `flush()`; `close()` | `ENOSPC`; success | `ENOSPC`; `EARLIER_FAILURE` |
| 410 lines of 9 bytes and a newline; `close()` | success | `EARLIER_FAILURE` |
| 1,000 such lines; `close()` | `ENOSPC` | `ENOSPC` |
| write 4,096 bytes; `clear_error()`; `flush()`; `close()` | success; success | success; success |
| `io::open_file("/dev", io::READ)`; `read_byte()`, which fails with `EISDIR`; `close()` | success | `EARLIER_FAILURE` |
| the same with `clear_error()` before `close()` | success | success |

Three unit tests, before `contents` in `io_test.cove`. A helper `open_full()` opens `/dev/full` with `io::APPEND` and stops the test if it cannot.

- **`close_and_flush_report_an_earlier_failed_write`:** for each size from 4,096 to 8,192 bytes in steps of 1,024, the write gives `ENOSPC`, and `flush()`, a second `flush()` and `close()` each give `EARLIER_FAILURE` in `STD`. The text is `bytes_of(text[:size])` of a `char text[8192] = {};`.
- **`close_reports_a_failure_of_any_of_many_short_lines`:** for each count from 1 to 1,000, that many `write_line("Rained...")` on a new stream, then `close()` has failed. Test every count: with a single one, such as 1,000, the test can pass on today's code.
- **`close_and_flush_succeed_once_the_failure_is_cleared`:** the two rows with `clear_error()`.

---

## Verification

- The checks in each step. The tests must be seen to fail in step 3, before the fix.
- `git diff --stat 95452000c -- lib` stays within the budget.
- By hand: `cove run` of `add_line` from [docs/book/writing-files.md](docs/book/writing-files.md) with the path `/dev/full` and a text of 5,000 bytes prints `an earlier read or write failed`; with `short`, `No space left on device`.

---

## Documentation Impact

Leave everything else on these pages as it is.

**[docs/std/io.md](docs/std/io.md)**

- Line 181, the bullet on the error indicator, becomes: "A stream's error indicator stays set until `clear_error()` or `rewind()`. So once a read or write on a stream has failed, end of file on it is reported as an error, with whatever `errno` then holds. `flush()` and `close()` give `error::EARLIER_FAILURE` in `error::STD` then, unless C's own call fails, whose `errno` they give. Call `clear_error()` after handling an error to go on with the stream."
- Line 187: "plus `ferror` only after an end of file or a failure" becomes "plus `ferror` after an end of file or a failure, and in every `flush()` and `close()`,".
- Line 193: clang 20 now compiles `file.flush()` followed by the test to "`fflush(file)`, a compare with `EOF` and a test of `ferror(file)`".
- Lines 200 and 201: "or check the `Error` of `flush()` or `close()`, which reports a failure of any write before it, though not always its reason."
- Line 429: "The stream's own `close` still reports its errors." becomes "The stream's own `close` reports the stream's failures, not the writer's." The sentence after it, on `write(2)` and the indicator, gives the reason and stays.

**[docs/rationale/the-standard-library.md](docs/rationale/the-standard-library.md)**

- The generated C (line 47): the body of `flush` becomes `return fflush(self) == EOF ? std__error__from_errno__inline__() : std__io__File___earlier_failure__inline__(self);`.
- **Why.** (line 57): after the first sentence, add "`File`'s `flush` and `close` ask one thing more, `ferror`: C's `fclose` can succeed after a write that failed, and the program would never hear of the lost data." The last sentence says that `stdout.flush()` costs what `fflush(stdout)`, `ferror(stdout)` and a test of their results cost.
- **Cost.** (line 59): "`ferror` only after a read reports end of file or an error" gains ", and once in each `flush` and `close`".

**[docs/from-c/files-processes-and-networking.md](docs/from-c/files-processes-and-networking.md)**, a row after the one for `setvbuf` (line 26):

```text
| `ferror(f)`, then `fclose(f)`, to learn whether every write succeeded | `io::Error e = f.close();`, which tests both | [The standard library](../rationale/the-standard-library.md) |
```

The spec, the tour, the README and `docs/std/error.md` say nothing that changes: `docs/std/error.md` lists no codes, and the tour's `return file.close().failed();` becomes right as it stands.

### The book's text

[docs/book/writing-files.md](docs/book/writing-files.md), the whole of _Closing it_ (lines 71 to 90, up to the next heading), with its code fragment gone:

```text
## Closing it

`file.close()` says that you are done. Never use `file` after that.

`add_line` tests only the close, and that is enough to know whether the text was written. A short text waits in memory at first, and `close()` hands it to the system. If the disk is full, that is when it shows. Some of a longer text is handed over before the close. If that fails, `close()` tells you too. So end with `return file.close();`, and the caller hears of it. Cove warns if you drop that result.

`close()` may not know why an earlier write failed. Then its message is `an earlier read or write failed`. A write returns an `Error` too, which has the reason. Test that one if you want to show it, or to stop at once.

A success means that the system has the text. It may reach the disk a moment later.
```

[docs/book/reading-a-whole-file.md](docs/book/reading-a-whole-file.md), line 109, exercise 2: "Write the sorted names back to the file. Test the close, as [Writing files](writing-files.md) says."

[docs/book/directories.md](docs/book/directories.md), line 99, whose link pointed at the fragment that is gone: "When `metadata` fails, the function closes the directory and returns that error. The first error is the one to return, so `(void)` drops the second." `(void)` is explained before that page, in _Reading line by line_.

---

## Potential Challenges

- **Another plan takes code 13 first.** The one implemented second takes the next free number, as `INVALID_TIME` did; change the number here and in `error_test.cove`'s line 130.
- **`docs/api/` conflicts on a rebase.** Do not merge it by hand: run `make PROFILE=release api-docs` again.

---

## Critical Files

- [lib/std/fs.cove:439](lib/std/fs.cove#L439): `Dir::close`, the precedent.
- [lib/std/io.cove:546](lib/std/io.cove#L546): `_flush_and_write`, the precedent for an internal method of an `inline` one.
- [lib/std/error.cove](lib/std/error.cove): the codes, `from_std` and `message`.
- [docs/conventions.md](docs/conventions.md) and [WRITING.md](WRITING.md): the layouts of doc comments and the prose rules.

---

## Non-Goals

- **Keeping the reason of an earlier failure.** It is in the `Error` that the write returned. A `File` is C's `FILE`, which has no room for it.
- **Making the writes must-use.** `[[discardable]]` stays; testing the close is now enough.
- **Reporting a `FileWriter`'s failure from `File::close()`.** C has no call that sets a stream's indicator, and the writer's own `flush()` must be used and has the reason.
- **Waiting until the data is on the disk,** as `fsync` does. The book states the limit.

---

## Implementation Notes

- **The doc comment of `close`** says of `rewind()` more than the plan's text did: `rewind()` hides a failure to write what was still buffered. C's `rewind` writes the buffer first, then clears the error indicator and returns nothing. On `/dev/full`, `write("abc"); rewind(); close()` therefore still succeeds, before this change and after it. `rewind`'s own doc comment now says so, and `.agents/ssot/std-io.md` has it as a known gap, with a case in `tests/gaps/std-io.txt`, whose 16 lines take the tests to 70 net lines, over the budget of 65.
- **`docs/std/README.md`**, which the plan did not list, states the rule that a wrapper is its C call and a test of its result. It now names the `ferror` of `flush` and `close` beside a path's copy (found by the review).
- **`FileWriter::flush`'s doc comment** had the sentence that the plan corrects in `docs/std/io.md`, "The stream's own `close` still reports its errors", and got the same correction.
- **Wording.** `docs/std/io.md` says that `flush()` and `close()` report a failure "of any write since the stream was opened or last cleared", not "of any write before it", which is wrong after `clear_error()`. The **Cost.** paragraph of the rationale names the `ferror` of `flush` and `close` as an exception to "None beyond the C call". The book tells a reader who tests a write to close the file all the same, which the removed code fragment had shown.

---

## Notes

[^order]: `Dir::close` does the reverse and returns the earlier failure first, because it kept that failure's reason. Here the earlier failure has no reason, so an `errno` known to belong to `fclose` tells the user more. On a full disk both usually have the same cause.

[^reason]: Two other ways were considered. Reading `errno` at the close can give the reason of an unrelated call. Storing the reason beside the stream needs a table keyed by `FILE *`, or a `File` that is no longer C's type, and a cost on every failed write; std's wrappers keep no such state.

[^reads]: The alternative was to report only on streams that can write. It takes a system call (`fcntl` with `F_GETFL`) or a function outside C and POSIX, and still cannot tell a read from a write on a stream opened for both. Reporting the failure is also true: the program read less than the file held.
