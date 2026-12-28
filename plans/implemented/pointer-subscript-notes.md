---
depends-on: [container-indexing]
---

# Errors That Name `(*p)[i]` — Implementation Plan

## Overview

With `List<int> *p`, `p[i]` is C's subscript: the list at position `i`, counted from `p`. The element is `(*p)[i]`. A developer who writes `int x = p[0];` gets an error about converting a structure, which does not name the pointer.

This plan adds a note to the errors that this mistake causes today. Where the correction is certain to solve the error, `cove check --index` also gives a quick fix. One message is corrected, because following it today gives a program that compiles and does the wrong thing.

The work is in the type checker: three small functions beside `convert_value` ([src/sema/check_expr.cpp:643](../src/sema/check_expr.cpp#L643)), and one or two lines at each error.

**Budget (hard), net growth of `src/`, lines added minus lines removed: 110 code lines (estimate 95), 165 with comments and blank lines.** `lib/` does not change. If `src/` passes its limit, stop and report.

Line numbers are those of `feature/cflags-reach-project-link` at `e915c1572`. Plan `container-indexing` moves some of them, so search by function name.

---

## Architecture Decisions

User decisions of 2026-12-27 that this plan rests on:

- No warning on `p[i]`. Cove cannot tell a pointer to one list from a pointer to an array of lists, and right code uses it.
- The errors given today get a note, and a quick fix where it really solves the error.
- The message about `p[i].len` is corrected.
- The silent case is recorded as a known gap.
- The list guide and the book teach passing a slice, `f(list[:])`.

The rest are choices of this plan.

### One function says what `p[i]` was mistaken for

`pointed_element(value)` answers the question for every error. It returns the type of `(*p)[i]` when `value`, parentheses aside, is such a `p[i]`, and null otherwise. `note_element` writes the note and the fix. No error site looks at the subscript itself.

The precedent is `note_slice_refusal` ([check_expr.cpp:655](../src/sema/check_expr.cpp#L655)), which `convert_value` calls after a refused conversion to say why the value is no slice.[^one-place]

`pointed_element` asks `std_subscripts`, the table that plan `container-indexing` adds. So `Slice`, `Str`, `List`, `SmallList`, `SegmentedList` and `Deque` are covered, and any later row is too.

| `value` | Answer | Why |
|---|---|---|
| `p[i]`, `(p[i])`, `self.items[i]`, `get()[i]`, `(p + 1)[0]`, with a `List<int> *` before the `[` | `int` | the mistake |
| `p[i]` with a `const List<int> *p` | `const int` | the list's `const` holds for its elements |
| `t[i]` with a `Str *t` | `const char` | as `s[i]` on a `Str` |
| `a[i]` with a parameter written `List<int> a[]` or `a[3]` | none | the code says that it is an array of lists |
| `own[i]` with a `List<int> own[2]` | none | an array, no pointer |
| `grid[i]` with a `List<List<int>> grid` | none | Cove turned it into `grid.at_mut(i)[0]`; the pointer in it is Cove's own, marked `Expr::made` |
| `b?.items[i]` | none | `(*b?.items)[i]` would read through a null `b` |
| `i[p]` | none | rare; the error stays as it is |
| `p[i]` written over several lines | none | the note could not show it in one line |

### The note states facts and names the element's type

```text
main.cove:9:14: error: cannot convert 'struct List<int>' to 'int': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)
main.cove:9:14: note: 'p' is a pointer, so 'p[0]' is a whole 'struct List<int>', as in C; an element of the one 'p' points to is '(*p)[0]', of type 'int' (spec 7.14)
```

`p`, `p[0]` and `(*p)[0]` are the program's own text. `(*` and `)` around the text before the `[` is always right, because that text is a postfix expression, and `*` binds looser than all of those: `(*self.items)[i]`, `(*get())[0]`.

For `p[a:b]` the text differs, as no whole list is meant there:

```text
note: 'p' is a pointer; a part of the 'struct List<int>' it points to is '(*p)[1:2]' (spec 7.14)
```

### When the note comes

| Error | The note comes |
|---|---|
| a conversion: initializer, argument, `return`, `=` in both directions | only where the element's type would convert |
| a missing member, a method that is not called, `->` | only where the element has a member of that name |
| an operator, a condition, `switch`, a cast, the branches of a `?:` | always, as none of them takes a container or a view |
| `[a:b]` | where the type has parts, so not on a `Deque *` |

The first two rows keep the note away from other mistakes. In `sum(p[0])`, with a parameter `Slice<const int>`, an `int` would not help.

### When the fix comes

The fix is titled `Write '(*p)[0]'` and inserts `(*` and `)`. It is offered where the note is, and all of these hold:

- the type owns its elements (`StdSubscripts::owns`), so not for a `Str *` or a `Slice *`;[^views]
- no macro is in the text before the `[`;
- the check that failed passes with the element in place of `p[i]`, and a write goes to an element that is not `const`.

For an operator, Cove runs `operands_type` again with a stand-in expression of the element's type. A `DiagnosticScope` ([src/support/diag.h:54](../src/support/diag.h#L54)) catches what that check reports. So the table of C's operators stays the only place that knows which operand each operator takes.

### The message about `p[i].len`

With `List<Str> *names`, `names[i].len` is told today: `'len' is a method of 'struct List'; call it, as in 'x.len()'`. Following that gives the number of names, not the length of a name. Where the element has a member of that name, the advice goes and the note takes its place. Elsewhere the advice stays, as for `p[0].len` with a `List<int> *p`.

```text
main.cove:21:25: error: 'len' is a method of 'struct List' (spec 3.4)
main.cove:21:25: note: 'names' is a pointer, so 'names[i]' is a whole 'struct List<struct Str>', as in C; an element of the one 'names' points to is '(*names)[i]', of type 'struct Str' (spec 7.14)
```

The fix writes `(*names)[i].len` where the member is a field, or where a method is called. For a `List<String> *`, whose `len` is a method in both, the note comes without a fix.

### A refused type parameter counts as refused

`T v = p[0];` with a `List<T> *p` is an error of `check_type_parameter_conversion`, which returns nothing, so `convert_value` does not learn of it. It now returns whether it reported the error, and `check_conversion` passes that on. `convert_value`, `convert_destructured` and `struct_operator_type` use the answer to add their notes, and `struct_operator_type` then stops, as after any refused operand.

---

## Implementation

Private members of `Checker`, in [src/sema/check_internal.h](../src/sema/check_internal.h) beside `note_slice_refusal`:

```cpp
const SemType *pointed_element(const Expr *value);
void note_element(const Expr *value, const Loc &loc, bool fits);
bool element_converts(const SemType *element, const SemType *target);
void note_operand_elements(OperatorForm form, const std::string &op, const Expr *left, const Expr *right,
                           const Loc &loc);
std::optional<bool> element_member(const Expr *member, bool called);
```

`pointed_element`:

```cpp
const Expr *subscript = value != nullptr ? strip_parens(value) : nullptr;

if (subscript == nullptr || subscript->kind != ExprKind::Index || subscript->made || subscript->lhs->made ||
    subscript->lhs->sem->kind != SemKind::Pointer) {
    return nullptr;
}

// then: null for a Name bound to a parameter whose written type is TypeKind::Array (as extract.cpp:653 asks),
// for a `null_safe` node on the way down `lhs`, and for a newline in the text from `begin` to `end`

const SemType *type = subscript->lhs->sem->base;
const StdSubscripts *own = std_subscripts(type);

if (own == nullptr) {
    return nullptr;
}

return is_std_str(type) ? _types.with_quals(_types.builtin(BuiltinKind::Char), QUAL_CONST)
       : own->owns      ? _types.with_quals(type->tag->type_args[0], type->quals & QUAL_CONST)
                        : type->tag->type_args[0];
```

`note_element` calls `pointed_element` and returns on null. It takes the texts from `loc.file->text` by `Expr::begin` and `Expr::end`, writes the note at `loc`, the second form where `subscript->op` is `":"`, and then offers the fix: `offer(*_at.module, "Write '" + written + "'", …)` with two insertions, at the start and the end of `subscript->lhs`. `fits` is the caller's answer to the last condition of _When the fix comes_; the other two are tested here.

`element_converts`, for a conversion as if by assignment, without top-level qualifiers:

```cpp
same_type(from, to) || (is_arithmetic(from) && is_arithmetic(to)) ||
(is_pointer(from) && is_pointer(to) && adds_qualifiers(from->base, to->base))
```

`note_operand_elements`, for `left` and then `right`, skipping null and each operand without a `pointed_element`:

1. Make a stand-in: `made_expr(ExprKind::Index, loc)` with the operand's `lhs` and `rhs`, and the element as `sem`. It is `made`, so `pointed_element` answers null for it and the second check cannot come back here.
2. Under a `DiagnosticScope` over the whole file, call `operands_type` with the stand-in in the operand's place. It fits if the result is neither null nor unknown and the list is empty. For `Compound`, `Postfix`, `++` and `--`, where the operand is `left`, `modifiable(element)` must hold too.
3. Leave the scope, then call `note_element`.

Skip step 2 where `fixes_enabled()` is false. `p[i] == p[j]` gets two notes and no fix, as neither alone solves it.

`element_member(member, called)` looks for the member's name in the element of `member->lhs`: through each pointer level for `.`, through one for `->`, with `lookup_member` for a record and `lookup_impl_member` for any other type, as `suggest_member` does. No value means no element or no such member. True means that the fix solves the error: a field, or a method in a call.

The sites:

| Error | Function | What it does |
|---|---|---|
| conversion | `convert_value` | after a refusal, if `element_converts(element, target)`: `note_element(value, loc, true)` |
| `p[i] = 5` | `assign_type` | after `convert_value` refused, if `element_converts(value's type, element of expr->lhs)`: `note_element(expr->lhs, expr->loc, modifiable(element))` |
| operators, conditions, `switch`, `out[p[i]]`, `*p[i]` | `operands_type`, after `report_operands` | `note_operand_elements` |
| `p[i] + 1`, `p[i] == 5` | `struct_operator_type`, after the missing impl's error, and after the note of an operand that does not convert | `note_operand_elements(OperatorForm::Binary, …)` |
| `nodes[i].value`, `names[i].slice(0, 1)` | `report_member_lookup`, `NotFound`, where `access` is not null, before `suggest_member` | `element_member`, then `note_element(access->lhs, …)` |
| `names[i].len` | `member_type`, `Method` | the same, and the message without its advice |
| `nodes[i]->value` | `reject_arrow` | the same |
| `(int)p[i]` | `check_record_cast` | fits if both types are arithmetic |
| `c ? p[i] : 0` | `refuse_branches` | each branch; fits if the element and the other branch's type are arithmetic |
| `p[a:b]` | `sub_slice_type`, where nothing takes `[a:b]` | if the pointee's row has `parts`: `note_element(expr, expr->loc, true)` |

---

## Ordered Implementation Steps

Run only the targeted checks named here. Steps 1 to 4 are one commit.

1. Write the failing tests:
    - `tests/diagnostics/pointer_subscripts/`: one `main.cove` with the rows of `## Expected Behaviour`, and its `expected.txt`.
    - [test_index_imports.sh](../tests/project/test_index_imports.sh), after the rows of "A slice without its module": one table of the rows with a fix, and one of those with none. `row` of [fixes.py](../tests/project/fixes.py) applies each fix and checks the file again. Say in the script's opening comment that it also covers these.

    Check: `make PROFILE=release`, then `make test ONLY='diagnostics/pointer_subscripts project/test_index_imports'` fails on the missing notes.
2. In `check_expr.cpp`, let `check_type_parameter_conversion` return whether it reported spec 8.4's error, and let `check_conversion` return true for it. Update both doc comments.
3. Add the five functions. `note_operand_elements` goes into `check_operands.cpp`, the others beside `note_slice_refusal`.
4. Add the calls of the table above, and update the `expected.txt` of `list_subscripts` ([line 14](../tests/diagnostics/list_subscripts/expected.txt#L14)), `sub_slices` (line 7) and `str_subscripts` (line 11), whose `[a:b]` on a pointer gets the note. Check: the command of `## Verification`, item 1.
5. Add the gap, its case and the documents of `## Documentation Impact`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h`, `check_expr.cpp`, `check_operands.cpp`, `check_impl.cpp` |
| Create | `tests/diagnostics/pointer_subscripts/main.cove`, `expected.txt` |
| Modify | `tests/diagnostics/list_subscripts/expected.txt`, `sub_slices/expected.txt`, `str_subscripts/expected.txt` |
| Modify | `tests/project/test_index_imports.sh`, `tests/gaps/array-slices.txt` |
| Modify | the documents of `## Documentation Impact` |

---

## Expected Behaviour

All rows are automatic tests. `p` is a `List<int> *`, `names` a `List<Str> *`, `owned` a `List<String> *`, `nodes` a `List<Node> *`, `ptrs` a `List<Node *> *`, `fixed` a `const List<int> *`, `t` a `Str *`, `s` a `Slice<int> *` and `box` a pointer to a struct with a field `List<int> *items`.

**The misleading message:**

| Written | Today | After |
|---|---|---|
| `size_t n = names[i].len;` | `… call it, as in 'x.len()'`, which counts the names | no such advice; the note; the fix `(*names)[i].len` |
| `size_t n = owned[i].len;` | the same | no such advice; the note; no fix |
| `size_t n = p[0].len;` | the same | unchanged: an `int` has no `len` |

**A note and a fix:**

| Written | The fix gives |
|---|---|
| `int x = p[0];`, `return p[i];`, `take(p[i]);`, `x = (p[i]);` | `(*p)[…]` |
| `p[i] = 5;`, `p[i] += 5;`, `p[i]++;`, `x += p[i];` | the same |
| `p[i] + 1`, `1 + p[i]`, `p[i] == 5`, `-p[i]`, `!p[i]`, `p[i] && 1`, `if (p[i])`, `switch (p[i])`, `out[p[i]]` | the same |
| `(int)p[i]`, `c ? p[i] : 0` | the same |
| `Slice<int> part = p[1:2];` | `(*p)[1:2]` |
| `box.items[0]`, `self.items[i]` in a method, `get()[0]`, `(p + 1)[0]` | `(*box.items)[0]`, `(*self.items)[i]`, `(*get())[0]`, `(*(p + 1))[0]` |
| `nodes[i].value`, `ptrs[i]->value`, `names[i].slice(0, 1)` | `(*nodes)[i].value` and so on |
| `T v = p[0];` with a `List<T> *p` in a generic function | `(*p)[0]` |
| `int x = d[0];` with a `Deque<int> *d` | `(*d)[0]` |

**A note and no fix:**

| Written | Why no fix |
|---|---|
| `int x = s[0];`, `char c = t[0];`, `t[0] == 'x'`, `(void)s[1:2];` | a view |
| `fixed[i] = 3;`, `fixed[i] += 3;` | the element is `const` |
| `p[i] == p[j]` | two notes; one change alone does not solve it |
| `names[i] == "a"` | the second check is `operands_type`'s, which knows no impl |
| `p[i] % 1.5` | `%` takes no `double` |

**Neither, the error as today:**

| Written | Why |
|---|---|
| `int x = a[i];` with a parameter `List<int> a[]` or `a[3]`, or a local `List<int> a[2]` | an array of lists |
| `int x = grid[0];` with a `List<List<int>> grid` | `grid[0]` is the element |
| `Str name = p[0];`, `sum(p[0])` with a `Slice<const int>` parameter | an `int` does not convert |
| `p[i].lenn` | an `int` has no such member |
| `d[0:1]` with a `Deque<int> *d` | `(*d)[0:1]` is an error too |

**No diagnostic, as today:** `p[i].len()`, `p[i][j]`, `p[i] = p[j]`, `&p[i]`, and `clear(p[i])` with a `List<int>` parameter.

---

## Verification

1. `make PROFILE=release`, then `make test ONLY='diagnostics/* errors/* run/*subscripts run/*slice* project/test_index* project/test_operand_rules project/test_slice_scope'`.
2. After the documents: `make test ONLY='gaps/* docs/* site'`.
3. Count the budget: `git diff --patience --numstat <start> -- src`.
4. By hand, in VS Code: on `int x = p[0];` with a `List<int> *p`, Ctrl+. offers `Write '(*p)[0]'`, and the error goes away.
5. At the end of the chain, once: `make test`, and `make test-checked` on the tip.

---

## Documentation Impact

| File | Change |
|---|---|
| [docs/spec/7-14-arrays-as-slices.md:70](../docs/spec/7-14-arrays-as-slices.md#L70) | After "`(*p)[i]` is the list's element": an error that `p[i]` causes, where the element would do, has a note that shows it. `p[i].len()` is right C and gets no message. |
| [docs/std/list.md:121](../docs/std/list.md#L121) | The item becomes: a function that only reads or changes the elements takes a slice, and a caller passes `list[:]`, as in `sum(list[:])`. A function that has to `push` takes a `List<T> *`; there the element is `(*list)[i]`, as `list[i]` is a whole list. Cove cannot warn of `list[i].len()`, which counts the list. |
| [docs/editors/checking-and-navigation.md:24](../docs/editors/checking-and-navigation.md#L24) | A row in the table of quick fixes: an error about `p[i]` with `p` a pointer to a list or deque; `Write '(*p)[i]'`; the `(*` and `)`. |
| [architecture/4-type-checker.md:124](../architecture/4-type-checker.md#L124) | A paragraph under "Indexing and slicing": `pointed_element`, `note_element`, the second check with a stand-in, and what the callers decide. |
| [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md) | The user's decisions listed above, dated 2026-12-27. This plan's choices, marked as such: when the note and the fix come. The gap below. |
| [.agents/ssot/diagnostics.md:9](../.agents/ssot/diagnostics.md#L9) | The new kind of diagnostic with a fix, and the user's decision of 2026-12-27 for it. |

**The gap,** under "Known gaps" of `array-slices.md`: with a `List<Str> *names`, some uses of `names[i]` take a whole list without a message (`gap:container-pointer-subscript`). They are `names[i].len()`, `names[i][j]`, `names[i] = names[j]`, `&names[i]` and an argument for a `List<Str>` parameter. Cove cannot tell a pointer to one list from one to an array of lists. The user decided against a warning. The case in `tests/gaps/array-slices.txt` checks and runs this program, whose `cove check` prints nothing and whose `cove run` prints `1 4`:

```cove
import std::io;
import std::list { List };
import std::string { Str };

int main() {
    List<Str> names = {};
    defer names.free();
    (void)names.push("Anna");
    List<Str> *p = &names;
    io::printf("%zu %zu\n", p[0].len(), (*p)[0].len);

    return 0;
}
```

**The Book of Cove** needs no change. Its Lists chapter (`docs/book/lists.md` on `feature/book-data-and-memory`) passes `prices[:]`, says why, and gives `(*p)[0]` for a function that takes a pointer.

---

## Potential Challenges

- **A note belongs to the last error.** Call `note_element` directly after `error`, or after the notes that follow it, and before any call that may report something else.
- **The stand-in must not reach the program.** It is only an argument of the second check. Never store it in the tree.
- **`as_c_reads` can settle the second check with a type Cove cannot tell,** where a macro is near. That counts as not fitting, so there is no fix.
- **More text in existing expected output.** If a fixture outside the three named gets a note, check it against _When the note comes_ before accepting it.

---

## Critical Files

- [src/sema/check_expr.cpp:636](../src/sema/check_expr.cpp#L636) to 680: `convert_value` and `note_slice_refusal`, the precedent.
- [src/sema/check_operands.cpp:541](../src/sema/check_operands.cpp#L541): `operands_type`.
- [src/sema/check_expr.cpp:2982](../src/sema/check_expr.cpp#L2982) to 3050: `report_member_lookup`, `suggest_member` and `member_type`.
- [src/sema/fixes.h:24](../src/sema/fixes.h#L24): `offer`; [docs/build/editor-index.md](../docs/build/editor-index.md), Fixes.
- [plans/container-indexing.md](container-indexing.md): `StdSubscripts`.
- [tests/project/fixes.py](../tests/project/fixes.py): `row`.

---

## Non-Goals

- **A warning on `p[i]`,** by the user's decision.
- **`p?.` on an element, a call of an element, `p[i](3)`, an `[[exact]]` argument such as `test::equal(p[0], 3)`, and a type parameter that cannot be inferred.** Their errors name the type `struct List<int>` and stay as they are.
- **A `String` element passed as a `Str`,** `show(owned[i])`. The conversion error stays without the note.
- **`io::printf("%d", p[i])`.** The C compiler reports it.
- **`sum(p)` with a `List<int> *p` and a slice parameter.** It is another mistake, with a note of its own.

---

## Notes

[^one-place]: One hook for all errors was considered: after `check_expr` computes an expression's type, look whether it
    failed and has such an operand. It would have to infer from an unknown result that the last error is this one. That
    is wrong where a field's own type is in error, and it misses conversions and conditions, which are no expressions.
    So each error names its operands, and one function answers what they are.

[^views]: A `Str *` or `Slice<int> *` is often an array, as the words of a command line are. There `words[i] == 'x'` may
    mean `words[i][0]`, and `(*words)[i]` would compile and read a byte of the first word. The note's facts hold in both
    cases. A pointer to several lists is rare.

---

## Implementation Notes

Net growth of `src/`: 116 code lines and 158 with comments and blank lines, against 110 and 165. The coordinator of the stack, not the user, raised the limit to 116 code lines after the first review, for the advice about a bound's method below.

- **The second check of an operator runs in a `DiagnosticReport` of its own, not in a `DiagnosticScope`.** A scope that has taken an error leaves later notes without a diagnostic, so the note after the check was dropped. A report of its own leaves the one around it as it was. The rows of `p[i] == p[0]` and `p[i] % 1.5` that count notes in `test_index_imports.sh` failed with the scope. The check also runs where no fix is printed, as the new report has fixes off and the test for them cost a line; it runs only after an error. The stand-in is a marked copy of the node on the stack, not a node of the module's `Ast`. The function is called `note_operands`.
- **A member's fix asks whether the member can be used as written.** The plan took a field, or a method in a call, as solved, so `fixed[i].value = 3` and `fixed[i].set(3)` with a `const List<Node> *fixed` got a fix that led to an error about `const` (audit, final round). `element_member` now follows `Place::checking` outward from the member to an assignment, `++` or `--`, asks `modifiable` of the field, and compares the method's `const` with the element's. The rows with `still` and `views` in `test_index_imports.sh` cover it, reads included. A wrong argument, an unsatisfied bound of the method's impl and a destructuring's target are not foreseen. Nor is what happens beyond the member itself (last review): `fixed[i].items.push(3)` gets a fix that leads to an error about `const`, and `fixed[i].next->value = 3`, which `(*fixed)[i]` would solve, gets the note alone. Following the type outward takes an estimated 15 to 25 code lines, beyond the limit; `array-slices.md` lists the cases.
- **An operator gets no fix where an operand is a vector, a matrix or of a type parameter.** `operands_type` takes such operands by C's rules alone, and lane counts and spec 8.4 are checked after it, so a fix could leave another error. The note comes.
- **No fix where the container's module is not imported,** as `(*p)[0]` would then be an error too.
- **A `?:` also gets the fix for two equal types,** `x ? names[i] : one` with a `Str`, not for numbers alone. A cast gets it for a pointer or type parameter cast to its own type too.
- **`p[a:b]` on a pointer to a type without parts** is null in `pointed_element` itself, so `sub_slice_type` calls `note_element` without a test of its own.
- **`element_member` asks `member_target`,** which already follows pointers for `.` and `->`, on a copy of the member. A field that is no function gets no fix in a call, nor does a promoted field after `->`.
- **`pointed_element` answers for a `p[i]` over several lines and with a `?.` too;** `note_element` leaves out their note. The plan put both tests into `pointed_element`, where null also means that the element has no such member, so `names[i].len` over two lines kept the advice to call `len()`, which counts the list (audit, round 1). The rule now: `pointed_element` says what was meant, `note_element` what can be shown. Its readers are `convert_value`, `assign_type`, `refuse_branches`, `check_record_cast`, `note_operands`, `struct_operator_type` and `element_member`, all of which write only through `note_element`, but for the message of `member_type`, which is now right. The rows are `through_null` and `over_lines` of the diagnostics test.
- **A bound's method is a member of the element too.** With a `List<T> *p` where a bound of `T` declares `len`, the message about `p[i].len` advised to call `len()`, which counts the list; it was recorded as a known gap first. `element_member` now asks `bound_function` for each bound of a type parameter, so that advice is gone and `p[i].len` and `p[i].hash()` get the note. They get no fix, as `element_member` does not judge the call of a bound's method, which may be ambiguous or not callable. `bounded`, `twice_bounded` and `undeclared` in `tests/diagnostics/pointer_subscripts` cover it.
- **Some errors that the element would solve have no note:** a swizzle, a slice with qualifiers added, `void *` and `bool`. `array-slices.md` lists them, and the spec says "most errors". Closing them takes an estimated 5 to 10 code lines more than the budget.
- **`struct_operator_type` leaves out the second note** where `convert_value` has given one for the operand that does not convert, as in `s == names[0]`.
