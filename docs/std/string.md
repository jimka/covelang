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
`const char *`, such as `argv[1].to_str()`. The bytes of an array or a slice of any type become one with
`bytes_of(numbers)`, for a function that writes, sends or hashes bytes. `room_of(numbers)` gives the same memory as a
`Slice<char>`, for a function that reads bytes into a buffer.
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

[The `std::string` reference](../api/std/string.md) gives each name, function and method with what it does and costs.

Every function and method of `Str` and `String` but `find`, `rfind`, `reserve` and the growth path of `append` is
written `inline`, a hint (spec 7.5): what to inline is the C compiler's choice. The costs are the work of each one's
body.

`find` searches through the leaf `std::string::search`, which takes a pointer and a length. Its first candidate tests the
needle's first and last bytes; after that, `memchr` skips on the rarer byte of the pair memchr's rank table rates
rarest in typical text, ported from the Rust crate `memchr`, until candidates come closer than 512 bytes apart on
average, when the pair search takes the rest, 64 starts a step. On x86-64 that search runs in AVX2 when the processor
has it, asked per call unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`
([Instruction sets](../build/compiling.md#instruction-sets)); elsewhere, and below AVX2, it is `std::string::search::portable`'s
16-byte vectors, which any target may import itself. `rfind` is the same search from the end, through the leaf's
`rfind_pair`, and `find_any` is the leaf's `find_any`.

`<`, `<=`, `>` and `>=` on two `Str` values order them as `compare` does, through `impl ops::Ord for Str`
([std::ops](ops.md)), so `sort::sort<Str>` sorts views ([std::sort](sort.md)); `==` and `!=` compare bytes as `equals`
does, through `impl ops::Eq` for `Str` and for `String`, so both can key a [map](map.md). Comparisons between string
types, the types with an impl of `string::AsStr`, `Str`, `String` and `std::text::utf8`'s `Utf8`, and between one and a
literal, compare their views in either order: `line == "quit"` with a `String line`, `got < s`, `"quit" == got` (spec
8.8). Each costs what `a.as_str() == b.as_str()` costs, as it compiles to it. A string type also passes where a function
declares a `Str` parameter, `io::write_line(s)`, as its view, at the cost of `as_str()` (spec 7.7). `<` orders two
`String`s too, through `impl ops::Ord for String`, so `sort::sort<String>` sorts them as their views sort. Two `String`s
compare through `String`'s own impls; any other pair through `Str`'s. A string type's hash and comparisons agree with
its view's. `String` and `Utf8` implement `ops::Key<Str>`, so a map or set keyed by `String` is looked up by a `Str`, a
literal or a `String`, and `String`'s `compare_key` orders against a `Str` by words, as its `compare` does
([std::ops](ops.md#key), [std::map](map.md)).

- A failed allocation returns `(Error){ error::OUT_OF_MEMORY, error::STD }` and leaves the `String` as it was. The
  result is must-use (spec 6.1), so ignoring it warns, and `-Werror` makes that an error. Nothing aborts. `reserve`
  also fails for a capacity of `PTRDIFF_MAX` or more. `std::string` passes on `Error`, so `.failed()` and
  `.message()` need no other import; the codes need `import std::error;`.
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
- `s[i]` is byte `i` of a `Str`, and `s[a:b]` the bytes from `a` up to `b`, either bound left out or not, as on a
  [`Slice`](slice.md) ([spec 7.14](../spec/7-14-arrays-as-slices.md)). They and the methods they call, `at`, `slice` and
  `slice_from`, check the index or the bounds in every build. A wrong one prints a line such as
  `main.cove:12: index 6 is past the end of a Str of length 6` and aborts. `s.data[i]` is not checked. The bytes are
  read-only.
- `text.line_and_column(offset)` gives the line and the column of a byte, both from 1, for a message about a place in a
  text. It counts the lines up to that byte, so call it only when there is something to report.
- A `String` has no `[]`. Take its view once before a loop, `Str text = name.as_str();`, and index that. To change its
  bytes in place, take `name.as_slice_mut()`, a [`Slice<char>`](slice.md), whose `[]` is checked too.
- Every method of `Str`, and `len()`, `capacity()`, `data()` and `as_str()` of `String`, is const (spec 3.1), so it
  works on a `const Str` or a `const String`. `data_mut()` and `as_slice_mut()` are not, since the bytes can change
  through what they return, nor are the methods that change the `String`
  ([the rules](README.md#rules-for-every-module)).
- The first word holds the allocator pointer as a `uintptr_t`, with bit 0 set once the bytes are on the heap. The other
  three words hold either the bytes inline, with the length in the last byte, or the block's pointer, the length and the
  capacity. The fields are private by convention: do not touch them.

    | Contents | First word | Last byte | The three words after the first |
    | --- | --- | --- | --- |
    | zero-initialized (`String s = {};`) | 0 | 0 | all zero, so the first inline byte is the terminator |
    | `String::make(&al)`, then `"hi"` appended | `&al` | 2 | `h`, `i`, `\0`, then whatever was there |
    | 22 bytes | the allocator | 22 | the 22 bytes, then `\0` at index 22 |
    | 23 bytes or more, or after `reserve` beyond 22 | the allocator, plus 1 | part of the capacity | the pointer, length and capacity |

- A `String` has one owner. Copying the struct copies the block pointer, so only one copy may be changed or freed.
  `free()` leaves the `String` empty, so it can be reused, and a second `free()` does nothing.
- `as_str()`, `data()`, `data_mut()` and `as_slice_mut()` point into the `String`, into the struct itself while the
  bytes are inline. `append`, `append_byte`, `reserve`, `free` and copying the struct elsewhere invalidate them, and
  `set_len` and `clear` end views of the bytes past the new length. A view passed to `append` may point into the
  string only within its bytes in use, and only when the append needs no growth: call `s.reserve(2 * s.len())` first,
  and once that succeeds `s.append(s)` cannot grow.
- `set_len` with a length above `capacity()` prints the line of the call and aborts, in every build.
- `std::string` and `std::libc::string` both bind `string`, so a file that needs both writes
  `import std::libc::string as cstring;`.
- The methods' names are taken on `Str` and `String` in every program that contains `std::string` (spec 3.2), and
  `to_str` on `char *` and `const char *`.
- A literal converts to `Str` where one is wanted ([spec 7.7](../spec/7-7-string-literals-as-str.md)), with every
  byte, `\0` included, and no `strlen`. `view` is for C strings. `Str s = { "abc" };` is a brace list of `Str`'s
  fields, with length 0; write `Str s = "abc";`.
- 22 bytes inline is what fits beside the allocator in 32 bytes, so a string of 23 to 30 bytes allocates where one of
  30 inline bytes would not: with gcc 13, building strings from three pieces of 1 to 12 bytes, a third of them past 22
  bytes, took 1.7 times as long at `-O2` (1.5 times with LTO) as with 30 inline bytes and no allocator, in
  plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1). A larger
  `String` was measured and not chosen ([rationale](../rationale/the-standard-library.md)).
- `len()`, `capacity()`, `data()`, `data_mut()`, `as_str()`, `as_slice_mut()`, `set_len()`, `append()` and
  `append_byte()` test bit 0 of the first word with `__builtin_expect`, which hints that the bytes are inline: without
  the hint, clang made the test a conditional move that read the heap fields over inline bytes just written, 1.5 to 4
  times slower on short strings in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).
- `append` reads bit 0 once and stores the terminator before `memcpy`, and `append_byte` writes each layout's own fields
  after one test of the bit. A `char` store may change the first word as far as the C compiler knows, so it otherwise
  tests the bit again after each store, and a terminator stored after `memcpy` had its address loaded again after the
  call, which held back the next `append`. With gcc 13 and clang 18 at `-O2`, building a long string from short pieces
  got 1.5 times faster, `append_byte` into a long string 1.8 times, and short appends with clang 1.25 to 1.55 times, in
  the research report `string-performance` (2026-11-23, Ryzen 9 7900); no row measured got more than 6% slower in plan
  `string-append`'s measurements (2026-11-24, Ryzen 9 7900).
- When `append` grows, it rounds the capacity up so that the block, with its terminator, is 8 bytes short of a
  multiple of 16 on 64-bit targets: from its inline bytes a `String` grows to 55, then 119, 247 and so on, rather than
  44, 88, 176. glibc's `malloc` gives a request a chunk of a multiple of 16 bytes and keeps 8 of it, so it would give
  a block of 45 bytes room for 56 anyway; the rounding turns those bytes into capacity. Measured with glibc 2.39 in the
  research report `string-performance` (2026-11-23, Ryzen 9 7900), a
  string that grows once takes the same memory, and strings built from pieces take 4 to 9% less. The rounding is a
  constant, not a question to the allocator, so with another allocator it only adds up to 15 bytes. `reserve(n)` stays
  exact.
- `reserve` and `Builder::reserve` write the word that holds the allocator as one 8-byte store. Written as a `|= 1` that
  sets its bit 0, the store could become a 1-byte `or`, as it did in a loop of `path::normalize` calls. The next 8-byte
  read of the word, in `len()` or `free()`, then had to wait until that byte reached the cache, since the processor
  cannot pass a narrower store's bytes to a wider read. `String::reserve` also copies only the bytes in use out of the
  inline buffer and writes the terminator itself, so reserving on an empty string calls no `memcpy`. With `mem::heap`
  called directly ([std::mem](mem.md)), `path::normalize` of `bench/compare`'s eight paths took about 15% less time: 220
  against 187 ns, measured side by side (plan `string-return-copy`, 2026-12-16, Ryzen 9 7900).
- A `String` returned with other values, as in `(String, Error)`, is copied on its way to the caller. Clang's x86
  backend splits that copy around the string's last 1- and 2-byte stores, so the caller's first 8-byte reads of it
  wait for those stores. A prototype without the copy removed most of these waits but no measurable time, so the
  lowering stays (plan `string-return-copy`).
- `std::string` has no `import c` line of its own: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md). It imports `std::error`, whose `Error` it passes on, `std::mem`, `std::list`, whose growth function
  `reserve` calls, `std::slice`, for `Builder::over`, and its leaf `std::string::search`. On x86-64 that leaf
  imports `nmmintrin.h`, for `find_any`'s `pshufb` and `pcmpestri`, which vector types cannot write; libclang reads it
  for every program that imports `std::string`, so a first `cove check` of a file importing only `std::string` takes
  0.59 s with the release `cove` instead of 0.31, and 2.9 s instead of 2.0 with the debug one; once the header cache
  holds it, the check takes the same time as before, 0.05 s (measured 2026-12-07, Ryzen 9 7900). `immintrin.h`, nine
  times the size, made it 2.7 to 4.8 s.
- `String`'s `compare` reads the first 8 bytes of each string even when it is shorter, so every `String` has at
  least 8 bytes of storage behind it: 23 inline, and every block a `String` holds has more than `INLINE_CAPACITY`
  bytes, which is why `Builder::finish()` copies the text of a smaller block inline. Picking the layout by masks
  rather than by `as_str()`'s branch, which a sort of mixed lengths mispredicts half the time, and comparing words
  rather than calling `memcmp`, made `sort::sort<String>` of 100,000 random strings take 5.25 ms instead of 9.3 to
  10.0, in plan `std-string-additions`'s measurements (2026-12-06, Ryzen 9 7900).
- `String`'s hash equals its view's but reads an inline string's bytes as the struct's three aligned words. A `String`
  passed by value, as `Map::get` takes its key, is copied by two 16-byte stores, and a read of 8 bytes that spans both
  waits until they reach the cache; an aligned word lies inside one store and is read from it at once. On 10,000
  identifiers of 3 to 14 bytes, `Map<String, V>::get(name)` took 10.5 ns instead of 14.6 (`map_test`'s
  `looks_up_10000_identifiers_by_string`, 2026-12-23, Ryzen 9 7900, plan `string-words`).

`import std::fmt;` adds `append_int`, `append_uint`, `append_double` and `append_float` to `String`, which append a
number as text ([std::fmt](fmt.md#builders-and-writers)).

## Builder

A `Builder` builds text in a block that grows, and keeps its first failure: once an append fails, every later one does
nothing, and the code that owns the builder checks `b.error()`, or the `Error` of `b.finish()`, once at the end. Its
appends return nothing, so there is nothing to check after each one, where every `String::append` returns a must-use
`Error`. `finish()` hands the text to a `String`, with no copy of a block the builder owns. `import std::fmt;` adds the
number appends and `printf` ([std::fmt](fmt.md#builders-and-writers)), and `import std::encoding;` the appends of
bytes as hexadecimal, base64 or URL text ([std::encoding](encoding.md)).

Each append that does not fit grows the block, as `String::append` grows: to the largest of the needed length, twice
the capacity and 48, rounded up so that the block with its terminator is 8 bytes short of a multiple of 16. A caller's
buffer, from `over`, is filled before anything is allocated, and with [`mem::failing`](mem.md#stdmem), the allocator
that has no memory, it is a fixed buffer that never allocates:

| Builder | Text of 10 bytes | Text of 300 bytes, appended 10 bytes at a time |
| --- | --- | --- |
| `Builder::make()` | one `malloc` of 56 bytes | capacity 55, 119, 247, 503: one `malloc` and three `realloc`s |
| `Builder::over(local)`, with `char local[256];` | in `local`, no allocation | at 260 bytes, a `malloc` of 520 bytes and a copy of the 250 in `local` |
| `Builder::over(local, &mem::failing)`, with the same `local` | in `local` | the append that passes 255 bytes fails with `OUT_OF_MEMORY`, the text before it kept |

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
- `as_slice_mut()` gives the text as a [`Slice<char>`](slice.md), to change bytes already written, such as a length that
  is known only later. Its `[]` is checked.
- `as_str()`, `as_slice_mut()` and `data()` point into the block or the caller's buffer, and growth, `finish()` and
  `free()` invalidate them. A view passed to `append` may point into the builder's own text only when the append needs
  no growth, which `reserve` can ensure, as for `String`.
- A function of yours that writes a text in several steps calls `refuse_own(text)` before the first. A text in the
  builder's own memory then fails an `assert`, or without asserts the builder, with `EINVAL` in `error::ERRNO`. It
  would otherwise be read after a step had moved it. The writers of `std::json`, `std::csv`, `std::xml` and
  `std::protobuf` do this. `text.overlaps(memory)` is the test alone.
- A builder has one owner: a copy of the struct shares its block. The buffer of `over` must outlive the builder, and
  `free()` never gives it back. `free()` and `finish()` leave a builder made `over` a buffer as `make(alloc)` would.
- `spare(n)` and `commit(n)` let code write straight into the builder: `std::fmt` formats numbers there. A `commit` of
  more than the room after the text prints the line of the call and aborts, in every build. It cannot tell bytes that
  nobody wrote, so commit only what was written.
- `truncate(n)` gives up the text after its first `n` bytes and keeps the room. It cannot make the text longer: an `n`
  above `len()` fails an `assert` in a debug build, and is the builder's failure `OUT_OF_RANGE` without asserts.
- The fields are private by convention, as `String`'s are: the text's pointer, its length and the capacity, then the
  allocator with bit 0 set while the pointer is the allocator's block, then the first failure. Both types mark the
  allocator's block with bit 0, and both free the capacity plus 1 bytes with alignment 1. So `finish()` stores the
  builder's four words in the `String`'s heap layout.
- `std::mem::arena`'s `Builder<T>` ([std::mem](mem.md#stdmemarena)) is another type: a vector built at an arena's top.

## Writer

A `Writer` is anything bytes are written to: a context, the writer's own state, and a table of one function,
`write(context, text)`, which takes the bytes as a `Str` and returns an `Error`. It has the shape of
[`Allocator`](mem.md#stdmem), and each sink hands one out from a method, as an arena hands out its allocator.

The contract: a write writes all its bytes or fails. Once one has failed, the writer keeps that `Error`, and each
later write writes nothing and returns it, so code that only holds a `Writer` may test any result to stop early, or
none. The code that owns the sink reads the failure once, from the sink: `b.error()` for a builder,
[`fw.flush()`](io.md#buffered-writes-filewriter) for a file writer, which writes the bytes still waiting first.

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

static Error counting_write(void *context, Str text) {
    Counting *c = context;
    c.bytes += text.len;

    return c.error;
}
```

A table `static const WriterFunctions counting = { counting_write };` and `Writer w = { &count, &counting };` make a
writer of a `Counting count = {};`. `WriterFunctions`' function takes the bytes as a `Str`, as `Writer`'s methods
do.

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
  then copy it with `String::from(scratch, alloc)`: for a million kept strings built from pieces, 20%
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
- **A builder over a stack array.** `Builder::over(local)` allocates nothing until the text
  outgrows `local`, and `finish()` copies a short text into an inline `String`: a fresh builder per diagnostic line
  over a 256-byte array took 9.21 ns, against 31.34 ns starting from the heap, in plan `std-string-builder`'s
  measurements (2026-12-06, Ryzen 9 7900).

In the measured jobs the first three were as fast as an arena; an arena was faster where many strings must each
own a block and live together.

The scratch copy:

```cove
    scratch.clear();
    // … scratch.append(piece) for each piece, each result checked …
    String kept, Error e = String::from(scratch);

    if (e.failed()) {
        return false;    // kept holds no block
    }
```
