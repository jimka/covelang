---
depends-on: [std-error, std-mem, std-vec, const-self]
---

# std::string on std's Allocators and Errors — Implementation Plan

## Overview

`String` in [lib/std/string.cove](lib/std/string.cove) moves to the new std foundations: it takes its memory from a `const Allocator *` of `std::mem` (`plans/std-mem.md`), and its growing methods return an `Error` of `std::error` (`plans/std-error.md`) instead of `bool`, which `std::string` passes on as `string::Error`. A null allocator means `mem::heap`, so a zero-initialized `String` is still a usable empty string. `String::make(alloc)` makes one with another allocator, as `Vec<T>::make` does (`plans/std-vec.md`). `String` stays 32 bytes on 64-bit targets, and its inline capacity drops from 30 to 22 bytes to hold the allocator pointer. `reserve` grows through `std::vec`'s shared `grow()`. `Str` and `std::text` do not change.

The work updates the one library file, its two tests that grow strings, the reference page [docs/std/string.md](docs/std/string.md), and short passages of the tour, the rationale, CLAUDE.md, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes: this is library work only. The design was checked with a prototype on the prototypes of `std::error`, `std::mem`, `std::mem::arena` and `std::vec` from the `std-vec` planning, built with the compiler from `main` at 8e643f7.[^prototype]

**Budget: 0 lines of `src/`.** In `lib/std/string.cove`, at most 60 lines added or rewritten, of which at most 45 are code (lines that are neither blank nor comments, braces included). The file stays at or under 140 code lines and 240 lines in all; today it has 133 and 226, and the prototype has 135 and 229. Tests change by about 60 lines, docs by about 70.

---

## Decisions Made by the User

Made on 2026-11-22; not open, except what is marked as a plan choice (relabelled 2026-11-22).

1. `String` stays 32 bytes on 64-bit targets and stores a `const Allocator *`. The inline capacity drops from 30 to 22 bytes to make room.
2. A null allocator pointer means `mem::heap`, so a zero-initialized `String` stays a usable empty string (the 2026-11-21 rule). `String::make(alloc)` makes a `String` with a given allocator, mirroring `Vec::make`.
3. Growing methods return `Error`, `error::OUT_OF_MEMORY` on failure, instead of `bool`. They stay must-use; nothing aborts. ROADMAP.md's open question "Strings and `std::error`" is settled by this.
4. Plan choice, not the user's and open to change (relabelled 2026-11-22; the user was not asked): apply the measured container rules where they help: the growth path is a separate non-inlined function that takes and returns values. Reuse `std::vec`'s `grow()` if its signature fits. Change only what helps.
5. Plan choice, not the user's and open to change (relabelled 2026-11-22; the user was not asked): inline small compares and copies for `Str` (equality, comparison, append of short data) only if a quick measurement with gcc 13 and clang 18 at `-O2` shows a gain; otherwise drop them and say so.
6. Std style: private fields with methods, constants uppercase, types CamelCase, functions snake_case.
7. The allocator is stored as a `uintptr_t` whose bit 0 is the heap flag (decision "The allocator word carries the heap flag in bit 0"), accepted after review.
8. Plan choice, not the user's and open to change (relabelled 2026-11-22; the user was not asked): both measured speed changes are dropped after the measurements: growth by values inlined into `append` (decision "`reserve` stays out of line and calls `vec::grow`; `append` stays small") and inline short compares and copies (decision "No inline small compares or copies").
9. Every std module whose API returns an `Error` passes it on: `std::string` writes `export import std::error { Error };`, as `std::io` does, so `string::Error` works and `s.append(t).failed()` needs no other import.

---

## Architecture Decisions

### Follow `std::vec`'s container shape

`String` takes the conventions `plans/std-vec.md` sets for containers: a `const Allocator *` that is null for `mem::heap`, read as `alloc ?? &mem::heap` only on the growth and free paths; `static Self make(const Allocator *alloc)` with a designated initializer; growth returning `(Error){ error::OUT_OF_MEMORY, error::STD }` and leaving the container unchanged on failure; and a `free()` that keeps the allocator so the container is reusable. The module keeps its own shape ([lib/std/string.cove:1](lib/std/string.cove#L1)): listed re-export of `size_t`, an anonymous `enum : size_t` for the constants, `_` private fields, `inline` thin methods, a layout `static_assert`.

### The allocator word carries the heap flag in bit 0

```cove
struct String {
    uintptr_t _alloc;    // the const Allocator *, null for mem::heap; bit 0 is set while the bytes are on the heap
    union {
        struct {
            char *_ptr;     // the block: _cap bytes, then the terminator
            size_t _len;    // bytes in use, on the heap
            size_t _cap;    // bytes the block holds before its terminator
        };
        struct {
            char _small[3 * sizeof(size_t) - 1];    // the inline bytes and their terminator
            unsigned char _tag;                     // the length while inline
        };
    };
}
```

The first word holds the allocator pointer as a `uintptr_t`. Bit 0 tells which layout the other three words hold. An `Allocator` is a struct of two pointers, so its address is a multiple of at least 2 and bit 0 of a real pointer is always 0.[^layout]

| Contents | `_alloc` | Last byte, `_tag` | The three words after `_alloc` |
| --- | --- | --- | --- |
| zero-initialized (`String s = {};`) | 0 | 0 | all zero, so byte 0 of `_small` is the terminator |
| `String::make(&al)`, then `"hi"` appended | `&al` | 2 | `h`, `i`, `\0`, then whatever was there |
| 22 bytes | the allocator | 22 | the 22 bytes, then `\0` at index 22 |
| 23 bytes or more, or after `reserve` beyond 22 | the allocator, plus 1 | part of `_cap` | `_ptr`, `_len`, `_cap` |

`INLINE_CAPACITY` becomes `3 * sizeof(size_t) - 2`: 22 on 64-bit targets, 10 on 32-bit ones. The fast-path methods test `(self._alloc & 1) != 0` where they tested `self._tag > INLINE_CAPACITY`, at the same cost: one load and one test. The bit is written as the literal `1` with the field's comment as its documentation.[^literal-bit] The allocator itself is `(const Allocator *)(self._alloc & ~(uintptr_t)1)`, read only in `reserve` and `free`.

The `static_assert` keeps `sizeof(String) == 4 * sizeof(size_t)` and `offsetof(String, _tag) == sizeof(String) - 1`, and a second one checks `alignof(Allocator) > 1`, the rule the flag rests on.

### `reserve` stays out of line and calls `vec::grow`; `append` stays small

The fast path keeps today's shape: `append` is `inline` and makes one call, to `reserve`, only when the bytes do not fit. `reserve` stays an ordinary exported function that takes `self`. Its body calls `std::vec`'s `[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size)` with element size 1:

| String before `reserve(n)` | `data` | `len` | `cap` | `need` | What `grow` does |
| --- | --- | --- | --- | --- | --- |
| inline, 5 bytes | `_small` | 6 (the bytes and the terminator) | 0 | `n + 1` | allocates `n + 1` bytes and copies the 6 |
| on the heap, capacity 100 | `_ptr` | `_len + 1` (unused) | 101 | `n + 1` | resizes the block from 101 to `n + 1` bytes |

The measured rule does not carry over to `String` (plan choices 4 and 8, not the user's): an inlined growth path that passes values made gcc stop inlining `append`, which ran 1.4 to 1.6 times slower, and clang gained 1.1 to 1.3 times.[^grow-measured] A `String`'s inline bytes are inside the struct, so `data()` takes the struct's address and its fields cannot stay in registers anyway. `reserve` therefore keeps taking `self`; only its body changes, to reuse `grow`. `append`'s doc comment says its body is kept small so that C compilers inline it.

`reserve` first returns `OUT_OF_MEMORY` for a capacity of `PTRDIFF_MAX` or more, which keeps `capacity + 1` from wrapping to 0 before it reaches `grow`.

### No inline small compares or copies

These are plan choices 5 and 8, not the user's. `Str::equals`, `compare`, `starts_with`, `ends_with` and `String::append` keep calling `memcmp` and `memcpy` for every length. Measured with gcc 13.3 and clang 18.1 at `-O2`, none of the short-length paths helped in the form Cove allows:[^small-measured]

| Path for lengths up to 16 bytes | gcc 13 | clang 18 |
| --- | --- | --- |
| equality by two overlapping words, then `memcmp` | 0.87 to 1.02 times | 1.04 to 1.09 times |
| equality or ordering by a byte loop | 0.47 to 0.88 times | 0.51 to 0.65 times |
| append by overlapping words, inside `append` | 0.59 to 0.86 times: `append` is no longer inlined | 0.97 to 1.08 times |

### `std::string` passes on `Error`

`std::string` writes `export import std::error { Error };` (user decision 9), as `std::vec` does. Its importers reach `string::Error`, and `impl Error` passes on with the re-export, so a file that only tests `.failed()` needs no other import (spec 2.2, 3.5); one that names a code or calls `error::message` imports `std::error`. In `string.cove`, the line binds `Error` and the module name `error`, so bodies write `error::OUT_OF_MEMORY` and `error::STD`.

`std::vec` and `std::mem` pass on `Error` too. `std::string` imports `std::vec` whole and `std::mem` with the list `{ Allocator }`, so neither binds `Error` a second time: a name bound by two imports of one file is an error even when both name the same declaration. `std::text` uses no `String` method, so it does not change.

---

## Public API

### `std::string` (`lib/std/string.cove`)

Only `String` and `INLINE_CAPACITY` change. Signatures are written as they stand after `const-self`, which already made `len`, `capacity` and `as_str` const.

```cove
export import std::libc::stddef { size_t };    // unchanged
export import std::error { Error };            // new

enum : size_t {
    INLINE_CAPACITY = 3 * sizeof(size_t) - 2,    // 22 on 64-bit targets; was 4 * sizeof(size_t) - 2
    NOT_FOUND = SIZE_MAX,                        // unchanged
};

struct String { /* private: _alloc, then _ptr, _len, _cap or _small, _tag */ }

impl String {
    static inline Self make(const Allocator *alloc);    // new
    inline size_t len() const;
    inline size_t capacity() const;
    inline char *data();
    inline Str as_str() const;
    Error reserve(size_t capacity);                     // was bool
    inline void set_len(size_t len);
    inline Error append(Str text);                      // was bool
    inline Error append_byte(char c);                   // was bool
    inline void clear();
    inline void free();
}
```

### What each changed method does and costs

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `String::make(alloc)` | an empty `String` that allocates from `alloc`; null means `mem::heap` | inline; one store | must use |
| `len()`, `capacity()`, `data()`, `as_str()` | as before | inline; one test of bit 0 of `_alloc` | must use |
| `reserve(n)` | capacity at least `n`; `OUT_OF_MEMORY` or the allocator's `Error`, and no change, on failure | nothing if it fits; else a call of `vec::grow`: the allocator's `allocate` of `n + 1` bytes and a copy of the inline bytes when leaving inline, or its `resize` to `n + 1` bytes | must use |
| `append(t)`, `append_byte(c)` | as before; the `Error` of `reserve` on failure, with no change | inline; `memcpy` and two stores; when full, `reserve` of the larger of the needed length and twice the capacity | must use |
| `free()` | gives the block back to its allocator, if on the heap, and leaves the `String` empty with the same allocator | inline; the allocator's `free` when on the heap, then a 32-byte store | |

---

## Internal Structure

### Imports

Lines 4–7 become:

```cove
export import std::libc::stddef { size_t };
// Importers get string::Error, the result of every growth, with its methods.
export import std::error { Error };
import std::libc::stdint;
import std::libc::string;
import std::mem { Allocator };
import std::vec;
```

`std::libc::stdlib` goes: nothing calls `malloc`, `realloc` or `free` any more. `std::libc::stdint` stays for `SIZE_MAX`, `PTRDIFF_MAX` and `uintptr_t`. `import std::mem { Allocator };` also reaches `mem::heap` as `mem::heap`.

### The layout block

Replace lines 15–37 (the enum, `String`'s doc comment, the struct and the `static_assert`) with the enum of Public API, whose `INLINE_CAPACITY` comment reads `// the bytes a String keeps inline: three words, less the length and the terminator`, the struct of the decision "The allocator word carries the heap flag in bit 0", and:

```cove
static_assert(sizeof(String) == 4 * sizeof(size_t) && offsetof(String, _tag) == sizeof(String) - 1);
static_assert(alignof(Allocator) > 1, "bit 0 of String's _alloc must be free");
```

`String`'s doc comment ends "A zero-initialized String is the empty string and allocates from mem::heap."

### The changed bodies

```cove
/** An empty string that allocates from alloc, null meaning mem::heap; alloc must outlive it. */
static inline Self make(const Allocator *alloc) { return (Self){ ._alloc = (uintptr_t)alloc }; }

inline size_t len() const { return (self._alloc & 1) != 0 ? self._len : self._tag; }
inline size_t capacity() const { return (self._alloc & 1) != 0 ? self._cap : INLINE_CAPACITY; }
inline char *data() { return (self._alloc & 1) != 0 ? self._ptr : self._small; }
inline Str as_str() const { return (Str){ (self._alloc & 1) != 0 ? self._ptr : self._small, self.len() }; }

Error reserve(size_t capacity) {
    if (capacity <= self.capacity()) {
        return (Error){};
    }

    if (capacity >= PTRDIFF_MAX) {
        return (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    size_t len = self.len();
    size_t held = (self._alloc & 1) != 0 ? self._cap + 1 : 0;
    // Inline (held 0), grow copies the bytes and their terminator into a new block; on the heap, it resizes the block.
    char *block, Error e = vec::grow((const Allocator *)(self._alloc & ~(uintptr_t)1), self.data(), len + 1, held,
                                     capacity + 1, 1);

    if (e.failed()) {
        return e;
    }

    // Stored after grow has copied the inline bytes, which _ptr, _len and _cap overwrite.
    self._ptr = block;
    self._len = len;
    self._cap = capacity;
    self._alloc |= 1;

    return (Error){};
}

inline void free() {
    uintptr_t alloc = self._alloc & ~(uintptr_t)1;

    if ((self._alloc & 1) != 0) {
        ((const Allocator *)alloc ?? &mem::heap).free(self._ptr);
    }

    *self = (String){ ._alloc = alloc };
}
```

`set_len` tests `(self._alloc & 1) != 0` instead of `self._tag > INLINE_CAPACITY`. `append` and `append_byte` return `Error`: `append`'s growth branch becomes `Error e = self.reserve(…); if (e.failed()) { return e; }`, and both success paths return `(Error){}`. Doc comments say `OUT_OF_MEMORY` where they said `False`, and `reserve`'s says "capacity is PTRDIFF_MAX or more" where it said "above PTRDIFF_MAX". `append`'s doc comment gains: "Its body is kept small so that C compilers inline it: growth is a call of reserve." `make` goes first in `impl String`.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `test -f lib/std/error.cove && test -f lib/std/mem.cove && test -f lib/std/mem/arena.cove && test -f lib/std/vec.cove` must succeed. `grep -n 'grow(' lib/std/vec.cove` must show `[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size)`, the shape in `plans/std-vec.md`, with `cap` 0 meaning "copy `len` elements into a new block". `grep -n 'size_t len() const' lib/std/string.cove` must match (`const-self` landed). If any check fails, stop and report: those plans must land first, and a different `grow` needs the user's call.
2. **Edit `lib/std/string.cove`** per Internal Structure. Check: `build/debug_checked/cove run` of a scratch file with `String s = {};` that appends `"0123456789012345678901"` and prints `sizeof(String)`, `s.len()` and `s.capacity()` prints `32 22 22`, with the strict flags of `tests/run.sh` (line 31) and `-Werror`.
3. **Update `tests/run/std_string/main.cove` and `expected.txt`** per Expected Behaviour. Check: `make test` passes `run/std_string`.
4. **Update `tests/run/std_text/main.cove`:** line 86 becomes `if (copy.append((Str){ out, m }).failed()) {`. The file imports no `std::error`, so it also checks that `std::string` passes on `Error` with its impl. `expected.txt` does not change. Check: `make test` passes `run/std_text`; `tests/diagnostics/std_string_must_use` passes unchanged.
5. **Check that `append` still inlines.** Run the assembly check of Verification. If either compiler leaves a call of `std__string__String__append__inline__` in the loop, stop and report.
6. **Update `docs/std/string.md`** (Documentation Impact). Check: `make test` compiles `words.cove` from the page.
7. **Update the tour, rationale, CLAUDE.md, NOTES.md and ROADMAP.md** (Documentation Impact). Check: `grep -n 'returns .false.' docs/tour.md docs/rationale.md docs/std/string.md` and `grep -n '30 bytes inline' CLAUDE.md` find nothing, `grep -n 'Strings and .std::error' ROADMAP.md` finds nothing, and `make test` passes.
8. **Count the budget.** `git diff --numstat main -- lib/std/string.cove` shows at most 60 added lines; `git diff -U0 main -- lib/std/string.cove | grep '^+[^+]' | grep -cvE '^\+\s*$|^\+\s*//|^\+\s*/?\*'` is at most 45; `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/string.cove` is at most 140 and `wc -l < lib/std/string.cove` at most 240. `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string.cove` |
| Modify | `tests/run/std_string/main.cove` |
| Modify | `tests/run/std_string/expected.txt` |
| Modify | `tests/run/std_text/main.cove` |
| Modify | `docs/std/string.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All cases are unit-testable in `tests/run/std_string/`, whose generated C compiles with `-pedantic-errors -Werror` and the other strict flags. The prototype printed every line below.

**Existing cases.** The file adds `import std::error { Error, OUT_OF_MEMORY, STD };`, `import std::mem { Allocator };` and `import std::mem::arena { Arena, GUARD_SIZE };` after its `std::libc` imports. Every `!s.append(…)`, `!s.append_byte(…)` and `!s.reserve(…)` becomes `s.append(…).failed()` and so on, `record.name.append` included. The first growth case appends `.slice(0, 22)` instead of `.slice(0, 30)`, under the comment "Twenty-two bytes still fit inline.", and the next comment says "The twenty-third byte moves the contents to the heap, doubling the capacity." `check_failures` prints `s.reserve(SIZE_MAX).is(OUT_OF_MEMORY, STD)` and `s.reserve((size_t)PTRDIFF_MAX).is(OUT_OF_MEMORY, STD)`. Lines of `expected.txt` that change:

| Line | Was | Becomes | Why |
| --- | --- | --- | --- |
| 20 | `32 0 30 ""` | `32 0 22 ""` | a zero-initialized `String` holds 22 bytes inline |
| 21 | `30 30 30` | `22 22 22` | 22 bytes still fit inline |
| 22 | `31 60 ! 0` | `23 44 ! 0` | the 23rd byte doubles the capacity to 44 |
| 23 | `30` | `22` | `reserve(10)` on an empty `String` changes nothing |
| 28 | `0 30` | `0 22` | after `free()`, inline again |
| 30, 31 | `0`, `0` | `1`, `1` | `reserve(SIZE_MAX)` and `reserve(PTRDIFF_MAX)` give `OUT_OF_MEMORY` |

**New `check_allocators()`**, called after `check_failures()`; its seven lines go between `3 "abc"` and `1 0`. The rows run in order. `Error e` is declared in the fourth row and assigned later.

| Code | Prints |
| --- | --- |
| `String h = String::make(&mem::heap);` append `"a string longer than twenty-two bytes"` (37 bytes); then `h.len()`, `h.capacity()`; `h.free();` | `37 44` |
| `Arena a, Error made = Arena::reserve(GUARD_SIZE);` (1 MiB), `Allocator al = a.allocator();`, `String t = String::make(&al);`, `char *start = a.mark();`, append `"short"`; then `a.mark() == start`, `t.capacity()` | `1 22` |
| `t.reserve(100)`; then `a.mark() != start`, whether `t.data()` lies in `[start, start + GUARD_SIZE)`, `t.capacity()`, `t.data()` | `1 1 100 "short"` |
| `Error e = t.reserve(GUARD_SIZE);` then `e.is(OUT_OF_MEMORY, STD)`, `t.capacity()`, `t.data()` | `1 100 "short"` |
| append `"0123456789abcdef"` until an append fails, keeping that `Error` in `e` and counting the successes; then the count, `t.len()`, `t.capacity()`, `error::message(e)` | `51199 819189 819200 out of memory` |
| `char *top = a.mark(); t.free();` then `t.len()`, `t.capacity()` | `0 22` |
| `t.reserve(50)`; then `a.mark() != top` (free kept the arena as allocator); `t.free(); a.release();` | `1` |

The fifth row grows the block in place at the arena's top, by doubling from 100 to 819200 bytes; doubling again would need 1638401 bytes, more than the arena holds, and the failed append leaves `t` as it was.

`tests/run/std_text/` and `tests/diagnostics/std_string_must_use/` print what they print today: the warnings still name `append()`, `append_byte()` and `reserve()`.

---

## Verification

- `make` then `make test`: all tests pass, including `run/std_string`, `run/std_text`, `diagnostics/std_string_must_use` and the whole-file block of `docs/std/string.md`.
- `tests/run/std_string/main.cove` gives the same output with `--cflag -O2 --cflag -DNDEBUG`, with `--cc clang-18 --cflag -O2`, and with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all` under the strict flags (no report). The `-O2` gcc run is made without `--cflag -Werror`; see Potential Challenges.
- **Assembly check:** `cove emit` this file into a directory `out`, then compile `out/main.c` with `gcc -std=c2x -O2 -I out -S` and with `clang-18 -std=c2x -O2 -I out -S`. Each `.s` file must contain no call of `…append__inline__` and two calls of `std__string__String__reserve`. The prototype passed with both compilers.

  ```cove
  // join.cove
  import std::io;
  import std::string { Str, String };

  /** The length of count copies of piece, each followed by a comma, built in one String. */
  size_t build(Str piece, int count) {
      String s = {};

      for (int i = 0; i < count; i++) {
          if (s.append(piece).failed() || s.append_byte(',').failed()) {
              s.free();
              return 0;
          }
      }

      size_t n = s.len();
      s.free();

      return n;
  }

  int main() {
      io::printf("%zu\n", build("abc", 1000));

      return 0;
  }
  ```

- Budget: step 8.

---

## Documentation Impact

The spec does not change: `String` is library code, and spec 7.7 names only `Str`. Each edit below is found by its words, since `std-error`, `std-mem`, `std-vec` and `const-self` edit some of the same passages first.

- **[docs/std/string.md](docs/std/string.md)**:
  - The intro paragraph (lines 5–9): after "so a short `String` allocates nothing.", insert "A longer one takes a block from an allocator of [std::mem](mem.md): `mem::heap`, unless `String::make` names another. A growth that fails returns an `Error` of [std::error](error.md)." `INLINE_CAPACITY` there gains "(22 on 64-bit targets)", and "passes on `size_t`" becomes "passes on `size_t` and `std::error`'s `Error`".
  - `words.cove` (line 12): line 23 becomes `if (line.append(word).failed() || line.append_byte(' ').failed()) {`, with no new import, since `std::string` passes on `Error`. It still prints `alpha beta gamma (17 bytes)`.
  - Names table: the `String` row reads "an owning byte string, null-terminated, 32 bytes on 64-bit targets: an allocator and three words; a zero-initialized `String` is empty and allocates from `mem::heap`"; the `INLINE_CAPACITY` row reads "`3 * sizeof(size_t) - 2`, 22 on 64-bit targets"; a new row `Error`, "`std::error`'s `Error`, passed on: the result of every growth".
  - Methods of `String`: a first row for `String::make(alloc)`, then the rows of Public API's cost table for `len()`, `capacity()`, `data()`, `as_str()`, `reserve(n)`, `append(t)`, `append_byte(c)` and `free()`.
  - The bullet "A failed allocation returns `false`…" (line 78) becomes: "A failed allocation returns `(Error){ error::OUT_OF_MEMORY, error::STD }`, or the allocator's own `Error`, and leaves the `String` as it was. The result is must-use (spec 6.1), so ignoring it warns, and `-Werror` makes that an error. Nothing aborts. `reserve` also fails for a capacity of `PTRDIFF_MAX` or more. `std::string` passes on `Error`, so `.failed()` needs no other import; the codes and `error::message` need `import std::error;`."
  - A new bullet after it: "A `String` keeps the `const Allocator *` it was made with and calls it only to grow and in `free()`; the allocator must outlive it. `free()` keeps the allocator, so the `String` can be reused with it. From an arena of `std::mem::arena`, `free()` gives nothing back, and a `String` that is the arena's latest allocation grows in place: `String name = String::make(&from_arena);`."
  - The layout bullet (line 85) and its table: replace with the sentence "The first word, `_alloc`, holds the allocator pointer as a `uintptr_t`, with bit 0 set once the bytes are on the heap; the other three hold the bytes inline, with the length in `_tag`, the last byte, or `_ptr`, `_len` and `_cap`. The `_` fields are private by convention: do not touch them." and the table of the decision "The allocator word carries the heap flag in bit 0".
  - The last bullet (line 105) adds: "It imports `std::error`, whose `Error` it passes on, `std::mem` and `std::vec`, whose `grow` `reserve` calls."
- **[docs/tour.md](docs/tour.md), line 419**: "growth returns `false` when memory runs out" becomes "growth returns an `Error` of `std::error` when memory runs out, and `String::make(&alloc)` takes an allocator of `std::mem`".
- **[docs/rationale.md](docs/rationale.md), "The standard library"**:
  - In **Why** (line 553), "and a failed allocation returns `false`, which must-use makes the caller check." becomes "takes its blocks from a `std::mem` allocator, and a failed allocation returns `std::error`'s `OUT_OF_MEMORY`, which must-use makes the caller check. `append` stays small enough for C compilers to inline, and its growth is a call: with `String`, whose inline bytes are inside the struct, an inlined growth path or an inline copy of short data made gcc 13 stop inlining `append` and run up to 1.7 times slower."
  - In **Not chosen**, the bullet about an allocator parameter on `String` (line 562, reworded by `std-mem`) becomes: "Inline compares and copies of short strings before `memcmp` and `memcpy`, as Goose does: with gcc 13 and clang 18 at `-O2`, equality gained at most 9% with clang and nothing with gcc, and a short copy inside `append` cost gcc its inlining."
- **[CLAUDE.md](CLAUDE.md), "Decisions already made", the Strings bullet (line 47)**: "Strings (user decisions, 2026-11-21)" becomes "Strings (user decisions, 2026-11-21 and 2026-11-22)"; "32 bytes on 64-bit with up to 30 bytes inline and a zero-initialized `String` empty" becomes "32 bytes on 64-bit: a `const Allocator *` kept as a `uintptr_t` whose bit 0 marks the heap layout, then up to 22 bytes inline or a block's pointer, length and capacity; a null allocator means `mem::heap`, so a zero-initialized `String` is empty, and `String::make(alloc)` takes another"; "a failed allocation returns `false`, which the caller must use, and nothing aborts; `malloc`, `realloc` and `free` only until an allocator interface comes with generics" becomes "growing methods return `Error`, `OUT_OF_MEMORY` on failure, which the caller must use, and nothing aborts; `std::string` passes on `Error`; `reserve` stays out of line taking `self` and calls `vec::grow`, so `append` stays small enough to inline (an inlined growth path or inline short copies made gcc stop inlining it, measured 2026-11-22)". (Relabelled 2026-11-22: CLAUDE.md marks `reserve`'s form and the dropped inline paths as plan choices, not the user's; see Implementation Notes.)
- **[NOTES.md](NOTES.md)**: in the status paragraph (line 7), "the owning, null-terminated `String`" becomes "the owning, null-terminated `String`, which allocates from a `std::mem` allocator and reports `OUT_OF_MEMORY` through `std::error`". Add a row to the plan table when this plan is merged: `| std::string on std's allocators and errors | [string-update.md](plans/implemented/string-update.md) | `feature/string-update` |`.
- **[ROADMAP.md](ROADMAP.md)**:
  - Principle 5 (line 13): "Until `std::mem` exists, the string module uses `malloc`, `realloc` and `free` only, and adopts the allocator interface later as an accepted API change (decided 2026-11-21)." becomes "`String` takes a `const Allocator *` of `std::mem`, null meaning the heap (decided 2026-11-22)."
  - The `std::string` row (line 33): after "Planned in `plans/std-strings.md`." add "Allocators and `Error` in `plans/string-update.md`."
  - The Strings section: after the bullet "**`String` is always null-terminated**", add "- **Allocators and errors** (decided 2026-11-22). `String` stays 32 bytes on 64-bit targets and keeps a `const Allocator *`, null meaning `mem::heap`, so a zero-initialized `String` still works; its inline capacity is 22 bytes. Growing methods return `std::error`'s `Error`, `OUT_OF_MEMORY` on failure, which the caller must use."
  - Delete the open question that starts "**Strings and `std::error`.**" (line 164, reworded by `std-error`): it is settled.

`docs/std/README.md`, `docs/from-c.md` (its `String` row names only `append`), `docs/std/text.md` and README.md need no change.

---

## Potential Challenges

- **gcc at `-O2` warns `-Wstringop-overflow` on `set_len`** when a constant longer than the inline capacity is appended to a fresh `String`: it follows the inline branch after `reserve`, which cannot happen. `main` does the same today (checked with 30 bytes). The tests run at `-O0`, so leave it (Non-Goals).
- **The arena row's numbers** depend on `std::mem::arena` growing the topmost block in place up to the reservation's end, as `plans/std-mem.md` specifies. If they differ, check that the block grew in place before changing `expected.txt`.
- **`const-self` already rewrote `as_str`** with `self._tag > INLINE_CAPACITY`; replace that test too, or `as_str` reads the wrong layout.
- **`-Wcast-qual`:** every cast from `_alloc` is to `const Allocator *`, and `mem::heap` is `const`, so nothing drops a qualifier.
- **`reserve`'s two stores of `_ptr` and `_alloc` come after `grow`:** `_ptr`, `_len` and `_cap` overlap the inline bytes `grow` copies. The comment on those lines says so.
- **A test file that names a code or calls `error::message` imports `std::error`**; `.failed()` alone needs only `std::string`, which passes `Error` on.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): the file to change.
- `plans/std-vec.md` and `lib/std/vec.cove` once landed: the container precedent (`make`, null allocator, `free()`), and `grow`'s signature.
- `plans/std-mem.md`, `lib/std/mem.cove` and `lib/std/mem/arena.cove`: `Allocator`, `mem::heap`, `arena.allocator()`.
- `plans/std-error.md` and `lib/std/error.cove`: `Error`, `OUT_OF_MEMORY`, `STD`, `message`.
- `plans/const-self.md`: the `const` it already put on `Str`'s methods and on `len`, `capacity` and `as_str`.
- [docs/std/string.md](docs/std/string.md): the page to update.
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove), [tests/run/std_text/main.cove](tests/run/std_text/main.cove) and [tests/run.sh](tests/run.sh): the tests and the strict flags (line 31).
- [docs/spec.md](docs/spec.md) sections 3.5 (impl scope), 6.1–6.4 (must-use, destructuring) and 7.5 (what an `inline` body may use).

---

## Non-Goals

- **Inline small compares and copies for `Str` and `append`:** measured without gain (decision "No inline small compares or copies"; plan choices 5 and 8, not the user's).
- **An inlined `reserve` that passes values to `grow`:** measured slower with gcc (decision "`reserve` stays out of line…"; plan choices 4 and 8, not the user's).
- **Changes to `std::text`:** it uses no `String` method.
- **New `String` methods** (a copy from a `Str`, insert, an allocator getter): each waits for a user.
- **The gcc `-O2` `-Wstringop-overflow` false positive:** it exists on `main` today and is unchanged by this plan.

---

## Notes

[^prototype]: The prototype was `lib/std/string.cove` as Internal Structure describes it, without `const` on methods, in a copy of the `std-vec` planning's `lib/` (prototypes of `std::error`, `std::mem`, `std::mem::arena` and `std::vec`, whose `Allocator` methods are not `const`), used through `COVE_HOME`. With the compiler from `main` at 8e643f7, the updated `tests/run/std_string/main.cove` printed every line of Expected Behaviour under the strict flags except `-Wcast-qual`, which only the prototype's missing `const` methods tripped; also with `-O2 -DNDEBUG`, with clang 18 at `-O2`, and with clang 18 under ASan and UBSan. The updated `std_text` test, the diagnostics test and the docs' `words.cove` gave today's output. The prototype has 135 code lines and 229 in all, 54 lines added against `main`, 40 of them code. It is kept in `/tmp/claude-1000/-home-jika-cpp-covelang/fb3424b1-2cbd-4f9a-98d3-1a836536719f/scratchpad/string-plan/home/std/string.cove`, which may since have been cleared. The prototype imported `std::error` without `export`; passing `Error` on with a listed `export import`, with `e.failed()` then working through the re-export alone, was checked by `plans/std-io-errors.md`'s prototype of `std::io`.

[^layout]: The old heap layout used three words for pointer, length and capacity and kept the tag in the fourth word's last byte, with 7 bytes of padding. With the allocator in the fourth word, the heap layout has no byte left for a tag. Bit 0 of the allocator word is the only spare bit that keeps full-size lengths and capacities and reads the same on any byte order. Rejected: 32-bit length and capacity, as `SmallVec` has (a `String` could not exceed 4 GiB); a 7-byte capacity (slower to read, and its position depends on byte order); the capacity in a header of the block (a dependent load on every `append`); a capacity rounded to a power of two (`reserve` would no longer be exact). The user's figure of 22 inline bytes is what this layout gives: three words, less the length byte and the terminator.

[^literal-bit]: An `inline` method's body is copied into the module's header and may not use a `static` name of its module (spec 7.5), so a named constant for the bit would have to be an exported enumerator, part of the module's API. A name starting with `_` and an uppercase letter is reserved in C.

[^grow-measured]: Measured in C that mirrors the planned `String` (allocator word, 22 bytes inline), gcc 13.3 and clang 18.1 at `-O2`, median of 7 runs with the scratchpad's `tools/bench.py`. Two workloads: 80 million appends of 1 to 12 bytes into one growing `String` (200 rounds of 400,000), and 20 million `String`s of three such pieces. Against today's shape (inline `append`, out-of-line `reserve(String *)`), an inline `reserve` that calls a `[[gnu::noinline]]` growth function by values ran at 0.62 and 0.73 times the speed with gcc, which then called `append` instead of inlining it, and 0.98 and 1.04 times when `append` was forced inline with `always_inline`, which Cove's `inline` hint cannot express; clang ran 1.11 and 1.30 times faster. The 3.2 times of the vector measurement came from keeping the vector's fields in registers, which a `String` cannot do while `data()` may return the address of its inline bytes. The benchmark is `scratchpad/string-plan/build.c` (`-DGROW=0` or `1`).

[^small-measured]: Same machine, compilers and harness. Equality: 200 million compares of pairs drawn from 4096 keys, half of them differing in one byte, with lengths uniform in 1–16, 4–12, 1–32 and 50–70 bytes and fixed at 3, 8 and 12; the overlapping-word path loads the first and last 8 (or 4) bytes of each side, and three bytes below 4. Ordering: the byte loop to the first difference against `memcmp`. Append: the overlapping-word copy written inside `append`, the only place an `inline` method can hold it without a public helper (spec 7.5); gcc stopped inlining `append`, a 14 to 41% loss. Written as a separate `static inline` helper, which gcc inlined, the copy gained 12 to 19% with gcc on the three-piece workload only, and at most 7% elsewhere. Goose's "memcmp a fifth of the time" and "20% on string building" did not reproduce: glibc's `memcmp` and `memcpy` are fast for short lengths, and with random lengths the branches on the length cost as much as the call. The benchmarks are `scratchpad/string-plan/eq.c` and `build2.c`.

---

## Implementation Notes

- **The user's answer on attribution, 2026-11-22.** *Relabel*, asked about choices recorded as the user's though the user was not asked: "Keep the choices, but mark them as plan choices in the plans and CLAUDE.md, so they stay open to change. Bookkeeping only, done on the phase 7-9 branches." Here that is decisions 4, 5 and 8, the two speed rules and dropping both after the measurements: marked in the decisions, in the passages that leaned on them and in CLAUDE.md's Strings bullet. None changes. Decisions 1, 2, 3, 6, 7 and 9 are the user's.
- **The start point.** The branch starts from std-pool's tip, 4b0e233, so every count and diff that the plan takes against `main` is taken against it.
- **No inlining or registers promised**, as std-vec's and std-pool's outcome asks. `append`'s doc comment says that its body is kept small since `inline` is only a hint, not "so that C compilers inline it". The page's cost cells, those of `Str` and `view` too, give the work of each body under one sentence that says what is written `inline`. The rationale gives the plan's measurements as those of C versions, without promising that `append` is inlined.
- **Facts corrected.** `make` stores all 32 bytes, not "one store". A failed allocation is always `OUT_OF_MEMORY`, which `Allocator`'s methods make of a null, so the page does not add "or the allocator's own `Error`". The rationale's "nothing with gcc" is "2%", as the plan's table has (1.02 times). `string::Error` is how importers name `Error`: only `size_t` is also unqualified. The page's advice for appending a string to itself says to check `reserve`'s result.
- **`expected.txt` line 35**, `0 30 0`, which the plan's table lacks, becomes `0 22 0`: it prints an empty `const String`'s capacity.
- **Tests beyond the plan's rows**, after std-vec's. `check_calls` uses an allocator that counts, fills its blocks and can fail, for what the arena cannot show: no call while the bytes fit, the exact sizes of `allocate` and `resize`, the copied terminator, failure without change inline and on the heap, the limit at `PTRDIFF_MAX`, one free per block, and `make(nullptr)`. The arena's loop is bounded, so that it ends on a broken library. `tests/diagnostics/std_string_must_use` adds `make`, after the lines it had, which are unchanged. Of 39 broken copies of the module, 38 fail the run test, the ten that the first audit found and two of the hint among them; the other only moves the limit to `SIZE_MAX`, which `grow`'s own limit makes the same.
- **The compiled example changes in the code commit**, as in std-io-errors, so that every commit passes `make test`.
- **Stale wording outside the plan's texts.** `docs/std/README.md` and `docs/std/error.md` no longer say that `String` keeps a `bool`, ROADMAP.md's "`malloc` only for now" bullet is gone with its principle's old wording, and its table row says what `String` has in place of "Allocators and `Error` in `plans/string-update.md`", which the implemented move makes stale.
- **gcc's false `-Wstringop-overflow` starts at shorter constants.** The plan says `main` is the same. With gcc 13.3 at `-O2`, a constant appended to a fresh `String` warns from 32 bytes at the start point and from 24 now, with the smaller inline buffer. It is left unfixed (Non-Goals) and the page names it as a known gap, as `docs/std/vec.md` does for its own.
- **Manual checks** (Verification), on the final code with gcc 13.3 and clang 18. The assembly check finds no call of `append__inline__` and two of `reserve` with each. The run test prints its expected output under the strict flags with clang at `-O2`, with both compilers under ASan and UBSan, and with gcc at `-O2 -DNDEBUG` with one warning, the one above, which `-Wno-stringop-overflow` silences. The 32-bit layout was checked on a C copy of the structs with `clang-18 -m32 -ffreestanding`, as this machine has no 32-bit headers.
- **std-pool's three questions, answered by the user on 2026-11-22**, are outside this plan and its budget, each change made as asked. *"Add the hint (Recommended)"*: `inline` on `Pool::add`, with its test, its page's sentence and CLAUDE.md's bullet in one commit, as the coordinator asked rather than one per bucket. *"Remove it (Recommended)"* and *"Add "until free()" (Recommended)"*: CLAUDE.md's Containers bullet says only "through `grow()`" among the decisions, and its Pools bullet "never memory outside the pool until `free()`", in a commit of their own.
- **Budget.** `src/` and the spec are unchanged. `lib/std/string.cove` adds 57 lines of 60, 42 of them code of 45, and removes 50; it has 139 code lines of 140 and 237 lines of 240. Separately, `lib/std/pool.cove` changes one line for the user's answer. The run test grows more than the plan's estimate of 60 lines, for the added rows.
- **Audit round 1's fixes**, with their invariants.
  - *What needs no room never calls the allocator, in both layouts, and a string is always terminated and keeps its allocator.* `make`, `set_len`, `clear`, `free`, `reserve` and `append` hold this. `check_without_growth` pins it on a full string, inline and in a block; it caught the audit's ten broken copies with the library unchanged.
- **Audit rounds 1 to 3, the heap test.**
  - *The heap test must not read the heap fields while the bytes are inline.* The bit-0 layout puts `_ptr`, `_len` and `_cap` over the inline bytes and `_tag`. clang 18 made each `(self._alloc & 1) != 0 ? … : …` a conditional move, which loads the heap word right after the bytes' stores, so the plan's "at the same cost" did not hold: on short strings, round 1's tree was 2.7 times slower than the start point and 1.5 to 4 times slower than the final one. Rounds 1 and 2 reordered `append` and `set_len` around it. Round 2's reorder, the terminator stored last through a `char *` that may alias the fields, made both compilers reload the length after every `set_len`, `clear` and `append` (round 3's B4), and round 3 found `data()`, `as_str()` and `len()` still affected (B2). The audit stopped there at its cap, with the question below.
- **The user's answers of 2026-11-22 and 2026-11-23**, to that question.
  - *"Add the hint (Recommended)":* std may use `__builtin_expect` on `String`'s heap test (the user's decision of 2026-11-22). The library is round 1's bodies, with `append`'s local and `set_len`'s terminator first again, and the test written `__builtin_expect((self._alloc & 1) != 0, 0)` in `len`, `capacity`, `data`, `as_str` and `set_len`: the five methods on the fast path, where the select read a heap word. `reserve` and `free` test the bit without it, since they run only to grow or to free. A branch hint is new to std; reordering could not carry the case in two rounds, and `[[gnu::noinline]]` on `vec::grow` is the precedent for a measured compiler hint. Spec 3.6 lets a name from C start with `__`.
  - *The layout stays 32 bytes with 22 inline, the allocator word and bit 0*, so decisions 1 and 7 stand, now chosen with their costs measured. A research run compared it with a 40-byte layout (the start point's `String` with an allocator pointer, 30 inline, with the hint) and a 32-byte one that keeps 30 inline unless there is an allocator. The coordinator's medians in seconds at `-O2`, start point / 32 bytes and 22 inline / 40 bytes and 30 inline: three appends of 1 to 12 bytes, gcc 0.17 / 0.29 / 0.17 and clang 0.31 / 0.35 / 0.19; the `append_byte` loop, gcc 0.07 / 0.10 / 0.06 and clang 0.24 / 0.10 / 0.10; a million identifier `String`s traversed and sorted with `qsort`, gcc 0.040+0.180 / 0.034+0.179 / 0.043+0.230 and clang 0.035+0.187 / 0.036+0.177 / 0.045+0.240.
  - *"Two rounds, note it (Recommended)":* the audit goes past its cap, with a follow-up round on the fix, the advisories, then a final round. gcc's `append_byte` loop, 1.4 times slower with LTO and 1.6 times at `-O2` in the table below, was recorded here as a known cost, clang being the reference compiler for performance; string-append's `append_byte` reduced it to 1.15 to 1.2 times at `-O2`, with LTO not measured (`plans/implemented/string-append.md`). The price of 22 inline bytes, that strings of 23 to 30 bytes allocate, is stated here and in `docs/std/string.md`, and the 40-byte layout is a "Not chosen" item of the rationale.
- **Where `String` stands against the start point**, median user seconds of 7 pinned runs on the audit's workloads, start point / final, at `-O2` and with LTO. Only the last workload has strings past 22 bytes: 36% of them, and 5% past 30.

  | Workload | Compiler | `-O2` | LTO |
  | --- | --- | --- | --- |
  | append, `append_byte`, compare, free | gcc | 0.106 / 0.094 | 0.129 / 0.106 |
  | | clang | 0.120 / 0.110 | 0.112 / 0.100 |
  | `append_byte` up to 21 bytes | gcc | 0.069 / 0.110 | 0.098 / 0.136 |
  | | clang | 0.240 / 0.107 | 0.227 / 0.099 |
  | three appends of 1 to 7 bytes, free | gcc | 0.166 / 0.157 | 0.152 / 0.140 |
  | | clang | 0.256 / 0.223 | 0.210 / 0.165 |
  | clear and reuse, two short appends | gcc | 0.108 / 0.109 | 0.109 / 0.100 |
  | | clang | 0.154 / 0.117 | 0.143 / 0.100 |
  | short appends into one long string | gcc | 0.334 / 0.339 | 0.315 / 0.328 |
  | | clang | 0.348 / 0.333 | 0.351 / 0.320 |
  | three appends of 1 to 12 bytes, free | gcc | 0.180 / 0.308 | 0.170 / 0.262 |
  | | clang | 0.311 / 0.357 | 0.270 / 0.267 |

  The start point's module with only its inline capacity lowered to 22 ran the last row at 0.275 with gcc, so most of that loss is the 22 bytes; clang's 1.15 times on that row is not explained. Round 2 of the audit took two of these workloads for each other, which it corrected in round 3.
- **Audit round 4**, a follow-up past the cap as the user allowed, closed B2 and B4. Its one BLOCKING item, B5, was the documentation of answer (c), not written yet at that round, which the batch below adds.
- **The advisories of rounds 1 to 4, fixed in one batch** as the user decided for this run, with their invariants.
  - *The cost cells give each body's work* (A1): `reserve` that fits tests the bit, `set_len` tests it twice, once in `data()`, and `append` lists the tests of `len()`, `capacity()` and `data()`.
  - *The known gap names every form gcc reports* (A2, round 3): `set_len` after a `reserve` beyond the inline capacity too, and a project's default `cove build --release`, where both forms warned; a single file's `cove build --release` did not.
  - *The rationale's Cost paragraph gives `String`'s size and its imports* (A3): a program that imports `std::string` holds the C files of `std::error`, `std::mem` and `std::vec`.
  - *CLAUDE.md says the measurements behind the plan choices were of C versions* (A4).
  - *`reserve` passes `sizeof(char)` as `grow`'s element size* (A5), as `Vec` passes `sizeof(T)`.
  - *The plan's step 4 overstates `std_text`* (A6): it gets `failed()` through `std::io`'s re-export too, so it does not check that `std::string` passes on `Error` alone; `string::Error` in the run test and the new project test do.
  - *`tests/project/test_std_string.sh` pins what the run test's output cannot* (A7): the `static inline` copies of the ten thin methods, `reserve` as an ordinary function, the five hints, and that of `std::error` only `Error` is passed on. Each of four broken copies (a hint dropped, `make` not `inline`, `reserve` written `inline`, `int32_t` passed on too) fails it.
  - *`append`'s workaround comment* (A9) went with the hint.
  - *Dates and ratios* (round 4): the user's answers are dated as the coordinator gave them, 2026-11-22 for the hint, without a day for the layout; the `append_byte` ratio says which build it is; the 22-byte control explains most, not all, of the last row.
- **The final round** (round 5) found nothing BLOCKING. Its advisories, fixed and not reviewed again: `docs/std/string.md`'s price of 22 inline bytes says `-O2` and gives the LTO figure, without clang's unexplained 1.15 times; the hint's effect gives the range against the final tree, 1.5 to 4 times, which the notes now share; the known gap no longer reads as if a release build used `-Werror`. Left: `capacity >= PTRDIFF_MAX` against `>`, an equivalent change, since `vec::grow` refuses that capacity too, as the test bullet says.
