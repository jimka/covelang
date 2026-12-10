---
depends-on: [mut-twin-const-hint]
---

# The Maps' `Str` Hash by foldhash's Functions — Implementation Plan

## Overview

`impl Hash for Str` ([lib/std/hash.cove:113](lib/std/hash.cove#L113)) hashes every `Str` with `rapidhash`, which `Map` and `Set` call for `Str` and `String` keys ([lib/std/map.cove:168](lib/std/map.cove#L168), [lib/std/set.cove:37](lib/std/set.cove#L37)). This plan gives that impl two paths of its own:

- **0 to 16 bytes:** the study's variant of foldhash's short path. That is two reads, a seed rotated by the length, and one folded multiply, where `rapidhash` chains two multiplies.
- **17 bytes and up:** a port of foldhash's long path, `_fold_long`, called out of line as `rapidhash` calls `_rapidhash_long`.
- **Both paths, last:** `h ^ h >> 48`, which xors the hash's top 16 bits into its low 16 (user decision, 2026-12-10). Without it, keys that differ only in their last bytes, such as `user_0001` to `user_9999`, crowd into a few groups for some shared prefixes, and std's real lookups slowed by up to 78% on such keys. With it, they spread as a random function's do, at the cost of a shift and an XOR ([The last step spreads the low bits](#the-last-step-spreads-the-low-bits)).

`hash::rapidhash` does not change. Its published outputs, its reference tests and the `rapidhash` rows of `bench/compare` stay as they are. `String` hashes through its `Str` ([lib/std/hash.cove:116](lib/std/hash.cove#L116)), so it follows. `bench/compare` gains map lookups by medium keys of 17 to 51 bytes beside the existing ones by identifiers of 3 to 14.

The plan is written against branch `feature/mut-twin-const-hint` at 43cf6a95, the tip of the unmerged stack, whose code differs from `main`'s. Every path and line number is that commit's. The prototypes were measured against e25d0d90, an earlier tip whose `lib/std`, `bench/compare` and `tests/std` are the same (`git diff --stat e25d0d90 43cf6a95 -- lib/std bench/compare tests/std` is empty).

**Budget: 62 lines of code in `lib/std` and 45 in `bench/compare`**, counted as non-blank lines that are not comments, closing-brace lines included. The prototype adds 60 lines and removes 1 in `lib/std/hash.cove`, about 80 with comments; the plan adds `_fold_long`'s `assert` to it. Its `bench/compare` changes add 42 lines and remove 9. Tests and documents are outside the budget.

The expected gains are on `Map<Str, V>` lookups:

- A 16-byte `Str` hashes in 0.86 ns instead of 0.99 at default flags.
- A 17-byte one hashes in 1.52 ns instead of 2.59, a 64-byte one in 2.65 instead of 3.27, and a 4 KiB one in 111 instead of 120.
- With the last step, a hit among 10,000 identifiers took 6.26 to 6.49 ns instead of 6.94 to 7.09, and a miss 3.49 to 3.62 instead of 3.34 to 3.49, measured side by side at default flags. Medium keys of 17 to 51 bytes, in the new `bench/compare` rows: a hit took 8.69 to 8.92 ns instead of 9.48 to 9.79, a miss 5.18 to 5.34 instead of 5.63 to 5.88.
- Code placement moves these rows by up to about 10% between builds: without the last step the identifier miss measured 2.84 to 2.94 ns in one session and 3.26 to 3.45 in another ([Addendum: Measurements](#addendum-measurements), table B).

---

## Decisions Made by the User (2026-12-09 and 2026-12-10)

- **Long path: "foldhash where faster."** The maps' `Str` hash uses foldhash's function from 17 bytes up to the length where it stops beating std's `rapidhash`, and `rapidhash` above that length. The crossover is fixed from measurements at 256, 512, 1024, 2048 and 4096 bytes, at default flags and at `x86-64-v3`. The boundary should be a power of two that is no slower at either flag set.
- **Short path: "the study's variant."** For 0 to 16 bytes, the rotated seed goes on the second operand, `RAPID_MIX` on the first, and keys under 4 bytes take rapidhash's reads. The plan argues its quality, checks it, and adds the tests that guard it.
- **`hash::rapidhash()` keeps its outputs.** Only the maps' `Str` hash changes.
- **No rows are added to `docs/performance.md`.** One full refresh runs at the end of the stack; this plan checks the figures it quotes.

The measurements found no crossover: `_fold_long` was faster than `rapidhash` at every length measured, from 17 to 65,536 bytes, at both flag sets, by 6 to 9% from 512 bytes up and by more below ([Addendum: Measurements](#addendum-measurements), table A).[^no-boundary] On those results the user decided, on 2026-12-10:

- **"foldhash at every length."** The maps' `Str` hash uses foldhash's two paths at every length, with no boundary to `rapidhash`. `hash::rapidhash()` keeps its outputs.
- **"Add h ^ h >> 48."** Both paths end with `h ^ h >> 48`. Keys that share a prefix and differ only in their last bytes crowded into few groups for some prefixes and slowed std's real lookups by up to 78%; the step removes that and keeps one multiply ([The last step spreads the low bits](#the-last-step-spreads-the-low-bits)).
- **"Keep notice + README line."** foldhash's zlib notice goes above the port as a `//` comment, marked as altered, and the README's licence paragraph gains one sentence ([foldhash's notice is kept above the port](#foldhashs-notice-is-kept-above-the-port)).

---

## Architecture Decisions

### The short path: one folded multiply, as `word` and foldhash have it

The precedent is `hash::word` ([lib/std/hash.cove:47](lib/std/hash.cove#L47)): foldhash's integer hash, one folded multiply, written with std's constants and the seed the container passes. A folded multiply takes the 128-bit product of two 64-bit words and xors its two halves. For a `Str` of `len` bytes at `p`, `len <= 16`:

```text
s = rotate_right(seed ^ FOLD_LOW, len)
a, b = the reads of the table below
h = folded_multiply(a ^ RAPID_MIX, b ^ s)
hash = h ^ h >> 48    (the last step, below)
```

| `len` | `a` | `b` |
| --- | --- | --- |
| 8 to 16 | `_read64(p)` | `_read64(p + len - 8)` |
| 4 to 7 | `_read32(p)` | `_read32(p + len - 4)` |
| 1 to 3 | `p[0] << 45 \| p[len - 1]` | `p[len / 2]` |
| 0 | 0 | 0 |

The reads overlap or meet, so every byte is read at least once:

| Key | `a` | `b` |
| --- | --- | --- |
| `"abcde"` (5 bytes) | `"abcd"` | `"bcde"` |
| `"abc"` | `'a' << 45 \| 'c'` | `'b'` |
| `"ab"` | `'a' << 45 \| 'b'` | `'b'` |
| `"a"` | `'a' << 45 \| 'a'` | `'a'` |

The reads of 4 bytes and more are foldhash's `hash_bytes_short`, and those under 4 bytes are `rapidhash`'s ([lib/std/hash.cove:227-228](lib/std/hash.cove#L227)). The rotation by `len` keeps apart keys whose reads are equal but whose lengths differ, such as `"aaaa"` and `"aaaaa"`, as foldhash's `write` does.[^variant]

### The long path: foldhash's `hash_bytes_long`, ported

`_fold_long(data, size, seed)` is foldhash 0.2.0's `hash_bytes_long` (`src/lib.rs`) with std's constants. Its accumulator starts as the short path's `s`, `rotate_right(seed ^ FOLD_LOW, size)`, the rotation by `size % 64`.

| Bytes left | Each step |
| --- | --- |
| above 256 | six lanes, 96 bytes: lane `k` folds `_read64(p + 8k) ^ lane[k]` with `_read64(p + 48 + 8k) ^ FOLD_HIGH`; after the loop, lanes 4 and 5 are xored into 0 and 1 |
| above 128 | four lanes, 64 bytes, in the same way with offsets `8k` and `32 + 8k`; after the loop, lanes 2 and 3 are xored into 0 and 1 |
| 16 to 128 | up to four pairs of steps, pair `k` while `len >= 32k`: lane 0 folds `_read64(p + 16k)` with `_read64(p + len - 16 - 16k)`, lane 1 the next word with `_read64(p + len - 8 - 16k)` |

The result is `h = lane[0] ^ lane[1]`, then the last step, `h ^ h >> 48`. Lane `k` starts at the accumulator plus foldhash's `seeds[k]`. The constants map onto foldhash's as follows:

| foldhash | std |
| --- | --- |
| the accumulator, `seed ^ ARBITRARY3` | `seed ^ FOLD_LOW` |
| `seeds[0]`, xored into every second read | `FOLD_HIGH` (`SECRETS[1]`) |
| `seeds[1]` to `seeds[5]`, the lanes' starts | `SECRETS[2]` to `SECRETS[6]` |

The lanes are a loop over an array, as `rapidhash`'s are ([lib/std/hash.cove:167](lib/std/hash.cove#L167)); clang unrolls them. A Rust copy of foldhash's three functions with std's constants gave the same `h` as a C copy at every length tested, and the C copy's values after the last step are the prototype's ([Expected Behaviour](#expected-behaviour)).

### The last step spreads the low bits

Both paths end with `h ^ h >> 48`: the hash's top 16 bits are xored into its low 16, and the rest is unchanged. The user decided it on 2026-12-10; it comes after the multiply, whose operands and reads stay as the user decided on 2026-12-09.

It is there for keys that share all but their last few bytes, such as `user_0001` to `user_9999`, `qoedkymq0000` to `qoedkymq9999`, or a path with a numbered last part. Only one multiply separates those last bytes from the hash. In the product of the shared constant and the varying word, the varying bits reach the top half of the 128-bit product's low word well, but they reach its low bits only through the high word's low bits, and whether those spread depends on the constant's bits. A map takes its group from the low bits. So for a few prefixes, many keys land in few groups.

| Keys: prefix + 4 decimal digits, 10,000 | without the last step | with it | e25d0d90 (`rapidhash`) |
| --- | --- | --- | --- |
| `qoedkymq####`, a get that hits | 8.10 ns | 6.02 | 6.04 |
| the same, a get that misses | 6.33 ns | 3.18 | 3.56 |
| the same, 10,000 puts into an empty map | 502 µs | 391 | 393 |
| `xhkpeqylxnmg####`, put | 598 µs | 381 | 398 |
| `user_####`, a get that misses | 3.06 ns | 3.15 | 3.66 |

That is std's real `Map<Str, uint32_t>` ([Addendum: Measurements](#addendum-measurements), table C). The step adds a shift and an XOR, two instructions and about two cycles on a lookup's path. Tags, the top 7 bits, do not change. In a simulation over 200 random prefixes per length, the worst set probed 1.11 groups per insert with the step, against 3.76 without and 1.02 for a random function ([Addendum: Quality checks](#addendum-quality-checks)).[^last-step]

### No boundary to `rapidhash`

The impl calls `_fold_long` for every `Str` of more than 16 bytes. Measured from 17 to 65,536 bytes, it never stops beating `rapidhash` at either flag set, and the user decided on 2026-12-10 that no length takes `rapidhash` ([Decisions Made by the User](#decisions-made-by-the-user-2026-12-09-and-2026-12-10)).[^no-boundary]

### The seed is handled as `word` handles it

The container passes the seed, and maps pass 0, as [hashing.md](.agents/ssot/hashing.md) decides. Both paths xor the seed with `FOLD_LOW` and rotate it by the length, with no mixing multiply, as `word` uses its seed and as foldhash's `FixedState::with_seed` xors its seed with a constant.[^seed] The empty `Str` hashes as `folded_multiply(RAPID_MIX, seed ^ FOLD_LOW)` after the last step, since its rotation is by 0 and both reads are 0: `0x3841F612376721AD` under seed 0.

### Where the code goes

- **The short path** and the last step go in `impl Hash for Str` itself, `inline` as today; the last step is applied to both paths' results there. Its header copy may call `_read32`, `_read64`, `folded_multiply` and `_fold_long`, which are exported, and use `FOLD_LOW`, an enum constant, and `RAPID_MIX`, a `static constexpr` object. It may not call the static `rotate_left` (spec 7.5), so the rotation is written out: `s >> len | s << ((64 - len) & 63)`. The mask keeps the shift below 64 when `len` is 0. clang compiles it to one rotate instruction.
- **`_fold_long`** is an ordinary exported function named with `_`, after `rapidhash` ([lib/std/hash.cove:233](lib/std/hash.cove#L233)). It is exported because the header copy calls it, as `_rapidhash_long` is ([hashing.md](.agents/ssot/hashing.md), plan choices of `std-map-speed`). Being out of line, it may read the static `SECRETS` ([lib/std/hash.cove:146](lib/std/hash.cove#L146)). It asserts `size > 16`, as `_rapidhash_long` does, since its last steps read 16 bytes from each end.

### foldhash's notice is kept above the port

foldhash is under the zlib license (its `LICENSE` and `Cargo.toml`), not MIT. The license asks three things of a source copy: do not claim to have written the original, mark an altered version plainly as altered, and keep the notice in every source distribution. It asks nothing of compiled programs; an acknowledgment in a product's documentation is "appreciated but is not required".

So a `//` comment above `_fold_long` says: "foldhash's string hash, ported from foldhash 0.2.0 (github.com/orlp/foldhash) and altered: written in Cove, with std's constants, up to 16 bytes with rapidhash's reads under 4 bytes and the operands of the study's variant, and with a last xor-shift." The notice follows verbatim, from "Copyright (c) 2024 Orson Peters" to "This notice may not be removed or altered from any source distribution." The user decided this on 2026-12-10, as rapidhash's MIT notice is kept above its port ([lib/std/hash.cove:126](lib/std/hash.cove#L126), [hashing.md](.agents/ssot/hashing.md), user decisions of 2026-12-04). The README's licence paragraph gains one sentence, since it lists the ports whose licences ask something of copies ([Documentation Impact](#documentation-impact)).

### Quality: foldhash's argument, with the last step

foldhash's README (section "Quality") says its fast variant "is a fairly strong hash in terms of collisions on its full 64-bit output". It fails SMHasher3's avalanche tests, and "spending more effort in foldhash-f to improve the hash quality does not lead to better hash table performance". Both of std's paths are foldhash's structure with other constants and the last step. std's map takes the group from the hash's low bits and the tag, the 7 bits stored in a slot's control byte, from its top bits ([lib/std/map.cove:23](lib/std/map.cove#L23), [lib/std/map.cove:138-139](lib/std/map.cove#L138)), as hashbrown does.

The checks run for this plan ([Addendum: Quality checks](#addendum-quality-checks)) found, with the last step:

- No 64-bit collision in any key set.
- On text keys, probe lengths and tag matches equal to a random function's in a simulated `std::map` table. The sets included numbers, identifiers, shared prefixes such as `"std::"` and `"src/lib/std/"`, and shared suffixes such as `".cove"` and `"_test"`.
- On keys that differ only in their last bytes, over 200 random prefixes at each of several lengths: no worse than 1.11 groups per insert in std's split and 1.09 in hashbrown's, against 3.76 and 3.64 without the step. `rapidhash` and a random function stay at or below 1.02.
- The avalanche failure the README states, smaller with the step. At 1 to 9 bytes, and at 17 bytes, a fifth to three fifths of single input bits change a map's bits with a probability far from one half.

The weakness without the step is foldhash's own, not a matter of std's split. foldhash's one-multiply hash with its own constants, as nightly Rust's `write_str` takes it, crowds such keys too, in std's split and in hashbrown's. Stable Rust's `str` hash through foldhash does not, since it adds a byte and a second multiply in `finish`.

`tests/std` has no distribution check of its own. This plan adds one, on fixed key sets with bounds taken from a random function's statistics ([Expected Behaviour](#expected-behaviour)).

### `bench/compare` gets medium keys

A second key set goes beside the identifiers in `bench/compare/source/harness.cove`: 10,000 keys in maps and 10,000 that are not, each 16 to 48 random letters, then its index in base 36, so 17 to 51 bytes. Paths and qualified names are this long. `map_test.cove` gains two benches, `gets_10000_medium_hits` and `gets_10000_medium_misses`, labelled `Map get, medium key, hit` and `Map get, medium key, miss`, against the same five contenders as the identifier gets. The existing `Map get` rows are the lookups by short keys.

- `make_identifiers` ([bench/compare/source/harness.cove:158](bench/compare/source/harness.cove#L158)) becomes `make_keys(out, keys, data, lengths, first, spread)`, which draws `first + next() % spread` letters a key. The identifiers are `make_keys(..., 2, 10)`, the same draws as today, and the medium keys `make_keys(..., 16, 33)`.
- The medium keys are made last of `next()`'s inputs in `prepare`, after `element_indexes`, so every earlier input stays as it is.
- `harness::use_keys(medium)` points `inputs.keys` and `inputs.key_lengths` at one set or the other. The C++, Rust and Zig maps need no change: each copies its keys from `inputs.keys` when it builds its map ([bench/compare/cxx/compare.cpp:66](bench/compare/cxx/compare.cpp#L66), [bench/compare/rust/src/lib.rs:745](bench/compare/rust/src/lib.rs#L745), [bench/compare/zig/compare.zig:137](bench/compare/zig/compare.zig#L137)).
- `map_test.cove`'s `std_get` and `fill_std_map` read a static `std_keys`, the identifiers or the medium keys. `std_get` reads it once before its loop, so the identifier gets' loop keeps its shape.
- Each medium bench switches to the medium keys, runs `compare_gets`, and switches back, so the later benches find the identifiers. `gets_alike` runs its cases on both sets.
- `run.py` takes its rows from the comparisons `cove test --bench` prints, so the new rows need no change there.

---

## Internal Structure

The impl, in the order of the prototype that passed `tests/std`'s map and set tests and the value checks:

```cove
impl Hash for Str {
    inline uint64_t hash(uint64_t seed) const {
        size_t len = self.len;

        if (len > 16) {
            uint64_t h = _fold_long(self.data, len, seed);

            return h ^ h >> 48;
        }

        const unsigned char *p = (const unsigned char *)self.data;
        uint64_t a = 0;
        uint64_t b = 0;

        if (len >= 8) {
            a = _read64(p);
            b = _read64(p + len - 8);
        } else if (len >= 4) {
            a = _read32(p);
            b = _read32(p + len - 4);
        } else if (len > 0) {
            a = (uint64_t)p[0] << 45 | p[len - 1];
            b = p[len >> 1];
        }

        uint64_t s = seed ^ FOLD_LOW;
        s = s >> len | s << ((64 - len) & 63);

        uint64_t h = folded_multiply(a ^ RAPID_MIX, b ^ s);

        return h ^ h >> 48;
    }
}
```

`_fold_long`'s tail, the part least like `rapidhash`'s code:

```cove
for (size_t k = 0; k < 4 && len >= 32 * k; k++) {
    lanes[0] = folded_multiply(_read64(p + 16 * k) ^ lanes[0], _read64(p + len - 16 - 16 * k) ^ FOLD_HIGH);
    lanes[1] = folded_multiply(_read64(p + 16 * k + 8) ^ lanes[1], _read64(p + len - 8 - 16 * k) ^ FOLD_HIGH);
}
```

Literals that need a comment: 48, the shift of the last step, which brings the top 16 bits onto the 16 that choose a group in tables up to 65,536 slots; 16, the longest key of one multiply, as in foldhash and `rapidhash`'s short path; 45, `rapidhash`'s shift of the first byte; 96, 64, 256 and 128, foldhash's block sizes and the lengths above which each loop runs; 6 and 4, its lane counts. The literals 8 and 4 in the short path's conditions are the widths of the two reads.

---

## Ordered Implementation Steps

1. **`lib/std/hash.cove`: `_fold_long`**, after `rapidhash` (line 233), as [The long path](#the-long-path-foldhashs-hash_bytes_long-ported) and [Where the code goes](#where-the-code-goes) give it, with the doc comment "foldhash's long path of more than 16 bytes at `data` under `seed`, with std's constants, as a `Str`'s hash returns it. Internal to `Str`'s hash." Above it goes the comment with foldhash's notice, as [foldhash's notice is kept above the port](#foldhashs-notice-is-kept-above-the-port) gives it. Check: `grep -n '^uint64_t _fold_long' lib/std/hash.cove` finds one line, and `grep -c 'Orson Peters' lib/std/hash.cove` gives 1.
2. **`lib/std/hash.cove`: the impl.** Replace the one-line `impl Hash for Str` at line 113 with the body of [Internal Structure](#internal-structure), with the comments the conventions ask for. Its doc comment (line 112) becomes: "Hashes a `Str`'s bytes as foldhash does, with std's constants: up to 16 bytes with one folded multiply, above with foldhash's long path. A `String` of the same bytes hashes the same." The `String` impl's doc comment (line 115) becomes "Hashes a `String` as a `Str` of its bytes." `_read32`'s and `_read64`'s doc comments (lines 118 and 123) end "Internal to rapidhash, siphash13 and `Str`'s hash." Check: `grep -n 'with .rapidhash.' lib/std/hash.cove` finds no doc comment of the two impls.
3. **`lib/std/hash.cove`: the module comment** (lines 5 to 10). "rapidhash V3 for byte strings" becomes "rapidhash V3 for byte strings; foldhash's string hash, with std's constants, for `Str` keys". "and so is rapidhash up to 16 bytes" becomes "and so are rapidhash and a `Str`'s hash up to 16 bytes".
4. **`tests/std/source/hash_test.cove`: the pinned values.** Change the three tests that pin a `Str`'s hash, with the values of [Expected Behaviour](#expected-behaviour):
    - `strings_hash_their_bytes` (line 87): `"hello"` under seed 0 is `0xBFA72FCA2DA3F530` in both `test::equal` lines. The line comparing the 40-byte `String` with `hash::rapidhash(b, 40, 7)` goes; the line comparing it with `forty.hash(7)` stays.
    - `a_zero_str_hashes_as_the_empty_view` (line 107): the second check compares with `0x3841F612376721AD`, and the comment above the test says a zero `Str` reads nothing, so it hashes as `""`.
    - `the_bound_calls_each_impl` (line 116): the two `0x2E2D7651B45F7946` become the new `"hello"` value.

    Check: `grep -n '2E2D7651B45F7946' tests/std/source/hash_test.cove` finds nothing.
5. **`tests/std/source/hash_test.cove`: new tests**, after `a_zero_str_hashes_as_the_empty_view`:
    - `short_strings_take_one_folded_multiply`: the short table of [Expected Behaviour](#expected-behaviour), a `Str` over `fill_bytes()` of each length under seeds 0 and `0x0123456789ABCDEF`, looping over its table as `rapidhash_gives_the_reference_outputs` (line 132) does.
    - `long_strings_take_foldhashs_long_path`: the long table, in the same way.
    - `strings_spread_over_groups_and_tags`: the distribution check of [Expected Behaviour](#expected-behaviour).
6. **`tests/std/source/hash_test.cove`: benches** `str_hash_16_bytes` and `str_hash_64_bytes` beside `rapidhash_16_bytes` (line 233), shaped like it, hashing a `Str` with `.hash(0)`. `rapidhash_16_bytes`'s comment "the longest key of rapidhash's short path, a typical map key" loses ", a typical map key".
7. **`bench/compare/source/harness.cove`**, as [`bench/compare` gets medium keys](#benchcompare-gets-medium-keys) gives it: `MEDIUM_MAX = 51` beside `IDENTIFIER_MAX` (line 20), with its comment (room for the longest medium key: 48 letters and 3 base-36 digits); `medium_bytes`, the exported `Str medium_keys[2 * KEY_COUNT]` and the static `medium_data` and `medium_lengths` after `key_lengths` (line 98); `make_keys` in place of `make_identifiers`; `use_keys`; and the two calls in `prepare`. Check: `grep -n 'make_identifiers' bench/compare/source/harness.cove` finds nothing.
8. **`bench/compare/source/map_test.cove`**: `std_keys`, `use_keys`, the two benches after `gets_10000_misses`, and `gets_alike` over both sets. The header comment (lines 5 to 7) says the gets run on 10,000 identifiers and 10,000 medium keys of 17 to 51 bytes. `bench/compare/source/foreign.h`'s comment on `keys` (line 51) says "2 * key_count keys, the identifiers or the medium keys". Check: in a copy of `bench/compare`, `cove test --release --filter map_test::` passes.
9. **Documents**, as [Documentation Impact](#documentation-impact) lists. Check: `grep -rn 'Str. hashes its bytes with .rapidhash\|hashing of bytes\|rapidhash V3 for bytes' README.md docs ROADMAP.md .agents lib` finds nothing, and `grep -rn 'rapidhash for byte strings' docs ROADMAP.md .agents lib` finds only lines that also name foldhash's hash for `Str` keys, or the decision of 2026-11-26.
10. **Checks** of [Verification](#verification).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/hash.cove` |
| Modify | `tests/std/source/hash_test.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/source/map_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `README.md` |
| Modify | `docs/std/hash.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/hashing.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All unit-testable in `tests/std`. The bytes are `fill_bytes()`'s: `bytes[i]` is `i`'s low byte.

**Short path.** A C program computed these from the formula of [The short path](#the-short-path-one-folded-multiply-as-word-and-foldhash-have-it), with the last step, and the prototype's Cove impl gave the same, in debug and `--release`.

| Length | Seed 0 | Seed `0x0123456789ABCDEF` |
| --- | --- | --- |
| 0 | `0x3841F612376721AD` | `0x5164013D6451914A` |
| 1 | `0xD8D4F36813AB2820` | `0x28B2009EB228C8A5` |
| 2 | `0xF5ED46560F2610DD` | `0x192CB2B4A2067477` |
| 3 | `0x272F83DD2E4B159B` | `0xF6C7EBFE8C590A82` |
| 4 | `0x0CA0CC89F5CD04E1` | `0x06E8DA6DB921EFB0` |
| 5 | `0x8D543C85E01690A9` | `0xF0B6BA115041C985` |
| 7 | `0xF02F7174BC26B2A7` | `0x9B1E8ECBAEFB6EF7` |
| 8 | `0xE191EED58E37E176` | `0xD0D5E0FBBCD30E5A` |
| 9 | `0x5234D9056B928154` | `0x68DBA75F3575C7E1` |
| 12 | `0x040345A938AEDCAA` | `0xDC972FEC077387C3` |
| 15 | `0x1C976BE1D0BBC0C8` | `0x3106B9ECF388CE0A` |
| 16 | `0x0AD39B2EE48BFBEE` | `0x1796B835EBA8270B` |

**Long path.** A Rust copy of foldhash 0.2.0's `hash_bytes_long` with std's constants and a C copy gave the same values before the last step; the C copy with the last step and the prototype's Cove impl gave these, in debug and `--release`. The lengths reach each step: the tail's one to four pairs, each loop's first and second pass, and the six-lane loop's leftover.

| Length | Seed 0 | Seed `0x0123456789ABCDEF` |
| --- | --- | --- |
| 17 | `0x23C7F7FF5A24491F` | `0xAF2CA970236DF8DB` |
| 31 | `0xA4052A1993CF5F95` | `0x88E86B68406810FC` |
| 32 | `0x8C1B64B0B0AA788D` | `0x6AC30810462ED7F8` |
| 63 | `0x8961B036A88185AE` | `0xFBDE0DBFFB997524` |
| 64 | `0x4AA9BA263AFE698E` | `0x5C5A81822F81F20A` |
| 96 | `0x1CCA389F5B65E116` | `0xCC7F92DD5D06A7B2` |
| 128 | `0x645F532A2C866CFE` | `0x228FF7401EE54EF6` |
| 129 | `0x4AF0D8DA6DEC615A` | `0xC9FE278CEE327F94` |
| 256 | `0x07E5AB75262C3B13` | `0x8D51308EA55F01B3` |
| 257 | `0xBCE527D1D9D829D0` | `0x0F35ECF190B6292F` |
| 353 | `0x913EA795B40E2A15` | `0x4410E5EDB270B219` |
| 600 | `0x84E993A3DD0C10CB` | `0xBF56439D5B4FA523` |

**Other cases:**

- `"hello"` under seed 0: `0xBFA72FCA2DA3F530`; under seed 1: `0x525DCCFBB3E61A54`.
- The empty `Str`, `{}` or `""`, under seed 0: `0x3841F612376721AD`.
- A `String` of the same bytes hashes as its `Str`, short or long (the remaining checks of `strings_hash_their_bytes`).
- `hash::rapidhash`'s outputs are unchanged: `rapidhash_gives_the_reference_outputs` passes as it is.
- The map and set tests of `tests/std` pass unchanged: no test there pins a hash value.

**Distribution** (`strings_spread_over_groups_and_tags`), under seed 0. The bounds come from a random function's statistics, not from the outputs. Each key set is built in the test:

| Key set | Keys | Path |
| --- | --- | --- |
| every two-byte string | 65,536 | short |
| `map_test`'s identifiers (its generator, copied: 2 to 11 letters and a base-36 index) | 20,000 | short |
| `"std::"` + n, n below 65,536 (shared prefix) | 65,536 | short |
| n + `".cove"` (shared suffix) | 65,536 | short |
| `"src/lib/std/"` + n (13 to 17 bytes) | 65,536 | both |
| `"a_long_shared_prefix_for_keys_"` + n (31 to 35 bytes) | 65,536 | long |
| 13 `'k'`s, then three letters or digits, all 46,656 of them (16 bytes) | 46,656 | short |

For each set, with `std::sort`'s `sort::sort` over the hashes (`import std::sort;`):

- **No 64-bit collision**: no two neighbours of the sorted hashes are equal.
- **Groups**: bits 4 to 15 choose one of 4,096 groups, as in a table of 65,536 slots. The fullest group holds at most 40 keys of a 65,536-key set, 32 of the 46,656-key set and 18 of the identifiers. A random function's fullest group exceeds these with odds under 1 in 100.
- **Tags**: each of the 128 values of the top 7 bits is taken by 400 to 625 keys of a 65,536-key set, 270 to 460 of the 46,656-key set, and 100 to 215 of the identifiers: about five standard deviations of a random function's counts.

The C copy of the plan's hash gave, set by set in the table's order: fullest groups 32, 15, 32, 34, 33, 31 and 27; tags 473 to 555, 129 to 188, 442 to 583, 468 to 564, 465 to 552, 452 to 563 and 351 to 379. A random function gave fullest groups 31 to 35 on the 65,536-key sets. The test guards against a later change that spreads keys worse; the prefixes of [Addendum: Quality checks](#addendum-quality-checks) that probed long without the last step were found by sampling hundreds of random prefixes, too slow for a unit test. One of them guards the step instead: `strings_spread_over_groups_and_tags` also takes `"qoedkymq"` + 4 decimal digits, 10,000 keys, whose fullest group of 4,096 holds at most 12 keys (a random function's mean is 2.4); with the last step the prototype's fullest holds 9, without it 18.

---

## Verification

- `make` builds with clang-tidy clean.
- Size: `git diff 43cf6a95 -- lib/std | grep -E '^[+-][^+-]' | grep -vE '^[+-][[:space:]]*(//|/?\*|$)' | grep -c '^+'` is at most 62, and the same with `'^-'` is 1. The same over `bench/compare` gives at most 45 added lines.
- In `tests/std`: `cove test --filter hash_test`, `--filter map_test` and `--filter set_test` pass in debug, `--release` and `--release --cflag -UNDEBUG`.
- `make test`, through the guard, passes. The std runs under UBSan check the rotation's shift at length 0. The QEMU runs on AArch64 and RISC-V 64 check both paths there, where the reads are little-endian by shifts. `tests/project/test_vscode.sh` finds the doc comments, `_fold_long`'s included.
- `cove test --bench --filter hash_test::` in `tests/std`: `str_hash_16_bytes` takes less than `rapidhash_16_bytes` (prototype: 0.86 against 0.99 ns).
- In a copy of `bench/compare`, release profile, under the machine's lock:
    - `cove test --release --filter map_test::` passes, `gets_alike` on both key sets.
    - `cove test --bench --filter map_test::gets_10000`, run with `COVE_HOME` at 43cf6a95's `lib` and at the implementation's, alternating, twice each. std's times are lower with the implementation's in each of the four rows (prototype: [Addendum: Measurements](#addendum-measurements), table B). Nothing is pasted into `docs/performance.md`.
- Numbered keys, in a scratch project with `COVE_HOME` at 43cf6a95's `lib` and at the implementation's, each alone under the lock: a `Map<Str, uint32_t>` of `"qoedkymq"` + 4 decimal digits, 10,000 keys, gets that hit and miss and 10,000 puts. The implementation's times are within 10% of 43cf6a95's or below them (prototype: [Addendum: Measurements](#addendum-measurements), table C). Not pasted anywhere.
- `make docs` builds with `--strict`. The example `hashes.cove` in `docs/std/hash.md` compiles (`make test`), and running it prints the output the page shows.

---

## Documentation Impact

The feature changes no syntax, so the spec, the tour, `docs/from-c.md` (its `hash::rapidhash(buf, len, 0)` row stays true) and the README's feature list do not change.

- **`README.md`**, the licence paragraph (line 130): "rapidhash, in `std::hash`'s hashing of bytes," becomes "rapidhash, in `std::hash::rapidhash`,". After the sentence naming the two MIT ports, add: "`std::hash`'s hash of `Str` keys is a port of foldhash under the zlib license, which asks for its notice in source copies only, kept in the same file."
- **`docs/std/hash.md`**:
    - The intro (lines 5 to 12): after "`hash::rapidhash` is rapidhash V3 for byte strings", say that a `Str` key hashes as foldhash hashes a string: one folded multiply up to 16 bytes, foldhash's long path above.
    - The example `hashes.cove` (lines 14 to 35) stays. Its printed output (lines 39 to 44) becomes `bfa72fca2da3f530`, `2e2d7651b45f7946`, `48 2` and `cbf43926`; `0xBFA72FCA2DA3F530 % 64` is 48.
    - Lines 46 and 47 become: a `Str` hashes as foldhash hashes a string, so `name.hash(0)` and `hash::rapidhash("hello", 5, 0)` differ, and a `String` of the same bytes hashes as its `Str`.
    - The `s.hash(seed)` row for `Str` and `String` (line 67): Does: "up to 16 bytes, one folded multiply of two reads, the seed rotated by the length; above, foldhash's long path; then the top 16 bits xored into the low 16". Cost: "up to 16 bytes: a compare, two loads or three byte loads, a rotate, a shift, three XORs and one multiply; above, a call, one multiply per 16 bytes, two lanes up to 128 bytes, four up to 256 and six above; a `String` adds its inline-or-heap test".
    - The `hash::rapidhash` row (line 68): "two multiplies when the seed is a constant, as a map's is, else three" loses "as a map's is", since a map's keys no longer take it.
    - The bullet of line 74: "A `Hash` impl's output is for memory only" already covers the change. Add that a `Str`'s hash is not `rapidhash`'s, so a stored hash must come from `hash::rapidhash`.
    - The paragraph on `inline` (lines 56 to 58): "so is `rapidhash`, which calls an out-of-line function above 16 bytes" becomes "so are `rapidhash` and a `Str`'s hash, which call an out-of-line function above 16 bytes".
    - "Keys from untrusted input" (line 111): "`word` and `rapidhash` mix well" becomes "`word`, a `Str`'s hash and `rapidhash` mix well".
- **`docs/rationale.md`**, section "The standard library":
    - Line 1444, "Byte strings take rapidhash, the fastest well-tested byte hash, built on the same 128-bit multiply": `Str` keys take foldhash's string hash, one folded multiply up to 16 bytes and its long path above, since it hashed faster than rapidhash at every length measured, 17 to 65,536 bytes; `hash::rapidhash` stays for stored hashes, since its outputs are published.
    - Line 1444, "With rapidhash's path up to 16 bytes and the probe inlined into every lookup, a `Map<Str, uint32_t>` … takes 5.50 ns a hit …": these figures are cf99b5bf's, measured before this change. The sentence begins "Measured at commit cf99b5bf, with rapidhash's path up to 16 bytes and …" and keeps its figures, which match `docs/performance.md`'s rows (lines 160, 162, 165, 167). The full refresh at the end of the stack replaces them.
    - Line 1446 (Cost): "`rapidhash` inline with two multiplies up to 16 bytes under a constant seed, as a map's," becomes "a `Str`'s hash inline with one multiply, a shift and an XOR up to 16 bytes and a call above, `rapidhash` inline with two multiplies up to 16 bytes under a constant seed".
    - Not chosen, after the SipHash bullet (line 1497): "rapidhash for `Str` keys: two multiplies in a chain up to 16 bytes where foldhash has one, and slower above at every length measured; it spreads keys that differ only in their last bytes as well as the chosen hash does with its last xor-shift (plan `std-short-str-hash`, 2026-12-09)."; and "foldhash's one multiply without a last step: keys that differ only in their last bytes, such as `user_0001` to `user_9999`, crowded into few groups for some prefixes, and a lookup took up to 78% longer"; and "a second multiply to spread such keys: what the plan saves; `h ^ h >> 48` spreads them for a shift and an XOR."
- **`.agents/ssot/hashing.md`**:
    - Summary line: "rapidhash V3 for bytes" becomes "foldhash's string hash for `Str` keys, rapidhash V3 for `rapidhash()`".
    - Decisions: a new paragraph, "`Str` keys (user decisions, 2026-12-09 and 2026-12-10, on the study of bench rows where std trails, plan `std-short-str-hash`)". It states the decisions of [Decisions Made by the User](#decisions-made-by-the-user-2026-12-09-and-2026-12-10), each with its date:
        - 2026-12-09: the study's variant up to 16 bytes; `rapidhash()`'s outputs kept.
        - 2026-12-10, after the measurements found no crossover up to 65,536 bytes: foldhash's two paths at every length, with no boundary to `rapidhash`.
        - 2026-12-10: `h ^ h >> 48` on both paths, because keys that share a prefix and differ only in their last bytes crowded into few groups, slowing std's real lookups by up to 78%, and the step removes that while keeping one multiply.
        - 2026-12-10: foldhash's zlib notice as a `//` comment above the port, marked as altered, with one sentence in the README's licence paragraph, beside rapidhash's MIT notice of 2026-12-04.

      It states that this supersedes the clause "rapidhash for byte strings" of 2026-11-26 for `Str` keys.
    - Plan choices of `std-map-speed`: the clause "rapidhash stays the `Str` hash over foldhash's string hash, …" ends with "(superseded by the user's decisions of 2026-12-09 and 2026-12-10)".
    - Plan choices of this plan, a new paragraph: the short path in the impl itself; `_fold_long` exported and named with `_`, after `rapidhash`; the mapping of foldhash's constants onto std's (the table of [The long path](#the-long-path-foldhashs-hash_bytes_long-ported)); the last step applied in the impl to both paths' results; the medium-key gets in `bench/compare`, the coordinator's call.
- **`.agents/ssot/README.md`**, the Hashing line (line 49): "rapidhash V3 for bytes" becomes "foldhash's string hash for `Str` keys, rapidhash V3 for `rapidhash()`".
- **`ROADMAP.md`**, the `std::hash` row (line 39): "rapidhash for byte strings" becomes "rapidhash for byte strings, foldhash's string hash for `Str` keys (2026-12-09)".

---

## Potential Challenges

- **A `Str` with a null `data` and length 0** reaches the short path. It reads nothing, since the `len > 0` test guards the byte reads; the zero-`Str` test covers it.
- **`(64 - len) & 63`**: written `64 - len` alone, the shift is 64 at length 0, undefined behaviour that the UBSan run of `make test` reports. `_fold_long` rotates by `len & 63` the same way, since `size` may exceed 63.
- **Header copy**: a static helper (for the rotation, say) cannot be called from the impl's header copy (spec 7.5). Write the rotation inline, as above.
- **`bench/compare`'s other inputs**: making the medium keys anywhere but last among `next()`'s draws changes every later input and so every later row. Make them after `element_indexes`.

---

## Critical Files

- [lib/std/hash.cove](lib/std/hash.cove): `word` (line 47), the precedent; `rapidhash`'s short path (lines 207 to 233), whose reads under 4 bytes the short path takes; `_rapidhash_long` (line 196), the out-of-line precedent; `_read32` and `_read64` (lines 119 to 124); `SECRETS` (line 146).
- [tests/std/source/hash_test.cove](tests/std/source/hash_test.cove): the tests to change and `rapidhash_gives_the_reference_outputs` (line 132), the table loop to copy.
- [tests/std/source/map_test.cove](tests/std/source/map_test.cove): `make_identifiers` (line 769), the generator the distribution test copies.
- [bench/compare/source/harness.cove](bench/compare/source/harness.cove) and [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove): the key sets and the get comparisons.
- [.agents/ssot/hashing.md](.agents/ssot/hashing.md): the decisions this one changes.
- foldhash 0.2.0's `src/lib.rs` (`hash_bytes_short`, `hash_bytes_long`) and `src/fast.rs` (`write`), in `~/.cargo/registry/src/index.crates.io-*/foldhash-0.2.0/`: the functions ported.

---

## Non-Goals

- **`hash::rapidhash`** is unchanged: its outputs are published and may be stored.
- **No boundary to `rapidhash`**, since none was measured ([No boundary to `rapidhash`](#no-boundary-to-rapidhash)).
- **No `docs/performance.md` rows.** The new `Map get, medium key` rows and the changed `Map get` rows appear at the stack's full refresh.
- **No seed of the maps' own, no flooding resistance**: maps still have no seed ([maps.md](.agents/ssot/maps.md), known gaps), and untrusted keys still need `siphash13`.[^flooding]

---

## Addendum: Measurements

All in copies of `bench/compare` at e25d0d90, whose code is 43cf6a95's, release profile, clang 20, on the Ryzen 9 7900 of `docs/performance.md`, 2026-12-09, with the prototype's `lib` through `COVE_HOME`. Figures are `std::bench`'s median ± half the interquartile range, in ns. The machine was busier than for `docs/performance.md`'s run, so only figures from one run are compared with each other.

**Table A: one hash of `n` bytes under seed 0**, `_fold_long` against `hash::rapidhash`, in loops shaped as `bench/compare/source/hash_test.cove`'s `std_rapidhash`. From 8,192 bytes up, the bytes are `harness::words`. Ratio: `rapidhash`'s time ÷ `_fold_long`'s.

| Bytes | Default: `_fold_long` | `rapidhash` | Ratio | `x86-64-v3`: `_fold_long` | `rapidhash` | Ratio |
| --- | --- | --- | --- | --- | --- | --- |
| 17 | 1.52 | 2.59 | 1.70 | 1.51 | 2.54 | 1.68 |
| 32 | 2.14 | 2.54 | 1.19 | 2.09 | 2.63 | 1.26 |
| 64 | 2.65 | 3.27 | 1.23 | 2.81 | 3.53 | 1.26 |
| 128 | 3.65 | 5.62 | 1.54 | 3.81 | 5.41 | 1.42 |
| 256 | 7.53 | 9.77 | 1.30 | 7.39 | 9.56 | 1.29 |
| 512 | 15.96 | 18.38 | 1.15 | 15.68 | 17.48 | 1.11 |
| 1,024 | 28.86 | 31.39 | 1.09 | 28.06 | 29.92 | 1.07 |
| 2,048 | 57.30 | 62.05 | 1.08 | 56.64 | 61.22 | 1.08 |
| 4,096 | 110.76 | 119.77 | 1.08 | 110.03 | 119.44 | 1.09 |
| 8,192 | 226.45 ±0.6% | 239.19 ±1.2% | 1.06 | 217.86 ±2.5% | 233.40 ±2.5% | 1.07 |
| 16,384 | 433.44 ±2.7% | 460.22 ±2.3% | 1.06 | 424.70 ±1.9% | 458.71 ±1.5% | 1.08 |
| 65,536 | 1,796.51 ±2.0% | 1,904.88 ±2.5% | 1.06 | 1,706.36 ±1.8% | 1,865.80 ±1.6% | 1.09 |

The port also ran beside Rust's foldhash 0.2.0 `hash_bytes_long` through `bench/compare`'s Rust library: at 17 bytes 1.50 against 1.94, at 128 bytes 3.68 against 3.57, at 4,096 bytes 103.83 against 96.84 at default flags and 109.18 against 122.25 at `x86-64-v3`. So the port runs at foldhash's speed. Above 16 bytes, both std functions are calls out of line. `_rapidhash_long` also mixes the seed with a multiply that the inline path folds away for a constant seed.

At 16 bytes, a `Str`'s short path took 0.86 ns against `rapidhash`'s 0.99 at default flags, and 0.76 against 0.98 at `x86-64-v3`.

**Table B: `Map get`**, std's five figures of one run (one per contender pair), then the `HashMap foldhash (Rust)` figure of that run, default flags.

Identifiers, misses (`map_test::gets_10000_misses`), run in the order e25d0d90, foldhash's arrangement, the study's variant, twice:

| `lib` | Run 1: std | foldhash | Run 2: std | foldhash |
| --- | --- | --- | --- | --- |
| e25d0d90 (`rapidhash`) | 3.41 to 3.48 | 3.19 | 3.41 to 3.70 | 3.20 |
| foldhash's arrangement | 3.17 to 3.29 | 3.15 | 3.25 to 3.51 | 3.21 |
| the study's variant | 2.92 to 2.96 | 3.15 | 2.87 to 3.08 | 3.10 |

All four get rows, in a copy of `bench/compare` with this plan's medium-key benches, at 43cf6a95's code (the same as e25d0d90's). Each `lib` ran alone under the machine's lock, in the order e25d0d90, the plan without the last step, with `h ^ h >> 48`, with `h ^ h >> 32`, twice. Each cell is std's lowest to highest of the five pairs in the two runs:

| Row | e25d0d90 (`rapidhash`) | without the last step | `h ^ h >> 48` (the plan) | `h ^ h >> 32` |
| --- | --- | --- | --- | --- |
| `Map get, hit` | 6.94 to 7.09 | 6.09 to 6.35 | 6.26 to 6.49 | 6.47 to 6.86 |
| `Map get, miss` | 3.34 to 3.49 | 3.26 to 3.45 | 3.49 to 3.62 | 2.90 to 3.05 |
| `Map get, medium key, hit` | 9.48 to 9.79 | 8.50 to 8.60 | 8.69 to 8.92 | 8.27 to 8.49 |
| `Map get, medium key, miss` | 5.63 to 5.88 | 5.36 to 5.52 | 5.18 to 5.34 | 5.42 to 5.54 |

`HashMap foldhash (Rust)` took 6.8 to 7.3 ns a hit and 3.05 to 3.16 a miss in these runs. In an earlier session, the plan without the last step measured 2.84 to 2.94 ns a miss and 5.57 to 6.54 a hit, against e25d0d90's 3.32 to 3.43 and 6.28 to 7.09; its medium-key misses spread from 4.45 to 6.14. `h ^ h >> 32` has the same two instructions as `h ^ h >> 48` and measured faster on misses and slower on hits, so differences of this size come from code placement, not from the step.

**Table C: std's `Map<Str, uint32_t>` on numbered keys**, `prefix` + 4 decimal digits, 10,000 keys, in a project of its own: a get of each key in turn (hit), of the same keys with their first byte changed (miss), and 10,000 puts into an empty map (put, per map). The prefixes `ziio`, `qoedkymq`, `xhkpeqylxnmg` and `paschqbfxdtkfrkb` are the worst of 200 random ones for the plan without the last step at 8, 12, 16 and 20 bytes; `user_` is a usual one. Each `lib` ran alone under the lock.

| Prefix | e25d0d90: hit, miss, put | without the last step | `h ^ h >> 48` |
| --- | --- | --- | --- |
| `ziio` | 5.97, 3.50, 408 µs | 5.52, 4.77, 482 µs | 5.66, 3.16, 384 µs |
| `user_` | 6.00, 3.66, 393 µs | 5.38, 3.06, 399 µs | 5.58, 3.15, 392 µs |
| `qoedkymq` | 6.04, 3.56, 393 µs | 8.10, 6.33, 502 µs | 6.02, 3.18, 391 µs |
| `xhkpeqylxnmg` | 6.07, 3.55, 398 µs | 7.44, 4.89, 598 µs | 5.53, 3.19, 381 µs |
| `paschqbfxdtkfrkb` | 8.15, 5.45, 461 µs | 7.42, 5.50, 513 µs | 6.70, 4.27, 413 µs |

**Rust's hashbrown 0.16.1 with `foldhash::fast::FixedState`**, the same work on foldhash's own worst prefixes from the simulation (`dlrer`, `jecajbve`, `lrtvzdexpzju`, `uwhdufncrwvpnmbe`) and on `user_`. Keys hashed as stable Rust hashes a `&str` (a write, a `0xff` byte, and `finish`'s multiply) or through one `write` alone, nightly's `write_str`:

| Prefix | stable `str`: hit, miss, put a key | one `write`: hit, miss, put a key |
| --- | --- | --- |
| `user_` | 5.29, 2.96, 36.7 ns | 4.71, 2.93, 35.7 ns |
| `dlrer` | 5.36, 2.97, 37.1 ns | 4.91, 3.78, 36.9 ns |
| `uwhdufncrwvpnmbe` | 6.87, 4.78, 40.1 ns | 6.52, 5.80, 48.7 ns |
| `jecajbve` | 5.37, 3.14, 36.9 ns | 4.91, 3.18, 38.2 ns |

So foldhash's one-multiply path slows on its own bad prefixes in hashbrown too, by up to 27% on misses and 21% on puts, and the stable path, with its second multiply, does not.

The two arrangements of the short path differ by about 10% on misses. Disassembled, the two builds' `map_test__std_get` have 161 instructions each, the same ones apart from register names and the place of the `ror` and one `movabs`, and the bench's identifiers are never under 3 bytes, where the reads differ. So the 10% may come from code placement, not the function.[^placement]

---

## Addendum: Quality checks

Run with C copies of both paths and the vendored `rapidhash.h` (`bench/compare/source/third_party/`), seed 0. "Random" is a stand-in random function, the statistics' reference. The simulated `std::map` table has 16-slot groups chosen by the low bits, tags from the top 7 bits, triangular probing and a 7/8 load; "groups" is the groups probed per insert, 1.0 when every key lands in its home group, and "same tag" the slots met per insert whose tag equals the key's.

**Collisions.** No 64-bit collision in any set below.

**Text keys, 1,000,000 each unless given**, the plan's hash with the last step:

| Keys | Str hash: groups, same tag | `rapidhash` | random |
| --- | --- | --- | --- |
| every two-byte string, 65,536 | 1.0011, 0.0313 | 1.0010, 0.0312 | 1.0006, 0.0310 |
| `tests/std`'s identifiers, 20,000 | 1.0049, 0.0379 | 1.0050, 0.0404 | 1.0036, 0.0382 |
| `"ident_%06d"` | 1.0005, 0.0301 | – | 1.0006, 0.0298 |
| `"key_%012d"` | 1.0004, 0.0282 | – | 1.0005, 0.0300 |
| `"user_%011d"` | 1.0005, 0.0320 | – | 1.0005, 0.0298 |
| `"module::%08d"` | 1.0006, 0.0273 | – | 1.0005, 0.0298 |
| `"std::"` + n | 1.0005, 0.0295 | 1.0005, 0.0297 | 1.0005, 0.0297 |
| `"src/lib/std/"` + n | 1.0006, 0.0299 | 1.0005, 0.0302 | 1.0005, 0.0299 |
| n + `".cove"` | 1.0005, 0.0294 | 1.0005, 0.0297 | 1.0005, 0.0298 |
| n + `"_test"` | 1.0006, 0.0294 | 1.0005, 0.0298 | 1.0005, 0.0298 |
| `"a_long_shared_prefix_for_keys_"` + n | 1.0005, 0.0297 | 1.0005, 0.0298 | 1.0005, 0.0301 |
| 12 bytes of `'x'`, the last two taking all 65,536 values | 1.0008, 0.0201 | 1.0008, 0.0316 | 1.0008, 0.0310 |

Without the last step, the `'x'` set met 0.147 same-tag slots per insert, 4.7 times a random function's; the step moves those keys to other groups, though the tags are the same bits. The tags' spread over 128 values is near random, with one exception: `"std::"` + n gives a chi-squared of 274 on 127 degrees of freedom, about 1.7% off the mean count per tag, with no effect on the same-tag figure.

**Avalanche.** Flip one input bit, and count the (input bit, output bit) pairs, over the bits a map uses, whose flip probability is more than 0.1 away from one half:

| Bytes | 1 | 2 | 4 | 8 | 9 | 12 | 15 | 16 | 17 | 24 | 32 | 48 | 64 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Str hash | 33% | 37% | 59% | 33% | 20% | 7.4% | 0.8% | 0% | 23% | 0% | 0% | 0.1% | 0% |
| without the last step | 58% | 73% | 79% | 50% | 34% | 15% | 1.4% | 0% | 35% | 0% | 0% | 0.5% | 0% |
| `rapidhash` | 3.6% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% |

This is the avalanche failure foldhash's README states for its fast variant. The text-key table above does not show it.

**Keys that differ only in their last bytes.** Each set is one shared random prefix, then: the last two bytes taking all 65,536 values (8, 12, 16 and 20 bytes); the last three taking all 46,656 combinations of letters and digits (8, 12, 16, 20); or random letters, then 4 decimal digits, 10,000 keys (6, 8, 9, 12, 16, 20). 200 prefixes per set. Each cell gives, over the lengths, the largest share of prefixes whose set probed above 1.1 groups per insert, and the worst set's groups, in std's split (aligned groups from bits 4 up) and in hashbrown's (a 16-slot window starting at the low bits):

| Hash | Last two bytes: std, hashbrown | Last three letters or digits | Then 4 digits |
| --- | --- | --- | --- |
| without the last step | 4.5% 3.76, 4.0% 3.64 | 3.5% 1.43, 3.0% 1.32 | 3.0% 2.66, 2.5% 2.56 |
| foldhash's one `write` (its own constants) | 4.5% 5.61, 3.5% 5.39 | 5.5% 1.31, 3.0% 1.26 | 2.5% 1.43, 1.5% 1.41 |
| foldhash's stable `str` hash | 0% 1.00, 0% 1.00 | 0% 1.02, 0% 1.02 | 0% 1.01, 0% 1.01 |
| `rapidhash` | 0% 1.00, 0% 1.00 | 0% 1.02, 0% 1.02 | 0% 1.01, 0% 1.01 |
| group from bits 32 up (`rotr(h, 32)`) | 4.0% 10.0, 4.0% 9.97 | 3.5% 1.54, 2.0% 1.42 | 0.5% 1.12, 0% 1.08 |
| the length into the first operand too | 5.0% 3.05, 3.5% 2.49 | 4.5% 2.80, 3.0% 2.08 | 1.5% 1.77, 0.5% 1.57 |
| `h ^ h >> 32` | 1.0% 1.24, 1.0% 1.19 | 0.5% 1.18, 0.5% 1.17 | 0.5% 1.11, 0% 1.10 |
| `h ^ h >> 48`, the plan | 0% 1.07, 0% 1.05 | 0.5% 1.11, 0% 1.09 | 0% 1.07, 0% 1.06 |
| random | 0% 1.00, 0% 1.00 | 0% 1.02, 0% 1.01 | 0% 1.01, 0% 1.01 |

The C copies of foldhash's two paths gave foldhash 0.2.0's own outputs for nine keys of 0 to 35 bytes, checked against a Rust run. A random function's mean is 1.0008 groups for the 65,536-key sets, 1.018 for the letter sets and 1.005 for the digit sets, whose 10,000 keys fill a 16,384-slot table to 61%.

**Large tables.** A table of 1,000,000 keys takes its group from bits 4 to 20, past the 16 bits the last step changes. Random letters then 6 decimal digits, 1,000,000 keys, 50 prefixes at 10, 12, 16 and 20 bytes: with the last step, `h ^ h >> 32`, `rapidhash` and a random function, the worst set probed 1.002 groups per insert; without the step, 1.121 (std's split) and 1.099 (hashbrown's).

---

## Notes

[^no-boundary]: The user's decision assumed foldhash's long path stops beating `rapidhash` at some length, and asked for measurements at 256 to 4,096 bytes. `_fold_long` was faster at all of them, so the measurements went on to 8,192, 16,384 and 65,536 bytes, where it was still 6 to 9% faster at both flag sets. foldhash's six lanes of 96 bytes take one multiply per 16 bytes, as `rapidhash`'s seven lanes of 112 do, but `rapidhash` then adds its 112-byte tail steps and a final mix. A boundary at a power of two beyond 65,536 would be an untested guess with a cost: a compare and a second out-of-line path. The user decided on 2026-12-10 to have none, so the code has one long path.

[^variant]: The study (`bench-gaps-report.md`) measured this variant beside foldhash's arrangement, `folded_multiply(a ^ s, b ^ FOLD_HIGH)` with foldhash's reads under 4 bytes, and found it faster on misses ([Addendum: Measurements](#addendum-measurements), table B). The two are one multiply each. They differ in which operand takes the seed and in the reads under 4 bytes. On the quality checks neither is better: each has prefixes where the other spreads keys better ([Addendum: Quality checks](#addendum-quality-checks)).

[^seed]: foldhash's `FixedState::with_seed(s)` starts its accumulator at `s ^ ARBITRARY3`, a constant xor "such that with_seed(0) matches default" (`src/fast.rs`). `rapidhash` mixes its seed with a multiply, a constant when the seed is, as a map's 0 is. A mixing multiply here would be one more multiply for a seed that is not constant, and none of std's containers passes one.

[^last-step]: Options tried in the same simulation, 200 prefixes per length, std's split: taking the group from bits 32 and up (`rotr(h, 32)`), worst 10.0 groups per insert; mixing the length into the first operand as well, worst 3.05; `h ^ h >> 32`, worst 1.24; `h ^ h >> 48`, worst 1.11, and no worse than random on 1,000,000-key tables, whose groups take bits 16 to 20 too ([Addendum: Quality checks](#addendum-quality-checks)). `h ^ h >> 48` keeps the top 16 bits, so tags do not change. A second multiply, as `rapidhash` and stable Rust's `str` hash through foldhash have, also spreads such keys, but costs what the plan saves. A change in `std::map` to take the group from other bits would change every key type's map, and taking bits 32 and up measured worse. The identifier gets with `h ^ h >> 32` measured 6.47 to 6.86 ns a hit and 2.90 to 3.05 a miss, against 6.26 to 6.49 and 3.49 to 3.62 with `h ^ h >> 48`, in the same session: differences of the size code placement makes, so the timings do not choose between them and the spread does.

[^placement]: The study (`bench-gaps-report.md`, section "One caution first") saw a tight loop's figure move by up to 8% with nothing but its address in the binary changed. Neither variant was traced with perf here.

[^flooding]: A key whose first read equals `RAPID_MIX` zeroes the short path's product, so every such key of a length hashes alike; `rapidhash`'s last step has the same property for its own constant. With no secret seed, neither resists chosen keys, which is why `docs/std/hash.md` sends untrusted keys to `siphash13`.

---

## Implementation Notes

- **Base.** The branch starts at 7ec42ec2, on dd415738, not at 43cf6a95. Every line the plan cites in `lib/std/hash.cove` was as the plan gives it; `tests/std/source/hash_test.cove`'s lines were one later. The before-and-after timings take 7ec42ec2's `lib` as "before", not 43cf6a95's, since `lib/std/map.cove`'s walk and rehash changed between the two; the `Str` hash is the same in both.
- **Step 4's check.** `grep -n '2E2D7651B45F7946' tests/std/source/hash_test.cove` still finds one line: `rapidhash_gives_the_reference_outputs`' `hash::rapidhash("hello", 5, 0)`, which the plan keeps as it is (Expected Behaviour). The three `Str` tests no longer use the value. `strings_hash_their_bytes` also pins `"hello"` under seed 1, from Expected Behaviour's other cases.
- **The impl's doc comment** sits on its `hash` method, not above `impl Hash for Str`, as the multi-line `uint128_t` and `int128_t` impls have it; the plan's wording is unchanged.
- **The distribution test.** The `"qoedkymq"` set has the plan's group bound and no tag bound, since the plan gives none. With the short path's last step removed, the test failed on that set, several groups holding more than 12 keys (the plan gives 18 for the fullest), so it guards the step. The other sets' bounds are the plan's.
- **`bench/compare` within its budget.** The prototype's `gets_alike` looped over both key sets without indenting the loop's body. Indented, the loop counts 55 added lines against the budget of 45. So `gets_alike` calls a helper, `check_gets(medium)`, once per set, whose body is the old test's with `use_keys(medium)` and `use_keys(false)` added; its message names the set. The two medium benches call `compare_medium_gets(key_base, label)`, one line each. The counted lines are 43 added and 13 removed. `MEDIUM_MAX` is 51, as the plan gives it; the prototype had 52.
- **`docs/std/hash.md`'s cost.** The short path's cost reads "three XORs (four when the seed is not a constant) and a folded multiply", not "three XORs and one multiply": `seed ^ FOLD_LOW` folds away only for a constant seed, and the folded multiply's own XOR is counted in it, as `word`'s row counts it.
- **`ROADMAP.md`'s `std::map` row**, which the plan's Documentation Impact does not list, said rapidhash's path is inlined into every lookup; it now names the `Str` hash's path, foldhash's since 2026-12-10, and dates its figures at commit cf99b5bf, as `docs/rationale.md` does (audit round 1). Invariant: no document says a map's `Str` keys hash with rapidhash; the plan's step 9 grep and `grep -rn "rapidhash's path" README.md docs ROADMAP.md` find only dated figures.
- **`docs/std/README.md`** keeps "rapidhash for bytes" in its `std::hash` line, which stays true of `hash::rapidhash`; the plan does not list it.
- **Verification's timings** (2026-12-10, Ryzen 9 7900, release profile, default flags, each run alone under the machine's lock; "before" is 7ec42ec2's `lib`, run alternately with the branch's, twice each):
    - `cove test --bench --filter hash_test::` in a copy of `tests/std`: `Str hash 16 bytes` 0.55 to 0.56 ns against `rapidhash 16 bytes`' 0.76 to 0.79; `Str hash 64 bytes` 2.83.
    - `bench/compare`'s `map_test::gets_10000`, std's lowest to highest of the five pairs in the two runs. `Map get, hit`: 5.13 to 5.27 ns against 5.51 to 5.62. `Map get, miss`: 2.68 to 2.77 against 3.01 to 3.11. `Map get, medium key, hit`: 7.04 to 7.17 against 7.70 to 7.85. `Map get, medium key, miss`: 4.10 to 4.23 against 4.83 to 4.99. `HashMap foldhash (Rust)` took 5.69 to 5.88, 2.87 to 2.91, 7.53 to 7.93 and 4.19 to 4.35 in the same runs. `cove test --release --filter map_test::` passed, `gets_alike` on both key sets.
    - The numbered keys, 10,000 per prefix, hit, miss and 10,000 puts: `ziio` 5.20 to 5.24, 2.94 to 2.97 and 360 to 363 µs against 5.51 to 5.61, 3.25 to 3.26 and 370 to 371; `user_` 5.13 to 5.21, 3.00 to 3.03 and 365 to 374 against 5.48 to 5.49, 3.36 to 3.42 and 369 to 371; `qoedkymq` 5.32 to 5.35, 2.89 to 2.92 and 365 to 367 against 5.46 to 5.51, 3.27 to 3.29 and 366 to 381; `xhkpeqylxnmg` 5.14 to 5.20, 2.84 to 2.91 and 364 to 366 against 5.53 to 5.57, 3.29 and 365 to 367; `paschqbfxdtkfrkb` 6.15 to 6.21, 3.64 to 3.74 and 375 against 7.10 to 7.61, 4.70 to 4.75 and 392 to 394. Every figure is within 10% of before or below it.
- **Audit round 3 (final)** found the plan's wording copied where it is not exact: `_fold_long`'s doc comment said it returns the long path "as a `Str`'s hash returns it", though the impl applies the last xor-shift after it; the impl's doc comment left the xor-shift out; and `docs/std/hash.md`'s cost cell gave "a compare" for the short path's two to four. Each now says what the code does, and a test comment that read as if the pinned long values were taken before the last step now says they are after it. Invariant: a doc comment or cost cell names every step its code takes; these changes are text only, so the tests and `make test`'s earlier run (582 passed) stand, `hash_test` passing again after them. They were checked by re-reading the diff, with no fourth reviewer round, the audit's cap being three.
