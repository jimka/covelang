---
depends-on: [std-text-speed, bench-compare-zig]
---

# String Additions — Implementation Plan

## Overview

This plan completes the "Strings" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:58](ROADMAP.md#L58)). It adds five things to `std::string` ([lib/std/string.cove](lib/std/string.cove)):

- `p.to_str()` on `char *` and `const char *`: a view of a C string, measured with `strlen`.
- `impl ops::Ord for String`, so `<` orders two `String`s and `sort::sort<String>` works.
- `String::from(text, alloc)`: a `String` that holds a copy of a `Str`, returned with an `Error`.
- `Str::rfind(needle)` and `Str::rfind_byte(c)`: the last match.
- `Str::find_any(bytes)`: the first byte that is any of the bytes of a set.

The searches reuse the leaf `std::string::search` that plan std-text-speed creates ([plans/std-text-speed.md](plans/std-text-speed.md)). `rfind` is that plan's three-stage `find` run backwards, with a reverse pair kernel beside `find_pair`. `find_any` is a new kernel in the same leaf: portable code, an AVX2 kernel on x86-64 chosen by the leaf's `kernel_kind()`, and an SSE4.2 `pcmpestri` path for texts below 32 bytes, chosen by the same rule. `String`'s `compare` picks each string's layout with masks instead of a branch and compares 8 bytes at a time. In a prototype measured on 2026-12-06:

- `rfind` took 460 to 750 ns on 64 KiB. Rust's `memchr::memmem::rfind` took 7,250 to 31,300 ns and C++'s `string_view::rfind` about 116,000.
- `find_any` of 3 bytes took 657 to 670 ns against Rust's `memchr3` at 624. With 4 to 16 bytes it took about 1,100 to 1,350 ns against `strcspn`'s 2,400.
- `find_any` of 6 bytes in 24 bytes took 2.65 ns at `-march=x86-64-v2` and above against `strcspn`'s 2.64, and 3.0 at default flags.
- `sort::sort<String>` of 100,000 strings took 5.25 ms against Rust's 5.96 on random strings, and 7.38 against 6.66 on identifiers that share prefixes ([Addendum: Measurements](#addendum-measurements)).

**Budget: 380 lines of code in `lib/std`**, counted by `## Verification`'s formula (non-blank lines that are not comments, closing-brace lines included). The prototype has 367: `string.cove` +90, `string/search/portable.cove` +79 and `string/search.x86_64.cove` +198. With doc comments and blank lines it is about 650 lines. Tests, `bench/compare` and documents are outside the budget.

---

## Architecture Decisions

### The searches live in std-text-speed's leaf and follow its pattern

`std::string::search` gets `rfind_pair` and `find_any` beside `find_pair`, in both `search/portable.cove` and `search.x86_64.cove`. The x86-64 versions switch on `kernel_kind()`, exactly as std-text-speed's `find_pair` does, and each has an AVX2 kernel under `[[gnu::target("avx2")]]`. AArch64 and RISC-V 64 run the portable code through `search.cove`'s re-export. The leaf keeps its pointer-and-length API, since `std::string` imports it. The precedent is std-text-speed's `search.x86_64.cove` (its `## Public API` and `## Internal Structure`), which follows [lib/std/hash/crc32.x86_64.cove:42-74](lib/std/hash/crc32.x86_64.cove#L42).

The choice follows std-text-speed's rule for every x86-64 leaf with kernels, which the user set on 2026-12-06: the flags decide when they enable a kernel, the processor is asked otherwise, and `COVE_STD_NO_RUNTIME_SIMD` turns the asking off. That plan gives the leaf `FLAGS_KERNEL` and `kernel_kind()`, and this plan's two AVX2 kernels use them unchanged. A build with `-mavx2` runs them with no test, and a build with `-DCOVE_STD_NO_RUNTIME_SIMD` and lower flags never runs them.

### `rfind` is `find` in reverse

`Str::rfind(needle)` has the three stages of std-text-speed's `find`, with every direction reversed:

1. **First probe.** The pair is the needle's last byte and its first: `i1 = needle.len - 1`, `i2 = 0`. `memrchr` finds the last candidate start. If byte `i2` matches too, `memcmp` compares the whole needle.
2. **Ranked pair.** If the first candidate fails, the pair becomes `search::rare_pair(needle.data, needle.len)`, the same pair `find` uses. `memrchr` then steps back from candidate to candidate.
3. **Pair kernel.** Once candidates come closer than 512 bytes apart on average, counted from the end, the rest goes to `search::rfind_pair`. In code, the test is `last - i < misses * 512`, where `last` is the last possible start, `i` the candidate and `misses` the candidates rejected since stage 2 began.

An empty needle is found at `len`, as Rust's `rfind` and C++'s `rfind` find it. A needle of one byte is `rfind_byte`.[^rfind-kernel]

| `s` | needle | `s.rfind(needle)` | Why |
| --- | --- | --- | --- |
| `"abcabc"` | `"bc"` | 4 | the last match |
| `"abcabc"` | `""` | 6 | an empty needle is found at `len` |
| `"aaaa"` | `"aa"` | 2 | the last start, overlapping |
| `"ab"` | `"abc"` | `NOT_FOUND` | longer than `s` |

### `rfind_byte` calls the C library's `memrchr`

`Str::rfind_byte(c)` calls `memrchr`, declared in Cove in `search/portable.cove` as `[[export("memrchr")]] void *memrchr(const void *s, int c, size_t n);`, since `-std=c23` hides glibc's declaration. The precedent is [lib/std/posix/io.cove:10](lib/std/posix/io.cove#L10), which declares POSIX's `fileno` the same way. glibc and musl both have `memrchr`, and glibc chooses an AVX2 or EVEX version at run time.[^memrchr]

### `find_any` takes the set as a `Str`

`s.find_any(bytes)` returns the index of the first byte of `s` that equals any byte of `bytes`, or `NOT_FOUND`. An empty `bytes` finds nothing, and a set of one byte is `find_byte`. Duplicates in `bytes` change nothing. Bytes are compared as bytes, so `0x80` to `0xFF` work like any other.

| `s` | `bytes` | `s.find_any(bytes)` |
| --- | --- | --- |
| `"key = value;"` | `"=;"` | 4 |
| `"abc"` | `""` | `NOT_FOUND` |
| `"abc"` | `"xyz"` | `NOT_FOUND` |
| `"a\xC3\xA9"` | `"\xA9\xC3"` | 1 |

### The `find_any` kernels: `pcmpestri` for short texts, then compares for up to 3 bytes and nibble tables above

**SSE4.2** (`search.x86_64.cove`), for sets of up to 16 bytes in texts of 4 to 31 bytes. Texts of 16 to 31 bytes take this path only for sets of 4 bytes or more, since the AVX2 compares of up to 3 bytes are faster there (2.04 against 2.65 ns at 24 bytes):

- `_mm_cmpestri` with mode 0 (unsigned bytes, equal any, least significant index) compares 16 text bytes with up to 16 set bytes, each given with an explicit length, so a `Str` needs no terminator. It returns the first matching index, or 16 when no byte matches, whatever the lengths given.
- The set is loaded without reading past it. A set of 8 to 16 bytes is two 8-byte loads, from its start and from its end, which overlap in the middle, in 16 lanes. A set of 4 to 7 bytes is two such 4-byte loads in 8 lanes, and a set of 2 or 3 bytes is its bytes `set[0]`, `set[1]` and `set[n - 1]` in 3 lanes. A byte that occurs twice in the lanes adds no member, so every lane counts.
- A text of 16 to 31 bytes takes two 16-byte blocks, at `text` and at `text + len - 16`. A text of 4 to 15 bytes is loaded the way the set is, as two halves of `h` bytes (8, or 4 below 8 bytes). An index `at` below `h` is the answer, and one from `h` up is `len - 2h + at`: the second half starts `len - h` bytes in, and its bytes below `h` repeat bytes the first half has already rejected.
- `has_sse42()` chooses this path by the rule of the AVX2 kernel: true when the flags enable SSE4.2 (x86-64-v2 and above), false when `COVE_STD_NO_RUNTIME_SIMD` is defined without it, and otherwise asked with `__builtin_cpu_supports("sse4.2")`. SSE4.2 is not a value of `Kernel`, because the path runs before the switch, on processors with or without AVX2.[^pcmpestri]

**AVX2** (`search.x86_64.cove`), for texts of 16 bytes or more that the SSE4.2 path does not take:

- A set of 2 or 3 bytes is compared byte by byte, as `memchr2` and `memchr3` do: three `cmpeq` and two `or` per 32 bytes, the third byte repeating the second for a set of two.
- A set of 4 bytes or more is classified by Wojciech Muła's nibble lookup, which is exact for any set of bytes. Each byte's low nibble indexes two 16-byte tables with `pshufb`, one for bytes below `0x80` and one for the rest. The high nibble selects a bit of the row, through a third `pshufb` of the bit table `{1, 2, 4, …, 128, 1, …}`.
- Both forms share one loop: 128 bytes a step while nothing matches, then 64 bytes a step, then one 32-byte block, then a last 32-byte block that overlaps the bytes already tested. A text of 16 to 31 bytes takes two overlapping 16-byte blocks.
- The tables are built in four `uint64_t` locals and moved into vectors with `_mm_set_epi64x`, never through an array in memory.[^store-forwarding]

**Portable** (`search/portable.cove`), and the x86-64 texts below 16 bytes that the SSE4.2 path does not take: those below 4 bytes, those with sets of more than 16 bytes, and all of them when SSE4.2 is not chosen:

- A set of 2 or 3 bytes: 16-byte portable vectors, a last block that overlaps, and a byte loop for texts below 16 bytes.
- A set of 4 bytes or more: a byte loop over a 32-byte bitmap.[^portable-any]

### `String::from` is `inline` and allocates exactly

`String::from(text, alloc)` returns a `String` holding a copy of `text`'s bytes, allocating from `alloc` (null means `mem::heap`), and an `Error`:

- Up to `INLINE_CAPACITY` bytes, it copies inline and calls no allocator.
- Above, it calls `reserve(text.len)`, which allocates exactly `text.len + 1` bytes, then copies.
- On `OUT_OF_MEMORY` it returns an empty `String` that holds no block, with the `Error`, so a caller that checks only the `Error` leaks nothing.

It is `inline`, a sibling of `String::make` ([lib/std/string.cove:229](lib/std/string.cove#L229)), and it uses only exported methods (spec 7.5).[^from-shape] A `String` copied this way may grow later, as any other does.

### `impl ops::Ord for String` picks the layout with masks and compares words

`compare(other)` orders as `Str` does: bytes over the shorter length, then a prefix first. `impl ops::Ord for Str` ([lib/std/string.cove:217](lib/std/string.cove#L217)) and `impl ops::Eq for String` ([lib/std/string.cove:400](lib/std/string.cove#L400)) are the precedents. `a < b` on two `String`s calls it (spec 8.8), and `sort::sort<String>` sorts them. It does not go through `as_str()`, for two measured reasons:

- **The layout is chosen with masks.** `as_str()` branches on the heap bit, and while a sort runs, that branch goes either way at random. `compare` turns bit 0 of `_alloc` into a mask of all ones or all zeros, and selects the pointer and the length with `&` and `|`. clang keeps these selects as plain integer instructions; a `?:` or `__builtin_unpredictable` became a branch again. In the prototype, the sort's branch misses fell from 60 to 9.8 million.
- **The bytes are compared as 8-byte words, not by `memcmp`.** The first word is each string's first 8 bytes. It is masked to the shorter length below 8 and byte-swapped, so one unsigned comparison orders it. Later words step by 8, and the last one overlaps bytes already found equal. On random strings and on identifiers, `Str::compare`'s `memcmp` after the selects took 7.4 and 7.8 ms, against 5.25 and 7.38 for the words. The same `memcmp` over a 32-byte struct whose bytes live outside it took 5.9 and 6.1 ms. So the extra cost comes from reading bytes inside elements that the sort moves. A likely cause, not measured, is that `memcmp`'s 16-byte loads span the two stores of an element just moved, and wait for them.

The first word reads 8 bytes even of a shorter string. That is safe because an inline string has 23 bytes of storage, and every heap block a `String` holds has more than `INLINE_CAPACITY` bytes. `reserve` moves a string to the heap only past 22 bytes, `String::from` above 22, and std-string-builder's `finish()` hands over blocks of at least 56 bytes (its `FIRST_CAPACITY` of 48, rounded). `compare`'s doc comment states this, and so does a comment at `reserve`'s move to the heap.[^string-sort]

### `to_str()` is two inherent impls in `std::string`

`impl char *` and `impl const char *` each get `inline Str to_str() const { return (Str){ *self, strlen(*self) }; }`. Two impls are needed, since a receiver must have the impl's type apart from its own top-level qualifiers ([.agents/ssot/impls-on-built-in-and-pointer-types.md](.agents/ssot/impls-on-built-in-and-pointer-types.md)). They live in `std::string`, where `Str` is, so `p.to_str()` works wherever `std::string` is imported (spec 3.5). The pointer must not be null, as for `string::view`. `string::view(p)` stays, as the user decided on 2026-11-29.

Arrays and other pointer types do not convert, and the checker already says so exactly.[^to-str-checked]

| Receiver | Result |
| --- | --- |
| `argv[1].to_str()`, a `char *` | the view |
| `name.to_str()`, a `const char *` | the view |
| `buf.to_str()`, a `char buf[8]` | `error: 'char[]' has no method named 'to_str' (spec 3.8)` |
| `"abc".to_str()` | the same error; a literal converts to `Str` by itself where one is wanted (spec 7.7) |
| `u.to_str()`, an `unsigned char *` | `error: 'unsigned char *' has no method named 'to_str' (spec 3.8)` |

### `bench/compare` gets three works

The new works are `rfind "tehn" 64 KiB`, `find any of "xyz" 64 KiB` and `find any of 8 bytes 64 KiB`, each with a same-answer test, in the form of the existing `find` rows ([bench/compare/source/text_test.cove:107](bench/compare/source/text_test.cove#L107)). Each work gets a Zig row after its last Rust row, as plan bench-compare-zig lays down for every work added after it: `mem.findLast (Zig)` for `rfind` (0.17.1's name; `lastIndexOf` is its deprecated alias) and `mem.findAny (Zig)` for both `find any` works (`indexOfAny` before 0.17). `sort<String>` and `String::from` stay out of `bench/compare`: they need strings in its `Inputs` on the C++ and Rust sides, and the figures are in this plan's addendum and in `docs/std/string.md`.[^bench-scope]

---

## Questions for the User

User decisions of 2026-12-06 on this plan's first draft:

- **Both questions below are accepted (user, 2026-12-06):** `sort::sort<String>` on identifiers with shared prefixes stays at 0.90 of Rust's speed, and `find_any` of 4 to 16 bytes in a short text keeps its 3.0 ns against `strcspn`'s 2.64 at default flags. A keyed sort over cached prefixes with a caller's scratch stays a possible later opt-in.

- Its other questions go as recommended.
- Benchmark figures: each plan adds its own rows and checks the figures it quotes. One full refresh of `docs/performance.md` runs at the end of the implementation stack, so this plan pastes no whole run (step 9).
- Zig rows: plan bench-compare-zig lands first, and this plan adds a Zig row to each of its works ([`bench/compare` gets three works](#benchcompare-gets-three-works)).
- The two gaps the draft asked to accept were investigated again. `String`'s branchless `compare` and `find_any`'s `pcmpestri` path came of that. What each still leaves is asked below.

1. **`sort::sort<String>` on identifiers with shared prefixes stays at 0.90 of Rust's speed. Accept it?** Recommendation: yes. The masked word `compare` brought random strings from 9.3–10.0 ms to 5.25, where Rust takes 5.96, and identifiers from 8.6–9.1 to 7.38 against 6.66. A `string::sort(String *data, size_t n, const Allocator *alloc)` was measured too. It sorts 24-byte keys, each a byte-swapped 8-byte prefix, the view and the index, then moves the strings into place. On random strings it is 2.3 times as fast as Rust with its buffers reused, and 1.3 times with a fresh heap allocation per call. On identifiers it reaches 1.14 times Rust's speed with reused buffers, but only 0.86 with a fresh allocation: the 5.6 MB of keys and temporary strings cost about 2 ms in page faults here. 16-byte keys that point back at the strings took 9.1 ms on identifiers. That is about 45 more lines and a new function that loses on the harder case, so it stays out ([^keyed-sort]). Its effect on the most common case, a `sort<String>` of short random strings, would be 5.25 ms becoming about 2.6 to 4.5.
2. **`find_any` of 4 to 16 bytes in a short text costs 3.0 ns at default flags against `strcspn`'s 2.64. Accept it?** Recommendation: yes. At `-march=x86-64-v2` and above, the `pcmpestri` path is level with `strcspn` (2.65 ns for 6 bytes in 24). At default flags it costs the run-time test of SSE4.2 and one more call, the same price every run-time choice in std pays. Before this path, the same case took 7.4 ns. A text of 10 bytes with a 2-byte set went from 5.9 ns to 2.1 at default flags, and to 0.8 at x86-64-v2.

---

## Public API

```cove
// lib/std/string.cove — std::string

impl Str {
    /** The index of the last byte equal to c, or NOT_FOUND. */
    inline size_t rfind_byte(char c) const;

    /** The index of the last match of needle, or NOT_FOUND; an empty needle is found at len. */
    size_t rfind(Str needle) const;

    /** The index of the first byte equal to any byte of bytes, or NOT_FOUND; an empty bytes finds nothing. */
    inline size_t find_any(Str bytes) const;
}

impl String {
    /** A string holding a copy of text, allocating from alloc (null: mem::heap) only past INLINE_CAPACITY. */
    static inline (Self, Error) from(Str text, const Allocator *alloc);
}

impl ops::Ord for String {
    inline int compare(const Self *other) const;
}

impl char * {
    inline Str to_str() const;
}

impl const char * {
    inline Str to_str() const;
}
```

```cove
// lib/std/string/search/portable.cove — std::string::search::portable

/** The C library's memrchr, a GNU and BSD extension that -std=c23 hides; glibc and musl have it. */
[[export("memrchr")]] void *memrchr(const void *s, int c, size_t n);

/**
 * The last start s, with s + k <= len, where the k bytes at needle occur in the len bytes at text, or SIZE_MAX. Needs
 * k >= 2 and i1 != i2, both below k. len may be less than k.
 */
size_t rfind_pair(const char *text, size_t len, const char *needle, size_t k, size_t i1, size_t i2);

/** The first index in the len bytes at text whose byte is any of the n bytes at set, or SIZE_MAX; needs n >= 2. */
size_t find_any(const char *text, size_t len, const char *set, size_t n);
```

```cove
// lib/std/string/search.x86_64.cove — std::string::search on x86-64
export { size_t, portable::rare_pair, portable::memrchr };

size_t rfind_pair(const char *text, size_t len, const char *needle, size_t k, size_t i1, size_t i2);
size_t find_any(const char *text, size_t len, const char *set, size_t n);

/** A byte set prepared for the AVX2 kernel of find_any; internal to this file. */
struct ByteSet {
    __m256i a;    // few: the first byte, broadcast; else the low-nibble table of the bytes below 0x80
    __m256i b;    // few: the second byte; else the table of the bytes from 0x80
    __m256i c;    // few: the third byte, or the second again
    bool few;     // the set has 3 bytes or fewer, compared one by one
}

/** Whether the build's flags enable SSE4.2, for find_any's pcmpestri path. */
static constexpr bool FLAGS_SSE42 = …;    // true under __SSE4_2__, else false

/** Whether find_any's pcmpestri path runs: FLAGS_SSE42 when true or when COVE_STD_NO_RUNTIME_SIMD is defined, else asked of the processor. */
static inline bool has_sse42();
```

`FLAGS_SSE42` and `has_sse42` are statics, reachable from tests as every static is ([.agents/ssot/tests.md](.agents/ssot/tests.md)), as std-text-speed's `FLAGS_KERNEL` and `kernel_kind` are.

`search.cove` is unchanged: it re-exports `portable`, so `search::memrchr`, `search::rfind_pair` and `search::find_any` resolve on every architecture.

---

## Internal Structure

The prototype that measured these figures is in `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-string-additions-work/lib/std/`, on top of std-text-speed's prototype. It is scratch space and may be gone. Its doc comments are placeholders; write real ones in the style of the files around them. In the prototype `rare_pair` is still in `string.cove`; after std-text-speed it is `search::rare_pair(needle.data, needle.len)`.

### `string.cove`

```cove
size_t rfind(Str needle) const {
    if (needle.len < 2) { return needle.len == 0 ? self.len : self.rfind_byte(needle.data[0]); }
    if (needle.len > self.len) { return NOT_FOUND; }

    size_t i1 = needle.len - 1;        // the first probe: the last and first bytes
    size_t i2 = 0;
    bool ranked = false;
    size_t last = self.len - needle.len;
    size_t misses = 0;                 // candidates rejected since ranking

    for (size_t end = last + 1; end > 0;) {    // starts below end are left to search
        const char *at = search::memrchr(self.data + i1, needle.data[i1], end);
        if (at == nullptr) { return NOT_FOUND; }
        size_t i = (size_t)(at - self.data) - i1;

        if (self.data[i + i2] == needle.data[i2] && memcmp(self.data + i, needle.data, needle.len) == 0) { return i; }

        if (!ranked) {
            i1, i2 = search::rare_pair(needle.data, needle.len);
            ranked = true;
        } else {
            misses++;
            if (last - i < misses * 512) {    // candidates closer than 512 bytes apart on average, from the end
                // the starts below i: those whose needle ends before byte i + needle.len - 1
                return search::rfind_pair(self.data, i + needle.len - 1, needle.data, needle.len, i1, i2);
            }
        }

        end = i;
    }

    return NOT_FOUND;
}

inline size_t find_any(Str bytes) const {
    if (bytes.len < 2) { return bytes.len == 0 ? NOT_FOUND : self.find_byte(bytes.data[0]); }
    return self.len == 0 ? NOT_FOUND : search::find_any(self.data, self.len, bytes.data, bytes.len);
}

static inline (Self, Error) from(Str text, const Allocator *alloc) {    // in impl String
    Self s = { ._alloc = (uintptr_t)alloc };
    Error e = text.len <= INLINE_CAPACITY ? (Error){} : s.reserve(text.len);

    if (text.len != 0 && !e.failed()) {
        memcpy(s.data(), text.data, text.len);
        s.set_len(text.len);
    }

    return s, e;
}

inline int compare(const Self *other) const {    // in impl ops::Ord for String
    uintptr_t ha = -(self._alloc & 1);           // all ones in the heap layout, else 0, so that no branch picks it
    uintptr_t hb = -(other._alloc & 1);
    const char *pa = (const char *)(((uintptr_t)self._ptr & ha) | ((uintptr_t)self._small & ~ha));
    const char *pb = (const char *)(((uintptr_t)other._ptr & hb) | ((uintptr_t)other._small & ~hb));
    size_t la = (self._len & ha) | ((size_t)self._tag & ~ha);
    size_t lb = (other._len & hb) | ((size_t)other._tag & ~hb);
    size_t n = la < lb ? la : lb;
    uint64_t xa;
    uint64_t xb;
    memcpy(&xa, pa, sizeof(xa));                 // 8 bytes even of a shorter string: storage has 23 or more
    memcpy(&xb, pb, sizeof(xb));
    uint64_t keep = n >= 8 ? UINT64_MAX : ((uint64_t)1 << (8 * n)) - 1;
    xa = __builtin_bswap64(xa & keep);
    xb = __builtin_bswap64(xb & keep);

    if (xa != xb) { return xa < xb ? -1 : 1; }

    for (size_t i = 8; i < n; i += 8) {
        size_t at = i + 8 <= n ? i : n - 8;      // the last word overlaps bytes already found equal
        memcpy(&xa, pa + at, sizeof(xa));
        memcpy(&xb, pb + at, sizeof(xb));
        if (xa != xb) { return __builtin_bswap64(xa) < __builtin_bswap64(xb) ? -1 : 1; }
    }

    return la == lb ? 0 : la < lb ? -1 : 1;
}
```

The masks read `_ptr`, `_len`, `_small` and `_tag` of both layouts, which C23 allows through a union (6.5.2.3); the value read from the other layout is masked away. The bytes are little-endian here, as std's are everywhere ([.agents/ssot/std-fmt.md](.agents/ssot/std-fmt.md)); `__builtin_bswap64` makes the first byte the most significant. In the prototype, `(size_t)_tag` was the inline length; use whatever `as_str()` reads for it in the inline layout.

`NOT_FOUND` is `SIZE_MAX`, so the leaf's `SIZE_MAX` passes through `rfind` and `find_any` unchanged. `rfind_byte` is `find_byte` ([lib/std/string.cove:152](lib/std/string.cove#L152)) with `search::memrchr`.

### `search/portable.cove`

`rfind_pair` takes blocks of 64 starts from the end and candidates from the highest bit:

```cove
size_t rfind_pair(const char *text, size_t len, const char *needle, size_t k, size_t i1, size_t i2) {
    if (len < k) { return SIZE_MAX; }
    uint8_t b1 = (uint8_t)needle[i1];
    uint8_t b2 = (uint8_t)needle[i2];
    size_t n = len - k + 1;            // the starts left: 0 to n - 1

    for (; n >= 64; n -= 64) {
        uint64_t mask = pair_mask(text + n - 64, i1, i2, b1, b2);    // bit j: start n - 64 + j
        while (__builtin_expect(mask != 0, 0)) {
            int bit = 63 - __builtin_clzll(mask);
            size_t at = n - 64 + (size_t)bit;
            if (same_bytes(text + at, needle, k)) { return at; }
            mask &= ~((uint64_t)1 << bit);
        }
    }

    while (n > 0) {                    // the first starts one at a time
        n--;
        if (text[n + i1] == needle[i1] && same_bytes(text + n, needle, k)) { return n; }
    }

    return SIZE_MAX;
}
```

`static inline uint64_t pair_mask(const char *p, size_t i1, size_t i2, uint8_t b1, uint8_t b2)` ORs `lane_bits` of the four 16-byte pair masks at `p + 16 * j`, shifted by `16 * j`, for `j` in 0 to 3. It reads at most `p + 63 + max(i1, i2)`, which is below `text + len` for every block above.

`find_any` for `n <= 3` takes `c0 = set[0]`, `c1 = set[1]`, `c2 = set[n - 1]`. `static inline Vec16i8 equal_any(const char *p, uint8_t c0, uint8_t c1, uint8_t c2)` is the OR of three lane equalities, written as `(a <= c) & (a >= c)` (spec 7.11). Texts of 16 bytes or more step 16 bytes and end with the block at `len - 16`. Shorter texts compare byte by byte. For `n >= 4`:

```cove
uint8_t table[32] = {};    // bit c & 7 of byte c >> 3 for each byte c of the set
for (size_t j = 0; j < n; j++) { uint8_t c = (uint8_t)set[j]; table[c >> 3] |= (uint8_t)(1 << (c & 7)); }
for (size_t i = 0; i < len; i++) { uint8_t c = (uint8_t)text[i]; if ((table[c >> 3] >> (c & 7) & 1) != 0) { return i; } }
return SIZE_MAX;
```

### `search.x86_64.cove`

Extract `[[gnu::target("avx2")]] static inline (__m256i, __m256i) pair_lanes(const char *p, size_t i1, size_t i2, __m256i v1, __m256i v2)` from std-text-speed's `find_pair_avx2`: the two 32-byte halves `e0` and `e1` of the 64 starts at `p`. `find_pair_avx2` calls it as `__m256i e0, __m256i e1 = pair_lanes(text + i, i1, i2, v1, v2);`. `rfind_pair_avx2` is the portable `rfind_pair`'s loop on `pair_lanes(text + n - 64, …)`, with the test `_mm256_testz_si256(any, any) == 0` under `__builtin_expect(…, 0)` that `find_pair_avx2` uses. It hands the first starts to `portable::rfind_pair(text, n + k - 1, needle, k, i1, i2)`. The exported `rfind_pair` and `find_any` each switch on `kernel_kind()` as `find_pair` does.

The nibble tables, built in registers:

```cove
uint64_t low0 = 0;     // byte l of low1:low0 has bit h for each byte (h << 4 | l) of the set with h < 8
uint64_t low1 = 0;
uint64_t high0 = 0;    // the same for the bytes from 0x80, bit h - 8
uint64_t high1 = 0;

for (size_t j = 0; j < n; j++) {
    uint8_t c = (uint8_t)set[j];
    uint64_t bit = (uint64_t)1 << ((c >> 4 & 7) + 8 * (c & 7));
    bool upper = (c & 8) != 0;    // the low nibble's byte is in the second word

    if (c < 0x80) { low0 |= upper ? 0 : bit; low1 |= upper ? bit : 0; }
    else { high0 |= upper ? 0 : bit; high1 |= upper ? bit : 0; }
}

s.a = _mm256_broadcastsi128_si256(_mm_set_epi64x((long long)low1, (long long)low0));
s.b = _mm256_broadcastsi128_si256(_mm_set_epi64x((long long)high1, (long long)high0));
```

`[[gnu::target("avx2")]] static inline __m256i set_lanes(const ByteSet *s, const char *p)` gives `0xFF` in each lane of the 32 bytes at `p` that is in the set. With `few`, it ORs three `_mm256_cmpeq_epi8`. Otherwise:

```cove
__m256i x = _mm256_and_si256(v, _mm256_set1_epi8((char)0x8f));    // the low nibble, and bit 7 to zero pshufb's lane
__m256i r = _mm256_or_si256(_mm256_shuffle_epi8(s.a, x), _mm256_shuffle_epi8(s.b, _mm256_xor_si256(x, _mm256_set1_epi8((char)0x80))));
__m256i k = _mm256_shuffle_epi8(bits, _mm256_and_si256(_mm256_srli_epi16(v, 4), _mm256_set1_epi8(0x0f)));
return _mm256_cmpeq_epi8(_mm256_and_si256(r, k), k);
```

`pshufb` writes 0 to a lane whose index has bit 7 set. So the first shuffle answers only for bytes below `0x80`, and the second, whose index has bit 7 flipped, only for the rest. `bits` is the bit table `_mm256_setr_epi8(1, 2, 4, 8, 16, 32, 64, -128, …)` repeated four times. `set_mask(s, p)` is `_mm256_movemask_epi8(set_lanes(s, p))`. `set_mask16(s, p)` is the same two forms on 16 bytes, with the low halves of `a`, `b` and `c` (`_mm256_castsi256_si128`).

The SSE4.2 path:

```cove
#if defined(__SSE4_2__)
static constexpr bool FLAGS_SSE42 = true;
#else
static constexpr bool FLAGS_SSE42 = false;
#endif

static inline bool has_sse42() {
#if defined(__SSE4_2__) || defined(COVE_STD_NO_RUNTIME_SIMD)
    return FLAGS_SSE42;
#else
    return __builtin_cpu_supports("sse4.2");
#endif
}

/** Bytes 0 to h and len - h to len of p, h being 8 from 8 bytes up, else 4: 16 or 8 lanes; needs 4 <= len <= 16. */
[[gnu::target("sse4.2")]] static inline __m128i overlapping(const char *p, size_t len) {
    if (len >= 8) {
        uint64_t lo;
        uint64_t hi;
        memcpy(&lo, p, 8);
        memcpy(&hi, p + len - 8, 8);
        return _mm_set_epi64x((long long)hi, (long long)lo);
    }

    uint32_t lo;
    uint32_t hi;
    memcpy(&lo, p, 4);
    memcpy(&hi, p + len - 4, 4);
    return _mm_cvtsi64_si128((long long)((uint64_t)lo | (uint64_t)hi << 32));
}

[[gnu::target("sse4.2")]] static size_t find_any_short(const char *text, size_t len, const char *set, size_t n) {
    __m128i bytes = n >= 4 ? overlapping(set, n)
        : _mm_cvtsi32_si128((int)((uint32_t)(uint8_t)set[0] | (uint32_t)(uint8_t)set[1] << 8 | (uint32_t)(uint8_t)set[n - 1] << 16));
    int lanes = n >= 8 ? 16 : n >= 4 ? 8 : 3;

    if (len < 16) {
        int h = len >= 8 ? 8 : 4;
        int at = _mm_cmpestri(bytes, lanes, overlapping(text, len), 2 * h, 0);    // 16 when nothing matches
        return at >= 2 * h ? SIZE_MAX : at < h ? (size_t)at : len - (size_t)(2 * h) + (size_t)at;
    }

    int at = _mm_cmpestri(bytes, lanes, _mm_loadu_si128((const __m128i *)text), 16, 0);
    if (at < 16) { return (size_t)at; }
    at = _mm_cmpestri(bytes, lanes, _mm_loadu_si128((const __m128i *)(text + len - 16)), 16, 0);
    return at < 16 ? len - 16 + (size_t)at : SIZE_MAX;
}

size_t find_any(const char *text, size_t len, const char *set, size_t n) {    // the exported dispatch
    if (n <= 16 && len >= 4 && (len < 16 || (n > 3 && len < 32)) && has_sse42()) {
        return find_any_short(text, len, set, n);
    }

    switch (kernel_kind()) {
    case KERNEL_AVX2: return find_any_avx2(text, len, set, n);
    case NO_KERNEL: break;
    }

    return portable::find_any(text, len, set, n);
}
```

`_mm_cmpestri`'s mode 0 is `_SIDD_UBYTE_OPS | _SIDD_CMP_EQUAL_ANY | _SIDD_LEAST_SIGNIFICANT`; write the three names. `immintrin.h`, which the file already imports, declares the intrinsics, and the import list names only the `__` types (step 2). The prototype's first version tested `at == 2 * h` for no match and failed one random case in 76 on texts of 4 to 15 bytes, since `pcmpestri` returns 16, not the length given; the test is `at >= 2 * h`.

`find_any_avx2(text, len, set, n)`:

1. `len < 16`: return `portable::find_any(text, len, set, n)`.
2. Build the `ByteSet`: `few = n <= 3`, then the three broadcasts or the two tables.
3. `len < 32`: `set_mask16` at `text`, then at `text + len - 16`.
4. 128 bytes a step: four `set_lanes`, their OR tested with `_mm256_testz_si256`, `break` on a match.
5. 64 bytes a step: two `set_lanes`, tested the same way; on a match, `ctzll` of the two movemasks joined.
6. One 32-byte block with `set_mask` if 32 bytes or more are left, then, if any bytes are left, `set_mask` at `text + len - 32`, which overlaps bytes already tested.

---

## Ordered Implementation Steps

std-text-speed must be implemented first. Its leaf `std::string::search`, its `rare_pair`, its `FLAGS_KERNEL`, `kernel_kind` and `find_pair_avx2`, and its test runs with `-DCOVE_STD_NO_RUNTIME_SIMD` are what steps 1 to 5 change or use. bench-compare-zig must be implemented before step 8, which adds Zig rows in its form.

1. **`lib/std/string/search/portable.cove`.** Add `memrchr`, `pair_mask`, `rfind_pair`, `equal_any` and `find_any` as `## Public API` and `## Internal Structure` give them, after `find_pair`. Check: a scratch file that imports `std::string::search::portable` passes `flock … cove check`.
2. **`lib/std/string/search.x86_64.cove`.** Add `__m128i` to the `import c "immintrin.h"` list, and `portable::memrchr` to the export list. Extract `pair_lanes` and make `find_pair_avx2` call it. Add `rfind_pair_avx2`, the exported `rfind_pair`, `ByteSet`, `set_lanes`, `set_mask`, `set_mask16` and `find_any_avx2`. Add `FLAGS_SSE42`, `has_sse42`, `overlapping` and `find_any_short`, then the exported `find_any`, which tries the SSE4.2 path before its switch. Extend the header comment to name the new kernels and to say that the SSE4.2 path follows the file's rule for choosing. Check: `grep -c 'switch (kernel_kind())' lib/std/string/search.x86_64.cove` prints 3, and `grep -c '__builtin_cpu_supports' lib/std/string/search.x86_64.cove` prints 2.
3. **`lib/std/string.cove`.** In `impl Str`, add `rfind_byte` after `find_byte`, then `rfind` after `find`, then `find_any` after `rfind`. In `impl String`, add `from` after `make`; if plan std-const-element-access has made `data()` const, call `data_mut()` there instead. After `impl ops::Eq for String`, add `impl ops::Ord for String` as `## Internal Structure` gives it, with a doc comment that names the storage rule its first load needs. At `reserve`'s move to the heap, add a comment that every heap block holds more than `INLINE_CAPACITY` bytes, since `compare` reads 8 bytes of any string. Then add `impl char *` and `impl const char *` with `to_str()`. Rewrite `view`'s doc comment ([lib/std/string.cove:52-55](lib/std/string.cove#L52)) to say that it is `text.to_str()` written as a function. Update the module comment (lines 5-7) to name `to_str`. Check: `awk 'length > 120' lib/std/string.cove` prints only the lines it printed before.
4. **`lib/std/string.cove`, only if plan std-string-builder is already implemented.** In `Builder::finish`, replace the copy of a text still in a caller's buffer (its own `reserve` and `memcpy`) with `String::from(b.as_str(), alloc)`, as that plan's "What later plans take from this one" asks. Otherwise std-string-builder makes this change itself.
5. **`tests/std/source/string/search_test.cove`** (std-text-speed creates it). Add a random test of `portable::rfind_pair`, `search::rfind_pair` and, on x86-64 with AVX2, `search::rfind_pair_avx2` against a naive reverse search, on the same 200,000 cases over `"aab "` that `find_pair` gets. Add a random test of `portable::find_any`, `search::find_any` and, with AVX2, `search::find_any_avx2` against a naive search: texts of 0 to 300 random bytes of all 256 values, sets of 2 to 6 bytes and, one case in seven, 7 to 259 bytes. Add a second random test for the short texts the SSE4.2 path takes: 400,000 cases of texts of 0 to 39 bytes and sets of 1 to 20 bytes, both drawn from the 18 bytes `"ab;( {}\x80\xffxyzqjkvw"`, the sets from its last 16 so that the text holds bytes outside them, each in a block of exactly its length from `mem::heap`, checked through `Str::find_any` and, when `has_sse42()`, `search::find_any_short`, against the naive search. Test `FLAGS_SSE42` and `has_sse42()` the way std-text-speed tests `FLAGS_KERNEL` and `kernel_kind()`: `flags` by the test's own `#if defined(__SSE4_2__)`, and `want` as `flags` under `#if defined(__SSE4_2__) || defined(COVE_STD_NO_RUNTIME_SIMD)`, else `__builtin_cpu_supports("sse4.2")`. Add the fixed `find_any` rows of `## Expected Behaviour`. Check: `flock … cove test --filter search_test` in `tests/std` passes, again with `--cflag -march=x86-64-v2` and with `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`.
6. **`tests/std/source/string_test.cove`.** Add `views_rfind` and `views_find_any` with the tables of `## Architecture Decisions`. Add `rfind_agrees_with_a_naive_search`, a copy of `find_agrees_with_a_naive_search` ([line 224](tests/std/source/string_test.cove#L224)) that compares `rfind` with a new `rfind_naively`. Add `rfind_agrees_at_every_candidate_gap`, the mirror of std-text-speed's `find_agrees_at_every_candidate_gap`, with `"zebra"` written at offset 0, at 96 or nowhere. Add `a_string_from_a_view`, `strings_order_with_operators` and `c_strings_to_str` from `## Expected Behaviour`. Add `string_compare_agrees_with_str_compare`: 200,000 pairs of texts of 0 to 39 bytes over `"abc"` with one byte in 50 above `0x80`, the second a copy of the first with one byte in 12 changed, so that long equal prefixes occur; each pair made into `String`s with `String::from`, so both layouts meet, and the sign of `String`'s `compare` checked against the sign of `Str::compare` of the texts. In `a_zero_str_through_every_str_method` ([line 783](tests/std/source/string_test.cove#L783)), add `rfind`, `rfind_byte` and `find_any` on `(Str){}`. Check: `flock … cove test --filter string_test` passes in debug and with `--release`.
7. **`tests/std/source/sort_test.cove`.** After `structs_sort_by_their_impl` ([line 255](tests/std/source/sort_test.cove#L255)), add `strings_sort_by_their_bytes`: 1,000 `String`s from `String::from` of random lowercase texts of 0 to 40 bytes, half of them starting with one of the prefixes `"std__string__"` and `"cove__"`, so both layouts and long equal prefixes occur, sorted with `sort::sort<String>`, then compared one by one with `sort::sort<Str>` of the same texts' views; free them all. Check: `flock … cove test --filter sort_test` passes.
8. **`bench/compare`.** In [harness.cove:99](bench/compare/source/harness.cove#L99), make `words` one byte longer, `char words[TEXT_SIZE + 1];`, so that its zero last byte terminates it for `strcspn`; reword its doc comment. In `text_test.cove`, add `std_rfind`, `std_find_any` and `c_strcspn` beside `std_find`, `compare_rfind` and `compare_find_any` beside `compare_find`, the benchmarks `rfinds_tehn` (`rfind "tehn" 64 KiB`), `finds_any_of_3_bytes` (`find any of "xyz" 64 KiB`) and `finds_any_of_8_bytes` (`find any of 8 bytes 64 KiB`, the set `"xyzqjkvw"`), and the tests `rfinds_alike` (needles `"tehn"`, `"the zebra"`, and the 9 bytes of `words` at offset 30,000, found at 30,000 or later) and `finds_any_alike` (both sets, and `" "`'s first index). Contenders: for `rfind`, `string_view::rfind` (C++, `cxx_rfind`), `memchr::memmem::rfind` (Rust, `rust_rfind_memmem`) and `str::rfind` (Rust, `rust_rfind_str`); for `find_any`, `strcspn` (C), `string_view::find_first_of` (C++, `cxx_find_any`) and, for 3 bytes, `memchr::memchr3` (Rust, `rust_find_any_memchr3`), for 8 bytes `iter().position` over a `[bool; 256]` table (Rust, `rust_find_any_table`). Declare the new functions in `source/foreign.h` after `cxx_find` and `rust_find_str`, write them in `cxx/compare.cpp` after `cxx_find` and in `rust/src/lib.rs` after `rust_find_str`, each in the form of its neighbour. Add the Zig rows in bench-compare-zig's form: `export fn zig_rfind(in: *Inputs, n: usize) void` over `std.mem.findLast(u8, text, needle)` and `export fn zig_find_any(in: *Inputs, n: usize) void` over `std.mem.findAny(u8, text, needle)`, each keeping the `?usize` and writing `maxInt(u64)` for null, as `zig_find` does, in `bench/compare/zig/compare.zig` after `zig_find`. Declare both in `foreign.h` after `zig_find`. Measure `mem.findLast (Zig)` after `rfind`'s last Rust row and `mem.findAny (Zig)` after each `find any` work's last Rust row, and add `zig_rfind` and `zig_find_any` last to the `names` and `loops` of `rfinds_alike` and `finds_any_alike`. Update the comment at the top of `text_test.cove`, naming the Zig functions too. Check: `flock … cove test` in `bench/compare` (the same-answer tests) passes.
9. **Build and test everything.** Run `make`, then `make test`. Then run `make PROFILE=release bench-compare` alone under the lock. Check this plan's rows against `## Expected Behaviour`, and check every figure the plan's documents quote against the run or a measurement of the implementation. Add only this plan's rows, Zig's included, to both flag sets' tables in [docs/performance.md](docs/performance.md), each after the rows of its work as the run prints them; leave every other figure for the full refresh at the end of the stack (user decision, 2026-12-06), and say in the commit message that the rows come from a run of their own.
10. **Documents.** Make every change in `## Documentation Impact`, with figures from step 9's run or from `## Addendum: Measurements`, each with its source and date.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/string/search/portable.cove` |
| Modify | `lib/std/string/search.x86_64.cove` |
| Modify | `tests/std/source/string/search_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/source/text_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/sort.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/build.md` |
| Modify | `docs/performance.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All are unit-testable in `tests/std` unless marked.

**`Str::rfind`:** the rows of its decision table, and:

- `("aaab").rfind("ab")` = 2; `("abab").rfind("ab")` = 2; `("abab").rfind("ba")` = 1.
- 4,096 bytes of `'.'` with `'z'` at every multiple of `g`, for `g` in {1, 100, 511, 512, 513, 600, 1000, 5000}, and `"zebra"` at offset 0, at 96 or nowhere: `rfind("zebra")` gives 0, 96 or `NOT_FOUND`, as `rfind_naively` does. Which stage runs is not visible; the test checks only the index.
- Every random case of `rfind_agrees_with_a_naive_search` agrees with `rfind_naively`.
- `(Str){}`: `rfind("")` = 0, `rfind("a")` = `NOT_FOUND`.

**`Str::rfind_byte`:** `("hello").rfind_byte('l')` = 3; `("hello").rfind_byte('z')` = `NOT_FOUND`; `(Str){}` gives `NOT_FOUND`.

**`search::rfind_pair`** (portable, AVX2 and the switch) agrees with a naive reverse search on 200,000 random cases. Fixed cases, `k` the needle's length:

| `text`, `len` | needle, `i1`, `i2` | Result |
| --- | --- | --- |
| `"abdabd"`, 6 | `"abd"`, 2, 0 | 3 |
| `"abdabd"`, 5 | `"abd"`, 2, 0 | 0 (the second match does not fit) |
| `"ab"`, 1 | `"ab"`, 1, 0 | `SIZE_MAX` (len < k) |
| `"ab"`, then 100 × `'a'` (102 bytes) | `"ab"`, 1, 0 | 0 (a match in the first starts, after one 64-start block) |

**`Str::find_any`:** the rows of its decision table, and:

- For each length `L` in {1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 200} and each position `p < L`: `L` bytes of `'.'` with `';'` at `p` give `p` for the set `";"`, `";,"`, `";,!"` and `";,!?{}"`; without the `';'`, `NOT_FOUND`.
- The set `"\x80\xFF"` in `"abc\xFF"` gives 3; in `"\x7F\x00"`, `NOT_FOUND`.
- A set holding all 256 byte values finds index 0 of any non-empty text.
- `(Str){}`: `find_any("ab")` = `NOT_FOUND`; `("ab").find_any((Str){})` = `NOT_FOUND`.
- The SSE4.2 path's edges, through `Str::find_any`: for each text length in {4, 7, 8, 15, 16, 31} and each set of 2, 3, 4, 7, 8 and 16 distinct bytes, a match at the first byte, at the last, at `h - 1` and `h` of the short loads, and none.

**`search::find_any`** (portable, AVX2, SSE4.2 and the switch) agrees with a naive search on every random case of step 5. `FLAGS_SSE42` and `has_sse42()` give the test's own reading of the flags and the processor, in every run of `tests/std`.

**`String::from`:**

- `String::from("", nullptr)`: length 0, `Error` success, `data()` is `""`.
- 22 bytes, through string_test's counting allocator: length 22, inline, no call of the allocator.
- 23 bytes, the same: one `allocate` of 24 bytes (`counter.asked == 24`), `capacity()` 23, the bytes and a terminator.
- 23 bytes with the counting allocator `failing`: `OUT_OF_MEMORY` in `error::STD`, length 0, no block held (`counter.blocks == 0`), and `free()` calls nothing.
- A copy is independent: appending to it leaves the source view's bytes unchanged.

**`impl ops::Ord for String`:** with `a` = `"abc"`, `b` = `"abd"`, `c` = `"ab"` and `d` a 30-byte string starting `"abc"`: `a < b`, `c < a`, `a < d`, `!(a < a)`, `a <= a`, `b > d`; `a.compare(&b) < 0`. `"\x80"` orders after `"\x7f"`, and a 23-byte string after its own 22-byte prefix. The sign of `compare` equals `Str::compare`'s on every random pair of step 6. Strings of both layouts sort as their views do (step 7).

**`to_str`:** `char *p` at `"hello"` gives length 5 and `data == p`; a `const char *` at `""` gives length 0 and a non-null `data`; `argv[0].to_str().len == strlen(argv[0])`. The two errors of the decision table are checker errors already (manual, by `cove check` of a scratch file).

**Manual (step 9):** `make PROFILE=release bench-compare` shows `rfind "tehn"` at least 10 times as fast as each C++ and Rust contender, `find any of "xyz"` at about parity with `memchr3` (0.85 or better), and `find any of 8 bytes` faster than `strcspn` and the Rust table. The Zig rows are reported as measured; Zig was not part of the prototype.

---

## Verification

- `make` builds with clang-tidy clean.
- The size formula, run on each file of `lib/std` this plan changes before and after it; the sum of the differences is at most 380:

    ```sh
    python3 -c 'import sys
    n = 0; c = False
    for l in open(sys.argv[1]):
        s = l.strip()
        if c: c = "*/" not in s; continue
        if s.startswith("/*"): c = "*/" not in s; continue
        if s and not s.startswith("//"): n += 1
    print(n)' lib/std/string/search.x86_64.cove
    ```

- `make test` passes, with `tests/std` in debug, `--release`, `--release --cflag -UNDEBUG`, under UBSan, at each `-march` level, and for AArch64 and RISC-V 64 under QEMU, where the portable kernels and `memrchr` run. `tests/project/test_vscode.sh` finds a doc comment on every new declaration.
- `grep -n 'not yet written\|not written yet' ROADMAP.md .agents/ssot/strings.md` finds nothing about `to_str`.
- `make docs` builds with `--strict`.
- `make PROFILE=release bench-compare` (step 9), with the manual expectations above.

---

## Documentation Impact

- **[docs/std/string.md](docs/std/string.md):** the intro (lines 5-12) names `to_str()` on C strings. The Function table (line 56) gains a line for `p.to_str()` on `char *` and `const char *`, cost `strlen`, beside `view`, which it names as the same. In the `Str` table (lines 60-70), add `rfind_byte(c)` (`memrchr`), `rfind(needle)` (the cost of `find` in reverse, as std-text-speed's text gives it, with an empty needle at `len`) and `find_any(bytes)` ("below 32 bytes of text and up to 16 bytes of set, SSE4.2's `pcmpestri` on x86-64; otherwise up to 3 bytes compared one by one and more by nibble tables, 16 to 128 bytes a step, with AVX2; each chosen by the flags, or asked of the processor where the flags leave it open; else portable vectors for up to 3 bytes and a byte loop over a bitmap"). The paragraph at lines 72-74 adds that `<` orders two `String`s and `sort::sort<String>` sorts them. In the `String` table (lines 78-90), add `String::from(text, alloc)`, must use, with its cost. Line 51's list of methods that are not `inline` adds `rfind`. Line 129's sentence on names taken program-wide adds `to_str` on `char *` and `const char *`. In Performance, the "A scratch string, copied exactly" bullet (lines 175-177) becomes `String::from(scratch.as_str(), alloc)`, and a new bullet gives `sort<String>`'s cost against Rust's `sort_unstable` on `Vec<String>`: 5.25 against 5.96 ms on 100,000 random strings, 7.38 against 6.66 on identifiers that share prefixes, and `sort<Str>` of views level with Rust's `Vec<&str>`, citing this plan's measurements of 2026-12-06 until the stack's refresh replaces them. The leaf paragraph std-text-speed adds after the `Str` table names `rfind_pair` and `find_any`.
- **[docs/std/sort.md:80](docs/std/sort.md#L80):** "Sort `Str` views (`string::view(p)`)" becomes `p.to_str()`, and the item adds that `String`s sort with `sort::sort<String>`.
- **[docs/tour.md:472](docs/tour.md#L472):** the Strings bullet adds `argv[1].to_str()` for a C string, and that `String`s order with `<`.
- **[docs/from-c.md](docs/from-c.md), C patterns table**, after the `strncmp` row (line 186): `strrchr(s, c)` or `memrchr` → `s.rfind_byte(c)`; `strpbrk(s, set)` or `strcspn` → `s.find_any(set)`; `strdup(s)` → `String t, Error e = String::from(s.to_str(), nullptr);`; `strlen(p)` to view a C string → `p.to_str()`. Each links [The standard library](rationale.md#the-standard-library).
- **[docs/rationale.md](docs/rationale.md), The standard library:** in Why ([line 1408](docs/rationale.md#L1408)), after the `Str::find` sentence std-text-speed writes, one sentence on `rfind` and `find_any` with the figures of the addendum against Rust and C++. In Cost ([line 1410](docs/rationale.md#L1410)), `find_any` builds its set per call, about 1 to 4 ns, and where the flags leave the choice open, a test of the processor's features. One sentence on `String`'s `compare`: no branch on the layout, 8 bytes a step. In Not chosen (after [line 1443](docs/rationale.md#L1443)): Two-Way or Rabin–Karp for `rfind`, as memchr's `FinderRev` (no prefilter, 15 to 70 times slower on the measured rows); `pcmpistri` for `find_any` (needs a terminator), and `pcmpestri` past 31 bytes of text or 16 bytes of set (slower than the nibble tables from 64 bytes up, and it ends at 16 bytes of set); a lookup table in memory for the AVX2 kernel's nibble tables (store forwarding, [^store-forwarding]); a keyed `string::sort` that sorts prefixes and indexes and then moves the strings ([^keyed-sort]).
- **[docs/build.md:813-848](docs/build.md#L813)**, Instruction sets: `Str::rfind` and `Str::find_any`'s AVX2 kernels join `Str::find` in the row std-text-speed writes. `find_any`'s `pcmpestri` path for short texts is chosen the same way, at compile time from `-march=x86-64-v2`, which enables SSE4.2, and asked of the processor below that unless `COVE_STD_NO_RUNTIME_SIMD` is defined.
- **[docs/performance.md](docs/performance.md):** this plan's rows only, Zig's included, from step 9's run, and the intro's list of works adds reverse search and finding any of a set of bytes. No whole run is pasted: the full refresh at the end of the stack does that (user decision, 2026-12-06).
- **[ROADMAP.md:58](ROADMAP.md#L58):** the Strings item names this plan, then becomes done when it is merged. [Line 83](ROADMAP.md#L83): "(not written yet; `string::view(p)` stays for now)" becomes "(written; `string::view(p)` stays)".
- **[.agents/ssot/strings.md](.agents/ssot/strings.md):** in Decisions (line 7), "a C string gets `to_str()` (not yet written)" becomes "a C string gets `to_str()`, an inherent impl on `char *` and `const char *` in `std::string`". In Plan choices, a paragraph for this plan: `String` implements `ops::Ord` with masks that pick the layout and 8-byte words, the first read even of a shorter string, so every heap block a `String` holds keeps more than `INLINE_CAPACITY` bytes; a keyed `string::sort` was measured and not added; `String::from` is `inline`, inline up to 22 bytes and exact above; `rfind` mirrors `find`'s three stages and 512-byte rule from the end; `rfind_byte` calls `memrchr`, declared in Cove; `find_any` takes the set as a `Str`, empty finding nothing.
- **[.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md):** a plan-choices paragraph: the reverse pair kernel beside `find_pair`; `find_any`'s SSE4.2 path, `pcmpestri` for sets of up to 16 bytes in texts of 4 to 31 bytes (16 to 31 only from 4 bytes of set), loaded in two overlapping halves so that nothing past the text or the set is read, chosen by `FLAGS_SSE42` and `has_sse42()` under std-text-speed's rule before the `Kernel` switch; `find_any`'s AVX2 kernel, compares up to 3 bytes and Muła's nibble tables above, built in registers, 128 then 64 bytes a step, overlapping last blocks, the portable byte loop below 4 bytes, for sets over 16 bytes below 16, and without SSE4.2; the portable `find_any` and its bitmap. Extend the known gap on untested kernels to these two.
- **[.agents/ssot/README.md:36](.agents/ssot/README.md#L36):** the Strings line says `to_str()` exists ("C strings get `to_str()`").

No spec, README or `ARCHITECTURE.md` change: no language rule and no compiler stage moves.

---

## Potential Challenges

- **An `inline` function cannot call a module static (spec 7.5).** `find_any`, `rfind_byte` and `from` call only exported functions: `search::find_any`, `search::memrchr`, `reserve`, `data` and `set_len`.
- **A `[[gnu::target]]` helper inlined into a function without that target fails to compile.** Call `pair_lanes`, `set_lanes`, `set_mask` and `set_mask16` only from the AVX2 kernels, and `overlapping` only from `find_any_short`. The exported `find_any` calls `find_any_short` as a function, which needs no shared target.
- **Building the nibble tables in an array costs about 6 ns per call.** Byte stores read back by a 16-byte load cannot be forwarded and wait for the cache. Keep the four `uint64_t` locals and `_mm_set_epi64x` ([^store-forwarding]).
- **`String::from` written with direct field stores was slower.** A version that set `_small` and `_tag` itself took 12.0 ns a string in the realistic loop against 8.1 for the `reserve`, `data` and `set_len` form; keep the form `## Internal Structure` shows.
- **The two needle positions of `rfind`'s first probe are the reverse of `find`'s.** `i1` is the last byte, so `memrchr` searches `self.data + i1` for `end` bytes, and the candidate start is `at - self.data - i1`.
- **`pcmpestri` returns 16 when nothing matches, not the length it was given.** With 8 lanes of text, a test `at == 8` misses that case and turns "not found" into an index past the text; the prototype did, in one random case in 76. Test `at >= 2 * h`.
- **Nothing past the text or the set may be read.** A plain 16-byte load of a short set or text would be simpler and never fault inside a page, but AddressSanitizer reports it in a user's sanitized build, and the random tests allocate every text and set at exactly its length to catch it. The overlapping halves read only bytes inside.
- **`compare`'s first load needs 8 bytes of storage behind every string.** It holds while heap blocks come only from `reserve` past 22 bytes and from std-string-builder's `finish()` (56 bytes or more). A later change that lets a `String` adopt a smaller block must copy it inline instead, or `compare` reads past the block.
- **Noisy runs on WSL2.** Ratios near 1, such as `find_any` against `memchr3`, can flip between runs. Report the run as printed.

---

## Critical Files

- [plans/std-text-speed.md](plans/std-text-speed.md): the leaf, `rare_pair`, `find_pair`, `find_pair_avx2`, `FLAGS_KERNEL`, `kernel_kind`, the rule for choosing kernels and `COVE_STD_NO_RUNTIME_SIMD`, and its new `find`, which `rfind` mirrors.
- [plans/bench-compare-zig.md](plans/bench-compare-zig.md): the form of a Zig row, `compare.zig`, and the rule for benchmark figures across the stack.
- [lib/std/string.cove](lib/std/string.cove): `Str`'s methods, `String::make`, `reserve`, `set_len`, `impl ops::Ord for Str` (line 217), `impl ops::Eq for String` (line 400).
- [lib/std/posix/io.cove:10](lib/std/posix/io.cove#L10): the precedent for declaring a hidden C library function in Cove.
- [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove): the run-time choice precedent std-text-speed follows.
- [tests/std/source/string_test.cove](tests/std/source/string_test.cove): `Counter`, `find_naively` and `find_agrees_with_a_naive_search`.
- [bench/compare/source/text_test.cove](bench/compare/source/text_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/foreign.h](bench/compare/source/foreign.h).
- [.agents/ssot/strings.md](.agents/ssot/strings.md), [.agents/ssot/impls-on-built-in-and-pointer-types.md](.agents/ssot/impls-on-built-in-and-pointer-types.md), [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md).

---

## Non-Goals

- **`rfind_any`, and `find_not_any` (`strspn`).** Neither was asked for. The `find_any` kernels give each with the same tables, so a later plan can add them when a caller needs one.
- **The traits `AsStr` and `ToStr`.** They wait for a generic that needs them (user decision, 2026-11-29).
- **`to_str()` on `signed char *`, `unsigned char *` or arrays.** C strings are `char`; an array is written `string::view(buf)`.
- **An AArch64 target file for the new kernels.** The portable vectors compile to Neon, and without Arm hardware nothing can be measured (user decision, 2026-12-05).
- **A keyed `string::sort`** for `String` arrays (question 1, [^keyed-sort]), and a `String` layout that keeps its bytes out of line (the layout is the user's decision).
- **`sort<String>` and `String::from` in `bench/compare`** ([^bench-scope]).
- **Removing `string::view`.** It stays (user decision, 2026-11-29).

---

## Addendum: Measurements

Measured on 2026-12-06 on a Ryzen 9 7900 (Zen 4) under WSL2, with scratch harnesses in Cove (release profile, `COVE_HOME` set to the prototype std on top of std-text-speed's prototype), C++ (`clang++-20 -O3`, libstdc++, glibc 2.39) and Rust (toolchain 1.89, `opt-level = 3`, fat LTO, memchr 2.8.3). Figures are the best of 7 runs, in ns per call unless noted; where the prototype ran several times, the range is shown. The 64 KiB text is `bench/compare`'s `words` generator (its words, no `z`), so no needle or set below occurs in it unless noted.

**Reverse search, 64 KiB:**

| Needle | Prototype `rfind` | `memchr::memmem::rfind` | `str::rfind` | `string_view::rfind` |
| --- | --- | --- | --- | --- |
| "the zebra" | 458–477 | 31,303 | 18,429 | 115,759 |
| "zebra" | 458–479 | 7,253 | 7,342 | 115,682 |
| "tehn" | 698–751 | 26,265 | 17,036 | 117,757 |

Without the pair kernel (stages 1 and 2 only), "tehn" took 17,855 ns. `rfind_byte('z')`: 457–483, through glibc's `memrchr`; Rust's `memchr::memrchr` took 410, and C++ calling `memrchr` 456.

**Find any, 64 KiB:**

| Set | Prototype `find_any` | Rust | `strcspn` | `string_view::find_first_of` |
| --- | --- | --- | --- | --- |
| "xyz" | 657–670 (717 with 64-byte steps only) | `memchr3` 624 | 2,398 | 116,565 |
| 8 bytes | 1,076–1,330 | `position` over a table 13,581; `str::find(&[char])` 197,506 | 2,404 | 116,578 |
| 16 bytes | 1,100–1,350 | table 13,310 | 2,416 | 119,997 |

**Find any, short texts** (`";("` and `" ;(){}"` in `"hello_world_identifier;x"`, found at 22; `";/"` in a 72-byte line of C, found at 60; `" ;"` in `"hello_w;rl"`, found at 7). The prototype with the SSE4.2 path was built at default flags, at `-march=x86-64-v2` and at `-march=x86-64-v3`:

| Case | Before the SSE4.2 path | Default | x86-64-v2 | x86-64-v3 | `memchr2` | `strcspn` | `find_first_of` |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 2 bytes in 24 | 2.39–2.96 | 2.67–2.85 | 2.88 | 2.04–2.06 | 3.37–3.41 | 2.55–2.67 | 6.96–7.40 |
| 2 bytes in 72 | 2.21–3.20 | 3.46–3.58 | 3.69–3.72 | 2.46–2.53 | 3.99–4.01 | 3.35–3.74 | 20.23–22.61 |
| 6 bytes in 24 | 7.08–7.42 | 3.01–3.07 | 2.65–2.67 | 2.64–2.66 | — (`str::find(&[char])` 52.15) | 2.64 (4.14 in an earlier run) | 45.65–48.22 |
| 2 bytes in 10 | 5.74–6.06 | 2.04–2.27 | 0.81–0.82 | 0.91–0.93 | — | — | — |

The 2-byte cases of 16 bytes or more do not take the SSE4.2 path; their spread between columns is the run-time test, code layout and noise. At default flags the 6-byte case pays for the test of SSE4.2 and one more call than at x86-64-v2, where `has_sse42()` is a constant and the path is inlined into the exported `find_any`. An earlier version of the path took sets of 4 to 16 bytes in texts of 16 to 31 bytes only, from inside the AVX2 kernel, and cost 3.3 ns at default flags; testing SSE4.2 in the exported `find_any`, before the switch, saves a call.

The first AVX2 kernel, with its tables in arrays, took 13 to 17 ns on the 24-byte cases, and 41 cycles a call on the 72-byte one, most of them waiting at the first load of the tables. Built in registers, it took 2.1 ns on the 72-byte case in a loop that did nothing else.

**`String::from`:**

| Case | Prototype | Rust `String::from` | C++ `std::string(sv)` |
| --- | --- | --- | --- |
| 1,000 texts of 1 to 32 bytes, each kept, then freed | 7.92–8.29 per string | 10.33 | 8.77 |
| one 10-byte text, made and freed | 6.05–6.49 | 7.75 | 0.72 (length known to the compiler) |
| one 40-byte text, made and freed | 13.1–16.3 | 7.61 | 7.92 |

The single 40-byte case pays for `reserve`'s path through `list::grow` and the allocator's table, and for a store-forwarding stall when the multiple-value return copies the `String` just written; in a loop that keeps its strings, the prototype is the fastest of the three.

**Sorting 100,000 strings** (ms; Rust and C++ subtract the copy of the unsorted array, Cove's figures include it, 0.05 ms):

| Strings | Rust `sort_unstable`, `Vec<String>` | C++ `std::sort`, `vector<string>` | `sort<Str>` | Rust `Vec<&str>` |
| --- | --- | --- | --- | --- |
| random, 1 to 32 bytes | 5.96 | 12.71–15.55 | 4.96–5.18 | 5.41 |
| identifiers with shared prefixes, 9 to 29 bytes | 6.66 | 13.01–14.71 | 5.22–5.60 | 5.28 |

`compare` for `String`, each version sorting with `sort::sort<String>`:

| `compare` | Random | Identifiers |
| --- | --- | --- |
| `as_str()`, then `Str::compare` (the first draft) | 9.33–10.0 | 8.59–9.08 |
| a select hinted with `__builtin_unpredictable`, or words for two inline strings only | 10.0 | — |
| masks, then `Str::compare`'s `memcmp` | 7.39 | 7.75–7.86 |
| masks, the first 8 bytes as a word, then `memcmp` | 5.59 | 9.04 |
| masks, the first 16 bytes as one 128-bit word, then 8-byte words | 11.7 | 9.0 |
| **masks, then 8-byte words (this plan)** | **5.20–5.25** | **7.37–7.38** |

With masks, the sort's branch misses fell from 60 million to 9.8 million. A 32-byte struct holding a `Str` and padding sorted in 5.9 to 6.4 ms with `memcmp`, and a 24-byte one in 5.7 to 6.2, so the element's size costs little; reading bytes inside the moving elements and choosing the layout cost the rest.

Keyed sorts of the same `String` arrays: keys sorted with `sort::sort`, then the strings moved into place ([^keyed-sort]):

| Keys, then | Random | Identifiers |
| --- | --- | --- |
| 32-byte keys (prefix, pointer, length, index), strings copied out and back, buffers reused | 2.56–2.58 | 5.70–5.82 |
| 24-byte keys, strings moved along cycles in place, buffers reused | 3.65 | 6.87 |
| 32-byte keys, strings copied out and back, both buffers from `malloc` per call | 4.54 | 7.73 |
| 32-byte keys, in place, keys from `malloc` per call | 4.53 | 7.65 |
| 16-byte keys (prefix, pointer to the `String`), strings copied out and back, `malloc` per call | 2.11 | 9.12 |
| 16-byte keys, in place, `malloc` per call | 3.00 | 10.62 |

**Checks:**

- 300,000 random cases of `rfind`, `rfind_pair` (portable and the switch) and `find_any` (portable and the switch) against naive searches, with bytes of all 256 values in the `find_any` cases, passed.
- So did 400,000 short cases of `find_any` (texts of 0 to 39 bytes and sets of 1 to 20, each in a block of exactly its length).
- Both ran under ASan and UBSan on x86-64 with AVX2 at default flags, at `-march=x86-64-v2`, at `-march=x86-64-v3` and with `-DCOVE_STD_NO_RUNTIME_SIMD`, all with `-D_GNU_SOURCE` (glibc's own `memrchr` declaration beside Cove's), and for AArch64 under QEMU.
- 2,000,000 random pairs of `String`s of 0 to 39 bytes, with long equal prefixes and bytes above `0x80`, gave the sign of `Str::compare` under the masked word `compare`, under ASan and UBSan and for AArch64 under QEMU.

---

## Implementation Notes

- **The x86-64 kernels take `pshufb` and `pcmpestri` from `nmmintrin.h`, not `immintrin.h`, and are otherwise written in vector types.** The plan's step 2 adds `__m128i` to the leaf's `import c "immintrin.h"` line, but plan std-text-speed had removed that line: every program that imports `std::string` reads the leaf's headers, and `immintrin.h` made a first `cove check` of such a file 9 to 15 times slower. Vector types cannot shuffle bytes by indexes known at run time (clang does not turn a lane-indexed loop into `pshufb`), and at default flags clang reports the target builtins as absent, so Cove does not declare them. `nmmintrin.h`, SSE4.2 and the SSE headers it includes, a ninth of `immintrin.h`, gives `_mm_shuffle_epi8`, `_mm_movemask_epi8` and `_mm_cmpestri`; clang joins the two 16-byte `pshufb`s of a 32-byte shuffle into one `vpshufb ymm`, and the two movemasks into one `vpmovmskb ymm`. `ByteSet`'s fields are `Vec32u8`, `pair_lanes` returns `Vec32i8`s, and the 32-lane masks come from `lane_bits32`. The coordinator chose this over dropping the two kernels (2026-12-07). Its costs, measured 2026-12-07 on a file importing only `std::string`, with a fresh cache directory: a first `cove check` takes 0.59 s with the release cove instead of 0.31, and 2.9 s with the debug cove instead of 2.0; once the header cache holds, 0.05 s as before. `immintrin.h` took 2.7 to 4.8 s.
- **The shared SSE sub-headers now belong to `std::string::search`'s line.** By the known gap of `.agents/ssot/c-headers.md`, the headers `nmmintrin.h` includes belong, in every C file that holds both, to the first header line that reads them. `std::text::utf8::scan`'s target file imports `std::string` and `immintrin.h`, and got a warning on each intrinsic it calls; it now imports `nmmintrin.h` too, which makes them its own. `tests/diagnostics/std_sse_headers` and `std_sse_headers_c_names` (with `--warn-c-names`) compile a program that imports `std::string` and `std::text::utf8` and expect no diagnostic; both fail without the import. A user with `c_visibility = "transitive"` who calls SSE intrinsics through another header gets the same warning, naming `std::string::search` and suggesting `import c "nmmintrin.h";`, which silences it. With strict visibility, a user's source root by default, the warning a call through `immintrin.h` already got names `nmmintrin.h`, which the user never imported, as the header that includes `emmintrin.h`, where it named `immintrin.h` before (audit round 1; the invariant restored is that the gap line records every effect of the import). The gap line says both, with the structural fix, recording each header line's `#include` directives, which the coordinator puts to the user as a plan of its own.
- **`Builder::finish()` copies a block of `INLINE_CAPACITY` bytes or fewer.** The plan says every heap block a `String` holds has more than 22 bytes, `finish()` handing over blocks of at least 56, so `compare` may read 8 bytes of any string. `Builder::reserve` is exact, so `b.reserve(3)` and `finish()` handed a `String` a 4-byte block. `finish()` now hands over only blocks of more than `INLINE_CAPACITY` bytes; a smaller one's text, like a caller's buffer's, is copied by `String::from`, inline, and the block freed (`finish_copies_a_small_block_inline`). This is also step 4's change.
- **The new dispatches choose by `?:`, as `find_pair` now does.** The plan's step 2 checks that `switch (kernel_kind())` occurs 3 times; std-text-speed's audit replaced `find_pair`'s switch with a `?:`, and `rfind_pair` and `find_any` follow it, so the count is 0.
- **The short-text test's alphabet has 17 bytes, not 18.** `"ab;( {}\x80\xffxyzqjkvw"` is 17 bytes; the sets are cut from its last 16, as the plan says, so the text still holds `a`, outside every set.
- **`c_strings_to_str` takes an element of an array of `char *` for `argv[0]`.** A test function has no `argv`; `args[0].to_str()` on a `char *args[]` is the same receiver shape. The errors of the decision table were checked by hand with `cove check` of a scratch file: `buf.to_str()` and `"abc".to_str()` report `'char[]' has no method named 'to_str' (spec 3.8)`, and `u.to_str()` on an `unsigned char *` reports its type; `argv[0].to_str()` checks.
- **Size.** `lib/std` gains 373 lines of code by `## Verification`'s formula against the budget of 380: `string.cove` +87, `string/search/portable.cove` +79, `string/search.x86_64.cove` +206 and `text/utf8/scan.x86_64.cove` +1.
- **The comparison.** `make PROFILE=release bench-compare` (2026-12-07, commit a8ab224d, Ryzen 9 7900, WSL2); only this plan's 24 rows went into `docs/performance.md`, as the user decided. `rfind "tehn"` took 726 to 729 ns at default flags, the prototype's 698 to 751, and 25 to 169 times as long for every C++, Rust and Zig contender in both sets, against the expected 10. `find any of "xyz"` was 0.907 to 0.915 of `memchr::memchr3` at default flags and 0.92 to 0.933 at x86-64-v3, against the expected 0.85, but for the x86-64-v3 clang 22 column, 0.804 with a spread of ±12.3%. `find any of 8 bytes` took 1,306 to 1,503 ns, 1.74 to 1.95 times faster than `strcspn` and 9.6 to 19.5 times than Rust's table. `mem.findLast` took 134 to 167 times `rfind`'s time and `mem.findAny` 63 to 91 times `find_any`'s.
- **Short texts.** `bench/compare` has no short-text row, so the accepted figures were measured again after the run, with the plan's own harness, whose lengths the compiler knows, beside the prototype in the same session: " ;" in 10 bytes took 1.82, 0.81 and 0.91 ns at default flags, x86-64-v2 and x86-64-v3, against the prototype's 1.79, 0.80 and 0.91, and " ;(){}" in 24 bytes 2.63, 2.23 and 2.24 against 2.58, 2.18 and 2.24, with `strcspn` at 2.65; the accepted 3.0 ns at default flags holds. Through `std::bench`, with the lengths unknown to the compiler, both are slower: the 6-byte case 3.64, 3.02 and 3.03 ns against the prototype's 3.64, 3.42 and 4.02, and the 10-byte case 2.84, 2.02 and 4.03 against 2.85, 2.63 and 2.84, where this implementation's 4.03 at x86-64-v3 was not explained.
- **Audit round 1.** Two fixes, both in documents. (1) The C headers gap line and the note on the shared SSE sub-headers now give the strict-visibility effect too, a warning that names `nmmintrin.h` as the includer; the rule restored is that the gap line records every effect of the import, and only those two places describe it. (2) `docs/build.md`'s row for flags that enable AVX2 said "both without asking", which the new SSE4.2 rows above it made point at them; it now names the four AVX2 kernels and sits above the SSE4.2 rows, so no row depends on the one before it. The audit's decision for the user, the import's effect on every `std::string` program until each header line's `#include` directives are recorded, stays with the coordinator's plan for that compiler fix.

---

## Notes

[^rfind-kernel]: Without stage 3, an `rfind` whose rarest needle bytes are frequent restarts `memrchr` at every candidate, about 4.6 ns each. "tehn" in 64 KiB of words then took 17,855 ns, level with Rust's `str::rfind` (17,036) and faster than `memchr::memmem::rfind` (26,265). With the reverse pair kernel it took 698 to 751 ns. memchr's `FinderRev` has no prefilter: it runs Rabin–Karp on short haystacks and Two-Way otherwise, which is why every row is slow there. C++'s `string_view::rfind` in libstdc++ compares at each position.

[^memrchr]: A reverse kernel of std's own would match glibc's, which already reads 32 or 64 bytes a step with the widest instructions the processor has, and would add an AVX2 kernel and a portable one. `rfind_byte` measured 457 to 483 ns on 64 KiB against 410 for Rust's `memchr::memrchr`. A build with `-D_GNU_SOURCE`, where `string.h` declares `memrchr` too, compiled and passed the random checks, since the two declarations agree.

[^store-forwarding]: A load can take its bytes from a store still in flight only when one store covers the whole load. Tables written a byte at a time and read as one 16-byte vector break that rule, so the load waits until the stores reach the cache, about 12 to 15 cycles. The kernel's first version did that and took 41 cycles per call on a 72-byte text; with the tables in four `uint64_t` locals and `_mm_set_epi64x`, the same call took about 10 cycles.

[^portable-any]: The portable code runs on AArch64, RISC-V 64, x86-64 processors without AVX2, and the x86-64 texts below 16 bytes that the SSE4.2 path does not take. A byte loop over a bitmap is what bstr's `find_byteset` and glibc's generic `strcspn` use for larger sets. Portable vector types cannot express a byte shuffle by an index known only at run time, so the nibble tables need `pshufb` or `tbl`, as Keiser–Lemire's tables do ([docs/rationale.md:1442](docs/rationale.md#L1442)). The bitmap is an array: byte stores read back as byte loads forward without waiting.

[^from-shape]: `String::from` mirrors `String::make`, a static constructor, and returns the `Error` beside the value, as every std function that allocates does. The name `from` is not a keyword in Cove. A `Str::to_string(alloc)` method was not chosen: it puts `String` construction on `Str`, and a C string would read `p.to_str().to_string(nullptr)` either way. `reserve` is exact, so a copied key takes no more than it needs; strings that grow later round up as `append_growing` does.

[^string-sort]: `String`'s layout puts up to 22 bytes inside the struct. `as_str()` tests the heap bit with `__builtin_expect` toward the inline layout ([.agents/ssot/strings.md](.agents/ssot/strings.md)), which is right for most single calls and wrong half the time in a sort of mixed lengths. The first draft's one-line `compare` through `as_str()` took 9.3 to 10.0 ms; the addendum's table shows each version tried since. Rust's 24-byte `String` always points to the heap, so its compare has no layout to choose and its bytes never move; C++ keeps up to 15 bytes inline, as Cove does, and took 12.7 to 15.6 ms. On identifiers the masked word `compare` stays at 0.90 of Rust's speed: their first 8 bytes are often equal, so the word loop runs two or three steps whose exits are hard to predict.

[^keyed-sort]: The keyed sort built one key per string: its first 8 bytes, masked to its length and byte-swapped, its view and its index. `sort::sort` ordered the keys by prefix, then by 8-byte words from byte 8, then by length. The strings then moved to their places, either copied into a second array and back, or along the permutation's cycles in place. It never reads a string's bytes inside a moving element, and most compares end at the prefix. It loses on identifiers whose first 8 or 16 bytes are equal, where it reads the bytes through the view anyway. With its 2.4 to 5.6 MB of buffers allocated per call, page faults on this WSL2 machine cost about 2 ms: glibc serves blocks this large with `mmap`, and a freed block of the same size does not come back. 16-byte keys that point back at the `String`s save memory but read the strings in random order on every tie. The function would take an allocator and fall back to `sort::sort<String>` when it fails, about 45 lines; a caller who sorts the same strings often can sort `Str` views themselves, at Rust's `Vec<&str>` speed.

[^pcmpestri]: glibc's `strcspn` uses `pcmpistri`, the implicit-length form, which stops at a zero byte and so needs a terminated text; a `Str` is not terminated. `pcmpestri` takes both lengths. It is slower per 16 bytes than the AVX2 nibble kernel, which reads 32 to 128 bytes a step, so it serves only texts below 32 bytes, where building the nibble tables, about 4 ns, cost more than the search. Sets of 2 or 3 bytes in texts of 16 to 31 bytes stay with the AVX2 compares, which need no setup. The prototype's path is 41 lines of code. Lazily built nibble tables and a scalar bitmap were the cheaper setups considered: the bitmap is the portable loop, 9.0 ns on the 6-byte case, and the tables cost their build on the first call of every set, since `find_any` keeps nothing between calls.

[^to-str-checked]: Checked with the release `cove` of commit 41b94f21 on a scratch file: `buf.to_str()` on `char buf[8]` and `"abc".to_str()` report `'char[]' has no method named 'to_str' (spec 3.8)`, and `unsigned char *` reports its own type. Arrays do not decay for `.` ([.agents/ssot/auto-deref.md](.agents/ssot/auto-deref.md)).

[^bench-scope]: `bench/compare`'s `Inputs` has no strings for C++ and Rust to build `std::string`s or `String`s from, and its C++ and Rust sides would each need a sort and a copy loop that keep the strings' memory alive across iterations without copying them, as the scratch harnesses did with `ManuallyDrop` and subtracted copies. The three text rows need only `text` and `needle`, which `Inputs` already has.
