# std::string

[The standard library](README.md)

`std::string` is byte strings, conventionally UTF-8, as in Go. `Str` is a view of bytes it does not own, and `String`
owns its bytes, is always null-terminated, and keeps up to `INLINE_CAPACITY` bytes (22 on 64-bit targets) inside the
struct, so a short `String` allocates nothing. A longer one takes a block from an allocator of [std::mem](mem.md):
`mem::heap`, unless `String::make` names another. A growth that fails returns an `Error` of [std::error](error.md).
[`Builder`](#builder) builds text by appending: it keeps its first failure, so its appends return nothing and the
failure is read once at the end. [`Writer`](#writer) is the interface bytes are written through, which a builder,
[`io::FileWriter`](io.md#buffered-writes-filewriter) and a type of your own share. [std::io](io.md)'s writes take a
`Str`, and its `read_line` returns one. A C string becomes a view with `p.to_str()`, on any `char *` or
`const char *`, such as `argv[1].to_str()`.
`import std::string;` gives these names as `string::name`. It passes on `size_t`, unqualified and as `string::size_t`,
and `std::error`'s `Error`, as `string::Error`, through `import std::error { Error };` and the export list
`export { size_t, Error };` (spec 2.2).
`std::text` ([text.md](text.md)) works on `Str`.

```cove
// words.cove
import std::io;
import std::string { Str, Builder };

int main() {
    Str rest = "alpha,beta,gamma";
    Builder line = {};

    while (rest.len > 0) {
        Str word, Str after, _ = rest.cut(",");
        line.append(word);
        line.append_byte(' ');
        rest = after;
    }

    // One check for every append: after a failure, the others did nothing.
    if (line.error().failed()) {
        line.free();

        return 1;
    }

    io::printf("%s(%zu bytes)\n", line.data(), line.len());
    line.free();

    return 0;
}
```

| Name | What it is |
| --- | --- |
| `Str` | a view: `data` points to `len` bytes, never assumed null-terminated; both fields are public; `data` may be null when `len` is 0 |
| `String` | an owning byte string, null-terminated, 32 bytes on 64-bit targets: an allocator and three words; a zero-initialized `String` is empty and allocates from `mem::heap` |
| `Builder` | text built by appending, which keeps its first failure, 40 bytes on 64-bit targets; a zero-initialized `Builder` is empty and allocates from `mem::heap` ([below](#builder)) |
| `Writer` | a destination for bytes: `context` and `functions`, a `const WriterFunctions *` ([below](#writer)) |
| `WriterFunctions` | a writer's table: `write(context, data, len)`, which returns an `Error` |
| `INLINE_CAPACITY` | the bytes a `String` keeps inline: `3 * sizeof(size_t) - 2`, 22 on 64-bit targets |
| `NOT_FOUND` | what a search returns when it finds nothing: `SIZE_MAX` |
| `size_t` | `stddef.h`'s own, passed on |
| `Error` | `std::error`'s `Error`, passed on: the result of every growth |

Every function and method of `Str` and `String` but `find`, `rfind`, `reserve` and `append_growing` is written `inline`,
a hint (spec 7.5): what to inline is the C compiler's choice. The costs are the work of each one's body.

| Function | Does | Cost |
| --- | --- | --- |
| `view(text)` | the view of the C string `text`, `(Str){ text, strlen(text) }`, for C strings; a literal converts by itself | `strlen`, folded to a constant for a literal at `-O1` and above |
| `p.to_str()` | on a `char *` or `const char *` that is not null: the same view as `view(p)`, written as a method | `strlen` |

Methods of `Str`:

| Method | Does | Cost |
| --- | --- | --- |
| `as_str()` | the view itself | a copy of two words |
| `equals(t)` | same length and same bytes | a length compare, then `memcmp` when the length is not 0 |
| `compare(t)` | negative, 0 or positive, in byte order, a prefix first | `memcmp` of the shorter length, when it is not 0 |
| `slice(start, end)` | bytes `start` to `end`; needs `start <= end <= len`, unchecked | an add and a subtract |
| `starts_with(p)`, `ends_with(p)` | prefix or suffix test | a compare, then `memcmp` when `p` is not empty |
| `find_byte(c)` | index of the first `c`, or `NOT_FOUND` | a test of the length, then `memchr` |
| `rfind_byte(c)` | index of the last `c`, or `NOT_FOUND` | a test of the length, then the C library's `memrchr` |
| `find(needle)` | index of the first match, or `NOT_FOUND`; an empty needle is found at 0 | `memchr` for the first byte, then for the rarest byte of a rarest pair, by memchr's ranks, while its candidates are far apart; then 64 starts a step on the pair, in AVX2 when the processor has it, else portable vectors, on x86-64 a test of its features, which the runtime library reads once at startup, per pair search unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`, which make it the kernel the flags enable; a word compare at each candidate; worst case `len * needle.len` |
| `rfind(needle)` | index of the last match, or `NOT_FOUND`; an empty needle is found at `len` | `find`'s, from the end: `memrchr` for the last byte, then for the rarest byte of the rarest pair while its candidates are far apart, counted from the end; then 64 starts a step on the pair from the end, chosen as `find`'s is; worst case `len * needle.len` |
| `find_any(bytes)` | index of the first byte equal to any byte of `bytes`, or `NOT_FOUND`; an empty `bytes` finds nothing, one byte is `find_byte` | on x86-64, below 32 bytes of text and up to 16 bytes of set, SSE4.2's `pcmpestri` (texts of 16 to 31 bytes only from 4 bytes of set); otherwise up to 3 bytes compared one by one and more by nibble tables built per call, 16 to 128 bytes a step, with AVX2; each chosen by the flags, or asked of the processor where they leave it open, unless the build defines `COVE_STD_NO_RUNTIME_SIMD`; else portable vectors for up to 3 bytes and a byte loop over a bitmap |
| `contains(needle)` | `find(needle) != NOT_FOUND` | `find` |
| `cut(sep)` | before, after, found: `Str key, Str value, bool found = line.cut("=");` | `find` |

`find` searches through the leaf `std::string::search`, which takes a pointer and a length. Its first candidate tests the
needle's first and last bytes; after that, `memchr` skips on the rarer byte of the pair memchr's rank table rates
rarest in typical text, ported from the Rust crate `memchr`, until candidates come closer than 512 bytes apart on
average, when the pair search takes the rest, 64 starts a step. On x86-64 that search runs in AVX2 when the processor
has it, asked per call unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`
([Instruction sets](../build.md#instruction-sets)); elsewhere, and below AVX2, it is `std::string::search::portable`'s
16-byte vectors, which any target may import itself. `rfind` is the same search from the end, through the leaf's
`rfind_pair`, and `find_any` is the leaf's `find_any`.

`<`, `<=`, `>` and `>=` on two `Str` values order them as `compare` does, through `impl ops::Ord for Str`
([std::ops](ops.md)), so `sort::sort<Str>` sorts views ([std::sort](sort.md)); `==` and `!=` compare bytes as `equals`
does, through `impl ops::Eq` for `Str` and for `String`, so both can key a [map](map.md). `<` orders two `String`s too,
through `impl ops::Ord for String`, so `sort::sort<String>` sorts them as their views sort.

Methods of `String`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `String::make(alloc)` | an empty `String` that allocates from `alloc`; null means `mem::heap` | a copy; a 32-byte store | must use |
| `String::from(text, alloc)` | a `String` holding a copy of `text`, and an `Error`: inline up to 22 bytes, else from `alloc`, exactly `text.len + 1` bytes; on `OUT_OF_MEMORY` an empty `String` that holds no block | a compare, then `memcpy` and the terminator; past 22 bytes `reserve` first | must use |
| `a.compare(&b)` | negative, 0 or positive as `a` orders before, with or after `b` by bytes, a prefix first, as `Str`'s `compare`; what `<` calls | each string's pointer and length picked by masks, not a branch, then 8 bytes a step as byte-swapped words | must use |
| `len()`, `capacity()` | bytes in use; bytes held before it must grow | a test of bit 0 of `_alloc` and a read | must use |
| `data()` | the bytes, null-terminated, read-only (`const char *`) | a test of bit 0 of `_alloc`, and a read once on the heap | must use |
| `data_mut()` | the bytes, writable (`char *`), for C functions that fill them, then `set_len` | as `data()` | must use |
| `as_str()` | a view of the bytes in use | as `data()` and `len()` | must use |
| `reserve(n)` | capacity at least `n`; an `Error` and no change on failure | a call, a test of bit 0 of `_alloc` and a compare if it fits; else also a call of `list::grow`: the allocator's `allocate` of `n + 1` bytes and a copy of the inline bytes when leaving inline, or its `resize` to `n + 1` bytes | must use |
| `set_len(n)` | sets the length to `n <= capacity()`, unchecked, and writes the terminator | two tests of bit 0 of `_alloc`, one of them in `data_mut()`, and two stores | |
| `append(t)` | appends `t`; an `Error` and no change on failure | a test of `t`'s length, a test of bit 0 of `_alloc`, a compare with the room left, a store of the terminator, `memcpy` and a store of the length; when full, a call of `append_growing` | must use |
| `append_growing(t)` | `append`'s growth path, public only because `append` is `inline` (spec 7.5): grows, then appends `t`, an `Error` and no change on failure, never with an empty `t`; call `append` instead | a call; the tests of `len()` and `capacity()`, `reserve` of the larger of the needed length and twice the capacity, rounded up (below), then `memcpy` and two stores | must use |
| `append_byte(c)` | `append` of one byte | a test of bit 0 of `_alloc`, a compare with the capacity and three stores; when full, `append` | must use |
| `clear()` | `set_len(0)`, keeping the capacity | as `set_len` | |
| `free()` | gives the block back to its allocator, if on the heap, and leaves the `String` empty with the same allocator | a test; the allocator's `free` when on the heap, then a 32-byte store | |

- A failed allocation returns `(Error){ error::OUT_OF_MEMORY, error::STD }` and leaves the `String` as it was. The
  result is must-use (spec 6.1), so ignoring it warns, and `-Werror` makes that an error. Nothing aborts. `reserve`
  also fails for a capacity of `PTRDIFF_MAX` or more. `std::string` passes on `Error`, so `.failed()` needs no other
  import; the codes and `error::message` need `import std::error;`.
- A `String` keeps the `const Allocator *` it was made with and calls it only to grow and in `free()`, with alignment 1;
  the allocator must outlive it. `free()` keeps the allocator, so the `String` can be reused with it. From an arena of
  `std::mem::arena`, `free()` gives the block back only while it is the arena's latest allocation, and a `String` that
  is the arena's latest allocation grows in place: `String name = String::make(&from_arena);`, with
  `Allocator from_arena = arena.allocator();`. Since `append` doubles, it can fail near the reservation's end where a
  smaller `reserve` would still fit.
- `data` may be null when `len` is 0, as in a zero-initialized `Str` (`{}`), a zeroed struct or the key of the `Entry`
  a failed `remove` returns. Every function and method of std that takes a `Str` accepts it as the empty view, equal
  to `""`. Each one tests a length before it passes `data` to `memcmp`, `memchr` or `memcpy`, which need non-null
  pointers even for 0 bytes.
- Every method of `Str`, and `len()`, `capacity()`, `data()` and `as_str()` of `String`, is const (spec 3.1), so it
  works on a `const Str` or a `const String`. `data_mut()` is not, since it returns a `char *` through which the bytes
  can change, nor are the methods that change the `String` ([the rules](README.md#rules-for-every-module)).
- The first word, `_alloc`, holds the allocator pointer as a `uintptr_t`, with bit 0 set once the bytes are on the
  heap; the other three hold the bytes inline, with the length in `_tag`, the last byte, or `_ptr`, `_len` and `_cap`.
  The `_` fields are private by convention: do not touch them.

    | Contents | `_alloc` | Last byte, `_tag` | The three words after `_alloc` |
    | --- | --- | --- | --- |
    | zero-initialized (`String s = {};`) | 0 | 0 | all zero, so byte 0 of `_small` is the terminator |
    | `String::make(&al)`, then `"hi"` appended | `&al` | 2 | `h`, `i`, `\0`, then whatever was there |
    | 22 bytes | the allocator | 22 | the 22 bytes, then `\0` at index 22 |
    | 23 bytes or more, or after `reserve` beyond 22 | the allocator, plus 1 | part of `_cap` | `_ptr`, `_len`, `_cap` |

- A `String` has one owner. Copying the struct copies the block pointer, so only one copy may be changed or freed.
  `free()` leaves the `String` empty, so it can be reused, and a second `free()` does nothing.
- `as_str()`, `data()` and `data_mut()` point into the `String`, into the struct itself while the bytes are inline. `append`,
  `append_growing`, `append_byte`, `reserve`, `free` and copying the struct elsewhere invalidate them, and `set_len`
  and `clear` end views of the bytes past the new length. A view passed to `append` may point into the string only
  within its bytes in use, and only when the append needs no growth: call `s.reserve(2 * s.len())` first, and once
  that succeeds `s.append(s.as_str())` cannot grow.
- `std::string` and `std::libc::string` both bind `string`, so a file that needs both writes
  `import std::libc::string as cstring;`.
- The methods' names are taken on `Str` and `String` in every program that contains `std::string` (spec 3.2), and
  `to_str` on `char *` and `const char *`.
- A literal converts to `Str` where one is wanted ([spec 7.7](../spec.md#77-string-literals-as-str)), with every
  byte, `\0` included, and no `strlen`. `view` is for C strings. `Str s = { "abc" };` is a brace list of `Str`'s
  fields, with length 0; write `Str s = "abc";`.
- 22 bytes inline is what fits beside the allocator in 32 bytes, so a string of 23 to 30 bytes allocates where one of
  30 inline bytes would not: with gcc 13, building strings from three pieces of 1 to 12 bytes, a third of them past 22
  bytes, took 1.7 times as long at `-O2` (1.5 times with LTO) as with 30 inline bytes and no allocator, in
  plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1). A larger
  `String` was measured and not chosen ([rationale](../rationale.md#the-standard-library)).
- `len()`, `capacity()`, `data()`, `data_mut()`, `as_str()`, `set_len()`, `append()` and `append_byte()` test bit 0 of
  `_alloc` with `__builtin_expect`, which hints that the bytes are inline: without the hint, clang made the test a
  conditional move that read the heap fields over inline bytes just written, 1.5 to 4 times slower on short strings in
  plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).
- `append` reads bit 0 once and stores the terminator before `memcpy`, and `append_byte` writes each layout's own
  fields after one test of the bit. A `char` store may change `_alloc` as far as the C compiler knows, so it otherwise
  tests the bit again after each store, and a terminator stored after `memcpy` had its address loaded again after the
  call, which held back the next `append`. With gcc 13 and clang 18 at `-O2`, building a long string from short
  pieces got 1.5 times faster, `append_byte` into a long string 1.8 times, and short appends with clang 1.25 to 1.55
  times, in the research report `string-performance` (2026-11-23, Ryzen 9 7900); no row measured got more than 6%
  slower in plan `string-append`'s measurements (2026-11-24, Ryzen 9 7900).
- When `append` grows, it rounds the capacity up so that the block, with its terminator, is 8 bytes short of a
  multiple of 16 on 64-bit targets: from its inline bytes a `String` grows to 55, then 119, 247 and so on, rather than
  44, 88, 176. glibc's `malloc` gives a request a chunk of a multiple of 16 bytes and keeps 8 of it, so it would give
  a block of 45 bytes room for 56 anyway; the rounding turns those bytes into capacity. Measured with glibc 2.39 in the
  research report `string-performance` (2026-11-23, Ryzen 9 7900), a
  string that grows once takes the same memory, and strings built from pieces take 4 to 9% less. The rounding is a
  constant, not a question to the allocator, so with another allocator it only adds up to 15 bytes. `reserve(n)` stays
  exact.
- `std::string` has no `import c` line of its own: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md). It imports `std::error`, whose `Error` it passes on, `std::mem`, `std::list`, whose `grow`
  `reserve` calls, and its leaf `std::string::search`. On x86-64 that leaf imports `nmmintrin.h`, for `find_any`'s
  `pshufb` and `pcmpestri`, which vector types cannot write; libclang reads it for every program that imports
  `std::string`, so a first `cove check` of a file importing only `std::string` takes 0.59 s with the release `cove`
  instead of 0.31, and 2.9 s instead of 2.0 with the debug one; once the header cache holds it, the check takes the
  same time as before, 0.05 s (measured 2026-12-07, Ryzen 9 7900). `immintrin.h`, nine times the size, made it 2.7 to
  4.8 s.
- `String`'s `compare` reads the first 8 bytes of each string even when it is shorter, so every `String` has at
  least 8 bytes of storage behind it: 23 inline, and every block a `String` holds has more than `INLINE_CAPACITY`
  bytes, which is why `Builder::finish()` copies the text of a smaller block inline. Picking the layout by masks
  rather than by `as_str()`'s branch, which a sort of mixed lengths mispredicts half the time, and comparing words
  rather than calling `memcmp`, made `sort::sort<String>` of 100,000 random strings take 5.25 ms instead of 9.3 to
  10.0, in plan `std-string-additions`'s measurements (2026-12-06, Ryzen 9 7900).

## Builder

A `Builder` builds text in a block that grows, and keeps its first failure: once an append fails, every later one does
nothing, and the code that owns the builder checks `b.error()`, or the `Error` of `b.finish()`, once at the end. Its
appends return nothing, so there is nothing to check after each one, where every `String::append` returns a must-use
`Error`. `finish()` hands the text to a `String`, with no copy of a block the builder owns. `import std::fmt;` adds the
number appends and `printf` ([std::fmt](fmt.md#builders-and-writers)).

Methods of `Builder`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Builder::make(alloc)` | an empty builder that allocates from `alloc`; null means `mem::heap` | inline; a 40-byte store | must use |
| `Builder::over(buffer, size, alloc)` | an empty builder over the `size` bytes at `buffer`, which it fills before it allocates from `alloc`; size 0 is `make(alloc)` | inline; a 40-byte store | must use |
| `len()`, `capacity()` | bytes of text; bytes it may hold before it grows, not counting the terminator's | inline; a read | must use |
| `as_str()` | a view of the text | inline; two reads | must use |
| `data()` | the text, null-terminated: it writes the terminator into the byte kept for it; `""` before any growth | inline; a test and a store | must use |
| `error()` | the first failure, or success | inline; a read | must use |
| `fail(e)` | keeps `e`, unless a failure is kept already: for code that fails while it writes into the builder | inline; a test and a store | |
| `append(t)` | appends `t`, unless a failure is kept | inline; a compare with the room left and a test of the kept failure, `memcpy` and a store of the length; when full, a call of `grow` | |
| `append_byte(c)` | `append` of one byte | inline; the same tests, a store and an increment | |
| `reserve(n)` | capacity at least `n`, allocated exactly when it must grow | a call; a test and a compare; else `list::grow`: the allocator's `resize` to `n + 1` bytes, or `allocate` and a copy out of a caller's buffer | |
| `spare(n)` | room for `n > 0` bytes and a terminator at the end of the text, growing as `append` does; null once a failure is kept | inline; as `append`'s tests | must use |
| `commit(n)` | adds the `n` bytes written in `spare`'s room to the text | inline; an add | |
| `grow(n)` | the growth path of `append`, `append_byte` and `spare`, public only because they are `inline` (spec 7.5); call those instead | a call; `reserve` of the largest of the needed length, twice the capacity and 48, rounded up as `String`'s growth is | must use |
| `clear()` | empties the builder, keeping its block or buffer, and clears the failure | inline; two stores | |
| `free()` | gives back a block the builder owns, never a caller's buffer, and leaves it empty with the same allocator and no failure | inline; a test, the allocator's `free` of an owned block, and a 40-byte store | |
| `finish()` | the text as a `String`, and the failure; the builder is left empty with the same allocator | a call; a block the builder owns of more than 22 bytes becomes the `String`'s, with no copy; a text in a caller's buffer, or in a smaller block, which `reserve` can give, is copied by `String::from`, inline up to 22 bytes | must use |
| `writer()` | this builder behind the `Writer` interface | a call; returns two words | must use |

Each append that does not fit grows the block, as `String::append` grows: to the largest of the needed length, twice
the capacity and 48, rounded up so that the block with its terminator is 8 bytes short of a multiple of 16. A caller's
buffer, from `over`, is filled before anything is allocated, and with [`mem::failing`](mem.md#stdmem), the allocator
that has no memory, it is a fixed buffer that never allocates:

| Builder | Text of 10 bytes | Text of 300 bytes, appended 10 bytes at a time |
| --- | --- | --- |
| `Builder::make(nullptr)` | one `malloc` of 56 bytes | capacity 55, 119, 247, 503: one `malloc` and three `realloc`s |
| `Builder::over(local, 256, nullptr)` | in `local`, no allocation | at 260 bytes, a `malloc` of 520 bytes and a copy of the 250 in `local` |
| `Builder::over(local, 256, &mem::failing)` | in `local` | the append that passes 255 bytes fails with `OUT_OF_MEMORY`, the text before it kept |

How a failure is kept, on `Builder b = Builder::make(&mem::failing);`, whose first growth fails:

| Calls, in order | `b.as_str()` | `b.error()` |
| --- | --- | --- |
| `b.append("ab")` | `""` | `OUT_OF_MEMORY` in `STD` |
| then `b.append_byte('c')` | `""` | the same `Error`: nothing was tried |
| then `b.writer().write("d")` | `""` | the same; the call returns it too |
| then `b.clear()` | `""` | success; the next append fails again |

- An append that fails adds nothing: the text before it stays. `finish()` after a failure frees the block and returns
  an empty `String` with the failure, so a caller that checks only the `Error` leaks nothing. Copying a caller's
  buffer into a `String` can fail with `OUT_OF_MEMORY` too.
- A failed growth keeps `OUT_OF_MEMORY` in `error::STD`, and so does `reserve` of `PTRDIFF_MAX` or more. Nothing
  aborts.
- The text is not null-terminated while it is built: `data()` writes the terminator, into a byte the builder always
  keeps for it, so `data()` never grows, and neither does `finish()`.
- `as_str()` and `data()` point into the block or the caller's buffer, and growth, `finish()` and `free()` invalidate
  them. A view passed to `append` may point into the builder's own text only when the append needs no growth, which
  `reserve` can ensure, as for `String`.
- A builder has one owner: a copy of the struct shares its block. The buffer of `over` must outlive the builder, and
  `free()` never gives it back. `free()` and `finish()` leave a builder made `over` a buffer as `make(alloc)` would.
- `spare(n)` and `commit(n)` let code write straight into the builder: `std::fmt` formats numbers there.
- The fields are private by convention, as `String`'s are: `_ptr`, `_len` and `_cap`, then `_alloc`, the allocator
  with bit 0 set while `_ptr` is its block, then `_error`. Since both types mark the allocator's block with bit 0 and
  free `_cap + 1` bytes with alignment 1, `finish()` stores the builder's four words in the `String`'s heap layout.
- `std::mem::arena`'s `Builder<T>` ([std::mem](mem.md#stdmemarena)) is another type: a vector built at an arena's top.

## Writer

A `Writer` is anything bytes are written to: a context, the writer's own state, and a table of one function,
`write(context, data, len)`, in C's convention for the bytes, which returns an `Error`. It has the shape of
[`Allocator`](mem.md#stdmem), and each sink hands one out from a method, as an arena hands out its allocator.

The contract: a write writes all its bytes or fails. Once one has failed, the writer keeps that `Error`, and each
later write writes nothing and returns it, so code that only holds a `Writer` may test any result to stop early, or
none. The code that owns the sink reads the failure once, from the sink: `b.error()` for a builder,
[`fw.flush()`](io.md#buffered-writes-filewriter) for a file writer, which writes the bytes still waiting first.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `w.write(t)` | writes the bytes of `t`; the writer's first failure, or success | inline; an indirect call | discardable |
| `w.write_byte(c)` | writes one byte, as `write` does | inline; an indirect call | discardable |

`import std::fmt;` adds `write_int`, `write_uint`, `write_double` and `write_float`
([std::fmt](fmt.md#builders-and-writers)). There is no `printf` on a writer: format into a `Builder` you own, then
write `b.as_str()`.

| Sink | Writer from | Failure read from |
| --- | --- | --- |
| a `Builder` | `b.writer()`: each write appends | `b.error()` or `b.finish()` |
| a stream | [`io::FileWriter::make(file, buffer, size)`](io.md#buffered-writes-filewriter), then `fw.writer()`: each write goes into the buffer, flushed by `fw.flush()` | `fw.flush()` |
| a type of your own | its own function and table | where it keeps it |

A test that checks what code writes passes `b.writer()` and compares `b.as_str()`; a writer over
`Builder::make(&mem::failing)` fails at its first byte, for the failure paths. A writer of your own is a function and
a table; it keeps its first failure itself:

```cove
struct Counting {
    size_t bytes;
    Error error;    // stays success: counting never fails
}

static Error counting_write(void *context, [[maybe_unused]] const char *data, size_t len) {
    Counting *c = context;
    c.bytes += len;

    return c.error;
}
```

A table `static const WriterFunctions counting = { counting_write };` and `Writer w = { &count, &counting };` make a
writer of a `Counting count = {};`. `WriterFunctions`' function takes C's pointer and length, so it needs no Cove type
but `Error`; `Writer`'s methods take `Str`.

## Performance

A `String` that stays within 22 bytes calls no allocator, and one allocated once and kept, such as a map's key,
pays for that one allocation. What costs is a fresh `String` for each item of a loop that grows past 22 bytes:
each one allocates, may grow, and is freed. In loops that did nothing else, paths split and joined took 1.4 to 1.7
times as long as the same work written with the fixes below, and log lines built from six pieces 3 to 5 times, and
nothing in the code shows it. A program that also does other work loses a smaller share. The figures in this section
are from `research/string-performance.md` in the Cove repository, measured on 2026-11-23 on a Ryzen 9 7900 with gcc 13,
clang 18 and glibc 2.39.

- **Clear and reuse.** Keep one `String` outside the loop and call `clear()` for each item: it keeps its
  capacity, so after the first items nothing is allocated.
- **Reserve.** When the length is known beforehand, one `reserve(n)` allocates exactly `n + 1` bytes, and the
  appends after it do not grow.
- **A scratch string, copied exactly.** To keep each string you build, build it in one reused scratch `String`,
  then copy it with `String::from(scratch.as_str(), alloc)`: for a million kept strings built from pieces, 20%
  less memory and 1.15 to 1.2 times as fast as building each one in place.
- **Sorting strings.** `sort::sort<String>` of 100,000 strings took 5.25 ms on random ones of 1 to 32 bytes, against
  5.96 for Rust's `sort_unstable` on a `Vec<String>`, and 7.38 against 6.66 on identifiers of 9 to 29 bytes that share
  prefixes; `sort::sort<Str>` of views into the strings' bytes took 4.96 to 5.60, level with Rust's `Vec<&str>` (5.41
  and 5.28), in plan `std-string-additions`'s measurements (2026-12-06, Ryzen 9 7900).
- **An arena.** `String::make(&from_arena)`, with the `Allocator` of a [std::mem](mem.md) arena that is reset after each
  unit of work: an allocation moves a pointer and `free()` gives back only the latest block. No string may be used after
  the reset.
- **Views into one buffer.** Strings that do not change once made can be `Str` views into one buffer, such as a
  file read whole: two thirds of the memory of a `String` each, with no block per string.
- **A builder over a stack array.** `Builder::over(local, sizeof(local), nullptr)` allocates nothing until the text
  outgrows `local`, and `finish()` copies a short text into an inline `String`: a fresh builder per diagnostic line
  over a 256-byte array took 9.21 ns, against 31.34 ns starting from the heap, in plan `std-string-builder`'s
  measurements (2026-12-06, Ryzen 9 7900).

In the measured jobs the first three were as fast as an arena; an arena was faster where many strings must each
own a block and live together.

The scratch copy:

```cove
    scratch.clear();
    // … scratch.append(piece) for each piece, each result checked …
    String kept, Error e = String::from(scratch.as_str(), nullptr);

    if (e.failed()) {
        return false;    // kept holds no block
    }
```
