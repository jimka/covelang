# std::string

[The standard library](README.md)

`std::string` is byte strings, conventionally UTF-8, as in Go. `Str` is a view of bytes it does not own, and `String`
owns its bytes, is always null-terminated, and keeps up to `INLINE_CAPACITY` bytes (22 on 64-bit targets) inside the
struct, so a short `String` allocates nothing. A longer one takes a block from an allocator of [std::mem](mem.md):
`mem::heap`, unless `String::make` names another. A growth that fails returns an `Error` of [std::error](error.md).
`import std::string;` gives these names as `string::name`. It passes on `size_t`, unqualified and as `string::size_t`,
and `std::error`'s `Error`, as `string::Error`, through `import std::error { Error };` and the export list
`export { size_t, Error };` (spec 2.2).
`std::text` ([text.md](text.md)) works on `Str`.

```cove
// words.cove
import std::io;
import std::string { Str, String };

int main() {
    Str rest = "alpha,beta,gamma";
    String line = {};

    while (rest.len > 0) {
        Str word, Str after, _ = rest.cut(",");

        if (line.append(word).failed() || line.append_byte(' ').failed()) {
            line.free();

            return 1;
        }

        rest = after;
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
| `INLINE_CAPACITY` | the bytes a `String` keeps inline: `3 * sizeof(size_t) - 2`, 22 on 64-bit targets |
| `NOT_FOUND` | what a search returns when it finds nothing: `SIZE_MAX` |
| `size_t` | `stddef.h`'s own, passed on |
| `Error` | `std::error`'s `Error`, passed on: the result of every growth |

Every function and method but `find`, `reserve` and `append_growing` is written `inline`, a hint (spec 7.5): what to
inline is the C compiler's choice. The costs are the work of each one's body.

| Function | Does | Cost |
| --- | --- | --- |
| `view(text)` | the view of the C string `text`, `(Str){ text, strlen(text) }`, for C strings; a literal converts by itself | `strlen`, folded to a constant for a literal at `-O1` and above |

Methods of `Str`:

| Method | Does | Cost |
| --- | --- | --- |
| `as_str()` | the view itself | a copy of two words |
| `equals(t)` | same length and same bytes | a length compare, then `memcmp` when the length is not 0 |
| `compare(t)` | negative, 0 or positive, in byte order, a prefix first | `memcmp` of the shorter length, when it is not 0 |
| `slice(start, end)` | bytes `start` to `end`; needs `start <= end <= len`, unchecked | an add and a subtract |
| `starts_with(p)`, `ends_with(p)` | prefix or suffix test | a compare, then `memcmp` when `p` is not empty |
| `find_byte(c)` | index of the first `c`, or `NOT_FOUND` | a test of the length, then `memchr` |
| `find(needle)` | index of the first match, or `NOT_FOUND`; an empty needle is found at 0 | `memchr` for the first byte while its candidates are far apart, then 16 starts a step on first and last bytes in portable vectors; `memcmp` at each candidate; worst case `len * needle.len` |
| `contains(needle)` | `find(needle) != NOT_FOUND` | `find` |
| `cut(sep)` | before, after, found: `Str key, Str value, bool found = line.cut("=");` | `find` |

`<`, `<=`, `>` and `>=` on two `Str` values order them as `compare` does, through `impl ops::Ord for Str`
([std::ops](ops.md)), so `sort::sort<Str>` sorts views ([std::sort](sort.md)); `==` and `!=` compare bytes as `equals`
does, through `impl ops::Eq` for `Str` and for `String`, so both can key a [map](map.md).

Methods of `String`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `String::make(alloc)` | an empty `String` that allocates from `alloc`; null means `mem::heap` | a copy; a 32-byte store | must use |
| `len()`, `capacity()` | bytes in use; bytes held before it must grow | a test of bit 0 of `_alloc` and a read | must use |
| `data()` | the bytes, null-terminated | a test of bit 0 of `_alloc`, and a read once on the heap | must use |
| `as_str()` | a view of the bytes in use | as `data()` and `len()` | must use |
| `reserve(n)` | capacity at least `n`; an `Error` and no change on failure | a call, a test of bit 0 of `_alloc` and a compare if it fits; else also a call of `list::grow`: the allocator's `allocate` of `n + 1` bytes and a copy of the inline bytes when leaving inline, or its `resize` to `n + 1` bytes | must use |
| `set_len(n)` | sets the length to `n <= capacity()`, unchecked, and writes the terminator | two tests of bit 0 of `_alloc`, one of them in `data()`, and two stores | |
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
- Every method of `Str`, and `len()`, `capacity()` and `as_str()` of `String`, is const (spec 3.1), so it works on a
  `const Str` or a `const String`. `data()` is not, since it returns a `char *` through which the bytes can change, nor
  are the methods that change the `String`.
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
- `as_str()` and `data()` point into the `String`, into the struct itself while the bytes are inline. `append`,
  `append_growing`, `append_byte`, `reserve`, `free` and copying the struct elsewhere invalidate them, and `set_len`
  and `clear` end views of the bytes past the new length. A view passed to `append` may point into the string only
  within its bytes in use, and only when the append needs no growth: call `s.reserve(2 * s.len())` first, and once
  that succeeds `s.append(s.as_str())` cannot grow.
- `std::string` and `std::libc::string` both bind `string`, so a file that needs both writes
  `import std::libc::string as cstring;`.
- The methods' names are taken on `Str` and `String` in every program that contains `std::string` (spec 3.2).
- A literal converts to `Str` where one is wanted ([spec 7.7](../spec.md#77-string-literals-as-str)), with every
  byte, `\0` included, and no `strlen`. `view` is for C strings. `Str s = { "abc" };` is a brace list of `Str`'s
  fields, with length 0; write `Str s = "abc";`.
- 22 bytes inline is what fits beside the allocator in 32 bytes, so a string of 23 to 30 bytes allocates where one of
  30 inline bytes would not: with gcc 13, building strings from three pieces of 1 to 12 bytes, a third of them past 22
  bytes, took 1.7 times as long at `-O2` (1.5 times with LTO) as with 30 inline bytes and no allocator, in
  plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1). A larger
  `String` was measured and not chosen ([rationale](../rationale.md#the-standard-library)).
- `len()`, `capacity()`, `data()`, `as_str()`, `set_len()`, `append()` and `append_byte()` test bit 0 of `_alloc`
  with `__builtin_expect`, which hints that the bytes are inline: without the hint, clang made the test a conditional
  move that read the heap fields over inline bytes just written, 1.5 to 4 times slower on short strings in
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
- `std::string` has no `import c` line: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md). It imports `std::error`, whose `Error` it passes on, `std::mem` and `std::list`, whose `grow`
  `reserve` calls.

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
  then copy it with `reserve(scratch.len())` and one `append`: for a million kept strings built from pieces, 20%
  less memory and 1.15 to 1.2 times as fast as building each one in place.
- **An arena.** `String::make(&from_arena)`, with the `Allocator` of a [std::mem](mem.md) arena that is reset after each
  unit of work: an allocation moves a pointer and `free()` gives back only the latest block. No string may be used after
  the reset.
- **Views into one buffer.** Strings that do not change once made can be `Str` views into one buffer, such as a
  file read whole: two thirds of the memory of a `String` each, with no block per string.

In the measured jobs the first three were as fast as an arena; an arena was faster where many strings must each
own a block and live together.

The scratch copy:

```cove
    scratch.clear();
    // … scratch.append(piece) for each piece, each result checked …
    String kept = {};

    if (kept.reserve(scratch.len()).failed() || kept.append(scratch.as_str()).failed()) {
        kept.free();

        return false;
    }
```
