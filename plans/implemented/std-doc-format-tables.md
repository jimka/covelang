---
depends-on: [std-api-reference, module-and-trait-docs, std-doc-format-text]
---

# Doc Comments of std's Hash Tables, Trees, Hashing and Bit Sets — Implementation Plan

## Overview

The third of four plans that write the doc comments of `lib/std` in the layouts the user decided on 2026-12-12, as `docs/conventions.md` states them: a function's description, `Parameters:`, `Returns:` and notes; a module doc comment with a description, `Example:` and `See:`; a trait's doc comment with its promise and an `Example:` impl; a function of a trait impl documented only where it differs from its trait's; a type's description, its members listed by the readers from their own comments; every `Example:` a whole file that `make test` compiles. Plan [module-and-trait-docs](module-and-trait-docs.md) made hover, completion, `cove query show` and the API pages show module doc comments, a trait function's doc for an impl function and a type's member list. Plan [std-doc-format-text](std-doc-format-text.md) added the tools this plan uses to `tools/docs/gen_api.py`: `--doc-format`, which checks the layouts against the index, and `--doc-dump`, which feeds `tools/docs/prose_check.py --before`.

This plan writes the doc comments of `std::map`, `std::set`, `std::ordered`, `std::hash` and `std::bitset`, their submodules and target files included, each file in one pass. It changes comments only. It can run beside plan std-doc-format-containers: the two touch different files.

| Item | Count |
| --- | --- |
| Function doc comments in the layout | 163: 113 public, 41 internal and 9 in AArch64 target files; `Hash::hash` among them |
| Functions of trait impls, kept and cut to what differs | 6: `Hash` for `uint128_t`, `int128_t`, `void *`, `Str` and `String`, and `BitSet`'s `ops::Eq::equals` |
| Functions of trait impls whose doc comment is removed | 13: `Hash` for `bool`, the eleven character and integer types from `char` to `unsigned long long`, and `const void *` |
| Module doc comments | 16: 11 in full, 5 target files with one sentence and `See:` |
| Type doc comments | 20: 18 structs and 2 enums, with their 45 fields' and 19 enumerators' comments |
| Traits | 1: `Hash`, its doc comment given an `Example:` and the facts of the removed impl comments |

**Budget.** At most 2,300 added or changed comment lines in `lib/std` (an estimated 1,480 added and 340 rewritten for functions, 13 removed, 230 for module doc comments, 25 for `Hash`'s doc comment, 50 for type doc comments, 70 header lines moved); no code line; `docs/api/` regenerated.

---

## Architecture Decisions

### The text plan's rules and tools, applied to five more modules

Each comment is rewritten by the table "How a comment is rewritten" of plan std-doc-format-text: every fact of the old comment stays, in the part where its reader looks for it. The check and the dump of that plan decide when the work is done.

### `Hash` states the contract once; an impl says only what differs

`Hash::hash`'s description states what every impl must keep: equal values hash equally under one seed, and the bits are well mixed. The trait's doc comment says what implementing it promises and who calls it (a hash map's keys), then an `Example:`: an impl for a two-field struct that combines its fields' hashes, as a user's key type would.

Of the 18 functions of `Hash`'s impls, 13 only say the trait's words for one more type, each with `word`: their doc comments are removed, and hover shows `Hash::hash`'s doc for them. What they say beyond the trait is one fact about all of them, so it moves into the trait's doc comment, as a note: "Integers, `bool` and pointers hash with `word`, as C converts them to `uint64_t`: a `bool` as 0 or 1, a negative value as C converts it, so -1 hashes as `UINT64_MAX`, a pointer by its address." The five that add something keep a doc comment cut to that:

| Impl function | Keeps |
| --- | --- |
| `Hash for uint128_t` | one folded multiply of its halves, so a value below 2⁶⁴ hashes as `word` of it |
| `Hash for int128_t` | hashed as the `uint128_t` C converts it to |
| `Hash for void *` | `p.hash(s)` on another pointer type hashes what `p` points to (spec 3.4): cast it to `const void *` for its address, or make a `Str` for its text |
| `Hash for Str` | foldhash's paths and the top 16 bits xored into the low 16; a `String` of the same bytes hashes the same |
| `Hash for String` | as the `Str` of its bytes |

`BitSet`'s `ops::Eq::equals` keeps "equal when the sizes and the elements are the same", cut from "Whether `*other` has the same size and the same elements; `==` and `!=` call it", whose second half the trait says.

The helpers std-code-conventions extracted from `_Tree::grow` and `_Tree::rebalance`, and `harley_seal`'s `add_block`, already have the layout; the check confirms it.

### Type doc comments

Each type's doc comment is cut to its description, by plan std-doc-format-text's "A type's doc comment": what a value represents, its zero value, ownership and lifetime, and the rules between its fields, then optional `Example:` and `See:`; a member it lists in prose keeps that fact in the member's own comment, since hover lists the members.

### Each module's doc comment

| File | Module doc comment |
| --- | --- |
| `map.cove` | full; the example inserts into a `Map<Str, int>` and looks a key up |
| `set.cove` | full; a `Set<int>` |
| `ordered.cove` | full; an `OrderedMap<int, int>` walked in order |
| `hash.cove` | full; a `Str` hashed with a seed, and `crc32` of bytes |
| `bitset.cove` | full; a `BitSet` set, tested and counted |
| `map/group.cove`, `map/group/portable.cove`, `hash/crc32.cove`, `hash/crc32/portable.cove`, `bitset/popcount.cove`, `bitset/popcount/portable.cove` | full; the example shows the call the parent module makes |
| `map/group.x86_64.cove`, `map/group.aarch64.cove`, `hash/crc32.x86_64.cove`, `hash/crc32.aarch64.cove`, `bitset/popcount.x86_64.cove` | target file: what it adds, which instructions, and the same `See:` links |

### Target files for AArch64 are checked by reading here

`map/group.aarch64.cove` (7 functions) and `hash/crc32.aarch64.cove` (2) are not in an x86-64 index, so `--doc-format` does not see them on an x86-64 machine. Their comments, module doc comments included, follow the same rules and are compared with their x86-64 twins, which have the same names and signatures. Plan std-doc-format-system's `make test` checks them on AArch64, where CI runs.

### One internal name leaves a public comment

`rapidhash`'s doc comment names `_rapidhash_long`: "longer input calls `_rapidhash_long`". It says "longer input takes an out-of-line path" instead.

---

## Ordered Implementation Steps

1. **Re-read after the plans this one depends on have merged.**
    - The doc comments of the five modules' files: the starting text, as `feature/std-api-reference` and std-code-conventions left it.
    - The header comments of the 16 files, which the module doc comments come from.
    - `docs/conventions.md`, "Doc comments", and plan std-doc-format-text's "How a comment is rewritten" and "A module doc comment from each file's header" (in `plans/implemented/` once it has merged).

    Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::string` prints nothing, so the tools are in place.
2. **The old text.** Before any comment changes: `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::map std::set std::ordered std::hash std::bitset > <scratch>/old.md`, and each file's header, as plan std-doc-format-text's step 5 does.
3. **Rewrite,** one commit per row:

    | Commit | Files | Functions | Module doc comments |
    | --- | --- | --- | --- |
    | 1 | `map.cove`, `map/group.cove`, `map/group.x86_64.cove`, `map/group/portable.cove`, `map/group.aarch64.cove`, `set.cove` | 55 | 6 |
    | 2 | `ordered.cove` | 47, and the five helpers std-code-conventions added | 1 |
    | 3 | `hash.cove`, `hash/crc32.cove`, `hash/crc32.x86_64.cove`, `hash/crc32/portable.cove`, `hash/crc32.aarch64.cove` | 51: 32 in the layout, 5 cut, 13 removed, and `Hash::hash`; `Hash`'s doc comment | 5 |
    | 4 | `bitset.cove`, `bitset/popcount.cove`, `bitset/popcount.x86_64.cove`, `bitset/popcount/portable.cove` | 29, `BitSet`'s `equals` cut, and `add_block` | 4 |

    Also put every piece of code in backticks in the group's other doc comments (types, fields, constants), and fix `rapidhash`'s comment. After each commit: `python3 tools/docs/gen_api.py --doc-format build/release/cove <its modules>` prints nothing, and `api/examples` builds the new examples, `Hash`'s included.
4. **Facts kept.** Dump the five modules again into `<scratch>/new.md`, then `python3 tools/docs/prose_check.py --before <scratch>/old.md <scratch>/new.md`. Put back each item it lists, or name in `## Implementation Notes` where the fact now is. Then read `git diff --no-index --word-diff <scratch>/old.md <scratch>/new.md`, comment by comment, the AArch64 files' diffs and each header's word diff. The 13 removed impl comments show as lost; check that each fact of them is in `Hash`'s note, and name them in `## Implementation Notes`.
5. **Last.** `make PROFILE=release api-docs`; `make docs`; `make test` through the memory-guarded wrapper. Check: no `FAIL` line.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/map.cove`, `lib/std/map/**`, `set.cove`, `ordered.cove`, `hash.cove`, `lib/std/hash/**`, `bitset.cove`, `lib/std/bitset/**`: comments only |
| Modify | `docs/api/` (regenerated) |

---

## Verification

- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::map std::set std::ordered std::hash std::bitset` prints nothing.
- `prose_check.py --before` of the two dumps lists nothing that `## Implementation Notes` does not account for.
- By reading: the AArch64 target files' comments follow the layout and match their x86-64 twins' facts.
- Hover over `hash` in `impl Hash for int` shows "From `Hash::hash`:" and the trait function's doc, and over `Hash` the trait's doc with its note (manual).
- `tests/project/test_vscode.sh`'s coverage check passes with the 13 impl functions undocumented, by module-and-trait-docs's exemption.
- `make docs` and `make test` pass; `tests/std` runs as many tests as before, the AArch64 runs under QEMU included.

---

## Potential Challenges

- **One-line descriptions that were the impl's.** std-code-conventions moved each trait impl's comment onto its function word for word. The 13 removed are those sentences; the 6 kept are cut from them.
- **A removed comment that a test or document quotes.** `grep -rn 'Hashes a\|Hashes an' tests docs` finds any; none on main.
- **Return type lists in the map and tree APIs,** such as `insert`'s `(V *, bool, Error)`: three items, labelled `V *`, `bool` and `Error`, in that order.

---

## Critical Files

- `plans/implemented/std-doc-format-text.md`: the rewrite rules, the check and the dump.
- `docs/conventions.md`: the layout and its cases.

---

## Non-Goals

- **Code changes.** None.
- **Making the check part of `make test`:** plan std-doc-format-system.

---

## Implementation Notes

- **Facts the dump comparison lists** (`prose_check.py --before` of the old and new dumps; the headings are the same, 179 on x86-64):
    - `word` (17 to 4), the eleven character and integer type names, `const`, `UINT64_MAX` and the number 1: the 13 removed impl comments ("Hashes a `bool` with `word`, as 0 or 1", "where `char` is signed, a negative one converts as C converts it", "-1 hashes as `UINT64_MAX`", "a pointer to `const`'s address"); `Hash`'s doc comment says each in its note, which the dump, of functions only, does not hold.
    - `uint128_t`, `int128_t`, `Str` and `String` (one each), and `==`, `!=` and two `*other`: cut from the kept impl comments, which no longer name their own type, and from `BitSet`'s `equals`, whose `ops::Eq::equals` says that `==` and `!=` call it.
    - `i < size()` (4), four `*other`, `*out`, `*item`, `h`, `found` and a `NOT_FOUND`: each precondition and result moved into its parameter's or value's item in words ("below `size()`; only debug builds check it", "a set whose size is this set's"), and `found`, a local of the caller, became the `bool` item.
    - `*b`, `*c`, `*sum` and `*carry`: `add` of `bitset/popcount.x86_64.cove` now names its parameters in its items.
    - `kernel_kind()` and `_rapidhash_long`: the public `count` of `bitset/popcount.x86_64.cove` and `rapidhash` named these internal functions; they now say in words which kernel runs, and that longer input takes an out-of-line path.
- **`Hash`'s contract.** The contract the trait's doc comment stated (equal values hash equally under one seed, well-mixed bits) moved to `Hash::hash`'s description, as the plan says; the trait's doc comment says what an impl promises and who calls it, and took the header's "an impl's outputs are for memory only and may change between Cove versions".
- **A type's members in prose.** `SipKey`'s doc comment named `k0` and `k1`; its fields' comments say which bytes each holds, so it keeps only how the reference reads the key.
- **Headers.** Each file's old header is in its module doc comment or a `//` note after it: `_Table` and `_Tree`, internal names, in notes of `map.cove` and `ordered.cove`; `list::_grow` in `bitset.cove`'s; the sources, licenses and run-time choices of the target files in theirs.
- **AArch64 target files.** `map/group.aarch64.cove` and `hash/crc32.aarch64.cove`, read by hand: their comments match their x86-64 twins' word for word but for what differs (Neon, 8 slots, Abseil's `GroupAArch64Impl`, `_high_bits`; the CRC32 instructions and the branch the flags choose).
- **Examples.** `api/examples` builds 12 new examples: `map`, `map::group` and its `portable`, `set`, `ordered`, `hash`, the `Hash` trait's impl, `hash::crc32` and its `portable`, `bitset`, `bitset::popcount` and its `portable`. The trait's example is 13 lines; the 12-line limit is the module doc comment's.
- **Verification by hand.** `cove query show hash::Hash` in `tests/std` shows the trait's doc with its note and example; the regenerated `docs/api/std/hash.md` shows "From `Hash::hash`:" and the trait function's doc for `impl Hash for int`'s `hash`, from the same index hover reads.
- **Docs.** `docs/conventions.md` and the code conventions' ssot name the five modules among those that follow the layouts.
- **Audit round 1 fixes.**
    - `Hash`'s note said that integers hash with `word`, which holds only up to 64 bits: the 128-bit impls fold their two halves, as their own comments say. The note now names integers up to 64 bits, `bool` and pointers, the types whose impl is `word` of the value C converts to `uint64_t`, and its cost sentence says the same of them; the ssot line follows.
    - The enumerator comments of the group target files put `std::map::group::portable` and `uint8x8_t` in backticks, as step 3 asks.
- **Sizes.** `lib/std`: 1,790 added and 413 removed comment lines, against 2,300; the code-unchanged check strips comments from the old and new files and finds the code the same.
