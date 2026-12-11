# Generated C Compile Fixes — Implementation Plan

## Overview

Two lowerings make Cove accept a program and then print C that clang rejects. Both predate the slices stack, and the stack's reviews found them.

- **(a) Commas Cove adds inside a C macro's argument.** The preprocessor ends a macro argument at each `,` that is not inside parentheses; braces do not protect a comma (C23 6.10.5). When Cove prints a value with commas of its own (a conversion to `Str` or `Slice`, a constant sub-slice, a swizzle or a list with a spread vector item), and that value is not inside parentheses, the macro gets more arguments than the Cove text passes it. `LEN_OF((W){ a }.s)` prints as `LEN_OF((struct main__W){{ a, sizeof (a) / sizeof (a)[0] }}.s)`, and clang reports `too many arguments provided to function-like macro invocation`. The fix adds one printer flag, `Instances::in_macro_argument`, which `call_text` sets while it prints the arguments of a call that may be a macro's (`expands_as_macro`, [src/backend/c_printer.cpp:417](src/backend/c_printer.cpp#L417)). While the flag is set, each such value prints as one expression in parentheses.
- **(b) A file-scope `auto` variable.** Cove declares `static auto x = 5;` ahead in its `.c`, as `static d__x;`, which has no type, and clang rejects it with `a type specifier is required for all declarations`. Such a variable now counts as one that cannot be declared ahead ([src/backend/emit_c.cpp:789](src/backend/emit_c.cpp#L789)), so its definition is its only declaration, as is already the case for a `static` array of unknown length. A file-scope `auto` variable that its module's header must declare (an exported `auto y = 6;`, or a `static auto` that a test file names, in a test build) gets `extern main__y;` in the header, which has the same problem and no lowering that keeps C's meaning. By the user's decision of 2026-12-11, it becomes a Cove error, an extension of spec 7.4's "declared twice in the generated C" rule (`Checker::report_repeated_tag`, [src/sema/check.cpp:178](src/sema/check.cpp#L178)).

The plan was written against branch `feature/std-slice-apis` at 3f4242f0, the tip of the slices stack, later rebased to 33d9dc7f. The stack merged to `main` as 95e43e0a after review fixes, which changed `src/backend/c_printer.cpp` (8 lines) and `src/sema/check.cpp` (12 lines) of the files this plan touches. So a line number here may be off by a few lines on `main`: find each place by the function it names.

**Budget: 32 lines of code added and 8 removed in `src/`**, counted as non-blank lines that are not comments, closing-brace lines included (formula in `## Verification`). A prototype of this design added 26 such lines and removed 7, about 37 with comments.[^prototype] Tests and documents are outside the budget.

---

## Architecture Decisions

### A printer flag for "inside a macro's argument", following `in_static_initializer`

`Instances` gets `bool in_macro_argument`, beside `in_static_initializer` ([src/backend/instances.h:70](src/backend/instances.h#L70)), which `declarator_entry_text` already sets around a static initializer ([src/backend/c_printer.cpp:624](src/backend/c_printer.cpp#L624)). That flag is the precedent: a printer-wide state set by the one function that knows the context and read by the leaf printers that need it. `call_text` sets `in_macro_argument` to `expands_as_macro(expr, printed)` while it prints the call's arguments, and restores the old value afterwards. So the flag always holds the answer for the nearest enclosing call.[^nearest-call]

### One rule: inside a macro's argument, a value with Cove's own commas prints as one expression in parentheses

The rule covers every place where Cove's printer adds a comma that is not already inside parentheses:

| Value | Outside a macro's argument (unchanged) | Inside a macro's argument |
|---|---|---|
| `Str` literal, as a whole initializer or a brace-list item | `{ "abc", sizeof("abc") - 1 }` | `((struct std__string__Str){ "abc", sizeof("abc") - 1 })` |
| `Str` literal elsewhere (`t = "four"`) | `(struct std__string__Str){ "four", … }` | `((struct std__string__Str){ "four", … })` |
| Array to slice, as a whole initializer or a brace-list item | `{ a, sizeof (a) / sizeof (a)[0] }` | `((struct std__slice__Slice__int){ a, sizeof (a) / sizeof (a)[0] })` |
| Array to slice elsewhere (`s = a`) | `(struct std__slice__Slice__int){ a, … }` | `((struct std__slice__Slice__int){ a, … })` |
| Constant sub-slice `a[1:3]`, as a brace-list item | `{ (a) + (1), (3) - (1) }` | `((struct std__slice__Slice__int){ (a) + (1), (3) - (1) })` |
| Constant sub-slice elsewhere | `(struct std__slice__Slice__int){ (a) + (1), (3) - (1) }` (was in parentheses) | `((struct std__slice__Slice__int){ (a) + (1), (3) - (1) })` |
| Swizzle `v.yx` | `(V2){ v[1], v[0] }` | `((V2){ v[1], v[0] })` |
| List with a spread item `(float<4>){ v }` | `(V4){v[0], v[1], v[2], v[3]}` | `(V4)((V4){v[0], v[1], v[2], v[3]})` |

`V2` and `V4` stand for the spelled vector types. A whole initializer keeps its bare braces outside a macro's argument, because a compound literal is not a constant initializer at file scope (C23 6.6).[^why-flag] The constant sub-slice's parentheses, which were always printed, now follow the same rule as every other conversion, so they appear only inside a macro's argument.[^sub-slice-parens]

The other values Cove prints with commas already put them in parentheses: the `Slice<T>` to `Slice<const T>` union read, `?.` and `??`, vector `==`, a swizzle write, a list whose spread items need temporaries, and the operator-trait and test wrappers. The plan leaves them unchanged.[^surveyed]

### Two helpers in `c_printer.cpp`

- `one_macro_argument(text)` returns `"(" + text + ")"` while `in_macro_argument` is set, else `text`. `swizzle_text` and the two conversions call it.
- `literal_or_braces(type, list, whole_initializer)` returns `list` (the braces alone) for a whole initializer outside a macro's argument. Otherwise it returns `one_macro_argument("(" + type + ")" + list)`. `str_literal_text` and `converted_slice_text` end with it, so the two conversions share one rule.

A list with a spread item reuses the parenthesized form `initializer_text` already prints when the spread items need temporaries.

### `static auto` at file scope: defined among the declarations, not declared ahead

`has_unrepeatable_type` ([src/backend/emit_c.cpp:789](src/backend/emit_c.cpp#L789)) also returns true for an inferred type (`TypeKind::Inferred`). `defined_with_declarations` then has the `.c` print the variable's definition in its place among the declarations, ordered by what it names, and `emit_top_level_group` skips it later. This is how a `static` array of unknown length or a `static` variable whose type defines a struct is already printed. For a variable only its `.c` declares, the change is a lowering fix, not a rejection: spec 7.1 lists `auto` without a type, and C23 and clang 20 accept `static auto x = 5;` at file scope.[^auto-c23] Spelling the inferred type instead would make the frontend's type the C type, which `.agents/ssot/lowering.md` rules out.[^not-spelled]

### An `auto` variable its header declares is an error (user decision, 2026-12-11)

`report_repeated_tag` gets a second case. A variable whose header declaration `header_declaration` returns (exported, or a static a test file names) and whose innermost type is `TypeKind::Inferred` is an error at its name. A `constexpr` object is excluded, because a reached one is defined in the header, initializer included, and any other is internal to its `.c` (`constexpr auto METHOD_SIZE = …` in `tests/run/file_scope_later_constants` keeps working). The message follows the tag case's:

```text
lib.cove:17:6: error: 'counted' is declared twice in the generated C, but its type is inferred from its initializer, which only its definition has; write the type (spec 7.4)
```

| Declaration at file scope | Build | Result |
|---|---|---|
| `static auto count = 5;` | any, no test names it | compiles: defined among the `.c`'s declarations |
| `auto counted = 6;` (exported) | any | the error above |
| `static auto counted = 5;`, named by a test file | `cove test` | the error above; `cove build` compiles it |
| `constexpr auto SIZE = sizeof(int);`, exported or reached | any | compiles, as today |

The error is checked where the tag case is, so it reaches the editor and `cove check` too. The test-build-only case matches the tag rule's behaviour for a reached static (`tests/project/test_mocks.sh`, line 848).[^header-auto]

---

## Internal Structure

The prototype's code, for the non-obvious parts. Keep the project's blank-line rules.

```cpp
// src/backend/instances.h, after in_static_initializer
/** While true, a macro's argument prints, which the preprocessor ends at a comma outside parentheses (C23 6.10.5). */
bool in_macro_argument = false;
```

```cpp
// src/backend/c_printer.cpp, anonymous namespace, after the declaration of initializer_text
/** `text`, a value Cove prints with commas of its own, in parentheses inside a macro's argument (C23 6.10.5). */
std::string one_macro_argument(const std::string &text) {
    return active_instances().in_macro_argument ? "(" + text + ")" : text;
}

/**
 * A converted value's brace list `list` of C type `type` (spec 7.7, 7.14): the braces alone as a whole initializer
 * outside a macro's argument, which a file-scope initializer needs (C23 6.6), else a compound literal of `type`.
 */
std::string literal_or_braces(const std::string &type, const std::string &list, bool whole_initializer) {
    if (whole_initializer && !active_instances().in_macro_argument) {
        return list;
    }

    return one_macro_argument("(" + type + ")" + list);
}
```

```cpp
// call_text, around the argument loop (lines 492-502)
bool first = receiver.empty();
bool macro = expands_as_macro(expr, printed);
bool outer = std::exchange(active_instances().in_macro_argument, macro);
out += receiver;

for (const Expr *arg : expr->args) { … unchanged … }

active_instances().in_macro_argument = outer;
…
return check_site_text(expr, macro ? forward_marks(out) : out);
```

```cpp
// src/sema/check.cpp, report_repeated_tag, after `const Type *base = innermost(decl.type);`
if (declared && base->kind == TypeKind::Inferred && !sym->is_constexpr_object()) {
    error(decl.name.loc, "'" + decl.name.name + "' is declared twice in the generated C, but its type is inferred " +
                             "from its initializer, which only its definition has; write the type (spec 7.4)");

    return;
}
```

```cpp
// initializer_text, the end of the list branch (lines 1065-1069)
// C leaves the order of a list's items unspecified (C23 6.7.10), so temporaries are assigned before it.
if (prefixes.empty() && !(spread && active_instances().in_macro_argument)) {
    return out + "}";
}

return "(" + prefixes + "(" + active_instances().spelled_type(init->spread_type) + ")" + out + "})";
```

---

## Ordered Implementation Steps

1. **Tests that fail first.** Create `tests/run/macro_argument_commas/` and `tests/run/file_scope_static_auto/` with the files in `## Expected Behaviour`. Run each with the current compiler, `build/debug_checked/cove run main.cove` in the test's directory. The first must fail with `too many arguments provided to function-like macro invocation`, and the second with `a type specifier is required for all declarations`. Make the test edits for the header case listed in `## Expected Behaviour`: `tests/diagnostics/header_declarations` (new line in `lib.cove` and `expected.txt`), the two diagnostics tests that keep `auto` on a variable only the `.c` declares, and the new `case_fails` in `tests/project/test_mocks.sh`. With the current compiler, `header_declarations` misses its new line and the `test_mocks.sh` case does not fail.
2. **`src/backend/instances.h`:** add `in_macro_argument` after `in_static_initializer` (line 70), with the doc comment from `## Internal Structure`.
3. **`src/backend/c_printer.cpp`, helpers:** add `#include <utility>` after `#include <algorithm>` (line 7), for `std::exchange`. Add `one_macro_argument` and `literal_or_braces` after the declaration `std::string initializer_text(const Initializer *init);` (line 25).
4. **`str_literal_text`** (line 36): return `literal_or_braces("struct " + literal->str_literal->c_name, value, whole_initializer)`. Add to its doc comment that inside a macro's argument the value is always the compound literal, in parentheses.
5. **`converted_slice_text`** (line 64): return `literal_or_braces(slice, value, whole_initializer)`. This deletes the `expr->op == ":"` case. Rewrite the doc comment's "a sub-slice's in parentheses for a macro's argument (C23 6.10.5), unless a whole initializer" as "in parentheses inside a macro's argument (C23 6.10.5), where a whole initializer is one too". Check: `grep -n 'expr->op == ":" ? "(("' src/backend/c_printer.cpp` finds nothing.
6. **`swizzle_text`** (line 267): `return lanes.prefix.empty() ? one_macro_argument(literal) : "(" + lanes.prefix + ", " + literal + ")";`.
7. **`call_text`** (lines 492-502): compute `macro` and set the flag before the receiver and the argument loop. Restore the flag after the loop. Pass `macro` to the final `check_site_text` instead of calling `expands_as_macro` a second time. See `## Internal Structure`. Check: `grep -c 'expands_as_macro(expr, printed)' src/backend/c_printer.cpp` gives 1.
8. **`initializer_text`** (lines 1043-1069): declare `bool spread = false;` after `prefixes`. Set it to `true` in the branch that appends a spread item's lanes (line 1060). Replace the `spelled` line and the final `return` with the `if` and `return` from `## Internal Structure`. Keep the comment about C23 6.7.10 above the `if`.
9. **`src/backend/emit_c.cpp`, `has_unrepeatable_type`** (line 798): `return (type->kind == TypeKind::Tag && type->tag->has_body) || type->kind == TypeKind::Inferred;`. In its doc comment (lines 784-787), list "an inferred type, which C23 gives only a definition (6.7.10)" among the types. In `defined_with_declarations`' comment (lines 802-805), add "or inferred" after "unsized".
10. **`src/sema/check.cpp`, `report_repeated_tag`** (line 178): add the `Inferred` case from `## Internal Structure` before the tag case. Extend its doc comment: "…since C would read each as a new type, or whose type is inferred, which C gives only a definition (spec 7.4)". Check: `grep -n 'is inferred from its initializer' src/sema/check.cpp` finds one line.
11. **Build and run.** Run `make`, which builds `build/debug_checked/cove` with clang-tidy as an error gate. Both new tests must now print their `expected.txt`, compiled with `tests/run.sh`'s `STRICT_C` flags, and the diagnostics tests must print theirs (`## Verification`).
12. **Documents and records:** make the edits listed in `## Documentation Impact`.
13. **Full run:** `make test` must pass (`## Verification`).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/run/macro_argument_commas/m.h` |
| Create | `tests/run/macro_argument_commas/main.cove` |
| Create | `tests/run/macro_argument_commas/expected.txt` |
| Create | `tests/run/file_scope_static_auto/main.cove` |
| Create | `tests/run/file_scope_static_auto/expected.txt` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `tests/diagnostics/header_declarations/lib.cove` |
| Modify | `tests/diagnostics/header_declarations/expected.txt` |
| Modify | `tests/diagnostics/unsupported_declarations/main.cove` |
| Modify | `tests/diagnostics/return_list_auto_paren/main.cove` |
| Modify | `tests/diagnostics/return_list_auto_paren/expected.txt` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `docs/spec.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/lowering.md` |
| Modify | `.agents/ssot/array-slices.md` |
| Modify | `.agents/ssot/generated-c.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Both tests run through `tests/run.sh`: each must print its `expected.txt`, and its generated C must compile under `STRICT_C` (`-pedantic-errors -Werror -Wall -Wextra` and the declaration warnings).

**`tests/run/macro_argument_commas/m.h`:**

```c
#define LEN_OF(s) ((s).len)
#define ID(x) (x)
```

**`tests/run/macro_argument_commas/main.cove`:**

```cove
// A value Cove prints with commas of its own, inside a C macro's argument (spec 7.4): a conversion to `Str` or `Slice`
// in a brace list and outside one, a constant sub-slice, a swizzle and a spread list, each one argument of the macro.
import c "m.h";
import std::io;
import std::slice { Slice };
import std::string { Str };

struct Words {
    Slice<int> s;
}

struct Named {
    Str name;
}

int main(void) {
    int a[3] = { 1, 2, 3 };
    size_t whole = LEN_OF((Words){ a }.s);
    size_t part = LEN_OF((Words){ a[1:3] }.s);
    size_t designated = LEN_OF((Words){ .s = a }.s);
    Named n = ID((Named){ "abc" });
    io::printf("brace %zu %zu %zu %zu\n", whole, part, designated, n.name.len);

    Slice<int> s = {};
    Str t = {};
    ID(s = a);
    ID(t = "four");
    io::printf("assign %zu %zu\n", s.len, t.len);

    float<4> v = { 1, 2, 3, 4 };
    float<2> yx = ID(v.yx);
    float<4> same = ID((float<4>){ v });
    io::printf("vector %.0f %.0f %.0f\n", (double)yx.x, (double)same.w, (double)ID(v.zw).y);

    return 0;
}
```

**`expected.txt`:**

```text
brace 3 2 3 3
assign 3 4
vector 2 4 4
```

Lines of the generated `main.c`, as the prototype printed them:

```c
size_t whole = LEN_OF((struct main__Words){((struct std__slice__Slice__int){ a, sizeof (a) / sizeof (a)[0] })}.s);
size_t part = LEN_OF((struct main__Words){((struct std__slice__Slice__int){ (a) + (1), (3) - (1) })}.s);
struct main__Named n = ID((struct main__Named){((struct std__string__Str){ "abc", sizeof("abc") - 1 })});
ID(t = ((struct std__string__Str){ "four", sizeof("four") - 1 }));
```

**`tests/run/file_scope_static_auto/main.cove`:**

```cove
// File-scope `static auto` variables (spec 7.1, 7.4): each defined in its place among the declarations, read above its
// definition, naming a later static and a later function, with a qualifier and `thread_local`.
import std::io;

/** `count`, read above its definition. */
static int read_count(void) {
    return count;
}

static auto first = &count;
static auto count = 5;
static const auto name = "abc";
static auto call = &twice;
static int later = 9;
static auto at_later = &later;
static thread_local auto rate = 2.5;

/** Twice `n`. */
static int twice(int n) {
    return 2 * n;
}

int main(void) {
    static auto local = 7;
    io::printf("%d %d %s %d %d %.1f %d\n", read_count(), *first, name, call(4), *at_later, rate, local);

    return 0;
}
```

**`expected.txt`:**

```text
5 5 abc 8 9 2.5 7
```

In the `.c`'s declarations, `count` is printed as `static auto  main__count = 5;` before `static auto  main__first = &main__count;`, because `first` names it. `static int main__later;` is still declared ahead of `at_later`. No `static main__<name>;` line without a type is printed (manual check: `cove emit main.cove` and grep `cove-out/main.c`).

**The header case.** Append to `tests/diagnostics/header_declarations/lib.cove`, after its last line (15), a blank line and

```cove
auto counted = 6;
```

and append to its `expected.txt`, as the last line:

```text
lib.cove:17:6: error: 'counted' is declared twice in the generated C, but its type is inferred from its initializer, which only its definition has; write the type (spec 7.4)
```

Extend the file's first comment: "…may not define a type or have an inferred one, and may not name a static the header does not declare."

The test-build case goes in `tests/project/test_mocks.sh`, after the `'hidden'` case at line 848, with the comment above it extended to "one of anonymous struct type would define the struct again, one of inferred type has no type to declare, and one that names a static no test names would name an undeclared one":

```sh
case_fails "'counted' is declared twice in the generated C, but its type is inferred from its initializer" \
    'static auto counted = 5;\n' '[[test]] void t() { test::equal<int>(lib::counted, 5); }\n'
```

Two diagnostics tests use an exported `auto` at file scope as a form that stays valid, and would now get the new error as well. Each becomes `static`, which keeps the form the test is about:

- `tests/diagnostics/unsupported_declarations/main.cove` line 9: `auto m = 1;` becomes `static auto m = 1;`. Its `expected.txt` does not change.
- `tests/diagnostics/return_list_auto_paren/main.cove` line 3: `auto (x) = 1;` becomes `static auto (x) = 1;`. In its `expected.txt`, the first line's column moves from `main.cove:3:7:` to `main.cove:3:14:`; the rest of that line stays.

The prototype printed exactly these diagnostics for all three tests, and failed the `test_mocks.sh` case with the message above at `source/lib.cove:1:13`.

**Unchanged output.** Outside a call that may be a macro's, the generated C stays as it was, except that a constant sub-slice loses its outer parentheses. No `tests/run` `expected.txt` changes, and among the diagnostics tests only the three named above change. `tests/run/sub_slices` (`LEN_OF(counts[1:3])`) keeps its output, since its sub-slice is a macro's argument. `tests/project/test_vector_types.sh` greps `(…){ v[1], v[0] }` from `Vec2 yx = v.yx;`, which is not in a macro's argument, so it still matches.

---

## Verification

- `make` succeeds (clang-tidy gate).
- The two new tests pass. From the test directory, `"$COVE" run "${STRICT_C[@]}" main.cove` (with `STRICT_C` taken from `tests/run.sh`) prints `expected.txt`.
- `make test` passes. Run it through the memory-guarded wrapper the project uses for test runs, one heavy run at a time.
- Size: `git diff 33d9dc7f -- src | grep -E '^[+-][^+-]' | grep -vE '^[+-][[:space:]]*(//|/?\*|$)' | grep -c '^+'` gives at most 32, and the same count with `'^-'` gives at most 8. Use the commit the implementation branch starts from in place of 33d9dc7f if the stack has merged by then.
- `grep -n 'in_macro_argument' src/backend/*.cpp src/backend/*.h` lists the field, its set and restore in `call_text`, and its reads in `one_macro_argument`, `literal_or_braces` and `initializer_text`, and nothing else.

---

## Documentation Impact

- **`docs/spec.md` 7.4**, after the `#line` bullet (line 830, which ends "…or is a name that only the C compiler knows."): add a bullet. Inside the arguments of a call taken as a macro's, a value Cove prints with commas of its own is one expression in parentheses: a conversion to `Str` or `Slice` (7.7, 7.14), as a compound literal and never as a bare brace list, a swizzle of several lanes, and a list with a spread item (7.11). The preprocessor then splits the argument where the Cove text does (C23 6.10.5). Give the example `LEN_OF((W){ a }.s)` → `LEN_OF((struct m__W){((struct std__slice__Slice__int){ a, sizeof (a) / sizeof (a)[0] })}.s)`.
- **`docs/spec.md` 7.4**, line 829, after "A `static` variable may, as its definition is its only declaration.": add "A variable its header declares may not have an inferred type either, as C23 infers a type only from an initializer, which only the definition has (6.7.10): an exported `auto counted = 6;` is an error, `'counted' is declared twice in the generated C, but its type is inferred from its initializer, which only its definition has; write the type`, and so is a `static auto` that a test file names (7.9). A `static auto count = 5;` that no test names is defined among its `.c`'s declarations, its only declaration."
- **`docs/spec.md` 7.1**, line 681: "`auto` without a type (C23's inference)" becomes "`auto` without a type (C23's inference; a file-scope variable that its module's header declares spells its type, 7.4)".
- **`docs/spec.md` 7.7**, line 1008: "is the whole initializer of an object or of a brace list item" becomes "is the whole initializer of an object or of a brace list item, outside a macro's argument (7.4),".
- **`docs/spec.md` 7.14**, line 1308: make the same insertion after "of a brace list item". Delete "its compound literal in parentheses, so that it is one argument of a C macro," from the sub-slice sentence. In the table, the row `total(counts[FROM:])` (line 1318) becomes `m__total((struct std__slice__Slice__const_int){ (counts) + (m__FROM), (4) - (m__FROM) })`.
- **`ARCHITECTURE.md` item 5** (line 9):
    - In "…in the same two forms, its compound literal in parentheses for a macro's argument, a compound literal as an `auto` object's initializer…", replace "its compound literal in parentheses for a macro's argument" with "inside a call that may be a macro's, whose arguments `call_text` prints with `Instances::in_macro_argument` set, a compound literal in parentheses, never the braces alone (`literal_or_braces`, `one_macro_argument`), as is a swizzle's compound literal and a list with a spread item, so the preprocessor splits each argument where the Cove text does".
    - In "the variables that cannot be declared ahead (`defined_with_declarations`)", add "(`has_unrepeatable_type`: an array of unknown length, a type that defines a tag, or an inferred type)".
- **`.agents/ssot/lowering.md`**, Plan choices: add "From the generated-c-compile-fixes plan (2026-12-11): inside the arguments of a call that may be a macro's (`expands_as_macro`), a value Cove prints with commas of its own (a conversion to `Str` or `Slice`, a swizzle, a list with a spread item) is one expression in parentheses, a conversion never the braces alone, so the C preprocessor reads the arguments the Cove text has; outside them the output is unchanged, and a constant sub-slice is no longer always in parentheses."
- **`.agents/ssot/array-slices.md`**, line 40: replace "A constant sub-slice outside a whole initializer prints its compound literal in parentheses, so that it is one argument of a C macro;" with "A constant sub-slice prints as every conversion does inside a macro's argument (lowering.md);" and keep the rest of the line.
- **`.agents/ssot/generated-c.md`**:
    - Plan choices: add "From the generated-c-compile-fixes plan (2026-12-11): a file-scope `static` variable whose type is inferred is defined among its `.c`'s declarations, not declared ahead, as C23 infers its type only from its initializer and clang 20 rejects an `auto` definition after a declaration that spells the type."
    - Add a `## Decisions` section before `## Plan choices`, holding: "A file-scope variable whose type is inferred and that its module's header declares, an exported one or a static a test file names, is an error that says to write its type, as spec 7.4's rule for a type that defines a struct (user decision, 2026-12-11, the recommendation of the generated-c-compile-fixes plan approved): C23 infers the type only from the initializer, which the header's declaration lacks, and spelling the type Cove infers would break lowering.md's rule; a `constexpr` one stays, as its header declaration is its definition."
- **`.agents/ssot/README.md`**, the Generated C line: append "; a file-scope `auto` variable its header declares an error" before the final period.
- No change to the tour, `docs/from-c.md`, `docs/rationale.md`, the README or `docs/std/`. None of them shows a converted value inside a macro's argument or a file-scope `auto`. The rationale's generated-C examples are calls of Cove functions and stay as printed.

---

## Potential Challenges

- **`receiver_text` prints before the flag is set.** It is computed at the top of `call_text`, so a method call's receiver prints under the enclosing call's flag. The receiver sits inside the method call's own parentheses, so at worst it gains a harmless extra pair. Do not move `receiver_text`.
- **A spread list in parentheses joins the list's own commas.** `F((float<4>){ v2, 1, 2 })`, for a macro whose expansion uses the three pieces apart, gets one argument instead of the C reading's three. Cove already warns about such a spanned argument (spec 2.4), and the C compiler reports the expansion before and after the change. The existing form with temporaries joins them in the same way.
- **clang-tidy.** `std::exchange` needs `<utility>` (misc-include-cleaner). A `bool` parameter pair passed positionally (`literal_or_braces(type, list, true)`) matches the existing `str_literal_text(expr, true)` calls.

---

## Critical Files

- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `str_literal_text` (32), `converted_slice_text` (45), `swizzle_text` (258), `expands_as_macro` (417), `call_text` (452), `declarator_entry_text` (615, the `in_static_initializer` precedent), `initializer_text` (1034).
- [src/backend/instances.h:70](src/backend/instances.h#L70): `in_static_initializer`, the flag this plan copies.
- [src/backend/emit_c.cpp:789](src/backend/emit_c.cpp#L789): `has_unrepeatable_type` and `defined_with_declarations` (807), the precedent for (b).
- [docs/spec.md](docs/spec.md) 7.4 (lines 829-830), 7.7 (1008), 7.14 (1308-1318).
- `.agents/ssot/lowering.md`, `.agents/ssot/generated-c.md`, `.agents/ssot/macro-calls.md` (how a macro call's arguments are counted and read).
- `tests/run/sub_slices/`: the existing macro-argument case, `LEN_OF(counts[1:3])`.

---

## Non-Goals

- **Exact macro detection.** `expands_as_macro` is wider than the preprocessor (`.agents/ssot/line-mapping.md`), so some calls that are no macro's get the parenthesized form, which is valid C with the same meaning. Narrowing it is line-mapping's follow-up.
- **Commas the user wrote.** A brace list with several items in a macro's argument is split by the preprocessor as C splits it, and Cove counts those arguments as C does (spec 2.4). The rule touches only the commas Cove adds.
- **Constant contexts inside a macro's argument.** A conversion in a brace list inside a macro's argument at file scope now prints a compound literal, which a static initializer cannot hold. That needs a user's compound literal or a macro call in a file-scope initializer, which no test or std code has, and the C compiler reports it.

---

## Notes

[^prototype]: Measured on a copy of 3f4242f0 with the design applied: the diff over `src/` adds 26 counted lines and removes 7, of which the error in `report_repeated_tag` adds 5. The three diagnostics tests and the `test_mocks.sh` case of `## Expected Behaviour` gave the stated output with that build. The runs below predate the error, which no other `.cove` file of `lib/`, `tests/` or the documents meets: none has another file-scope `auto` variable outside a `constexpr`. With the build before the error, the three reproductions in `## Expected Behaviour` printed their output under `STRICT_C`. Every single-file `tests/run` program printed its `expected.txt` (the four multi-module tests need the project runner and were compared against the unmodified compiler, which gave the same result), and `cove test` in a copy of `tests/std` passed 412 of 412. The prototype inlined the brace test in both conversions. The plan's `literal_or_braces` shares it, for about the same count.

[^nearest-call]: The arguments of a call that is not a macro are inside its parentheses, which protect every comma, so resetting the flag to false there leaves their output unchanged. A `Paren` or a comma expression inside a macro's argument keeps the flag set and so gets an extra, harmless pair of parentheses. Tracking parentheses as well would cost code for no change in meaning.

[^why-flag]: The spec's 7.14 argument: a brace list of an address constant and an integer constant expression is a constant initializer at file scope, while a compound literal is not (C23 6.6). So the braces-alone form must stay wherever a static initializer can stand, and only a macro's argument can trade it for a parenthesized compound literal. Always parenthesizing every compound literal Cove prints would need no flag for the non-whole forms. But it would still need one for the brace forms and spread lists, and it would change every `Str` argument across std's generated C.

[^sub-slice-parens]: The slices stack printed a constant sub-slice's compound literal in parentheses everywhere, as its only defence against a macro. With the flag, that special case (`expr->op == ":"` in `converted_slice_text`) goes, and the sub-slice follows the conversions' rule. The one visible change outside macros is spec 7.14's table row for `total(counts[FROM:])`.

[^surveyed]: Checked by printing each form as `ID(...)`'s argument with `#define ID(x) (x)`. The array-to-slice and `Str` compound literals, the swizzle and the spread list failed. `?.` with `??`, vector `==`, `s[i]`, a method call on a temporary receiver, auto-deref through `**`, and the union read compiled. A swizzle write `ID(v.xy = w2)` compiles and only warns `-Wunused-value` as a statement, which is the macro's `(x)` around a comma expression and outside this plan.

[^auto-c23]: C23 6.7.1 allows `auto` at file scope when the type is inferred, and 6.7.10 infers it from the initializer. clang 20 with `-std=c23 -pedantic-errors -Werror -Wall -Wextra` accepts `static auto x = 5;` and `auto y = 6;` alone at file scope. It rejects `static int x; static auto x = 5;` and `static typeof(5) x; static auto x = 5;` with "redefinition of 'x' with a different type: 'auto' vs 'int'". So no declaration ahead of an `auto` definition works, whatever type it spells. `.agents/ssot/supported-c.md` records that a file-scope `auto x = 1;` parses, and `tests/diagnostics/unsupported_declarations` keeps `auto m = 1;` as a supported form. That test only runs `cove emit`, which is why the broken C went unnoticed.

[^not-spelled]: Printing `static int x;` ahead and `static int x = 5;` as the definition would compile. But it converts the initializer to a type the frontend computed, and `.agents/ssot/lowering.md` (user decision) keeps lowerings from depending on Cove understanding a type to convert into it. Defining the variable in place needs no type at all.

[^header-auto]: For an exported `auto y = 6;`, the header prints `extern main__y;`, and the same happens in a test build for a `static auto` that a test file names. Importers need a type, and C has no `auto` declaration without an initializer. Three answers were put to the user, who chose the first on 2026-12-11. The error extends an existing rule for about 5 lines. Printing the header declaration and the definition through the initializer's type, `extern typeof((void)0, (<init>)) m__y;`, would have cost about 30 to 40 lines, plus extending the header's rules on what a declaration may name to the initializer. Spelling Cove's inferred type is ruled out by `[^not-spelled]`. The prototype of the error added 5 counted lines to `report_repeated_tag`.

## Implementation Notes

- **Size.** Measured against the branch's start point, 9606c2eb (the plan names 33d9dc7f): 30 code lines added and 7 removed in `src/`, within the budget of 32 and 8.
- **Two code commits.** The two fixes are independent, so each has its own code commit and documentation commit; ARCHITECTURE.md and the decisions are one tooling commit for both.
- **`defined_with_declarations`' comment** (step 9). On `main` it no longer says "unsized"; it names "a variable of a type has_unrepeatable_type gives", whose comment now lists the inferred type. So it stays as it is.
- **`initializer_text`'s comment** (step 8). The comment about C23 6.7.10 above the `if` now also says why a spread list inside a macro's argument takes the parenthesized form, since the `if` decides both.
- **`converted_slice_text`'s comment** (step 5). The plan's replacement text dropped the "a compound literal unless a whole initializer" part of the old sentence. The comment keeps it: "a compound literal unless a whole initializer, in parentheses inside a macro's argument (C23 6.10.5), where a whole initializer is one too".
- **Spec 7.4, beyond `## Documentation Impact`.** The first bullet lists the variables the `.c` defines among its declarations ("an array of unknown length or one whose type defines a struct, union or enum"), which would have been incomplete; it now adds "or one whose type is inferred". The header bullet's new sentences are split by WRITING.md's one-rule-per-sentence, and add that a `constexpr` object may have an inferred type, as a header that holds it defines it, initializer included, which `report_repeated_tag` exempts.
- **Checks.** `make test`, through the memory-guarded wrapper, passed 600 of 600 checks with none skipped. The audit's first round found nothing BLOCKING, so it stopped there; its advisories are in the report.
