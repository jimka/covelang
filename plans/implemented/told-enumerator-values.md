---
depends-on: [enumerator-values]
---

# Told Enumerator Values — Implementation Plan

## Overview

For `enum Sized { WORD = sizeof(int) }`, hover says "value unknown", and an `[[exact]] long` parameter refuses `WORD`. Cove already asks libclang for this value, 4, but uses it only to choose the enum's type. This plan makes libclang's value the enumerator's value for every reader.

The change is in one function, `Checker::written_value` ([src/sema/check_constant.cpp:926](../src/sema/check_constant.cpp#L926)). All readers get the value through the functions they call today.

**Size budget (hard), `src/`:** at most **25** added lines, comments and blank lines included. About 8 are code. If the limit is passed, stop and report.

Line numbers are those of branch `feature/simplification-docs` at 0e084d79, the base of this plan.

---

## Wrong Results Today

Each row was run with the release build of the base.

| # | Program | Today |
|---|---|---|
| 1 | `enum { WORD = sizeof(int) }`; index | `-`, `Cove does not evaluate the value of 'WORD'` |
| 2 | `enum { W = ID(WORD) }`, with `#define ID(x) (x)`; index | 4, so the macro call has the value and its argument does not |
| 3 | `take_long(WORD)`, with an `[[exact]] long` parameter | error: Cove cannot tell the value |
| 4 | `float<4> v`; `v[WORD]` | no error, though lane 4 is past the last |
| 5 | `char buf[WORD]`; `buf[1:9]` as a slice | no error, though the array has 4 elements |
| 6 | `int f(int a = WORD)` | error: the default is no constant Cove knows |
| 7 | `enum { OV = (int)sizeof(int) + 2147483647, X = ID(OV) }`; index | `X` is -2147483645, though C leaves the sum undefined |

---

## Architecture Decisions

### The editor's index and `[[exact]]` use libclang's value

This is a user decision (2026-12-26, "Sure, for now"). It is decided and open to change.[^apart]

### The value is set where it is made

`written_value` stores libclang's answer as the enumerator's `value`, with state `Known`. Readers keep calling `constant_value`, or reading `enum_values(…)[i].value`. No reader gets a rule of its own. The precedent is `Checker::called_constant` ([src/sema/check_constant.cpp:618](../src/sema/check_constant.cpp#L618)), which does the same for a macro's call.

The rule this changes is "an enumerator has a value only if Cove evaluates it". These places read it, and each is right without an edit:

| Reader | File | Effect for `WORD` |
|---|---|---|
| `keep_enum_values`, then the index's `value` lines and the "add missing cases" action | `check_constant.cpp`, `index.cpp`, `fixes.cpp` | the value 4; the action is offered |
| `next_value` | `check_constant.cpp` | an enumerator after `WORD` is 5 |
| `fits_as_constant`, `check_exact_branches` | `check_exact.cpp` | judged by value |
| `check_tag` | `check.cpp` | a value the fixed type does not hold is Cove's error |
| `passed_default` | `check.cpp` | `WORD` may be a default |
| `constant_count` | `check_type.cpp`, `check_compose.cpp`, `check_copies.cpp` | array lengths, designators and bit-field widths are known |
| slice bounds, lanes and columns, null pointer constants | `check_expr.cpp` | checked |
| `broken_need` | `check_copies.cpp` | a copy's `static_assert(WORD == 5)` is judged |
| `object_value` | `check_constant.cpp` | `constexpr int K = WORD;` has a value |
| `decides_late` | `check_infer.cpp` | none: it reads only whether there is a constant |

### Which values count

All three must hold:

1. Cove itself gives the value no answer: `constant_value` returned `None` or `Unevaluated`. A value C leaves undefined, or leaves to the implementation, keeps that reason.
2. libclang gives an integer constant, so `in_c` is set.
3. `exact` is set: the question held everything as the program has it, and the value does not depend on where it stands.[^exact]

| Value | Result | Why |
|---|---|---|
| `sizeof(int)` | 4 | |
| `sizeof(int) == 4 ? 7 : 8` | 7 | |
| `sizeof(struct tm)`, a header's struct | its size | |
| `sizeof(struct Pair)`, a Cove struct | cannot tell | a question leaves out a Cove tag's alignment and packing |
| `sizeof(table) / sizeof(table[0])`, a Cove variable, in a function | cannot tell | the question holds a stand-in for the variable |
| `sizeof(char[300])` | cannot tell | the question writes an array type by its lowered type |
| `sizeof(T)`, `T` a type parameter | cannot tell | the question is not asked |
| `sizeof(int) + __LINE__` | cannot tell | the value depends on its place |
| `2147483647 + 1` | undefined | Cove's own reason stays |
| `(int)sizeof(int) + 2147483647` | cannot tell | C leaves it undefined (next decision) |

An enumerator without `= e` continues the one before it, with the same result and reason.

The value is the one of the build's target and flags, as a header macro's is.

### An overflow gives no value

clang folds an overflow in an enumerator to the wrapped number and only warns. So the third condition must also refuse a value C leaves undefined.

The probe that sets `answer.fixed` becomes a `constexpr` object with the value as its initializer. clang rejects such an initializer when it overflows, shifts out of range or is no constant expression. The probe replaces today's one, so there is no new question and no new flag.[^constexpr]

### What hover shows without a value

The text stays: `value unknown: Cove does not evaluate the value of 'PAIR'`. The sentence is true for every "cannot tell" row above.

### What an `[[exact]]` parameter accepts and reports

- A told value is judged like any constant. `take_long(WORD)` passes. `take_bool(WORD)` is an error that names the constant 4.
- A value that cannot be told is judged as today. It passes for a parameter of its own type, and is the "cannot tell" error for any other.

### No more questions

The checker already asks for each value Cove does not evaluate, in `cove check` and with `--index` alike. No question is added. One is saved for a later enumerator such as `TWO = WORD * 2`, which Cove now computes. In std and its tests one enumerator is affected, `INLINE_CAPACITY`, which becomes 22.[^cost]

---

## Internal Structure

The end of `written_value`. The probe goes on one line of its own, since an error drops the probe on its line:

```cpp
// before: "    " + computed_length_type("!~(" + text + ")") + " *__cove_fixed__; }\n"
"    constexpr __auto_type __cove_fixed__ = " + text + "; }\n"
```

```cpp
made.exact = question.told_exactly() && answer.fixed;

// Where Cove gives no answer of its own, libclang's is the value, if it is the program's wherever it stands.
if (made.exact && made.in_c.has_value() && made.value.state == State::Unevaluated) {
    made.value = known(*made.in_c, made.type);
}
```

`made.value.state` is `Unevaluated` there for both `None` and `Unevaluated`, as the initializer of `made` maps the first to the second.

---

## Ordered Implementation Steps

1. **Tests first.** Add the rows of `## Expected Behaviour` to `tests/diagnostics/enum_values/main.cove` and `tests/project/test_index.sh`. Check: `make test ONLY='diagnostics/enum_values project/test_index'` fails on them.
2. **`src/sema/check_constant.cpp`, `written_value`.** Make the two edits of `## Internal Structure`. Leave the same probe in `constant_answer` (line 602) as it is. Check: `grep -c '__cove_fixed__' src/sema/check_constant.cpp` gives 2.
3. **Comments in the same file.** In `written_value`'s doc comment, say that libclang's value is the enumerator's when `exact` is set, and that the `constexpr` probe refuses what C leaves undefined. In the file's head comment, add that libclang tells an enumerator Cove does not evaluate.
4. **`src/sema/check_internal.h`, `EnumeratorValue`** (line 50). `value` is Cove's or, where `exact` is set, libclang's. `exact` also means that C defines `in_c`.
5. **`src/sema/c_headers.h`, `MacroAnswer::fixed`** (line 467). Add to the comment that an enumerator's probe is `constexpr __auto_type __cove_fixed__ = <value>;`. This comment is the only edit in the `c_headers` files.
6. **Documents**, as `## Documentation Impact` lists.
7. **Verify** as `## Verification` says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_internal.h` (comment) |
| Modify | `src/sema/c_headers.h` (comment) |
| Modify | `tests/diagnostics/enum_values/main.cove`, `tests/diagnostics/enum_values/expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec/7-13-exact-parameters.md` |
| Modify | `docs/build/editor-index.md`, `docs/std/test.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/exact-parameters.md`, `.agents/ssot/enum-types.md` |

---

## Expected Behaviour

All rows are automated.

**`tests/diagnostics/enum_values`.** Put these in a new function `told()` directly above `main`, and call it from `main`, so that no line in `expected.txt` moves. `struct Pair`, `ID`, `take_long` and `take_bool` exist there.

```cove
enum Told { WORD = sizeof(int), AFTER, PICK = sizeof(int) == 4 ? 7 : 8, ROW = sizeof(long) * 40 };
enum Untold { PAIR = sizeof(struct Pair), OVER = (int)sizeof(int) + 2147483647 };
enum Narrow : unsigned char { WIDE = sizeof(long) * 40 };
```

| Use | Expected |
|---|---|
| `take_long(WORD)`, `take_long(AFTER)`, `take_long(PICK)` | pass |
| `take_long((char)WORD)` | passes: the cast's value is 4 |
| `take_bool(ROW)` | error: the constant 320 |
| `take_int(PAIR)`, `take_int(OVER)` | pass: the parameter's own type |
| `take_long(PAIR)`, `take_long(OVER)` | error: cannot tell |
| `take_bool(ID(OVER))` | error: has type `int`; no value is named |
| `v[WORD]` with `float<4> v` | error: lane 4 is past the last |
| `WIDE` | error: `unsigned char` does not hold 320 |
| `static int with_default(int a = SPACE)`, at file scope | no error |

For the last row, declare `enum Space { SPACE = sizeof(int) }` and `with_default` above `told()`, with `SPACE` as the default, and call `with_default()` from `told()`.

**`tests/project/test_index.sh`**, the project `values` (line 1904). The two rows of `WORD` and `NEXT` change. Add two lines after `main`, a blank line first, so that `HELD` stands on line 23:

```cove
struct Two { int a; int b; }
enum Held { HELD = sizeof(struct Two) }
```

| Enumerator | `value` line |
|---|---|
| `WORD` | `value\|source/main.cove\|10\|5\|source/main.cove\|9\|6\|4\|` |
| `NEXT` | `value\|source/main.cove\|11\|5\|source/main.cove\|9\|6\|5\|` |
| `HELD` | `value\|source/main.cove\|23\|13\|source/main.cove\|23\|6\|-\|Cove does not evaluate the value of 'HELD'` |

---

## Verification

1. Keep the base's release build as the "before" compiler.
2. `make PROFILE=release`, then `make test ONLY='diagnostics/enum* diagnostics/exact* diagnostics/constant* diagnostics/slice* diagnostics/declaration_places run/exact_parameters run/declaration_places run/macro_initializers run/file_scope_later_types project/test_index* project/test_vscode'`.
3. With both compilers, over each program of `tests/run` and `tests/diagnostics`, and over `tests/std` with `--tests`, write the diagnostics, the generated C and the index, and `diff` them. Allowed differences:
    - a `value` line that has a value in place of `-`;
    - a diagnostic that such a value decides, as in the tables above;
    - in the generated C, the length of a slice made from an array whose length names such an enumerator: `4` in place of `sizeof (buf) / (sizeof (buf)[0] + !sizeof (buf)[0])`;
    - a `rewrite` line that adds missing cases;
    - no value where a macro's argument is an enumerator that overflows (row 7 of `## Wrong Results Today`).
4. `make api-docs` changes no file of `docs/api/`.
5. `make lint` passes, and `python3 tools/docs/prose_check.py` lists no new long paragraph in the changed documents.
6. By hand in VS Code: hover on `INLINE_CAPACITY` in `lib/std/string.cove`, or on the enum of a small project, shows the value.

---

## Documentation Impact

- **`docs/spec/7-13-exact-parameters.md`:**
    - "enumerators of Cove's enums": replace the last sentence, "Where a value is one Cove does not evaluate …". libclang tells such a value, and it is the enumerator's, as 4 for `WORD = sizeof(int)`. Name the exceptions: a value that reaches what the item on macro calls below excludes, one that depends on where it stands, and one C leaves undefined.
    - The cast rule: keep `(size_t)N`, and say that `N` is an enumerator without a value, as `N = sizeof(struct Pair)` with a Cove struct.
    - "Any other expression": `sizeof` itself stays no constant Cove evaluates. In the "cannot tell" list, replace "an enumerator `= sizeof(int)`" by `= sizeof(struct Pair)` with a Cove `struct Pair`. Do the same for the example of rule 3 at its end, `enum Sized { WORD = sizeof(int) }`.
    - The table: add the row `same<long>(l, WORD)` with `enum Sized { WORD = sizeof(int) }`, which passes, as the value is 4.
- **`docs/build/editor-index.md`** (line 181): the example line of `BYTES = sizeof(int)` ends in `|4|`. Say in the paragraph above that libclang tells a value such as `BYTES`, and that a Cove struct's `sizeof` gives `-` with the reason.
- **`docs/std/test.md`** (line 128): the example of what Cove cannot tell becomes an enumerator that is the `sizeof` of a Cove struct.
- **`ARCHITECTURE.md`**, item 4: the sentence on `EnumeratorValue` and the one on `written_value` say when libclang's value is also `value`, and name the `constexpr` probe.
- **`.agents/ssot/exact-parameters.md`:**
    - Decisions: "The index and `[[exact]]` use libclang's value for an enumerator Cove does not evaluate (user decision, 2026-12-26, "Sure, for now", so open to change; plan `told-enumerator-values`)."
    - The decision "A constant of the parameter's own type passes" stays. Its example becomes `sizeof` of a Cove struct.
    - Known gaps: "An enumerator whose value converts out of a signed type's range inside what only libclang evaluates, as `(int)(sizeof(int) * 1000000000u)`, has clang's value, while the same conversion of a constant Cove evaluates is an error."
- **`.agents/ssot/enum-types.md`:**
    - Line 28, "The index shows each enumerator's value": "value unknown" is shown where neither Cove nor an exact answer of libclang gives one.
    - Known gaps, which says "None known": an enumerator that reaches a Cove struct, union, enum or typedef, an array type, or a variable has no value in the index and for `[[exact]]`, though libclang gives its enum's type, since the question leaves out alignment and packing or holds a stand-in (`MacroQuestion::told_exactly`). Examples: `sizeof(struct Pair)`, `sizeof(table) / sizeof(table[0])`.

---

## Potential Challenges

- **The `constexpr` probe shares a line with something else.** libclang's reader drops every probe on a line with an error. `question.locals` ends in a line break, so the probe has a line of its own. Keep it so.
- **A new error in existing code.** An array, lane or default that names such an enumerator is now checked. The comparison in `## Verification` shows each one; every error must be a true one.
- **The plan `typed-macro-declarations`** changes the `c_headers` files too. This plan edits one comment there, so a conflict is resolved by keeping both texts.

---

## Critical Files

- [src/sema/check_constant.cpp:876](../src/sema/check_constant.cpp#L876) — `enum_values`, `next_value`, `written_value`, `enumerator_value`
- [src/sema/check_constant.cpp:618](../src/sema/check_constant.cpp#L618) — `called_constant`, the precedent
- [src/sema/check_internal.h:145](../src/sema/check_internal.h#L145) — `MacroQuestion`, `told_exactly`
- [src/sema/check_exact.cpp:288](../src/sema/check_exact.cpp#L288) — `fits_as_constant`
- [src/sema/c_headers.cpp:4594](../src/sema/c_headers.cpp#L4594) — where an answer's `fixed` is read
- [plans/implemented/enumerator-values.md](implemented/enumerator-values.md) — the plan that made the question

---

## Non-Goals

- **`sizeof` of a Cove struct, a variable or an array type.** The question would have to write alignment, packing and each variable's type as the program has them. That is a change to `MacroQuestion` in `check_macros.cpp`, for macro calls too. Until then these say that Cove cannot tell.
- **`constexpr` objects.** `constexpr int N = sizeof(int);` is not asked about today, so a value would cost a question per object. `constexpr int K = WORD;` gets its value at no cost.
- **`sizeof(int)` written as an `[[exact]]` argument.** It is judged by its type, as today.
- **The same overflow in a macro's call,** as `ID(2147483647 + 1)`. Its question is `constant_answer`'s.

---

## Notes

[^apart]: The plan `enumerator-values` kept the two apart for one reason: the user had decided on 2026-12-17 that a constant Cove does not evaluate passes `[[exact]]` only by its own type, and spec 7.13 said that Cove does not evaluate `sizeof`. Using libclang's value changes which arguments pass, so that plan left it as a question for the user. Cost was no reason, as the question is asked anyway. The other worries are answered by data the value already carries: `exact` covers its place and what the question leaves out, a type parameter blocks the question, and the target is the build's own, as for a header's macros.

[^exact]: `exact` is seen on the base through a macro call, which takes it over from its argument. With `#define ID(x) (x)`, the index gives `ID(E)` a value for an `E` of `sizeof(int)`, `sizeof(int) == 4 ? 7 : 8`, `sizeof(long) * 40`, `sizeof(struct tm)` and `3 * sizeof(size_t) - 2`. It gives none for `sizeof(struct Pair)`, `sizeof(table) / sizeof(table[0])`, `sizeof(char[300])` and a value with `__LINE__`.

[^constexpr]: Run with clang 20 and `-std=c23`. `constexpr __auto_type x = …;` is accepted for `sizeof` arithmetic, `offsetof`, `?:`, `_Generic`, `(int)2.5 + 3`, `1 || INT_MAX + 1` and `0 ? INT_MAX + 1 : 4`. It is rejected for `(int)sizeof(int) + INT_MAX`, `1 << 40`, `-1 << 3`, and for `(size_t)&((struct S *)0)->l`, which clang folds as an extension and which now cannot be told. Today's probe accepts the first, which is why the index shows -2147483645 for `ID(OV)`. Repeating Cove's own overflow rules over expressions it does not evaluate was rejected, as it would be a second evaluator.

[^cost]: `cove check --tests --index` on `tests/std` prints one `value` line with `-`, for `INLINE_CAPACITY = 3 * sizeof(size_t) - 2`. The text of each question changes, so a filled header cache asks each once more after the update.

---

## Implementation Notes

- The audit (one round) found a wrong value told as exact: a macro that forms a name with `##`, or puts an argument after `struct`, was asked about with the header's name where the program reads a block's. The fault was older for a plain call, `Q = TSZ(foo)`, and gave a slice a wrong length without a message. `Resolver::note_hiding_locals` now records the block's names that hide a header's with the other names an expansion reads, so every question declares them (`tests/run/macro_hidden_names`). This adds about 45 lines in `src/sema/resolve.cpp`, beyond the plan's budget of 25; the plan's own part is 21.
- A shift into the sign bit and a step that C leaves to the implementation keep the compiler's value where only libclang evaluates the constant: a known gap in `.agents/ssot/exact-parameters.md`.
