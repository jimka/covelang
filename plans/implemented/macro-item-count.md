# Items a C Macro Gives a Brace List — Implementation Plan

## Overview

With `#define MANY 1, 2, 3` in a C header, `int a[] = { MANY };` has 3 elements in C and 1 in Cove. A slice of `a` silently gets length 1, and `a[0:3]` is a false error. The gap is recorded as `gap:length-of-a-macro-of-several-items`.

After this change Cove asks libclang for the length of an array whose brace list it cannot count itself. A struct's brace list has the same cause and a worse effect, a false error on valid code: `struct R r = { ROW };` with `#define ROW 1, "abc"`. Cove stops following such a list and says so where it matters.

The change is in `src/sema/`: [check_type.cpp:505](../src/sema/check_type.cpp#L505), [check_compose.cpp:365](../src/sema/check_compose.cpp#L365) and [check_operands.cpp:306](../src/sema/check_operands.cpp#L306). Line numbers are those of `feature/std-release-checks` (a34b2a8d6).

**Size budget (hard), net lines in `src/`:** 40 without comments and blank lines, 65 with them. A working prototype takes 38 and 60. If a count passes its limit, stop and report.

---

## Architecture Decisions

### One check tells which items may be several

`Checker::may_be_several(Expr *value)` answers for every reader. It is true when the item uses a macro and one of these holds:

- the expansion, not enclosed in parentheses, has a comma at its top. `Grouped::hold` in `check_operands.cpp` already knows this (`COMMA_HOLD`), from libclang's reading of the header;
- the item is a macro's name or call and C reads no value in it, as for `{ 1, 2 }`, `[5] = 1` or nothing at all.

| Item | May be several | Why |
|---|---|---|
| `x + 1` | no | no macro |
| `ONE`, `SUM` (`1 + 2`) | no | a value without a comma |
| `(MANY)`, `f(MANY)`, `c ? MANY : 4` | no | the comma is enclosed |
| `MANY`, `1 + MANY`, `ID(MANY)`, `TWICE(x)` (`x, x`) | yes | a comma at the top |
| `PT(1)` (`{ 1, 1 }`), `EMPTY`, `AT5` (`[5] = 1`) | yes | no value |

A list without a macro costs one walk over its items, and a list of ordinary constants asks nothing.

### libclang gives the length Cove cannot count

`completed_array` counts items as today. Where it finds no length, it now calls a new function, `asked_length`, which asks one question about the whole list.[^commas] An item that may be several, and each designator, stands there as the program writes it (`written_constant`). Any other item is `{}`, which C23 takes for an element of any type.

```c
// int b[] = { ONE, MANY, [N] = 5 };
int __cove_object__[] = { {}, MANY, [N] = {}, };
```

The precedent is `initializer_answer` ([check_macros.cpp:638](../src/sema/check_macros.cpp#L638)), which asks `T __cove_object__ = use;` in the same frame. The reader of the answer needs no change.

The question also answers two cases that were left untold without any macro: a designator's index Cove does not compute, and an item that continues inside an element, `{ [1].x = 1, 2 }`.

### A length nobody can tell stays untold

`asked_length` gives no length when the element's type depends on a type parameter, when the question cannot be written, or when C rejects it, as for a macro that calls a Cove function. The array then has `SemType::untold_length`, as today. A slice of it takes its length from C's `sizeof`, and `a[0:3]` is checked when the program runs. Nothing new is needed there.

### `whole_item` loses its special case

`whole_item` returned an item of unknown type so that `completed_array` would leave the length untold. The question covers that case, so the `only` and `untold` lines go.

### Cove stops following a struct's list after such an item

In a struct, the items after `MANY` go to members Cove cannot name. `place_value` then sets `InitCursor::lost` with a reason, the existing way to say so. The item itself is not checked against the one member either, because its type is only that of the last value.[^place]

Two cases keep their place:

- **An array's own list:** every element has the same type, so the place does not matter.
- **An aggregate that a macro fills:** `fills_whole` has libclang's word that the macro is one initializer, as for `PT(1)`.

`braced_fix`, which writes the braces an error suggests, returns false at an item that may be several. The error then shows `{ PAIR, … }`; today it suggests `{ PAIR, 3 }`, which is wrong.

---

## Internal Structure

`check_operands.cpp`, after `holds_together`; a member of `Checker`, as it checks the item:

```cpp
bool Checker::may_be_several(Expr *value) {
    return uses_macro(value) &&
           ((is_unknown(check_expr(value)) && macro_name(value) != nullptr) || grouped(value).hold == COMMA_HOLD);
}
```

`check_type.cpp`, `asked_length(const SemType *element, const Initializer &list)`, returning `std::optional<uint64_t>`:

```cpp
MacroQuestion question;
question.standing = true;
question.locals = "    " + std::string(UNTOLD_VALUE) + "\n";
question.block(type_param_in(element));
// per item: check_expr each index; ".field" or "[index]" per designator; " = ";
// written_constant(value, question) if may_be_several(value), else "{}"; ", "
add_cove_tags(element, true, question);
// nullopt if question.blocking is set
std::string object = "    " + c_declaration(element, "__cove_object__[]", true) + " = { " + items + "};\n";
// ask question.in_function(CQuestion::Kind::Value, object, question_parameters()); the length of answer.value
```

`c_declaration` must get the element's type and the name `__cove_object__[]`. With the array's type it writes the length `[1]`, and the answer is 1 without an error.

`place_value`, inside the branch that accepts an item, before `advance(frame)`:

```cpp
bool element = cursor.frames.size() == 1 && frame.element != nullptr;  // all of one type, wherever it stands

// A macro C takes as the initializer of an aggregate (fills_whole) is one item.
if (item != nullptr && !element && (scalar || !is_unknown(item)) && may_be_several(value.expr)) {
    cursor.lost = "the item on line " + … + ", '" + written(value) + "', may be more than one to C";

    return nullptr;
}
```

`scalar` is `takes_one_item(sub)`, computed once before the branch.

---

## Ordered Implementation Steps

1. **Start** from the tip of `feature/wrong-pointer-type-error` once it is finished, else from `feature/std-release-checks`. This plan touches neither `judge_conversion` nor `check_conversion`.
2. **Tests first.** Add `tests/run/macro_items/` (`main.cove`, `items.h`, `expected.txt`) and `tests/diagnostics/macro_items/` with the cases of Expected Behaviour. Run both on the unchanged compiler and see them fail with the lengths and errors listed there under "Today".
3. **`check_internal.h`:** declare `asked_length` and `may_be_several` after `completed_array` (line 867).
4. **`check_operands.cpp`:** add `may_be_several`.
5. **`check_type.cpp`:** add `asked_length` before `completed_array`. In the loop of `completed_array`, an item that may be several leaves no length. After the loop, a brace list without a length gets `asked_length(type->base, *init)`. Update the function's comment: untold only where the question has no answer.
6. **`check_compose.cpp`:** remove the special case of `whole_item` and its words in the comment. Change `place_value` and `braced_fix` as above.
7. **`tests/diagnostics/incompatible_conversions`:** line 169 casts a `struct Pt (*)[2]` to a union whose member points to 3. Its warning becomes the exact error `cannot cast 'struct Pt[2] *' to 'union Pts'`. Rename the variable `untold_place` to `wrong_length`, and update `expected.txt`.
8. **Gap:** remove the entry in `.agents/ssot/brace-lists.md` (line 25) and the case in `tests/gaps/brace-lists.txt`. Check: `grep -rn 'length-of-a-macro-of-several-items' .agents tests` finds nothing.
9. **New gap, found here:** in `.agents/ssot/macro-calls.md`, record that `add(PAIR)` with `#define PAIR 1, 2` is the error "takes 2 arguments, but 1 was given", though C takes it. Name it `gap:macro-of-several-arguments` and add its case to `tests/gaps/macro-calls.txt`.
10. **Documents:**
    - `docs/spec/5-composition.md` 5.5: add an item that may be several by its macro to the paragraph "Where Cove cannot tell whether an item …".
    - `architecture/4-type-checker.md`: lines 86 and 140 (when a length is untold, and `whole_item`), line 142 (`place_value`).
    - `.agents/ssot/conversions.md` line 39: the same words about untold lengths.
    - `.agents/ssot/brace-lists.md`, plan choices: one line saying that a list Cove cannot count is asked about whole, and that a struct's list is not followed after an item that may be several.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/run/macro_items/main.cove`, `items.h`, `expected.txt` |
| Create | `tests/diagnostics/macro_items/main.cove`, `items.h`, `expected.txt` |
| Modify | `src/sema/check_internal.h`, `check_operands.cpp`, `check_type.cpp`, `check_compose.cpp` |
| Modify | `tests/diagnostics/incompatible_conversions/main.cove`, `expected.txt` |
| Modify | `tests/gaps/brace-lists.txt`, `tests/gaps/macro-calls.txt` |
| Modify | `.agents/ssot/brace-lists.md`, `macro-calls.md`, `conversions.md` |
| Modify | `architecture/4-type-checker.md`, `docs/spec/5-composition.md` |

---

## Expected Behaviour

`items.h` defines `MANY` (`1, 2, 3`), `ONE`, `PAIR` (`1, 2`), `EMPTY` (nothing), `TWICE(x)` (`x, x`), `ID(x)`, `ROW` (`1, "abc"`), `struct pt { int x; int y; }`, `PT(a)` (`{ a, a }`), `PTS` (`{ 1, 2 }, { 3, 4 }`), `AT5` (`[5] = 1`), `TRAIL` (`1, 2,`), `VERSION` (`"1.2"`) and `CALLS` (`twice(1), 2`).

**Lengths** (`tests/run/macro_items`): print the length of a slice beside `sizeof(a) / sizeof(a[0])` for each; both must be the number given.

| Initializer | Today | Right |
|---|---|---|
| `int a[] = { MANY };`, also `static`, a compound literal, and in a generic body | 1 | 3 |
| `{ ONE, MANY, 5 }` | 3 | 5 |
| `{ [4] = MANY }`, `{ [BLK] = MANY }` with a local enumerator `BLK` of 2 | 5, 3 | 7, 5 |
| `{ 1 + MANY }`, `{ TWICE(local) }`, `{ ID(MANY) }` | 1 | 3, 2, 3 |
| `struct pt p[] = { PTS };` | 1 | 2 |
| `T a[] = { TWICE(v) };` in a generic body, sliced | 1 | 2 |

Each must stay as it is: `{ AT5 }` 6 and `{ TRAIL }` 2 (left untold today, so right only when the program runs), `{ (1, 2) }` 1, `{ PT(1), PT(2) }` 2, `{ VERSION }` as `char[]` 4, `{ L"abc" }` 4, `{ c ? MANY : 4 }` 1, `int z[3] = { MANY }` 3.

**Structs** (`tests/run/macro_items`): with `struct R { int a; const char *b; }`, `R r = { ROW };` fills both members. Today it is the false error "cannot convert 'char *' to 'int'".

**Messages** (`tests/diagnostics/macro_items`):

- `a[0:3]` of `{ MANY }` is accepted. `a[0:4]` is the error "'[0:4]' is not within the 3 elements of 'int[3]'".
- `S s = { PAIR, "y" };`, `struct S { int a; int b; Str c; }`: the warning "Cove cannot tell which member or element this item initializes …: the item on line N, 'PAIR', may be more than one to C" at `"y"`. Today it is a false error.
- `N n = { PAIR, 3 };`, `struct N { struct pt p; int z; }`: the brace error shows `{ PAIR, … }`.
- `const char *t[] = { TWICE("a"), "b" };`: no message.
- `struct Q { struct pt p; Str s; }`, `Q q = { PT(1), "abc" };`: no message.
- `int a[] = { CALLS };`, `twice` a Cove function: `a[0:9]` gives no message, as the length is untold.

---

## Verification

- `free -m`: MemAvailable above 6 GB, then `make PROFILE=release`.
- `make test ONLY='run/macro* run/brace* run/array* diagnostics/macro* diagnostics/inner_braces diagnostics/incompatible_conversions gaps/* docs/spec*'` while working.
- `make test ONLY='run/* errors/* diagnostics/* gaps/* std project/test_c_header* project/test_index*'` before the audit. With the prototype, `run/*`, `errors/*`, `diagnostics/*` and `gaps*` gave 705 passes and 2 failures, the changes of steps 7 and 8.
- Size: `git diff --numstat <start> -- src/`.
- Time: `cove check` of a file with 200 such lists, cold and warm.[^time]
- The full `make test`, and `make test-checked`, once on the tip of the stack.

---

## Potential Challenges

- **Items are checked earlier.** `completed_array` now checks each item that uses a macro while the declaration's type is being made. `decl_type` already keeps the array of no length as the type meanwhile, for an item that names its own array; `tests/diagnostics/inner_braces` (`own_name`) shows it.
- **Strict C flags.** `tests/run` compiles with `-Werror`, so a list with overridden initializers or excess items cannot stand there.

---

## Critical Files

- [src/sema/check_macros.cpp](../src/sema/check_macros.cpp): `initializer_answer`, the precedent.
- [src/sema/check_operands.cpp](../src/sema/check_operands.cpp): `Grouped`, `use_hold`, `grouped`.
- [src/sema/check_compose.cpp](../src/sema/check_compose.cpp): `fills_whole`, `whole_item`, `place_value`, `braced_fix`.
- [src/sema/check_constant.cpp](../src/sema/check_constant.cpp): `written_constant` and `standing_operand`.

---

## Non-Goals

- **Calls with a macro of several arguments,** `add(PAIR)`: a false error, but never silent. Step 9 records it.
- **Placing the items after such a macro in a struct:** Cove says it cannot tell, and a designator puts the place back.
- **Vector lists,** `float<4> v = { 1, MANY };`: already right in the prototype, since C fills the lanes.

---

## Notes

[^commas]: Counting the commas of the expansion would be a second rule beside C's. It is wrong for `[5] = 1`, for a trailing comma, for a string that fills the array and for an expansion with braces. libclang's length covers all of them, with designators before and after the macro.

[^place]: The comma expression `1, "abc"` has the type `char *` to libclang, so the item looked like a pointer given to an `int` member. For `PAIR, "y"` Cove placed `"y"` at the second `int`. The rule for conversions between pointers and numbers made both an error, in plan `integer-to-pointer-error`.

[^time]: Measured with the prototype, release build, a file of 200 lists each. The question's answer is kept in the header cache, so a warm run does not ask.

    | Lists | Cold before | Cold after | Warm, both |
    |---|---|---|---|
    | `{ M7, 7 }`, a macro of three items | 0.04 s | 0.34 s | under 0.01 s |
    | `{ C7, 7 }`, an ordinary constant | 0.04 s | 0.05 s | under 0.01 s |
    | `{ PT(1), PT(2), PT(3) }`, a brace list each | 2.53 s | 2.75 s | 0.02 s |

---

## Implementation Notes

- **`several_items` answers yes, no or cannot tell.** The plan had one `may_be_several`, which called an item several whenever libclang gave it no value. In a struct that refused valid code: with `#define CALL twice(4)` over a Cove function `twice`, `{ CALL, "call" }` stopped following the list, so `"call"` never became a `Str`. The same held for a macro that names a block-scope enumerator or a type parameter, and for `(int)MAX(v, 1.0)` in a generic body, where `grouped` takes a call without an answer for a comma. An array's length now needs a no, else libclang is asked about the list; a struct's list stops only at a yes. `Grouped::told` keeps a real comma apart from a call without an answer. `untyped` in `tests/run/macro_items` shows the four, and was seen to fail.
- **What that leaves,** in a struct, is a macro of several items that libclang gives no type, as `twice(1), 2` or `.a = 1, .b = 2`: it counts as one item, as before this plan (`gap:several-items-of-an-untold-macro`).
- **`braced_fix` asks before it opens a brace,** so the error shows `{ PAIR, … }` as planned.
- **A list whose question C rejects has no length to Cove,** also where it had a right one before, as `{ CALL, 2 }`: `a[0:3]` of it is now checked when the program runs, and a cast of its address to a union warns that Cove cannot tell the length.
- **`docs/spec/7-1-supported-c.md` changed too.** Its paragraph on casts named the lists whose length Cove does not compute, which are now fewer.
- **A macro's name without a type is no answer either (audit, round 1).** `Grouped::told` was false only for a call that C rejects, so with `#define TWO_CALLS twice(1), 2` the items `(int)TWO_CALLS` and `!TWO_CALLS` counted as one, and so did a joined string, `"x" NAMES`. Invariant: `grouped` answers for every macro in the item that nothing encloses, or says that it cannot. Only `several_items` reads `told`, so nothing else changes. `cast`, `not`, `enumerators` and `joined string` in `tests/run/macro_items` were seen to fail.
- **What is said after a place Cove lost (audit, rounds 1 and 2).** `B b = { PAIR, ones };` with a slice as the third member gave the slice length 0 without a message, where the base had a false error. In a generic body, `G<T> g = { 1, ones };` did so before this plan too. `positional_type` warned only for a string literal or a brace list. The first fix added arrays, and the second audit found pointers still silent and valid arrays of pointers warned about. The root cause was that the warning went by the item's form alone, not by what the item could reach. Now a brace list, an array or a pointer is warned about where the list's object has a member or element that is no scalar (`place_matters`). A struct of scalars gets no warning, for a string literal neither. Such members count also before the lost place. A type parameter may be an aggregate, so `Next<T> n = { 0, next };` with `struct Next<T> { T value; Next<T> *next; }` warns too, which is new: a string literal there did before. `arrays` and `generic` in `tests/diagnostics/macro_items` were seen to fail.
- **An index alone loses no place in an array.** Its elements have one type, so `designated_type` lets one place, `UNTOLD_INDEX`, stand in where Cove cannot compute the index. `Slice<int> v[8] = { [sizeof(struct s) / 8] = ones, twos };` gave the second slice length 0 without a message, before this plan too, and `Str` elements and brace lists of them were passed to C unconverted with a warning. `after_untold_index` in `tests/run/macro_items` was seen to fail; one warning of `tests/diagnostics/brace_list_places` is gone, as its item converts now. A first version took element 0 for it, so a message named the wrong element (audit); it now says `'[…]'`, as `after_untold_index` in `tests/diagnostics/macro_items` shows.
- **A pointer of the wrong type after a lost place** is left to clang, as spec 5.5 says of every such item.
- **What an item's value is does not make a length untold (audit, last two rounds).** `{ ENTRY(first), ENTRY(second) }` with `#define ENTRY(f) { #f, f }`, an ordinary table, lost its length: a question about a macro with `#` is inexact, and an inexact answer has no array lengths. Another module that sliced the table then failed in the C compiler, where the base built. A first fix let only `#` through, and a `[[nodiscard]]` function in such a table failed alike. The root cause was that `exact` mixed what may change a count, as a struct's layout, with what may not, as a value's text, attributes or place. The second kind now goes through `MacroQuestion::add_value`, which ignores it for a list being counted, but not in its designators, where a value decides the index. The list is written by `written_initializer`, like every other, and `MacroQuestion::counted` names it, so that no list inside it, as a compound literal in an index, is written with `{}`. It no longer writes a comma after the last item, which split the argument in `ITEM("one", (int[]){ 1 })`. An alignment that a macro takes as an index does change a count, `5` for `17` in `{ ALO(v) }` with `#define ALO(x) [__alignof__(x)] = 1`, so a list that names an object whose stand-in lacks attributes and reaches an `alignof` has no length to Cove (`MacroQuestion::unaligned`), as before this plan; an ordinary table with an aligned object keeps its own. `alignments_and_callbacks` in `tests/run/macro_items` shows both. `table::items`, `entries`, `place by a literal` and `table::commands` in `tests/run/macro_items` and `stringized` and `after_constant` in `tests/diagnostics/macro_items` show these.
- **A macro that only names a Cove function is one item.** `{ CALLBACK }` with `#define CALLBACK on_event` in an exported array had lost its length, so slicing it in another module was the C compiler's error, where the base built. `several_items` now takes such a macro for one in an array of pointers, by its definition, which names no other macro and has no `,`, `=`, `#` or `"`; `table::handlers` and `table::places` in `tests/run/macro_items` show it. A first version did so for every element, and `{ CALLBACK, CALLBACK }` for a struct of two function pointers had the length 2, where C gives 1 (review); `elided` shows it.
- **What stays worse than before** is the same for `{ HANDLER }` with `#define HANDLER CALLBACK`, `{ &CALLBACK }` and `{ (handler)CALLBACK }` (`gap:untold-length-of-an-exported-array`). Counting every such macro as one item would give `twice(1), 2` a wrong length without a message.
- **Lengths were compared with C's** on 4320 random lists, from about 60 kinds of items for `int`, `struct pt` and `const char *`: each slice was as long as `sizeof` says.
- **`src/` grew by 77 lines net in all.** The budget was 65, which the coordinator raised to 77 for the two items above on alignments and on Cove functions.
