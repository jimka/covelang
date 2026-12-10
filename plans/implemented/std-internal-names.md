---
depends-on: [std-sort-with, std-stable-sort, std-string-builder, std-io-str, std-arena-additions, std-iteration-convention, std-text-speed]
---

# std's Internal Names — Implementation Plan

## Overview

std exports 81 names today that programs are not meant to use, and the plans written before this one add 27 more. Each one is exported only because something outside its module's own C file needs it: a copy of an `inline` or generic function in another module (spec 7.5, 8.1), another std module (`std::set` uses `map::Table`), or a target file. So `map::Table`, `sort::quicksort`, `list::grow` and `String::append_growing` show up in completion after `map::` or `.`, `import std::sort { * };` binds them, and the reference pages need rows that say "internal". This is the "std's internal names out of the public namespaces" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:53](ROADMAP.md#L53)).

The fix is one rule, applied to every std module. A name programs are not meant to use is `static` where Cove allows it. A constant becomes a `static constexpr` object, which copies may still use. Every other internal name starts with `_`. Editor completion already hides `_` names outside their own file. One compiler change makes `import m { * };` skip them too. The reference pages stop listing internal names, and `docs/std/README.md` states the rule for every module, the new ones included. Names stay where they are: no file moves, no new module, no change to what any program compiles to apart from the C names of the renamed declarations.

**Budget (hard):** in `src/`, 1 code line changed and at most 3 lines in all with its doc comment. In `lib/std/`, no net growth in code lines: the diff's added code lines are at most its removed code lines, with about 260 lines changed in place (190 for today's names, 70 for the names the earlier plans add). Code lines are those `## Verification`'s formula counts: not blank and not only a comment, closing-brace lines included. Tests and documents are outside the budget.

If a plan in `depends-on` is not implemented when this plan runs, skip its rows in the tables below. Every other step stands without it.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- Hide internals by the convention (`static`/`static constexpr` where possible, else a leading `_`), not a language change.
- `import m { * };` skips `_` names (spec 2.2 and 2.5).
- `list::grow` becomes internal (`_grow`) and leaves `docs/std/list.md`.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### One rule: as private as Cove allows, else a leading `_`

A std declaration that programs are not meant to use takes the first of these that fits:

1. **`static`**, when nothing outside its module's own C file uses it. A constant is a `static constexpr` object (below).
2. **A name starting with `_`**, otherwise. This covers a function, method or variable that a copy, another std module or a target file uses. It also covers every internal type, since a struct, union or enum cannot be `static`, and the enumerators of an internal enum, which are always exported (spec 2.2).

| Declaration | Who uses it besides its module's own code | Becomes |
|---|---|---|
| `TAG_SHIFT = 57` in `std::map` | copies of `Table::find<K>` in user modules | `static constexpr size_t TAG_SHIFT = 57;` |
| `NOT_FOUND = SIZE_MAX` in `std::map` | `std::set`, another module | enumerator `_NOT_FOUND` |
| `void quicksort<T>(…)` in `std::sort` | copies of `sort<T>` | `_quicksort<T>` |
| `struct Table` in `std::map` | `std::set` | `struct _Table` |
| `Error append_growing(Str)` in `String` | copies of the `inline` `append` | method `_append_growing` |
| `mix_blocks` in `std::hash` | only `rapidhash_long`, in hash's own C file | stays `static`, unchanged |

The precedent for `_` is std's own private fields (`_data`, `_len` in [lib/std/list.cove:62](lib/std/list.cove#L62)) and the editor rule built on it: "Cove `_` names, after `.` and after `m::`, only in their own file" (user decision, 2026-11-26, [.agents/ssot/editor-completion.md](.agents/ssot/editor-completion.md)), implemented by `isPrivate` ([editors/vscode/completion.js:524](editors/vscode/completion.js#L524)) and documented in [docs/editors.md:283](docs/editors.md#L283). The precedent for `static constexpr` is [lib/std/hash/crc32.aarch64.cove:17](lib/std/hash/crc32.aarch64.cove#L17), `static constexpr size_t WORD = 8;    // … this branch's own, not part of the leaf's API`.[^precedent] This is how C++ standard libraries hide the internals their header templates call, and Python's rule for `from m import *`.[^languages]

A `_` name stays reachable: `sort::_quicksort<int>(…)` compiles, as `geo._len` does today. The rule is a convention that every tool honours, not module privacy.[^copies-and-statics]

### Constants become `static constexpr` objects

An internal enumerator of an anonymous enum becomes a file-scope `static constexpr` object of the enum's type: `size_t` for `enum : size_t`, `int` for a plain `enum`. The object is `static` (spec 2.2), so `m::NAME` is an error outside a test file, and `{ * }` and completion already leave it out. A copy may use it, since its types header defines it (spec 7.5: "other than a file-scope `constexpr` object its types header defines").[^constexpr-copies] One declarator per line (spec 7.3), each keeping its trailing comment, with `internal: ` dropped from the comment.

A constant that another module names cannot be `static`. Today that is only `std::map`'s `NOT_FOUND`, which `std::set` compares with, so it stays an enumerator, renamed `_NOT_FOUND`.

### Members of an internal type keep their names

A `_` type's fields and methods keep their names: `_Table`'s `find`, `len` and `slots` are reached only through a `_Table` value, which only std holds, in `_table` fields. The enumerators of an internal enum do start with `_` (`_FOLD_512`), since they are module-level names. A type's `_` comes before its capital, as in `_Table`.[^upper] A `_` method of a public type (`String::_append_growing`) is hidden from completion after `.` by the same `isPrivate` rule.

### `import m { * };` does not bring a name starting with `_`

`add_wildcard_names` ([src/sema/collect.cpp:462](src/sema/collect.cpp#L462)) skips a declaration whose name starts with `_`, as it skips a `static` one. That is the plan's only compiler change. The rule holds for every module, in a test file too, as the `static` rule does (spec 2.5).

With `lib` declaring `int count;` and `int _scratch;`:

| File with `import lib { * };` | Result |
|---|---|
| uses `count` | `lib`'s `count` |
| uses `_scratch` | error: `'_scratch' is not declared (spec 2.4)` |
| uses `lib::_scratch` | `lib`'s `_scratch`: a qualified name is unaffected |
| `import lib { _scratch };` then `_scratch` | `lib`'s `_scratch`: a list names it explicitly |

### Leaf modules keep their interface

A leaf (`std::map::group`, `std::text::utf8::scan`, `std::fmt::pow10`, `std::string::search` once plan std-text-speed adds it, their `portable` submodules and their target files) exists for the module that imports it. What that module or the leaf's target files use is the leaf's interface and keeps its name: `group::match`, `portable::FIRST_HIGH`, `portable::boundary`, `pow10::POW10_SIGNIFICANDS`. Inside a leaf, the rule applies only to names that a single file uses for itself.[^leaf]

### What stays public

These look internal but are documented for programs, or are the compiler's interface, and keep their names:

- `std::test`'s `Case`, `report` and `run`: the C that `cove test` generates names them ([src/backend/emit_c.cpp:1298](src/backend/emit_c.cpp#L1298), [src/backend/c_printer.cpp:342](src/backend/c_printer.cpp#L342)), and spec 7.8 shows `std__test__report`.[^test-entry]
- Constants the reference pages document: `hash::FOLD_LOW`, `hash::FOLD_HIGH`, `list::MIN_CAPACITY`, `string::INLINE_CAPACITY`, `string::NOT_FOUND`, `arena::ALIGNMENT`, `arena::GUARD_SIZE`, `fmt::BUFFER_SIZE`, and plan std-string-builder's `FIRST_CAPACITY`.
- Functions the reference pages document: `hash::folded_multiply`, `hash::word`, `sort::heapsort`, `sort::small_sort`, `Arena::grow_top`, plan std-sort-with's `sort::less`, plan std-list-operations' `grow_for`, plan std-string-builder's `spare` and `commit`.

`list::grow` does not stay public, although [docs/std/list.md:105](docs/std/list.md#L105) offers it to "a container of your own". The roadmap names it among the internal names, and plan std-list-operations leaves it to this plan.[^grow]

### Tools and documents

- **Completion** needs no change. It hides statics outside test files and `_` names outside their file, after `m::`, after `.`, in import lists and in scope completion ([editors/vscode/completion.js:454](editors/vscode/completion.js#L454), [510](editors/vscode/completion.js#L510), [556](editors/vscode/completion.js#L556)).
- **`cove check --index` and `cove query`** keep every name, with its `static` flag ([src/sema/index.cpp:106](src/sema/index.cpp#L106)). Hover, go to definition, references and `cove_outline` inside std need them, and the answers stay exact.[^index]
- **The reference pages** (`docs/std/*.md`) list no `static` or `_` name. Where a cost note needs an internal step, it describes the step in words ("nested partitioning calls"), not by name.
- **`docs/std/README.md`** gets a rule for every module, which the planners of new modules follow.

---

## Public API

Language (spec 2.5): `import a::b { * };` brings no declaration whose name starts with `_`.

Renamed or made `static` in std, today's names (module: old → new):

```text
std::map         Table → _Table (its fields and methods unchanged); NOT_FOUND → _NOT_FOUND;
                 TAG_SHIFT → static constexpr size_t TAG_SHIFT
std::set         (uses _Table and _NOT_FOUND; exports nothing new)
std::sort        quicksort, pseudo_median, median3, partition, insertion_sort, presort, network13, network9,
                 swap_if_less, merge_halves, swap → _quicksort, _pseudo_median, _median3, _partition,
                 _insertion_sort, _presort, _network13, _network9, _swap_if_less, _merge_halves, _swap;
                 SMALL_SORT, SMALL_SORT_STACK, PSEUDO_MEDIAN → static constexpr size_t
std::list        grow → _grow
std::string      String::append_growing → String::_append_growing
std::hash        read32, read64, rapid_finish, rapidhash_long → _read32, _read64, _rapid_finish, _rapidhash_long;
                 RAPID_MIX, RAPID_LAST → static constexpr uint64_t
std::bench       sink → _sink; SAMPLES, VARIANTS_MAX, SAMPLE_NS, ITERATION_BITS, SHORT_NS → static constexpr int
std::test        count_failure, print_failure, unequal, unequal_values → _count_failure, _print_failure, _unequal,
                 _unequal_values; SKIPPED_STATUS, USAGE_STATUS, SHOWN_MAX, QUOTED_MAX, DETAILS_MAX, MESSAGE_MAX,
                 RECORD_MAX → static constexpr int
std::pool        Slot<T> → _Slot<T>
std::fmt         FloatFormat, DecimalText, Big → _FloatFormat, _DecimalText, _Big
std::hash::crc32 (x86_64 target file) K128_LOW … U_PRIME (15) → static constexpr int64_t;
                 Fold, NO_FOLD, FOLD_128, FOLD_256, FOLD_512 → _Fold, _NO_FOLD, _FOLD_128, _FOLD_256, _FOLD_512
std::map::group  portable: LOW_BITS, HIGH_BITS → static constexpr uint64_t;
                 aarch64 target file: HIGH_BITS → static constexpr uint64_t, high_bits → _high_bits
std::text::utf8::scan  portable: TOO_SHORT … CARRY (10) → static constexpr uint8_t;
                 x86_64 and aarch64 target files: blocks → _blocks
```

Names the earlier plans add (plan: old → new):

```text
std-sort-with          its steps keep today's names, so the std::sort row above covers them
std-stable-sort        find_run, bidirectional_merge, sort_stable_buffered, driftsort, next_run, logical_merge,
                       quicksort_stable, partition_stable, merge_runs, small_sort_stable, sort4_stable, sort8_stable,
                       insert_from → the same with a leading _;
                       STABLE_INSERTION, STABLE_INSERTION_LARGE, STABLE_SCRATCH, STABLE_STACK, STABLE_FULL,
                       STABLE_MIN_RUN, STABLE_UNROLL → static constexpr size_t
std-string-builder     Builder::grow → Builder::_grow
std-io-str             FileWriter::flush_and_write → FileWriter::_flush_and_write
std-arena-additions    Arena::overrun → Arena::_overrun
std-iteration-convention  Table::iter becomes _Table::iter (a member: no rename); set's import list names _Table,
                       _NOT_FOUND and Iter
std-text-speed         scan.x86_64.cove and string/search.x86_64.cove: Kernel, NO_KERNEL, KERNEL_SSSE3, KERNEL_AVX2
                       → _Kernel, _NO_KERNEL, _KERNEL_SSSE3, _KERNEL_AVX2; blocks → _blocks (as above)
```

---

## Ordered Implementation Steps

Each rename is by name, so it holds whatever lines the earlier plans moved. For each name, find every use with `grep -rnw '<name>' lib/std tests/std/source` and rename the code uses, the doc comments and the `//` comments that name it. Words that only look like a name stay: "the blocks", "a swap", "partition pass", "grow" as a verb. A doc comment that says a declaration is exported only because a copy calls it loses that sentence. One that says `Internal`, or `internal to …`, keeps saying so, since the comment is all the reader of the source has.

1. **The compiler.** In `add_wildcard_names` ([src/sema/collect.cpp:477](src/sema/collect.cpp#L477)), change `if (!found->is_static && !seen) {` to `if (!found->is_static && !name.starts_with('_') && !seen) {`. In its doc comment ([line 458](src/sema/collect.cpp#L458)), "the non-static declarations" becomes "the non-static declarations whose name does not start with `_`". Check: `make` builds under clang-tidy.

2. **Tests of the `*` rule.**
    - [tests/run/wildcard_imports/geo.cove](tests/run/wildcard_imports/geo.cove): after `static int hidden = 7;` add `int _internal = 6;` with the comment `// a name starting with '_': '*' does not bring it, 'geo::_internal' reaches it`. In [main.cove](tests/run/wildcard_imports/main.cove), before `Error e = {};`, add `printf("%d\n", geo::_internal);    // 6: '*' skips it, the module's name reaches it`, and add the line `6` to `expected.txt` before `ok`. Extend the file's first comment: "`*` brings no static and no name starting with `_`".
    - New `tests/errors/wildcard_import_underscore/`: `lib.cove` holds `int count = 1;` and `int _scratch = 2;`; `main.cove` holds `import lib { * };` and `int main() { return count + _scratch; }`; `expect` holds `'_scratch' is not declared`. Neither file has a license header (test programs carry none).

3. **The language documents.**
    - [docs/spec.md](docs/spec.md) 2.5, the `{ * }` bullet ([line 177](docs/spec.md#L177)): "A `static` declaration is not brought, also in a test file (7.9)." becomes "A `static` declaration is not brought, nor one whose name starts with `_`, also in a test file (7.9); `b::name` and a list still reach either where they may."
    - [docs/spec.md](docs/spec.md) 2.2, after the `static` bullet ([line 58](docs/spec.md#L58)), a new bullet: "A name that starts with `_` is exported like any other, and internal by convention: its module, its library and their copies use it, programs do not. `*` does not bring it (2.5), and editor completion offers it only in the file that declares it ([editors](editors.md#completion))." Check the anchor with `grep -n '^#' docs/editors.md`, and link the section that holds line 283.
    - [ARCHITECTURE.md](ARCHITECTURE.md) item 3: in the sentence on `import m { * };`, "for each name of m and the modules it re-exports" becomes "for each name of m and the modules it re-exports, but a static or a name starting with `_`".
    - [docs/tour.md:89](docs/tour.md#L89): "makes every name geo exports usable unqualified" becomes "makes every name geo exports usable unqualified, except those starting with `_`, which are internal by convention".
    - [docs/rationale.md](docs/rationale.md), Modules: in **Why.** ([line 37](docs/rationale.md#L37)), after the sentence on `static`, add: "A name that starts with `_` is internal by convention, as in C++'s standard library headers and in Python: it stays exported, since a copy of an `inline` or generic function in another module may call it, but `*` does not bring it and completion offers it only in its own file." Under **Not chosen.** ([line 56](docs/rationale.md#L56)) add two bullets: "Letting a copy use its module's `static` names, as Rust's and Zig's generics do: each such static would need external linkage and, for an `inline` one, a copy in the header, found by following what every copied body reaches, and types and impl functions, which cannot be `static`, would still need another way." and "A `detail` submodule for each module's internals, as C++ libraries keep: an impl function cannot move out of its type's module, and each submodule is one more header context to read."

4. **`std::map` and `std::set`.** In [lib/std/map.cove](lib/std/map.cove):
    - Replace the enum at [lines 19-22](lib/std/map.cove#L19) with `enum : size_t { _NOT_FOUND = SIZE_MAX };    // Table::find's result for a key that is not there; no table has that many slots; std::set compares with it` and `static constexpr size_t TAG_SHIFT = 57;    // a tag is the hash's top 7 bits, 64 - 7, as std::hash's contract mixes them`.
    - Rename `Table` to `_Table` (the struct, `impl _Table`, the `_table` fields' type, and the doc comments that name it) and every code use of `NOT_FOUND` to `_NOT_FOUND`. The comment at [line 30](lib/std/map.cove#L30) becomes `// Internal: the table that Map and std::set's Set share, named with '_' since std::set uses it.`
    - In [lib/std/set.cove](lib/std/set.cove): the import list `{ Table, NOT_FOUND }` becomes `{ _Table, _NOT_FOUND }` (with plan std-iteration-convention: `{ _Table, _NOT_FOUND, Iter }`), and the uses follow.
    - Check: `grep -rnw 'Table\|NOT_FOUND\|TAG_SHIFT' lib/std/map.cove lib/std/set.cove` shows only `static constexpr size_t TAG_SHIFT` and its uses.

5. **`std::sort`.** In [lib/std/sort.cove](lib/std/sort.cove):
    - Replace the enum at [lines 13-17](lib/std/sort.cove#L13) with one `static constexpr size_t` line per constant, keeping the comments. With plan std-stable-sort, its seven `STABLE_*` constants in the same block follow.
    - Rename the steps of the `std::sort` rows of `## Public API`, and plan std-stable-sort's thirteen, at their definitions and every call (`quicksort<T>(` becomes `_quicksort<T>(`, and so on).
    - The comment at [line 135](lib/std/sort.cove#L135), `// The steps of sort, exported because its copies call them (spec 8.1).`, becomes `// The steps of sort, named with '_' since its copies in other modules call them (spec 8.1).`, and plan std-stable-sort's comment for its steps the same way.
    - Check: `grep -nE '^[^/ *].*\b(quicksort|pseudo_median|median3|partition|insertion_sort|presort|network13|network9|swap_if_less|merge_halves|swap)<' lib/std/sort.cove` prints nothing.

6. **`std::list` and `std::string`.**
    - [lib/std/list.cove:36](lib/std/list.cove#L36): `grow` becomes `_grow`, with its calls at [lines 95 and 197](lib/std/list.cove#L95) and the module comment at [line 7](lib/std/list.cove#L7) ("Both grow through _grow()").
    - [lib/std/string.cove](lib/std/string.cove): `list::grow(` at [line 263](lib/std/string.cove#L263) becomes `list::_grow(`; `append_growing` becomes `_append_growing` at [line 338](lib/std/string.cove#L338) and its call at [line 311](lib/std/string.cove#L311); its doc comment drops "It is exported only so that the inline `append` can call it (spec 7.5)." and gains "Named with '_', since only `append`, inline in other modules, calls it."; the comments at [lines 292 and 300](lib/std/string.cove#L292) follow.
    - With plan std-string-builder: `Builder::grow` becomes `Builder::_grow`, its doc comment the same way. With plan std-io-str: `FileWriter::flush_and_write` becomes `_flush_and_write` in [lib/std/io.cove](lib/std/io.cove).

7. **`std::hash`.** In [lib/std/hash.cove](lib/std/hash.cove): the enum at [lines 32-35](lib/std/hash.cove#L32) keeps `FOLD_LOW` and `FOLD_HIGH`; `RAPID_MIX` and `RAPID_LAST` become `static constexpr uint64_t` lines after it. The comment above it ([lines 28-29](lib/std/hash.cove#L28)) becomes: "rapidhash's first two secrets, odd, with balanced bits, word's documented constants; then two more of its secrets, `static constexpr` objects, which the header copies of word, the 128-bit impls and rapidhash may use (spec 7.5)." Rename `read32`, `read64`, `rapid_finish` and `rapidhash_long` with a leading `_` (definitions at [lines 118, 123, 154, 195](lib/std/hash.cove#L118) and every call, `siphash_rounds`' `read64` included). Leave `hash/crc32/portable.cove`'s own `static` `read32` and `read64` alone.

8. **`std::bench`.** In [lib/std/bench.cove](lib/std/bench.cove): the enum at [lines 15-21](lib/std/bench.cove#L15) becomes five `static constexpr int` lines; `sink` becomes `_sink` ([line 37](lib/std/bench.cove#L37) and `keep`'s body), its doc comment `Where keep stores its pointer; named with '_' since keep's inline copy in other modules stores to it.`

9. **`std::test`.** In [lib/std/test.cove](lib/std/test.cove): the enum at [lines 22-30](lib/std/test.cove#L22) becomes seven `static constexpr int` lines, `RECORD_MAX`'s initializer still `MESSAGE_MAX + 96`; `count_failure`, `print_failure`, `unequal` and `unequal_values` get a leading `_` at their definitions and calls. `Case`, `report` and `run` keep their names.

10. **`std::pool`, `std::fmt`, `std::mem::arena`.**
    - [lib/std/pool.cove:39](lib/std/pool.cove#L39): `Slot<T>` becomes `_Slot<T>`, with its uses at lines 51, 58, 79 and 87; its doc comment keeps "internal".
    - [lib/std/fmt.cove](lib/std/fmt.cove): `FloatFormat`, `DecimalText` and `Big` (structs at [lines 609, 627, 871](lib/std/fmt.cove#L609)) get a leading `_`, with their 23 uses and the doc comments that name them; `BIG_LIMBS` and the other `constexpr` objects stay.
    - With plan std-arena-additions: `Arena::overrun` becomes `Arena::_overrun` in [lib/std/mem/arena.cove](lib/std/mem/arena.cove), its doc comment still starting with `Internal:`.

11. **`std::hash::crc32`'s x86-64 target file.** In [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove): the enum at [lines 26-36](lib/std/hash/crc32.x86_64.cove#L26) becomes fifteen `static constexpr int64_t` lines, a pair's shared comment going on its `_LOW` line and its `_HIGH` line saying `// the other half of the pair above`; `enum Fold` and its four enumerators get a leading `_` ([lines 42-47](lib/std/hash/crc32.x86_64.cove#L42), `FIXED_FOLD`'s type and value, both `fold_kind`s, the `switch` in `update`, and plan std-text-speed's `FLAGS_FOLD`).

12. **The leaves' own names.**
    - [lib/std/map/group/portable.cove:23](lib/std/map/group/portable.cove#L23): `LOW_BITS` and `HIGH_BITS` become `static constexpr uint64_t` lines. [lib/std/map/group.aarch64.cove:23](lib/std/map/group.aarch64.cove#L23): `HIGH_BITS` the same; `high_bits` ([line 36](lib/std/map/group.aarch64.cove#L36)) becomes `_high_bits` with its two calls.
    - [lib/std/text/utf8/scan/portable.cove:39](lib/std/text/utf8/scan/portable.cove#L39): the ten error bits become `static constexpr uint8_t` lines. `FIRST_HIGH`, `FIRST_LOW`, `SECOND_HIGH`, `boundary` and `valid_prefix` stay: the target files call them.
    - `blocks` becomes `_blocks` in [scan.x86_64.cove:76](lib/std/text/utf8/scan.x86_64.cove#L76) and [scan.aarch64.cove:41](lib/std/text/utf8/scan.aarch64.cove#L41), with each file's call; "exported only for its inline copy" in each doc comment becomes "named with '_' since valid_prefix's inline copy calls it".
    - With plan std-text-speed: `Kernel` and its enumerators get a leading `_` in `scan.x86_64.cove` and `string/search.x86_64.cove`, and `FLAGS_KERNEL`'s type and value follow.
    - Check: `grep -rn 'exported only\|exported because' lib/std` prints nothing.

13. **std's tests.** Rename the uses: [tests/std/source/sort_test.cove](tests/std/source/sort_test.cove) (`sort::network13`, `sort::network9`, `sort::quicksort`, and plan std-stable-sort's step calls), [list_test.cove](tests/std/source/list_test.cove) (`list::grow`, four calls), [pool_test.cove](tests/std/source/pool_test.cove) (`Slot` in the import list at line 11 and `sizeof(Slot<char>)`), [string_test.cove](tests/std/source/string_test.cove) (`append_growing`, lines 680-685, and the test's name `append_growing_grows_even_when_the_text_would_fit` stays), [fmt_test.cove](tests/std/source/fmt_test.cove) (`fmt::DecimalText`, `fmt::FloatFormat`), [hash/crc32_test.cove](tests/std/source/hash/crc32_test.cove) (`crc32::Fold`, `NO_FOLD`, `FOLD_128`, `FOLD_256`, `FOLD_512`), and any test an earlier plan added that names a renamed name (`grep -rnw` each name of `## Public API` in `tests/std/source`). A test file reaches the new `static constexpr` objects as before (spec 7.9). In [tests/project/test_std_string.sh](tests/project/test_std_string.sh), `for function in reserve append_growing` becomes `for function in reserve _append_growing`, and the comment at line 8 says `_append_growing`. The recorded profiles in `tests/profile/` keep their old C names: they are fixtures of the converter, not of std.

14. **The reference pages.**
    - [docs/std/README.md](docs/std/README.md), Rules for every module, after the Names bullet ([line 46](docs/std/README.md#L46)), a new bullet: "Internal names: a name that programs are not meant to use is `static` where Cove allows it, and a constant is a `static constexpr` object, which copies may use (spec 7.5). Otherwise it starts with `_`: a function, method or variable that a copy of the module's `inline` or generic code, another std module or a target file uses, every internal type, and the enumerators of an internal enum; a `_` type's fields and methods keep their names. A leaf module's interface to the module that imports it keeps its names. Completion offers a `_` name only in its own file, `import m { * };` does not bring it, and a reference page does not list it; it may change in any release."
    - [docs/std/map.md:106](docs/std/map.md#L106): delete the `Table`, `NOT_FOUND`, `TAG_SHIFT` row.
    - [docs/std/sort.md](docs/std/sort.md): delete the bullet at [lines 89-92](docs/std/sort.md#L89). In the cost of `sort::sort` ([line 72](docs/std/sort.md#L72)), "nested `quicksort` calls" becomes "nested partitioning calls" and "a `pseudo_median` recursion" becomes "a pivot-sampling recursion"; `heapsort` and `small_sort` stay named.
    - [docs/std/list.md](docs/std/list.md): delete the `grow` row ([line 103](docs/std/list.md#L103)) and the paragraph that starts at [line 105](docs/std/list.md#L105); "else `grow`" in `reserve`'s cost ([line 121](docs/std/list.md#L121)) becomes "else a call of the shared growth function"; "`grow` divides by the size" ([line 157](docs/std/list.md#L157)) becomes "growth divides by the size".
    - [docs/std/string.md](docs/std/string.md): "but `find`, `reserve` and `append_growing`" ([line 51](docs/std/string.md#L51)) becomes "but `find`, `reserve` and the growth path of `append`"; "a call of `list::grow`" ([line 84](docs/std/string.md#L84)) becomes "a call of std::list's growth function"; "a call of `append_growing`" ([line 86](docs/std/string.md#L86)) becomes "a call of its out-of-line growth path"; delete the `append_growing` row ([line 87](docs/std/string.md#L87)); drop `append_growing` from the list at [line 123](docs/std/string.md#L123); "whose `grow`" ([line 158](docs/std/string.md#L158)) becomes "whose growth function".
    - [docs/std/hash.md](docs/std/hash.md): delete the row at [line 54](docs/std/hash.md#L54); "which calls `rapidhash_long` above 16 bytes" ([line 58](docs/std/hash.md#L58)) becomes "which calls an out-of-line function above 16 bytes". The same change at [docs/performance.md:170](docs/performance.md#L170).
    - [docs/std/bench.md:128](docs/std/bench.md#L128): delete the paragraph on `sink`.
    - [docs/std/test.md:252](docs/std/test.md#L252): the bullet becomes "`Case`, `report` and `run`, which `std::test` also exports, are for the C that `cove test` generates, not for tests."
    - [docs/std/pool.md:98](docs/std/pool.md#L98): delete the `Slot<T>` row.
    - [docs/rationale.md:1408](docs/rationale.md#L1408): "a call of `append_growing`" becomes "a call of an out-of-line function"; [line 1410](docs/rationale.md#L1410): "`quicksort` calls" becomes "partitioning calls".
    - With the earlier plans: delete any row or sentence they added for `Builder::grow`, `FileWriter::flush_and_write`, `Arena::overrun` or the stable steps (`grep -rn 'overrun\|flush_and_write\|Builder::grow\|find_run\|driftsort' docs`), keeping cost notes in words.
    - Check: `grep -rnw 'append_growing\|quicksort\|rapidhash_long\|TAG_SHIFT' docs/std docs/performance.md` prints nothing.

15. **Decisions and roadmap.**
    - New [.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md), in the area files' shape (a summary line, `## Plan choices` with "Not the user's; open to change (`plans/std-internal-names.md`)", `## Known gaps`): the rule of the Architecture Decisions in one paragraph; the `*` rule; what stays public and why; the known gap "a `_` name is a convention: a program that names one compiles, and spec 9's private impl members stay open". Add its line to [.agents/ssot/README.md](.agents/ssot/README.md) after Std doc comments: `- [Internal names](std-internal-names.md): std's internal names are \`static\` (constants \`static constexpr\`) where they can be, else start with \`_\`; \`{ * }\` skips \`_\` names; completion hides them; the reference pages leave them out.`
    - [.agents/ssot/wildcard-imports.md](.agents/ssot/wildcard-imports.md): a `## Plan choices` line: "`*` brings no name starting with `_` (`plans/std-internal-names.md`)."
    - Update the sentences that say a name is exported because a copy calls it: [maps.md](.agents/ssot/maps.md) (`Table` … `NOT_FOUND` and `TAG_SHIFT` exported as internal → `_Table` and `_NOT_FOUND`, `TAG_SHIFT` a `static constexpr`), [sorting.md](.agents/ssot/sorting.md) ("the steps of `sort` are exported" → named with `_`, the thresholds `static constexpr`), [containers.md](.agents/ssot/containers.md) (`grow`'s form → `_grow`), [strings.md](.agents/ssot/strings.md) (`append_growing` → `_append_growing`, `list::grow` → `list::_grow`), [hashing.md](.agents/ssot/hashing.md) (line 17, the helpers and constants), [pools.md](.agents/ssot/pools.md) (`Slot<T>` → `_Slot<T>`), [benchmarks.md](.agents/ssot/benchmarks.md) ("an exported `volatile` sink" → `_sink`), [std-fmt.md](.agents/ssot/std-fmt.md) (`FloatFormat` → `_FloatFormat`).
    - [ROADMAP.md:53](ROADMAP.md#L53): delete the item.

16. **Verification**, as `## Verification` lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/collect.cpp` |
| Modify | `tests/run/wildcard_imports/geo.cove`, `tests/run/wildcard_imports/main.cove`, `tests/run/wildcard_imports/expected.txt` |
| Create | `tests/errors/wildcard_import_underscore/main.cove`, `tests/errors/wildcard_import_underscore/lib.cove`, `tests/errors/wildcard_import_underscore/expect` |
| Modify | `docs/spec.md`, `ARCHITECTURE.md`, `docs/tour.md`, `docs/rationale.md`, `docs/performance.md` |
| Modify | `lib/std/map.cove`, `lib/std/set.cove`, `lib/std/sort.cove`, `lib/std/list.cove`, `lib/std/string.cove`, `lib/std/hash.cove`, `lib/std/bench.cove`, `lib/std/test.cove`, `lib/std/pool.cove`, `lib/std/fmt.cove` |
| Modify | `lib/std/hash/crc32.x86_64.cove`, `lib/std/map/group/portable.cove`, `lib/std/map/group.aarch64.cove`, `lib/std/text/utf8/scan/portable.cove`, `lib/std/text/utf8/scan.x86_64.cove`, `lib/std/text/utf8/scan.aarch64.cove` |
| Modify (with the earlier plans) | `lib/std/io.cove`, `lib/std/mem/arena.cove`, `lib/std/string/search.x86_64.cove` |
| Modify | `tests/std/source/sort_test.cove`, `list_test.cove`, `pool_test.cove`, `string_test.cove`, `fmt_test.cove`, `hash/crc32_test.cove`, `tests/project/test_std_string.sh` |
| Modify | `docs/std/README.md`, `docs/std/map.md`, `docs/std/sort.md`, `docs/std/list.md`, `docs/std/string.md`, `docs/std/hash.md`, `docs/std/bench.md`, `docs/std/test.md`, `docs/std/pool.md` |
| Create | `.agents/ssot/std-internal-names.md` |
| Modify | `.agents/ssot/README.md`, `wildcard-imports.md`, `maps.md`, `sorting.md`, `containers.md`, `strings.md`, `hashing.md`, `pools.md`, `benchmarks.md`, `std-fmt.md`, `ROADMAP.md` |

---

## Expected Behaviour

Unit-testable through `make test`:

- `import geo { * };` with geo's `int _internal = 6;`: `geo::_internal` reads 6; `_internal` alone is `'_internal' is not declared (spec 2.4)` (the error test, with `_scratch`).
- `import lib { _scratch };` still binds `_scratch`: a list names any exported name (spec 2.5).
- A test file with `import lib { * };` gets no `_` name either, as it gets no static, and `lib::_scratch` reaches it.
- Every std behaviour test passes unchanged in every `make test` configuration (debug, `--release`, `-UNDEBUG`, UBSan, the wider instruction sets, AArch64 and RISC-V under QEMU): the renames change no generated instruction, and the `static constexpr` objects have the enumerators' types and values.
- `tests/std`'s `hash_test.cove` still names `hash::FOLD_LOW` and `hash::word`; `crc32_test.cove` names `crc32::_FOLD_512` and the `static` `crc32::FIXED_FOLD`; `list_test.cove` names `list::MIN_CAPACITY` and `list::_grow`.
- `test_std_string.sh` finds `std__string__String___append_growing` defined in `std__string.c` with no `__inline__` copy.
- Every whole-file `cove` block of the documents compiles: none names a renamed declaration.

Manual, in VS Code with the extension:

- In a file with `import std::map;`, `map::` offers `Map`, `Entry` and the passed-on `size_t` and `Error`, and no `_Table`, `_NOT_FOUND` or `TAG_SHIFT`.
- `sort::` offers `sort`, `search`, `heapsort`, `small_sort` (and the earlier plans' `sort_with`, `search_with`, `less`, `sort_stable…`), and none of the steps.
- On a `String s`, `s.` offers `append` and `reserve`, not `_append_growing`. Inside `lib/std/string.cove`, `self.` offers `_append_growing`.
- Hover on `_quicksort` inside `lib/std/sort.cove` shows its doc comment, and go to definition works.

---

## Verification

1. `make` (debug_checked, clang-tidy as a gate), then `make PROFILE=release`, each under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock` when other agents share the machine.
2. Size, from the worktree, against `main` at the plan's start:

    ```sh
    for d in src lib/std; do
      git diff -U0 main -- "$d" | grep -E '^[+-][^+-]' | grep -vE '^[+-]\s*$' |
        grep -vE '^[+-]\s*(//|/\*|\*)' | cut -c1 | sort | uniq -c | sed "s|^|$d |"
    done
    ```

    `src`: one `+` and one `-`. `lib/std`: the `+` count at most the `-` count.
3. Invariants:
    - `grep -rn 'exported only\|exported because' lib/std docs/std` prints nothing.
    - `grep -rnwE 'internal' docs/std/*.md` shows no table row of a declaration (the leaf and README text may say "internal").
    - For each old name of `## Public API`, `grep -rnw '<name>' lib/std tests/std/source` shows only the words the steps keep (comments in plain English, `crc32/portable.cove`'s own `read32` and `read64`).
4. `make test`, through the project's guard, which runs `tests/run/wildcard_imports`, the new error test, std's tests in every configuration, the document blocks, `test_std_string.sh` and `test_vscode.sh`'s doc-comment check (every renamed declaration keeps its comment).
5. Manual: the four completion and hover checks of `## Expected Behaviour`, in a project that imports `std::map`, `std::sort` and `std::string`.

---

## Documentation Impact

- Language: [docs/spec.md](docs/spec.md) 2.2 and 2.5, [docs/tour.md](docs/tour.md) (the `{ * }` paragraph), [docs/rationale.md](docs/rationale.md) Modules (**Why.** and **Not chosen.**), [ARCHITECTURE.md](ARCHITECTURE.md) item 3. [docs/from-c.md](docs/from-c.md)'s C-patterns row for `{ * }` and the README's feature list need no change.
- std: [docs/std/README.md](docs/std/README.md) gets the rule; the pages of step 14 lose their internal rows. No page, index line or `nav` entry is added.
- [docs/editors.md:283](docs/editors.md#L283) already says that names starting with `_` are offered only in their own file.

---

## Potential Challenges

- **A word that is also a name.** `grow`, `swap`, `partition`, `blocks` and `boundary` are English words in many comments: rename by the code forms (`grow(`, `swap<T>(`, `blocks(s)`) and read each comment hit before changing it.
- **A constant printed before what names it.** `std::bench`'s `VARIANTS_MAX` and `SAMPLES` size fields of the exported `Bench`, so the types header must define them first; Cove prints such constants in the order of what each names (spec 7.4). `make test`'s std run is the check.
- **A sibling plan's own text.** The earlier plans describe their steps by today's names. Their code is renamed here; their plan files in `plans/implemented/` are history and stay as written.
- **Target files not built on the host.** `group.aarch64.cove` and `scan.aarch64.cove` compile only in the AArch64 QEMU run of `make test`; if that run prints a `SKIP` line, build `tests/std` with `--cflag --target=aarch64-linux-gnu` through `cove check` to see their errors.

---

## Critical Files

- [src/sema/collect.cpp:451-482](src/sema/collect.cpp#L451): `WildcardName` and `add_wildcard_names`, the one compiler change.
- [docs/spec.md](docs/spec.md) 2.2, 2.5, 7.5 and 8.1: visibility, `*`, and the rules that make the internal names exported.
- [editors/vscode/completion.js:454](editors/vscode/completion.js#L454) and [524](editors/vscode/completion.js#L524): the `_` rule the plan builds on, unchanged.
- [lib/std/hash/crc32.aarch64.cove:17](lib/std/hash/crc32.aarch64.cove#L17): the `static constexpr` precedent.
- [lib/std/map.cove](lib/std/map.cove), [lib/std/set.cove](lib/std/set.cove), [lib/std/sort.cove](lib/std/sort.cove): the largest renames.
- [docs/std/README.md](docs/std/README.md): the rules every std module follows.
- The earlier plans in `depends-on`, for the names they add: [plans/std-stable-sort.md](plans/std-stable-sort.md) (Public API), [plans/std-string-builder.md](plans/std-string-builder.md), [plans/std-io-str.md](plans/std-io-str.md), [plans/std-arena-additions.md](plans/std-arena-additions.md), [plans/std-iteration-convention.md](plans/std-iteration-convention.md), [plans/std-text-speed.md](plans/std-text-speed.md).

---

## Non-Goals

- **Module privacy.** A program that writes `sort::_quicksort<int>(…)` compiles. Making it an error would need a rule for which modules may name a `_` name, and std's own modules name each other's.[^copies-and-statics]
- **Spec 9's private impl members.** The open question stays open: a `_` method is a convention, not module-private.
- **New modules.** The planners of `std-string-additions` and the new container modules follow `docs/std/README.md`'s rule; this plan renames nothing of theirs.
- **The leaves' interfaces**, `std::fmt::pow10` and its generator `tools/fmt/gen_pow10.py` included.
- **`std::test`'s `Case`, `report` and `run`.**[^test-entry]

---

## Addendum: The internal names, counted

Today's `main`, by `cove query outline` over every module of `lib/std` and the target files' text, compared with each module's reference page. "Static" is the `static constexpr` route, "`_`" the rename.

| Module | Names | Static | `_` |
|---|---|---|---|
| `std::map` | `Table`, `NOT_FOUND`, `TAG_SHIFT` (`Table`'s 11 functions and 6 fields go with it) | 1 | 2 |
| `std::sort` | 11 steps, 3 thresholds | 3 | 11 |
| `std::list` | `grow` | 0 | 1 |
| `std::string` | `String::append_growing` | 0 | 1 |
| `std::hash` | `read32`, `read64`, `rapid_finish`, `rapidhash_long`, `RAPID_MIX`, `RAPID_LAST` | 2 | 4 |
| `std::bench` | `sink`, 5 constants | 5 | 1 |
| `std::test` | 4 functions, 7 constants | 7 | 4 |
| `std::pool` | `Slot<T>` | 0 | 1 |
| `std::fmt` | `FloatFormat`, `DecimalText`, `Big` | 0 | 3 |
| `std::hash::crc32` (x86-64) | 15 fold constants, `Fold` and its 4 enumerators | 15 | 5 |
| public modules | **66** | 33 | 33 |
| `std::map::group` (portable, aarch64) | `LOW_BITS`, `HIGH_BITS` twice, `high_bits` | 3 | 1 |
| `std::text::utf8::scan` (portable, targets) | 10 error bits, `blocks` | 10 | 1 |
| leaves | **15** | 13 | 2 |
| **today** | **81** | 46 | 35 |
| earlier plans | `Builder::grow`, `FileWriter::flush_and_write`, `Arena::overrun`, 13 stable steps, 7 stable constants, `Kernel` and 3 enumerators | 7 | 20 |

Every other exported std name is documented for programs, or is one of the kept names of `### What stays public`.

## Implementation Notes

- **Scope.** The plan's Non-Goals leave the new container modules to `docs/std/README.md`'s rule and rename nothing of theirs; they merged before that rule existed, so the run that started this worker asked for the rule to be applied to them too, and they follow it here: `std::heap` (`_sift_up`, `_sift_down`, `_least_child`, whose "internal" row leaves `docs/std/heap.md`), `std::deque` (`_grow`, `_rotate_bytes`), `std::bitset` (`_words_for`) and its leaf `bitset::popcount` (`_Kernel` and its three enumerators; `LANES` and `BLOCK` `static constexpr`), `SegmentedList` in `std::list` (`_first_shelf_bits`, `_locate`, `_add_shelf`, `_free_shelves`) and `std::ordered` (`_Head`, `_Node<S>`, `_Inner<S>`, `_Tree`; `NODE_BYTES`, `MIN_SLOTS`, `MAX_HEIGHT` `static constexpr`). Two files the plan did not list hold names of the same kind: `string/search.x86_64.cove`'s `_ByteSet`, and `hash/crc32/portable.cove`'s `LANES` and `BLOCK`, now `static constexpr`. `sort::less` and `heap::ARITY` stay public, as documented. The user kept the rule on these modules (2026-12-09).
- **Kept.** `std::test`'s `Outcome` keeps its name and its `FATAL`, `FAILED` and `PASSED`: it is the result every check returns, which `docs/std/test.md` documents, so it belongs with `Case`, `report` and `run`.
- **Size.** `src`: 1 added, 1 removed. `lib/std`: 448 code lines added, 459 removed, against 9f13b20a, so no net growth; the plan estimated about 260 changed in place, and the rest are the new modules' names (`std::ordered`'s `_Head` alone is 69 uses). Two lines grew by one each where a rename passed 120 columns (`BitSet`'s `equals`, `_Node<S>`'s `slots` bound); elsewhere a constant's trailing comment that would pass 120 columns moved, verbatim, to the line above it.
- **ROADMAP.** The item the plan retires is deleted from `ROADMAP.md`.
- **ssot.** `.agents/ssot/std-internal-names.md` has a Decisions section for the user's 2026-12-06 decisions, beside its Plan choices and Known gaps.
- **Audit round 1.** The must-use diagnostics test of `std::list` still called `list::grow`, which `make test` caught; the call and its expected warning go, since the test covers the documented API. The invariant restored: no source or test outside `lib/std` names an old internal name, which a search of `tests/`, `bench/compare/source/`, `editors/` and `tools/` for each one, qualified or as a C name, now confirms; only the recorded perf fixtures `tests/profile/hello.cove-names` and `expected.cpuprofile` keep `append_growing`, as text the converter's test reads, not a name Cove resolves. The error test had a binary and names file left from a manual run; they go, as no error test keeps one. The rationale's Benchmarks listing now prints `std__bench___sink`, the name Cove writes. `wildcard-imports.md` records the `_` rule among its decisions, as the user's, with its summary lines.
- **Final audit round.** `ARCHITECTURE.md`'s Tests item named `count_failure`, now `_count_failure`; the same search over the documents found no other old name.
- **Manual check.** `## Verification` step 5's completion and hover checks were not done in VS Code, which this run has no window for. They rest on what this plan does not change, the extension's `isPrivate`, which hides a `_` name outside its file, and `reachedNames`, which hides a static (`editors/vscode/completion.js`), and on what `make test` checks: `cove check --index` still writes each renamed declaration with its doc comment (`test_vscode.sh`'s doc-comment check).

---

## Notes

[^precedent]: Searched for how std and its tools already mark a name internal. Fields use `_` throughout (`List`, `SmallList`, `String`, `Map`, `Pool`), and the extension's `isPrivate` hides any Cove name starting with `_` outside its file, after `.`, after `m::`, in import lists and in scope completion. Constants already use `static constexpr` where a file keeps one to itself ([lib/std/hash/crc32.aarch64.cove:17](lib/std/hash/crc32.aarch64.cove#L17), and plan std-text-speed's `FLAGS_KERNEL`). Functions that only their module's own C code calls are already `static` (fmt's helpers). The two marks fit the two cases the plan meets, so no new mechanism is introduced.

[^languages]: C++: an `inline` function or template in a header can only call what the header declares, so libstdc++ and libc++ name their internals with reserved spellings (`std::__introsort_loop`, `_M_impl`) and other libraries keep a `detail` namespace; C++20 modules let an exported template reach unexported names. Rust: a generic function may call private items, since privacy is a name rule and monomorphization emits the private symbols the copy needs; items that a macro's expansion must name are `#[doc(hidden)] pub`, often in a `__private` module. Zig: a generic function is analysed in its defining file, so it calls the file's non-`pub` functions. Python: `_name` is internal by convention, and `from m import *` skips it. Cove's copies are C text in another translation unit, like C++'s headers, so the C++ library and Python conventions match how Cove already works.

[^copies-and-statics]: The alternative is a language change: let a copy use a `static` name of its module, as Rust and Zig do, and give each such static external linkage in the generated C, as a static a test file names gets today (`Symbol::is_reached`, [src/sema/lookup.cpp:297](src/sema/lookup.cpp#L297)). It needs, after name resolution, the set of statics that every body copied out of its module reaches, through `static inline` helpers, which would then need header copies of their own so their calls still inline, and through `static` generics, whose copies would move into other modules. That is an estimated 60 to 100 lines in `src/` against this plan's one. It would still leave the internal types (a struct cannot be `static`) and the internal methods (spec 9's open question on private impl members) needing a convention, so `_` is needed either way, and the language change would only replace it for functions and variables.

[^constexpr-copies]: Spec 7.5 allows a copy to use "a file-scope `constexpr` object its types header defines", and one that names only types and constants is defined there (spec 7.4). Checked on 2026-12-06 with `build/release/cove run` in a scratch project: a module with `constexpr size_t SHIFT = 57;` and `constexpr size_t NOT_FOUND = SIZE_MAX;`, a generic `pick<T>` and an exported `inline` function using both, called from another module, built and printed the right values; the types header held `constexpr size_t lib__SHIFT = 57;`. [lib/std/hash.cove:28](lib/std/hash.cove#L28)'s comment, which says the constants must be enumerators, predates that rule.

[^leaf]: A leaf is imported by one module and passed on to nobody, and its target files share its `portable` submodule's tables and helpers by design ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)). Renaming that interface with `_` would only mark the whole leaf internal, which its place and its docs already say. `std::fmt::pow10`'s names are also written by `tools/fmt/gen_pow10.py`, which `make test` compares with the committed file.

[^test-entry]: `emit_c.cpp` writes `static const struct std__test__Case cases[]` and `return std__test__run(…)` into a test build's main, `c_printer.cpp` recognises `report` by name to wrap each check, and spec 7.8 and the rationale's Tests section print `std__test__report__inline__`. Renaming them would change three strings in `src/` and those documents for names no program types, and `docs/std/test.md` already tells test writers they are not for tests.

[^grow]: `list::grow` takes an allocator, a block and its sizes and returns the new block, and `String::reserve` calls it too. A program that wants a growable block uses `List<T>`, whose `reserve` and plan std-list-operations' `grow_for` are public. Keeping `grow` public is a one-row change to this plan if the user prefers it.

[^upper]: C reserves identifiers that start with `_` and a capital letter, but the generated C never spells a Cove name bare: a scratch module with `struct _Table`, `enum _Fold { _NO_FOLD, _FOLD_128 }` and a `_twice` method called from an exported `inline` function printed `struct lib___Table` and `lib___FOLD_128` (a function `_helper` prints `lib___helper`), and built under `-pedantic-errors -Werror -Wall -Wextra -Wmissing-prototypes -Wmissing-declarations` (2026-12-06). Spec 3.6's collision check covers the rare clash a leading `_` could make after mangling.

[^index]: The index writes each declaration with a field that says whether it is static ([src/sema/index.cpp:106](src/sema/index.cpp#L106)), and the extension's `reachedNames` and `membersAt` filter statics and `_` names for completion. Leaving names out of the index would break hover, definition and references inside std, and `cove query` answers for std's own files, so the filter stays where it is.
