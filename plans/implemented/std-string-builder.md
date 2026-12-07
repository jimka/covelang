# String Builder and Writer — Implementation Plan

## Overview

This plan adds `string::Builder`, a growable text buffer that keeps its first failure, and `string::Writer`, the byte-writing interface that a builder, a file and any user type share. Both live in [lib/std/string.cove](lib/std/string.cove). A builder's appends return nothing. After the first `OUT_OF_MEMORY` they do nothing, and the caller checks `b.error()` or `finish()` once at the end, where today every `String::append` returns a must-use `Error` ([lib/std/string.cove:295](lib/std/string.cove#L295)) and [docs/std/string.md](docs/std/string.md)'s example chains `a.failed() || b.failed()`. `std::fmt` adds number appends and a formatted append, `b.printf(format, ...)`, to `Builder` through an inherent impl, and number writes to `Writer`. `std::io` adds `FileWriter`, a stream behind the writer interface. `std::mem` adds `mem::failing`, an allocator that has no memory, which turns a builder over a caller's array into a fixed buffer.

`Writer` is a context pointer and a `const` table of functions, the shape of `mem::Allocator` ([lib/std/mem.cove:22-40](lib/std/mem.cove#L22)). A future `dyn Trait` would lower to the same struct. The builder has fields of its own rather than wrapping a `String`, and `finish()` hands its block to a `String` without a copy. In the prototype its appends built a diagnostic line in 9.75 ns, against 12.78 ns for Rust's `String::push_str` with `itoa`, 18.43 ns for C++'s `std::string` with `std::to_string`, and 15.90 ns for today's checked `String` appends. `printf` took 25.58 ns, against 52.41 for {fmt}'s `format_to`, 36.11 for Rust's `write!` and 59.26 for `snprintf` ([Addendum: Prototype](#addendum-prototype)). `make bench-compare` gets five comparisons that hold these parity targets.

**Budget (hard):** 340 lines of code in `lib/std` (lines `git diff --numstat` adds that are not blank and not only a comment, brace-only lines included), 720 with comments and blank lines. The estimate: `string.cove` 140, `fmt.cove` 140, `io.cove` 25, `mem.cove` 15, 320 in all ([Addendum: Size estimate](#addendum-size-estimate)). Tests under `tests/std/`, the comparison under `bench/compare/` (about 260 lines across Cove, C++, Rust and Python) and the documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- `libfmt-dev` (9.1.0) is installed; the {fmt} rows are measured again with it.
- Zig gets a builder row (see the `[^zig-out]` note).
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### User decisions this plan carries out (2026-12-06)

- Plan the string builder before the compiler port ([ROADMAP.md:50](ROADMAP.md#L50)).
- The builder and `std::io` share one writer interface written by hand as `Allocator` is: a context and a table of functions. It stays plain, so that the struct a future `dyn Trait` would lower to is the same one ([ROADMAP.md:70](ROADMAP.md#L70)).
- Nothing aborts on a failed allocation; errors are returned ([.agents/ssot/strings.md](.agents/ssot/strings.md), [.agents/ssot/errors.md](.agents/ssot/errors.md)).
- New modules aim at the fastest strategy known, measured against common implementations, with portable code and target files where SIMD pays. The contenders are {fmt}'s `memory_buffer` and `format_to`, Rust's `String` with `write!`, Zig's `ArrayList(u8)` and its writer, and `absl::StrAppend`.
- Earlier std choices are not fixed when a better result needs a change.

Every other choice below is a plan choice, open to change.

### `Writer` follows `Allocator` and lives in `std::string`

`Writer` is `{ void *context; const WriterFunctions *functions; }`, and `WriterFunctions` holds one function, `write(context, data, len)`, which returns an `Error`. This is the shape of `Allocator` and `AllocatorFunctions` ([lib/std/mem.cove:22-40](lib/std/mem.cove#L22)), and each sink hands one out the way `arena.allocator()` does: an ordinary method that returns its own address and a `static const` table ([lib/std/mem/arena.cove:131](lib/std/mem/arena.cove#L131), [lib/std/mem/arena.cove:179](lib/std/mem/arena.cove#L179)).

The function takes C's pointer and length, so the table needs no Cove type beyond `Error`. `Writer`'s own methods, `write(Str)` and `write_byte(c)`, take Cove's types. Both are in `std::string`, the lowest module that `std::fmt` and `std::io` both import, beside `Str`.[^writer-place]

### Every sink keeps its first failure

A writer's contract: `write` writes all `len` bytes or fails. Once a write has failed, the writer keeps that `Error`; each later write writes nothing and returns it. Code that only holds a `Writer` may test any result to stop early, or none. The code that owns the sink reads the failure once at the end, from the sink: `b.error()` for a builder, `fw.error()` for a `FileWriter`. `Writer`'s methods are `[[discardable]]`, as `std::io`'s writes already are.

A builder's own appends return nothing at all: its failure is read only through `error()` and `finish()`. Producers that fail while writing into a builder, as `printf`'s call of `vsnprintf` can, record the failure with `b.fail(e)`, so the builder stays the one place to look.[^sticky-sink]

| Calls on `Builder b = Builder::make(&mem::failing);` | `b.as_str()` | `b.error()` |
| --- | --- | --- |
| `b.append("ab")` | `""` | `OUT_OF_MEMORY` in `STD` |
| then `b.append_byte('c')` | `""` | the same `Error`: nothing was tried |
| then `b.writer().write("d")` | `""` | the same; the call returns it too |
| then `b.clear()` | `""` | success; the next append fails again |

### The builder has fields of its own

`Builder` is `{ char *_ptr; size_t _len; size_t _cap; uintptr_t _alloc; Error _error; }`, 40 bytes on 64-bit targets. The block holds `_cap` bytes and one more for a terminator. The text is not terminated while it is built; `data()` and `finish()` write the terminator. `_alloc` is the `const Allocator *`, null meaning `mem::heap`, with bit 0 set while `_ptr` is the allocator's block, as `String` marks its heap layout ([lib/std/string.cove:34-50](lib/std/string.cove#L34)). A zero-initialized `Builder` is empty and allocates from `mem::heap`.

A builder that wrapped a `String` was 1.63 times slower on a line and 1.71 times on a file of 1,000 lines, since every append tested the `String`'s inline layout first.[^own-layout]

### Growth, a caller's buffer, and a fixed buffer

Growth goes through `Builder::grow(n)`, out of line, the slow path of every append. It grows to the largest of the needed length, twice the capacity and 48, then rounds up as `String::append_growing` does ([lib/std/string.cove:338](lib/std/string.cove#L338)), so a block with its terminator ends 8 bytes short of a multiple of 16. `reserve(capacity)` allocates exactly, and `grow` calls it. Both reach the allocator through `list::grow`, as `String::reserve` does ([lib/std/string.cove:250](lib/std/string.cove#L250)).

`Builder::over(buffer, size, alloc)` starts in a caller's array. Until the text outgrows it, nothing is allocated: a diagnostic line built over a 256-byte stack array took 9.21 ns, against 31.34 ns starting from the heap. Once it outgrows the array, `list::grow` allocates from `alloc` and copies the text, since bit 0 is clear; `free()` never frees the array.

A fixed buffer, which never allocates, is `Builder::over(buffer, size, &mem::failing)`. `mem::failing` is a new `const Allocator` whose `allocate` and `resize` return null and whose `free` does nothing, so a full buffer fails like any other growth, with `OUT_OF_MEMORY`, and no builder code tests for the case.[^fixed-buffer]

| Builder | Text of 10 bytes | Text of 300 bytes |
| --- | --- | --- |
| `Builder::make(nullptr)` | one `malloc` of 56 bytes | appended 10 bytes at a time: capacity 55, 119, 247, 503, one `malloc` and three `realloc`s |
| `Builder::over(local, 256, nullptr)` | in `local`, no allocation | appended 10 bytes at a time: at 260 bytes, a `malloc` of 520 (twice 255, rounded) and a copy of the 250 bytes in `local` |
| `Builder::over(local, 256, &mem::failing)` | in `local` | the append that passes 255 bytes fails: `OUT_OF_MEMORY`, the text before it kept |

### `finish()` hands the block to a `String`

`finish()` returns the text as a `String` and the builder's failure, and leaves the builder empty with the same allocator. When the builder owns its block, the `String` takes it in its heap layout without a copy: the builder writes the terminator into its spare byte and stores its four words as the `String`'s `_alloc`, `_ptr`, `_len` and `_cap`. Both types keep bit 0 of `_alloc` for "the allocator's block" and free `_cap + 1` bytes with alignment 1. A text still in a caller's buffer is copied into a new `String`, inline when it fits in 22 bytes. A builder that failed frees its block and returns an empty `String` with the failure, so a caller who checks only the `Error` leaks nothing.

### Numbers and `printf` are `std::fmt`'s methods on `Builder`

`std::fmt` already imports `std::string` ([lib/std/fmt.cove:46](lib/std/fmt.cove#L46)), so `std::string` cannot import `std::fmt` without a cycle. `std::fmt` therefore holds an inherent impl on `Builder`, with `append_int`, `append_uint`, `append_double`, `append_float` and `printf`, and one on `Writer`, with `write_int`, `write_uint`, `write_double` and `write_float`. They are called where `std::fmt` is imported (spec 3.5). This is the first inherent impl in std on another std module's type, a new pattern justified below.[^extension-impl]

The impl on `Builder` uses only the builder's public methods: `spare(n)` returns room for `n` bytes and `commit(n)` counts the bytes written there. A number is formatted straight into the builder's spare room by `format_int` and its siblings, with no copy.

### `printf` reads common conversions itself and gives the rest to `vsnprintf`

`b.printf(format, ...)` takes C's format, checked at every call by `[[gnu::format(printf, 2, 3)]]` as `File::printf` is ([lib/std/io.cove:104-111](lib/std/io.cove#L104)), and writes the same bytes `vsnprintf` writes. It copies literal text into the builder's spare room while it scans for `%`, 64 bytes at a time. It writes these conversions itself, with no flag, width or precision:

| Conversion | Argument | Written by |
| --- | --- | --- |
| `%d`, `%i`, `%ld`, `%li`, `%lld`, `%lli`, `%zd`, `%zi` | `int`, `long`, `long long`, `ptrdiff_t` | `append_int` |
| `%u`, `%lu`, `%llu`, `%zu` | `unsigned`, `unsigned long`, `unsigned long long`, `size_t` | `append_uint` |
| `%c` | `int`, as `unsigned char` | `append_byte` |
| `%s` | `const char *`; null writes `(null)`, as glibc does | `append` of its bytes up to the null |
| `%.*s` | `int` precision, `const char *`; at most precision bytes, stopping at a null; a negative precision means none; null writes `(null)` when the precision is negative or at least 6, else nothing, as glibc does | `append` |
| `%%` | none | `append_byte('%')` |

At any other conversion it hands the rest of the format, from that `%`, and the argument list as it stands to `vsnprintf`, which writes into the spare room and is called a second time only when the text does not fit. `vsnprintf`'s failure, `EOVERFLOW` or `EILSEQ`, goes to `b.fail`.[^printf-engine]

| Format | Path |
| --- | --- |
| `"%s:%d: %.*s\n"` | every conversion read by `printf` |
| `"%5d|%s"` | `vsnprintf` from `%5d` to the end |
| `"%s=%x"` | `%s` by `printf`, then `vsnprintf` from `%x` |
| `"%1$s"` | `vsnprintf` for all of it: no argument has been read |
| `"%g"` | `vsnprintf`: a float's `%g` is not `format_double`'s text |

In the prototype this was 2.3 times as fast as formatting the same line with `vsnprintf`, and twice as fast as {fmt}'s `format_to`.

### `Writer` gets number writes, and no `printf`

fmt's methods on `Writer` format into a 32-byte buffer on the stack and make one `write`. `Writer` has no `printf`: a formatted write through a writer would need a temporary for text longer than its stack buffer, and an allocation failure there would belong to no sink. Code that formats for any writer builds the text in a `Builder` it owns and writes `b.as_str()`.[^no-writer-printf]

### `FileWriter` puts a stream behind `Writer`

`io::FileWriter` is `{ File *_file; Error _error; }`. `FileWriter::make(file)` makes one, `fw.writer()` hands out its `Writer`, and `fw.error()` gives its first failure. Its `write` calls `fwrite` and keeps `error::from_errno()` from the first short write. A `File *` alone has no room for that `Error`, and stdio keeps only an indicator, not the `errno` value.[^file-writer] The stream's own `flush` and `close` still report their errors, as today.

### A test recorder is a builder

A test that checks what code wrote passes `b.writer()` and compares `b.as_str()`, and `Builder::make(&mem::failing)` is a writer that fails at its first byte, for the failure paths. There is no recorder type.

### No target files

The builder's copies are `memcpy`, glibc's vector code, and its digits come from `std::fmt`, which the SIMD pass left scalar ([.agents/ssot/std-fmt.md](.agents/ssot/std-fmt.md)). `printf`'s literal scan was measured with glibc's vectorized `strcspn`: 40.69 ns on the line, against 36.3 to 40.1 for the byte loop in the runs around it, since literal runs in formats are short. Escaping, where SIMD pays (simdjson's string scanning), is not part of this plan: it belongs to an `append_escaped` or to tier 2's `std::json` writer. So the module has portable code only.

### Comparisons in `make bench-compare`, with parity targets

`bench/compare/source/builder_test.cove` adds five works to `make bench-compare` ([plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md)), each pair timed by `harness::measure`:

| Work (std side) | Contenders | Target: contender's time ÷ std's | Prototype ratio |
| --- | --- | --- | --- |
| `Builder append, line`: a diagnostic line from 8 appends, one builder cleared per line | `absl::StrAppend` (C++), `std::string +=` with `std::to_string` (C++), `push_str` with `itoa` (Rust) | at least 1 against each | 2.97, 1.89, 1.31 |
| `Builder printf, line`: the same line with one `printf` | `snprintf` into `char[256]` (C), `fmt::format_to` into `fmt::memory_buffer` (C++), `write!` (Rust) | at least 1 against each | 2.32, 2.05, 1.41 |
| `Builder over char[256], line`: a fresh builder per line over a stack array | a fresh `fmt::memory_buffer` with `format_to` (C++), a fresh `String` with `push_str` and `itoa` (Rust) | at least 1 against each | 4.68, 8.12 |
| `Builder append, 1000 lines`: a fresh builder, 1,000 lines of generated C, freed | `absl::StrAppend`, `std::string +=` with `std::to_string`, `push_str` with `itoa` | at least 1 against each | 4.30, 2.99, 1.28 |
| `Builder printf, 1000 lines` | `fmt::format_to`, `write!` | at least 1 against each | 2.00, 1.47 |

Formats parsed at compile time are faster than any parser that runs: Zig's `print` took 16.91 ns on the line (0.66 of std's `printf`) and {fmt}'s `FMT_COMPILE` 23.01 (0.90). They are not targets; std's direct appends, 9.75 ns, are the faster path. Zig gets a row in `make bench-compare`, `ArrayList(u8)` with `print`, added in this plan's change under plan bench-compare-zig's rule.[^zig-out] {fmt} becomes a dependency of the comparison, Ubuntu's `libfmt-dev`, used header-only.[^fmt-dependency]

### What later plans take from this one

- **std-io-str** (`std::io` takes `Str`): keeps `FileWriter` and its `Writer`, and adds no second writing interface. Its `Str` writes are `File`'s own methods; a `FileWriter` already writes a `Str` through `Writer::write`. Whether `File::printf` keeps `vfprintf` is its call.
- **std-string-additions** (`String` `Ord`, `rfind`, find-any, a copy from `Str`, `to_str`): when it adds a `String` copied from a `Str`, `Builder::finish`'s copy of a caller's buffer calls it instead of its own `reserve` and `memcpy`.
- **std-path-conventions** (tier 2's paths and files): a path built in a fixed buffer is `Builder::over(buffer, sizeof(buffer), &mem::failing)` and `b.data()`, a null-terminated `const char *` for C's calls, with `OUT_OF_MEMORY` when the path does not fit.
- **std-slices** (`Slice<T>`): nothing; `Builder::as_str()` returns a `Str`.
- **std's internal names out of the public namespaces** (ROADMAP's Completing tier 1): `Builder::grow` joins `String::append_growing` as a slow path that is exported only so that `inline` methods can call it (spec 7.5).

---

## Public API

`std::string` ([lib/std/string.cove](lib/std/string.cove)), after `impl ops::Eq for String`:

```cove
/** A writer's function, in C's convention for the bytes. */
struct WriterFunctions {
    /** Writes the `len` bytes at `data`, null when `len` is 0; the writer's first failure, or success. */
    Error (*write)(void *context, const char *data, size_t len);
}

/** A destination for bytes: the state its function changes, and the table of that function. */
struct Writer {
    void *context;                       // the writer's own state, passed to its function
    const WriterFunctions *functions;    // what writes
}

impl Writer {
    [[discardable]] inline Error write(Str text) const;      // functions.write(context, text.data, text.len)
    [[discardable]] inline Error write_byte(char c) const;
}

/** Text built by appending, keeping its first failure: once an append fails, the others do nothing. */
struct Builder {
    char *_ptr;          // the text, then room: _cap bytes and one for a terminator; null before the first growth
    size_t _len;         // bytes of text
    size_t _cap;         // bytes the text may fill before growing, not counting the terminator's byte
    uintptr_t _alloc;    // the `const Allocator *`, null for `mem::heap`; bit 0 set while _ptr is its block
    Error _error;        // the first failure, or success
}

impl Builder {
    static inline Self make(const Allocator *alloc);
    static inline Self over(char *buffer, size_t size, const Allocator *alloc);    // size 0 is make(alloc)
    inline size_t len() const;
    inline size_t capacity() const;
    inline Str as_str() const;
    inline const char *data();          // writes the terminator; "" before the first growth
    inline Error error() const;
    inline void fail(Error e);          // keeps e unless a failure is kept already
    inline void append(Str text);
    inline void append_byte(char c);
    void reserve(size_t capacity);      // exact; OUT_OF_MEMORY at PTRDIFF_MAX or more
    inline char *spare(size_t n);       // n > 0: room for n bytes and a terminator, or null once failed
    inline void commit(size_t n);       // n at most the room spare gave
    [[gnu::noinline]] char *grow(size_t n);    // the slow path; exported only for the inline methods (spec 7.5)
    inline void clear();                // empty, keeping the block; the failure cleared
    inline void free();                 // gives back an owned block; empty, same allocator, failure cleared
    (String, Error) finish();
    Writer writer();
}
```

`std::fmt` ([lib/std/fmt.cove](lib/std/fmt.cove)), after `append_float`:

```cove
impl Builder {
    inline void append_int(int64_t value);
    inline void append_uint(uint64_t value);
    inline void append_double(double value);
    inline void append_float(float value);
    [[gnu::format(printf, 2, 3)]] void printf(const char *format, ...args);
}

impl Writer {
    [[discardable]] inline Error write_int(int64_t value) const;
    [[discardable]] inline Error write_uint(uint64_t value) const;
    [[discardable]] inline Error write_double(double value) const;
    [[discardable]] inline Error write_float(float value) const;
}
```

`std::io` ([lib/std/io.cove](lib/std/io.cove)), after `enum Origin`:

```cove
/** A stream behind the `Writer` interface, keeping the first failure of its writes. */
struct FileWriter {
    File *_file;     // where the bytes go
    Error _error;    // the first failure, or success
}

impl FileWriter {
    static inline Self make(File *file);
    Writer writer();
    inline Error error() const;
}
```

`std::io`'s export list becomes `export { FILE, stdin, stdout, stderr, EOF, size_t, Error, Writer };`, since `writer()` returns a `Writer` ([.agents/ssot/memory.md](.agents/ssot/memory.md): a std module passes on the types its API returns).

`std::mem` ([lib/std/mem.cove](lib/std/mem.cove)), after `heap`:

```cove
/** The allocator with no memory: `allocate` and `resize` return null, `free` does nothing. */
const Allocator failing = { nullptr, &failing_functions };
```

---

## Internal Structure

### `std::string`: the fast paths and the growth

```cove
inline void append(Str text) {
    // One compare covers both: room for the text, and no failure kept.
    if (__builtin_expect(text.len <= self._cap - self._len && self._error.code == 0, 1)) {
        if (text.len != 0) {    // an empty Str's data may be null, which memcpy does not take
            memcpy(self._ptr + self._len, text.data, text.len);
        }

        self._len += text.len;

        return;
    }

    char *at = self.grow(text.len);

    if (at != nullptr) {
        memcpy(at, text.data, text.len);
        self._len += text.len;
    }
}
```

- `append_byte(c)`: `_len < _cap` and no failure, then a store and an increment; else `grow(1)`.
- `spare(n)`: `n <= _cap - _len` and no failure gives `_ptr + _len`; else `grow(n)`. `n` must be greater than 0, a debug `assert`, so that an empty builder never returns `nullptr + 0`.
- `grow(n)`: null when a failure is kept. `n > PTRDIFF_MAX - _len` fails with `OUT_OF_MEMORY` before any addition can wrap. Otherwise `want` is the largest of `_len + n`, `2 * _cap` and `FIRST_CAPACITY`, then `reserve(((want + sizeof(size_t)) | 15) - sizeof(size_t))`; it returns `_ptr + _len`, or null when `reserve` failed. `FIRST_CAPACITY` is a `static constexpr size_t` of 48, which the rounding makes 55: a 56-byte block, which glibc serves from a 64-byte chunk, as `String`'s first block past its inline bytes.
- `reserve(capacity)`: nothing when a failure is kept or `capacity <= _cap`; `OUT_OF_MEMORY` kept when `capacity >= PTRDIFF_MAX`; else `list::grow(allocator, _ptr, _len, owned ? _cap + 1 : 0, capacity + 1, 1, 1)`. A `cap` of 0 makes `list::grow` allocate and copy `_len` bytes, which serves both an empty builder and one still in a caller's buffer ([lib/std/list.cove:30-55](lib/std/list.cove#L30)). On success `_ptr`, `_cap = capacity` and bit 0 of `_alloc` are set; on failure the `Error` is kept.
- `free()`: the allocator's `free(_ptr, _cap + 1, 1)` when bit 0 is set, then `*self = (Builder){ ._alloc = allocator }`.
- `writer()` returns `(Writer){ self, &builder_functions }`, where `static const WriterFunctions builder_functions = { builder_write };` and `builder_write` casts its context to `Builder *`, calls `append` and returns `_error`. It is out of line because an exported `inline` function may not use a `static` name (spec 7.5).

### `std::fmt`: `printf`

```cove
[[gnu::format(printf, 2, 3)]] void printf(const char *format, ...args) {
    const char *p = format;

    while (!self.error().failed()) {
        // Literal bytes are copied while scanning, 64 at a time, into the spare room.
        while (*p != '\0' && *p != '%') {
            char *out = self.spare(LITERAL_STEP);
            ...copy until '%', '\0' or LITERAL_STEP bytes; self.commit(copied);
        }

        if (*p == '\0') {
            return;
        }

        // p is at '%': at most one z, or up to two l, then the conversion.
        ...read the modifier; switch on the conversion as the table in Architecture Decisions says;
        ...any other form: print_rest(self, p, args); return;
    }
}
```

`LITERAL_STEP` is a `static constexpr size_t` of 64: the copy loop tests its end once per byte, and a step longer than most literal runs keeps the calls of `spare` to about one per run. `spare` returns null once a failure is kept, and `printf` then returns.

`print_rest` is `[[gnu::format(printf, 2, 0)]] static void print_rest(Builder *b, const char *format, va_list args)`:

1. `char *at = b.spare(1)`, returning when null; `size_t room = b.capacity() - b.len()`.
2. `va_copy` of `args`, `vsnprintf(at, room + 1, format, copy)`, `va_end`. The `+ 1` is the terminator's byte, which `spare` guarantees.
3. A negative result: `b.fail(error::from_errno())`, then return.
4. A result above `room`: `at = b.spare(n)`, returning when null, then `vsnprintf(at, n + 1, format, args)`.
5. `b.commit(n)`.

A `va_list` read by `va_arg` and then passed on continues from the next argument (C23 7.16), so the tail reads exactly the arguments not yet read. `args` is copied before the first call because `vsnprintf` consumes what it reads.

### `std::io`: `file_write`

```cove
static Error file_write(void *context, const char *data, size_t len) {
    FileWriter *w = context;

    // len 0 writes nothing, and data may be null then.
    if (!w._error.failed() && len != 0 && fwrite(data, 1, len, w._file) < len) {
        w._error = error::from_errno();
    }

    return w._error;
}
```

---

## Ordered Implementation Steps

1. **`mem::failing`** in [lib/std/mem.cove](lib/std/mem.cove): `failing_allocate`, `failing_resize` and `failing_free` (`static`, every parameter `[[maybe_unused]]`, as the heap's functions are), `static const AllocatorFunctions failing_functions`, and `const Allocator failing`, each with a doc comment. Add a test to [tests/std/source/mem_test.cove](tests/std/source/mem_test.cove): `allocate` gives null and `OUT_OF_MEMORY`, `resize` null with the block unchanged, `free` does nothing. Check: `cd tests/std && flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock cove test --filter mem_test`.
2. **`Writer` and `WriterFunctions`** in [lib/std/string.cove](lib/std/string.cove), after `impl ops::Eq for String` (line 400), with `impl Writer`'s two methods. Update the module comment at lines 5-7 to name them.
3. **`Builder`** in [lib/std/string.cove](lib/std/string.cove), after `Writer`: the struct, a `static_assert` that it is 40 bytes on 64-bit targets (`sizeof(Builder) == 4 * sizeof(size_t) + sizeof(Error)`), `FIRST_CAPACITY`, and `impl Builder` as [Public API](#public-api) and [Internal Structure](#stdstring-the-fast-paths-and-the-growth) give, `finish()` as [the decision](#finish-hands-the-block-to-a-string) says, then `builder_write` and `builder_functions`. `std::string` needs no new import. Check: `grep -n "Builder" lib/std/string.cove | head`.
4. **Builder tests** in [tests/std/source/string_test.cove](tests/std/source/string_test.cove): the cases of [Expected Behaviour](#expected-behaviour) marked *string*. Check: `cove test --filter string_test`, in debug and `--release`.
5. **fmt's impls** in [lib/std/fmt.cove](lib/std/fmt.cove): import `std::string { Str, String, Builder, Writer }` (replacing line 46), `std::libc::io` for `vsnprintf` and `std::libc::varargs` for `va_arg`, `va_copy` and `va_end`. After `append_float` (line 510), add `impl Builder` with the four number appends (`spare(BUFFER_SIZE)`, the `format_` function into it, `commit`) and `printf`, `LITERAL_STEP`, `print_rest`, and `impl Writer` with the four number writes. Update the module comment at lines 37-40. Check: `grep -n "impl Builder\|impl Writer" lib/std/fmt.cove` gives two lines.
6. **fmt tests** in [tests/std/source/fmt_test.cove](tests/std/source/fmt_test.cove): the cases marked *fmt*, the main one comparing `printf` with `vsnprintf` byte for byte. Check: `cove test --filter fmt_test` in debug, `--release` and `--release --cflag -UNDEBUG`.
7. **`FileWriter`** in [lib/std/io.cove](lib/std/io.cove): import `std::string { Writer, WriterFunctions }`, add `Writer` to the export list at line 13, then the struct, `impl FileWriter`, `file_write` and `static const WriterFunctions file_functions`. Update the module comment at lines 5-9. Tests in [tests/std/source/io_test.cove](tests/std/source/io_test.cove): the cases marked *io*. Check: `cove test --filter io_test`.
8. **The comparison** in `bench/compare/`:
    - [bench/compare/source/foreign.h](bench/compare/source/foreign.h): add to `Inputs` after `numbers`: `const char *path; size_t path_len; const int *lines; const int *columns;` (`path` is `"source/module/file.cove"`; `lines` and `columns` are `number_count` values from 1 to 5,000 and from 1 to 120), and declare the eleven foreign loops of the table below.
    - [bench/compare/source/harness.cove](bench/compare/source/harness.cove): fill the four fields in `prepare` from `next()`.
    - `bench/compare/source/builder_test.cove`, new, with the three-line license header every file of `bench/compare/source/` carries: the five std loops, each ending with `in.result` set to the 64-bit FNV-1a hash of its last text (offset basis `0xcbf29ce484222325`, prime `0x100000001b3`); the five `[[bench]]` functions, one per work, each calling `harness::measure` per contender; and a same-answer test `builds_alike`, which for counts 1, 2, 64 and 1,024 checks that every loop of a work gives std's append loop's hash. The identifier of item `k` is `keys[k]`, for `k = i % number_count`.
    - [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp): `#define FMT_HEADER_ONLY` before `#include <fmt/format.h>`, `#include "absl/strings/str_cat.h"`, and the C++ loops, with the same hash.
    - [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs): the four fields in `Inputs`, in the same order, and the Rust loops; `write!` needs `std::fmt::Write`, and no new crate.
    - [bench/compare/source/foreign.cove](bench/compare/source/foreign.cove): `pkg "absl_flat_hash_map", "absl_strings"`.
    - [bench/compare/run.py](bench/compare/run.py): check `pkg-config --exists fmt absl_strings` ("{fmt} or absl_strings not found by pkg-config; install libfmt-dev and libabsl-dev"), compile `compare.cpp` with `pkg-config --cflags absl_flat_hash_map absl_strings fmt`, and add `fmt` to the versions line, written `{fmt} <version>`.

    | Work | C | C++ | Rust |
    | --- | --- | --- | --- |
    | `Builder append, line` | | `cxx_append_line_absl`, `cxx_append_line_std` | `rust_append_line` |
    | `Builder printf, line` | `c_printf_line` (in `builder_test.cove`) | `cxx_printf_line_fmt` | `rust_printf_line` |
    | `Builder over char[256], line` | | `cxx_fresh_line_fmt` | `rust_fresh_line` |
    | `Builder append, 1000 lines` | | `cxx_append_lines_absl`, `cxx_append_lines_std` | `rust_append_lines` |
    | `Builder printf, 1000 lines` | | `cxx_printf_lines_fmt` | `rust_printf_lines` |

    - [CLAUDE.md](CLAUDE.md), the `make bench-compare` paragraph: `libfmt-dev` joins the dependencies it lists.

    Check: `cd bench/compare && flock … cove test --release --filter builder` passes `builds_alike`, after building the archives as `run.py`'s `build_foreign` does.
9. **Documents**, per [Documentation Impact](#documentation-impact). Check: `make docs` (`mkdocs build --strict`) and the document blocks of `make test`.
10. **Decisions** in `.agents/ssot/`: the new area file `writers.md` and its index line, and the lines in the other area files that [Documentation Impact](#documentation-impact) lists.
11. **Results**: `flock … make PROFILE=release bench-compare > results.md`, then replace the results block of [docs/performance.md](docs/performance.md) with it whole. Check each new row against the targets of [the comparison decision](#comparisons-in-make-bench-compare-with-parity-targets); a row below its target is reported in the plan's Implementation Notes, not hidden.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/fmt.cove` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/mem.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/std/source/fmt_test.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Modify | `tests/std/source/mem_test.cove` |
| Create | `bench/compare/source/builder_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/foreign.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/run.py` |
| Modify | `CLAUDE.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/error.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/performance.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/writers.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/std-fmt.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std`, except the comparison's, which `make bench-compare` checks.

*string*:

- `Builder b = {};` then `append("ab")`, `append_byte('c')`, `append("")`, `append((Str){})`: `as_str()` is `"abc"`, `error()` success, `len()` 3.
- 1,000 appends of `"0123456789"` give 10,000 bytes equal to the same appends to a `String`; `capacity()` after the first growth is 55, then 119, 247 (twice, rounded).
- `Builder::make(&mem::failing)`: the four rows of the table in [Every sink keeps its first failure](#every-sink-keeps-its-first-failure).
- `char local[16]; Builder b = Builder::over(local, sizeof(local), &mem::failing);` then 15 single bytes: no failure, `as_str().data == local`. A 16th byte fails with `OUT_OF_MEMORY`, and `as_str()` still holds the 15.
- `Builder::over(local, 16, nullptr)` then 20 bytes: no failure, `as_str().data != local`, the 20 bytes intact; `free()` returns without touching `local`.
- `Builder::over(local, 0, nullptr)` behaves as `Builder::make(nullptr)`.
- `reserve(100)` on an empty builder: `capacity()` is exactly 100; `reserve(50)` afterwards changes nothing; `reserve(PTRDIFF_MAX)` keeps `OUT_OF_MEMORY`.
- `spare(10)` then writing 4 bytes there and `commit(4)` appends them; `spare(1)` on a failed builder is null.
- `data()` on `{}` is `""`; after `append("hi")` it is `"hi"`, null-terminated.
- `finish()` on a heap builder holding 30 bytes: a `String` whose `data()` is the builder's old pointer and whose `len()` is 30; the builder is empty afterwards with the same allocator. On a builder over `local` holding 5 bytes: a `String` of the 5 bytes, inline. On a failed builder: an empty `String` and `OUT_OF_MEMORY`.
- `clear()` after a failure: `error()` success, `len()` 0, and appends work again.
- `free()` twice does nothing the second time.
- Writing `"ab"`, `'c'` through `b.writer()` gives `"abc"`; each `write` returns success, and through a `Builder::make(&mem::failing)` returns `OUT_OF_MEMORY`.

*fmt*:

- `printf` writes the bytes `vsnprintf` writes, for each of: every conversion of the fast table with `INT_MIN`, `INT64_MIN`, 0 and the maxima; `"%c"` with 0, which writes a null byte; `"%s"` and `"%.*s"` with null and precisions -1, 0, 5, 6 and 10; `"%.*s"` with a null byte inside the precision; `"%%"`; the forms that go to `vsnprintf` (`"%5d"`, `"%-8s|"`, `"%x"`, `"%lx"`, `"%zx"`, `"%p"`, `"%g"`, `"%.3f"`, `"%lc"`, `"%1$d"`); a format mixing both, fast conversions first and after; a literal of 200 bytes, more than three `LITERAL_STEP`s; and a `vsnprintf` tail of 300 bytes on a builder with 10 bytes of room (`"%300d"`).
- `printf` on a builder over a 16-byte array with `mem::failing` stops at the piece that does not fit: `OUT_OF_MEMORY`, the text before that piece kept.
- `printf` on a failed builder appends nothing.
- `append_int(-42)`, `append_uint(UINT64_MAX)`, `append_double(0.1 + 0.2)`, `append_float(0.5f)` append `format_int`'s, `format_uint`'s, `format_double`'s and `format_float`'s text.
- `write_int` and its siblings through a builder's writer append the same text and return success; through `Builder::make(&mem::failing)`'s writer they return `OUT_OF_MEMORY`.

*io*:

- A `FileWriter` over `io::temp_file()`: `write("abc")`, `write_byte('\n')` and `write_int(42)` through its writer, then `rewind` and read back: `"abc\n42"`; `error()` success.
- A `FileWriter` over a stream opened with `io::READ` on an existing file: the first write returns errno's `Error` (`EBADF` on glibc); the second returns the same `Error`; `error()` gives it.

*mem*:

- `mem::failing.allocate(8, 8)` gives null and `OUT_OF_MEMORY`; `resize` gives null; `free(nullptr, 8, 8)` does nothing.

*comparison*:

- `builds_alike` passes for every loop and count; each new row of `make bench-compare` meets its target, or the miss is reported.

---

## Verification

- std's tests, as `make test` runs them: `cd tests/std && cove test`, then `--release`, then `--release --cflag -UNDEBUG`, each under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.
- `make test`, through the memory guard as usual: the document blocks compile, `tests/project/test_vscode.sh` finds a doc comment on every new declaration, and the UBSan run of `tests/std` passes.
- `make docs` builds with `--strict`.
- Size, against the budget, after committing:

    ```sh
    git diff --numstat main -- lib/std | awk '{ s += $1 } END { print s " lines added (budget 720)" }'
    git diff main -- lib/std | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'   # budget 340
    ```

- `grep -rn "append(word).failed()" docs/std/string.md` finds nothing: the example uses a `Builder`.
- `make PROFILE=release bench-compare` (step 11), with the targets of the comparison decision.

---

## Documentation Impact

- [docs/std/string.md](docs/std/string.md): the intro names `Builder` and `Writer`. The `words.cove` example (lines 14-40) builds its line with a `Builder`, checked once, and prints `line.data()`. New sections **Builder** (names, the methods table with costs and results as the `String` table has, the storage table of [Growth, a caller's buffer, and a fixed buffer](#growth-a-callers-buffer-and-a-fixed-buffer), the failure table, `finish`, the self-append rule `append` shares with `String`, and that `printf` and the number appends come with `import std::fmt;`) and **Writer** (the contract, the sinks, a writer of your own as two functions and a table, as [docs/std/mem.md](docs/std/mem.md) shows an allocator of your own). The Performance section adds: a builder over a stack array allocates nothing until the text outgrows it.
- [docs/std/fmt.md](docs/std/fmt.md): the intro and the function table add the methods on `Builder` and `Writer`; a section **Formatted appends** with the conversion table, the `vsnprintf` path and its table, and the costs; the Cost table adds `printf`. The `numbers.cove` example may stay as it is.
- [docs/std/io.md](docs/std/io.md): `Writer` in the passed-on names; `FileWriter` in the names table and a short table of its three methods; that `flush` and `close` stay the caller's.
- [docs/std/mem.md](docs/std/mem.md): `failing` in the `std::mem` names table, with its use for fixed buffers and for tests of failure paths.
- [docs/std/error.md](docs/std/error.md), The convention: a bullet that a builder or writer keeps its first failure, so its appends return nothing or a discardable `Error`, and its owner reads the failure once.
- [docs/std/README.md](docs/std/README.md): the `std::string` line names `Builder` and `Writer`; the Errors rule mentions sinks that keep their first failure.
- [docs/performance.md](docs/performance.md): the intro's list of works adds building strings; the Contenders table adds `absl::StrAppend`, `std::string` with `std::to_string`, {fmt}'s `format_to` and `memory_buffer` (header-only, compiled with the run's flags), and Rust's `String` with `write!`; Running it adds `libfmt-dev`; the results block is replaced by step 11's run.
- [docs/rationale.md](docs/rationale.md), The standard library: in **Why**, the builder's own layout and sticky failure, fmt's methods on it, `printf`'s literal copying and its `vsnprintf` path, and the figures of the comparison as the section quotes other rows; in **Cost**, a `Builder` is 40 bytes on 64-bit targets, an append is a compare and `memcpy`, `printf` a scan of its format, and a program that imports `std::string` holds `grow`; in **Not chosen**, the bullets of [Non-Goals](#non-goals) marked *rationale*.
- [docs/tour.md](docs/tour.md): the Strings bullet (line 472) adds a sentence on `Builder`; the Numbers bullet (line 482) adds `b.append_int(n)` and `b.printf(…)`.
- [docs/from-c.md](docs/from-c.md): the row at line 185 (`char *buf` grown with `strcat`) points to `string::Builder` as well, and a new row maps `snprintf` into a growing buffer, or `open_memstream`, to `b.printf(…)`, checked once.
- [ROADMAP.md](ROADMAP.md): the builder bullet (line 50) says it is in place, with this plan's path once implemented; the `dyn Trait` line (line 70) notes that `Writer` is the second interface of the same shape.
- `.agents/ssot/writers.md`, new: the user decisions of 2026-12-06 above, the plan choices (the module, the one-function table, sinks that keep their first failure, the builder's layout, `over` and `mem::failing`, fmt's impls, the conversions `printf` reads, no `printf` on `Writer`, `FileWriter`), and the known gap of [Potential Challenges](#potential-challenges) on `%s` with null. Its index line in `.agents/ssot/README.md`: "[Writers](writers.md): `Writer` a context and a table of one function, in `std::string`; every sink keeps its first failure; `Builder` with its own layout, over a caller's buffer, fixed with `mem::failing`; numbers and `printf` from `std::fmt`; `io::FileWriter`."
- Every figure these documents quote names its source, as main's documents do since commit `d48e797a`: a row of [docs/performance.md](docs/performance.md) where it measures the same comparison, else "plan `std-string-builder`'s measurements (2026-12-06, Ryzen 9 7900)".
- `.agents/ssot/benchmarks.md`: {fmt}, header-only from `libfmt-dev`, and `absl_strings` join the comparison's dependencies (plan choice).
- One sentence each, linking to `writers.md`: `strings.md` (Plan choices), `std-fmt.md` (Plan choices), `std-io.md` (Plan choices: `FileWriter`, the import of `std::string`, `Writer` passed on), `memory.md` (Plan choices: `mem::failing`), `errors.md` (Plan choices: sinks keep their first failure).

---

## Potential Challenges

- **`%s` with a null pointer is undefined in C.** The builder writes what glibc writes; another C library may write otherwise, and the tests, which compare with `vsnprintf`, hold on glibc only. Record it as a known gap in `writers.md`.
- **Inline copies may not use `static` names (spec 7.5).** `writer()` and `FileWriter::writer()` are ordinary methods for this reason; `make` and `over` use no table and stay `inline`.
- **A view into the builder passed to `append`.** As with `String`, growth frees the old block before the copy. The doc comment of `append` says that a view of the builder's own text may be appended only when no growth is needed, which `reserve` can ensure.
- **`va_list` is an array type on x86-64.** In `print_rest`, `args` is a parameter, so `va_copy(copy, args)` works and `&args` is not a `va_list *` (spec 7.6). The tests run on x86-64; AArch64's `va_list` is a struct, which `va_copy` handles alike.
- **Method names are program-wide (spec 3.2).** `fmt`'s `append_int` on `Builder` and its free function `append_int(String *, …)` do not clash, but a user's own `Builder::append_int` would; that is the same rule every inherent impl has.
- **Noise in the comparison.** The machine is WSL2; a row within its spread of the target is reported as such, with a second run.

---

## Critical Files

- [lib/std/mem.cove](lib/std/mem.cove): `Allocator`, `AllocatorFunctions` and `heap`, the precedent for `Writer` and the model for `failing`.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove), lines 131 and 179: a sink handing out its interface from an ordinary method and a `static const` table.
- [lib/std/string.cove](lib/std/string.cove): `String`'s layout, `reserve`, `append`, `append_growing` and `free`, which `Builder` mirrors and `finish` must match.
- [lib/std/list.cove:30-55](lib/std/list.cove#L30): `list::grow`, whose `cap` of 0 allocates and copies.
- [lib/std/fmt.cove:93-118](lib/std/fmt.cove#L93), [lib/std/fmt.cove:459-515](lib/std/fmt.cove#L459): the `format_` functions and the `String` appends beside which the new impls go.
- [lib/std/io.cove](lib/std/io.cove): its imports and export list, and `File::printf`'s `gnu::format` indices.
- [docs/spec.md](docs/spec.md) sections 3.2, 3.5, 7.5 and 7.6: inherent impls across modules, inline copies, named variadic parameters.
- [bench/compare/source/fmt_test.cove](bench/compare/source/fmt_test.cove) and [plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md): how a comparison and its same-answer test are written.

---

## Non-Goals

- **A buffer inside the writer interface**, as Zig's `std.Io.Writer` and {fmt}'s internal `buffer` keep, so that most writes skip the indirect call: the user decided on a plain context and table. Measured, eight writes through `Writer` built the line in 30.94 ns against 9.75 for the builder's own appends; code that knows its sink calls it directly. *rationale*
- **`printf` on `Writer`**: see [the decision](#writer-gets-number-writes-and-no-printf). *rationale*
- **Formats parsed at compile time**, as Zig's `print` and {fmt}'s `FMT_COMPILE` do: Cove would have to lower a literal format to appends itself, a compiler feature. *rationale*
- **More conversions in `printf`**, such as `%x`, `%p`, widths or `%g`: `vsnprintf` writes them, and `std::fmt` has no hexadecimal or `%g` text to call.
- **A builder that wraps `String`**: 1.63 to 1.71 times slower in the prototype. *rationale*
- **Removing `fmt::append_int` and its siblings for `String`**: they stay for one-off appends to a `String`; the builder's methods are the way to build text.
- **A `Writer` for `String`**: a `String` does not keep a failure, so it cannot meet the contract; build in a `Builder` and `finish()`.
- **Changes to `File::printf`, `io::write` and `io::write_line`**: plan std-io-str's.
- **Escaping and SIMD**: see [No target files](#no-target-files).
- **Debugger pretty-printers for `Builder`** in `editors/vscode/debugger/`: the rule there covers `Str`, `String`, `List`, `SmallList` and `Error`; a builder shows its fields.

---

## Addendum: Prototype

A Cove project in the scratchpad held `Writer`, two builders and the formatted appends, timed by `std::bench` in the release profile (`-O2`, LTO) with clang 20, against loops in C++ (clang++ 20, `-O2`, {fmt} 12.2.1 header-only, Abseil 20220623, libstdc++ 13), Rust (rustc 1.97.1, opt-level 3, fat LTO, `itoa` 1.0.18) and Zig (0.17.1, `ReleaseFast`, `c_allocator`), on 2026-12-06 at commit 3ed15251 on a Ryzen 9 7900 under WSL2. Every loop read the same 1,024 records. Figures are ns per line, or per file of 1,000 lines, std::bench's median of 21 samples; one run, the spread within ±2.5% for every row.

**One diagnostic line** (`path:line:col: error: unknown name 'ident'\n`), the buffer cleared and reused:

| Variant | ns |
| --- | --- |
| Builder (own fields), 8 appends | 9.75 |
| Builder over `char[256]`, fresh each line | 9.21 |
| Builder from the heap, fresh each line | 31.34 |
| Builder, `printf` | 25.58 |
| Builder, `vsnprintf` for the whole format | 60.47 |
| Builder, 8 writes through `Writer` | 30.94 |
| Builder wrapping a `String`, 8 appends | 15.91 |
| `String`, each append's `Error` checked (today) | 15.90 |
| `snprintf` into `char[256]` (C) | 59.26 |
| `fmt::format_to` into a reused `memory_buffer` (C++) | 52.41 |
| `fmt::format_to`, fresh `memory_buffer` (C++) | 43.06 |
| `fmt::format_to` with `FMT_COMPILE` (C++) | 23.01 |
| `absl::StrAppend` (C++) | 28.95 |
| `std::string +=` with `std::to_string` (C++) | 18.43 |
| `push_str` with `itoa` (Rust) | 12.78 |
| `push_str` with `itoa`, fresh `String` (Rust) | 74.78 |
| `write!` (Rust) | 36.11 |
| `appendSlice` with `printInt` (Zig) | 29.65 |
| `ArrayList.print` (Zig) | 16.91 |

**A file of 1,000 lines of generated C** (`    struct m__ident cove_v12__ = m__make(34, 12);\n`), a fresh buffer per file:

| Variant | ns |
| --- | --- |
| Builder (own fields), appends | 9,721 |
| Builder, `printf` | 26,555 |
| Builder, `vsnprintf` | 68,546 |
| Builder wrapping a `String` | 16,590 |
| `String`, each `Error` checked | 17,232 |
| `fmt::format_to` (C++) | 53,175 |
| `absl::StrAppend` (C++) | 41,791 |
| `std::string +=` with `std::to_string` (C++) | 29,020 |
| `push_str` with `itoa` (Rust) | 12,432 |
| `write!` (Rust) | 38,979 |
| `appendSlice` with `printInt` (Zig) | 28,541 |
| `Writer.Allocating` with `print` (Zig) | 23,159 |

What the prototype settled:

- **Own fields over a wrapped `String`**: 9.75 against 15.91 ns, 9,721 against 16,590.
- **Copying literals while scanning**: the first `printf`, which scanned a literal run and then appended it, took 40.02 ns on the line and 45,565 on the file; copying bytes into the spare room while scanning brought it to 25.58 and 26,555. Scanning with glibc's `strcspn` instead of a byte loop took 40.69 in the earlier form, against 36.3 to 40.1 for the byte loop in the runs around it. Leaving out `%.*s`'s `memchr` changed nothing measurable (36.27 against 36.57).
- **One `printf` written against `Writer`**, used for builders too, took 41.40 ns through an indirect call per piece, and 46.22 with the engine inlined into the builder's `printf` and its table known, against 25.58 for the one written against `Builder`.
- **The sticky test** costs nothing measurable: the builder with its failure test in every fast path is the 9.75 ns row.

---

## Addendum: Size estimate

Code lines as the budget counts them, from the prototype:

| Part | Lines |
| --- | --- |
| `string.cove`: `WriterFunctions`, `Writer` and its two methods | 12 |
| `string.cove`: `Builder`, its `static_assert` and `FIRST_CAPACITY` | 9 |
| `string.cove`: `make`, `over`, `len`, `capacity`, `as_str`, `data`, `error`, `fail` | 22 |
| `string.cove`: `append`, `append_byte`, `spare`, `commit` | 30 |
| `string.cove`: `grow`, `reserve` | 30 |
| `string.cove`: `clear`, `free`, `finish`, `writer`, `builder_write`, the table | 37 |
| `fmt.cove`: imports, four number appends | 26 |
| `fmt.cove`: `printf`, `LITERAL_STEP` | 70 |
| `fmt.cove`: `print_rest` | 22 |
| `fmt.cove`: four number writes | 22 |
| `io.cove`: import, export, `FileWriter`, its three methods, `file_write`, the table | 25 |
| `mem.cove`: three functions, the table, `failing` | 15 |
| Total | 320 |

Doc comments on every declaration and the blank lines the conventions ask for about double it, hence 720 in all.


## Implementation Notes

- **Size.** `lib/std` gains 677 lines against the budget of 720, and 382 lines of code against 340, 42 over (12%): `string.cove` 154, `fmt.cove` 197, `io.cove` 19, `mem.cove` 12. The overrun is in `fmt.cove`, from the two deviations below: the four number appends each keep an exact path near the end of the room (about 7 lines each), and `printf`'s literal copying and its `%s` text are three small helpers (`fast_conversion`, `append_literal`, `append_c_text`) besides `print_rest`. Three of `fmt.cove`'s lines are the `#pragma`s around `printf`'s call of `print_rest`, which pass it the rest of the caller's format: `-Wformat=2`, among the strict flags of `make test`, cannot see that pointer as a format.
- **Number appends near the end of the room.** The plan has each number append take `spare(BUFFER_SIZE)` and commit what it wrote. On a fixed buffer (`mem::failing`) that fails with `OUT_OF_MEMORY` whenever fewer than 32 bytes remain, though the number's text would fit, against the rule that a piece is appended whole when it fits. With less room than `BUFFER_SIZE`, the number is formatted on the stack and appended; otherwise it is written into the spare room as the plan says.
- **`printf`'s literal copy.** The plan's loop takes `spare(LITERAL_STEP)` for every literal run, which also fails on a fixed buffer with fewer than 64 bytes left. With 64 bytes of room or more, `printf` copies up to 64 bytes inline, as the plan says; a run that reaches the step's end, or less room, goes to `append_literal`, which copies within the room and else appends the whole run after `strcspn`, so a run is appended whole or not at all. The inline step stayed because a step bounded by the room measured 12 to 27% slower on the file of generated C.
- **`print_rest`'s first call.** The plan's step 1 takes `spare(1)`, which grows an empty builder and fails on a full fixed buffer even when the conversion writes nothing. `print_rest` passes the room as it is, and `vsnprintf(nullptr, 0, …)` when there is none, then takes `spare(n)` for a longer text, as step 4 says.
- **`va_arg` stays in `printf`.** Every `va_arg` is in `printf` itself, as the plan's sketch has it: a helper taking the `va_list` by value would leave the caller's indeterminate (C23 7.16), and AArch64's `va_list` is a structure. `printf` is therefore about 70 lines.
- **Zig rows.** Every work has a Zig row, the user's rule for each work a plan adds (Decisions Made by the User), each the fastest of the alternatives measured in both flag sets (2026-12-07, Ryzen 9 7900, `cove test --bench` in bench/compare, Zig 0.17.1 ReleaseFast, `-mcpu=baseline` and `x86_64_v3+pclmul`). For the append works, an `ArrayList(u8)` whose capacity is reserved once per line by `ensureUnusedCapacity`, then filled by `appendSliceBounded` and `fmt.printInt` written into its spare capacity: 15.1 ns on the line and 15,316 ns on the file at baseline, against 18.1 and 28,477 for `Writer.Allocating` with `writeAll` and `printInt` and 28.1 and 35,042 for `appendSlice` growing per piece; the other set gave the same order. For the fresh line, `initBuffer` over a 256-byte stack array with bounded appends, 15.0 ns, against 18.5 for `Writer.fixed`. For the `printf` works, `ArrayList.print` and `Writer.Allocating` with `print` measured alike (17.5 to 18.3 ns on the line, 27,680 and 27,751 ns on the file), so `ArrayList.print` stays. The first implementation had only the `print` rows, and the audit's first round found the missing ones; its second round found that the line's append row, then `appendSlice` growing per piece, was not Zig's fastest. Zig's `print` parses its format at compile time, so its rows are not targets, as the comparison decision says.
- **Audit, first round.** Three tests were added for the contract: `check_printf` also runs each format on an empty builder, which reaches `print_rest` with no room, as its comment had said; a full fixed buffer takes a piece of no bytes from `printf` and from `vsnprintf` (`%.0s`); and on a fixed buffer that overflowed, `clear()` makes appends work again. Two doc comments of `bench/compare` that the new loops had separated from `rust_inputs_size` and `cxx_inputs_size` are back above them.
- **Results.** `make PROFILE=release bench-compare` (2026-12-07, Ryzen 9 7900, the run after the audit's second round): every row of the five works meets its target, in both flag sets and every column. At default flags: appends on the line 2.61 against `absl::StrAppend`, 1.70 against `std::string`, 1.19 against Rust, 1.30 against Zig; `printf` on the line 2.00 against `snprintf`, 2.15 against `format_to`, 1.17 against `write!`; a fresh builder over `char[256]` 5.93, 6.49 and 1.25 (Zig); appends on the file 4.23, 2.36, 1.08 and 1.21 (Zig); `printf` on the file 2.61 and 1.22. Zig's `print` takes 0.545 of `printf`'s time on the line and 0.822 on the file.

---

## Notes

[^writer-place]: `Writer` was not put in `std::io`: plan std-io-str will make `std::io` import `std::string` for `Str`, so `std::string`'s `Builder::writer()` could not name a type of `std::io` without an import cycle. A module of its own, such as `std::io::writer`, would need `Str` for `write(Str)` and so import `std::string`, which needs it back for `writer()`. `std::string` is already imported by both `std::fmt` and, after this plan, `std::io`, and it is where `Str` lives. Go keeps `io.Writer` apart from files for the same reason, in a package with no system calls.

[^sticky-sink]: The failure is kept in each sink, not in `Writer`, because `Writer` must stay the two words a `dyn Trait` would lower to. Zig's newer `std.Io.Writer` does the same: its interface reports only `error.WriteFailed`, and `File.Writer` keeps the real error for its owner. Rust's `fmt::Write` and Zig propagate each failure with `?` and `try`, which Cove does not have, so without a kept failure every write would need a test, as `String`'s appends do today. Appends that return nothing keep a caller from testing results that do not need testing; `Writer`'s methods return the kept `Error` so that code holding only a writer can stop early.

[^own-layout]: Measured in the prototype: 15.91 against 9.75 ns per line and 16,590 against 9,721 ns per file. `String`'s fast paths test its heap bit with `__builtin_expect` toward the inline layout ([lib/std/string.cove:236](lib/std/string.cove#L236)), right for short strings and wrong for a builder, which is usually past 22 bytes, and they keep the terminator after every append. The builder writes the terminator only when asked, keeps one byte for it so that `finish` never grows, and needs no inline layout, since a caller's array (`over`) gives short texts the same freedom from allocation.

[^fixed-buffer]: A fixed buffer could have been a type of its own with `snprintf`'s semantics, keeping the part of a write that fits. It would need its own appends and its own copy of fmt's methods. As a builder with `mem::failing`, it gets every method, and its failure follows the builder's rule: the append that does not fit adds nothing. `mem::failing` follows Zig's `std.mem.Allocator.failing` and also serves tests of failure paths: `Builder::make(&mem::failing)` fails at its first byte. The error is `OUT_OF_MEMORY`, whose text "out of memory" is accurate for a buffer with no room left; a code of its own would need the builder to tell this allocator apart from others.

[^extension-impl]: Pattern search: every inherent impl in `lib/std` is in its type's own module, or on a C struct (`impl File` in `std::io`); trait impls in other modules exist (`impl Hash for Str` in `std::hash`). No std module has needed methods on a lower module's type until now. The other ways were rejected: free functions `fmt::append_int(Builder *, …)` clash with the existing `fmt::append_int(String *, …)`; a `Builder` in `std::fmt` would have to write `String`'s private fields in `finish`; a module of its own above both would too. Spec 3.5 allows inherent impls in any module, as extension methods, and checks their names program-wide.

[^printf-engine]: A `printf` of its own that writes every conversion would be a reimplementation of C's, with floats in `%f`, `%e` and `%g`, which `std::fmt` does not write. The fast set covers what diagnostics and generated code use: integers, strings, views as `%.*s`, characters. Handing the rest of the format to `vsnprintf` is exact because a `va_list` continues from the next unread argument when passed on; positional arguments (`%1$d`) cannot follow ordinary ones in one format, so a positional first conversion arrives with nothing read. A second `vsnprintf` when the text does not fit is the same cost `snprintf`-based builders pay.

[^no-writer-printf]: Three designs were measured or worked out. Streaming each piece through `Writer` needs no temporary, but `vsnprintf`'s output cannot be streamed, so its tail still needs a buffer of the text's size; and one engine written against `Writer` took 41 to 46 ns where the builder's own took 25.58. A stack buffer with a heap fallback works, but its allocation failure would be returned by `printf` alone and lost when the caller discards it, since the sink never saw it. Adding a function to the table to report such failures to the sink would make every writer implement two functions. Building in a `Builder` keeps the failure where its owner looks.

[^file-writer]: `ferror` tells that a write failed, not why, and stdio retries later writes after a failure, so a stream alone cannot meet the contract that later writes do nothing. Zig's `File.Writer` is the same kind of struct. Whether a `File` becomes something other than `FILE` is plan std-path-conventions' question; `FileWriter` needs only a `File *`.

[^zig-out]: User decision (2026-12-06): Zig 0.17.1 joins `make bench-compare` through plan bench-compare-zig, which lands before this plan, and each later plan adds its own Zig row where Zig's standard library has a counterpart. This plan adds the builder row to `bench/compare/zig/compare.zig` and its same-answer test, with `std.heap.c_allocator` as that plan uses. Ubuntu's `libfmt-dev` is installed (9.1.0), older than the prototype's {fmt} 12.2.1, so the {fmt} rows are measured again with it.

[^fmt-dependency]: {fmt} is the reference of fast formatting in C++, and `std::format` is its standardized form; it was not in the comparison because nothing used it. Ubuntu 24.04 packages {fmt} 9.1 as `libfmt-dev`; the prototype used 12.2.1. Used header-only (`FMT_HEADER_ONLY`), it is compiled with the run's flags like the other header contenders, and the comparison links nothing more for it. `absl::StrAppend` needs Abseil's `absl_strings` library, which `libabsl-dev` already provides.
