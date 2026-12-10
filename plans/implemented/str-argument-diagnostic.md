---
depends-on: [bench-compare-refresh]
---

# Structures and Unions in Conversions, Casts and Conditions — Implementation Plan

## Overview

Passing a `char *` where std's `Str` is expected is not reported by Cove's checker today. The generated C fails in clang, whose error carries the Cove line (through `#line`) but the generated C's column and C's names: `main.cove:10:16: error: passing 'const char *' to parameter of incompatible type 'struct std__string__Str'`, where the argument stands at column 10. The gap is wider than `Str`: every conversion as if by assignment that C23 6.5.16.1 rejects because a structure or union is involved reaches clang, in every position (argument, `=`, `return`, initializer, brace list item, `return a, b;`, destructuring), and so does a cast to or from a structure or union and a structure or union where C requires a scalar, such as `if (s)`.[^gap-width]

This plan closes the three gaps in the type checker, each error at the Cove expression:

- **Conversions.** One check, `Checker::check_conversion`, that every conversion as if by assignment calls. It runs the existing spec 8.4 and 7.11 rules, then reports a conversion where one side is a structure or union and the other is not a compatible one. Where the target is std's `Str` and the value is a `char *` or `const char *`, a note names `to_str()`.
- **Casts.** `Checker::check_record_cast` reports a cast whose operand or type is a structure or union (C23 6.5.4), except a cast to `void` and clang's GNU cast to a union from one of its member types. Vector casts keep their own rules (spec 7.11).
- **Scalar operands.** `Checker::reject_record_operand` reports a structure or union as the condition of `if`, `switch`, `while`, `do` or `for`, the first operand of `?:`, or an operand of `!`, `&&` or `||`.

The checks live in [src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check.cpp](src/sema/check.cpp) and [src/sema/check_results.cpp](src/sema/check_results.cpp); the backend is unchanged. Documents: spec 7.1, 7.7 and 8.4, the rationale's `Str` section, `docs/std/io.md`, ARCHITECTURE.md item 4, and a new decisions area `.agents/ssot/conversions.md`.

The plan is written against `5f60820b`, the tip of the unmerged stack (branch `feature/bench-compare-refresh`), whose code differs from `main`'s; every line number below is at that commit. `plans/typed-discard-destructuring.md` is implemented before this plan; its implementer re-reads the line numbers of `src/sema/check_results.cpp` after it. The user decided to fix the issue now (2026-12-09, "Fix now") and to include casts and scalar operands (2026-12-09, "Include them"); the rules' details, messages and cases below are plan choices. **Budget: 95 lines of source code, 150 with comments and blank lines; tests and documents separate.**

---

## Architecture Decisions

### One check for every conversion as if by assignment

`check_conversion(target, value, loc)` replaces the calls of `check_type_parameter_conversion` at the seven places where a value converts as if by assignment. It first calls `check_type_parameter_conversion`, unchanged, then applies the structure and union rule below.

| Position | Call site | `loc` |
|---|---|---|
| initializer, brace list item, compound literal item | `check_initializer`, [src/sema/check.cpp:347](src/sema/check.cpp#L347) | the value |
| argument for a parameter of the prototype | `check_call_arguments`, [src/sema/check_expr.cpp:309](src/sema/check_expr.cpp#L309) | the argument |
| right operand of `=` | `assign_type`, [src/sema/check_expr.cpp:337](src/sema/check_expr.cpp#L337) | the `=` |
| value of `return` | `check_type_parameter_use`, [src/sema/check_results.cpp:77](src/sema/check_results.cpp#L77), moved to `check_statement_expr` | the value |
| value of `return a, b;` | `check_results_return`, [src/sema/check_results.cpp:149](src/sema/check_results.cpp#L149) | the value |
| destructured element | `check_destructuring_declaration`, [src/sema/check_results.cpp:185](src/sema/check_results.cpp#L185) | the element's name |
| destructured target | `check_destructuring_assignment`, [src/sema/check_results.cpp:226](src/sema/check_results.cpp#L226) | the target |

Two callers keep calling `check_type_parameter_conversion` itself: `branches_type` ([src/sema/check_expr.cpp:813](src/sema/check_expr.cpp#L813)), as a `?:` already reports two incompatible branches by C23 6.5.15, and `check_exact_argument` ([src/sema/check_exact.cpp:91](src/sema/check_exact.cpp#L91)), as an `[[exact]]` argument already must have its parameter's type (spec 7.13).

The precedent is `check_type_parameter_conversion` itself ([src/sema/check_expr.cpp:231-266](src/sema/check_expr.cpp#L231)), whose comment says every implicit conversion the checker sees calls it, and which already holds two rules (spec 8.4's and the vector lane rule of 7.11). The comparison is the one `branches_type` makes for `?:` ([src/sema/check_expr.cpp:823-840](src/sema/check_expr.cpp#L823)): `compatible` of [src/sema/types.h:297](src/sema/types.h#L297) on the unqualified types, with an error for `Compatibility::No`. The new function is a wrapper rather than a third rule inside `check_type_parameter_conversion`, because `branches_type` calls that function too and would report its branches twice.[^why-wrapper]

### The rule: a structure or union converts only to and from a compatible one

Take `to` as the target without qualifiers and `from` as the value after array and function decay, without qualifiers. When either is a structure or union (`is_record`, which excludes enums), the conversion is judged by `compatible(to, from)`:

| `compatible` | Result |
|---|---|
| `Yes` | nothing |
| `No` | an error at `loc` |
| `Unknown` (an unspelled unknown type on one side) | `note_unknown(value, …)`: a warning with the value's reason, where it has one; the C compiler judges the conversion |

`compatible` is exact here: within one module's check one `TagInfo` is one type, and two C definitions of one tag cannot both reach a module.[^why-compatible] The rule does not judge when either side is a type parameter, which spec 8.4's error above already covers, or when the target is `void`, the target of a `return` with a value in a `void` function, which is C's own constraint (C23 6.8.6.4) and stays the C compiler's.[^void-target]

| Cove | Result |
|---|---|
| `take_str(name)`, `const char *name`, `void take_str(Str s)` | error, with the `to_str()` note |
| `take_a(b)`, `struct B b`, `void take_a(A a)` | error: `struct B` is not `struct A` |
| `A a = 4;`, `int n = a;`, `A *q = a;`, `take_a(&a)` | error each: a struct beside a scalar or pointer |
| `Spot s = origin;`, `typedef struct Point Spot;`, `const Point origin` | allowed: one struct, qualifiers aside |
| `div_t d = div(7, 2);` | allowed: the header's struct on both sides |
| `Str s = "abc";` | allowed: the literal converts to `Str` first (spec 7.7) |
| `A e = __builtin_bswap32(1u);` | warning: Cove cannot tell the value's type |

### Each site checks the value as converted

`convert_literal_to_str` sets a converted literal's type to `Str`. Each site calls `check_conversion` after it, with the expression's `sem` as it stands then, not a type read before the conversion. Today `assign_type` checks before converting, and `check_initializer`, the single `return` and `return a, b;` pass the type read before converting; with the new rule those would report `Str s = "abc";` as a `char` array meeting `Str`.[^stale-value]

### The message, and the note for a C string

The error follows the wording of spec 8.4's error at the same sites, the value's type after decay:

```text
cannot convert 'const char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
```

When `to` is std's `Str` (`is_std_str`) and the value's own type, without top-level qualifiers, is `char *` or `const char *`, a note follows at the same place, since `std::string` has the inherent impl `to_str()` on exactly those two types ([lib/std/string.cove:512-520](lib/std/string.cove#L512)):

```text
note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
```

A `char` array gets the error without the note, as `.` does not decay an array, so `buffer.to_str()` does not compile.[^array-no-note]

### One warning where Cove cannot tell

The warning for a value Cove cannot tell is `note_unknown`'s, with the use `only the C compiler checks its conversion to '<target>'`. `convert_literal_to_str` loses its own `note_unknown` for an unconverted literal ([src/sema/check_expr.cpp:1201-1203](src/sema/check_expr.cpp#L1201)): every site that converts a literal now calls `check_conversion`, which warns with the same reason, so keeping both would print two warnings at one place.[^one-warning]

### A generic body compares types as written

In a generic body, `Box<T>` and `Box<int>` are different types, so `Box<int> c = b;` with `Box<T> b` is an error, as `?:` already reports them side by side. This follows spec 8.4, which checks a body once for every type argument; the conversion is valid only in the copy for `int`.[^generic-as-written]

### Casts: a structure or union only to `void`, or into a union from a member's type

C23 6.5.4 requires a cast's type to be `void` or scalar, and its operand scalar. `cast_type` ([src/sema/check_expr.cpp:1620-1633](src/sema/check_expr.cpp#L1620)) calls `check_record_cast(expr, operand, type)` for an `ExprKind::Cast`, after its `reject_type_parameter` check; a compound literal, which shares `cast_type`, is no cast. With `to` the type and `from` the operand after decay, both without qualifiers:

| `to`, `from` | Result |
|---|---|
| `to` is `void` | allowed |
| neither is a structure or union | not judged: scalar and vector casts keep C's and clang's rules (spec 7.11) |
| `to` is a union | `union_member(*to->tag, from)`: `from` compatible with a member's type, anonymous members aside, is allowed (clang's GNU cast to a union); none is an error; a union whose members Cove does not know, or an operand Cove cannot tell, gives the operand's reason |
| anything else | an error, unless `compatible(to, from)` is `Unknown` (an operand Cove cannot tell), which gives its reason |

The error is at the cast's `(`, where spec 8.4's cast error already stands, as the fault may be the type or the operand:

```text
cannot cast 'struct A' to 'int': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU extension clang accepts, a value of one of a union's member types to the union (C23 6.5.4)
```

| Cove, with `A a`, `union U { int i; float f; }` | Result |
|---|---|
| `(int)a`, `(A)i`, `(U)x` with `double x` | error |
| `(A)a` | error: C23 forbids it, though clang accepts it with `-Wpedantic`'s warning[^same-type-cast] |
| `(U)i`, `(void)a`, `(A *)&a`, `(Vec4u64)v` | allowed |

### Scalar operands: no structure or union

`reject_record_operand(operand, what, rule)` reports an operand whose type, after decay, is a structure or union, at the operand. It sits beside `reject_type_parameter`, which the same places already call for spec 8.4, and each place calls it once per operand:

| Place | Call site | Message's `what`, `rule` |
|---|---|---|
| the condition of `if`, `switch`, `while`, `do`, `for` | `check_condition` (today `check_type_parameter_use`), [src/sema/check_results.cpp:70-72](src/sema/check_results.cpp#L70) | `a condition`, `C23 6.8.4, 6.8.5` |
| the first operand of `?:` | `conditional_type`, [src/sema/check_expr.cpp:770](src/sema/check_expr.cpp#L770) | `the condition of '?:'`, `C23 6.5.15` |
| the operand of `!` | `unary_type`, [src/sema/check_expr.cpp:638-640](src/sema/check_expr.cpp#L638) | `the operand of '!'`, `C23 6.5.3.3` |
| each operand of `&&`, `||` | `binary_type`, [src/sema/check_expr.cpp:737-738](src/sema/check_expr.cpp#L737) | `an operand of '&&'`, `C23 6.5.13`; `an operand of '\|\|'`, `C23 6.5.14` |

```text
a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)
```

An operand Cove cannot tell is not judged and gets no warning: in these places such operands are almost always scalar results of names only the C compiler knows, as `if (__builtin_expect(n == 0, 0))` throughout `lib/std`, and a warning at each would bury the rare real one. Clang judges them, at the Cove line.[^scalar-unknown]

---

## Internal Structure

The new member of `Checker`, declared in [src/sema/check_internal.h:418](src/sema/check_internal.h#L418) after `check_type_parameter_conversion`:

```cpp
void check_conversion(const SemType *target, const SemType *value, const Loc &loc);
```

Its body, in [src/sema/check_expr.cpp](src/sema/check_expr.cpp) right after `check_type_parameter_conversion` (after line 266). Write the doc comment as the conventions require; the logic is:

```cpp
void Checker::check_conversion(const SemType *target, const SemType *value, const Loc &loc) {
    check_type_parameter_conversion(target, value, loc);

    const SemType *to = _types.without_quals(target);
    const SemType *from = _types.without_quals(_types.decayed(value));
    bool param = to->kind == SemKind::Param || from->kind == SemKind::Param;  // spec 8.4's error, reported above
    bool judged = (is_record(to) || is_record(from)) && !param && !is_void(to);
    Compatibility compatibility = judged ? compatible(to, from) : Compatibility::Yes;

    if (compatibility == Compatibility::Unknown) {
        note_unknown(value, "only the C compiler checks its conversion to '" + describe_type(target) + "'", loc);
    }

    if (compatibility != Compatibility::No) {
        return;
    }

    error(loc, "cannot convert '" + describe_type(_types.decayed(value)) + "' to '" + describe_type(target) +
                   "': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)");

    if (is_std_str(to) && is_c_string(_types.without_quals(value))) {
        note(loc, "a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a "
                  "string literal converts to 'Str' by itself (spec 7.7)");
    }
}
```

`is_c_string`, a file-local helper in the anonymous namespace of `check_expr.cpp`, before its closing `} // namespace` at line 75:

```cpp
/** True for `char *` or `const char *`, the C strings std::string's `to_str()` views (spec 7.7). */
bool is_c_string(const SemType *type) {
    const SemType *pointee = type->kind == SemKind::Pointer ? type->base : nullptr;

    return pointee != nullptr && pointee->kind == SemKind::Builtin && pointee->builtin == BuiltinKind::Char &&
           (pointee->quals & ~QUAL_CONST) == 0;
}
```

Three more members of `Checker`. `reject_record_operand` is declared after `reject_type_parameter` ([src/sema/check_internal.h:416-417](src/sema/check_internal.h#L416)) and defined after it, after line 229 of `check_expr.cpp`; `check_record_cast` and `union_member` are declared after `cast_type` ([src/sema/check_internal.h:414](src/sema/check_internal.h#L414)) and defined after `cast_type`, at the end of `check_expr.cpp`:

```cpp
void reject_record_operand(const Expr *operand, const std::string &what, const std::string &rule);
void check_record_cast(const Expr *cast, const SemType *operand, const SemType *type);
Compatibility union_member(TagInfo &tag, const SemType *from);
```

```cpp
void Checker::reject_record_operand(const Expr *operand, const std::string &what, const std::string &rule) {
    const SemType *type = operand != nullptr ? _types.without_quals(_types.decayed(operand->sem)) : nullptr;

    if (type != nullptr && is_record(type)) {
        error(operand->loc, what + " cannot have the structure or union type '" + describe_type(type) + "' (" +
                                rule + ")");
    }
}

void Checker::check_record_cast(const Expr *cast, const SemType *operand, const SemType *type) {
    const SemType *to = _types.without_quals(type);
    const SemType *from = _types.without_quals(_types.decayed(operand));

    if (is_void(to) || (!is_record(to) && !is_record(from))) {
        return;
    }

    bool to_union = is_record(to) && to->tag->kind == TagKind::Union;
    Compatibility untold = compatible(to, from) == Compatibility::Unknown ? Compatibility::Unknown : Compatibility::No;
    Compatibility allowed = to_union ? union_member(*to->tag, from) : untold;

    if (allowed == Compatibility::Unknown) {
        note_unknown(operand, "only the C compiler checks its cast to '" + describe_type(type) + "'", cast->loc);
    }

    if (allowed == Compatibility::No) {
        error(cast->loc, "cannot cast '" + describe_type(_types.decayed(operand)) + "' to '" + describe_type(type) +
                             "': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU "
                             "extension clang accepts, a value of one of a union's member types to the union (C23 "
                             "6.5.4)");
    }
}

Compatibility Checker::union_member(TagInfo &tag, const SemType *from) {
    const std::vector<Field> *fields = fields_of(tag);

    if (fields == nullptr) {
        return Compatibility::Unknown;
    }

    Compatibility found = Compatibility::No;

    // A member flattened from an anonymous one is none of the union's own members, which clang's cast compares.
    for (const Field &field : *fields) {
        if (field.anonymous == nullptr) {
            found = std::max(found, compatible(_types.without_quals(field.type), from));
        }
    }

    return found;
}
```

---

## Ordered Implementation Steps

1. **Declare `check_conversion`.** In [src/sema/check_internal.h:418](src/sema/check_internal.h#L418), add the declaration of `## Internal Structure` on the line after `check_type_parameter_conversion`'s. Check: `grep -n 'check_conversion' src/sema/check_internal.h` prints one line.

2. **Add `is_c_string` and `check_conversion`.** In [src/sema/check_expr.cpp](src/sema/check_expr.cpp), add `is_c_string` before line 75 and `check_conversion` after line 266, as `## Internal Structure` shows. Its doc comment says: it checks a conversion as if by assignment, an initializer, an argument, the value of `return`, the right operand of `=`, a value of `return a, b;` and a destructured element or target; it runs spec 8.4's and 7.11's rules, then C23 6.5.16.1's for a structure or union on either side; a type Cove cannot tell gives the value's reason; a `void` target is the C compiler's. Change the last sentence of `check_type_parameter_conversion`'s comment (line 234) from "Every implicit conversion the checker sees calls it." to "check_conversion calls it for every conversion as if by assignment, and `?:` and [[exact]] arguments call it directly."

3. **Arguments.** In `check_call_arguments`, [src/sema/check_expr.cpp:309](src/sema/check_expr.cpp#L309), replace `check_type_parameter_conversion(` with `check_conversion(`; the arguments stay. In its comment (lines 270-272), "any other converts as spec 8.4 and 7.11 allow" becomes "any other goes to check_conversion".

4. **Assignment.** In `assign_type`, [src/sema/check_expr.cpp:334-347](src/sema/check_expr.cpp#L334), make the `else` branch of line 336 read `convert_literal_to_str(expr->rhs, target);` then `check_conversion(target, expr->rhs->sem, expr->loc);`, and change the later `if (expr->op == "=") { convert_literal_to_str(…); } else if (target->kind == SemKind::Vector) {` (lines 342-344) to `if (expr->op != "=" && target->kind == SemKind::Vector) {`, keeping its body. Check: `convert_literal_to_str` appears once in `assign_type`.

5. **Initializers.** In `check_initializer`, [src/sema/check.cpp:346-348](src/sema/check.cpp#L346), call `check_conversion(target, init->expr->sem, init->expr->loc)` in place of `check_type_parameter_conversion(target, value, init->expr->loc)`, keeping the `target != nullptr && value != nullptr` test.

6. **A single `return`.** In `check_statement_expr`, [src/sema/check_results.cpp:57-61](src/sema/check_results.cpp#L57), replace the `if (stmt->kind == StmtKind::Return) { convert_literal_to_str(…); }` block with:

    ```cpp
    const SemType *result = function_return();

    if (stmt->kind == StmtKind::Return && stmt->expr != nullptr && result != nullptr) {
        convert_literal_to_str(stmt->expr, result);
        check_conversion(result, stmt->expr->sem, stmt->expr->loc);
    }
    ```

    then the call `check_type_parameter_use(stmt, type);` becomes `check_condition(stmt, type);`. Rename `check_type_parameter_use` to `check_condition` (its definition at line 65 and its declaration at [src/sema/check_internal.h:525](src/sema/check_internal.h#L525)), delete its return part, lines 73-78, and in its `if (is_condition && stmt->expr != nullptr)` block add `reject_record_operand(stmt->expr, "a condition", "C23 6.8.4, 6.8.5");` after the `reject_type_parameter` call. Its comment becomes "Report a condition that is a type parameter (spec 8.4) or a structure or union (C23 6.8.4, 6.8.5)." Check: `grep -rn 'check_type_parameter_use' src` prints nothing.

7. **`return a, b;` and destructuring.** In [src/sema/check_results.cpp](src/sema/check_results.cpp): at line 145, `const SemType *value = check_expr(values[i]);` becomes `check_expr(values[i]);`, and line 149 becomes `check_conversion(results->results[i], values[i]->sem, values[i]->loc);`; at lines 185 and 226, replace `check_type_parameter_conversion(` with `check_conversion(`. In the comments of `check_results_return`, `check_destructuring_declaration` and `check_destructuring_assignment` (lines 120-121, 160-161, 191-192), "spec 8.4's conversion rule" becomes "check_conversion". Check: `grep -n 'check_type_parameter_conversion' src/sema/*.cpp` prints only its definition and the calls in `check_conversion`, `branches_type` and `check_exact_argument`.

8. **One warning for an unconverted literal.** In `convert_literal_to_str`, [src/sema/check_expr.cpp:1201-1203](src/sema/check_expr.cpp#L1201), delete the `else if (expr->kind == ExprKind::StringLiteral) { note_unknown(…); }` branch. Check: `grep -n "not converted to 'Str'" src` prints nothing.

9. **Scalar operands and casts.** Declare and define `reject_record_operand`, `check_record_cast` and `union_member` as `## Internal Structure` shows, each with a doc comment: `reject_record_operand` reports `operand`, which `what` names, when its type after decay is a structure or union, which `rule` forbids there; `check_record_cast` reports a cast C23 6.5.4 rejects because its type or operand is a structure or union, a cast to `void` and clang's GNU cast to a union from a member's type aside, with the operand's reason where Cove cannot tell; `union_member` says whether `from` is compatible with the type of one of the union's own members, `Unknown` where Cove does not know its members. Then call `reject_record_operand`:
    - in `conditional_type`, after the `reject_type_parameter` call of [src/sema/check_expr.cpp:770](src/sema/check_expr.cpp#L770): `reject_record_operand(expr->cond, "the condition of '?:'", "C23 6.5.15");`;
    - in `unary_type`, inside `if (op == "!")` ([src/sema/check_expr.cpp:638](src/sema/check_expr.cpp#L638)), before its `return`: `reject_record_operand(expr->lhs, "the operand of '!'", "C23 6.5.3.3");`;
    - in `binary_type`, before the comment "Comparisons and logical operators." ([src/sema/check_expr.cpp:737](src/sema/check_expr.cpp#L737)): for `op` `&&` or `||`, `reject_record_operand` on `expr->lhs`, then on `expr->rhs`, with `what` `"an operand of '" + op + "'"` and `rule` `C23 6.5.13` for `&&`, `C23 6.5.14` for `||`.

    In `cast_type`, after the `reject_type_parameter` test ([src/sema/check_expr.cpp:1627-1629](src/sema/check_expr.cpp#L1627)), add `if (expr->kind == ExprKind::Cast) { check_record_cast(expr, operand, type); }`. Check: `grep -c 'reject_record_operand(' src/sema/*.cpp` totals 6 (the definition and five calls), and `grep -n 'check_record_cast(' src/sema/check_expr.cpp` prints the definition and one call.

10. **Build.** `make`, under the machine's heavy-build lock; clang-tidy runs as part of it.

11. **Tests.** Create `tests/diagnostics/incompatible_conversions/main.cove` and `expected.txt`, and `tests/run/struct_conversions/main.cove` and `expected.txt`, as `## Expected Behaviour` gives them, byte for byte. Run the targeted checks of `## Verification`.

12. **Spec.** In [docs/spec.md](docs/spec.md):
    - 7.1, after the **Expressions and initializers** list (line 711) and before **Attributes** (line 713), add a paragraph: "**Conversions.** A value converted as if by assignment, as an initializer or a brace list item, an argument for a parameter of the callee's prototype, the value of `return`, the right operand of `=`, a value of `return a, b;` or a destructured element or target (6.2, 6.3), converts as C23 6.5.16.1 allows. Where the value, after array and function decay, or the type it converts to is a structure or union, the other must be a compatible structure or union, qualifiers aside, and anything else is an error at the value, at the `=` of an assignment: `cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)`. Where Cove cannot tell the value's type (2.4), a warning gives the reason and the C compiler judges the conversion. Every other conversion, and a `return` with a value in a `void` function, is the C compiler's to judge, which reports it at its Cove line."
    - 7.1, after that paragraph, add: "**Casts and scalar operands.** A cast's type is `void` or a scalar type and its operand a scalar (C23 6.5.4), and a cast to or from a structure or union otherwise is an error at the cast's `(`: `cannot cast 'struct A' to 'int': …`, also `(A)a` of a value of its own type, which clang accepts. A cast to a union from a value of one of its member types, a GNU extension clang accepts, stays allowed: `(U)i` with `union U { int i; float f; }`. A structure or union as the condition of `if`, `switch`, `while`, `do` or `for`, the first operand of `?:` or an operand of `!`, `&&` or `||` is an error at that operand: `a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)`. A cast between scalar and vector types keeps its meaning (7.11), and an operand Cove cannot tell the type of is the C compiler's to judge."
    - 7.7, the bullet "Everywhere else a literal is C's `char` array" (line 998): append "A value that is not a literal, a `char *` included, never converts to a `Str`: it is the conversion error of 7.1, with a note that a C string becomes a `Str` with its method `to_str()`."
    - 8.4, the paragraph "A type parameter converts only to and from itself" (line 1321): append "A structure or union converts only to a compatible one in a body too, with its type arguments as written (7.1): with `Box<T> b`, `Box<int> c = b;` is an error, as the two are compatible only in the copy for `int`."

13. **Other documents.**
    - [docs/rationale.md:849](docs/rationale.md#L849): the bullet "Converting any `char *`: a hidden `strlen` per conversion." gains "Passing one where a `Str` is expected is an error whose note names `to_str()`, the conversion written out."
    - [docs/std/io.md:145-146](docs/std/io.md#L145): replace "A `char *` passed where a `Str` is expected is reported by the C compiler at the call's line, as `passing 'char *' to parameter of incompatible type`." with "A `char *` passed where a `Str` is expected is an error at the argument, `cannot convert 'char *' to 'struct Str'`, with a note naming `to_str()`." Rewrap the paragraph at 120 columns.
    - [docs/std/io.md:242-243](docs/std/io.md#L242): replace "A `char *` passed as a path is reported by the C compiler at the call's line, as `passing 'char *' to parameter of incompatible type`." with "A `char *` passed as a path is an error at the argument, `cannot convert 'char *' to 'struct Str'`, with a note naming `to_str()`." Rewrap likewise.
    - Check: `grep -rn "incompatible type" docs` prints nothing.

14. **ARCHITECTURE.md, item 4 (line 8).**
    - "then each argument's conversion;" becomes "then each argument's conversion (`check_conversion`);".
    - After the sentence that ends "and a C function without a prototype is variadic (`convert_function`)." add: "`Checker::check_conversion` checks each conversion as if by assignment, an initializer (`check_initializer`), an argument, a `return` value (`check_statement_expr`), `=` (`assign_type`), a value of `return a, b;` and a destructured element or target, each after `convert_literal_to_str`, with the value's type as converted: spec 8.4's and 7.11's rules (`check_type_parameter_conversion`), then, where either type, the value's after decay, without qualifiers, is a structure or union (`is_record`), C23 6.5.16.1's by `compatible`, an error at the site where they are not compatible, with a note for a `char *` or `const char *` where std's `Str` is expected (`is_c_string`), and `note_unknown` with the value's reason where Cove cannot tell; a `void` target is the C compiler's, and `?:` (`branches_type`) and an `[[exact]]` argument (`check_exact_argument`) keep their own rules. `Checker::reject_record_operand`, beside `reject_type_parameter` at the same places, reports a structure or union as a condition (`check_condition`), the first operand of `?:` (`conditional_type`) or an operand of `!` (`unary_type`), `&&` or `||` (`binary_type`), at the operand, and `check_record_cast`, called by `cast_type` for a cast, a cast to or from one that C23 6.5.4 rejects, at the cast, a cast to `void` and clang's GNU cast to a union from the type of one of its own members (`union_member`, by `compatible`, members flattened from an anonymous one aside) apart; neither judges an operand Cove cannot tell, which the cast reports with `note_unknown`."
    - "Each value of `return a, b;` and each destructured element and target meets spec 8.4's conversion rule (`check_type_parameter_conversion`)." becomes "Each value of `return a, b;` and each destructured element and target meets `check_conversion`."
    - "`convert_literal_to_str` for a string literal not converted;" becomes "`check_conversion` for a value converted to or from a structure or union;".
    - "and any other parameter to `check_type_parameter_conversion`." becomes "and any other parameter to `check_conversion`."
    - Check: `grep -c 'check_conversion' ARCHITECTURE.md` and `grep -c 'check_record_cast' ARCHITECTURE.md` each print at least 1 and `grep -o 'for a string literal not converted' ARCHITECTURE.md` prints nothing.

15. **Decisions area.** Create `.agents/ssot/conversions.md` as `## Documentation Impact` gives it, and add its line to [.agents/ssot/README.md](.agents/ssot/README.md) after the line of [Lowering](.agents/ssot/lowering.md) (line 19).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_results.cpp` |
| Create | `tests/diagnostics/incompatible_conversions/main.cove` |
| Create | `tests/diagnostics/incompatible_conversions/expected.txt` |
| Create | `tests/run/struct_conversions/main.cove` |
| Create | `tests/run/struct_conversions/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/std/io.md` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/conversions.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Errors in each position

`tests/diagnostics/incompatible_conversions/main.cove` (unit-tested by `make test`; `cove emit` prints no diagnostic for it before this change):

```cove
// Each conversion as if by assignment (C23 6.5.16.1) and each cast (6.5.4) that a structure or union makes invalid,
// and each structure or union where C requires a scalar, is an error at the Cove expression; a C string meeting 'Str'
// gets a note, and the GNU cast to a union from a member's type stays allowed (spec 7.1, 7.7, 8.4).
import std::string { Str };

struct A { int x; }
struct B { int x; }
union U { int i; float f; }
struct Box<T> { T value; }

void take_str(Str s) {
    (void)s;
}

void take_a(A a) {
    (void)a;
}

Str returned(const char *p) {
    return p;
}

(A, int) both(B b) {
    return b, 1;
}

(B, int) pair(void) {
    B b = { 1 };

    return b, 2;
}

void boxes<T>(Box<T> b) {
    Box<int> c = b;
    (void)c;
}

int main(void) {
    const char *name = "cove";
    char buffer[4] = "abc";
    char *text = buffer;
    take_str(name);
    take_str(buffer);
    Str s = {};
    s = name;
    Str t = text;
    B b = { 2 };
    take_a(b);
    U u = { 3 };
    take_a(u);
    A a = 4;
    a = b;
    int n = a;
    A *p = &a;
    take_a(p);
    A *q = a;
    A list = { b };
    A d, int m = pair();
    a, m = pair();
    A e = __builtin_bswap32(1u);

    return n + m + d.x + e.x + list.x + (q != nullptr) + (int)s.len + (int)t.len;
}

void scalars(A a, U u, int i, double x, bool flag) {
    if (a) {
        i++;
    }

    while (u) {
        i--;
    }

    for (; a;) {
        i++;
    }

    do {
        i++;
    } while (a);

    switch (u) {
    default:
        break;
    }

    i = a ? 1 : 2;
    i = !a;
    i = flag && a;
    i = u || flag;
    i = (int)a;
    A b = (A)i;
    A c = (A)a;
    U v = (U)x;
    U w = (U)i;
    A *p = (A *)&a;
    (void)a;
    (void)b;
    (void)c;
    (void)v;
    (void)w;
    (void)p;
}
```

`expected.txt`, in the order the checker meets the values, which is file order:

```text
main.cove:20:12: error: cannot convert 'const char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:20:12: note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
main.cove:24:12: error: cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:34:18: error: cannot convert 'struct Box<T>' to 'struct Box<int>': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:42:14: error: cannot convert 'const char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:42:14: note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
main.cove:43:14: error: cannot convert 'char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:45:7: error: cannot convert 'const char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:45:7: note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
main.cove:46:13: error: cannot convert 'char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:46:13: note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
main.cove:48:12: error: cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:50:12: error: cannot convert 'union U' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:51:11: error: cannot convert 'int' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:52:7: error: cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:53:13: error: cannot convert 'struct A' to 'int': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:55:12: error: cannot convert 'struct A *' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:56:12: error: cannot convert 'struct A' to 'struct A *': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:57:16: error: cannot convert 'struct B' to 'int': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:58:7: error: cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:59:5: error: cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:60:28: warning: Cove cannot tell the type of this operand, so only the C compiler checks its conversion to 'struct A': only the C compiler knows '__builtin_bswap32', which Cove passes to it as written (spec 2.4)
main.cove:66:9: error: a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)
main.cove:70:12: error: a condition cannot have the structure or union type 'union U' (C23 6.8.4, 6.8.5)
main.cove:74:12: error: a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)
main.cove:80:14: error: a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)
main.cove:82:13: error: a condition cannot have the structure or union type 'union U' (C23 6.8.4, 6.8.5)
main.cove:87:9: error: the condition of '?:' cannot have the structure or union type 'struct A' (C23 6.5.15)
main.cove:88:10: error: the operand of '!' cannot have the structure or union type 'struct A' (C23 6.5.3.3)
main.cove:89:17: error: an operand of '&&' cannot have the structure or union type 'struct A' (C23 6.5.13)
main.cove:90:9: error: an operand of '||' cannot have the structure or union type 'union U' (C23 6.5.14)
main.cove:91:9: error: cannot cast 'struct A' to 'int': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU extension clang accepts, a value of one of a union's member types to the union (C23 6.5.4)
main.cove:92:11: error: cannot cast 'int' to 'struct A': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU extension clang accepts, a value of one of a union's member types to the union (C23 6.5.4)
main.cove:93:11: error: cannot cast 'struct A' to 'struct A': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU extension clang accepts, a value of one of a union's member types to the union (C23 6.5.4)
main.cove:94:11: error: cannot cast 'double' to 'union U': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU extension clang accepts, a value of one of a union's member types to the union (C23 6.5.4)
```

What each line pins:

| Line | Position | Case |
|---|---|---|
| 20 | `return` | `const char *` to `Str`, with the note |
| 24 | value of `return a, b;` | `struct B` to `struct A` |
| 34 | initializer in a generic body | `Box<T>` to `Box<int>` |
| 42, 43 | argument | `const char *` with the note; a `char` array without it |
| 45 | `=`, at the `=` | `const char *` with the note |
| 46 | initializer | `char *` with the note |
| 48, 50 | argument | another struct; a union |
| 51, 52, 53 | initializer, `=`, initializer | `int` to a struct; another struct; a struct to `int` |
| 55, 56 | argument, initializer | a pointer to the struct; the struct to a pointer |
| 57 | brace list item | `struct B` for the member `int x` |
| 58, 59 | destructured element, destructured target | `struct B` to `struct A` |
| 60 | initializer | a value Cove cannot tell: a warning, with its reason |
| 66, 70, 74, 80, 82 | condition of `if`, `while`, `for`, `do`, `switch` | a struct; a union |
| 87, 88, 89, 90 | `?:`'s first operand, `!`, `&&`'s right operand, `\|\|`'s left operand | a struct; a union |
| 91, 92, 93, 94 | cast | struct to `int`; `int` to struct; a struct to its own type; `double`, no member's type, to a union |
| 90 (`flag`), 95, 96, 97 | `\|\|`'s scalar operand, cast | no diagnostic: `(U)i`, a member's type to its union; a pointer cast; a cast to `void` |

### Valid conversions stay valid

`tests/run/struct_conversions/main.cove`, built with `tests/run.sh`'s strict C flags (unit-tested by `make test`; it passes before this change too):

```cove
// Conversions as if by assignment that C23 6.5.16.1 allows for structures and unions stay valid in each position: a
// compatible structure or union, qualifiers aside, through a typedef, from a C header, across a re-export and as a
// generic instance (spec 7.1).
import c "stdlib.h";
import std::error;
import std::io;
import std::string { Str };

struct Point { int x; int y; }
struct Line { Point from; Point to; }
union Number { int i; float f; }
struct Box<T> { T value; }
typedef struct Point Spot;

int sum(Point p) {
    return p.x + p.y;
}

int first(Number n) {
    return n.i;
}

int unbox(Box<int> b) {
    return b.value;
}

int quotient(div_t d) {
    return d.quot;
}

Spot moved(const Point *p) {
    return *p;
}

(Point, int) pair(void) {
    const Point p = { 1, 2 };

    return p, 3;
}

int main(void) {
    const Point origin = { 1, 2 };
    Spot spot = origin;
    Point copy = {};
    copy = spot;
    Line line = { origin, moved(&copy) };
    Number n = { 4 };
    Number m = n;
    Box<int> box = { 5 };
    Box<int> other = box;
    Point a, int k = pair();
    div_t d = div(7, 2);
    Str s = (Str){ "abc", 3 };
    Str t = s;
    error::Error ok = {};
    io::Error same = ok;

    io::printf("%d %d %d %d %d %d %d %zu %d\n", sum(spot), first(m), unbox(other), sum(line.to), sum(a) + k,
               quotient(d), quotient(div(9, 4)), t.len, same.code);

    return 0;
}
```

`expected.txt`:

```text
3 4 5 3 6 3 2 3 0
```

### Existing tests

- `tests/run/str_literals` (every place a literal converts to `Str`), `tests/run/multiple_returns_conversions` (every conversion `return a, b;` and destructuring allow) and `tests/diagnostics/conditional_branch_types` (literals beside a `Str` in `?:`) pass unchanged: the literal converts before the check, and `?:` keeps its own rule.
- `tests/diagnostics/generic_results`, `generics_bodies` and `exact_parameters` print their spec 8.4 errors unchanged, once each.
- The documents' whole-file examples and `tests/std` compile unchanged under `-Werror`; `lib/std`'s vector casts, as `(Vec4u64)((Vec32u8)low & weights)` in `lib/std/string/search.x86_64.cove`, and its conditions on `__builtin_expect` give no diagnostic.
- `typed-discard-destructuring` is implemented before this plan. Its run case `tests/run/multiple_returns_typed_discard` holds only valid conversions and must still print its `expected.txt`; if it changes, this plan's implementer updates it. Its manual check, that `int n, Job _ = halve(4);` fails in clang, becomes Cove's error at the element if the typed discard keeps the element's `Decl`; this plan's implementer runs it once and records the new message in `## Implementation Notes`.[^typed-discard]

---

## Verification

- Build: `make`, under the machine's heavy-build lock; clang-tidy runs as part of it.
- Targeted, from the worktree root, with `$d` the test directory and `STRICT_C` the array of [tests/run.sh:80-82](tests/run.sh#L80):
    - `d=tests/diagnostics/incompatible_conversions; build/debug_checked/cove emit $d/main.cove -d /tmp/out 2>&1 >/dev/null | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | sed "s|^$d/||" | diff - $d/expected.txt` prints nothing, and `cove emit` exits with status 1.
    - `build/debug_checked/cove run "${STRICT_C[@]}" tests/run/struct_conversions/main.cove | diff - tests/run/struct_conversions/expected.txt` prints nothing; the same for `tests/run/str_literals` and `tests/run/multiple_returns_conversions`.
    - The diagnostics check above, each with its own directory, for `conditional_branch_types`, `generic_results`, `generics_bodies`, `exact_parameters`, `unknown_reasons`, `brace_list_places`, `inner_braces` and `vector_types`, all printing nothing.
    - `build/debug_checked/cove test` in a copy of `tests/std` passes, as a quick check that std's casts and conditions give no new diagnostic.
- Manual: the reproduction of `## Overview`, `show(name)` with `const char *name` and `void show(string::Str s)`, fails in `cove build` with Cove's error at the argument's column and the note, and clang is not run.
- Full: `make test`, through the machine's guard script.
- Size: `git diff 5f60820b -- src | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l` is at most 95 (lines holding only a closing brace count), and `git diff 5f60820b -- src | grep '^+' | grep -v '^+++' | wc -l` at most 150.

---

## Documentation Impact

The spec, rationale, `docs/std/io.md` and ARCHITECTURE.md edits are steps 12 to 14. No README feature line, tour, from-c table or `docs/std/string.md` change: this is a diagnostic, and `docs/std/string.md` already names `p.to_str()`.

`.agents/ssot/conversions.md`:

```text
# Conversions

A structure or union converts only to and from a compatible one, reported by Cove at the value (C23 6.5.16.1), a C string meeting `Str` with a note naming `to_str()`; a cast to or from one only to `void` or by the GNU cast to a union (C23 6.5.4); none where C requires a scalar; scalar and pointer conversions stay the C compiler's.

## Decisions

Fix now (user decision, 2026-12-09): a `char *` passed where std's `Str` is expected is reported by Cove's checker, at the Cove expression, rather than by the C compiler, whose error carries the generated C's column and C's names.

Casts and scalar operands (user decision, 2026-12-09, "Include them"): Cove also reports a cast whose operand or type is a structure or union, C23 6.5.4 requiring both scalar or the type `void`, with clang's GNU cast to a union from one of its member types staying allowed and vector casts keeping their own rules, and a structure or union as the condition of `if`, `while`, `for` or `do`, the first operand of `?:` or an operand of `!`, `&&` or `||`, each at the Cove expression.

## Plan choices

From plan `str-argument-diagnostic` (2026-12-09), not the user's and open to change: one check, `check_conversion`, judges every conversion as if by assignment (initializer and brace list item, argument, `return`, `=`, a value of `return a, b;`, a destructured element or target) where either side is a structure or union, by `compatible`, after the literal's conversion to `Str`; an error at the value, at the `=` of an assignment; the note naming `to_str()` for `char *` and `const char *` only, not for a `char` array, which `.` does not decay; a value Cove cannot tell gives its reason in a warning, which replaces `convert_literal_to_str`'s own; a generic body compares types as written, so `Box<T>` does not convert to `Box<int>`; a `void` target, `return` with a value in a `void` function, stays the C compiler's. A cast's error stands at its `(`, a scalar operand's at the operand; `(A)a`, a struct cast to its own type, is an error, as C23 says, though clang accepts it; the GNU union cast compares the operand with the union's own members by `compatible`, members flattened from an anonymous one aside; `switch`'s condition is checked with the others.

## Known gaps

- Every scalar and pointer conversion is the C compiler's, reported at the Cove line in its words and spelling, with the generated C's column.
- An operand Cove cannot tell the type of, as a condition or an operand of `?:`, `!`, `&&` or `||`, is not judged and gets no warning, since most such operands are scalar results of names only the C compiler knows (`__builtin_expect`); a structure there is the C compiler's error at the Cove line.
- The GNU cast to a union takes an operand `compatible` with a member, which is wider than clang's same-type test for an enum beside its underlying type; such a cast is the C compiler's error at the Cove line.
```

`.agents/ssot/README.md`, after the Lowering line:

```text
- [Conversions](conversions.md): a structure or union converts only to and from a compatible one, reported by Cove at the value (C23 6.5.16.1), with a note naming `to_str()` for a C string meeting `Str`; a cast to or from one only to `void` or by the GNU cast to a union (C23 6.5.4), and none as a condition or an operand of `?:`, `!`, `&&` or `||`; scalar and pointer conversions stay the C compiler's.
```

---

## Potential Challenges

- **A new warning in existing code.** A value of a type Cove cannot tell, converted to or from a structure or union, now warns; under `-Werror` a document example or `tests/std` would fail. If `make test` shows one, check that the warning is true and keep it in an `expected.txt` that lists warnings; a std or document case is a question for the user, not a reason to drop the warning.
- **A false error in valid code.** If `make test` reports the new error on code clang accepts, two `TagInfo`s stand for one type there, which breaks the rule the checker relies on (`view_in`). Record it in `## Implementation Notes` and raise it; do not add an exception to `check_conversion`.
- **Order of `expected.txt`.** The checker reports in file order, function by function; a mismatch in order alone means the order assumption is wrong, not the messages.
- **The typed-discard plan.** `plans/typed-discard-destructuring.md` is implemented before this plan and expects `int n, Job _ = halve(4);` (a `bool` to a struct) to fail in clang. With this plan Cove reports it, if the typed discard keeps the element's declaration; this plan's implementer checks that case and its run test (`## Expected Behaviour`, Existing tests).[^typed-discard]
- **Unknown cast operands.** `(A)x` with an `x` Cove cannot tell gives the warning, not the error, though any operand is wrong there: `compatible` says `Unknown`, and an error would repeat the one that made the type silent after an earlier error.

---

## Critical Files

- [src/sema/check_expr.cpp:231-266](src/sema/check_expr.cpp#L231): `check_type_parameter_conversion`, the precedent and the first half of the new check.
- [src/sema/check_expr.cpp:802-879](src/sema/check_expr.cpp#L802): `branches_type`, the `?:` comparison by `compatible` that the new rule mirrors.
- [src/sema/types.cpp:987-1039](src/sema/types.cpp#L987): `compatible_as` and `compatible`.
- [src/sema/check_expr.cpp:1180-1204](src/sema/check_expr.cpp#L1180): `convert_literal_to_str`.
- [src/sema/check_macros.cpp:500-504](src/sema/check_macros.cpp#L500): `note_unknown`.
- [src/sema/check_compose.cpp:327-368](src/sema/check_compose.cpp#L327): `place_value`, which hands a brace list item to `check_initializer` with its member's type.
- [src/sema/check_type.cpp:414-445](src/sema/check_type.cpp#L414): `view_in`, why one `TagInfo` is one type within a module's check.
- [src/sema/check_expr.cpp:216-229](src/sema/check_expr.cpp#L216): `reject_type_parameter`, which the scalar places already call and `reject_record_operand` sits beside.
- [src/sema/check_expr.cpp:614-650](src/sema/check_expr.cpp#L614), [697-739](src/sema/check_expr.cpp#L697), [768-779](src/sema/check_expr.cpp#L768), [1619-1633](src/sema/check_expr.cpp#L1619): `unary_type`, `binary_type`, `conditional_type` and `cast_type`.
- [src/sema/check_type.cpp:479-501](src/sema/check_type.cpp#L479): `fields_of`, the members `union_member` compares, and `Field::anonymous` ([src/sema/types.h:71](src/sema/types.h#L71)).
- [docs/spec.md:960-1010](docs/spec.md#L960): spec 7.7.

---

## Non-Goals

- **Other operators on a structure.** `-s`, `~s`, `s + 1` without an operator trait, and the like are C's arithmetic constraints, outside the user's list; clang keeps reporting them at the Cove line.
- **Scalar and pointer conversions.** Their warnings and errors stay the C compiler's, as the brief says.
- **Mapping columns.** The C compiler's errors keep the generated C's column; `#line` carries no column.
- **A note for a `char` array**, or for `unsigned char *` and `signed char *`: `to_str()` is defined on `char *` and `const char *` only.
- **Arguments after `...`.** C passes them without conversion to a parameter type, so nothing is checked there.

---

## Notes

[^gap-width]: Probed with the release build of `5f60820b`, each case alone: a `const char *` or `char *` to `Str` as an argument, `=`, `return` and initializer; another struct and a union as an argument; `int` to a struct by `=`; a struct to `int`, to `bool` and to a pointer as initializers; a pointer to a struct as an argument; a struct as a brace list item for an `int` member; and a cast to a struct. `cove emit` printed nothing for any of them, and `cove build` gave clang's error at the right line and the generated C's column, in C's names (`struct std__string__Str`, `struct main__A`). `cove emit` also prints nothing for this plan's whole diagnostics test, with its structures and unions as conditions, as `?:`'s first operand, as operands of `!`, `&&` and `||`, and in casts. Only `?:`'s branches are already checked: `branches_type` reports two incompatible branches by C23 6.5.15.

[^why-wrapper]: `branches_type` calls `check_type_parameter_conversion(a, b, loc)` for its two branches, and then reports incompatible non-pointer branches itself (`the branches of this '?:' have the types …`). Putting the structure rule inside `check_type_parameter_conversion` would add a second error for the same pair, at the same place, with a different message, which the diagnostics' deduplication does not merge.

[^why-compatible]: `compatible` compares two tags by their `TagInfo`. Within one module's check that is the type's identity: `view_in` reads a C tag that another module's C file only declares as the definition the module's own C file reads, so pointer identity stays type identity (ARCHITECTURE.md, item 4). Two different C definitions of one tag cannot meet in a conversion: a module that sees both fails first with clang's `redefinition of 'foo'`, checked with two headers defining `struct foo { int x; };`, with and without `export c`. A generic struct's instances are interned by their arguments (`instance_tag`), so `Box<int>` is one `TagInfo` everywhere. A spelled unknown type, as `_Float16`, is never a record, as `HeaderReader::convert` ([src/sema/c_headers.cpp:2085-2137](src/sema/c_headers.cpp#L2085)) makes every C record a tag, so `compatible`'s `No` for it beside a tag is exact.

[^void-target]: In a `void` function, `return a;` is a constraint violation of C23 6.8.6.4 whatever `a` is, and clang reports it as such. Reporting it as `cannot convert 'struct A' to 'void'` would name the wrong rule, and doing so only when `a` is a struct would be a rule for one case.

[^stale-value]: In `assign_type` ([src/sema/check_expr.cpp:334-344](src/sema/check_expr.cpp#L334)) the conversion check runs before `convert_literal_to_str`. `check_initializer` ([src/sema/check.cpp:343-347](src/sema/check.cpp#L343)), the single `return` ([src/sema/check_results.cpp:54-77](src/sema/check_results.cpp#L54)) and `return a, b;` ([src/sema/check_results.cpp:145-149](src/sema/check_results.cpp#L145)) convert first but pass the type `check_expr` returned before. Spec 8.4's rule did not care, as a literal is never a type parameter; the structure rule does.

[^array-no-note]: auto-deref's decision (`.agents/ssot/auto-deref.md`) is that arrays do not decay for `.`, so a note proposing `buffer.to_str()` would propose code that does not compile. `string::view(buffer)` does work; a second note text for arrays was left out to keep one note for the one case the brief names.

[^one-warning]: `note_unknown` does not mark a type as reported, so the old warning (`… so it is not converted to 'Str': …`) and the new one would both print for an unconverted literal of a type Cove cannot tell. No test expects the old text (`grep -rn "not converted to 'Str'" tests` prints nothing). The known gap of `.agents/ssot/string-literals-as-str.md`, that such a literal warns with its reason where a `Str` is expected, stays true.

[^generic-as-written]: The same body already reports `flag ? b : c` with `Box<T> b` and `Box<int> c` as `the branches of this '?:' have the types 'struct Box<T>' and 'struct Box<int>', which C23 6.5.15 does not allow together` (checked with the release build), so the conversion rule agrees with it. Skipping types that hold a type parameter would leave the copy for every `T` but `int` to clang, at the generic's line in the generated copy.

[^same-type-cast]: Clang 20 accepts `(struct A)a` and `(union U)u` of a value of that very type, with `C99 forbids casting nonscalar type 'struct A' to the same type [-Wpedantic]`, and rejects every other cast to a structure (`used type 'struct A' where arithmetic or pointer type is required`). Checked with `clang -std=c23 -fsyntax-only`, with and without `-pedantic`. C23 6.5.4 forbids it, and the user's rule names only the GNU union cast as an exception, so Cove reports it; `make test` builds with `-pedantic-errors`, where clang rejects it too. No `.cove` file of `lib/std`, `tests` or `bench` casts to a struct or union type.

[^scalar-unknown]: `note_unknown` on every operand Cove cannot tell in a condition would warn at each `if (__builtin_expect(…))`, a name only the C compiler knows, whose result Cove cannot type (`unknown_reasons` shows the same reason for `__builtin_bswap32`). In a conversion to a structure, the other check, such operands do not occur in practice, so the warning there stays.

[^typed-discard]: `plans/typed-discard-destructuring.md` (also on `bench-compare-refresh`, and implemented before this plan, as the coordinator decided on 2026-12-09) lists, as a manual check, that `int n, Job _ = halve(4);` fails with clang's initialization error. `check_destructuring_declaration` reads each element's declared type, so if a typed discard keeps its `Decl`, this plan's error reports that mismatch in Cove instead, at the element.

---

## Implementation Notes

- **`{0}` is not judged.** The plan did not foresee that `place_value` hands the `0` of `{0}` to `check_initializer` with the type of the subobject it stands at, an aggregate where the first member is one (`Outer zero = {0};`, `In pairs[2] = {0};` in `tests/diagnostics/inner_braces`), so `check_conversion` reported `cannot convert 'int' to 'struct In'` on valid C. That `0` fills the first scalar of any object, wherever C's elision takes it (C23 6.7.10), and every scalar takes it, so `check_initializer_list` now passes it to `check_initializer` without a type (`is_zero_list`), one changed line in `src/sema/check_compose.cpp`, a file the plan's table does not list. It is not a second `TagInfo` for one type, the challenge the plan names, and needs no exception in `check_conversion`. ARCHITECTURE.md and `.agents/ssot/conversions.md` name it.
- **The single `return`.** Step 6's block reads `function_return()` three times instead of holding it in `result`, which keeps the original `convert_literal_to_str` line and keeps the source within the budget after the `{0}` line.
- **Typed discard.** `int n, Job _ = halve(4);` now fails in Cove, not clang: `discard.cove:8:16: error: cannot convert 'bool' to 'struct Job': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)`, at the `_`. `tests/project/test_build.sh` expects that error in place of clang's. `tests/run/multiple_returns_typed_discard` passes unchanged.
- **A handle of another item type.** `tests/project/test_std_pool.sh` expected clang's `incompatible type` for `q.remove(other)` with `Handle<long> other` and `Pool<int> q`; it is now Cove's `typed.cove:6:14: error: cannot convert 'struct Handle<long>' to 'struct Handle<int>': …`, at the argument, which the test expects.
- **Audit round 1, the `to_str()` note out of scope.** The note proposed `to_str()` where the file does not import std::string, whose impl defines it, so the call it proposes does not compile (spec 3.5). Invariant: the note proposes a method the file can call, or names the import it needs. The note now looks `to_str` up on the value's type (`lookup_impl_member`, which only reads the impl table) and gives it when the method found is std::string's, adding `out_of_scope_hint` when it is out of scope, as member errors do. That lookup replaces `is_c_string`: std::string defines `to_str()` on `char *` and `const char *` only, so the two tests agree, and a `char` array still gets no note. `tests/diagnostics/str_note_out_of_scope` pins the hint.
- **Audit round 1, the GNU union cast.** `union_member` took a value `compatible` with a member, so `(U)e` of an enum `e` beside an `int` member passed Cove and failed in clang. Invariant: a cast to a union is allowed exactly when clang takes it, an operand of one member's type, qualifiers aside. Round 2 found the round-1 fix (`compatible` and `same_type`) still too wide, for a function pointer taking an enum beside one taking `int` and a pointer to `int[]` beside one to `int[3]`: the round-2 fix compared a member's unqualified type with the operand's by pointer identity of the interned types, which round 3 found too narrow (an untold array length, a `_Float16` copy marked `reported`) and too wide (an `_Atomic` member), and the user's decision of 2026-12-10 below replaced it with `same_c_type`. The known gap is gone from `.agents/ssot/conversions.md`; the diagnostics test has the enum, function pointer and array pointer cases.
- **Audit round 1, a cast to a structure from an operand Cove cannot tell.** It only warned, though no operand converts to a structure (C23 6.5.4). Invariant: a cast to a structure is an error whatever its operand, except one an earlier error left untold (an unknown type without a reason, `SemType::reason`), so no error repeats another. The error names an operand without a spelling `a value Cove cannot tell the type of`, as `describe_type` would print `<unknown>`, and a spelled one, as `_Float16`, by its spelling. Spec 7.1 says so; the diagnostics test has `(A)__builtin_bswap32(1u)`.
- **Audit round 2, compound literals.** The round-1 fix called `check_record_cast` for compound literals too, which decayed their null operand and ended cove by UBSan for every compound literal, std's included; the round-1 checks missed it, as they read only the diagnostic lines. `cast_type` calls it for a cast only again, and the targeted checks now run with `ASAN_OPTIONS=abort_on_error=1` and check the exit status, as `tests/run.sh` does.
- **Audit round 2, a structure cast to a spelled C type.** The round-1 fix made any unknown target `Unknown`, so `(half)a` with `typedef _Float16 half;` passed Cove. Invariant: a structure or union converts to no scalar type, and Cove cannot tell only a type without a spelling. `check_record_cast` takes `compatible`'s answer for a target that is not a record, `No` for a spelled one and `Unknown` for one without a spelling; such a target gets no warning, as `note_unknown` names an operand, which `.agents/ssot/conversions.md` lists as a known gap. `tests/diagnostics/record_casts_c_types` pins both directions with `_Float16`.
- **User decision, 2026-12-10, on the two findings audit round 3 left open.** Finding 1, "Exact comparison, +~15 lines": one exact C type identity, `same_c_type` in `src/sema/types.cpp`, and an array length written but not computed recorded in `SemType`; the union member keeps `_Atomic` and drops only `const`, `volatile` and `restrict`; tests for the accepted casts as well as the rejected ones. Finding 2, "Warning, +~3 lines": a warning at the cast when a structure or union is cast to a type Cove cannot tell that has no spelling, with that type's reason, and the known gap gone from `.agents/ssot/conversions.md` and spec 7.1. The budget rose by about 18 code lines, to at most 113 code lines and 170 in all.
- **Exact union members (finding 1).** Invariant: a GNU cast to a union is allowed exactly when clang takes it, an operand whose value has the C type of one of the union's own members. `same_c_type` is `compatible_as` with `exact`, which drops the enum and array-length allowances, so `void (*)(enum F)` is not `void (*)(int)` and `int (*)[]` is not `int (*)[3]`, compares spelled unknown types by spelling, so a `reported` copy of `_Float16` is still `_Float16`, and gives `Unknown` where Cove cannot tell a part. `SemType::untold_length` marks an array length Cove does not compute: `lower_type` sets it for a written length `constant_count` does not evaluate, as `[sizeof(int) - 1]`, and `decl_type` for an array its initializer completes, as `int a[] = { 1, 2, 3 };`, which would otherwise read as `[]`; it is part of the interning key, and `view_in` keeps it. A member keeps `_Atomic`, which clang compares, and an operand's value never has it (C23 6.3.2.1), so a union with an `_Atomic int` member takes no `int` (checked with `clang-20 -std=c23`). `tests/diagnostics/incompatible_conversions` pins the accepted `int (*)[sizeof(int) - 1]`, the initializer-completed array and an exact function pointer, and the rejected `_Atomic int`; `record_casts_c_types` pins the `_Float16` through `??`.
- **The untold target (finding 2).** Invariant: a cast Cove does not judge because it cannot tell the type cast to says so, with that type's reason. `check_record_cast` warns at the cast, `Cove cannot tell the type cast to, so only the C compiler checks this cast of 'struct A': <reason> (spec 2.4)`, where the type is unknown, has no spelling and has a reason; `note_unknown` speaks of an operand, so it does not serve. `record_casts_c_types` pins it with `typeof(__builtin_bswap32(1u))`.
- **Audit round 4, literals that complete an array.** `(W)&(int[]){ 1, 2, 3 }` and `(S)&"ab"` with `union S { char (*p)[3]; }` were errors, though clang takes both, as only a declaration's completed array was marked `untold_length`. Invariant: every array whose length an initializer gives, and Cove does not compute, is marked. `completed_array` marks it for a declaration (`decl_type`) and a compound literal (`cast_type`), and `string_literal_type` for a string literal. `incompatible_conversions` pins both, and a `const int` member that takes `(C)1`.
- **Audit round 4, a repeated warning.** The untold-target warning repeated one an operand inside the `typeof` had given, as `(typeof(__builtin_bswap32(1u) ?? 0u))a` after `??`'s. Invariant: one reason is reported once. The warning is skipped for a `reported` type, as `note_unknown` skips one; `record_casts_c_types` pins it.
- **User decision, 2026-12-10, on audit round 4.** "Add the warning": round 4 found a cast to a union silent where the member side keeps Cove from judging, an operand of a known type: `int (*four)[sizeof(int)]` cast to `union W { int (*row)[3]; }`, which clang rejects and Cove reported before the 2026-12-10 fixes, and `(V2)i` with `union V2 { typeof(__builtin_bswap32(1u)) u; double d; }`. "Accept": the size overrun, at about 129 code lines and 191 in all.
- **The undecidable union cast.** Invariant: a cast Cove does not judge says so at its `(`. `check_record_cast` warns, for a union it cannot compare with a known operand, `Cove cannot tell whether 'union W' has a member of the type 'int[] *', as it does not compute an array length or a member's type there, so only the C compiler checks this cast (spec 2.4)`; an untold operand keeps `note_unknown`'s warning. The accepted casts whose lengths Cove does not compute, `int (*)[sizeof(int) - 1]`, `&listed`, `&(int[]){ 1, 2, 3 }` and `&"ab"`, warn too, as Cove cannot tell that clang takes them. The known gap is gone from `.agents/ssot/conversions.md`, and spec 7.1 says so; `incompatible_conversions` pins both of round 4's cases.
- **Size over the raised budget.** After the round-4 fixes and the warning for the undecidable union cast the changes take 129 code lines and 190 in all against `4bc18414`, 16 and 20 over, which the user accepted on 2026-12-10; after round 4's fixes, 125 and 186; before them, 121 and 180, 8 and 10 over the raised budget of 113 and 170: the exact comparison needed `exact` through `compatible_as`'s recursion (5 changed lines), the length flag in `SemType`, its interning key, `array_of` and `view_in` (7), and the initializer-completed array in `decl_type` (3), which the estimate did not count; round 4's `completed_array` and string literal took 4 more, and the warning 4.
- **Budget after the audit.** `binary_type` names the rule in each call, `union_member` takes the union's type, and `check_record_cast` chooses its answer in one expression, to keep the source within the budget.
- **Doc comments.** `check_conversion` and `check_record_cast` describe their parameters in the description, without `@param` lines, to stay within the 150-line budget.
- **Size** against `4bc18414` (the plan's measure against `5f60820b` would count the typed-discard branch's source too): after the 2026-12-10 fixes, audit round 4 and the warning, 129 code lines and 190 in all added.
- **Step 13's check.** `grep -rn "incompatible type" docs` still prints spec 4.1's `the incompatible types 'int' and 'float'`, a `?:` message, which the check did not mean; the two clang messages it targets are gone.
- **Manual check.** `show(name)` with `const char *name` and `void show(string::Str s)` fails in `cove build` with `show.cove:9:10: error: cannot convert 'const char *' to 'struct Str': …` and the `to_str()` note, and clang is not run.
