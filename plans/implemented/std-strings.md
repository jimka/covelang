# Byte Strings and UTF-8 for std — Implementation Plan

## Overview

The standard library gets strings, written in Cove from scratch. There are three new modules, all in `lib/std/`:

- `std::string` ([lib/std/string.cove](lib/std/string.cove)) holds `Str`, a non-owning view of bytes (pointer and length, never assumed null-terminated), and `String`, an owning byte string that is always null-terminated and holds short contents inline (the small-string optimization, below). It also holds `string::view`, which makes a `Str` from a C string.
- `std::text::utf8` ([lib/std/text/utf8.cove](lib/std/text/utf8.cove)) holds the checked type `Utf8`, made by `utf8::validate`, plus code-point decoding, encoding and counting.
- `std::text::ascii` ([lib/std/text/ascii.cove](lib/std/text/ascii.cove)) holds locale-free ASCII classes and case functions.

Strings are bytes, conventionally UTF-8, as in Go. The *small-string optimization* (SSO) means a short `String` keeps its bytes inside the struct itself and allocates nothing; a longer one moves them to the heap.

The work adds the three library files, two run tests and one diagnostics test, and documentation: two new `docs/std/` pages and their index lines, and short additions to the rationale, the tour, From C to Cove, the README, CLAUDE.md and NOTES.md. Neither the compiler nor the spec changes. Every Cove feature the design uses was checked against the compiler built from `main` (86570f7) with a prototype of all three modules.[^prototype]

**Budget: 0 lines of `src/`.** In `lib/std/`, at most 250 lines of code (lines that are neither blank nor comments, braces included) and 500 lines in all. The estimate is 235 code lines (`string.cove` 132, `utf8.cove` 70, `ascii.cove` 33) and about 470 in all with doc comments. Tests are about 230 lines, docs about 270.

---

## Decisions Made by the User

These were made on 2026-11-21 and are not open.

1. Write our own string library, inspired by rapidstring's techniques; do not vendor it.
2. No string trait over encodings. Strings are bytes, conventionally UTF-8. Other encodings are handled by conversion functions, not string types; UTF-16/32 conversion is not in this plan.
3. A `String` is always null-terminated, so passing it to C costs nothing. A `Str` is never assumed terminated.
4. When an allocation fails, the operation returns an error that the caller must check (must-use, spec 6.1). No abort, no hidden policy.
5. `malloc`, `realloc` and `free` only, with no allocator parameter. An allocator interface waits for generics and containers, and `String` adopting it later is an accepted API change.
6. The checked `Utf8` type is in this plan.
7. The std zero-cost rule applies: a function checks, locks or allocates nothing beyond what is asked, each function's cost is stated (below and in the docs pages), and thin functions are `inline` (spec 7.5).
8. Minimal design with a hard size budget (above).

---

## Architecture Decisions

### Follow `std::io`'s shape

Each module is one `.cove` file with a header comment, `export import` of the few C names its users need, `inline` thin functions, an `impl` block of methods and `/** */` doc comments, exactly as [lib/std/io.cove](lib/std/io.cove) is built. The precedent is `std::io`: its listed re-export at [lib/std/io.cove:5](lib/std/io.cove#L5), its `inline` wrappers such as [lib/std/io.cove:33](lib/std/io.cove#L33), and its `impl File` at [lib/std/io.cove:76](lib/std/io.cove#L76). Each module's docs page copies the layout of [docs/std/io.md](docs/std/io.md): a back link, an intro paragraph, one whole-file example, tables of names, functions and methods with their cost, then bullets of rules.

The C headers come through `std::libc::<topic>` modules, never `import c`, as for `std::io` ([docs/std/io.md](docs/std/io.md), last bullet).

### Module names: `std::string`, `std::text::utf8`, `std::text::ascii`

`Str` and `String` share `std::string`, since a `String` hands out `Str` views and most code needs both. The text-aware modules sit under `std::text`, which is a directory with no module of its own (spec 2.6 allows `net/http.cove` without `net.cove`).[^module-names] The docs get one page per top-level name: `docs/std/string.md` and `docs/std/text.md`, the latter with a section per submodule.

`std::string` and `std::libc::string` both bind `string`, as `std::io` and `std::libc::io` both bind `io`. A file that needs both writes `import std::libc::string as cstring;`, the same advice as on [docs/std/io.md](docs/std/io.md).

### `std::string` passes on `size_t`, `std::text::utf8` passes on `uint32_t`

`std::string` starts with `export import std::libc::stddef { size_t };`, so `size_t n = s.len();` works with only `import std::string;`. `std::text::utf8` starts with `export import std::libc::stdint { uint32_t };`, the type of a code point. The prototype checked that a file importing both `std::io` and `std::string`, which both pass on `size_t`, compiles without a clash.

Neither `utf8` nor `ascii` re-exports `Str`. Their users import `std::string` themselves, for `string::view` and for `Str`'s methods (next decision).

### `Str` is two public fields plus `inline` methods

`struct Str { const char *data; size_t len; }`. The fields are the API: `s.len` and `s.data` are read directly, and `(Str){ p, n }` builds a view of any bytes. There is no `len()` method, since a method may not share a field's name (spec 3.4).

`data` must point to an object even when `len` is 0, because the methods pass it to `memcmp` and `memchr`, which C23 requires to get valid pointers. The empty view is `string::view("")`. A zero-initialized `Str` (`{}`) has a null `data` and is not valid input to the methods.[^null-data]

Methods take the `Str *self` every method gets (spec 3.1), so a method cannot be called on a `const Str` without the C compiler's discarded-qualifier warning. That is the open question "Const self" of spec 8, and the docs page says to declare `Str` variables without `const`.

### `string::view` measures a C string with `strlen`

`inline Str view(const char *text)` returns `(Str){ text, strlen(text) }`. For a string literal, the call is inlined and the C compiler folds `strlen` to a constant at `-O1` and above (checked with gcc 13.3 and clang 18: `view("hello").len` compiles to `mov $5`).[^literal-strlen] A literal with an embedded `\0` is cut there; write `(Str){ "a\0b", 3 }` for one.

### "Not found" is `string::NOT_FOUND`, `SIZE_MAX`

`find` and `find_byte` return the index of the first match, or `string::NOT_FOUND`. `NOT_FOUND` and `INLINE_CAPACITY` are enumerators of one anonymous `enum : size_t`, so they compare with `size_t` without a sign conversion.[^not-found]

### `cut` returns three values

`(Str, Str, bool) cut(Str separator)` splits at the first `separator`: the part before, the part after, and whether it was found. Without a match it returns the whole view, an empty view at its end, and `false`. This is Go's `strings.Cut`, and in Cove it reads `Str key, Str value, bool found = line.cut(view("="));` (spec 6.3).

### `String` is 32 bytes on 64-bit targets: inline up to 30 bytes, then the heap

`String` is a union of two layouts in four words (`4 * sizeof(size_t)` bytes): the heap layout (pointer, length, capacity, padding, tag byte) and the inline layout (one `char` array over all four words). Its last byte, `_tag`, holds the length while the bytes are inline, and `INLINE_CAPACITY + 1` once they are on the heap. Inline, the bytes and their terminator fit in the first `INLINE_CAPACITY + 1` bytes, so `INLINE_CAPACITY` is `4 * sizeof(size_t) - 2`: 30 on 64-bit targets, 14 on 32-bit ones.

| Contents | `_tag` | Bytes before `_tag` |
| --- | --- | --- |
| empty (`String s = {};`) | 0 | all zero, so byte 0 is the terminator |
| `"hi"` | 2 | `h`, `i`, `\0`, then whatever was there |
| 30 bytes | 30 | the 30 bytes, then `\0` at index 30 |
| 31 bytes or more, or after `reserve` beyond 30 | 31 | `_ptr`, `_len`, `_cap`, padding |

This is rapidstring's layout: a union of an inline buffer and a heap struct, with one tag byte shared by both. It is changed in one way: the tag counts the length, not the space left, so a zero-initialized `String` is a valid empty string and no constructor exists.[^layout] The tag has a byte of its own, so the layout is the same on any byte order.[^byte-order]

A `static_assert` in `string.cove` checks the layout: `sizeof(String) == 4 * sizeof(size_t)` and `offsetof(String, _tag) == sizeof(String) - 1`.

### Allocation: exact `reserve`, doubling `append`, a `bool` the caller must check

`bool reserve(size_t capacity)` makes room for `capacity` bytes plus the terminator, allocating exactly that, and returns `false` with the `String` unchanged when the allocation fails. `append` grows to the larger of the needed length and twice the capacity, rapidstring's growth factor. Both return `bool`, which is must-use like every Cove result (spec 6.1); no function aborts.[^allocation] `reserve` also returns `false` for a capacity above `PTRDIFF_MAX`, the largest object size, so `capacity + 1` cannot wrap to a tiny `malloc`.[^overflow]

The fast path of `append` (enough capacity: one `memcpy` and a length update) is `inline`; growing goes through `reserve`, which is exported and not `inline`. An `inline` body may call only exported functions of its module (spec 7.5), so `reserve` doubles as the slow path and there is no hidden helper.

### Views of a `String` are invalidated by growth, moves and `free`

`s.as_str()` and `s.data()` point into the `String`: into the struct itself while the bytes are inline. A call that may grow it (`append`, `append_byte`, `reserve`), `free`, or copying the struct elsewhere invalidates them. This includes appending a view of the string to itself; the docs show `s.reserve(2 * s.len())` first, after which `s.append(s.as_str())` cannot grow.[^self-append]

A `String` has one owner. Copying the struct copies the heap pointer, so only one copy may be changed or freed, as with any C struct that owns memory. `free()` releases the heap buffer and leaves the `String` empty, so it can be reused and a second `free()` does nothing.

### `Utf8` composes `Str`; `validate` is its only constructor

`struct Utf8 { compose Str bytes; }`, so `text.len`, `text.data` and every `Str` method are promoted (spec 5): `text.equals(…)`, `text.slice(…)` and `text.as_str()` work. A promoted method needs `impl Str` in scope, so the file imports `std::string` (spec 5.2, 3.5). Slicing returns a `Str`, since a slice at an arbitrary byte may not be valid UTF-8.

`(Utf8, bool) validate(Str s)` returns the longest valid prefix of `s` and whether it is all of `s`. On failure, `text.len` is the offset of the first invalid byte, as Rust's `valid_up_to`.[^validate] Cove cannot stop other code from writing `(Utf8){ … }`; the docs page says that only `validate` makes one.

### Decoding replaces invalid bytes with U+FFFD, one byte at a time

`(uint32_t, size_t) decode(Str s)` returns the first code point of `s` and its length in bytes. An invalid or truncated sequence gives `(utf8::REPLACEMENT, 1)`, and an empty `s` gives `(utf8::REPLACEMENT, 0)`, as Go's `utf8.DecodeRune`. A real U+FFFD in the input decodes as `(0xFFFD, 3)`, so `validate` tells them apart by the length. Valid means Unicode's well-formed byte sequences (Unicode 15.0, Table 3-7): no overlong forms, no surrogates, nothing above U+10FFFF.

`size_t count(Utf8 text)` counts the bytes that do not continue a sequence. That is the number of code points only for valid UTF-8, so it takes a `Utf8`. `size_t encode(uint32_t c, char *out)` writes 1 to 4 bytes and returns how many, encoding U+FFFD for a surrogate or a value above U+10FFFF.

### ASCII functions take `char` and ignore the locale

`ascii::is_digit(c)` and its siblings compare `c` against ASCII ranges, so any byte works, a negative `char` or a UTF-8 byte included. Unlike `ctype.h`, the result never depends on the locale, and a negative `char` is not undefined behaviour. `to_upper` and `to_lower` change only ASCII letters. The `Str` functions `equals_ignore_case` and `trim` use the same classes.

### Naming

Whole words in snake_case, as in `std::io` ([docs/std/io.md](docs/std/io.md)). `equals` and `compare` take the names of `std::ops`'s `Eq` and `Ord` methods ([plans/generic-bounds.md:41](plans/generic-bounds.md#L41)), so those trait impls can be added beside them once generic bounds land.[^compare-name]

---

## Public API

### `std::string` (`lib/std/string.cove`)

```cove
export import std::libc::stddef { size_t };

struct Str { const char *data; size_t len; }

enum : size_t {
    INLINE_CAPACITY = 4 * sizeof(size_t) - 2,   // 30 on 64-bit targets
    NOT_FOUND = SIZE_MAX,
};

struct String { /* private fields, see Internal Structure */ }

inline Str view(const char *text);

impl Str {
    inline Str as_str();
    inline bool equals(Str other);
    inline int compare(Str other);
    inline Str slice(size_t start, size_t end);
    inline bool starts_with(Str prefix);
    inline bool ends_with(Str suffix);
    inline size_t find_byte(char c);
    size_t find(Str needle);
    inline bool contains(Str needle);
    inline (Str, Str, bool) cut(Str separator);
}

impl String {
    inline size_t len();
    inline size_t capacity();
    inline char *data();
    inline Str as_str();
    bool reserve(size_t capacity);
    inline void set_len(size_t len);
    inline bool append(Str text);
    inline bool append_byte(char c);
    inline void clear();
    inline void free();
}
```

### `std::text::utf8` (`lib/std/text/utf8.cove`)

```cove
export import std::libc::stdint { uint32_t };
import std::string { Str };

struct Utf8 { compose Str bytes; }

enum : uint32_t { REPLACEMENT = 0xFFFD };

inline (uint32_t, size_t) decode(Str s);
(Utf8, bool) validate(Str s);
size_t count(Utf8 text);
inline size_t encode(uint32_t c, char *out);
```

### `std::text::ascii` (`lib/std/text/ascii.cove`)

```cove
import std::string { Str };

inline bool is_digit(char c);
inline bool is_upper(char c);
inline bool is_lower(char c);
inline bool is_alpha(char c);
inline bool is_alnum(char c);
inline bool is_hex_digit(char c);
inline bool is_space(char c);
inline char to_upper(char c);
inline char to_lower(char c);
bool equals_ignore_case(Str a, Str b);
Str trim(Str s);
```

### What each function does and costs

The cost column goes into the docs pages as written. "Inline" means the function is `inline` (spec 7.5).

| Function | Does | Cost |
| --- | --- | --- |
| `string::view(text)` | `(Str){ text, strlen(text) }` | inline; `strlen`, folded to a constant for a literal at `-O1` |
| `s.as_str()` | the view itself | inline; a copy of two words |
| `s.equals(t)` | same length and same bytes | inline; a length compare, then `memcmp` |
| `s.compare(t)` | negative, 0 or positive, byte order, a prefix first | inline; `memcmp` of the shorter length |
| `s.slice(start, end)` | bytes `start` to `end`; needs `start <= end <= s.len`, unchecked | inline; an add and a subtract |
| `s.starts_with(p)`, `s.ends_with(p)` | prefix or suffix test | inline; a compare, then `memcmp` |
| `s.find_byte(c)` | index of the first `c`, or `NOT_FOUND` | inline; `memchr` |
| `s.find(needle)` | index of the first match, or `NOT_FOUND`; an empty needle is found at 0 | `memchr` for the first byte, `memcmp` at each candidate; worst case `s.len * needle.len` |
| `s.contains(needle)` | `find(needle) != NOT_FOUND` | inline; `find` |
| `s.cut(sep)` | before, after, found | inline; `find` |
| `str.len()`, `capacity()`, `data()`, `as_str()` | as named; `data()` is null-terminated | inline; one branch on the tag |
| `str.reserve(n)` | capacity at least `n`; `false` and unchanged on failure | nothing if it fits; else exactly one `malloc` (leaving inline) or `realloc` of `n + 1` bytes |
| `str.set_len(n)` | sets the length to `n <= capacity()`, unchecked, and writes the terminator | inline; two stores |
| `str.append(t)` | appends `t`; `false` and unchanged on failure | inline; `memcpy` and two stores; when full, `reserve` of the larger of the needed length and twice the capacity |
| `str.append_byte(c)` | `append((Str){ &c, 1 })` | as `append` |
| `str.clear()` | `set_len(0)`, keeping the capacity | inline; two stores |
| `str.free()` | frees the heap buffer, leaves the `String` empty | inline; `free` when on the heap, then a 32-byte store |
| `utf8::decode(s)` | first code point and its length | inline; reads at most 4 bytes |
| `utf8::validate(s)` | longest valid prefix, whether all of `s` | one pass over `s`, no allocation |
| `utf8::count(text)` | code points of valid text | one pass, one compare per byte |
| `utf8::encode(c, out)` | 1 to 4 bytes into `out`, which has room for 4 | inline; at most 4 stores |
| `ascii::is_*(c)`, `to_upper(c)`, `to_lower(c)` | ASCII class or case | inline; one to four compares |
| `ascii::equals_ignore_case(a, b)` | same length and same bytes ignoring ASCII case | one pass, no allocation |
| `ascii::trim(s)` | `s` without leading and trailing ASCII whitespace | one scan from each end |

---

## Internal Structure

### `String`

Write the struct exactly like this. The fields start with `_` because they are private by convention (CODE_CONVENTIONS, "Naming collisions"); the docs page says not to touch them.

```cove
/** An owning byte string: see docs/std/string.md. A zero-initialized String is the empty string. */
struct String {
    union {
        struct {
            char *_ptr;                               // the heap buffer: _cap bytes, then the terminator
            size_t _len;                              // bytes in use, on the heap
            size_t _cap;                              // bytes the heap buffer holds before its terminator
            unsigned char _pad[sizeof(size_t) - 1];   // fills the fourth word up to _tag
            unsigned char _tag;                       // the length while inline; INLINE_CAPACITY + 1 on the heap
        };
        char _small[4 * sizeof(size_t)];              // the inline bytes and their terminator; the last is _tag
    };
}

static_assert(sizeof(String) == 4 * sizeof(size_t) && offsetof(String, _tag) == sizeof(String) - 1);
```

Every method that must know the mode tests `self._tag > INLINE_CAPACITY` (on the heap). The inline length is `self._tag`.

### `reserve` and `append`

`reserve(capacity)`:

1. If `capacity <= self.capacity()`, return `true`.
2. If `capacity > PTRDIFF_MAX`, return `false`.
3. On the heap: `realloc(self._ptr, capacity + 1)`; on failure return `false`; else store the new pointer.
4. Inline: `malloc(capacity + 1)`; on failure return `false`. Copy `self._tag + 1` bytes (the contents and terminator) from `self._small` **before** storing anything, since `_ptr`, `_len` and `_cap` overwrite the inline bytes. Then store `_ptr`, `_len` (the old `_tag`) and `_tag = INLINE_CAPACITY + 1`.
5. Store `_cap = capacity` and return `true`.

`append(text)`:

```cove
size_t len = self.len();
size_t capacity = self.capacity();

if (text.len > capacity - len) {
    size_t doubled = 2 * capacity;

    if (!self.reserve(len + text.len > doubled ? len + text.len : doubled)) {
        return false;
    }
}

memcpy(self.data() + len, text.data, text.len);
self.set_len(len + text.len);

return true;
```

`set_len(n)` writes `self.data()[n] = '\0'`, then stores `n` in `_len` on the heap or in `_tag` (cast to `unsigned char`) inline. `free()` calls `free(self._ptr)` when on the heap, then `*self = (String){};`. Inside an impl, the unqualified `free` is C's: a method is reached only through `.`, as `rewind(self)` in `impl File` shows.

### `find`

```cove
if (needle.len == 0) {
    return 0;
}

for (size_t i = 0; needle.len <= self.len - i; i++) {
    const char *at = memchr(self.data + i, needle.data[0], self.len - needle.len - i + 1);

    if (at == nullptr) {
        return NOT_FOUND;
    }

    i = (size_t)(at - self.data);

    if (memcmp(at, needle.data, needle.len) == 0) {
        return i;
    }
}

return NOT_FOUND;
```

`memchr` searches only the starts that leave room for the whole needle, so `i` never passes `self.len - needle.len` and `self.len - i` cannot wrap.

### `decode`

Read the bytes as `const unsigned char *b = (const unsigned char *)s.data;`. The rules, from Unicode 15.0 Table 3-7:

| First byte | Length `n` | Second byte must be | Example input | Result |
| --- | --- | --- | --- | --- |
| `00`–`7F` | 1 | — | `41` | `(0x41, 1)` |
| `80`–`C1` | invalid | — | `C0 AF` (overlong `/`) | `(REPLACEMENT, 1)` |
| `C2`–`DF` | 2 | `80`–`BF` | `C3 A9` | `(0xE9, 2)` |
| `E0` | 3 | `A0`–`BF` | `E0 80 80` (overlong) | `(REPLACEMENT, 1)` |
| `E1`–`EC`, `EE`–`EF` | 3 | `80`–`BF` | `E2 82 AC` | `(0x20AC, 3)` |
| `ED` | 3 | `80`–`9F` | `ED A0 80` (a surrogate) | `(REPLACEMENT, 1)` |
| `F0` | 4 | `90`–`BF` | `F0 9F 98 80` | `(0x1F600, 4)` |
| `F1`–`F3` | 4 | `80`–`BF` | `F1 80 80 80` | `(0x40000, 4)` |
| `F4` | 4 | `80`–`8F` | `F4 90 80 80` (above U+10FFFF) | `(REPLACEMENT, 1)` |
| `F5`–`FF` | invalid | — | `FF` | `(REPLACEMENT, 1)` |

Bytes after the second must be `80`–`BF` (`(b[i] & 0xC0) == 0x80`). Fewer than `n` bytes left is invalid: `E2 82` gives `(REPLACEMENT, 1)`. Check `n <= s.len` before reading `b[1]`. The code point starts as `b[0] & (0x7F >> n)` (`0x1F`, `0x0F`, `0x07` for `n` = 2, 3, 4) and takes 6 bits from each later byte: `c = c << 6 | (b[i] & 0x3F)`. Each hexadecimal constant gets a comment naming its role in Table 3-7, as CODE_CONVENTIONS requires for magic numbers.

`validate` walks `s` with `decode` and stops at the first `(REPLACEMENT, 1)`:

```cove
size_t i = 0;

while (i < s.len) {
    uint32_t c, size_t n = decode(s.slice(i, s.len));

    if (c == REPLACEMENT && n == 1) {
        return (Utf8){ .bytes = s.slice(0, i) }, false;
    }

    i += n;
}

return (Utf8){ .bytes = s }, true;
```

### Header comments

Each file starts with a comment in the form of [lib/std/io.cove:1-3](lib/std/io.cove#L1): what the module is, `see docs/std/<page>.md`, and that its thin functions are `inline` (spec 7.5).

---

## Ordered Implementation Steps

1. **Create `lib/std/string.cove`** with the header comment, the four imports (`export import std::libc::stddef { size_t };`, `import std::libc::stdint;` for `SIZE_MAX` and `PTRDIFF_MAX`, `import std::libc::string;`, `import std::libc::stdlib;`), `Str`, the anonymous `enum : size_t` (it needs its closing `;`, spec 7.2), `String` and its `static_assert`, `view`, `impl Str` and `impl String`, per Public API and Internal Structure. Give each function a `/** */` comment that states what it returns and, where it is not obvious, its precondition (`slice`, `set_len`) or cost. Check: `build/debug_checked/cove emit` of a scratch file that imports `std::string` and calls one method gives no diagnostic.
2. **Create `lib/std/text/utf8.cove`** with `export import std::libc::stdint { uint32_t };`, `import std::string { Str };`, `Utf8`, the `REPLACEMENT` enumerator (`enum : uint32_t { REPLACEMENT = 0xFFFD };`, with its `;`), `decode`, `validate`, `count` and `encode`. Check: as in step 1.
3. **Create `lib/std/text/ascii.cove`** with `import std::string { Str };` and the eleven functions. `is_space` is `c == ' ' || (c >= '\t' && c <= '\r')`, the six characters of C's `isspace` in the `"C"` locale. Check: as in step 1.
4. **Create `tests/run/std_string/main.cove` and `expected.txt`** covering the `std::string` cases of Expected Behaviour, printing with `io::printf`. Check: `make test` passes `run/std_string`.
5. **Create `tests/run/std_text/main.cove` and `expected.txt`** covering the `std::text::utf8` and `std::text::ascii` cases. Check: `make test` passes `run/std_text`.
6. **Create `tests/diagnostics/std_string_must_use/main.cove` and `expected.txt`** (Expected Behaviour, Must-use). Check: `make test` passes it.
7. **Create `docs/std/string.md` and `docs/std/text.md`** and add their index lines to [docs/std/README.md](docs/std/README.md) (Documentation Impact). Check: `make test` compiles their whole-file blocks.
8. **Update the rationale, tour, From C to Cove, README, CLAUDE.md and NOTES.md** (Documentation Impact). Check: `make test` passes, including the new tour block; `grep -n 'std::string' README.md docs/tour.md docs/rationale.md docs/from-c.md CLAUDE.md NOTES.md` shows each file.
9. **Count the budget.** `grep -cvE '^\s*$|^\s*//' lib/std/string.cove lib/std/text/utf8.cove lib/std/text/ascii.cove` must sum to at most 250, and `wc -l` of the three to at most 500. `git diff --stat main -- src` must be empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/string.cove` |
| Create | `lib/std/text/utf8.cove` |
| Create | `lib/std/text/ascii.cove` |
| Create | `tests/run/std_string/main.cove` |
| Create | `tests/run/std_string/expected.txt` |
| Create | `tests/run/std_text/main.cove` |
| Create | `tests/run/std_text/expected.txt` |
| Create | `tests/diagnostics/std_string_must_use/main.cove` |
| Create | `tests/diagnostics/std_string_must_use/expected.txt` |
| Create | `docs/std/string.md` |
| Create | `docs/std/text.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases are unit-testable through the run tests, which compile the generated C with `-pedantic-errors -Werror`. "On 64-bit" values assume `sizeof(size_t) == 8`, which the test machine has.

### `std::string`: `Str` (`tests/run/std_string/`)

| Call | Result |
| --- | --- |
| `view("hello").len` | 5 |
| `view("").len` | 0 |
| `view("abc").equals(view("abc"))` | true |
| `view("abc").equals(view("abd"))`, `view("ab").equals(view("abc"))` | false, false |
| `view("ab").compare(view("abc"))`, `view("abd").compare(view("abc"))`, `view("abc").compare(view("abc"))` | negative, positive, 0 |
| `view("hello").slice(1, 4)` | `"ell"` |
| `view("hello").starts_with(view("he"))`, `.ends_with(view("lo"))`, `.starts_with(view("hello!"))` | true, true, false |
| `view("hello world").find(view("o w"))` | 4 |
| `view("aab").find(view("ab"))` | 1 (a partial match at 0 does not stop the search) |
| `view("abc").find(view(""))`, `view("").find(view(""))` | 0, 0 |
| `view("abc").find(view("abcd"))`, `view("abc").find(view("x"))` | `NOT_FOUND`, `NOT_FOUND` |
| `view("hello").find_byte('l')`, `.find_byte('z')` | 2, `NOT_FOUND` |
| `view("").contains(view(""))`, `view("abc").contains(view("bc"))`, `view("abc").contains(view("cb"))` | true, true, false |
| `view("key=value").cut(view("="))` | `"key"`, `"value"`, true |
| `view("a=b=c").cut(view("="))` | `"a"`, `"b=c"`, true |
| `view("novalue").cut(view("="))` | `"novalue"`, `""`, false |
| `view("x").as_str().len` | 1 |

### `std::string`: `String` (`tests/run/std_string/`)

| Steps | Result |
| --- | --- |
| `String s = {};` | `sizeof(String)` 32 on 64-bit, `s.len()` 0, `s.capacity()` 30 on 64-bit (`INLINE_CAPACITY`), `s.data()` is `""` |
| append 30 bytes to an empty `String` | true; `len()` 30, `capacity()` 30 (still inline) |
| then `append_byte('!')` | true; `len()` 31, `capacity()` 60 (the larger of 31 and 2 × 30), `data()` ends in `!` and is null-terminated |
| `reserve(10)` on an empty `String` | true; `capacity()` 30, unchanged |
| `reserve(100)` on a `String` holding `"abc"` | true; `capacity()` 100 exactly, `data()` still `"abc"` |
| append `"abcdefghij"`, then three times `reserve(2 * len())` and `append(as_str())` | true each time; `len()` 80, first 12 bytes `abcdefghijab` |
| `reserve(64)`, `snprintf(data(), capacity() + 1, "%d-%d", 12, 34)`, `set_len(5)` | `data()` `"12-34"`, `len()` 5 |
| `clear()` on a heap `String` | `len()` 0, `data()` `""`, `capacity()` unchanged |
| `free()`, then `free()` again | no crash; `len()` 0, `capacity()` 30; a later `append` works |
| `reserve(SIZE_MAX)` on a `String` holding `"abc"` | false (above `PTRDIFF_MAX`); `len()` 3, `data()` `"abc"` |
| `reserve((size_t)PTRDIFF_MAX)` on a `String` holding `"abc"` | false (`malloc` fails); `len()` 3, `data()` `"abc"` |
| a struct with a `String` member, initialized `{ .id = 1 }` | the member is empty and `append` works on it |

### `std::text::utf8` (`tests/run/std_text/`)

Write the inputs with `\x` escapes. The `decode` cases are the table in Internal Structure, plus:

| Call | Result |
| --- | --- |
| `decode(view(""))` | `(REPLACEMENT, 0)` |
| `decode(view("\xE2\x82"))` | `(REPLACEMENT, 1)` (truncated) |
| `decode(view("\xEF\xBF\xBD"))` | `(0xFFFD, 3)` (a real U+FFFD) |
| `validate(view("h\xC3\xA9llo \xE2\x82\xAC"))` | true; `len` 10; `count` 7 |
| `validate(view("ab\xC0\xAF"))` | false; the prefix `"ab"`, `len` 2 |
| `validate(view("ok\xE2\x82"))` | false; `len` 2 |
| `validate(view(""))` | true; `len` 0; `count` 0 |
| `validate(view("\xEF\xBF\xBD"))` | true; `len` 3 |
| a valid `Utf8 text`: `text.equals(view(…same bytes…))`, `text.slice(1, 3).len`, `text.as_str().len` | true, 2, the byte length |
| `encode(0x41, out)`, `encode(0xE9, out)`, `encode(0x20AC, out)`, `encode(0x1F600, out)` | 1 `41`; 2 `C3 A9`; 3 `E2 82 AC`; 4 `F0 9F 98 80` |
| `encode(0xD800, out)`, `encode(0x110000, out)` | 3 `EF BF BD`; 3 `EF BF BD` |
| decoding every code point of `"Gr\xC3\xBC\xC3\x9F" "e"`, appending each one's `encode` to a `String` | the `String` equals the input |

### `std::text::ascii` (`tests/run/std_text/`)

| Call | Result |
| --- | --- |
| `is_digit('5')`, `is_digit('a')` | true, false |
| `is_alpha('q')`, `is_alpha('Q')`, `is_alpha((char)0xC3)` | true, true, false |
| `is_alnum('_')`, `is_hex_digit('F')`, `is_hex_digit('g')` | false, true, false |
| `is_space('\v')`, `is_space('\r')`, `is_space('x')` | true, true, false |
| `is_upper('A')`, `is_lower('A')` | true, false |
| `to_upper('q')`, `to_upper('1')`, `to_lower('Q')`, `to_lower((char)0xC3)` | `'Q'`, `'1'`, `'q'`, `(char)0xC3` |
| `equals_ignore_case(view("HeLLo"), view("hello"))`, `(view("hello"), view("help!"))`, `(view("a"), view("ab"))` | true, false, false |
| `trim(view("  hi \n"))`, `trim(view("   "))`, `trim(view("x"))` | `"hi"`, `""`, `"x"` |

### Must-use (`tests/diagnostics/std_string_must_use/`)

`main.cove` imports `std::string { Str, String }`, `std::text::utf8` and `std::text::ascii`, and calls as statements, one per line: `s.append(v)`, `s.append_byte('x')`, `s.reserve(64)`, `s.clear()`, `s.set_len(0)`, `v.find(v)`, `v.cut(v)`, `string::view("x")`, `utf8::validate(v)`, `ascii::trim(v)` and `s.free()`. `expected.txt` holds one warning per non-`void` call and none for `clear`, `set_len` and `free`, in the form the prototype printed:

```text
main.cove:9:7: warning: result of 'append()' is unused; cast it to (void) to discard it (spec 6)
main.cove:16:5: warning: result of 'string::view()' is unused; cast it to (void) to discard it (spec 6)
```

Generate the file from the real output and check that it lists exactly eight warnings.

### Unchanged

Every existing test passes. `std::io`, `std::libc` and their docs are untouched apart from the index lines.

---

## Verification

- `make` then `make test`: all tests pass, including the three new ones and the whole-file blocks of the new and changed docs.
- Run `tests/run/std_string/main.cove` and `tests/run/std_text/main.cove` with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all`: same output, no report. The prototype passed this.
- Run both with `--cflag -Wall --cflag -Wextra --cflag -Werror`: no diagnostic.
- Constant folding: `cove emit` a file holding `size_t f(void) { return string::view("hello").len; }`, compile its `main.c` with `gcc -std=c2x -O1 -S`, and check that `main__f` is `movl $5, %eax`.
- Budget: step 9.
- `git diff --stat main -- src docs/spec.md` is empty.

---

## Documentation Impact

CLAUDE.md requires, for a std change: the module's `docs/std/` page and an index line, the README feature list, and the tour, rationale and From C to Cove where they cover it. The spec does not change.

- **`docs/std/string.md` (new)**, laid out as [docs/std/io.md](docs/std/io.md): a back link `[The standard library](README.md)`, an intro paragraph (bytes, conventionally UTF-8; `Str` a view, `String` owning and null-terminated, inline up to `INLINE_CAPACITY` bytes; the names passed on), this whole-file example, then tables and bullets.

  ```cove
  // words.cove
  import std::io;
  import std::string { Str, String, view };

  int main() {
      Str rest = view("alpha,beta,gamma");
      String line = {};

      while (rest.len > 0) {
          Str word, Str after, _ = rest.cut(view(","));

          if (!line.append(word) || !line.append_byte(' ')) {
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

  Tables: names (`Str`, `String`, `INLINE_CAPACITY`, `NOT_FOUND`, `size_t`), functions, methods of `Str`, methods of `String`, each with the Cost column of Public API and a Result column (must use, or nothing for `void`). Bullets: errors (`false` and the `String` unchanged, must-use, no abort); `data` never null, the empty view is `view("")`; a `const Str` receiver gets the C compiler's warning (spec 8, Const self); the layout table of Internal Structure, and that the `_` fields are private; one owner per `String`, `free` leaves it empty; views invalidated by growth, moves and `free`, with the `reserve` before self-append; `std::libc::string` also binds `string`, so `import std::libc::string as cstring;`; the method names are taken on `Str` and `String` program-wide (spec 3.2); `view` folds for a literal, and an embedded `\0` needs `(Str){ … }`.
- **`docs/std/text.md` (new)**, same layout, with `## std::text::utf8` and `## std::text::ascii`. One whole-file example:

  ```cove
  // letters.cove
  import std::io;
  import std::string { Str, view };
  import std::text::utf8;
  import std::text::ascii;

  int main() {
      utf8::Utf8 text, bool ok = utf8::validate(view("Grüße, World"));

      if (!ok) {
          return 1;
      }

      size_t letters = 0;

      for (Str rest = text.bytes; rest.len > 0;) {
          uint32_t c, size_t n = utf8::decode(rest);
          letters += c < 0x80 && ascii::is_alpha((char)c);
          rest = rest.slice(n, rest.len);
      }

      io::printf("%zu bytes, %zu code points, %zu ASCII letters\n", text.len, utf8::count(text), letters);

      return 0;
  }
  ```

  It prints `14 bytes, 12 code points, 8 ASCII letters`. Bullets: `Utf8` is made only by `validate`; promoted `Str` methods need `import std::string;`; `decode`'s replacement rule and Table 3-7; `count` needs valid text; `encode` needs room for 4 bytes; ASCII functions ignore the locale and accept any `char`, unlike `ctype.h`.
- **[docs/std/README.md](docs/std/README.md)**: after line 12, add `- [`std::string`](string.md), byte strings: the view `Str` and the owning, null-terminated `String`.` and `- [`std::text`](text.md), text over byte strings: `std::text::utf8` and `std::text::ascii`.`
- **[docs/rationale.md](docs/rationale.md), "The standard library" (line 367)**: the first paragraph also lists `std::string` and `std::text`. Add to **Why** two sentences: strings are bytes, conventionally UTF-8, with a checked `Utf8` made by validation; a `String` is always null-terminated and keeps short contents inline, and a failed allocation returns `false`, which must-use makes the caller check. Add to **Not chosen**: a string type per encoding or a trait over encodings (conversion functions instead); aborting on a failed allocation, as rapidstring's unchecked growth effectively does; an allocator parameter, which waits for generics and containers.
- **[docs/tour.md](docs/tour.md), section 7**: after the `notes.cove` block that ends at line 350, add a bullet **Strings:** `import std::string;` gives `Str`, a view of bytes, and `String`, which owns them and is null-terminated; growth returns `false` when memory runs out; `std::text::utf8` and `std::text::ascii` work on `Str`; link [the reference](std/string.md). Add no whole-file block; the reference pages carry the examples. In section 9, line 429, list `std::string` and `std::text` too.
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after line 136, add rows, each linking `[The standard library](rationale.md#the-standard-library)`: `char *buf` grown with `malloc`, `realloc` and `strcat` → `String` with `append`, `import std::string;`; `strncmp(s, p, strlen(p)) == 0` → `s.starts_with(p)` on a `Str`; `isdigit((unsigned char)c)` → `ascii::is_digit(c)`, `import std::text::ascii;`.
- **[README.md](README.md), line 67**: `std::libc`, `std::io`, `std::string` and `std::text`.
- **[CLAUDE.md](CLAUDE.md), "Decisions already made"**: after the `std::io` bullet (line 45), add: "Strings (user decisions, 2026-11-21): `std::string` (`lib/std/string.cove`) holds `Str`, a view (`data`, `len`, never assumed terminated), and `String`, an owning byte string written in Cove (rapidstring's techniques, not its code), always null-terminated, 32 bytes on 64-bit with up to 30 bytes inline and a zero-initialized `String` empty; strings are bytes, conventionally UTF-8, with no trait over encodings; a failed allocation returns `false`, which the caller must use, and nothing aborts; `malloc`, `realloc` and `free` only until an allocator interface comes with generics. `std::text::utf8` has `Utf8` (`compose Str bytes;`), made only by `validate`, and `std::text::ascii` locale-free ASCII classes."
- **[NOTES.md](NOTES.md)**: in the status paragraph (line 7), add `std::string` and `std::text` to the standard library sentence, and add a row to the plan table for this plan when it is merged.

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **An anonymous `enum` needs its `;`.** Without it, the next declaration is read as its declarator ("expected a name"), since an unnamed type keeps C syntax (spec 7.2). Both anonymous enums end in `};`.
- **A misspelled Cove type in a test reaches the C compiler.** `Utf8 text` without `utf8::` is an unknown name to Cove and fails only in C; write `utf8::Utf8` or import it with a list.
- **gcc 13 takes `-std=c2x`, not `-std=c23`,** for the manual folding check; `cove` already passes the right flag itself.
- **`set_len` and `slice` check nothing.** A test must not call them out of range; the docs state each precondition.
- **The 32-bit layout is untested** here, since the machine has no 32-bit libc; the `static_assert` catches a layout that does not fit.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove): the precedent for structure, comments, `export import` and `inline` methods.
- [docs/std/io.md](docs/std/io.md) and [docs/std/README.md](docs/std/README.md): the page layout and the index.
- [docs/spec.md](docs/spec.md) sections 3.4 (calls, fields against methods), 5 (compose and promotion), 6.1–6.4 (must-use, multiple return values), 7.2 (unnamed types) and 7.5 (inline copies).
- [tests/run/std_io/main.cove](tests/run/std_io/main.cove) and [tests/diagnostics/std_io_must_use/main.cove](tests/diagnostics/std_io_must_use/main.cove): the test style to copy.
- [tests/run.sh](tests/run.sh): the strict C flags and how doc blocks are compiled.

---

## Non-Goals

- **String literal sugar.** A `Str` from a literal without `strlen` at `-O0`, and with embedded `\0`, needs a language change: a literal form, or a way for a module to export a macro (macros never cross modules, spec 2.4). This is an open question for the user; the plan works with `string::view`.
- **An `AsStr` trait.** Each type has an `as_str()` method (`Utf8` through promotion); the trait belongs with generic bounds ([plans/generic-bounds.md](plans/generic-bounds.md)).
- **`std::ops` impls** (`Eq`, `Ord`) for `Str`: they come with generic bounds, beside the inherent `equals` and `compare`.
- **Formatting into a `String`** (`append_format` over `vsnprintf`), splitting iterators, replacing, and case-converting a whole `String`: not asked for.
- **UTF-16 and UTF-32 conversion:** the user's decision 2.
- **External accelerators** (simdutf), an allocator interface, generics, containers and a `cove doctor` check: out of scope by the user's brief.
- **Enforcing that only `validate` makes a `Utf8`:** Cove has no private fields or constructors.

---

## Notes

[^prototype]: All three modules were written in a scratch system directory (`COVE_HOME`) and run with `build/debug_checked/cove`, built from the current `src/`. Checked: anonymous structs inside an anonymous union in a Cove struct, with `sizeof(size_t)` in array bounds; `static_assert` with `offsetof` on a Cove struct; an anonymous `enum : size_t` with `SIZE_MAX`; `inline` methods calling an exported non-`inline` method; `inline` functions and methods with a return type list (`decode`, `cut`), called from another module; `compose Str bytes;` with `Str` from another module, and promoted methods; must-use warnings; `free(self._ptr)` inside `impl String` reaching C's `free`; `std::io` and `std::string` both passing on `size_t`. The output matched the expected values under gcc 13.3 with `-Wall -Wextra -pedantic-errors -Werror`, and under clang 18 with ASan and UBSan. The prototype came to 132 + 70 + 32 code lines without doc comments.

[^module-names]: `std::str` beside `std::string` was rejected: a `String` returns `Str` views, so every user would import both, and two pages would repeat each other. `std::text` for `Str` and `String` was rejected because the user decided strings are bytes, not text; `text` then names what interprets bytes as characters.

[^null-data]: Accepting a null `data` with length 0 would need a guard before each `memcmp`, `memchr` and `memcpy`, and `NULL + 0` in `slice` is undefined behaviour in C as well. The zero-cost rule favours stating the C23 precondition, as `memcmp` itself does, over a check in every call. Every view the library makes (`view`, `as_str`, `slice` of a valid view) has a non-null `data`.

[^literal-strlen]: A macro using `sizeof("lit") - 1` cannot be exported, because macros never cross module boundaries (spec 2.4), and std modules have no C header of their own to carry one. At `-O0` the call is a real `strlen`, which is what a C string costs.

[^not-found]: Returning `s.len` for "not found" was rejected: an empty needle in an empty view is found at 0, which equals `s.len`, so `contains` would answer wrongly. A return type list such as `(size_t, bool)` cannot appear in a condition (spec 6.4), so `if (s.find(x) != NOT_FOUND)` would become two statements. `SIZE_MAX` is never a valid index, because no object is that large.

[^layout]: The user proposed the fbstring layout: 24 bytes, 23 inline, the last byte counting the space left so that it becomes the terminator when the buffer is full. rapidstring keeps the same "space left" byte in a 32-byte union with 31 inline. Counting the space left means an all-zero struct reads as a full string of 31 zero bytes, so every `String` would need a constructor call before use, and a `String` member of a zeroed struct would be invalid. Counting the length costs one inline byte (30 instead of 31) and makes `String s = {};`, `= { .id = 1 }` and `calloc` all give empty strings, which is how C code initializes structs.

[^byte-order]: In fbstring's 24-byte layout the heap mode needs a flag in the last byte, which is also a byte of the capacity word; which byte that is depends on the byte order, so fbstring shifts the capacity differently on little- and big-endian targets. Giving the tag a byte of its own, after the padding, costs 8 bytes per `String` and removes that code. The 32-byte size is also what rapidstring and libstdc++'s `std::string` use.

[^allocation]: rapidstring never checks its allocations and tells callers to inspect `errno`; the user decided that a failed allocation returns an error the caller must check. A `bool` is enough because the only failure is memory. `[[discardable]]` is not used anywhere, so ignoring `append`'s result warns, and `-Werror` makes it an error.

[^overflow]: `append` cannot overflow before `reserve`: the needed length is the sum of two object sizes, each at most `PTRDIFF_MAX`, and twice a capacity that `reserve` limited to `PTRDIFF_MAX` is at most `SIZE_MAX - 1`. Only a direct `reserve(SIZE_MAX)` could wrap `capacity + 1` to 0, which the `PTRDIFF_MAX` check stops. That check runs only on the growing path, after the capacity test.

[^self-append]: Handling self-append inside `append` would need a pointer comparison against the string's own buffer, which C defines only within one object, on every growing call. C++'s `std::string` pays for it; Rust forbids it at compile time. The `reserve` first rule costs nothing and the docs show it. After `reserve`, the source `[0, len)` and the destination `[len, 2 * len)` do not overlap, so `memcpy` is correct.

[^validate]: The user proposed `(Utf8, Error) validate(Str s)`. The only information a failure has is where the valid bytes end, so a `bool` with the prefix as the `Utf8` gives it without an error type. A separate `bool valid(Str)` was left out to keep one constructor; `Utf8 t, bool ok = utf8::validate(s);` is one statement.

[^compare-name]: The bounds plan's `Eq::equals` and `Ord::compare` take `const Self *other`. These inherent methods take `Str` by value, since a view is two words and `&view("x")` is not an lvalue. An inherent method and a trait method may share a name, and `.` calls the inherent one (spec 3.4), so adding the trait impls later breaks no call.

---

## Implementation Notes

- The ASan and UBSan run of `tests/run/std_string` needs `ASAN_OPTIONS=allocator_may_return_null=1`: the plan's `reserve((size_t)PTRDIFF_MAX)` case makes `malloc` fail on purpose, and ASan aborts on an allocation that large by default. Output is otherwise identical and clean. The plan's Verification line did not say so.
- Test inputs and docs follow the plan; `std::libc::io` (not a `stdio` module) supplies `snprintf` to the test, imported `as cio` because `std::io` also binds `io`.
- The audit found that `encode`'s unparenthesized `a && b || c` failed `-Wall -Wextra -Werror` (gcc and clang-18) in every module importing `std::text::utf8`, since the inline copy lands in the header. Fixed by parenthesizing. Invariant: every `lib/std` module must compile warning-free under `-Wall -Wextra -Werror -O2` with both compilers, which `tests/run.sh` now checks with `cc` (`-Wall -Wextra` were added to its flags on the base branch `feature/strict-test-warnings`) but not with clang; the check was run by hand on both run tests: `cove run --cc <gcc|clang-18> --cflag -Wall --cflag -Wextra --cflag -Werror --cflag -O2 tests/run/<t>/main.cove`.
