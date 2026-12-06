# Map Lookup Speed — Implementation Plan

## Overview

`Map<Str, V>` lookups took 1.15 to 1.65 times as long as Rust's `HashMap` with foldhash, and `Map<uint64_t, V>` up to 1.18 times. This plan brings both level with Rust on hits and within 0.86 to 1.02 on misses ([Addendum: Measurements](#addendum-measurements), table C). One row gets slower: misses among 100 `uint64_t` keys, 1.70 ns from main's 1.59 ([Non-Goals](#non-goals)). It changes [lib/std/hash.cove](lib/std/hash.cove) and [lib/std/map.cove](lib/std/map.cove), and two lines of [lib/std/set.cove](lib/std/set.cove). `rapidhash` returns the same values, the table keeps its block, its 16-slot groups and its control bytes, and `Map` and `Set` keep every method.

The cause was found by timing and counting each part of a lookup alone, against hashbrown 0.17.1, the `HashMap` of Rust 1.97. It was not the hash's algorithm or the table's layout, but three things in how the code reaches the C compiler:

1. **`hash::rapidhash` is an ordinary call** ([lib/std/hash.cove:195](lib/std/hash.cove#L195)). Every `Str` key paid the call and a multiply that mixes the seed, though the seed is the constant 0 that clang folds away when it sees the body. Hashing 10,000 identifiers took 2.23 ns a key through the call and 1.29 ns inlined, where Rust's foldhash took 1.21. Link-time optimization did not inline it.
2. **The probe loop of `Table::find` has no branch weights** ([lib/std/map.cove:86](lib/std/map.cove#L86)). The key comparison calls `memcmp`, so the probe's state must survive a call. Without hints, clang saved that state to the stack before every lookup; hashbrown marks the comparison and the empty-slot test `likely`, and LLVM then saves it only when a tag matches. Clang also inlined `find` by its own choice only, and stopped inlining it in one measured variant.
3. **The probe counts groups, not slots** ([lib/std/map.cove:91-112](lib/std/map.cove#L91)). Each step turned the group's number into its first slot's, which cost a shift and a register the loop could not spare.

Together they made a miss at 10,000 string keys run 90 instructions against Rust's 61, and a hit 118 against 90. With this plan's prototype the figures are 65 and 98, and 40 and 46 on `uint64_t` keys, where Rust runs 40 and 42.

The fix: `rapidhash` is `inline` up to 16 bytes and calls an out-of-line `rapidhash_long` above; every call of `Table::find` is forced inline with `[[inline]]` (spec 7.5); `find` marks its two common branches likely with `__builtin_expect`, as hashbrown does; and the probe keeps the slot position of its group.

**Budget (hard):** 45 lines of code in `lib/std` (lines `git diff --numstat` adds that are not blank and not only a comment, brace-only lines included; a changed line counts once), 80 with comments and blank lines. The estimate, from the prototype's diff: `hash.cove` 17, `map.cove` 15, `set.cove` 2, and the renames of step 2, 3: 37. Tests under `tests/std/` and the documents are outside the budget.

---

## Architecture Decisions

### The earlier map and hash choices stay, as measured, and are no longer fixed

The user ruled on 2026-12-05 that the choices of 2026-11-26 (rapidhash for byte strings, Abseil's groups and control bytes, the layout, no seed) are not fixed: "As long as we have good and performant results for the operations, it's fine." This plan measured the alternatives and keeps each choice, because none was faster once the three causes were fixed:

- **rapidhash stays the `Str` hash.** Inlined, it hashed as fast as foldhash's string hash (1.29 against 1.28 ns a key, both in Cove), and passes SMHasher, which foldhash's fast variant does not.[^foldhash-quality]
- **The layout stays:** one block, the slots and then the control bytes, a slot holding key and value. At 1,000,000 keys the remaining gaps followed the instructions per lookup, not the layout.[^layout]
- **The group stays** 16 control bytes in an SSE2 register, matched by one compare and one movemask, hashbrown's two instructions.

Step 6 records the ruling and these choices in `.agents/ssot/maps.md` and `hashing.md`.

### `rapidhash` is inline up to 16 bytes, its longer path a call

`rapidhash` becomes an exported `inline` function holding the path up to 16 bytes, and calls a new exported function `rapidhash_long` for longer input.[^rapid-split] The precedents are foldhash's own split (`hash_bytes_short` inline, `hash_bytes_long` `#[cold] #[inline(never)]`) and, in std, `String::append`, whose growth is the out-of-line `append_growing` ([.agents/ssot/strings.md](.agents/ssot/strings.md)). The outputs do not change: the reference vectors of [tests/std/source/hash_test.cove:132](tests/std/source/hash_test.cove#L132) pass unchanged.

An exported `inline` function's header copy may use no `static` name of its module (spec 7.5). The short path's helpers therefore become exported, each marked internal in its doc comment, as `std::map` exports `Table`, `NOT_FOUND` and `TAG_SHIFT` ([lib/std/map.cove:19-30](lib/std/map.cove#L19)):

| Helper | Now | After |
| --- | --- | --- |
| `read32`, `read64` | `static inline` | exported `inline`, internal |
| `finish` | `static inline`, reads `SECRETS[1]` and `SECRETS[7]` | exported `inline`, internal, renamed `rapid_finish`, reads `FOLD_HIGH` and `RAPID_LAST` |
| rapidhash's third and eighth secrets | `SECRETS[2]`, `SECRETS[7]` | also the enumerators `RAPID_MIX` and `RAPID_LAST`, internal, which `SECRETS` names in its initializer |

`SECRETS`, `TAIL_SECRETS`, `mix_blocks` and `long_input` stay `static`: only `rapidhash_long` uses them, and it has no header copy.

### Every call of `Table::find` is forced inline

The five calls of `Table::find`, in `Table::insert`, `Map::get`, `Map::remove`, `Set::contains` and `Set::remove`, become `[[inline]]` statements (spec 7.5). `find` stays `inline` for any other caller, and the methods stay hints at the user's call site, so the user's code still decides where `get` goes. This is std's first `[[inline]]`; it follows the decided split of [.agents/ssot/inlining.md](.agents/ssot/inlining.md): `inline` is a hint, and forcing belongs at the call site.[^force-find]

In a generic body `[[inline]]` leaves a bound's methods alone (spec 7.5). So `key.hash(0)` in the same statement stays a call of `K`'s impl, which is `inline` for every std key type, and the statement still holds `find`, a Cove call it can inline.

### `find` tells the compiler which branches are likely, as hashbrown does

In `Table::find`, the key comparison and the empty-slot test are wrapped in `__builtin_expect(…, 1)`: a slot whose tag matches usually holds the key, and a group usually holds an empty slot. hashbrown's `find_inner` marks the same two branches `likely`.[^hashbrown-likely] The precedent in std is `String`'s heap test ([lib/std/string.cove:233](lib/std/string.cove#L233)). A wrong hint costs only a slower rare path.

### The probe keeps the slot position of its group

`free_slot` and `find` keep `base`, the first slot of the group they look at, in place of the group's number. The mask is `cap - group::WIDTH`, whose low bits are clear because `cap` is a power of two at least `WIDTH`, so `hash & mask` is a multiple of `WIDTH`, and each step adds `WIDTH` more than the last. The triangular sequence over groups stays the same; the hash bits that choose the first group move up by 4 bits on x86-64 (3 elsewhere), which `Hash`'s contract of well-mixed low bits covers. hashbrown keeps a slot position too (`ProbeSeq::pos`).[^slot-positions]

With `cap` 64 and `WIDTH` 16 (mask now 48, before 3):

| `hash` | first group before (`hash & 3`) | first slot after (`hash & 48`) | groups visited after |
| --- | --- | --- | --- |
| `0x35` (53) | group 1, slot 16 | slot 48, group 3 | 3, 0, 2, 1 |
| `0x0F` (15) | group 3, slot 48 | slot 0, group 0 | 0, 1, 3, 2 |
| `0x20` (32) | group 0, slot 0 | slot 32, group 2 | 2, 3, 1, 0 |

The test key `Homed` of [tests/std/source/map_test.cove:91-98](tests/std/source/map_test.cove#L91), which puts keys 0 to `WIDTH - 1` in group 0 by hashing `n / WIDTH`, hashes `n` instead, so its keys keep their groups.

### Not adopted: an inline compare for short keys

`Str`'s equality stays its length, then `memcmp`. A comparison by two overlapping loads up to 16 bytes, as rapidhash reads them, made hits 3% faster and misses 4% slower at 10,000 keys, and grew `find` until clang stopped inlining it.[^short-compare]

---

## Public API

`std::hash` gains internal names and `rapidhash` becomes `inline`; no public signature or result changes.

```cove
// lib/std/hash.cove
enum : uint64_t {
    FOLD_LOW = 0x2D358DCCAA6C78A5,
    FOLD_HIGH = 0x8BB84B93962EACC9,
    RAPID_MIX = 0x4B33A62ED433D4A3,     // internal
    RAPID_LAST = 0xAAAAAAAAAAAAAAAA,    // internal
};

inline uint64_t read32(const unsigned char *p);                                  // internal
inline uint64_t read64(const unsigned char *p);                                  // internal
inline uint64_t rapid_finish(uint64_t a, uint64_t b, uint64_t seed, size_t i);   // internal
uint64_t rapidhash_long(const void *data, size_t size, uint64_t seed);           // internal; size above 16
inline uint64_t rapidhash(const void *data, size_t size, uint64_t seed);         // was not inline
```

---

## Implementation

`rapidhash_long` and `rapidhash`, replacing [lib/std/hash.cove:191-221](lib/std/hash.cove#L191). `long_input` stays above them, and `rapidhash_long` comes before `rapidhash`, whose header copy calls it:

```cove
/** rapidhash of more than 16 bytes at `data` under `seed`, as `rapidhash` returns it. Internal to rapidhash. */
uint64_t rapidhash_long(const void *data, size_t size, uint64_t seed) {
    return long_input(data, size, seed ^ folded_multiply(seed ^ RAPID_MIX, FOLD_HIGH));
}

/**
 * (rapidhash's doc comment as it is, then:) Up to 16 bytes it is inline; longer input calls `rapidhash_long`.
 */
inline uint64_t rapidhash(const void *data, size_t size, uint64_t seed) {
    if (size > 16) {
        return rapidhash_long(data, size, seed);
    }

    const unsigned char *p = data;
    seed ^= folded_multiply(seed ^ RAPID_MIX, FOLD_HIGH);    // a constant when the seed is, as a map's 0

    // (the existing lines from "Up to 16 bytes" on, unchanged, ending in:)
    return rapid_finish(a, b, seed, size);
}
```

`Table::find` after the change; `free_slot` takes the same `mask`, `base` and `step`:

```cove
    inline size_t find<K: hash::Hash + ops::Eq>(const K *key, uint64_t hash, size_t size) const {
        if (self.cap == 0) {
            return NOT_FOUND;
        }

        size_t mask = self.cap - group::WIDTH;    // the first slots of groups: cap is a power of two, at least WIDTH
        uint8_t tag = (uint8_t)(hash >> TAG_SHIFT);
        size_t base = hash & mask;

        // Triangular steps of 1, 2, 3 and so on groups visit every group of a power-of-two count.
        for (size_t step = group::WIDTH;; step += group::WIDTH) {
            group::Group bytes = group::load(self.ctrl + base);

            for (uint64_t m = group::match(bytes, tag); m != 0; m &= m - 1) {
                size_t i = base + group::lowest(m);

                // K's ops::Eq, usually true for a matching tag, as hashbrown marks it; the key is first in a slot.
                if (__builtin_expect(*(const K *)(const void *)(self.slots + i * size) == *key, 1)) {
                    return i;
                }
            }

            if (__builtin_expect(group::match_empty(bytes) != 0, 1)) {    // usual: the probe ends in this group
                return NOT_FOUND;
            }

            base = (base + step) & mask;
        }
    }
```

The forced calls, the same shape at all five sites:

```cove
        [[inline]] size_t i = self._table.find<K>(&key, key.hash(0), sizeof(Entry<K, V>));    // Map::get
```

```cove
    inline bool contains(K key) const {
        [[inline]] return self._table.find<K>(&key, key.hash(0), sizeof(K)) != NOT_FOUND;
    }
```

---

## Ordered Implementation Steps

1. **`lib/std/hash.cove`, constants.** Add `RAPID_MIX` and `RAPID_LAST` to the enum at [line 30](lib/std/hash.cove#L30), each with an end-of-line comment that says it is internal and which secret it is. In `SECRETS` ([line 142](lib/std/hash.cove#L142)) write `RAPID_MIX` and `RAPID_LAST` in place of the third and eighth literals. Update the comment above the enum ([lines 27-28](lib/std/hash.cove#L27)): enumerators, since the header copies of `word`, the 128-bit impls and `rapidhash` may not use a static. Check: `grep -c '0x4B33A62ED433D4A3\|0xAAAAAAAAAAAAAAAA' lib/std/hash.cove` prints 2.
2. **`lib/std/hash.cove`, helpers.** Drop `static` from `read32` and `read64` ([lines 114-120](lib/std/hash.cove#L114)) and add "Internal to rapidhash and siphash13." to their doc comments. Rename `finish` ([line 151](lib/std/hash.cove#L151)) to `rapid_finish`, drop `static`, make it read `FOLD_HIGH` and `RAPID_LAST` for `SECRETS[1]` and `SECRETS[7]`, and add "Internal to rapidhash." to its doc comment; rename its call in `long_input` ([line 188](lib/std/hash.cove#L188)). Check: `grep -n 'finish(' lib/std/hash.cove` shows only `rapid_finish`.
3. **`lib/std/hash.cove`, the split.** Replace `rapidhash` ([lines 191-221](lib/std/hash.cove#L191)) with `rapidhash_long` and the `inline` `rapidhash` of [Implementation](#implementation). In the module comment ([line 10](lib/std/hash.cove#L10)), say that `rapidhash` is `inline` up to 16 bytes. Check: in a copy of `tests/std`, `cove test --filter hash_test` passes 10 of 10.
4. **`lib/std/map.cove`.** Rewrite `free_slot` ([lines 66-80](lib/std/map.cove#L66)) and `find` ([lines 86-114](lib/std/map.cove#L86)) as [Implementation](#implementation) shows: `mask = self.cap - group::WIDTH`, `base`, `step` counted in slots, and the two `__builtin_expect` wrappers in `find`. Add to `find`'s doc comment: "Its callers force it inline." Mark the `find` calls in `Table::insert` ([line 123](lib/std/map.cove#L123)), `Map::get` ([line 255](lib/std/map.cove#L255)) and `Map::remove` ([line 305](lib/std/map.cove#L305)) `[[inline]]`. Check: `grep -c '\[\[inline\]\]' lib/std/map.cove` prints 3 and `grep -n 'group::WIDTH - 1\|g \* group' lib/std/map.cove` prints nothing.
5. **`tests/std/source/map_test.cove` and `lib/std/set.cove`.** `Homed`'s hash ([map_test.cove:91-98](tests/std/source/map_test.cove#L91)) returns `(uint64_t)self.n`, and its doc comment says why: a group's first slot is the hash's low bits rounded down to a multiple of `group::WIDTH`, so keys 0 to `WIDTH - 1` share group 0. Mark the `find` calls in `Set::contains` ([set.cove:35](lib/std/set.cove#L35)) and `Set::remove` ([set.cove:53](lib/std/set.cove#L53)) `[[inline]]`, `contains` as a block. Check: `cove test --filter map_test` passes 18 of 18 and `--filter set_test` 5 of 5.
6. **Records.** In [.agents/ssot/maps.md](.agents/ssot/maps.md), add to Decisions the user's ruling of 2026-12-05 (the earlier map and hash choices are not fixed; good, fast results decide). In its Plan choices, replace "the first group from its low bits" with "the first group's first slot from its low bits, a multiple of the group width", and add this plan's choices: `find` forced inline at its five calls, `__builtin_expect` on its comparison and empty test as hashbrown's `likely`, the layout, groups and control bytes kept on this plan's measurements, no inline short-key compare. In [.agents/ssot/hashing.md](.agents/ssot/hashing.md), add the same ruling to Decisions, and to Plan choices: rapidhash `inline` up to 16 bytes with `rapidhash_long` out of line, superseding plan `std-hash`'s ordinary function; `read32`, `read64`, `rapid_finish`, `RAPID_MIX` and `RAPID_LAST` exported as internal for its header copy; rapidhash kept over foldhash's string hash, with the quality reason. Check: `grep -n '2026-12-05' .agents/ssot/maps.md .agents/ssot/hashing.md` shows the ruling in both.
7. **Benchmark.** In `tests/std/source/map_test.cove`, after `looks_up_10000_identifiers` ([line 690](tests/std/source/map_test.cove#L690)), add `[[bench]] void looks_up_10000_integers()`: a `Map<uint64_t, uint64_t>` holding the first 10,000 numbers of a xorshift64 generator (shifts 13, 7 and 17, state `88172645463325252`, as [Addendum: Measurements](#addendum-measurements) used), compared as `get, 10000 integer hits` against `get, 10000 integer misses`, the misses the generator's next 10,000 numbers, the loop shaped as the identifiers' benchmark. Check: `cove test --bench --filter looks_up_10000` in a copy of `tests/std` prints both comparisons.
8. **Documents.** As [Documentation Impact](#documentation-impact) lists. Check: `make docs` passes with `--strict` when the venv exists.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/hash.cove` |
| Modify | `lib/std/map.cove` |
| Modify | `lib/std/set.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `docs/std/hash.md` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/set.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/hashing.md` |

---

## Expected Behaviour

- `hash::rapidhash` returns the reference values for every length the existing test covers, 0 to 1,000 bytes, under seed 0 and `0x0123456789ABCDEF`, and `"hello"` hashes to `0x2E2D7651B45F7946` through `Str` and `String` (unit, existing tests).
- Every existing map and set test passes, with `Homed` hashing `n`: the collision, deletion, rebuild and same-capacity tests among them (unit). The prototype passed all 191 tests of `tests/std` in debug.
- A probe from `hash` 53 in a 64-slot table looks at groups 3, 0, 2, 1 in that order, as the table in the decision shows (follows from the existing deletion test with `Homed`, which needs each key in its own group).
- `cove emit` of a module calling `m.get(k)` on a `Map<Str, int>`: `get`'s copy calls `std__map__Table__find__std__string__Str__always_inline__`, and the only rapidhash call left in it is `std__hash__rapidhash_long` (manual: read the emitted C).
- `looks_up_10000_identifiers` on this machine: hits about 6.1 ns and misses about 3.3 ns, from 6.6 and 4.3 ns on main (manual, `cove test --bench`; its loop's `%` takes a share of each figure, and figures move a few percent between runs).
- Lookups against Rust and Abseil as table C of [Addendum: Measurements](#addendum-measurements) gives (manual; the harness was a scratch prototype).

---

## Verification

- In a copy of `tests/std`: `cove test` in debug, `--release` and `--release --cflag -UNDEBUG`, one at a time under the guard, each passing as many tests as before.
- `cove test --bench --filter looks_up_10000` in that copy, on main and on the branch: the identifiers' hits and misses faster as [Expected Behaviour](#expected-behaviour) gives; the integers' hits not slower than main's.
- `cove emit` of a small project with a `Map<Str, int>` lookup: the emitted C as [Expected Behaviour](#expected-behaviour) describes.
- `make test` only through the guarded wrapper: everything passes, `tests/project/test_vscode.sh` among them, whose doc-comment check needs the new names' doc comments.
- `make docs` builds with `--strict` when the venv exists.
- Size, against the budget (after committing):

    ```sh
    git diff --numstat main -- lib/std | awk '{ s += $1 } END { print s " lines added (budget 80)" }'
    git diff main -- lib/std | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'   # budget 45
    ```

---

## Documentation Impact

- `docs/std/hash.md`: [lines 56-57](docs/std/hash.md#L56) say `rapidhash` is an ordinary function; it becomes `inline` up to 16 bytes and a call of `rapidhash_long` above. The `rapidhash` cost row ([line 67](docs/std/hash.md#L67)) becomes: "inline up to 16 bytes: two multiplies when the seed is a constant, as a map's is, else three, and two loads, or three byte loads under 4 bytes; above 16 bytes a call, and one more multiply per 16 bytes". The names table ([lines 49-54](docs/std/hash.md#L49)) gets one row: `read32`, `read64`, `rapid_finish`, `rapidhash_long`, `RAPID_MIX`, `RAPID_LAST`, internal: rapidhash's helpers, exported because its inline copy calls them (spec 7.5).
- `docs/std/map.md`: the sentence at [lines 111-113](docs/std/map.md#L111) ("`get`, `insert` and `put` are written `inline`, a hint") adds that each forces the table's probe inline. "How it works" ([line 175](docs/std/map.md#L175)): "the low bits of the hash pick the key's first group" becomes "the hash's low bits, rounded down to a multiple of the group's width, give the first slot of the key's first group".
- `docs/std/set.md`: the same sentence about `inline` at [line 60](docs/std/set.md#L60).
- `docs/rationale.md`: the standard library's Cost paragraph ([line 1410](docs/rationale.md#L1410)) says "`rapidhash` a call with three multiplies up to 16 bytes"; it becomes "`rapidhash` inline with two multiplies up to 16 bytes under a constant seed, a call above". In the Why paragraph ([line 1408](docs/rationale.md#L1408)), after the sentence on `std::map`'s layout, one sentence with table C's 10,000-identifier figures against hashbrown with foldhash and against Abseil, naming the machine and the date.
- No spec, tour, from-c or README change: no language rule and no public std name changes.

---

## Potential Challenges

- **Rows at 1,000,000 keys move between runs** by up to 10%, with memory placement: judge the change by the 10,000-key rows and the instruction counts of table B.
- **`[[inline]]` in a generic body.** If the checker reports that a statement calls no Cove function it can inline, the call lacks its explicit type arguments: write `self._table.find<K>(…)` as the prototype did.
- **Order in `hash.cove`.** `rapidhash`'s header copy calls `rapidhash_long`, `rapid_finish`, `read32` and `read64`: all exported, and defined above `rapidhash`.
- **Doc comments.** `tests/project/test_vscode.sh` needs one on each exported name and enumerator; an enumerator's end-of-line comment is its doc comment, as `FOLD_LOW`'s.

---

## Critical Files

- [lib/std/hash.cove](lib/std/hash.cove): `rapidhash` and its helpers.
- [lib/std/map.cove](lib/std/map.cove): `Table::find`, `free_slot` and the callers; its exported internal names are the precedent for `std::hash`'s.
- [lib/std/set.cove](lib/std/set.cove): the two other callers.
- [lib/std/string.cove](lib/std/string.cove): `__builtin_expect` and the out-of-line `append_growing`, the precedents.
- [docs/spec.md](docs/spec.md) section 7.5: `inline`, `[[inline]]`, and what a header copy may use.
- [tests/std/source/map_test.cove](tests/std/source/map_test.cove): `Homed` and the deletion tests that depend on its groups.
- [.agents/ssot/maps.md](.agents/ssot/maps.md), [.agents/ssot/hashing.md](.agents/ssot/hashing.md), [.agents/ssot/inlining.md](.agents/ssot/inlining.md).
- hashbrown 0.17.1's `find_inner` and `ProbeSeq`, `src/raw.rs` lines 75-92 and 2008-2045, in `~/.cargo/registry/src/index.crates.io-1949cf8c6b5b557f/hashbrown-0.17.1/`.

---

## Non-Goals

- **A faster hash than rapidhash for `Str`.** foldhash's string hash measured no faster once rapidhash was inline, and a one-multiply hash, faster by 0.26 ns a key, has no quality tests behind it.[^foldhash-quality]
- **A seed, heterogeneous lookup, a new layout or new control bytes.** Nothing measured asks for them; the ruling of 2026-12-05 allows them later if numbers do.
- **Prefetching.** Neither hashbrown's lookups nor std's prefetch.
- **The misses at 100 keys,** where Rust takes 0.86 times std's time on both key types after this plan (table C). Every probe there ends in its first group and nothing misses a branch, so the time follows the code around the probe: std runs 73.2 instructions a `Str` miss to Rust's 61.8, and 44.9 a `uint64_t` miss to 41.5 (table E). The hash explains little of it: foldhash's hash in place of inline rapidhash saves 3.3 instructions a `Str` miss (table B). The `uint64_t` misses at 100 keys are the one row this plan makes slower, 1.70 ns from main's 1.59, with fewer instructions (44.9 from 46.6) and more cycles (8.26 from 7.67); at 10,000 keys the same misses moved from 1.48 to 1.52 ns and at 1,000,000 they fell from 7.15 to 6.38. Finding the cycles would take a study of the loop's schedule, which this plan leaves to a later one.
- **The benchmark comparisons project** of `plans/std-benchmark-comparisons.md`: this plan's harness was a scratch prototype and is not committed.

---

## Addendum: Measurements

**Setup.** One machine: AMD Ryzen 9 7900 (Zen 4), 15 GB, WSL2 on Linux 6.18.58.1, every run under the shared lock so it ran alone, 2026-12-05.

- **std:** main's release `cove` (`lib/std` as at `e56616d2`), `cove test --bench`: the release profile, clang 20.1.2 `-O2` with link-time optimization, no asserts. The prototypes were copies of `lib/std` with this plan's changes, reached through `COVE_HOME`.
- **Rust:** rustc 1.97.1, whose `std::collections::HashMap` is hashbrown 0.17.1 (`library/Cargo.lock` of rust-src), with `foldhash::fast::FixedState` of foldhash 0.2.0; opt-level 3, fat LTO, one codegen unit, `panic = "abort"`, a static library.
- **Abseil:** `absl::flat_hash_map` with its default hash, Ubuntu's `libabsl-dev` 20220623.1, its shared libraries, the caller compiled by clang++ 20 `-O2 -DNDEBUG`.
- **Keys:** 2,000,000 identifiers of 2 to 11 random letters followed by the index in base 36, 3 to 15 bytes, as `tests/std`'s map benchmark makes them, and 2,000,000 numbers of xorshift64 (shifts 13, 7, 17; state `88172645463325252`). A map of `N` keys holds the first `N`; its misses are `N` keys from the second million. Values are `uint32_t` for identifiers and `uint64_t` for numbers.
- **Loops:** each contender is one C-ABI function that runs `n` lookups over the same key arrays (Rust and Abseil copy the views into arrays of their own), as nested loops over the keys with no wrap-around test, and passes each result to a `keep` that does what `std::bench::keep` does: a store to a `volatile` pointer and a signal fence.[^harness] std::bench times them in pairs, interleaved, 21 samples of at least 10 ms, and prints the median and half the interquartile range. std's map is built after Rust's and Abseil's.
- **Counts:** perf 6.8's `perf stat` of user-space cycles, instructions and branch misses, of one loop alone running 20,000,000 lookups, minus the same process running none, divided by 20,000,000.

**A. Hashing 10,000 identifiers alone,** ns a key (std::bench pairs; the second figure of each row is its pair's contender):

| Hash | ns | Rust foldhash in the same pair |
| --- | --- | --- |
| `Str::hash`, main (`rapidhash` called) | 2.28 | 1.23 |
| rapidhash inlined, same outputs | 1.29 | 1.21 |
| foldhash's fast string hash ported to Cove, same outputs as Rust's | 1.28 | 1.20 |
| one folded multiply of the first and last 8 bytes, untested quality | 1.03 | 1.30 |
| Abseil's `absl::Hash<std::string_view>` | 4.10 | std 2.23 |

**B. Instructions and cycles per lookup at 10,000 keys,** one loop alone (cycles move a few percent between runs; instructions do not):

| Variant | `Str` hit | `Str` miss | `uint64_t` hit | `uint64_t` miss |
| --- | --- | --- | --- | --- |
| main | 118.1 / 28.7 | 90.3 / 19.7 | 49.4 / 10.5 | 42.6 / 7.2 |
| rapidhash inlined, nothing else | 103.1 / 25.1 | 75.3 / 14.8 | — | — |
| foldhash's hash, nothing else | 99.5 / 25.7 | 72.0 / 14.9 | — | — |
| rapidhash inlined, `find` forced, hints | 104.3 / 31.7 | 68.0 / 13.9 | 50.4 / 10.2 | 43.6 / 7.8 |
| that and slot positions: this plan | 98.4 / 28.8 | 65.1 / 13.0 | 46.4 / 11.7 | 39.6 / 7.7 |
| Rust, hashbrown with foldhash | 90.1 / 26.2 | 61.2 / 12.7 | 42.1 / 10.4 | 40.4 / 7.0 |

Branch misses stayed under 0.25 per lookup in every row: every key array is read in the same order each pass, and the predictor learns it.[^order]

**C. Lookups against Rust and Abseil,** ns per lookup, std::bench medians. A ratio is the contender's time divided by std's in the same pair, so below 1 means the contender is faster; in parentheses, main's ratio.

| Keys | Lookups | std main | std, this plan | Rust foldhash | ratio (main) | Abseil | ratio (main) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 100 `Str` | hits | 5.20 | 4.63 | 4.49 | 0.969 (0.868) | 8.16 | 1.77 (1.56) |
| 100 `Str` | misses | 3.96 | 2.78 | 2.39 | 0.86 (0.611) | 6.02 | 2.18 (1.53) |
| 10,000 `Str` | hits | 6.15 | 5.20 | 5.27 | 1.01 (0.857) | 10.49 | 2.07 (1.69) |
| 10,000 `Str` | misses | 4.14 | 2.63 | 2.55 | 0.971 (0.628) | 6.62 | 2.52 (1.66) |
| 1,000,000 `Str` | hits | 47.58 | 42.70 | 42.09 | 0.986 (0.866) | 71.77 | 1.73 (1.42) |
| 1,000,000 `Str` | misses | 15.06 | 11.56 | 11.85 | 1.02 (0.869) | 20.07 | 1.66 (1.35) |
| 100 `uint64_t` | hits | 1.98 | 1.78 | 1.87 | 1.05 (0.94) | 2.28 | 1.28 (1.18) |
| 100 `uint64_t` | misses | 1.59 | 1.70 | 1.46 | 0.857 (0.924) | 1.59 | 0.944 (1.08) |
| 10,000 `uint64_t` | hits | 2.12 | 1.99 | 2.07 | 1.04 (0.988) | 2.45 | 1.26 (1.16) |
| 10,000 `uint64_t` | misses | 1.48 | 1.52 | 1.47 | 0.967 (0.992) | 1.61 | 1.03 (1.06) |
| 1,000,000 `uint64_t` | hits | 23.54 | 20.85 | 20.59 | 0.988 (0.85) | 23.50 | 1.12 (1.10) |
| 1,000,000 `uint64_t` | misses | 5.95 | 6.38 | 7.15 | 1.12 (1.27) | 7.52 | 1.06 (1.30) |

The "std" columns are from the Rust pair; the Abseil pair's own std figure differs by up to 4%, except at 1,000,000 keys, up to 15%. Two more runs of the 1,000,000-key `uint64_t` rows with this plan gave Rust 1.05 and 1.05 on hits and 1.09 and 1.08 on misses, and Abseil 1.12 and 1.30, 1.39 and 0.903.

**D. `tests/std`'s own benchmark,** `looks_up_10000_identifiers`, whose loop takes `i % IDENTIFIERS` each lookup: main 6.60 ns hits ±1.3%, 4.26 ns misses ±1.3%; this plan 6.08 ns ±10.3% and 3.26 ns ±2.4%.

**E. Instructions and cycles per lookup at 100 keys,** one loop alone, as table B:

| Variant | `Str` hit | `Str` miss | `uint64_t` hit | `uint64_t` miss |
| --- | --- | --- | --- | --- |
| main | 119.2 / 24.6 | 93.1 / 19.0 | 50.3 / 9.8 | 46.6 / 7.7 |
| this plan | 100.1 / 22.6 | 73.2 / 13.1 | 46.3 / 8.5 | 44.9 / 8.3 |
| Rust, hashbrown with foldhash | 90.4 / 21.6 | 61.8 / 11.5 | 42.1 / 9.2 | 41.5 / 7.0 |

**F. What was ruled out.**

- *The hash computed twice:* `get` and `insert` hash once and pass the hash on ([lib/std/map.cove:122](lib/std/map.cove#L122), [255](lib/std/map.cove#L255)).
- *The tag and the first position:* the top 7 bits and the low bits, as hashbrown's `Tag::full` and `h1`.
- *The group match:* the same `pcmpeqb` and `pmovmskb` as hashbrown's; std's empty test compares with a constant in memory where hashbrown's makes all-ones in a register, one instruction that no row needed.
- *The key comparison:* length, then `bcmp`, in both; Rust calls `bcmp` through the GOT, std through the PLT.
- *Prefetching:* neither does it.
- *The layout,* at 1,000,000 keys: main's `uint64_t` hits took Rust 0.81 times std's time with std's map allocated first, and 0.964 and 0.85 in two runs with it allocated last; this plan's three runs gave 0.988, 1.05 and 1.05.

The harness, the copies of std and the counts were in the session's scratch directory, `plan-std-map-speed-work`, and are not kept.

---

## Notes

[^foldhash-quality]: foldhash 0.2.0's README, section Quality: its fast variant, the one Rust's `foldhash::fast` and this comparison use, "has measurable biases", and SMHasher3 tells it from an ideal hash, failing avalanche; its quality variant, one more folded multiply, passes SMHasher3. rapidhash V3 passes SMHasher, and std's port matches the reference's outputs. In std's map at 10,000 keys, foldhash's hash ran 99.7 instructions a hit and 64.7 a miss against inlined rapidhash's 104.3 and 68.0, in the variant with `find` forced and hinted but positions still in groups, about 0.1 ns. The one-multiply hash of table A was a probe of how cheap a hash can be, with no quality test behind it.

[^layout]: At 1,000,000 `uint64_t` keys every lookup misses the caches twice, once for the control bytes and once for the slot, in both layouts, so throughput depends on how many lookups the processor keeps in flight. The reorder buffer holds a fixed number of instructions, so fewer instructions per lookup means more lookups in flight. Main ran 49 instructions a hit, as Abseil's lookup does, and Rust 42: Rust took 0.81 to 0.96 times main's time and Abseil about the same as main. This plan's 46 instructions brought Rust to 0.99 to 1.05. The order in which the three maps were allocated moved the rows by up to 15% between runs (table E).

[^rapid-split]: Plan `std-hash` made `rapidhash` an ordinary function to keep about 50 lines of code out of every importer's header copy, reckoning the call at about a nanosecond and expecting link-time optimization to inline it where it counts (`plans/implemented/std-hash.md`, footnote `rapid-not-inline`). The release build's lookup loop still called `std__hash__rapidhash` after link-time optimization, and the call cost 0.99 ns of a 2.28 ns hash (table A), with the loop's registers saved around it. Splitting keeps the long path, the loops of 112-byte blocks and 16-byte steps, out of line, so a header copy holds about 20 lines. Inlining all of `rapidhash` with `[[inline]]` at `Str::hash` was not chosen: it would copy the long path into every lookup.

[^force-find]: In a variant whose key comparison was written inline (the decision "Not adopted"), clang compiled `get`'s loop as a call of `std__map__Table__find__kv__XStr`, so a key type's comparison decided whether the probe was inlined at all. `[[inline]]` makes the probe part of every lookup for every key type. A method a user calls in many places may still be left out of line by clang; that call costs a few cycles and no saved probe state.

[^hashbrown-likely]: hashbrown 0.17.1, `src/raw.rs`: `if likely(eq(index))` at line 2034 and `if likely(group.match_empty().any_bit_set())` at line 2039, inside `find_inner` (line 2008). Without the hints, clang placed the stores that save the probe's mask, step, group and tag vector, live across the `memcmp` call, before the first group of every lookup, and the loads that restore them after; x86-64's calling convention saves no vector register across a call, so the tag vector and the group always spill. With them, as in Rust's code, the stores move into the branch taken when a tag matches. At 10,000 string keys this took a miss from 81 to 72 instructions in an early variant (before the loops of the harness were made fair, so not comparable with table B).

[^slot-positions]: With positions in slots, the loop keeps one position where it kept a group number and the first slot computed from it, and one register more is free. At 10,000 keys it saved 5.9 instructions a `Str` hit, 2.9 a `Str` miss and 4.0 a `uint64_t` hit or miss (table B), the last now below Rust's 40.4. hashbrown goes further, starting a group at any slot with an unaligned load and mirroring the first group's control bytes after the last; that needs every control byte store done twice near the end and was not tried.

[^short-compare]: The variant compared up to 16 bytes as rapidhash reads them, two overlapping 8-byte or 4-byte loads or three bytes, and called `memcmp` above. At 10,000 keys, with `find` forced and hinted: hits 91.7 instructions and 25.5 cycles against 104.3 and 26.3 with `memcmp`, misses 69.1 and 14.2 against 68.0 and 13.7. Rust calls `bcmp` as std does.

[^harness]: The first prototype, `plans/std-benchmark-comparisons.md`'s, wrapped its key index with `i % count`, a division in every lookup of every contender, and an early version of this one with `if (j == count) j = 0`, which clang compiled to a conditional move in Cove's loops and to a branch in Rust's: the same foldhash took 1.56 ns a key in Cove against 1.27 in Rust. Nested loops gave every language the same loop: hashing alone, 1.28 against 1.20.

[^order]: A real symbol table is not looked up in one repeating order, so its length tests and probe exits are less predictable than here; that affects std, Rust and Abseil alike, and no figure of this plan compares across that difference.

---

## Implementation Notes

- **Budget base.** The plan's size commands diff against `main`, but this branch starts at `91a45cda`, the tip of the sort speed plan, whose chain also changes `lib/std`. Measured against that start point: 37 code lines (budget 45) and 53 lines added with comments and blank lines (budget 80).
- **The integer benchmark** takes its keys from the test file's `next()`, whose state starts at `88172645463325252` in each test's own process, so its keys are the generator's first 10,000 numbers and its misses the next 10,000; the count is a new enumerator, `INTEGERS`, beside `IDENTIFIERS`.
- **Measured** on the machine of the addendum, release `cove test --bench --filter looks_up_10000`, one run each, the base's `lib/std` against this branch's with the same tests: identifiers 6.08 ns a hit and 3.84 a miss before, 5.13 and 2.85 after; integers 2.49 and 1.77 before, 2.34 and 1.60 after.
- **The emitted C** of a module calling `get` on a `Map<Str, int>`: `get`'s copy calls `std__map__Table__find__std__string__Str__always_inline__`, and `Str`'s hash calls `std__hash__rapidhash__inline__`, whose only call is `std__hash__rapidhash_long`.
- **Not in the plan's file table:** `ROADMAP.md`'s `std::map` row gets one clause, as the earlier speed plans' records did; `docs/performance.md`, which came after the plan was written, no longer calls `rapidhash` an ordinary function, and its results and every sentence quoting them come from a new `make bench-compare` run at this branch's code.
- **rapidhash over 4 KiB** took 110.57 ns at default flags in the new `make bench-compare` run, against 101.00 in the run before it, with the reference `rapidhash.h` and foldhash also slower in the new run (107.67 against 105.51, 109.19 against 103.38). `tests/std`'s own `rapidhash_4_kib`, two runs each with the same release `cove`, took 101.21 and 101.88 ns with this branch's `lib/std` and 104.17 and 105.27 with the base's, so the out-of-line `rapidhash_long` costs the long path nothing measurable, and the comparison's row moved with the run.
- **Review fixes (2026-12-06).** One line per fix of the review notes, each folded into the commit it changes. `lib/std` now has 39 code lines against the sort plan's tip (budget 45) and 56 in all (budget 80).
    - *`rapidhash_long`'s precondition:* it asserts `size > 16` in debug builds, which takes `std::libc::assert` into `hash.cove`; release builds compile the line away.
    - *The probe order tested:* Expected Behaviour said the order of groups follows from the deletion test, which no test checked. `probes_visit_groups_in_triangular_order` puts 56 keys whose hashes all start at slot 53 into a 64-slot table and finds them in groups 3, 0, 2 and 1, 16 keys each, at a group width of 16, and in groups 6, 7, 1, 4, 0, 5 and 3 at a width of 8, which the AArch64 run under QEMU checks.
    - *`insert` and `put` in `docs/std/map.md`:* the sentence said they force the probe inline themselves and ran two clauses together with a comma; `get` and `remove` force it, `insert` and `put` call the table's `insert`, which forces it in turn, and `docs/std/set.md` says the same of `contains`, `remove` and `insert`.
    - *Map and hash figures (user decision, 2026-12-06):* every map and hash figure in `docs/`, `README.md`, `ROADMAP.md` and `.agents/ssot/` quotes this branch's block of the performance page, linked, or names its benchmark, date and machine. The rationale's lookups against Rust and Abseil, 5.20 and 2.63 ns from the plan's prototype harness, and `maps.md`'s ratios from table C now quote the page's default block (`at default flags in [How std compares]`); the layout figures, about 10 ns against 13 and 16, are the addendum's 9.9, 12.7 and 16.1 of plan `std-map`'s C prototype; the SSE2 and portable-vector groups, written as 17% and 23% faster and 6% and 41% slower than SWAR, are the time ratios plan `std-simd-pass-leaves` recorded, 0.845 and 0.808, 1.06 and 1.41; the short-key compare's 3% and 4% are the plan's cycle counts; and `hashing.md`'s hash times name the plan's table A.
    - *The CRC-32 and sort quotes follow this branch's run:* the rationale's comparisons of `crc32::update` with crc32fast and libdeflate and of `sort::sort` with `qsort`, which the earlier plans wrote from their own blocks of the performance page, quote this branch's block, 57.24 ns against 68.89, 70.30 against 252.39, and 872902.12 against 6662045.00, 7.63 times faster, as this branch replaces the page's results.
