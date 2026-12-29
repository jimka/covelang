# Lines From a Descriptor, a Program's Output, and Formatted Text — Implementation Plan

## Overview

Three additions to std that programs of [The Book of Cove](../../docs/book.md)'s Part 5 write by hand today:

1. `io::LineReader` in [lib/std/io.cove](../../lib/std/io.cove) reads lines from any `io::Fd`, such as a connection's.
2. `os::output(args)` in [lib/std/os.cove](../../lib/std/os.cove) runs a program and gives what it printed.
3. `DateTime::format` ([lib/std/time.cove:735](../../lib/std/time.cove#L735)) and `Address::format` ([lib/std/net.cove:408](../../lib/std/net.cove#L408)) return a `Str`.

The three additions are user decisions of 2026-12-29. Every name and shape below is a plan choice. Line numbers are those of b374ec632.

**Budget.** `src/`: 0 lines. `lib/`: a net growth of at most 140 lines of code, doc comments and blank lines not counted.

---

## Architecture Decisions

### `LineReader` lives in `std::io`, over an `Fd` and the caller's array

The precedent is `FileWriter` ([lib/std/io.cove:249](../../lib/std/io.cove#L249)): a struct over the caller's array, made by `over`. A `TcpStream` composes an `Fd`, so `io::LineReader::over(stream.fd, buffer)` serves connections, pipes and terminals alike, and `std::net` needs nothing new.[^home]

### The rules are those of `File::read_line`

| What comes | What `read_line` returns |
| --- | --- |
| `milk\nbr`, then `ead\n` | `milk\n`, then `bread\n` |
| `eggs`, then the end | `eggs`, then an empty `Str` |
| `abcdefgh\n` over an array of 4 bytes | `abcd`, `efgh`, `\n` |
| `a\0b\n` | all four bytes, where `File::read_line` ends at the null byte |
| a failed read, such as `EAGAIN` | an empty `Str` and the `Error`; what had come stays for the next call |

### No byte is searched twice, and a byte moves at most once

The reader remembers up to where it has searched, also across a failed read. Before a read, the bytes of the unfinished line move to the start of the array, so each read has the most room. They move once per line at most, since they are then at the start.[^move] The search is `Str::find_byte`, the C library's `memchr`.

### `os::output` takes what `run` takes, and one pipe carries the output

The signature is `run`'s ([lib/std/os.cove:1057](../../lib/std/os.cove#L1057)) with a `String` in front of the results. The child's input and errors stay this process's, as in a shell's `$(…)`, unless `redirects` says otherwise. `.errors = io::Fd::from_raw(1)` puts errors into the text too. A `redirects.output` contradicts the call and is `EINVAL`, before anything starts.

With one pipe there is no deadlock: this process closes its write end, reads to the end, closes the read end, and then waits. A failed read closes the read end first too, so a child that goes on writing ends, and it is always waited for.

### `fs::read_rest` becomes the one reader of a whole descriptor

`read_file`'s loop ([lib/std/fs.cove:584](../../lib/std/fs.cove#L584)) already reads a descriptor of unknown size into a `String`. It becomes `fs::_read_rest`, as `io::_mkostemp` is shared between std's modules, and `os` calls it.

### Only the two `format` methods change

They return `(Str){ out.data, len }`. `fmt::format_int` and its three siblings, and `utf8::encode`, are functions whose callers write pieces into a larger array and add up the lengths (`used += fmt::format_int(buffer[used:], n)`), so they keep the length.

---

## Public API

```cove
// std::io
struct LineReader { … }

impl LineReader {
    static inline Self over(Fd from, Slice<char> buffer);
    (Str, Error) read_line();
}

// std::os
(String, Status, Error) output(Slice<const Str> args, const Redirects *redirects = nullptr,
                               const Allocator *alloc = nullptr);

// std::time, std::net
Str DateTime::format(Slice<char> out) const;
Str Address::format(Slice<char> out) const;
```

---

## Ordered Implementation Steps

1. `io.cove`: `LineReader`, with tests in `io_test.cove` and one over a `TcpStream` in `net_test.cove`.
2. `fs.cove`: `read_rest` becomes `_read_rest`. `os.cove`: `_pipe2` and `output`, with tests in `os_test.cove`.
3. `time.cove`, `net.cove`: `format` and `_format` return a `Str`. Callers in `lib/`, `tests/std/source/` and `bench/compare/source/`.
4. `make PROFILE=release api-docs` in each code commit, since a change under `lib/` moves lines.
5. Documents, as the table below lists. `.agents/ssot/std-os.md` records that pipes are no longer left out, and why; `array-slices.md` said that a formatted result stays a length.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove`, `lib/std/fs.cove`, `lib/std/os.cove`, `lib/std/time.cove`, `lib/std/net.cove` |
| Modify | `tests/std/source/io_test.cove`, `net_test.cove`, `os_test.cove`, `time_test.cove` |
| Modify | `bench/compare/source/harness.cove`, `bench/compare/source/time_test.cove` |
| Modify | `docs/std/` (`README.md`, `io.md`, `net.md`, `os.md`, `time.md`), `docs/rationale/networking.md`, `docs/rationale/processes.md`, `docs/from-c/files-processes-and-networking.md`, `ROADMAP.md` |
| Modify | `docs/api/std/`, by `make api-docs` |
| Modify | `.agents/ssot/std-io.md`, `std-os.md`, `std-net.md`, `time.md`, `array-slices.md`, `README.md` |

---

## Expected Behaviour

The table of `LineReader` above, each row a test, and:

- A line that fills the array exactly, newline included, comes whole.
- A peer that closes in the middle of a line gives the part, then the end.
- `output` of a program that prints 200,000 bytes, more than a pipe holds, gives them all, null bytes included.
- `output` of a program that ends with 3, or by a signal, gives its text and that `Status`.
- `output` of a program that cannot start gives `spawn`'s `Error` and leaves no descriptor open.
- `output` without memory for the text gives `OUT_OF_MEMORY`, and the child has been waited for.
- `format`'s text ends with a null byte that its `Str` does not count, and starts at the caller's array. A short array still aborts in every build.

---

## Verification

`make test ONLY='std* api* docs* site project/test_vscode …'`; the new tests 20 times, some under load; a review of the diff in a fresh context.

---

## Non-Goals

- **Reading bytes and lines in turn from one connection**, as HTTP's header and body. `LineReader` may hold bytes past the line. A gap in ssot says so.
- **Giving a program input, or its errors apart.** Both need `poll` over several pipes.
- **A public `pipe`.**

---

## Implementation Notes

- **The pipe's descriptors are moved to 3 or more.** The plan took `pipe2`'s numbers as they came. In a process that had closed 0, 1 or 2, the pipe got those numbers. Its own buffered output then went into the text, and a child could hold the pipe's read end, so that it never got `SIGPIPE`. Both came up in review. `make_pipe` in `os.cove` holds the rule, and `output_keeps_its_pipe_off_closed_standard_descriptors` failed before it.
- **A child inherits an ignored `SIGPIPE`,** so after a failed read `output` can wait for one that never checks its writes. The doc comment says so.
- **`lib/` grew by 98 lines of code**, of a budget of 140.

---

## Notes

[^home]: A `read_line` on `TcpStream` itself has no place to keep the bytes past the line, since a stream is a copyable 4-byte handle. `fdopen` with `File::read_line` allocates a stream and its buffer, needs a second descriptor to write, and stops at null bytes.

[^move]: Reading into the room left behind the unfinished line would save the move of a few bytes, but near the end of the array it costs a system call that reads only a few.
