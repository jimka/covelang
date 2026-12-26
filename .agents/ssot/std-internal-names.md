# Internal names

std's internal names are `static` (constants `static constexpr`) where they can be, else start with `_`; `{ * }` skips `_` names; completion hides them; the API reference leaves them out.

## Decisions

Internal names (user decisions, 2026-12-06, "go with the recommendations", `plans/implemented/std-internal-names.md`): std hides the names programs are not meant to use by a convention, not a language change; `import m { * };` skips a name starting with `_` (spec 2.2, 2.5); `list::grow` becomes internal and leaves `docs/std/list.md`.

The new container modules too (user decision, 2026-12-09): `std::heap`, `std::deque`, `std::bitset` with `bitset::popcount`, `SegmentedList` and `std::ordered`, which merged before the rule, follow it like every other module, although the plan's Non-Goals had left them out.

## Plan choices

Not the user's; open to change (`plans/implemented/std-internal-names.md`):

- One rule for every std module: a name programs are not meant to use is `static` when nothing outside its module's own C file uses it, and a constant is a `static constexpr` object, which a copy of an `inline` or generic function may still use (spec 7.5). Otherwise it starts with `_`: a function, method or variable that such a copy, another std module or a target file uses, every internal type, since a struct, union or enum cannot be `static`, and the enumerators of an internal enum. A constant another module names stays an enumerator, renamed: `map::_NOT_FOUND`, which `std::set` compares with. A `_` type's fields and methods keep their names (`_Table::find`, `_Tree::grow`), and its `_` comes before its capital. The precedents are std's private fields (`_data`, `_len`) and `static constexpr size_t WORD` in `lib/std/hash/crc32.aarch64.cove`.
- `*` skips a `_` name in every module, a test file included, as it skips a static; `m::_name` and a list still reach it. Completion already offered a `_` name only in its own file, and `cove check --index` and `cove query` keep every name, so hover, definition and references inside std stay exact.
- A leaf module's interface to the module that imports it, and its target files' shared tables and helpers, keep their names (`group::match`, `portable::FIRST_HIGH`, `portable::same_bytes`, `pow10::POW10_SIGNIFICANDS`); inside a leaf, the rule applies to the names one file uses for itself (`_Kernel`, `_ByteSet`, `_blocks`, `_high_bits`, the `static constexpr` tables' bits and fold constants).
- What stays public although it looks internal: `std::test`'s `Case`, `report` and `run`, which the C that `cove test` generates names, and its `Outcome` with `FATAL`, `FAILED` and `PASSED`, the result every check returns; the constants and functions the reference pages document (`hash::FOLD_LOW`, `hash::FOLD_HIGH`, `hash::folded_multiply`, `hash::word`, `list::MIN_CAPACITY`, `list::FIRST_SHELF_BYTES`, `string::INLINE_CAPACITY`, `NOT_FOUND` of `std::string` and `std::bitset`, `bitset::WORD_BITS`, `bitset::SUBSET_BLOCK`, `deque::MIN_CAPACITY`, `heap::ARITY`, `arena::ALIGNMENT`, `arena::GUARD_SIZE`, `fmt::BUFFER_SIZE`, `sort::heapsort`, `sort::small_sort`, `sort::less`, `Arena::grow_top`, `List::grow_for`, `Builder::spare` and `Builder::commit`).
- The API reference lists no `static` or `_` name, nor a declaration with a `_` part in its name (`plans/implemented/std-api-reference.md`); a cost that needs an internal step describes it in words ("nested partitioning calls", "a shelf lookup"). A public declaration's doc comment names no internal name either, as `docs/conventions.md` (Examples and Markdown) says, since the reader of a public page cannot look it up (`plans/implemented/std-code-conventions.md`); `gen_api.py --doc-format`, which `make test` runs, names each code span that does (user decision, 2026-12-15, [API reference](api-reference.md)).

## Known gaps

- A `_` name is a convention: a program that names one, `sort::_insertion_sort<int>(…)`, compiles (`gap:private-name-compiles`), and spec 9's question of private impl members stays open.
