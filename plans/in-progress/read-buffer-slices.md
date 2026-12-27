---
depends-on: [bytes-as-str]
---

# Buffers to Read Into as Slices — Implementation Plan

## Overview

The functions of std that fill a caller's buffer take a slice where they took a pointer and a size. An array then brings its own length: `file.read_bytes(block)` in place of `file.read_bytes(block, sizeof(block))`. A new function in `std::string`, `room_of`, gives the memory of any array as a `Slice<char>`.

| Place | Before | After |
|---|---|---|
| [io.cove:877](../lib/std/io.cove#L877) | `Fd::read_bytes(void *buffer, size_t size)` | `Fd::read_bytes(Slice<char> buffer)` |
| [io.cove:937](../lib/std/io.cove#L937) | `Fd::read_some(void *buffer, size_t size)` | `Fd::read_some(Slice<char> buffer)` |
| [io.cove:1714](../lib/std/io.cove#L1714) | `File::read_bytes(void *buffer, size_t size)` | `File::read_bytes(Slice<char> buffer)` |
| [io.cove:1751](../lib/std/io.cove#L1751) | `File::read_exact(void *buffer, size_t size)` | `File::read_exact<T>(Slice<T> buffer)` |
| [net.cove:1433](../lib/std/net.cove#L1433) | `UdpSocket::receive_from(void *buffer, size_t size)` | `UdpSocket::receive_from(Slice<char> buffer)` |
| [random.cove:328](../lib/std/random.cove#L328) | `Rng::fill(void *dest, size_t len)` | `Rng::fill<T>(Slice<T> items)` |
| [random.cove:434](../lib/std/random.cove#L434) | `fill_entropy(void *dest, size_t len)` | `fill_entropy<T>(Slice<T> items)` |

`TcpStream` and `UdpSocket` get `read_bytes` and `read_some` from `Fd`, so they change with it. The change also ends a small bug: `File::read_bytes` and `read_exact` of no bytes pass a null pointer to C's `fread`.

The change is in `lib/`, its tests, `bench/` and the documents. It rests on group 3 of [research/std-slice-parameters.md](../research/std-slice-parameters.md).

**Budget (hard), net growth, lines added minus lines removed.** `lib/`: at most **+15** code lines (the trial: +11) and at most **+100** lines with comments and blank lines (the trial: +85). `src/`: **0**. `docs/api/` is generated and not counted. If a limit is missed, stop and report.[^trial]

Line numbers are those of `feature/bytes-as-str` at `0b4fa0a87`. Search by name if they have moved.

---

## Architecture Decisions

### One version, taking a slice

The user approved this on 2026-12-27. The precedent is `File::read_line(Slice<char> buffer)` ([io.cove](../lib/std/io.cove), above `read_bytes`), and for a buffer of any element type `Rng::shuffle<T>(Slice<T> items)` ([random.cove](../lib/std/random.cove)). No alias and no old form stays, as in plans `std-slice-parameters` and `bytes-as-str`. The remaining decisions are choices of this plan.

### `Slice<char>` where fewer bytes may come, `Slice<T>` where all of it is filled

- `read_bytes`, `read_some` and `receive_from` return how many **bytes** came. That number can end inside an element, so the slice's elements are bytes. The number is then a valid bound: `buffer[:n]`.
- `read_exact`, `fill` and `fill_entropy` write every byte or report a failure. No count comes back, so they take elements of any type.

Results, partial results and error codes do not change.

### What a caller writes

| The caller has | Old call | New call |
|---|---|---|
| a `char` array | `f.read_bytes(b, sizeof b)` | `f.read_bytes(b)` |
| a part of it | `f.read_bytes(b, 3)` | `f.read_bytes(b[:3])` |
| the rest of it, after `n` bytes | `f.read_bytes(b + n, sizeof b - n)` | `f.read_bytes(b[n:])` |
| a `char` pointer and a size | `f.read_bytes(p, n)` | `f.read_bytes((Slice<char>){ p, n })` |
| a `uint8_t` array, or any other | `f.read_bytes(raw, sizeof raw)` | `f.read_bytes(room_of(raw))` |
| an array to fill whole | `f.read_exact(numbers, sizeof numbers)` | `f.read_exact(numbers)` |
| a list to fill whole | `rng.fill(list.data_mut(), list.len() * sizeof(int))` | `rng.fill(list[:])` |
| one `char` | `fd.read_some(&c, 1)` | `char c[1]; fd.read_some(c)` |
| one object | `f.read_exact(&point, sizeof point)` | `f.read_exact((Slice<Point>){ &point, 1 })` |
| nothing | `rng.fill(nullptr, 0)` | `rng.fill((Slice<uint8_t>){})` |

`x[a:b]` needs `import std::slice;`, and a written `Slice` needs `import std::slice { Slice };`.

### `room_of` for a buffer that is not of `char`

A slice of one element type converts to no slice of another. So `uint8_t raw[64]` cannot be passed to `read_bytes`. The only way without a helper is `(Slice<char>){ (char *)raw, sizeof raw }`, a length by hand again. `room_of(raw)` replaces it, on any array or slice.[^room]

`room_of<T>(Slice<T> items)` stands directly after `bytes_of` in [string.cove:233](../lib/std/string.cove#L233). The two are a pair: `bytes_of` gives the bytes to write out, `room_of` the room to read into.

It assigns `items.data` to a `void *` and casts nothing. With a cast, `room_of(table)` of a `const` array would compile and let a read write into it. Without one, Cove reports it.

### Which element types are right

The three functions that take `Slice<T>`, and `room_of`, write whatever bytes come. Not every type takes any bytes as a value. The compiler does not check this, as it did not with `void *`, so the doc comments say it:

| `T` | Right to fill? |
|---|---|
| an integer, `char`, a `float` or a `double` | yes |
| a struct of those | yes; its padding is written too |
| `bool` | no: only the bytes 0 and 1 are a `bool`, and C leaves reading another undefined |
| a pointer, or a struct that holds one | no: a pointer from a file or from random bytes points to nothing |

Reading back what `bytes_of` wrote from the same type is right for `bool` as well.

A trait bound that admits only the right types was not chosen. It would need an impl for every struct a program reads.

### The bodies move behind the generic functions

`fill<T>` and `fill_entropy<T>` are `inline` and call today's functions, renamed `Rng::_fill_bytes(void *dest, size_t len)` and `_fill_entropy_bytes(void *dest, size_t len)`. So each body is compiled once and not per element type. `read_exact` is one `fread` and needs no such split.

A function `_f` beside `f` is called in its place only when it takes `f`'s parameters and then `file` and `line` (spec 7.4). These two do not.

### Empty slices make no call

`File::read_bytes` and `read_exact` test for an empty slice before `fread`, since its `data` may be null and C23 7.1.4 does not allow null there. `File::write` has the same test. For an array the C compiler removes the test. The other functions already accept an empty buffer.

`read_exact` keeps calling `fread(data, 1, size)` and not `fread(data, sizeof(T), len)`. C leaves the value of a partly read element open in the second form, while the doc comment promises the bytes read so far.

### No measurable cost

In a release build, `File::read_exact`, `File::read_bytes`, `Fd::read_some`, `Fd::read_bytes` and `Rng::fill` on arrays compile to the same instructions as before.[^timing]

### What the old calls report

Every old call is an error, since each loses a parameter. None changes its meaning in silence. No compiler change is part of this plan.

| Call | What the user sees |
|---|---|
| `f.read_bytes(b, sizeof b)`, and the same for the other functions | `'read_bytes' takes 1 argument, but 2 were given` |
| `f.read_bytes(p)`, `p` a pointer | a pointer has no length; write `(Slice<char>){ p, n }` |
| `f.read_bytes(raw)`, `raw` a `uint8_t` array | an array converts only to a slice of its own element type |
| `f.read_exact(&one)` | `cannot infer type parameter 'T' of 'read_exact'` |
| `rng.fill(table)`, `table` a `const` array | `'Rng::fill<const int>' cannot be copied: it converts a 'const int *' to a 'void *', which discards its qualifiers`, at the call |

One use has no direct replacement. A struct declared inside a function cannot be a type argument (spec 8.3), so `f.read_exact((Slice<Point>){ &p, 1 })` is an error for such a `Point`. Cove's message says why. Declare the struct at file scope.

---

## Public API

```cove
// std::string
inline Slice<char> room_of<T>(Slice<T> items);

// std::io, impl Fd
(size_t, Error) read_bytes(Slice<char> buffer) const;
(size_t, Error) read_some(Slice<char> buffer) const;

// std::io, impl FILE
inline (size_t, Error) read_bytes(Slice<char> buffer);
inline Error read_exact<T>(Slice<T> buffer);

// std::net, impl UdpSocket
(size_t, Address, Error) receive_from(Slice<char> buffer) const;

// std::random, impl Rng
inline void fill<T>(Slice<T> items);
void _fill_bytes(void *dest, size_t len);

// std::random
inline Error fill_entropy<T>(Slice<T> items);
Error _fill_entropy_bytes(void *dest, size_t len);
```

---

## Implementation

`room_of`, with its doc comment:

```cove
/**
 * The memory of an array's or a slice's elements as a `Slice<char>`: what a function that reads bytes into a buffer
 * takes. What is written through it changes the elements.
 *
 * The bytes follow the target's byte order. Read only into a type for which any bytes are a value, such as an integer
 * or a struct of integers, or what `bytes_of` gave of the same type.
 *
 * Type parameters:
 * - `T`: an element.
 *
 * Parameters:
 * - `items`: the elements; one object `x` is `(Slice<T>){ &x, 1 }`.
 *
 * Returns:
 * - `Slice<char>`: the `items.len * sizeof(T)` bytes at `items.data`, whose `data` is null when that of `items` is.
 *
 * Cost:
 * A multiply by the element's size, a constant.
 *
 * Example:
 * ```cove
 * import std::types { size_t, uint8_t };
 * import std::io;
 * import std::libc::assert;
 * import std::string { room_of };
 *
 * io::File *file, io::Error e = io::temp_file();
 * assert(!e.failed());
 * defer (void)file.close();    // which removes it
 * file.write("\x01\x02\x03");
 * file.rewind();
 *
 * uint8_t packet[64];
 * size_t n, io::Error read = file.read_bytes(room_of(packet));
 * assert(!read.failed());
 * assert(n == 3 && packet[2] == 3);
 * ```
 */
inline Slice<char> room_of<T>(Slice<T> items) {
    void *room = items.data;    // no cast, which would drop the `const` of a slice that is only for reading

    return (Slice<char>){ room, items.len * sizeof(T) };
}
```

The two methods of `File`:

```cove
inline (size_t, Error) read_bytes(Slice<char> buffer) {
    // An empty slice may hold a null pointer, which C23 7.1.4 does not allow fread.
    size_t count = buffer.len == 0 ? 0 : fread(buffer.data, 1, buffer.len, self);

    return count, count < buffer.len && ferror(self) ? error::from_errno() : (Error){};
}

inline Error read_exact<T>(Slice<T> buffer) {
    size_t size = buffer.len * sizeof(T);

    // An empty slice may hold a null pointer, which C23 7.1.4 does not allow fread.
    if (size == 0 || fread(buffer.data, 1, size, self) == size) {
        return (Error){};
    }

    return ferror(self) ? error::from_errno() : (Error){ error::END_OF_FILE, error::STD };
}
```

The generic functions of `random.cove`:

```cove
inline void fill<T>(Slice<T> items) {
    self._fill_bytes(items.data, items.len * sizeof(T));
}

inline Error fill_entropy<T>(Slice<T> items) {
    return _fill_entropy_bytes(items.data, items.len * sizeof(T));
}
```

---

## Ordered Implementation Steps

Run only the targeted checks named here. Start with `make PROFILE=release`. Steps 1 and 2 each end with `make PROFILE=release api-docs` and a commit that holds `docs/api/`.

1. **The bug's test, first.** Add `reading_into_an_empty_slice_makes_no_call` to `tests/std/source/io_test.cove`, written for today's signatures: mock `cio::fread` with a function that fails the test, then call `file.read_bytes(nullptr, 0)` and `file.read_exact(nullptr, 0)`. Watch it fail with `check failed`. Step 2 changes its calls to empty slices and makes it pass. Do not commit it on its own.
2. **The functions and their callers** (first commit).
    1. **`lib/std/string.cove`.** Add `room_of`. In `bytes_of`'s example, `file.read_exact(back, sizeof(back))` becomes `file.read_exact(back)`.
    2. **`lib/std/io.cove`.** Change the four methods. In `Fd::read_bytes`, drop the local `bytes` and use `buffer.data` and `buffer.len`. Doc comments:
        - the parameter `size` goes; `buffer` becomes "where the bytes go; an empty slice makes no call" (`File::read_bytes`: "reads nothing");
        - "`size`" elsewhere becomes "`buffer.len`", and "for `size` 0" "for an empty `buffer`";
        - `read_exact` gains `Type parameters:`, the sentence on element types from the table above, and "One object `x` is `(Slice<T>){ &x, 1 }`";
        - the examples lose their sizes.
    3. **`lib/std/net.cove`.** Change `receive_from`: `.iov_base = buffer.data, .iov_len = buffer.len`. Two examples read one `char`: they declare `char byte[1];` and pass `byte`.
    4. **`lib/std/random.cove`.** Rename the two bodies and add the generic functions. The public doc comments stay with the public functions; the `_` functions get short ones. In `Type parameters:`, say: "`T`: an element, for which any bytes are a value, such as an integer: not a `bool` or a pointer." `from_entropy` calls `fill_entropy(r._s)`.
    5. **`lib/std/fs.cove`.** Import `std::slice { Slice }`. `read_rest` calls `fd.read_bytes(probe)` and `fd.read_bytes((Slice<char>){ text.data_mut() + len, room })`.
    6. **`lib/std/hash.cove`,** the example of `SipKey`: `random::fill_entropy((Slice<hash::SipKey>){ &key, 1 })`, with `import std::slice { Slice };` added to the example.
    7. **Tests and `bench/`**, as `## Files to Create / Modify / Delete` lists them, and the other tests of `## Expected Behaviour`. `io_test.cove` imports `room_of` on its line of `std::string`. The test struct `Point` stands at file scope. `bench/compare/source/io_test.cove` imports `std::slice { Slice }`.
    8. The program in `docs/std/net.md` that `make test` compiles changes in this commit too, at line 63: `server.read_some(line)`.
    9. Check: `git grep -nE '(read_bytes|read_some|read_exact|receive_from|fill_entropy|\.fill)\([^()]*, *sizeof' -- lib tests bench` finds nothing.
3. **Documents**, as `## Documentation Impact` lists them. Second commit.
4. **`.agents/ssot/`**, as listed there. Third commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/string.cove`, `lib/std/io.cove`, `lib/std/net.cove`, `lib/std/fs.cove`, `lib/std/hash.cove`, `lib/std/random.cove` |
| Modify | `tests/std/source/`: `io_test.cove`, `net_test.cove`, `random_test.cove`, `string_test.cove` |
| Modify | `tests/diagnostics/std_io_must_use/main.cove` (`expected.txt` stays), `tests/project/test_transparent_unions.sh` |
| Modify | `bench/compare/source/io_test.cove`, `bench/compare/source/random_test.cove` |
| Regenerate | `docs/api/` |
| Modify | the documents and `.agents/ssot/` files of `## Documentation Impact` |

About 84 calls and mentions change: 30 in `lib/` (26 of them in doc examples), 42 in `tests/`, 2 in `bench/` and 10 in `docs/`. The book, the tour and `tests/run/` have none.

---

## Expected Behaviour

**The bug:**

| Call | Today | After |
|---|---|---|
| `file.read_bytes` and `file.read_exact` of no bytes, with a null pointer | call `fread` with null, which C23 7.1.4 does not allow; glibc accepts it | no call of `fread`; 0 bytes and success |

**Unit tests:**

| Case | Expected |
|---|---|
| `file.read_exact((Slice<long>){})` with `fread` mocked | success, no call |
| `(io::Fd){}.read_bytes((Slice<char>){})` and `.read_some((Slice<char>){})` | 0 and success, not `EBADF`, as no system call is made |
| `read_exact` into one struct, then into `back[1:]` | the elements written with `bytes_of`; `back[0]` unchanged |
| `read_exact` of a `long` with 3 bytes left | `END_OF_FILE` in `error::STD` |
| `file.read_bytes(room_of(words))`, `uint64_t words[2]`, on a file of 12 bytes | 12; the first 12 bytes of `words` are the file's, the last 4 stay 0 |
| `room_of` of `uint32_t words[2]`, of `words[1:]`, of `(Slice<int>){}` | 8 bytes at the array's address; 4; length 0 and null |
| `rng.fill(bytes)` and, from the same state, `rng.fill(words[:2])` | the same 16 bytes; `words[2]` unchanged |
| `rng.fill((Slice<uint8_t>){})`, `random::fill_entropy((Slice<uint8_t>){})` | nothing drawn, no `getrandom`, as tested today with null and 0 |
| every other test of the seven functions | the same results as today |

By hand: the calls of the table under _What the old calls report_, and `room_of` of a `const` array, which is an error that names the conversion of `const int *` to `void *`.

---

## Verification

1. After step 2: `make test ONLY='std* api* fmt/std diagnostics/std_io_must_use gaps/std-io project/test_std_io project/test_transparent_unions project/test_vscode'`. The lines `api*` must be `ok`, not `SKIP`; if they are `SKIP`, run `make simdutf` first.
2. After step 3: `make test ONLY='docs/* site tools'`.
3. `make bench-compare` need not run. Copy `bench/compare`, delete `math_test.cove` and `text_test.cove` from the copy, as they need `cglm` and `simdutf`, and run `cove check --tests` there: no error.
4. The size of `lib/` against the budget: `git diff --numstat <base> -- lib` for all lines. For code lines, count the added and removed lines that are neither blank nor part of a comment.

---

## Documentation Impact

| File | Change |
|---|---|
| [docs/std/README.md:119](../docs/std/README.md#L119) | "A buffer of bytes to read into stays `void *` and a size." → a buffer to read bytes into is a `Slice<char>`, from `room_of` for an array of another type |
| [docs/std/io.md](../docs/std/io.md) | The table of `Fd` (237, 238): `fd.read_bytes(buffer)` "reads until `buffer` is full or the end", `fd.read_some(buffer)`; 242 to 244, "`size` bytes". A paragraph on buffers beside the one on bytes to write: an array as it is, `b[:n]`, `room_of(raw)`, `(Slice<char>){ p, n }`; `read_exact` fills elements of any type, and which types are right |
| [docs/std/net.md](../docs/std/net.md) | 63 (example), 194, 195, 220, 222 |
| [docs/std/random.md:66](../docs/std/random.md#L66), [82](../docs/std/random.md#L82) | `rng.fill(items)` and `random::fill_entropy(items)`, which fill an array of any type; not of `bool` or pointers |
| [docs/std/slice.md:114](../docs/std/slice.md#L114) | the reads take a `Slice<char>`, which `room_of(slice)` gives |
| [docs/std/string.md:13](../docs/std/string.md#L13) | `room_of` beside `bytes_of` |
| [docs/rationale/arrays-as-slices.md:57](../docs/rationale/arrays-as-slices.md#L57) | "Functions that work on the bytes of any type take `const void *` or `void *` and a size." → bytes to write are a `Str`, a buffer to read into is a `Slice<char>`, and `bytes_of` and `room_of` give them for an array of any type. Say why no slice converts to a slice of another type by itself: the length would change its meaning |
| [docs/from-c/files-processes-and-networking.md](../docs/from-c/files-processes-and-networking.md) | 59: `random::fill_entropy(buf)`. A new row after 20: `fread(a, sizeof a[0], n, f) == n` → `f.read_exact(a[:n])`; and `fread(buf, 1, sizeof buf, f)` → `f.read_bytes(buf)` |

The spec, the README, the tour, the book, `docs/conventions/`, `docs/performance/` and `editors/` name none of the old forms and need no change. `research/` stays as written.

**`.agents/ssot/`:**

- [array-slices.md](../.agents/ssot/array-slices.md), Decisions, after the line on bytes to write: "Buffers to fill are slices (user decision, 2026-12-27, approving group 3 of `research/std-slice-parameters.md`): `read_bytes`, `read_some` and `receive_from` take a `Slice<char>`, and `read_exact`, `Rng::fill` and `fill_entropy` a `Slice<T>`."
- The same file, line 63, on which functions get a slice version: "none when they are the bytes of any object" no longer holds for the public functions. Add "Since plan `read-buffer-slices`, buffers to fill are slices too (Decisions)". Its summary line 3 and the index line in `README.md` count "five functions and std::sort's nine": add these seven.
- The same file, Plan choices, "From plan `read-buffer-slices`, not the user's and open to change": `room_of` in `std::string`, without a cast; no bound on `T`, a sentence in the doc comments instead; `read_exact` reads by bytes; the `_fill_bytes` split; no alias.
- [random.md](../.agents/ssot/random.md): `fill` and `fill_entropy` take a `Slice<T>`.

---

## Potential Challenges

- **`random_test.cove` mocks `getrandom`.** The mocks keep working, since the call is still in std::random's own function.
- **`io_test.cove` and `string_test.cove` hold their own line numbers as text.** Add new tests at the end, and add imports to lines that exist.
- **`from_entropy` stands above `fill_entropy`.** Order does not matter in Cove.
- **Plan `output-buffer-slices`** comes next and changes other functions of `net.cove`.

---

## Critical Files

- [lib/std/io.cove](../lib/std/io.cove), `File::read_line` and `File::write`: the precedents for the slice and for the empty test.
- [lib/std/string.cove:233](../lib/std/string.cove#L233), `bytes_of`: the one to mirror.
- [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md): what converts to a slice.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).
- [plans/implemented/bytes-as-str.md](implemented/bytes-as-str.md): the same change for bytes going out.

---

## Non-Goals

- **`read_exact` on `Fd` and `TcpStream`.** They have none today.
- **Buffers of a fixed least size**, such as `format_int`'s: plan `output-buffer-slices`.
- **The `out` of simdutf's functions**, which has no size at all.
- **A conversion between slices of different element types** in the language.
- **Better notes for the old calls.** That is a change of the compiler.

---

## Notes

[^trial]: Every change of step 2 was made in a copy of `0b4fa0a87` and discarded. `lib/`: 157 lines added, 72 removed; of
    code, 31 added and 20 removed. With the changed tests, std's 860 tests passed in debug, and 842 with 18 skipped in
    release. With plan `output-buffer-slices` on top, all 867 passed under UBSan, as did the doc examples of the whole
    library and the check of `bench/compare` without the two files that need `cglm` and `simdutf`. AArch64, RISC-V 64 and
    ThreadSanitizer were not run; no target file changes. With the test for an empty slice taken out again,
    `reading_into_an_empty_slice_makes_no_call` failed, so it does see the bug. The documents of step 3 were not written.

[^room]: Nothing in the repository reads into a `uint8_t` array through these functions. Programs that read binary
    protocols will, above all from a `TcpStream`, which has no `read_exact`. The report proposed the helper for that case.
    Making `read_bytes` generic was considered. Its result counts bytes, so for a `uint32_t` array `buffer[:n]` would then
    be a wrong part. Accepting any slice where a `Slice<char>` is wanted would need a change of the language.

[^timing]: One program against each `lib/`, release profile (`-O2`, link-time optimization), clang 20, Ryzen 9 7900 under
    WSL2. Each caller was kept out of line, and `objdump`'s output was compared with addresses removed. The times, each
    the lowest of five runs pinned to one core, before and after: `read_exact` of 8 bytes from `/dev/zero` 7.16 and
    7.39 ns, `File::read_bytes` of 8 bytes 7.19 and 7.39 ns, `Rng::fill` of 8 bytes 1.23 and 1.42 ns and of 256 bytes
    20.82 and 20.82 ns, `Fd::read_some` of 64 bytes 413.4 and 413.2 ns. The callers' instructions are the same, so the
    differences come from where the code lies. The load average was about 6 on 24 threads.
