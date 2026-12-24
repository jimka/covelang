---
depends-on: [str-argument-conversion]
---

# String and Str Read Words — Implementation Plan

## Overview

Two changes in `lib/std`, no compiler change, plan 1 of the three-plan lookup series the user approved on
2026-12-23 ([research/lookup-form.md](../research/lookup-form.md), section 6):

1. `String`'s `hash::Hash` impl ([lib/std/hash.cove:596](../lib/std/hash.cove#L596)) reads an inline string's bytes as
   the struct's aligned 8-byte words and returns, bit for bit, what `Str`'s hash
   ([lib/std/hash.cove:547](../lib/std/hash.cove#L547)) gives for the same bytes. A `String` passed by value, as
   `Map::get(K key)` takes it, is copied by two 16-byte stores; the reads `Str`'s hash makes of a 9-to-15 or
   17-to-22-byte string span both stores and wait until they reach the cache, about 60 cycles a lookup (a
   *store-forwarding stall*). An aligned word lies inside one store, so it is forwarded at once.
2. `Str::compare` ([lib/std/string.cove:177](../lib/std/string.cove#L177)), which `Str`'s `ops::Ord` calls, compares
   8-byte words, byte-swapped, as `String`'s compare already does, instead of calling `memcmp`. The order stays
   `memcmp`'s: unsigned bytes, a prefix first.

The docs and the `_str` functions' doc comments stop telling the reader to pass `s.as_str()` and stop citing the stall
(the `_str` functions stay until plan 3 replaces them). Three std benchmarks measure both effects.

**Budget: at most 85 net code lines in `lib/`** (lines that are not blank and not comments, added minus removed),
and about 170 lines in all with doc comments and blanks. Estimate, from the prototype written out in full: 74 code
lines (`string.cove` +39, `hash.cove` +35) and about 160 in all. Tests, benchmarks and docs are outside the budget.

---

## Architecture Decisions

### An inline `String` hashes from its words, by length first

`String`'s hash takes its length and pointer by masks, branches on the length as `Str`'s hash does, and only inside a
length class asks whether the bytes are on the heap. A heap string hashes its view, `((Str){ p, len }).hash(seed)`.
An inline one builds the reads `Str`'s hash makes from the words at offsets 0, 8 and 16 of its inline bytes (struct
offsets 8, 16 and 24), and finishes with the same helpers `Str`'s hash uses.[^length-first]

The precedent is `String`'s own `compare` ([lib/std/string.cove:841](../lib/std/string.cove#L841)): the layout picked
by masks rather than by `as_str()`'s branch, and the bytes read as little-endian words. The inline path is a second
implementation of `Str`'s hash, kept equal to it by an exhaustive test, as std's SIMD kernels are kept equal to their
portable code by tests ([.agents/ssot/simd-in-std.md](../.agents/ssot/simd-in-std.md)).[^second-implementation]

| Length | Layout | What `String::hash` computes |
| --- | --- | --- |
| 0 | inline | `_fold_short(0, 0, s)` |
| 1 to 3 | inline | `a = byte0 << 45 \| byte(len-1)`, `b = byte(len/2)`, all from `w0`; `_fold_short(a, b, s)` |
| 4 to 7 | inline | `a = low 4 bytes of w0`, `b = bytes len-4 .. len-1 of w0`; `_fold_short(a, b, s)` |
| 8 to 16 | inline | `a = w0`, `b = _funnel(w0, w1, 8 * (len - 8))`, the last 8 bytes; `_fold_short(a, b, s)` |
| 17 to 22 | inline | `_fold_long`'s one pair: `fm(w0 ^ s, _funnel(w0, w1, 8*(len-16)) ^ FOLD_HIGH) ^ fm(w1 ^ (s + RAPID_MIX), _funnel(w1, w2, 8*(len-16)) ^ FOLD_HIGH)`, then `g ^ g >> 48` |
| any | heap | `((Str){ p, len }).hash(seed)` |

Here `s = _fold_seed(seed, len)` and `fm` is `folded_multiply`.

### Three shared helpers in `hash.cove`

The seed rotation, the short path's last multiply, and a funnel shift become internal `inline` functions, declared
just before `_fold_long`'s doc comment ([lib/std/hash.cove:479](../lib/std/hash.cove#L479)):

- `_fold_seed(seed, len)`: `seed ^ FOLD_LOW` rotated right by `len`; `Str`'s hash, `String`'s hash and `_fold_long`
  call it.
- `_fold_short(a, b, s)`: `folded_multiply(a ^ RAPID_MIX, b ^ s)`, then the xor-shift by 48; `Str`'s hash and
  `String`'s call it.
- `_funnel(low, high, bits)`: the 64 bits of `high:low` starting at bit `bits`, 0 to 64, by a 128-bit shift.

So the only part of `Str`'s hash written twice is `_fold_long`'s one pair, for 17 to 22 bytes, which the test
pins.[^helpers-not-static]

### Two layout helpers in `string.cove`

`String` gets two internal `inline` methods at the end of its first impl block, after `free()`
([lib/std/string.cove:816](../lib/std/string.cove#L816)):

- `_bytes()` returns the pointer and length by masks. `String::compare` calls it for both strings in place of its
  six mask lines, and `String::hash` calls it once: one copy of the mask rule.
- `_inline_words()` returns the three words of the inline bytes, read with `memcpy` from
  `(const unsigned char *)self + offsetof(String, _small)`, offsets 0, 8 and 16.

`hash.cove` reads no field of `String` but `_alloc`, so the layout stays `string.cove`'s.[^why-from-self]

### How every read stays in bounds

| Read | Bytes read | Why they exist |
| --- | --- | --- |
| `_inline_words()` | struct bytes 8 to 31 | inside the 32-byte `String`; byte 31 is `_tag`, shifted out of every value |
| `_bytes()` | struct fields | inside the struct |
| `String::hash`, heap | `Str`'s hash of `[p, p + len)` | the view itself |
| `Str::compare`, `n >= 8` | `[at, at + 8)` with `at <= n - 8` | `n` is the shorter length |
| `Str::compare`, `4 <= n < 8` | `[0, 4)` and `[n - 4, n)` | as above |
| `Str::compare`, `0 < n < 4` | bytes `0`, `n >> 1`, `n - 1` | as above |
| `Str::compare`, `n == 0` | none | `data` may be null |

No read depends on the rule that every `String` keeps 8 bytes behind its text, which `String::compare` alone
needs.[^bounds-test]

### `Str::compare` reads words, as the user decided

`Str::compare` reads 8-byte words while 8 bytes remain, the last one overlapping, two overlapping 4-byte reads under
8 bytes, and the first, middle and last bytes under 4, then orders the first differing word by its byte-swapped
value. This is the prototype of research/lookup-form.md section 2.2, which the user approved as part of this plan.
Measured here, it speeds up ordered lookups by a view and sorts of views of one length class, and slows down sorts of
views whose lengths straddle 8 bytes; the report to the user asks whether to keep it.[^compare-tradeoff]

Its steps (step 3 and its test in step 7) are self-contained, so dropping them leaves the rest of the plan whole.

### `String::compare` keeps its own code

`String::compare` does not call `Str::compare`: its masked first read needs no length class, and calling `Str`'s
made `sort::sort<String>` 1.5 to 2.4 times slower on mixed lengths.[^string-compare-own] It changes only to call
`_bytes()`.

### A little-endian check in `std::string`

`string.cove` gets `static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, ...)` after its two `static_assert`s on
`String` ([lib/std/string.cove:75](../lib/std/string.cove#L75)), as `std::fmt` has
([lib/std/fmt.cove:194](../lib/std/fmt.cove#L194)). `String::compare` already assumed it silently; std targets 64-bit
little-endian processors only.

### Docs state the facts the new benchmarks measure

After the Str-argument plan, a `String` passed to `get_str(Str key)` becomes its view (spec 7.7), so the docs say to
pass the `String` itself. They give the cost of `get(name)` against `get_str(name)` from the new benchmarks, run on
the implementer's machine, with the date and processor, as the guide pages already do. No doc claims a number this
plan did not measure.

### Benchmarks in `tests/std`, none added to `bench/compare`

Three `[[bench]]` functions, each a `bench::compare` of two variants, as `looks_up_10000_identifiers_by_view`
([tests/std/source/map_test.cove:864](../tests/std/source/map_test.cove#L864)) is:

- `map_test.cove`, `looks_up_10000_identifiers_by_string`: on a `Map<String, uint32_t>` of the 10,000 identifiers,
  `get(name)` against `get_str(name)`, `name` a `String` copy of each identifier, which `get_str` takes as its view.
- `ordered_test.cove`, `gets_10000_string_keys`: the same two lookups on an `OrderedMap<String, uint32_t>`.
- `string_test.cove`, `sorts_10000_identifier_views`: `sort::sort<Str>` of 10,000 identifier views of 3 to 14 bytes
  against C's `qsort` with a comparator by `memcmp` and length.

`bench/compare` already measures `OrderedMap<Str>::get` ("OrderedMap get Str, hit") and `Map<Str>::get`, which
these changes reach, so its sources do not change.

---

## Public API

None. Every new function is internal (`_` names). Behaviour visible to a program:

- `String::hash(seed) == s.as_str().hash(seed)` for every `String` and seed, as before.
- `Str::compare` returns -1, 0 or 1, ordered as before: `memcmp` over the shorter length, then the shorter first.
  It used to return `memcmp`'s own value when the bytes differed, any negative or positive `int`; its doc comment
  already promised only "negative, 0 or positive".

---

## Internal Structure

`String::hash` in `lib/std/hash.cove`, replacing the body at line 604:

```cove
inline uint64_t hash(uint64_t seed) const {
    const char *p, size_t len = self._bytes();
    bool heap = (self._alloc & 1) != 0;
    uint64_t s = _fold_seed(seed, len);
    uint64_t w0, uint64_t w1, uint64_t w2 = self._inline_words();

    if (len > 16) {
        if (heap) {
            return ((Str){ p, len }).hash(seed);
        }

        // _fold_long's one pair for 17 to 22 bytes: bytes 0 to 15 against the last 16, read from the words.
        unsigned shift = 8 * (unsigned)(len - 16);
        uint64_t g = folded_multiply(w0 ^ s, _funnel(w0, w1, shift) ^ FOLD_HIGH) ^
                     folded_multiply(w1 ^ (s + RAPID_MIX), _funnel(w1, w2, shift) ^ FOLD_HIGH);

        return g ^ g >> 48;
    }

    if (__builtin_expect(heap, 0)) {
        return ((Str){ p, len }).hash(seed);
    }

    // Str's two reads, taken from the first two words.
    uint64_t a = 0;
    uint64_t b = 0;

    if (len >= 8) {
        a = w0;
        b = _funnel(w0, w1, 8 * (unsigned)(len - 8));
    } else if (len >= 4) {
        a = w0 & 0xFFFFFFFF;
        b = (w0 >> (8 * (len - 4))) & 0xFFFFFFFF;
    } else if (len > 0) {
        a = (w0 & 0xFF) << 45 | ((w0 >> (8 * (len - 1))) & 0xFF);
        b = (w0 >> (8 * (len >> 1))) & 0xFF;
    }

    return _fold_short(a, b, s);
}
```

`RAPID_MIX` is `SECRETS[2]`, the value `_fold_long` adds to lane 1; the `static const` array is out of reach of an
`inline` impl function's header copy (spec 7.5), the `static constexpr` `RAPID_MIX` is not, as `Str`'s hash shows.

The helpers, before `_fold_long`'s doc comment:

```cove
inline uint64_t _fold_seed(uint64_t seed, size_t len) {
    uint64_t s = seed ^ FOLD_LOW;

    return s >> (len & 63) | s << ((64 - len) & 63);
}

inline uint64_t _fold_short(uint64_t a, uint64_t b, uint64_t s) {
    uint64_t h = folded_multiply(a ^ RAPID_MIX, b ^ s);

    return h ^ h >> 48;
}

inline uint64_t _funnel(uint64_t low, uint64_t high, unsigned bits) {
    return (uint64_t)(((uint128_t)high << 64 | low) >> bits);
}
```

`Str::compare` in `lib/std/string.cove`:

```cove
inline int compare(Str other) const {
    size_t n = self.len < other.len ? self.len : other.len;
    const unsigned char *a = (const unsigned char *)self.data;
    const unsigned char *b = (const unsigned char *)other.data;
    uint64_t xa = 0;    // the bytes compared last, the first the lowest, 0 when n is 0
    uint64_t xb = 0;

    if (n >= 8) {
        for (size_t i = 0; i < n; i += 8) {
            size_t at = i + 8 <= n ? i : n - 8;    // the last word overlaps bytes already found equal
            memcpy(&xa, a + at, sizeof(xa));
            memcpy(&xb, b + at, sizeof(xb));

            if (xa != xb) {
                break;
            }
        }
    } else if (n >= 4) {
        // Two 4-byte reads that overlap or meet, joined so that byte k is at bits 8k to 8k + 7.
        uint32_t fa;
        uint32_t la;
        uint32_t fb;
        uint32_t lb;
        memcpy(&fa, a, sizeof(fa));
        memcpy(&la, a + n - 4, sizeof(la));
        memcpy(&fb, b, sizeof(fb));
        memcpy(&lb, b + n - 4, sizeof(lb));
        xa = (uint64_t)fa | (uint64_t)la << (8 * (n - 4));
        xb = (uint64_t)fb | (uint64_t)lb << (8 * (n - 4));
    } else if (n > 0) {
        // The first, middle and last bytes, which are all of them.
        xa = (uint64_t)a[0] | (uint64_t)a[n >> 1] << (8 * (n >> 1)) | (uint64_t)a[n - 1] << (8 * (n - 1));
        xb = (uint64_t)b[0] | (uint64_t)b[n >> 1] << (8 * (n >> 1)) | (uint64_t)b[n - 1] << (8 * (n - 1));
    }

    if (xa != xb) {
        return __builtin_bswap64(xa) < __builtin_bswap64(xb) ? -1 : 1;
    }

    return self.len == other.len ? 0 : self.len < other.len ? -1 : 1;
}
```

The two `String` helpers:

```cove
inline (const char *, size_t) _bytes() const {
    uintptr_t heap = -(self._alloc & 1);    // all ones in the heap layout, else 0
    // The other layout's fields are read through the union too (C23 6.5.3.4), and masked away.
    const char *p = (const char *)(((uintptr_t)self._ptr & heap) | ((uintptr_t)self._small & ~heap));

    return p, (self._len & heap) | ((size_t)self._tag & ~heap);
}

inline (uint64_t, uint64_t, uint64_t) _inline_words() const {
    const unsigned char *p = (const unsigned char *)self + offsetof(String, _small);
    uint64_t w0;
    uint64_t w1;
    uint64_t w2;
    memcpy(&w0, p, sizeof(w0));
    memcpy(&w1, p + 8, sizeof(w1));
    memcpy(&w2, p + 16, sizeof(w2));

    return w0, w1, w2;
}
```

`String::compare`'s first six lines after its `{` ([lib/std/string.cove:842](../lib/std/string.cove#L842) to 848)
become:

```cove
const char *pa, size_t la = self._bytes();
const char *pb, size_t lb = other._bytes();
```

Every snippet above compiled and passed the scratch check of step 0's tests, under UBSan and ASan, before this plan
was written.

---

## Ordered Implementation Steps

0. **Branch.** Start `feature/string-words` from the tip of `feature/str-argument-conversion`, or from `main` once that
   branch is merged: the docs of step 8 rely on its rule that a `String` passed for a `Str` parameter becomes its view.
   Check: `grep -n "declared \`Str\`" lib/std/string.cove` finds AsStr's doc comment line.
1. **`hash.cove` helpers.** Add `_fold_seed`, `_fold_short` and `_funnel` (Internal Structure) before the comment
   block that opens `_fold_long`'s doc comment ([lib/std/hash.cove:479](../lib/std/hash.cove#L479)), each with a doc
   comment in std's layout (Parameters, Returns, Cost) that says which hashes use it ("Internal to `Str`'s and
   `String`'s hashes", as `_read64`'s says). In `_fold_long`, replace lines 501-502 with
   `uint64_t s = _fold_seed(seed, len);    // foldhash's accumulator, as the short path's seed`. In `Str`'s hash,
   replace lines 585 to 592 (the two-line comment on the seed, the seed's two lines, the multiply and the `return`)
   with `return _fold_short(a, b, _fold_seed(seed, len));`, and move the comment's reason, that the rotation makes
   equal reads of different lengths differ, into `_fold_seed`'s doc comment.
   Check: `make test ONLY='std'`'s `short_strings_take_one_folded_multiply` and
   `long_strings_take_foldhashs_long_path` still pass: they pin `Str`'s hash values.
2. **`string.cove` helpers and the endian check.** Add the `static_assert` after line 77. Add `_bytes()` and
   `_inline_words()` after `free()` in the first `impl String` block, each with a doc comment: `_bytes()` "The
   pointer and length of the bytes, picked by masks, not a branch, which a sort or a hash of mixed layouts would
   mispredict. Internal to `String`'s compare and hash."; `_inline_words()` "The inline bytes as three words, read
   from the struct, valid only in the inline layout. Internal to `String`'s hash." Replace `String::compare`'s mask
   lines with the two `_bytes()` calls.
   Check: `grep -c -- "-(self._alloc & 1)\|-(other._alloc & 1)" lib/std/string.cove` counts 1, the line in `_bytes`.
3. **`Str::compare` by words.** Replace its body with the Internal Structure's. Rewrite its doc comment's Cost:
   "Two 8-byte loads and a compare per 8 bytes of the shorter view, the last word overlapping the one before; under 8
   bytes four 4-byte loads, under 4 six byte loads; then a byte swap and a compare. No call." Update the Cost line of
   `impl ops::Ord for Str` ([lib/std/string.cove:483](../lib/std/string.cove#L483)) to "What `Str`'s own `compare`
   costs."
   Check: `grep -n "memcmp(self.data, other.data, common)" lib/std/string.cove` finds nothing.
4. **`String::hash`.** Replace the body in `hash.cove` with the Internal Structure's. Its doc comment: "Hashed as the
   `Str` of its bytes, to the same value. An inline string's reads come from its aligned words, so a `String` just
   copied, as a by-value argument is, is read from the copy's stores without waiting for them." Cost: "Two masks and
   three 8-byte loads, then what a `Str`'s hash costs up to 22 bytes, its long path's first pair from three words
   above 16; a heap string costs a `Str`'s hash."
   Check: `make test ONLY='std'` passes before the new tests are written.
5. **The `_str` doc comments.** In each of the ten `key` parameter lines listed under Files (map.cove 728, 753, 778;
   set.cove 238, 256; ordered.cove 1189, 1209, 1230, 1474, 1492) replace the two lines "a literal converts to it.
   Pass a `String` as `s.as_str()`: / the twin that takes a `String` copies it, which made `Map::get` of a short,
   inline one take twice as long." with "a literal or a `String` converts to it (spec 7.7), with no copy of the
   `String`'s 32 bytes." Keep the Cost sections.
   Check: `grep -rn "twice as long\|as \`s.as_str()\`" lib/std/` finds nothing.
6. **Hash test** in `tests/std/source/hash_test.cove`, after `strings_hash_their_bytes`:
   `a_string_hashes_as_its_view_at_every_length`. For each length 0 to 40 and each seed of
   `{ 0, 1, 0x0123456789ABCDEF, UINT64_MAX }`, over the bytes of `fill_bytes()`, check that these hash as
   `(Str){ bytes, len }` does:
    - `String::from` of the view: inline up to 22 bytes, on the heap above;
    - the same bytes in the heap layout at every length: `reserve(INLINE_CAPACITY + 1)` on an empty string, then
      `append`;
    - for lengths 0 to 22, an inline string of 22 other bytes cut to `len` with `set_len(len)`, the bytes of the
      view first copied into it: stale bytes after the length change nothing.

   Report a failure with `test::checkf` naming the length, the seed and which string.
7. **Compare tests** in `tests/std/source/string_test.cove`:
    - Replace `string_compare_agrees_with_str_compare` (lines 699-731) with
      `views_and_strings_order_as_memcmp`: for every pair of lengths `la`, `lb` from 0 to 40, and every position `d`
      from 0 to 40, with `y` a copy of `x` whose byte `d` (when `d < lb`) is set to `0x00`, `0xFF` or `x[d] ^ 0x80`,
      the expected sign is `memcmp(x, y, min(la, lb))`'s, else -1, 0 or 1 by the lengths. Check the sign of
      `xs.compare(ys)`, of `a.compare(&b)` for `String`s made from both views, and that `xs < ys` holds exactly when
      it is negative. `x` holds `'a' + i % 7` at byte `i`.
    - Add `compare_reads_no_byte_past_either_view`, after the precedent
      [tests/std/source/mem/arena_test.cove:298](../tests/std/source/mem/arena_test.cove#L298): two arenas reserved
      with `Arena::reserve(1)`, each filled to its guard with `alloc(GUARD_SIZE)`, 40 equal bytes written flush
      against each guard, then `Str::compare` of `(end1 - la, la)` and `(end2 - lb, lb)` for every `la`, `lb` from 0
      to 40. A read past either view faults. Check each result against the lengths, since the bytes are equal.
8. **Docs.**
    - `docs/std/map.md`, the String keys bullet (lines 151-158, as the Str-argument plan leaves them): say that a
      `String` in hand goes to `get_str` as it is, `counts.get_str(name)`, which skips the copy of its 32 bytes that
      `get(name)` makes, and give both times from `looks_up_10000_identifiers_by_string`. Remove the 14.6/7.6 ns
      sentence and "a compiler fix is to be researched".
    - `docs/std/set.md` lines 69-71: "pass a `String` query as it is; it becomes its view (spec 7.7)", dropping
      `s.as_str()`.
    - `docs/std/ordered.md` lines 107-109: the same for `get_str` and its twins, then the two times of
      `gets_10000_string_keys`, saying which lookup is faster as measured. Lines 218-220: "a `Str` key costs one
      `Str::compare` per key visited, which reads 8 bytes at a time" in place of "one `memcmp`".
    - `docs/std/string.md`, after the bullet at lines 159-164: a bullet that `Str`'s `compare` reads words and
      `String`'s hash reads an inline string's words, with the two times of `sorts_10000_identifier_views` and the
      date and processor.
    - Run `make PROFILE=release api-docs`.
   Check: `grep -rn "14.6\|as_str())" docs/std/map.md docs/std/set.md docs/std/ordered.md` finds nothing.
9. **Benchmarks** (Architecture Decisions, last section). In `ordered_test.cove`, add a key generator like
   `map_test.cove`'s `make_identifiers` (2 to 11 letters, then the index in base 36) above the new bench. In
   `string_test.cove`, build the identifier views with `below()` and sort a copy per iteration, as
   `sorts_100000_ints` does ([tests/std/source/sort_test.cove:1061](../tests/std/source/sort_test.cove#L1061)). Free
   every `String` the benches make. Run them under the bench lock (`cove test --bench --filter <name>` in
   `tests/std`, pinned with `taskset`) and write the numbers into step 8's docs.
10. **ssot.** In `.agents/ssot/strings.md`, Plan choices: "From plan `string-words` (2026-12-23): `Str::compare` reads
    8-byte words, byte-swapped, two 4-byte reads under 8 bytes and three byte reads under 4, no `memcmp`; `String`'s
    hash reads an inline string's three words and equals `Str`'s, by length first and layout second; `String::compare`
    keeps its own masked code, picking the layout through `_bytes()`, since calling `Str`'s measured 1.5 to 2.4 times
    slower in `sort<String>`; `std::string` asserts a little-endian target." Change "short compares and copies have no
    inline paths of their own" to say it is about `String`'s growth and copies. In `.agents/ssot/hashing.md`, the same
    hash sentence, and that `_fold_seed`, `_fold_short` and `_funnel` are shared by both string hashes.
11. **Full test.** `make test` once at the end.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/hash.cove` (helpers, `_fold_long`'s seed, `Str`'s hash tail, `String`'s hash) |
| Modify | `lib/std/string.cove` (endian `static_assert`, `Str::compare`, `Str`'s `ops::Ord` Cost, `_bytes`, `_inline_words`, `String::compare`) |
| Modify | `lib/std/map.cove` (doc comment lines 728, 753, 778) |
| Modify | `lib/std/set.cove` (doc comment lines 238, 256) |
| Modify | `lib/std/ordered.cove` (doc comment lines 1189, 1209, 1230, 1474, 1492) |
| Modify | `tests/std/source/hash_test.cove` (new test) |
| Modify | `tests/std/source/string_test.cove` (replaced test, new test, new bench) |
| Modify | `tests/std/source/map_test.cove` (new bench) |
| Modify | `tests/std/source/ordered_test.cove` (key generator, new bench) |
| Modify | `docs/std/map.md`, `docs/std/set.md`, `docs/std/ordered.md`, `docs/std/string.md` |
| Modify | `docs/api/std/hash.md`, `docs/api/std/string.md`, `docs/api/std/map.md`, `docs/api/std/set.md`, `docs/api/std/ordered.md` (by `make api-docs`) |
| Modify | `.agents/ssot/strings.md`, `.agents/ssot/hashing.md` |

---

## Expected Behaviour

All unit-testable in `tests/std`.

**Hash agreement** (step 6): `s.hash(seed) == s.as_str().hash(seed)` for every cell.

| Length | `String::from` | heap layout | inline, cut by `set_len` |
| --- | --- | --- | --- |
| 0 | equal | equal | equal |
| 1 to 3 | equal | equal | equal |
| 4 to 7 | equal | equal | equal |
| 8 to 16 | equal | equal | equal |
| 17 to 22 | equal | equal | equal |
| 23 to 40 | equal (heap) | equal | not made |

**Order** (step 7): the sign of `memcmp` over the shorter length, then the shorter first.

| `x` | `y` | `Str::compare` and `String::compare` | Why |
| --- | --- | --- | --- |
| `"abcdefgh"` | `"abcdefgh\x00"` | -1 | a prefix orders first, even before a 0 byte |
| `"abcdefghi"` | `"abcdefgh\xFF"` | -1 | `'i'` < `0xFF`: bytes are unsigned |
| `"abc\x80"` | `"abc\x7F"` | 1 | unsigned, in the 4-to-7 reads |
| `"ab"` | `"a\xE9"` | -1 | unsigned, in the byte reads |
| 12 bytes | the same 12 bytes but the 12th | the 12th byte's order | the overlapping last word decides |
| `(Str){ nullptr, 0 }` | `""` | 0 | no read |

**Bounds** (step 7): no compare of views ending at a guard page faults, at any pair of lengths 0 to 40.

---

## Verification

- Run `make test ONLY='std*'` after steps 4, 6 and 7; it runs std's tests in debug, release, with asserts and under
  UBSan, and on AArch64 and RISC-V under QEMU. Nothing under `src/` changes, so the stack needs no `make test-checked`.
- Size: with `code() { grep -v '^[+-]\s*$' | grep -v '^[+-]\s*\(//\|\*\|/\*\*\)' | wc -l; }`, the count of
  `git diff <base> -- lib/ | grep '^+' | grep -v '^+++' | code` less that of
  `git diff <base> -- lib/ | grep '^-' | grep -v '^---' | code` is at most 85, `<base>` the branch's start.
- `grep -rn "as_str()\`:" lib/std/map.cove lib/std/set.cove lib/std/ordered.cove` finds nothing.
- `make PROFILE=release api-docs`, then `git status docs/api` shows the five pages changed and `make test`'s API check
  passes.
- The three benchmarks print both variants with no "too short" or "no time" line.
- `make test` once at the end.

---

## Documentation Impact

No public API changes. The guide pages of step 8 and the API pages `make api-docs` writes. The spec, the rationale,
the tour, `docs/from-c.md`, the README and `docs/conventions.md` do not cover these internals and do not change.
`docs/performance/results.md` keeps its measured tables until the next `make bench-compare`.

---

## Potential Challenges

- **The Str-argument plan's docs touch the same paragraph of `map.md`.** Branch from its tip (step 0) and edit its
  text, not `main`'s.
- **Bench noise.** The machine's load varies; run each benchmark three times under the bench lock and quote the
  median, as research/lookup-form.md did.
- **`_inline_words` on a heap string** reads the pointer, length and capacity as words; the hash never uses them then.
  The compiler may load them anyway; they are inside the struct, so that is harmless.

---

## Critical Files

- [lib/std/string.cove:841](../lib/std/string.cove#L841): `String::compare`, the precedent for masks and words.
- [lib/std/hash.cove:496](../lib/std/hash.cove#L496): `_fold_long`, whose one pair the inline path repeats.
- [lib/std/hash.cove:547](../lib/std/hash.cove#L547): `Str`'s hash, whose reads the inline path rebuilds.
- [tests/std/source/mem/arena_test.cove:298](../tests/std/source/mem/arena_test.cove#L298): the guard-page read test.
- [tests/std/source/map_test.cove:864](../tests/std/source/map_test.cove#L864): the benchmark shape.
- [research/inline-struct-arguments.md](../research/inline-struct-arguments.md), sections 2.2 and 4.5: the stall.
- [research/lookup-form.md](../research/lookup-form.md), section 2.2: the compare prototype.

---

## Non-Goals

- `String`'s `==` by words: research/inline-struct-arguments.md section 4.6 measured it slower.
- Removing the `_str` functions: plan 3 of the series.
- A word path for `starts_with`, `ends_with` or `Str::equals`: no measurement asks for it.
- Target files: the work is a few loads and multiplies per call, which SIMD does not shorten.
- `bench/compare` sources and `docs/performance/results.md`: the existing rows already cover these paths, and the
  results page is rewritten whole by `make bench-compare`, which is not part of this plan.

---

## Addendum: Measurements behind the decisions

Taken 2026-12-23 on the WSL2 Ryzen 9 7900 (Zen 4), under the bench lock, pinned to CPU 7, `-O2 -DNDEBUG` with clang
20, as research/lookup-form.md built its prototypes; 10,000 keys of the given length range, letters then the index in
base 36; each run the median of three rounds of `std::bench`'s median. The load average was 2.5 to 8.5, so
differences under about 10% are noise. "Old" is `main` at c2f39576; "heap first" is the prototype's `String` hash; "length first" is this
plan's. Programs and std copies: `/tmp/claude-1000/s/378497031865/scratchpad/string-words/`.

Each cell is the lowest and highest of five separate three-round runs (six for the word compare), 26-letter keys.

`Map<String, uint32_t>`, ns per operation, old against this plan's length-first hash:

| Bytes | `get(String)`, old | length first | `put(String)`, old | length first | `get_str` |
| --- | --- | --- | --- | --- | --- |
| 3 to 8 | 10.1 to 13.4 | 10.9 to 12.6 | 12.4 to 17.7 | 12.2 to 16.1 | 7.4 to 12.1 |
| 9 to 15 | 20.4 to 24.7 | 10.8 to 12.1 | 21.7 to 27.2 | 12.9 to 15.0 | 8.0 to 11.4 |
| 17 to 22 | 20.3 to 24.7 | 12.1 to 15.0 | 20.7 to 28.3 | 13.1 to 16.7 | 9.7 to 15.7 |
| 3 to 14 | 13.9 to 18.9 | 10.6 to 13.7 | 16.0 to 22.8 | 13.7 to 18.1 | 8.2 to 11.1 |
| 0 to 40 | 17.8 to 22.7 | 16.3 to 20.4 | 20.6 to 29.6 | 19.5 to 25.1 | 12.4 to 15.1 |

The heap-first prototype, in one of those runs: 14.97, 11.00, 12.43, 13.05 and 33.72 ns for `get(String)`, against
13.45, 24.68, 24.73, 18.91 and 22.67 for the old hash in the same run.

`Str::compare`, `memcmp` (old) against words (this plan):

| Bytes | `sort<Str>` of 10,000, µs, old | words | `OrderedMap<Str>::get`, ns, old | words | `OrderedMap<String>::get_str`, ns, old | words | `OrderedMap<String>::get(String)`, ns |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 3 to 8 | 386 to 464 | 401 to 467 | 85 to 103 | 77 to 90 | 86 to 110 | 79 to 92 | 79 to 99 |
| 9 to 15 | 335 to 426 | 233 to 269 | 87 to 105 | 66 to 79 | 93 to 116 | 76 to 87 | 79 to 98 |
| 17 to 22 | 336 to 468 | 238 to 299 | 87 to 111 | 69 to 90 | 96 to 119 | 75 to 95 | 78 to 103 |
| 3 to 14 | 380 to 468 | 555 to 631 | 86 to 106 | 81 to 98 | 91 to 111 | 85 to 104 | 81 to 105 |
| 0 to 40 | 405 to 496 | 465 to 509 | 100 to 120 | 87 to 97 | 117 to 145 | 101 to 114 | 95 to 110 |

Other forms of the word compare, 26-letter keys, against the one this plan takes:

- a first step of two 4-byte reads for every length of 4 or more, the length capped at 8: `sort<Str>` of 3 to 14
  bytes still 1.1 to 1.2 times `memcmp`'s time, and the gains above 8 bytes halved;
- four 4-byte reads with no length class below 16 bytes: slower than `memcmp` at every length;
- words from 8 bytes and `memcmp` below: `sort<Str>` of 3 to 14 bytes 1.36 times `memcmp`'s time.

`sort<String>`, whose compare changes only by calling `_bytes()`, took 360 to 540 µs in every cell, old and new
alike.

---

## Notes

[^length-first]: The prototype (`hash-words.patch` of research/inline-struct-arguments.md) tested the heap bit first.
    On keys of 0 to 40 bytes, inline and heap strings mixed, that made `get(String)` take 33.7 ns against 22.7 today:
    the heap test and the length test are both unpredictable there, one after the other. Testing the length first,
    with the length taken by masks as `String::compare` does, leaves one unpredictable test, as `Str`'s hash has, and
    the heap test inside a class is predictable except among long keys. It took 20.4 ns on that mix and kept the gains
    on inline keys (addendum). A third variant that read the words through the masked pointer, heap blocks included,
    was 1 to 3 ns slower on inline keys, the word loads waiting for the pointer.

[^second-implementation]: One implementation for both would read the inline bytes through `Str`'s hash, which is
    exactly the straddling read that stalls. So the inline path must exist beside it; what keeps the two equal is the
    exhaustive test over every length and layout, as for std's SIMD kernels.

[^helpers-not-static]: The helpers are `inline` and not `static`, with `_` names: `String`'s hash is an `inline`
    impl function copied into each importer's header, which cannot name a `static` function (spec 7.5), as the
    comment in `Str`'s hash about `rotate_left` notes. `_fold_long` keeps its own loop: sharing its pair step with the
    17-to-22-byte path would need its lanes restructured for one step, and the hash test pins the copy.

[^why-from-self]: `_inline_words` reads from `(const unsigned char *)self + offsetof(String, _small)` rather than from
    `self._small + 16`, because the third word covers `_small`'s last byte and `_tag`: a read from the `_small` array
    that runs past its 23 bytes is outside that member, while reading the struct's own bytes through an
    `unsigned char` pointer is allowed for any object (C23 6.5).

[^bounds-test]: UBSan does not check the bounds of a `memcpy` from a pointer, so the guard-page test checks
    `Str::compare`'s reads in every build: a view that ends at a `PROT_NONE` page faults on any read past it.
    `String`'s inline reads cannot leave the struct, and its heap path reads only the view, so the hash needs no such
    test.

[^compare-tradeoff]: Ordered lookups by a view take 5 to 25% less time at every length, and `sort<Str>` of views
    that all have 9 to 22 bytes about 30% less. But `sort<Str>` of identifiers of 3 to 14 bytes takes 1.35 to 1.5
    times as long, and of 0 to 40 bytes about 1.1 times (addendum). The research did not time sorts (its section 8).

    The cause: `ipnsort` uses the compare's result without a branch, and glibc's `memcmp` handles every size under 32
    bytes in one path, by reads it may extend past the end within a page. The word compare branches on whether the
    shorter length is 8 or more, which a sort of mixed lengths mispredicts. Three other forms of the word compare lost
    too (addendum).

    Keeping `memcmp` instead leaves `get_str` on an `OrderedMap<String, V>` about 10 to 20% slower than `get(String)`,
    which plan 3's lookups by the key's form would inherit; with words the two take the same time within noise.

[^string-compare-own]: With `String::compare` written as `self.as_str().compare(other.as_str())` over the word
    `Str::compare`, `sort::sort<String>` of 10,000 keys took 561 µs against 386 at 3 to 14 bytes and 943 against 395
    at 0 to 40, from `as_str()`'s branch on the layout and the length classes, both mispredicted in a sort. Its masked
    first read needs neither.

**Coordinator's note (2026-12-23), since decided by the user: `Str::compare` keeps `memcmp` (2026-12-23).** drafting found that `Str::compare` by words makes `sort<Str>` of 3-to-14-byte keys 1.35 to 1.5 times slower, which the research had not timed. Until the user answers, the implementation leaves out the word compare: step 3, the first test of step 7, the matching doc lines of step 8 and the `Str::compare` part of step 10's ssot sentence. The user is asked whether to keep it; if kept, those parts are added back as written.

---

## Implementation Notes

- **`Str::compare` by words dropped, by the user's decision of 2026-12-23:** `Str::compare` keeps `memcmp`, since by
  words it made `sort<Str>` of 3-to-14-byte keys 1.35 to 1.5 times slower. So step 3, the first test of step 7
  (`views_and_strings_order_as_memcmp`; `string_compare_agrees_with_str_compare` stays), the doc lines of step 8 about
  it (`docs/std/ordered.md`'s "one `memcmp`" sentence stays as it is, and `docs/std/string.md`'s bullet covers the
  hash alone) and the `Str::compare` part of step 10's ssot sentence are not written; `.agents/ssot/strings.md`
  records the decision. `_bytes()` stays as planned: it serves `String::compare` and `String::hash` both.
- **Also left out with the word compare, my choice, accepted by the user (2026-12-23):** step 7's guard-page test,
  `compare_reads_no_byte_past_either_view`, and step 9's `sorts_10000_identifier_views`, which existed to pin the word
  compare's reads and time its sort; with `memcmp` kept, neither measures or checks anything this branch changes.
  Before they were removed, the bench gave `sort<Str>` 380 µs against `qsort`'s 1,259 on 10,000 identifiers of 3 to
  14 bytes (2026-12-23, Ryzen 9 7900, median of three).
- **`docs/std/ordered.md`** gives the two times of `gets_10000_string_keys` as measured with the `memcmp` compare:
  `get(name)` 80 ns, `get_str(name)` 92, so it says `get` is faster there.
- **Measurements** (step 9), `cove test --release --bench`, pinned with `taskset -c 7`, under the bench lock, median of
  three runs, load average about 4: `looks_up_10000_identifiers_by_string` `get(name)` 10.5 ns against `get_str(name)`
  7.9; with `main`'s `String` hash, measured the same way, `get(name)` took 14.6 ns and `get_str(name)` 8.0.
- **`_fold_seed`** masks the length (`len & 63`) where `Str`'s hash shifted by `len` unmasked, since `_fold_long`
  passes lengths above 63; the values agree for every length up to 16, which `short_strings_take_one_folded_multiply`
  pins.
- **Audit round 1** found the two-line `uint64_t g = ...` statement of `String::hash`'s 17-to-22-byte path written
  straight after `unsigned shift = ...;`, which `tools/style_check.py` rejects (the plan's snippet has the same
  layout). Invariant restored: a multi-line statement has a blank line before it; a blank line changes no code, and
  `api-docs` was written again since lines moved.
- **Step 11** (one full `make test`) is left to the coordinator, as this run's rules ask: the worker ran the targeted
  checks `std*`, `docs/*`, `site`, `api-docs`, `project/test_std_string` and `project/test_vscode`, and
  `tools/style_check.py`.
- **Audit round 3** (final) found `.agents/ssot/hashing.md` saying `_funnel` is shared by both string hashes, from the
  plan's step 10 text; only `String`'s hash calls it, as its doc comment says. The sentence now names which hash calls
  which helper; no code changed.
