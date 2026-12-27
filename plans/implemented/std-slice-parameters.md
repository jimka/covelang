---
depends-on: [container-indexing]
---

# One Slice Version of Five std Functions — Implementation Plan

## Overview

Five functions of std exist twice: one takes a pointer and a length, the other, whose name ends in `_slice`, takes a `Slice`. After this plan each exists once, under the plain name, and takes a `Slice`:

| Module | Goes away | Stays, with this parameter |
|---|---|---|
| [lib/std/io.cove:1703](../lib/std/io.cove#L1703) | `File::read_line_slice` | `read_line(Slice<char> buffer)` |
| [lib/std/string.cove:1881](../lib/std/string.cove#L1881) | `Builder::over_slice` | `Builder::over(Slice<char> buffer, alloc)` |
| [lib/std/text/simdutf.cove:274](../lib/std/text/simdutf.cove#L274) | `from_utf16_length_slice` | `from_utf16_length(Slice<const uint16_t> units)` |
| [lib/std/text/simdutf.cove:309](../lib/std/text/simdutf.cove#L309) | `from_utf16_slice` | `from_utf16(Slice<const uint16_t> units, out)` |
| [lib/std/text/simdutf.cove:351](../lib/std/text/simdutf.cove#L351) | `from_utf32_slice` | `from_utf32(Slice<const uint32_t> units, out)` |

The change is in `lib/`, its tests and the documents. `src/` does not change.

**Budget (hard), net growth, lines added minus lines removed.** `lib/` shrinks by at least **12** code lines (estimate 14) and at least **140** lines with comments and blank lines (estimate 162). `src/` is 0. `docs/api/` is generated and not counted. The estimates come from a trial that made every change of steps 1 to 4 and passed the tests.[^trial] If a limit is missed, stop and report.

Line numbers are those of `main` at `9aa418a64`. Plan `container-indexing` moves some of them, so search by name.

---

## Architecture Decisions

### One version, under the plain name, taking a slice

The user decided this on 2026-12-27 for these five functions. It replaces, for them, the user's decision of 2026-12-10, "Add, don't replace". Code that calls an old form stops compiling, which the user has accepted. There is no alias and no deprecation period.

The precedent is `List::extend`, which has only ever taken a slice ([lib/std/list.cove](../lib/std/list.cove)).

### What a caller writes

| The caller has | Old call | New call |
|---|---|---|
| an array | `f.read_line(buffer, sizeof buffer)` | `f.read_line(buffer)` |
| an array, used with an allocator | `Builder::over(local, sizeof(local), &mem::failing)` | `Builder::over(local, &mem::failing)` |
| the first `n` elements of an array | `from_utf16(units, n, out)` | `from_utf16(units[:n], out)` |
| the rest of an array from `used` | `Builder::over(packet + used, sizeof(packet) - used)` | `Builder::over(packet[used:])` |
| a pointer and a size | `f.read_line(p, n)` | `f.read_line((Slice<char>){ p, n })` |
| no buffer | `Builder::over(nullptr, 0)` | `Builder::over((Slice<char>){})` |

The array rows need no import. `(Slice<char>){ … }` needs `import std::slice { Slice };`, and a part with a bound known only at run time needs `import std::slice;`. `p[:n]` on a pointer is an error (spec 7.14), and a bare `{ p, n }` is no argument in C.

The example of `read_line` shows the array and the pointer with its size.

### The checks stay as they are

- `read_line` keeps its debug `assert` that the length is at least 2, and the clamp to `INT_MAX`.
- `Builder::over` with a length of 0 is still `make(alloc)`, whatever the pointer is.
- The three simdutf functions pass a length of 0 on to simdutf, as today.

### The generated machine code does not change

The slice form compiles to the same instructions as the pointer form, so no benchmark needs a new run.[^asm]

### The errors for the old calls

No compiler change is part of this plan. A trial gave these messages:

| Old call | What the user sees |
|---|---|
| `f.read_line(buffer, sizeof buffer)` | `'read_line' takes 1 argument, but 2 were given`: clear |
| `Builder::over(local, sizeof(local), alloc)` | `'Builder::over' takes 1 to 2 arguments, but 3 were given`: clear |
| `from_utf16(units, 1, out)` | `'simdutf::from_utf16' takes 2 arguments, but 3 were given`: clear |
| any of them with a pointer `p` | the same, or the conversion error, whose note says to write `(Slice<char>){ p, n }`: clear |
| `Builder::over_slice(local)` | `'Builder' has no static function named 'over_slice'`: clear |
| `Builder::over(local, sizeof local)` | nothing from `cove check`; the build fails with clang's error about converting an integer to a pointer, which shows the generated C: unclear |
| `Builder::over(local, 0)` | nothing: `0` is a null allocator, so the builder uses all of `local` and then the heap |

The last two rows happen because `over`'s second parameter is now the allocator, a pointer with a default. No code in this repository has either form with an array.[^two-args]

---

## Public API

```cove
// std::io, impl File
inline (Str, Error) read_line(Slice<char> buffer);

// std::string, impl Builder
static inline Self over(Slice<char> buffer, const Allocator *alloc = nullptr);

// std::text::simdutf
inline size_t from_utf16_length(Slice<const uint16_t> units);
inline (Utf8, Error) from_utf16(Slice<const uint16_t> units, char *out);
inline (Utf8, Error) from_utf32(Slice<const uint32_t> units, char *out);
```

---

## Implementation

`read_line`; the rest of its body stays:

```cove
inline (Str, Error) read_line(Slice<char> buffer) {
    assert(buffer.len >= 2);    // fgets reads nothing with 1 or 0, which would look like the end

    char *line = fgets(buffer.data, buffer.len > INT_MAX ? INT_MAX : (int)buffer.len, self);
```

`Builder::over`:

```cove
static inline Self over(Slice<char> buffer, const Allocator *alloc = nullptr) {
    return buffer.len == 0 ? Self::make(alloc)
                           : (Self){ buffer.data, 0, buffer.len - 1, (uintptr_t)alloc, (Error){} };
}
```

The simdutf functions pass `units.data, units.len` where they passed `units, n`. All three modules already import `Slice`.

The parameters in the doc comments:

- `read_line`: "`buffer`: where the line goes, at most `buffer.len - 1` bytes of it, then the null byte. Its length is at least 2, which debug builds assert; above `INT_MAX`, a call reads at most `INT_MAX - 1` bytes, since `fgets` takes an `int`."
- `Builder::over`: "`buffer`: the bytes to fill first, never freed; a buffer of length 0 is `make(alloc)`."
- simdutf: the item `n` goes. `out` has room for `from_utf16_length(units)` or for `4 * units.len` bytes.

The example of `read_line`, which replaces both old ones:

```cove
import std::io;
import std::libc::assert;
import std::libc::stdlib { malloc, free };
import std::slice { Slice };

io::File *file, io::Error e = io::temp_file();
assert(!e.failed());
defer (void)file.close();    // which removes it
file.write("GET /index.html HTTP/1.1\nHost: covelang.org\n");
file.rewind();

char line[80];
io::Str request, io::Error read = file.read_line(line);    // the array brings its length
assert(!read.failed());
assert(request.starts_with("GET ") && request.ends_with("\n"));
assert(request.data == line);    // a view: the next line read into `line` replaces it

size_t size = 4096;    // a size known only at run time, such as from a setting
char *buffer = malloc(size);
assert(buffer != nullptr);
defer free(buffer);

io::Str host, _ = file.read_line((Slice<char>){ buffer, size });    // a pointer has no length of its own
assert(host == "Host: covelang.org\n");

request, read = file.read_line(line);
assert(request.len == 0 && !read.failed());    // the end of the file
```

---

## Ordered Implementation Steps

Run only the targeted checks named here. Steps 1 to 5 are one commit, since the tree does not build between them.

1. **`lib/std/io.cove`.** Change `read_line`, its doc comment and its example as above. Delete `read_line_slice` with its doc comment. The examples of other functions call `read_line_slice` 13 times; write `read_line`.
2. **`lib/std/string.cove`, `lib/std/fmt.cove`, `lib/std/test.cove`.** Change `Builder::over`. Its example becomes the one of `over_slice`, with the name changed. Delete `over_slice`. Rename the calls in the other examples: four in `string.cove`, one in `fmt.cove` (`over_slice`) and one in `test.cove` (`read_line_slice`).
3. **`lib/std/text/simdutf.cove`.** Change the three functions and delete the three `_slice` ones, keeping the examples of the functions that stay, with these calls:
    - `from_utf16_length(units);    // the array brings its length`, then `from_utf16(units, text.data_mut())`;
    - `from_utf16(units, bytes)` and `from_utf16(units[:4], bytes)`. This example also needs `import std::slice;`;
    - `from_utf32(points, bytes)`, and `const uint32_t half[] = { 0xD83D };` with `from_utf32(half, bytes)`.

    Check: `grep -rnE 'read_line_slice|over_slice|utf(16|32)(_length)?_slice' lib` finds nothing.
4. **Tests of std**, 35 calls with a length and 5 of the `_slice` forms:
    - [io_test.cove](../tests/std/source/io_test.cove): 12 × `read_line(buffer, sizeof buffer)` becomes `read_line(buffer)`. `read_line_slice_fills_an_array` becomes `read_line_fills_a_pointer_and_a_size` (`## Expected Behaviour`).
    - [string_test.cove](../tests/std/source/string_test.cove): 4 calls of `over` lose `sizeof(local)`, and `over(local, 0, nullptr)` becomes `over(local[:0], nullptr)`. Delete `builder_over_an_array`: `a_builder_over_a_buffer_with_the_failing_allocator_is_fixed` tests the same with the new form. **Add no import and no line above line 610**, since tests there name their own line numbers as text.
    - [fmt_test.cove](../tests/std/source/fmt_test.cove): 7 calls of `over` lose the `sizeof`.
    - [simdutf_test.cove](../tests/simdutf/source/simdutf_test.cove): add `import std::slice { Slice };`, take the length out of the 11 calls, with `units[:0]` for the empty one, and delete `slice_versions`, whose cases the round-trip tests cover. In `conversions_stay_in_their_room`, the structs `Units` and `Points` go: `const Slice<const uint16_t> utf16[] = { units[:8], high, low };`, `const Slice<const uint32_t> utf32[] = { points[:7], too_big, surrogate };`, and `utf32[i].len` for `utf32[i].n`.
5. **The other callers:** [test_std_io.sh:27, 59](../tests/project/test_std_io.sh#L27), [std-io.txt:11](../tests/gaps/std-io.txt#L11), [std_io_must_use/main.cove:20](../tests/diagnostics/std_io_must_use/main.cove#L20) (its `expected.txt` stays) and [builder_test.cove:109](../bench/compare/source/builder_test.cove#L109).
6. `make PROFILE=release`, then `make PROFILE=release api-docs`. Run `## Verification`, items 1 to 3. `docs/api/` belongs to the commit of steps 1 to 5.
7. **Documents**, as `## Documentation Impact` lists them. Second commit.
8. **`.agents/ssot/`**, as listed there. Third commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/io.cove`, `lib/std/string.cove`, `lib/std/fmt.cove`, `lib/std/test.cove`, `lib/std/text/simdutf.cove` |
| Modify | `tests/std/source/io_test.cove`, `string_test.cove`, `fmt_test.cove`; `tests/simdutf/source/simdutf_test.cove` |
| Modify | `tests/project/test_std_io.sh`, `tests/gaps/std-io.txt`, `tests/diagnostics/std_io_must_use/main.cove`, `bench/compare/source/builder_test.cove` |
| Regenerate | `docs/api/` |
| Modify | the documents and `.agents/ssot/` files of `## Documentation Impact` |

---

## Expected Behaviour

All rows but the last are unit tests. The existing tests of the five functions keep their expected values.

| Case | Expected |
|---|---|
| a file holds `hello\n`; `char line[64]`, `char *start = line`, `size_t size = 3`, `file.read_line((Slice<char>){ start, size })` | `"he"`, whose `data` is `line`, and success (`read_line_fills_a_pointer_and_a_size`) |
| `read_line` into an array of 16 and of 8 bytes, a null byte in a line, the end of the file | as the four `read_line_…` tests expect today |
| `Builder::over(local, &mem::failing)` with 16 bytes | 15 bytes fit, the 16th fails with `OUT_OF_MEMORY` |
| `Builder::over(local[:0], nullptr)` | no room, a null `data`, and the first append allocates from the heap |
| `from_utf16(units[:0], out)` | success, an empty `Utf8` |
| `from_utf16`, `from_utf32` on an unpaired surrogate | an empty `Utf8` at `out`, `INVALID_ENCODING` |
| by hand: `read_line` into `char one[1]` in a debug build | aborts with `read_line: assertion failed: buffer.len >= 2` |

---

## Verification

1. `make test ONLY='std* simdutf fmt/std api* gaps/std-io diagnostics/std_io_must_use project/test_std_io project/test_vscode'`. The line for `simdutf` must be `ok`, not `SKIP`; if it is `SKIP`, run `make simdutf` first.
2. `grep -rnE 'read_line_slice|over_slice|utf(16|32)(_length)?_slice' lib tests bench docs editors README.md` finds nothing once step 7 is done.
3. `make bench-compare` need not run. In `bench/compare`, `cove check --root source source/builder_test.cove`, with the cove just built, reports only that `[[test]]` and `[[bench]]` need a project's build, and nothing about `over`. The whole project needs the package cglm.
4. After the documents: `make test ONLY='docs/* site tools'`. The checks `docs/book/*:console` follow the book's pages as a reader would.
5. The size of `lib/` against the budget: `git diff --numstat <base> -- lib` for all lines. For code lines, count the added and removed lines that are neither blank nor part of a comment.

---

## Documentation Impact

Change whichever old form a page has; `feature/container-indexing` may still hold the book from before `read_line_slice`.

| File | Change |
|---|---|
| `docs/book/` | `read_line_slice` → `read_line` in `a-guessing-game.md` (76, 135), `a-to-do-list.md` (129), `cleaning-up.md` (16), `freeing-all-at-once.md` (31), `lists.md` (32), `memory.md` (16, 49, 75), `pointers.md` (112), `reading-input.md` (18, 61, 67, 70) |
| `docs/book/reading-input.md:63` | "The function takes a slice, as its name says, and Cove makes one of the array." → "The function takes a slice, and Cove makes one of the array." |
| `docs/std/io.md:135` | `read_line(buffer)` reads a line into `buffer`, a `Slice<char>`, to which an array converts; at most `buffer.len - 1` bytes. A pointer and a size are `(Slice<char>){ p, n }`. Two lines below the table, "`size` must be at least 2" → "The length must be at least 2" |
| `docs/std/io.md:159`, `docs/tour/return-values.md:83` | `read_line(line)` |
| `docs/tour/input-output-and-text.md:26` | `file.read_line(buffer)` |
| `docs/from-c/files-processes-and-networking.md:20` | one form: `Str line, io::Error e = f.read_line(buf);` for an array, `f.read_line((Slice<char>){ buf, n })` for a pointer; empty at end of file |
| `docs/std/string.md` | 162: "for `Builder::over`"; 196 and 197: `Builder::over(local)` and `Builder::over(local, &mem::failing)`, with `local` named as 256 bytes; 296: `Builder::over(local)` |
| `docs/std/fmt.md:146` | `Builder::over(buffer, &mem::failing)` |
| `docs/std/text.md:115` | `from_utf16_length(units)` bytes, `4 * units.len` bytes |
| `docs/std/README.md:115-118` | the simdutf binding no longer keeps a pointer and a length; std::sort's functions still do |
| `docs/rationale/arrays-as-slices.md:57` | the paragraph that starts "std keeps its functions": `read_line`, `Builder::over` and simdutf's `from_` functions of UTF-16 and UTF-32 take a slice alone, and a caller with a pointer writes `(Slice<char>){ p, n }`. Others still have both forms: std::sort's functions beside its `Slice` methods, and `FileWriter::make` beside `over`. Drop "So no existing call changes." |

The spec, `docs/conventions/`, `editors/`, `ROADMAP.md` and the README name none of the old forms with a length and need no change.

**`.agents/ssot/array-slices.md`:**

- Under Decisions, a new item: "One version, taking a slice (user decision, 2026-12-27), replacing 'Add, don't replace' for these functions: `File::read_line`, `Builder::over`, `from_utf16`, `from_utf16_length` and `from_utf32` take a `Slice`, and their `_slice` versions are removed. Code that calls the old forms stops compiling, which the user accepted."
- In the item "Add, don't replace", add "(replaced on 2026-12-27 for five functions, below)".
- Under Plan choices, "From plan `std-slice-parameters`, not the user's and open to change": no alias for the old names; `FileWriter::make` and `over` both stay, since `make` also takes no buffer, `(file, nullptr, 0)`; the checks and their build modes are unchanged; `Builder::over(local, sizeof local)` passes `cove check` and fails in the C compiler.
- In the plan choice of `std-slice-apis` about names, take out the five `_slice` names. In the summary on line 3, "which adds slice versions beside them and replaces none" becomes "which added slice versions beside them; five functions take a slice alone since 2026-12-27". The same words are in `.agents/ssot/README.md:68`.

**The other notes** say what is true now, in the same places: `std-io.md:15` (`read_line(buffer, size_t size)` and `read_line_slice`), `writers.md:11` (`Builder::over(buffer, size, alloc)` and `over_slice`), `std-simdutf.md:11` (`4 * n` and the three `_slice` names).

---

## Potential Challenges

- **`Builder::over`'s second argument changes meaning.** `over(x, sizeof x)` is reported only by the C compiler, so build, do not only check, after changing callers.
- **`string_test.cove` holds its own line numbers as text**, in the tests of aborting subscripts near line 570 to 610. A trial that added one import there failed 12 tests.
- **The book differs between `main` and `feature/container-indexing`.** Start from a `feature/container-indexing` that contains `main`'s merge `9aa418a64`; if it does not, stop and report.
- **Later plans.** `pointer-subscript-notes` changes only `src/` and touches none of these lines. `std-release-checks` changes `bitset`, `heap`, `sort` and `slice`, and shares only `docs/api/`, which is generated again. The follow-up for `Builder::commit` and `String::set_len` edits other functions of `string.cove`; `from_utf16_length`'s example calls `set_len` correctly and keeps working.

---

## Critical Files

- [lib/std/list.cove](../lib/std/list.cove), `List::extend`: the precedent, a function that takes a slice alone.
- [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md): what converts to a slice.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md): the layout of doc comments, which `make test` checks.
- [plans/implemented/std-slice-apis.md](implemented/std-slice-apis.md): the plan that added the `_slice` versions.

---

## Non-Goals

- **Every other function of std that takes a pointer and a length**, std::sort's and `read_bytes` among them. A survey in `research/` covers them.
- **`FileWriter::make`**, which stays beside `over`, since it also takes no buffer.
- **`p[:n]` on a pointer, or any other language change.**
- **Checking `read_line`'s length in release builds.** The check stays a debug `assert`.

---

## Notes

[^trial]: Built in a worktree of `main` at `9aa418a64` and discarded. `lib/`: 59 lines added, 221 removed; of code, 12 added, 26 removed. The tests of `io_test`, `string_test`, `fmt_test` and the simdutf project passed in debug, with the release cove of `feature/container-indexing`. So did the doc comment examples that call the five functions, with ASan and UBSan. `cove fmt --check --libraries` had no change.

[^asm]: Two programs, the same but for the calls, one against today's `lib/` and one against the trial's, built by `cove build --release` (`-O2` and link-time optimization, clang 20, x86-64). Each had six functions kept out of line: `read_line`, `Builder::over` with two appends, and the three simdutf calls, each once on an array on the stack and once on a pointer with a size known at run time. `objdump` of the linked programs gave the same instructions for all six, compared as text with addresses removed: 18, 19, 61, 70, 47 and 45 lines. No time was measured, and no other processor was tried.

[^two-args]: The one call of `over` with two arguments was the old example of `Builder::over`, on a pointer, which this plan replaces.

---

## Implementation Notes

- **`Builder::over(local, sizeof local)` is an error of Cove.** The plan says that `cove check` passes it and that only the C compiler reports it. The branch starts from one that makes an integer passed for a pointer an error, so `cove check` reports the argument itself. `.agents/ssot/array-slices.md` says that, not what the plan's Documentation Impact words. `Builder::over(local, 0)` still compiles, as the plan says.
- **Four more calls of `over_slice` in `string_test.cove`** came with the checks of `commit` and `set_len`, below this branch. They changed name on their lines, so the line numbers that the file holds as text stay right.
- **The example of `from_utf16_length`** has wider space before its first comment than the plan's text implies, since `cove fmt` aligns the comments of neighbouring lines.
- **The rationale's paragraph** says that std::sort's functions stand beside methods of `Slice` that call them, and names the functions with one form and those with two, in place of the plan's outline.
