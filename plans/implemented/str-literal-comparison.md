# Operators With a Struct Operand, String Literals Included — Implementation Plan

## Overview

Cove accepts `got == "127.0.0.1:9"` with `Str got` and prints it to C as written. C has no `==` on a structure, so clang rejects it. The bug covers every operator with a structure or union operand, not only `Str` beside a literal:

- An operator of `std::ops` (`==`, `!=`, `<`, `<=`, `>`, `>=`, `+`, `-`, `*`, `/`) calls the impl only when both operands have one struct type ([src/sema/check_expr.cpp:1246](src/sema/check_expr.cpp#L1246)). Spec 8.8 leaves "any other mix" to the C compiler, and for a struct the C compiler always rejects the mix.[^c-rejects]
- Every other operator with such an operand also reaches C: `p % 2`, `p << 1`, `-p`, `~p`, `*p`, `p++`, `++p` and `p += 1`. Only `!`, `&&`, `||`, a condition and the first operand of `?:` are reported today ([src/sema/check_expr.cpp:311](src/sema/check_expr.cpp#L311), `reject_record_operand`).[^probes]

After this plan, two rules close the bug:

1. **An operator of `std::ops` with a struct operand calls that struct's impl.** It takes the left operand's struct when both are structs. The other operand converts to the struct as if by assignment, as a call's argument does. So `got == "abc"` converts the literal to a `Str` by spec 7.7 and calls `impl ops::Eq for Str`. A value that does not convert gets the conversion error of spec 7.1 at that operand, with a note naming the impl's function. One predicate, `operator_struct`, picks the struct for the checker and for the enum question's `cove_operator`.
2. **Any other operator with a structure or union operand is Cove's error at that operand.** This covers prefix and postfix operators, binary operators and compound assignments. Each error cites its C23 clause, through the existing `reject_record_operand`.

The plan changes `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_constant.cpp` and `src/sema/check_internal.h`. It extends `tests/run/str_literals/` and adds `tests/diagnostics/struct_operands/`. It updates spec 7.1, 7.7 and 8.8, the string-literal rationale page, the tour, `docs/from-c.md`, `docs/std/string.md`, `docs/std/ops.md`, `ARCHITECTURE.md` and three ssot files.

**Budget (hard): at most 60 added code lines and a net of at most +40 in `src/`; at most 95 added lines and a net of at most +70 in all, comments and blank lines included. A changed line counts as one added and one removed, as the Verification formulas measure.** About 50 added and 17 removed code lines are planned, a net of +33.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"An operator trait's operator calls the impl only on two values of one struct type; any other mix is C's"** (spec 8.8, ssot `bounds-and-operator-traits.md`). Two places decide it: `binary_type` ([src/sema/check_expr.cpp:1246](src/sema/check_expr.cpp#L1246), `left == right && … TagKind::Struct`) and `cove_operator` ([src/sema/check_constant.cpp:1192](src/sema/check_constant.cpp#L1192), the same test, copied, "as binary_type compares"). Both now call one predicate, `operator_struct(left, right)`, and neither keeps its own test. Six more places read the result through `Expr::bound_trait` and `Expr::receiver_type`, which `record_operator` sets: `binary_text` and `operand_text` ([src/backend/c_printer.cpp:742](src/backend/c_printer.cpp#L742), [:767](src/backend/c_printer.cpp#L767)), `emit_c.cpp:518` and `:571`, `warn_unused_operator` ([src/sema/check.cpp:568](src/sema/check.cpp#L568)), `unused_imports.cpp:619` and `index.cpp:1737`. They assume both operands have type `receiver_type`. The conversion keeps that true, so none of them changes.
2. **"A structure or union operand is Cove's error only as a condition, the first operand of `?:`, or an operand of `!`, `&&` or `||`"** (spec 7.1, ssot `conversions.md`). The rule's one place stays `reject_record_operand`, which now returns whether it reported. Each operator family calls it once with that family's C23 clause: `unary_type`, `operand_type` (postfix), `binary_type` and `assign_type` (compound assignment). The `&&`/`||` call and the `!` call are folded into the new ones, so no family keeps a second call.

### The other operand converts, as a call's argument does

`struct_operator_type` ([src/sema/check_impl.cpp:748](src/sema/check_impl.cpp#L748)) finds the impl as now. Then it converts each operand whose unqualified type is not the struct by `convert_value(operand, type, operand->loc)`, the conversion every initializer, argument and `=` uses. On failure it adds one note at the operator and returns the unknown type. The precedent is the call argument: `check_call_arguments` converts each argument to its parameter by `convert_value(args[i], params[at], args[i]->loc)` ([src/sema/check_expr.cpp:626](src/sema/check_expr.cpp#L626)). The impl's function takes `const Self *`, so its target is known exactly as an argument's is.[^why-convert]

| Source, `Str got`, `const char *c`, `String s`, `P` with `impl ops::Eq` | Result |
|---|---|
| `got == "abc"`, `"abc" == got`, `got < "abd"` | the literal becomes a `Str`; `Str`'s `equals` or `compare` is called |
| `got == (flag ? "a" : "b")`, `got <= ("abc")` | converts as above, as spec 7.7 converts a `?:` and parentheses |
| `got == c` | `cannot convert 'const char *' to 'struct Str': …`, the existing `to_str()` note, then the operator note |
| `s == "abc"` | `cannot convert 'char *' to 'struct String': …`, then the operator note |
| `s == got` | the left operand's struct wins: `cannot convert 'struct Str' to 'struct String': …`, then the operator note[^left-wins] |
| `p == 3` | `cannot convert 'int' to 'struct P': …`, then the operator note |
| `p == p`, `got == got` | unchanged: the impl is called; neither operand converts |

An operand that already has the struct type is not converted.[^guard]

### One predicate names the struct

`operator_struct(const SemType *left, const SemType *right)` returns `left` when it is a struct (`SemKind::Tag`, `TagKind::Struct`), else `right` when that is one, else null. Either argument may be null, as `cove_operator` passes null for an operand it cannot type. It is a free function beside `is_lvalue` in `src/sema/check_impl.cpp`, declared in `src/sema/check_internal.h` beside `is_std_str`. Unions, vectors and matrices are not structs, so it never picks them.

### The conversion lowers through code that already exists

A converted literal is a `StringLiteral` with `str_literal` set. `is_lvalue` already counts a string literal as an lvalue, and its type is now the unqualified `Str`. So `record_operator` passes it by address, and `operand_text` prints `&` before the compound literal that `str_literal_text` writes. A call or a `?:` operand is not an lvalue and is copied into a one-element array, as today. No backend change is needed.[^address]

| Cove, in module `m` | Generated C |
|---|---|
| `n = got == "hi";` | `n = std__string__Str__std__ops__Eq__equals__inline__(&got, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });` |
| `n = name() == "cove";` | `n = std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ m__name() }, &(struct std__string__Str){ "cove", sizeof("cove") - 1 });` |

### Every other operator reports a structure or union operand with its C23 clause

`reject_record_operand` keeps its message, `<what> cannot have the structure or union type '<type>' (<clause>)`. The existing `!`, `&&` and `||` messages come out word for word as before, so `tests/diagnostics/incompatible_conversions` does not change. The clauses follow the C23 numbering the code already cites (`!` 6.5.4.3, `&&` 6.5.14, cast 6.5.5).[^clauses]

| Operator | `what` | Clause |
|---|---|---|
| prefix `++`, `--` | `the operand of '++'` | C23 6.5.4.1 |
| unary `*` | `the operand of '*'` | C23 6.5.4.2 |
| unary `-`, `+`, `~`, `!` | `the operand of '-'` | C23 6.5.4.3 |
| postfix `++`, `--` | `the operand of '++'` | C23 6.5.3.5 |
| `*`, `/`, `%` | `an operand of '%'` | C23 6.5.6 |
| `+`, `-` | `an operand of '+'` | C23 6.5.7 |
| `<<`, `>>` | `an operand of '<<'` | C23 6.5.8 |
| `<`, `<=`, `>`, `>=` | `an operand of '<'` | C23 6.5.9 |
| `==`, `!=` | `an operand of '=='` | C23 6.5.10 |
| `&`, `^`, `\|` | `an operand of '&'` | C23 6.5.11, 6.5.12, 6.5.13 |
| `&&`, `\|\|` | `an operand of '&&'` | C23 6.5.14, 6.5.15 |
| compound assignment (`+=` …) | `an operand of '+='` | C23 6.5.17.3 |

A binary operator of `std::ops` reaches this check only when neither operand is a struct, so only with a union operand. Both operands are checked, so `u == u` gives two errors, one at each `u`, as `flag && a` already reports each operand. An operand Cove cannot tell the type of is not judged, as before.

### Scalar operands stay the C compiler's

`q * 2` with a pointer `q`, `d % 2` with a `double` and `*n` with an `int` are C constraint violations that Cove also passes through today. They are no struct or union matter, and ssot `conversions.md` keeps scalar and pointer rules with the C compiler. This plan records them as a known gap and raises them with the user.[^scalars]

---

## Public API

Internal to the checker (`src/sema/check_internal.h`):

```cpp
// New free function, beside is_std_str.
const SemType *operator_struct(const SemType *left, const SemType *right);

// Checker members whose return type changes from void to bool: true when they reported an error.
bool reject_record_operand(const Expr *operand, const std::string &what, const std::string &rule);
bool convert_value(Expr *value, const SemType *target, const Loc &loc);
```

`check_expr.cpp`'s anonymous namespace gains `std::string_view binary_clause(std::string_view op)`.

---

## Internal Structure

`struct_operator_type`, after the existing impl check and before `return record_operator(…)`:

```cpp
    // Each operand converts to `type` as a call's argument does, so a string literal beside a `Str` becomes one (spec
    // 7.7, 8.8); an operand of that type already needs nothing.
    for (Expr *operand : {expr->lhs, expr->rhs}) {
        if (_types.without_quals(operand->sem) != type && convert_value(operand, type, operand->loc)) {
            note(expr->loc, "'" + std::string(entry.op) + "' on '" + describe_type(type) + "' calls '" +
                                std::string(entry.method) + "' of its impl of '" + std::string(entry.trait) +
                                "' from std::ops, which takes two '" + describe_type(type) + "' values (spec 8.8)");

            return _types.unknown();
        }
    }
```

`binary_clause`, at the top of `check_expr.cpp`'s first anonymous namespace ([src/sema/check_expr.cpp:20](src/sema/check_expr.cpp#L20)):

```cpp
/** The clause of C23 that gives the binary operator `op` its operand types (spec 7.1). */
std::string_view binary_clause(std::string_view op) {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 18> CLAUSES = {{
        {"*", "C23 6.5.6"},   {"/", "C23 6.5.6"},   {"%", "C23 6.5.6"},   {"+", "C23 6.5.7"},   {"-", "C23 6.5.7"},
        {"<<", "C23 6.5.8"},  {">>", "C23 6.5.8"},  {"<", "C23 6.5.9"},   {"<=", "C23 6.5.9"},  {">", "C23 6.5.9"},
        {">=", "C23 6.5.9"},  {"==", "C23 6.5.10"}, {"!=", "C23 6.5.10"}, {"&", "C23 6.5.11"},  {"^", "C23 6.5.12"},
        {"|", "C23 6.5.13"},  {"&&", "C23 6.5.14"}, {"||", "C23 6.5.15"},
    }};

    return std::ranges::find(CLAUSES, op, &std::pair<std::string_view, std::string_view>::first)->second;
}
```

Every `ExprKind::Binary` operator is one of the 18; the comma operator is `ExprKind::Comma` and `=` is `ExprKind::Assign`. Let `clang-format` lay the table out.

---

## Ordered Implementation Steps

1. **Tests first.** In `tests/run/str_literals/main.cove`, add `check_operators()` and the generic `matches<T>` from _Expected Behaviour_. Call `check_operators();` in `main` after `check_assignments();`, and append its lines to `expected.txt` before `view 3`. Create `tests/diagnostics/struct_operands/main.cove` as _Expected Behaviour_ gives it. Check: `build/release/cove emit` on the new diagnostics test prints no error today (the bug), and the run test fails to compile its C.
2. **`src/sema/check_internal.h`.** Declare `operator_struct`, with a doc comment, after `is_std_str` (line 94). Change `reject_record_operand` (line 502) and `convert_value` (line 506) to return `bool`.
3. **`src/sema/check_expr.cpp`, the reporters.** `reject_record_operand` (line 311) returns true after its `error`, else false; its doc comment says so. `convert_value` (line 501) stores `check_conversion`'s result, adds the slice note as now, and returns the result; its doc comment adds "true after an error".
4. **`src/sema/check_impl.cpp`.** Define `operator_struct` after `is_lvalue` (line 48). Add the conversion loop of _Internal Structure_ to `struct_operator_type` (line 748). Rewrite its doc comment to: an operator trait's operator with an operand of the struct `type`, which `operator_struct` picks; an impl of the trait must apply to it (O3), and the other operand converts to `type` as if by assignment (spec 7.7, 8.8).
5. **`src/sema/check_expr.cpp`, `binary_type` (line 1231).** Replace the struct branch at lines 1246–1248 with `const SemType *self = entry != nullptr ? operator_struct(left, right) : nullptr;` and `if (self != nullptr) { return struct_operator_type(expr, *entry, self); }`. Update the comment above `opaque` to "or with a struct operand (spec 8.8)". After the vector branch (lines 1259–1261) and before `convert_to_float_param`, add the comment `// C defines no binary operator on a structure or union (spec 7.1).` and two `reject_record_operand` calls, one per operand, with `"an operand of '" + op + "'"` and `std::string(binary_clause(op))`. Delete the `if (op == "&&" || op == "||") { … }` block at lines 1281–1284. Add `binary_clause` as _Internal Structure_ shows. Check: `grep -n 'C23 6.5.14' src/sema/check_expr.cpp` gives one line, in the table.
6. **`unary_type` (line 1123).** After the matrix block that returns (ending at line 1147), before `if (op == "*")` (line 1149), add `// C defines no prefix operator but '&' on a structure or union (spec 7.1).` and `reject_record_operand(expr->lhs, "the operand of '" + op + "'", op == "++" || op == "--" ? "C23 6.5.4.1" : op == "*" ? "C23 6.5.4.2" : "C23 6.5.4.3");`. The `if (op == "!")` block keeps only its `return _types.builtin(BuiltinKind::Int);`. Check: `grep -c 'reject_record_operand' src/sema/check_expr.cpp` counts the definition, `conditional_type`'s, one here, one in `operand_type`, two in `binary_type` and two in `assign_type`: 8.
7. **`operand_type` (line 247).** Append `|| reject_record_operand(expr->lhs, "the operand of '" + expr->op + "'", "C23 6.5.3.5")` to the `rejected` chain, after `reject_matrix_unary`, so a matrix gets only its own error.
8. **`assign_type` (line 776).** At the start of the `if (expr->op != "=")` block (line 789), report each operand: `reject_record_operand(expr->lhs, "an operand of '" + expr->op + "'", "C23 6.5.17.3");`, and the same for `expr->rhs`. Do not return early: the rest of the function runs as before.
9. **`src/sema/check_constant.cpp`, `cove_operator` (line 1172).** Replace line 1192 with `bool record = operator_struct(left, right) != nullptr;`. Change the comment on `other` (line 1191) from "as binary_type compares" to "types are interned". Update the function's doc comment: "an operator trait's with a struct operand, which calls an impl's function (spec 8.8)".
10. **Build and run the targeted tests.** `make PROFILE=release`, then `make test ONLY='run/str_literals diagnostics/struct_operands diagnostics/incompatible_conversions diagnostics/generic_bounds diagnostics/unknown_reasons'`. Write `tests/diagnostics/struct_operands/expected.txt` from the run, after checking that each line's message is the one _Expected Behaviour_ gives, in that order.
11. **Spec.** `docs/spec/8-generics.md`, 8.8 **Operands** (line 471): replace the last two sentences, from "In any code, generic or not", with the text of _Documentation Impact_. In **Lowering**'s last paragraph (line 486), extend "an operator's call converts nothing, since both operands already have the parameter's type" with ", a string literal beside a `Str` having become 7.7's compound literal, whose address is passed". `docs/spec/7-7-string-literals-as-str.md`: add the operand place to the first bullet's list, add the `n = got == "hi";` row to the lowering table, and add `&& unit(1) == "KiB"` to `labels.cove`'s `return` condition, before ` ? 0 : 1`. `docs/spec/7-1-supported-c.md`, **Casts and scalar operands** (line 60): extend the record-operand sentence as _Documentation Impact_ says.
12. **User docs.** `docs/rationale/string-literals-as-str.md`, `docs/tour.md`, `docs/from-c.md`, `docs/std/string.md` and `docs/std/ops.md`, as _Documentation Impact_ says. Write the prose by `WRITING.md`; `python3 tools/docs/prose_check.py` on each changed page.
13. **`ARCHITECTURE.md`** (item 4, the type checker): in "`binary_type` sends an operator on a `T` to `bounded_operator_type` (O1, O2) and one on two values of a struct type to `struct_operator_type` (O3)", replace the part after "and" with "one with a struct operand, which `operator_struct` picks for it and for `cove_operator`, to `struct_operator_type` (O3), which converts the other operand to the struct by `convert_value`". Replace "reports a structure or union as a condition (`check_condition`), the first operand of `?:` (`conditional_type`) or an operand of `!` (`unary_type`), `&&` or `||` (`binary_type`)" with "reports a structure or union as a condition (`check_condition`), the first operand of `?:` (`conditional_type`), or an operand of a prefix operator but `&` (`unary_type`), a postfix one (`operand_type`), a binary one that is no operator trait's with a struct operand (`binary_type`, its C23 clause from `binary_clause`) or a compound assignment (`assign_type`)".
14. **ssot.** As _Documentation Impact_ says: `.agents/ssot/bounds-and-operator-traits.md`, `.agents/ssot/string-literals-as-str.md`, `.agents/ssot/conversions.md` and their lines in `.agents/ssot/README.md`.
15. **Last checks.** `make lint`; `make test ONLY='docs/spec/7-7-string-literals-as-str.md site'`, plus the step 10 set again; then one full `make test`. The orchestrator runs the stack's `make test-checked`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `tests/run/str_literals/main.cove` |
| Modify | `tests/run/str_literals/expected.txt` |
| Create | `tests/diagnostics/struct_operands/main.cove` |
| Create | `tests/diagnostics/struct_operands/expected.txt` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/spec/7-7-string-literals-as-str.md` |
| Modify | `docs/spec/7-1-supported-c.md` |
| Modify | `docs/rationale/string-literals-as-str.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/ops.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |
| Modify | `.agents/ssot/string-literals-as-str.md` |
| Modify | `.agents/ssot/conversions.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Grid

Rows are the ways an operator reaches a structure or union operand. Columns are the operand kinds. "impl" means the impl's function is called; "conv" means the conversion error at the operand plus the operator note; "rec" means `reject_record_operand`'s error with the row's clause.

| Way | `Str` beside literal | `Str` beside `const char *` | `String` beside literal | struct `P` (`Eq`) beside `int` | struct beside struct without the impl | union operand |
|---|---|---|---|---|---|---|
| `==`, `!=` | impl, literal converted, either side | conv + `to_str()` note | conv | conv | `needs an impl of 'Eq'` (unchanged) | rec, C23 6.5.10 |
| `<` … `>=` | impl (`Ord`) | conv + `to_str()` note | conv (`String` has `Ord`) | `needs an impl of 'Ord'` | `needs an impl of 'Ord'` | rec, C23 6.5.9 |
| `+ - * /` | `needs an impl of 'Add'` (`'Sub'` …) | same | same | `needs an impl of 'Add'` | same | rec, 6.5.7 / 6.5.6 |
| `% << >> & ^ \|`, `&&`, `\|\|` | rec | rec | rec | rec | rec | rec |
| prefix `- + ~ ! * ++ --` | — | — | — | rec | rec | rec |
| postfix `++ --` | — | — | — | rec, C23 6.5.3.5 | rec | rec |
| compound `+=` … | rec, C23 6.5.17.3 | rec | rec | rec | rec | rec |

A generic body is checked once (spec 8.4), so a `Str` beside a literal there converts once and every copy prints the converted literal. `a == "abc"` with `T a` stays the existing error `both operands of '==' must have type 'T' (spec 8.8)`. `Utf8` takes no literal (spec 7.7) and has no `Eq` impl, so `u == "abc"` is `'==' on 'struct Utf8' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)`.

### `tests/run/str_literals` additions (unit-testable)

```cove
/** A literal beside a `Str` in a generic body converts once, for every copy (spec 7.7, 8.4). */
static int matches<T>(T value, Str s) {
    (void)value;

    return s == "abc";
}

/** A literal beside a `Str` operand of an operator trait's operator converts, on either side (spec 7.7, 8.8). */
void check_operators() {
    Str got = "abc";
    const Str fixed = "abd";
    bool flag = true;

    io::printf("eq %d %d %d\n", got == "abc", "abc" == got, got == "a\0b");
    io::printf("ne %d %d\n", got != "abd", fixed != "abd");
    io::printf("ord %d %d %d %d\n", got < "abd", "abd" > got, got <= ("abc"), got >= "b");
    io::printf("cond %d\n", got == (flag ? "abc" : "xyz"));
    io::printf("call %d\n", name() == "cove");
    io::printf("generic %d\n", matches<int>(1, got) + matches<double>(2.0, "abc"));
}
```

Expected lines, appended to `expected.txt` before `view 3`:

```text
eq 1 1 0
ne 1 0
ord 1 1 1 0
cond 1
call 1
generic 2
```

`tests/run.sh` compiles the generated C with `-pedantic-errors -Werror` and the strict warnings, which checks that every lowering of the grid's "impl" cells is valid C: the address of a converted literal, of one in parentheses, a `?:` and a call copied into a one-element array.

### `tests/diagnostics/struct_operands/main.cove` (unit-testable)

```cove
// An operator with a structure or union operand is Cove's error at that operand, with the operator's C23 clause, apart
// from an operator trait's operator with a struct operand, which calls the struct's impl after converting the other
// operand to the struct as if by assignment (spec 7.1, 7.7, 8.8).
import std::ops;
import std::string { Str, String };
import std::text::utf8 { Utf8 };

struct P { int x; }
struct Q { int x; }
union U { int i; float f; }

impl ops::Eq for P {
    bool equals(const Self *other) const { return self.x == other.x; }
}

int strings(Str got, String s, const char *c, Utf8 u) {
    int n = s == "abc";
    n += got == c;
    n += s == got;
    n += u == "abc";
    n += got + "abc";

    return n;
}

int operands(P p, Q q, U u) {
    int n = p == 3;
    n += p == q;
    n += q == p;
    n += u == u;
    n += p % 2;
    n += p << 1;
    n += -p;
    n += ~p;
    n += *p;
    p++;
    ++p;
    p += 1;

    return n;
}

int main() {
    return 0;
}
```

The messages, in source order. "op note" stands for `note: '==' on 'struct <T>' calls 'equals' of its impl of 'Eq' from std::ops, which takes two 'struct <T>' values (spec 8.8)`, at the `==`.

| Source | Diagnostics |
|---|---|
| `s == "abc"` | at `"abc"`: `error: cannot convert 'char *' to 'struct String': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`; op note with `String` |
| `got == c` | at `c`: the same error with `'const char *'` and `'struct Str'`; the existing note `a C string becomes a 'Str' with its method 'to_str()', …`; op note with `Str` |
| `s == got` | at `got`: `cannot convert 'struct Str' to 'struct String': …`; op note with `String` |
| `u == "abc"` | at `==`: `'==' on 'struct Utf8' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)` |
| `got + "abc"` | at `+`: `'+' on 'struct Str' needs an impl of 'Add' from std::ops that applies to it (spec 8.8)` |
| `p == 3` | at `3`: `cannot convert 'int' to 'struct P': …`; op note with `P` |
| `p == q` | at `q`: `cannot convert 'struct Q' to 'struct P': …`; op note with `P` |
| `q == p` | at `==`: `'==' on 'struct Q' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)` |
| `u == u` | at each `u`: `an operand of '==' cannot have the structure or union type 'union U' (C23 6.5.10)` |
| `p % 2` | at `p`: `an operand of '%' cannot have the structure or union type 'struct P' (C23 6.5.6)` |
| `p << 1` | at `p`: `an operand of '<<' … (C23 6.5.8)` |
| `-p`, `~p` | at `p`: `the operand of '-' … (C23 6.5.4.3)`, `the operand of '~' … (C23 6.5.4.3)` |
| `*p` | at `p`: `the operand of '*' … (C23 6.5.4.2)` |
| `p++` | at `p`: `the operand of '++' … (C23 6.5.3.5)` |
| `++p` | at `p`: `the operand of '++' … (C23 6.5.4.1)` |
| `p += 1` | at `p`: `an operand of '+=' … (C23 6.5.17.3)` |

No other line is printed; the test fails, as it has errors, and not by a signal.

### Unchanged

- `tests/diagnostics/incompatible_conversions/expected.txt` stays as it is: `!`, `&&` and `||` give the same text.
- `p == p` with an impl, `got == got`, and `max<Point>` copies print as before.
- A `?:` with a literal beside a `Str` outside these places is still reported (spec 7.7), and `??` keeps its error.

---

## Verification

- Test first: step 1's diagnostics test prints nothing and the run test fails before step 2; both pass after step 10.
- `make` and `make lint` pass.
- `grep -n 'left == right && left->kind == SemKind::Tag' src/sema/check_expr.cpp src/sema/check_constant.cpp` finds nothing; `grep -n 'operator_struct(' src/sema/*.cpp` finds the definition and the calls in `binary_type` and `cove_operator`.
- The targeted checks of step 10, the two of step 15 and one full `make test` pass.
- In a scratch directory, `build/release/cove emit` on a file with `bool f(Str got) { return got == "hi"; }` writes the first row of the lowering table, apart from the module prefix.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 60;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 40;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 95, and `git diff --shortstat <base> -- src/` shows at most 70 more insertions than deletions.

---

## Documentation Impact

No declaration of `lib/` changes, so `make api-docs` is not needed. README's feature line ("`"…"` becomes a pointer and a length where a `Str` is wanted") stays true and does not change. `docs/conventions.md` does not change: `s == "x"` and `s.equals("x")` cost the same.

- **Spec 8.8, Operands**, replacing "In any code, generic or not, the operator on two values of one struct type … Any other mix, such as `p < 3`, is left to the C compiler.": "In any code, generic or not, an operator in the table with an operand of a struct type calls the function of the impl of its trait that applies to that type (8.7), found anywhere in the program, the left operand's type when both are structs; with none, it is an error. The other operand converts to that type as if by assignment, as a call's argument does (7.1), so a string literal beside a `Str` becomes one (7.7): with `Str got`, `got == "abc"` and `"abc" < got` call `Str`'s impls. A value that does not convert is the conversion error of 7.1 at that operand, with a note that names the impl's function: `got == p`, with `const char *p`, and `p == 3` for a struct `p`. Any other operator with a structure or union operand is an error (7.1). An operator whose operands are no structures or unions keeps C's rules, such as `p < 3` for a pointer `p`."
- **Spec 7.7**, first bullet: after "the right operand of `=`;" add "an operand beside a `Str` of an operator of 8.8's table, whose impl takes two `Str` (8.8);". Lowering table: add the row `n = got == "hi";` → `n = std__string__Str__std__ops__Eq__equals__inline__(&got, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });`. The "Why the lowering is C23-equivalent" paragraph gains one sentence: a compound literal is an lvalue (C23 6.5.3.6), so its address is the `const struct std__string__Str *` the impl's function takes.
- **Spec 7.1, Casts and scalar operands**: the sentence "A structure or union as the condition of `if`, …, the first operand of `?:` or an operand of `!`, `&&` or `||` is an error at that operand" becomes "… the first operand of `?:`, or an operand of a prefix operator but `&`, of a postfix or binary operator, or of a compound assignment is an error at that operand, citing the operator's clause of C23 6.5". Keep the existing example message and add `an operand of '%' cannot have the structure or union type 'struct A' (C23 6.5.6)`. Add: "An operator of 8.8's table with a struct operand calls the struct's impl instead (8.8)."
- **`docs/rationale/string-literals-as-str.md`**: in **Why**, after "initializer, argument, return or assignment", add "and of an operand beside a `Str` in `==` or `<`, whose impl takes two `Str`". Under **Not chosen**, add: "An error for `s == "lit"` naming `s.equals("lit")`: the target is known, as for an argument, and both forms compile to the same length test and `memcmp`."
- **`docs/tour.md`** (line 603, Strings): after `bool found = line.cut("=");`, add "and beside a `Str` in a comparison, `line == "quit"`".
- **`docs/from-c.md`**: a row after the `strncmp` row (line 226): `| strcmp(s, "quit") == 0, or a length test and memcmp | s == "quit" on a Str, which compares the lengths, then the bytes | [String literals as Str](rationale/string-literals-as-str.md) |`, with the code in backticks as the neighbouring rows have it.
- **`docs/std/string.md`** (line 65): after "`==` and `!=` compare bytes as `equals` does", add "also beside a literal, `got == "quit"` (spec 7.7)".
- **`docs/std/ops.md`** (lines 61–62): "An operator calls the impl with both operands of the struct's type … Any other mix, such as `p < 3`, is C's." becomes "An operator with a struct operand calls that struct's impl, the left one's when both are structs, the other operand converted to it as an argument is, so `got == "quit"` converts the literal; each operand goes by address when it is an lvalue qualified at most `const` and is copied otherwise (spec 8.8). Any other operator with a structure or union operand is an error (spec 7.1)."
- **`.agents/ssot/bounds-and-operator-traits.md`**: in Decisions, after "and any other mix is C's", add "(a struct beside another type: Details, 2026-12-23)". In Details, add a bullet: "**Operands beside a struct (plan `str-literal-comparison`, 2026-12-23, pending the user's review):** an operator of the table with a struct operand calls that struct's impl, the left operand's when both are structs; the other operand converts to it as if by assignment (`convert_value`), so a string literal beside a `Str` converts (spec 7.7), and one that does not convert gets 7.1's error at the operand and a note naming the impl's function; `operator_struct` picks the struct for `binary_type` and `cove_operator`." Update the summary line under the title and the README index line: "a struct operator calls the impl, the other operand converted to the struct, operands by address".
- **`.agents/ssot/string-literals-as-str.md`**: in Plan choices, add: "From plan `str-literal-comparison` (2026-12-23), pending the user's review: a literal converts as the operand beside a `Str` of an operator trait's operator, since the impl's function takes `const Str *`, the target known as an argument's is; `got == "x"` costs what `got.equals("x")` does."
- **`.agents/ssot/conversions.md`**: in Plan choices, add: "From plan `str-literal-comparison` (2026-12-23): every operator C defines on no structure or union, prefix but `&`, postfix, binary and compound assignment, reports a structure or union operand through `reject_record_operand`, with the operator's C23 clause (`binary_clause`), apart from an operator trait's operator with a struct operand (spec 8.8)." In Known gaps, change "as a condition or an operand of `?:`, `!`, `&&` or `||`" to "as a condition or an operand of `?:` or of an operator", and add: "C23's constraints on scalar operands of operators, as `q * 2` with a pointer `q`, `d % 2` with a `double` and `*n` with an `int`, are the C compiler's, reported at the Cove line in its words (plan `str-literal-comparison`, a question to the user)." Update the summary line and the README index line: "none as a condition or an operand of `?:` or an operator, but an operator trait's with a struct operand".

---

## Potential Challenges

- **A union operand of `==` beside a struct.** `operator_struct` picks the struct, so the union gets the conversion error, not a record error. That is exact: the operator calls the struct's impl, and the union does not convert.
- **`v += p` with a vector `v` and a struct `p`** gives the record error and then the vector rule's conversion error, as `assign_type` does not return early. Both are true; leave it.
- **A struct beside a matrix or vector** now takes the struct path: the impl error, or the conversion error naming the matrix rule. Before, the matrix or vector rule reported it. Both are exact. `tests/diagnostics/matrix_types` pins the matrix rule's message only for matrix and vector operands, which keep it.
- **The clause table's layout.** The repo has a `.clang-format`; format the new lines with it, and keep the table one `constexpr std::array` so the clauses stay in one place.

---

## Critical Files

- [src/sema/check_impl.cpp:748](src/sema/check_impl.cpp#L748), `struct_operator_type` and `record_operator`: the code that changes, and how operands are passed.
- [src/sema/check_expr.cpp:1231](src/sema/check_expr.cpp#L1231), `binary_type`; [:1123](src/sema/check_expr.cpp#L1123), `unary_type`; [:247](src/sema/check_expr.cpp#L247), `operand_type`; [:776](src/sema/check_expr.cpp#L776), `assign_type`.
- [src/sema/check_expr.cpp:442](src/sema/check_expr.cpp#L442), `check_conversion`, and [:501](src/sema/check_expr.cpp#L501), `convert_value`: the precedent conversion, with the `to_str()` note.
- [src/sema/check_expr.cpp:1902](src/sema/check_expr.cpp#L1902), `convert_to_item`: how a literal, a parenthesis and a `?:` convert to `Str`.
- [src/sema/check_constant.cpp:1172](src/sema/check_constant.cpp#L1172), `cove_operator`: the second reader of rule 1.
- [src/backend/c_printer.cpp:742](src/backend/c_printer.cpp#L742), `operand_text`, and `binary_text`: read only, to see the lowering.
- `tests/diagnostics/incompatible_conversions/`: the existing record-operand messages, which must not change.
- `docs/spec/8-generics.md` 8.8 and `docs/spec/7-7-string-literals-as-str.md`.

---

## Non-Goals

- **Scalar operand constraints** (`q * 2`, `d % 2`, `*n` on an `int`, `~` on a `double`): they stay the C compiler's, as ssot `conversions.md` keeps scalar rules there. The plan records the gap; a separate plan would check C23 6.5's constraints per operator.[^scalars]
- **`String == "lit"`**: it stays an error, since a literal converts only to `Str` (spec 7.7). `s.as_str() == "lit"` compares.
- **Rewriting `x.equals("lit")` in `lib/`, tests and docs** to `x == "lit"`: both stay valid and cost the same.
- **`p += q` through `ops::Add`**: a compound assignment keeps C's rules (spec 8.8), so it is now Cove's error rather than C's; it gains no impl call.
- **A struct as an array subscript's base or a call's callee**: not operators of this plan's families.

---

## Notes

[^c-rejects]: C23 6.5.6 to 6.5.17 give every arithmetic, shift, relational, equality, bitwise, logical and compound-assignment operator scalar or arithmetic operands, and 6.5.4.1 to 6.5.4.3 do the same for the prefix operators. So any such operator with a structure or union operand is a constraint violation, and clang rejects it. "Left to the C compiler" therefore always meant a C compiler error for code Cove accepted, which the accurate-information decision (2026-11-30) rules out.

[^probes]: Probes on `build/release/cove` of `feature/std-random` (753dbe3c): `cove emit` of `got == "abc"`, `"abc" == got`, `got != "abc"`, `got < "abc"`, `s == "abc"` (`String`), `got == c` (`const char *`), `s == got`, `p == 3` and `got == ("abc")` printed each as written into the C; `p == p` printed the impl call. `cove check` of `p + 3`, `p % 3`, `-p`, `~p`, `p & 1`, `p << 1`, `p += 1`, `p++`, `p == q` (two struct types), `u == u` and `u < 1` (a union), `*p`, and also `q * 2`, `d % 2`, `-q`, `~d` and `*n` on scalars, reported nothing; only `!p` was reported.

[^why-convert]: Spec 7.7 converts a literal "where its value is converted to a `Str` as if by assignment" and lists the places, closed: initializers, arguments, returns, the right operand of `=`, and `?:` branches in those places. Spec 8.8 did not say whether an operator's operands convert. So the spec did not decide `got == "abc"`; it fell to 8.8's "left to the C compiler", which is the bug. Converting is one rule, not a special case: the operator is a call of `equals(const Self *, const Self *)` with a known parameter type, and "the other operand converts as if by assignment" then gives the literal conversion by spec 7.7's own first sentence. The same rule also turns `got == c` into the existing conversion error with its `to_str()` note, and `p == 3` into the struct conversion error, with no further case. The other choice was an error naming `got.equals("abc")`. It would need the opposite: a rule that the operand converts as if by assignment *except* a literal, one case more. It would also refuse a form whose target is known and whose cost equals `equals`'s. This is the report's first question to the user.

[^left-wins]: With two struct operands of different types, either choice gives an error, as neither converts to the other; only the message's direction depends on it. The left operand is the receiver of the impl's function (`equals(&a, &b)` calls `a`'s), as a method call's object is, so its type is the natural one to convert to.

[^guard]: `convert_value` on an operand of the struct's own type would do no harm for most structs, but `convert_to_item` marks a value of a `Slice` type converted to a `Slice` target (`Expr::converted_from`), and the guard also saves the compatibility check on every ordinary `p == q`. `Slice` has no operator impl today, and no other module may add one (the orphan rule), so the guard costs one pointer comparison and closes the case for good.

[^address]: Checked by hand: the C `cove emit` wrote for `int n = got == other;`, edited to `std__string__Str__std__ops__Eq__equals__inline__(&got, &(struct std__string__Str){ "abd", sizeof("abd") - 1 })` and to the one-element-array form `(struct std__string__Str[1]){ (struct std__string__Str){ "abd", sizeof("abd") - 1 } }`, compiled with clang 20, `-std=c2x -pedantic-errors -Werror -Wall -Wextra`. At `-O2`, `main` folded both comparisons to a constant (`xorl %eax, %eax; retq`), as the impl functions are `inline`: no run-time or memory cost against `got.equals("abd")`. A compound literal is an lvalue (C23 6.5.3.6), so `&` is valid; its storage lasts to the end of the enclosing block, past the call.

[^clauses]: The code already cites C23 6.5.4.3 for `!`, 6.5.5 for casts, 6.5.14 and 6.5.15 for `&&` and `||`, 6.5.16 for `?:` and 6.5.17.2 for simple assignment, and 6.5.3.4 for members. That numbering places postfix `++`/`--` at 6.5.3.5, prefix `++`/`--` at 6.5.4.1, unary `*` at 6.5.4.2, multiplicative to bitwise OR at 6.5.6 to 6.5.13, and compound assignment at 6.5.17.3.

[^scalars]: The brief asks that no accepted program get a C compiler error. Scalar constraint violations break that too, but they are a different family: Cove has no rule of its own for them, and ssot `conversions.md`'s known gaps already leave "every scalar and pointer conversion" with the C compiler, whose error points at the Cove line through `#line`. Checking C23 6.5's operand constraints for every operator is a table of its own, beside `common_arithmetic`, `additive_type` and `promoted`, and goes in its own plan if the user wants it. This plan records the gap in `conversions.md` in the same change.

[^budget]: Planned code lines, added and removed. `check_internal.h`: 1 added declaration, 2 signatures changed (+2, −2). `check_expr.cpp`: `binary_clause` +10; `binary_type` struct branch +4 −3, record check +3, `&&`/`||` block −4; `unary_type` +5 −4; `operand_type` +1; `assign_type` +2; `reject_record_operand` +3 −1; `convert_value` +3 −2. `check_impl.cpp`: `operator_struct` +6, the conversion loop +9. `check_constant.cpp`: +1 −1. Total about 50 added and 17 removed, a net of +33; with doc comments and blank lines about 80 added, a net of about +60.

---

## Implementation Notes

- **Drift from 753dbe3c (adapted).** The base has plan `transparent-union-parameters`, so the line numbers of `check_expr.cpp` moved by about nine, and `check_conversion` and `convert_value` take a trailing `bool argument`. `convert_value` keeps it and returns `bool` as planned; the operand conversion in `struct_operator_type` passes no `argument`, since its target is always a Cove struct (`operator_struct` picks only `TagKind::Struct`), never a header's transparent union, whose member path only an argument takes. The `struct_operator_type`, `reject_record_operand`, `binary_type`, `unary_type`, `operand_type`, `assign_type` and `cove_operator` the plan names were otherwise as it describes them.
- **`tests/diagnostics/generic_bounds/expected.txt` gains a line** the plan's file table does not list: `(void)(c < 3);`, with a `Cell` that has no `Ord` impl, pinned the old rule that a struct beside another type is C's, and now gives `'<' on 'struct Cell' needs an impl of 'Ord' from std::ops that applies to it (spec 8.8)`, the grid's "struct beside `int`, `<`" cell. Committed with the code.
- **Three more places named the old "two structs" wording** and now say "with a struct operand": spec 6's must-use bullet (`docs/spec/6-return-values.md`), ARCHITECTURE.md's sentence on `warn_unused_operator`, and that function's doc comment in `src/sema/check.cpp` (one comment line, in the code commit).
- **`docs/std/string.md`:** the plan's insertion after "`==` and `!=` compare bytes as `equals` does" would have read as covering `String` too, which takes no literal; the literal got its own sentence after the map clause instead: "A literal beside a `Str` becomes one, `got == "quit"` (spec 7.7)." `docs/std/ops.md`'s bullet says the plan's text in four sentences rather than two, by `WRITING.md`.
- **`reject_record_operand`** returns false early and reports after, rather than keeping the `if` around the `error`; the same lines.
- **Size:** in `src/`, 49 added and 19 removed code lines, a net of +30 (limits 60 and +40); 78 added lines in all and 90 insertions against 36 deletions, a net of +54 (limits 95 and +70), the audit rounds' comment rewording included.
- **The plan's open points, decided as it stands and pending the user's review:** `Str == "lit"` works, the literal converting as the operand beside a `Str`; scalar operand constraints (`q * 2` with a pointer, `d % 2` with a `double`, `*n` with an `int`) stay the C compiler's, recorded as a gap in ssot `conversions.md`; `String == "lit"` stays the conversion error at the literal, and `s.as_str() == "lit"` compares.
- **Audit round 1 fix: the "two structs" wording, swept again.** Invariant: a sentence that names when an operator calls an impl says "with a struct operand", as spec 8.8 now does, since `operator_struct` decides it for `binary_type`, `cove_operator` (the enum question's reason) and so for every reader of `Expr::bound_trait` (`unused_imports`, `warn_unused_operator`). The first sweep missed spec 3's impl rule (`docs/spec/3-impl-blocks-and-traits.md`), spec 7.4's enum-value list, `docs/build/projects.md`'s import-use sentence and ssot `enum-types.md` (its user-decision line keeps "on two structs" and says what changed); each now says "with a struct operand". No code reads these sentences. Two comment lines in `src/` were rewrapped to 120 columns.
- **Audit round 2 fix: the sweep, finished.** Same invariant as round 1's fix. Round 2 found that the first two sweeps had missed ARCHITECTURE.md's list of `cove_operator`'s reasons and the doc comments of `ops::Eq` and `ops::Ord` in `lib/std/ops.cove`, which hover shows and `docs/api/std/ops.md` repeats; the plan had said no declaration of `lib/` changes, so the sweep had not looked there. A grep over the repo, plans and research aside, for "two values of", "two of one struct", "on two structs" and "one struct type" now finds only ssot user-decision lines, which keep their words beside a pointer to the change. "On structs" stays in README.md's feature line ("whose operators work on structs through an impl") and in the first comment of `tests/diagnostics/types_header_calls/main.cove`, both still true, as the other operand converts to the struct; audit round 3 found spec 7.4's two "an operator of `std::ops` on structs", now "with a struct operand" as in the rest of that page. The two doc comments say "with an operand of the type, the other converted to it", and `make api-docs` rewrote `docs/api/std/ops.md` (lib and API pages in the docs commit). Three comments the plan's file table does not list were reworded the same way: `binary_type`'s doc comment, `Expr::bound_trait`'s in `src/parse/ast.h` and the one in `src/backend/emit_c.cpp` above the bound-callee report, each rewrapped to 120 columns.
- **Round 1 advisory, fixed at the user's word (2026-12-23): no second error after a prefix or compound assignment's operand error.** `++p` and `p += 1` on a struct reported the operand and still had the struct's type, so `int k = ++p;` added a conversion error, true but redundant, where postfix `p++` already had the unknown type after its error. Every check of an operator's operand already returns whether it reported (`reject_record_operand` like `reject_matrix_unary` and `reject_type_parameter`), and the operator's type is unknown after any of them; `unary_type` now returns unknown after `reject_record_operand` as it does after `reject_matrix_unary`, and `assign_type` folds both operands' `reject_record_operand` and `reject_type_parameter` into the flag its pointer step already set, so no rule is written twice. `!p` has the unknown type too after its error, where it had `int`. `tests/diagnostics/struct_operands` gains `int k = ++p;` and `int m = (p -= 1);`, each with its operand's error alone. In `src/`, 10 lines added and 7 removed.
