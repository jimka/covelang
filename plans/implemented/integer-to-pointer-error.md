# Integer to Pointer Error — Implementation Plan

## Overview

`cove check` accepts a number where a pointer is expected, and only the C compiler refuses it, at build time, with its own words:

```cove
int f(int *p) { return p == nullptr; }
int main(void) { int n = 4; return f(n); }
```

After this plan, Cove reports it at the value, everywhere a value converts as if by assignment. `f((int *)n)` is the way to write it on purpose. The opposite direction, a pointer where a number is expected, is refused by the same rule.

The rule goes into `Checker::check_conversion` ([src/sema/check_expr.cpp:551](../src/sema/check_expr.cpp#L551)), which every such conversion already passes. One place that hands it the wrong target type, a string literal in braces for a character array, is corrected first.

**Budget (hard): `src/` grows by at most 44 lines net,** lines added minus lines removed, comments and blank lines included. The prototype has 53 added and 14 removed, so 39 net. If the limit is missed, stop and report.

Line numbers are those of `main` at `958a5b314`.

---

## Architecture Decisions

**Decided by the user (2026-12-27), about an integer where a pointer is expected:** "Should be an error, unless explicitely cast to the correct pointer type." Everything else below is a plan choice, open to change.

### One rule, in `check_conversion`

A pointer and a number do not convert to each other without a cast. There are two exceptions, both C's (C23 6.5.17.2):

- a null pointer constant, such as `0`, `NULL` or `nullptr`, converts to a pointer;
- a pointer converts to `bool`.

"Number" is every arithmetic type: integers, `bool`, enums, floating and complex types. "Pointer" includes function pointers, `void *` and `nullptr_t`.

The precedent is the lost-`const` rule in the same function ([its plan](implemented/lost-const-error.md)): one check beside the others, with no change at the consumers. Initializers, brace list items, arguments of every kind of call, `return`, `=`, `return a, b;` and destructured targets are all covered by it.[^why-silent]

| Written, with `int n`, `int *p`, `int f(int *)` | Result |
|---|---|
| `f(n)`, `p = n`, `Two t = { n, 1 }` with a pointer member first | error |
| `f(5)`, `f(NUM)` with `#define NUM 5`, `f(b ? 0 : 0)`, `f(2.5)` | error |
| `f((int *)n)`, `f(0)`, `f(NULL)`, `f(1 - 1)`, `f(false)` | valid |
| `n = p`, `num("abc")`, `n = nullptr`, `double d = p` | error |
| `bool b = p` | valid |

### Null pointer constants stay valid

`check_conversion` asks `null_pointer_constant` ([src/sema/check_expr.cpp:1803](../src/sema/check_expr.cpp#L1803)), as comparisons and `?:` do. Where that function cannot tell, Cove says nothing and the C compiler judges. So the three constructs agree on what a null pointer constant is.

To ask, the function needs the expression, not only its type. `check_conversion` gets a last parameter `const Expr *written`, which `convert_value` passes. A destructured value has none: a call's result is never a constant.

### The opposite direction is refused too (plan choice)

A pointer for a number is the same constraint of C23 6.5.17.2, and clang refuses it with the same error. It costs one more condition and one more message text.

### Floating types are included (plan choice)

`int *r = d;` with a `double d` is an error of clang today. The rule reads "arithmetic", so it needs no case of its own. The message shows no cast there, since C has none between a pointer and a floating type.

### A macro is judged as the operators judge it

An assignment beside a macro asks `as_c_reads` before it reports, as a structure's conversion by `=` already does. The new check uses that same condition, so `DROP(p = n)` with `#define DROP(x) 0` stays valid.

### A type parameter keeps its own error

`int *p = t;` with a `T t` is already spec 8.4's error. The rule leaves out both sides being or meeting a `T`, so one cause gives one error. A number for a `T *` is judged once, in the body: no type argument makes it valid. No `CopyNeed` is recorded.

### A string literal in braces initializes the array whole

`char s[] = { "abc" };` is valid C (C23 6.7.11p15). Cove's checker takes `"abc"` for element 0, a `char`. That is a known gap, harmless so far because no rule read it. The new rule would refuse this valid line, so the model is corrected:

- `check_initializer_list` asks `fills_whole` whether the only item of an array's list initializes the whole array, and then checks the item against the array.
- `fills_whole` also takes a macro that expands to a string literal. It takes only a written literal today, which makes `Name n = { VERSION, 1 };`, with `char text[8]` first and `#define VERSION "1.2"`, a wrong error today. That error goes away.[^version]

### The messages

```text
main.cove:2:38: error: cannot convert 'int' to 'int *': only a pointer or a null pointer constant converts to a pointer without a cast, as in '(int *)n' (C23 6.5.17.2)
main.cove:2:38: note: the address of 'n' is '&n'
main.cove:9:9: error: cannot convert 'int *' to 'int': a pointer converts to no number but a 'bool' without a cast (C23 6.5.17.2)
```

- The cast is written by `cast_advice`'s code, which comparisons use. It stands in the error itself, as it does there. Only an integer for a pointer gets it.
- The note about `&n` comes only where it is right: `n` is a plain name of an object, and `&n` has the target's type, added `const` allowed. `f(5)`, `const char *s = n` and `atomic int *a = n` get no such note.[^address]
- A pointer for a number gets no cast as advice, since `(int)p` cuts the address.

---

## Public API

No export changes. In [src/sema/check_internal.h](../src/sema/check_internal.h):

```cpp
/**
 * How to cast `value` to the pointer type that `source` spells, as an error's advice, none where it cannot: `(int *)n`,
 * where no name or literal is written `(int *)(…)`.
 */
std::string cast_example(const Expr *value, const std::optional<std::string> &source);

bool check_conversion(const SemType *target, const SemType *value, const Loc &loc, bool argument = false,
                      const Expr *written = nullptr);
```

`cast_example` is `cast_advice` ([src/sema/check_operands.cpp:359](../src/sema/check_operands.cpp#L359)) moved out of the anonymous namespace, without the words `; cast one first`, which its caller adds.

---

## Internal Structure

In `check_conversion`, in place of the `if` after `bool assigned` ([line 601](../src/sema/check_expr.cpp#L601)):

```cpp
// A pointer beside a number, `f(n)` with an `int *` parameter: only a null pointer constant converts to a pointer,
// and a pointer only to a `bool`.
auto address = [](const SemType *type) { return is_pointer(type) || type->kind == SemKind::Nullptr; };
bool to_bool = to->kind == SemKind::Builtin && to->builtin == BuiltinKind::Bool;
bool null = address(to) && is_integer(from) && written != nullptr && null_pointer_constant(written) != false;
bool apart = !param && ((address(to) && is_arithmetic(from) && !null) ||
                        (address(from) && is_arithmetic(to) && !to_bool));

if ((!apart && compatibility != Compatibility::No) || (assigned && as_c_reads() != nullptr)) {
    return false;
}

if (apart) {
    bool cast = is_pointer(to) && is_integer(from) && written != nullptr;
    error(loc, "cannot convert '" + describe_type(from) + "' to '" + describe_type(target) + "': " +
                   (address(to) ? "only a pointer or a null pointer constant converts to a pointer without a cast"
                                : "a pointer converts to no number but a 'bool' without a cast") +
                   (cast ? cast_example(written, source_type(_program, *_at.module, to)) : "") + " (C23 6.5.17.2)");
    const Expr *bare = cast ? strip_parens(written) : nullptr;

    // `f(n)` for an `int *` parameter usually means `&n`, which a cast of the value is not.
    if (bare != nullptr && bare->kind == ExprKind::Name && !uses_macro(bare) && !is_value(bare) &&
        _types.with_quals(bare->sem, to->base->quals & ~QUAL_ATOMIC) == to->base) {
        note(loc, "the address of '" + bare->name.spelling() + "' is '&" + bare->name.spelling() + "'");
    }

    return false;
}
```

It returns false after its error because a true result means "C23 6.5.17.2's structure error", after which callers add a note about slices.

In `check_initializer_list` ([src/sema/check_compose.cpp:531](../src/sema/check_compose.cpp#L531)), after the block for a vector:

```cpp
// `{ "abc" }` initializes a character array whole, as the literal alone does (C23 6.7.11p15).
if (target != nullptr && target->kind == SemKind::Array && list.items.size() == 1 &&
    list.items[0].designators.empty() && check_expr(list.items[0].value->expr) != nullptr &&
    fills_whole(target, list.items[0].value->expr)) {
    check_initializer(list.items[0].value, target);

    return;
}
```

In `fills_whole` ([line 194](../src/sema/check_compose.cpp#L194)), the literal's type is read for a macro too:

```cpp
// A macro of an array's type expands to a string literal, or the C compiler rejects it here.
const SemType *type = literal->kind == ExprKind::StringLiteral || uses_macro(literal) ? literal->sem : nullptr;
```

---

## Ordered Implementation Steps

1. **Tests first.** Write the tests below. Run `make test ONLY='diagnostics/number_and_pointer run/number_and_pointer run/brace_lists'` and see them fail: the first for the missing errors, `run/brace_lists` for the wrong brace-elision error on `VERSION`. `run/number_and_pointer` passes already; it guards valid code.
    - `tests/diagnostics/number_and_pointer/main.cove`, with a header `numbers.h` and `expected.txt`: every cell of the grid in Expected Behaviour that is an error, and the valid cells that clang only warns about.
    - `tests/run/number_and_pointer/main.cove`: the valid cells that clang compiles without a warning.
    - `tests/run/brace_lists/main.cove`: the braced strings of Expected Behaviour, with the macro in a header beside it.
2. **`src/sema/check_compose.cpp`:** change `fills_whole` and `check_initializer_list` as above, and name the macro in `fills_whole`'s doc comment. Check: `run/brace_lists` passes.
3. **`src/sema/check_operands.cpp`, `src/sema/check_internal.h`:** turn `cast_advice` into `cast_example`. Check: `grep -rn cast_advice src/` gives nothing, and `diagnostics/comparison_casts` passes unchanged.
4. **`src/sema/check_expr.cpp`, `src/sema/check_internal.h`:** add the parameter `written`, pass `value` from `convert_value` ([line 643](../src/sema/check_expr.cpp#L643)), and add the rule. In `check_conversion`'s doc comment, add "a pointer and a number not to each other, but a null pointer constant to a pointer and a pointer to a `bool`". Check: the tests of step 1 pass.
5. **Existing tests that hold such a conversion:**
    - `tests/diagnostics/operand_rules`: lines 219, 220 and 221 of `main.cove` now get Cove's error. Add the three lines to `expected.txt`, and change the comment above `enclosed` to say that an error in what an operand encloses is that conversion's, not the operator's.
    - `tests/project/test_index_names.sh:16`: `open_file("a", "r")` passes a string for the enum `Mode`. Write `open_file("a", 0)`.
    - `tests/project/test_index_spelling.sh:153`: `return stat;` returns a function as an `int` once `stat` is imported. Write `(void)stat;`.
6. **Known gaps, `tests/gaps/conversions.txt`:**
    - Take `double d = 2.5;` and `int *r = d;` out of `pointer-to-another-type`, and end `main` with `return q == nullptr;`. The case then shows only the warning on `int *q = p;`.
    - Add `number-for-transparent-union`: an `int` for a header's transparent union of pointers.
    - Add `header-const-to-pointer`: `f(five)` with a header's `static const int five = 5;`.
    - Add `number-to-pointer-in-a-macro`: `SET(p, n)` with `#define SET(a, b) a = b`.

    Write the outputs with `python3 tests/gaps.py build/release/cove tests/gaps/conversions.txt --write` and read the difference.
7. **Documents,** as listed under Documentation Impact.
8. Run the checks of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_operands.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `tests/diagnostics/number_and_pointer/main.cove`, `numbers.h`, `expected.txt` |
| Create | `tests/run/number_and_pointer/main.cove`, `numbers.h`, `expected.txt` |
| Modify | `tests/run/brace_lists/main.cove`, `expected.txt`, and a header there for the macro |
| Modify | `tests/diagnostics/operand_rules/main.cove`, `expected.txt` |
| Modify | `tests/project/test_index_names.sh`, `tests/project/test_index_spelling.sh` |
| Modify | `tests/gaps/conversions.txt` |
| Modify | `docs/spec/7-1-supported-c.md`, `docs/rationale/supported-c.md`, `docs/from-c/c-that-cove-rejects.md` |
| Modify | `architecture/4-type-checker.md` |
| Modify | `.agents/ssot/conversions.md`, `.agents/ssot/brace-lists.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

**The bug.** `int n = 4; return f(n);` with `int f(int *p)`: `cove check` prints nothing today and must print the error and note shown under The messages.

**The other bug.** `Name n = { VERSION, 1 };` with `struct Name { char text[8]; int n; }` and a header's `#define VERSION "1.2"`: today `'text' needs braces of its own, …`; it must compile and hold "1.2".

**The grid,** with `int n`, `int *p`, `bool b`, `double d`. E is the error, V valid, C left to the C compiler, V* valid with a warning of clang.

| Value → target | `int *` argument | initializer | `=` | `return` | struct field, array element | destructured |
|---|---|---|---|---|---|---|
| `n` | E, note | E, note | E, note | E, note | E, note | E, no cast shown |
| `5`, `b`, an enumerator of value 1, `NUM` | E | E | E | E | E | – |
| `d` | E, no cast | E | E | E | E | E |
| `0`, `nullptr`, `NULL`, a macro for 0 | V | V | V | V | V | – |
| `1 - 1`, `false`, `'\0'`, an enumerator of value 0 | V* | V* | V* | V* | V* | – |
| `(int *)8` | V | V | V | V | V | – |

| Value → target | `int` | `double` | enum | `bool` |
|---|---|---|---|---|
| `p` | E | E | E | V |
| `"abc"`, a function's name | E | E | E | V* |
| `nullptr` | E | E | E | V* |

More cases:

- **Valid C macros:** `signal(SIGINT, SIG_IGN)`, `SIG_DFL`, `h = SIG_ERR`, `.sa_handler = SIG_IGN`, `mm = MAP_FAILED`, `RTLD_NEXT`, `PTHREAD_CANCELED`, `SEM_FAILED`, `LC_GLOBAL_LOCALE`, `PTHREAD_MUTEX_INITIALIZER`, `PTHREAD_COND_INITIALIZER`, `PTHREAD_ONCE_INIT`. None is an error.
- **Function pointers:** `signal(SIGINT, n)` is an error without a cast shown, as `source_type` spells no function pointer.
- **Macros around it:** `DROP(p = n)` valid; `ID(p = n)` E.
- **`f((int *)n)`** with an `int n` is valid for Cove. clang warns about the narrower integer (`-Wint-to-pointer-cast`), so the run test uses a constant and a `uintptr_t`.
- **Generics:** `T *q = 5;` E once, in the body; `T *r = 0;` V; `int *p = t;` with a `T: ops::Float` gives spec 8.4's error alone.
- **Braced strings, valid:** `char a[] = { "abc" };`, `char b[8] = { "abc" };`, `char c[2][4] = { "abc", { "de" } };`, `char d[] = { VERSION };`, `Name n = { { VERSION }, 1 };`, `Name n = { VERSION, 1 };`, `unsigned char u[] = { "abc" };`.
- **Still errors:** `char c = "x";`, `int x[] = { "abc" };`.

All are testable by `tests/run.sh`; nothing needs a manual check.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/* errors/* diagnostics/* gaps/* docs/* api/*'`.
- `make test ONLY='std std/* project/test_index* project/test_operand_rules project/test_comparison_casts project/test_transparent_unions project/test_c_headers project/test_generic* project/test_vector_types project/test_vscode'`.
- Size: `git diff --numstat main -- src/`, added minus removed at most 44.
- `python3 tools/docs/prose_check.py` on the three changed documents.
- `make test-checked` once on the tip of the stack, since `src/` changes.

---

## Documentation Impact

- **`docs/spec/7-1-supported-c.md`:** after the paragraph on lost qualifiers (line 67), a paragraph with the rule, its two exceptions, both messages, and that Cove leaves an integer it cannot tell as a null pointer constant to the C compiler. At the end of the Conversions paragraph (line 63), "Every other conversion" becomes "Every conversion that neither this paragraph nor the ones below judge".
- **`docs/rationale/supported-c.md`:** one bullet after the one on `p == 5` (line 51): a number for a pointer is easily a forgotten `&`; Cove reports it as you type, in its own words, and a fixed address says so with a cast.
- **`docs/from-c/c-that-cove-rejects.md`:** no new row, since the C compiler refuses this code too.
- **`architecture/4-type-checker.md`:** one item in the list under `check_conversion` (lines 55 to 64) with the rule and `written`; line 61's "leaving any other conversion to the C compiler" gets the exception; line 72 names a pointer beside a number by `=` among the errors that ask `as_c_reads`.
- **`.agents/ssot/conversions.md`:** in the summary, the new rule before "other scalar and pointer conversions stay the C compiler's". Under Decisions, dated 2026-12-27, only the user's sentence, quoted, about an integer where a pointer is expected. Under Plan choices: null pointer constants stay valid, the opposite direction, floating types, the `&n` note, no cast shown for a pointer to a number. Under Known gaps: the first entry reworded, and the three new `gap:` names.
- **`.agents/ssot/brace-lists.md`:** in the gap on line 24, take out the part about a braced string literal, now correct.
- **`.agents/ssot/README.md`:** the Conversions line gets the rule.

No page under `lib/` or `docs/api/` changes.

---

## Potential Challenges

- **`null_pointer_constant` may ask libclang** about a macro. It is asked only for an integer that meets a pointer, so correct code with `nullptr` asks nothing.
- **`check_expr` on the list's only item** runs twice; it keeps its result, as `positional_type` already relies on.
- **`is_value`, `uses_macro`** are declared in `check_internal.h` already; `is_value` takes a checked expression, which `written` is.

---

## Critical Files

- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `check_conversion`, `convert_value`, `null_pointer_constant`.
- [src/sema/check_operands.cpp](../src/sema/check_operands.cpp): `operands_type`, the same question for comparisons, and `cast_advice`.
- [src/sema/check_compose.cpp](../src/sema/check_compose.cpp): `fills_whole`, `check_initializer_list`.
- [plans/implemented/lost-const-error.md](implemented/lost-const-error.md): the precedent.
- [tests/CLAUDE.md](../tests/CLAUDE.md): the kinds of tests and the known-gap cases.

---

## Non-Goals

- **A pointer to another pointer type,** `int *q = c;` with a `char *c`. clang only warns, and Cove stays silent, as before (`gap:pointer-to-another-type`). It is a separate decision.
- **Default arguments.** Spec 7.15 already allows no conversion there: `int *p = 0` as a default is an error today, `int *p = nullptr` is not.
- **An integer for a transparent union parameter, a header's `const` object, and an assignment a header's macro writes.** The C compiler still reports each as an error, at the Cove line; the three gap cases record it.
- **Advice to dereference** a pointer that meets a number (`*p`).
- **clang's warning on `(int *)n`** with a 32-bit `n`. It is about the integer's width and stays.

---

## Implementation Notes

- **libclang judges a macro of an array's type (audit, rounds 1 to 3).** The plan had `fills_whole` take any expression with a macro whose type is an array for a string literal, `uses_macro(literal)`. That guess hid Cove's own error for `Word w = { WORD(0), 1 };` with `#define WORD(i) words[i]`. A first fix asked `initializer_answer` with stand-ins for the macro's arguments, which refused valid strings such as `(VERSION)`, `ID((VERSION))` and `TEXT(N)` with a local enumerator `N`. The root cause of both was an approximation of what the program writes. `initializer_answer` now asks about the expression as the program writes it, by `written_constant`, as the operand rules do. Where no question can be asked, as about `FIRST_OF(table[0], value)` with a `T value`, only an array of integers other than `bool` may be a string literal, and C refuses any other array for one, so nothing wrong stays silent through the build. Invariant: Cove refuses such an item only where C refuses the same text or the elements are not a string literal's. The two other callers of `initializer_answer` do not ask about arrays, so a cast and an initializer without braces keep their rules. Lines 44 to 58 of `tests/diagnostics/inner_braces/main.cove` and the `written` and `body` lines of `tests/run/brace_lists` show it.
- **The first item decides, not the only one (audit, round 1).** `char s[4] = { "abc", 1 };` is valid C with a warning about the excess item, but the plan's condition, a list of one item, made it an error about the string. `check_initializer_list` now checks a first item that is an array and fills the target whole against the target, and what follows against no type, as other items past the end. `gap:items-past-the-end` shows it.
- **The length of such an array is corrected too (audit, second loop).** `completed_array` counted one element per item for `char s[] = { VERSION };`, as before this plan, so a slice of `s` silently had length 1. It had its own copy of the rule for a braced string. It and `check_initializer_list` now both ask one function, `whole_item`. In a generic body, where the type of the only item, or of a character array's first, may depend on `T`, the length is left untold instead of guessed, so a slice out of it is found when the program runs, not when it is checked. `tests/run/brace_lists` and the last functions of `tests/diagnostics/inner_braces` show it.
- **An item may name its own array (audit, last round).** `whole_item` checks the first item while the declaration's type is being made. The name then had no type, and `Node *list[] = { ALLOC(list[0].next) };` no longer compiled. `decl_type` now keeps the array of no length as the type meanwhile, which is what C gives the name there.
- **libclang is asked only for an array of integers other than `bool`,** so `const char *names[] = { NAME_A, "x" };` costs no question.
- **The budget is 55 lines net, not 44.** The coordinating session raised it for the length above; it is not the user's decision. The branch uses 54.
- **Two more known gaps.** `gap:length-of-a-macro-of-several-items`, older than this plan, records `int a[] = { MANY };` with a macro of several items, whose length Cove counts as 1. `gap:number-and-pointer-of-untold-type` records `int *p = __LINE__;`, whose type Cove cannot tell.

---

## Notes

[^why-silent]: `check_conversion` judged only structures, unions, matrices, vectors, type parameters, instances of one generic and lost qualifiers. Everything else was left to the C compiler on purpose (`.agents/ssot/conversions.md`: "other scalar and pointer conversions stay the C compiler's"). It was a general choice, not one about a particular case, and the function never saw the expression, so it could not have known a `0` from an `n`. `null_pointer_constant` came later, for `?:` and comparisons. The prototype was compared with clang 20 line by line on about 130 conversions: Cove reported nothing that clang accepts.

[^version]: `initializer_answer` asks libclang only about a macro that has no type of its own, as one that expands to a brace list. A macro for a string has the type `char[4]`, so it was never asked about, and `fills_whole` looked at written literals only. A macro that names an array variable also has an array type; C refuses it as an initializer, and the C compiler then reports it.

[^address]: clang says "take the address with &" for the same case. A cast is what the user asked for, but where the value has the pointee's type, `(int *)n` compiles and crashes, and `&n` is what was most likely meant. The note states a fact, not an instruction, as for `return n;` the address of a local would be wrong.
