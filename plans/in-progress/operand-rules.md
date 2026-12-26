# Operand Rules — Implementation Plan

## Overview

The checker applies C's rules for the operands of operators (C23 6.5) itself, so `q * 2` with a pointer, `d % 2` with a `double`, `*n` with an `int`, `0[m]`, `i[s]` and a write to a `const` object are errors of `cove check` in Cove's words, not of the build in the C compiler's. The user decided this on 2026-12-26. The rules live in one table in a new file, `src/sema/check_operands.cpp`, which gives each operator the operands it takes, its result's type, its clause and the words of its message.

Budget: at most 420 added lines in `src/`, comments and blank lines included, with at least 130 removed.

## Architecture Decisions

### Where it belongs

`Checker::unary_type`, `operand_type`, `binary_type`, `assign_type`, `conditional_type`, `index_type`, `cast_type` and `check_condition` each ask some of C's rules today and give the unknown type, silently, where an operand does not fit. All of them ask `Checker::operands_type` instead, which finds the operator's row for the two operand classes and returns the result's type, or reports the error.

What goes away: `reject_record_operand`, `reject_matrix_unary`, `binary_clause`, `additive_type`, the results worked out at the end of `unary_type` and `binary_type`, and the clause strings at the callers. A structure operand's error becomes the table's error, at the operator.

The rules of spec 8.4 (type parameters), 8.8 (operator traits), 7.11 (lane counts, broadcast) and 7.17 (matrix products) stay where they are: they are Cove's, and run before or after the table.

### Written objects

`Checker::check_written` is the one check of what `=`, a compound assignment, `++`, `--` and a destructuring target write to: a swizzle or sub-slice (`reject_lane_group_operation`), a value, an array, a function, a `const` object or one with a `const` member (`modifiable`), and the copy need of spec 8.4 (`note_assigned`). `&` asks the same question of values, and refuses a bit-field and a vector's lane.

### The verdict is clang's

An error is reported exactly where clang reports one for the operand types.[^clang] What clang accepts, with a warning or as an extension, stays silent: arithmetic on `void *` and functions, `p == 3`, `~` on a complex value, `b += p` with a `bool b`.

### Macros

A macro may have C give an operator other operands than Cove sees: `AT(2 * p)` with `#define AT(x) x[0]` is `2 * p[0]`. So before an error is reported where a macro is about, libclang judges the whole expression as the generated C has it (`Checker::as_c_reads`), by the questions about macro calls that exist: `written_constant` writes the expression, `value_question` or a statement question asks. The error stands if C has one in the operator's own text. Correct code asks nothing.

An operand Cove cannot tell the type of fits every rule, so only the other operand can be wrong. A vector fits `!`, `&&`, `||` and the condition of `?:`, since Cove's type does not say whether a header declared it with `ext_vector_type`, whose vectors clang takes there.

## Ordered Implementation Steps

1. `tests/project/test_operand_rules.sh` with `operand_rules.py`: a header with an operand of each kind of type, every operator over every pair as one function per line, in Cove and in C; the lines in error must be the same but for listed differences.
2. `src/sema/check_operands.cpp` and its callers.
3. `check_written`, the operands of `&`, bit-fields under `sizeof`.
4. `->` on an operand that is no pointer to a structure or union, which `find_member` leaves to the C compiler.
5. `Checker::as_c_reads`, with macros of every shape in the table test.
6. `++(int){3}`, valid C, parses.
7. `tests/diagnostics/operand_rules` for messages, matrices, slices, generics and macros; `tests/run/operand_rules` for programs that must keep compiling.
8. Spec 7.1, 7.11, 7.14, 7.17, `architecture/4-type-checker.md`, `.agents/ssot/`.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/check_operands.cpp`, `tests/project/test_operand_rules.sh`, `tests/project/operand_rules.py`, `tests/diagnostics/operand_rules/`, `tests/run/operand_rules/` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_results.cpp`, `src/sema/check_internal.h`, the spec, architecture and ssot pages of step 8, expected diagnostics that change |

## Expected Behaviour

| Expression | Result |
|---|---|
| `q * 2`, `d % 2`, `~d`, `*n`, `n[1]`, `0[m]`, `i[s]`, `nullptr + 1`, `f() + 1` with a `void f()` | an error naming the operand types and what the operator takes |
| `q + 1.5`, `q - r` to incompatible types, `i += q`, `q -= r` | an error |
| `const` writes: `k = 1`, `k++`, `cm[1][2] = x`, `cv.x = 1`, `cv.xy = w`, `self->n = 1` in a `const` method | an error naming the `const` type |
| `f() = 1`, `(a + b)++`, `&f()`, `&s.bits`, `&v.x` | an error: no lvalue |
| `vp + 1`, `fn + 1`, `p == 3`, `p == 0`, `nullptr == 0`, `&*vp`, `f().items[0] = 1` | accepted |
| `__builtin_x(…) % 2` and other operands of unknown type | nothing |

## Non-Goals

- Conversions between scalars and pointers as if by assignment, `int *p = 1.5;`: conversions.md records them as a gap of their own.
- What clang only warns about: comparing a pointer with an integer or a pointer to another type.
- Casts of vectors, and which scalars a vector takes beside it without loss.

## Notes

[^clang]: C23 makes `p == 3` a constraint violation, but clang and gcc compile it with a warning, and the build shows that warning. An error would refuse C that ports today.

## Implementation Notes

Deviations from the steps, and choices pending review:

- **The model for macros was replaced.** The first implementation read the tokens of libclang's expansion and compared how tightly they bind, in about 310 lines. Three audits each found valid C it refused: an argument beside other tokens, a macro's own operator over one that is taken apart, braces, a name declared anew. Each fix added a rule for one more shape. The root was that Cove modelled C's grouping where libclang knows it. `as_c_reads` asks libclang instead, and `splits_macro`, `takes_operand`, `reach`, `may_redeclare`, `loosest_binding`, `CReader::macro_expansion` and the shared `binary_precedence` are gone.
- **Which expression is asked about.** The smallest that nothing outside takes apart: `(AT(2 * p)) + x` asks about `AT(2 * p)`. An operand that is not checked yet is a value of unknown type to clang, so the order of checking stays.
- **Two faults.** The place of clang's error decides: one between the marks around the operator confirms Cove's. libclang gives a token of a macro's argument the place in the argument (`clang_getFileLocation`), so `BOTH(2 * p, d % 2)` reports only `d % 2`. An error of the macro's own tokens has the macro's name as its place and confirms nothing; the C compiler reports it. Tested by `asked` in `tests/diagnostics/operand_rules`.
- **The audit of this model** found four faults. A macro whose name another macro's call gives, `ID(AT)(2 * p)`, was written as a Cove call. `nullptr == NOTHING` with a header's `constexpr int NOTHING = 0;` was refused, with no macro about; such an operand may be a null pointer constant now. An error of C's inside a call's argument, a subscript or braces that the operand holds confirmed Cove's; `open_brackets` leaves it out. Casts of a structure, its conversion by `=` and vectors' lane counts did not ask. `reached` in `tests/run/operand_rules`, `enclosed` and `taken` in `tests/diagnostics/operand_rules` and the table's `NIL` and `ALONE(AT)` hold them. `?:` still does not ask, as Cove refuses there what clang only warns about (gap).
- **What a macro expands to.** `ZERO = 1` and `&ZERO` are errors now, by whether C takes the expansion's address, confirmed by the same question, which takes a bit-field's `FLAG(c) = 1`.
- **Types above a macro taken apart.** `auto x = !SUM;` keeps Cove's type: no error is about, so no question is asked, and one for each operator beside a macro's use would cost correct code. Recorded as a gap, with the constant value, which is wrong the same way.
- **A struct's operator** (`struct_operator_type`, spec 8.8) asks too: `SIZE(st * d)` with `#define SIZE(x) sizeof x` was refused, before this plan as well. The table found it.
- **The writer's parentheses.** `written_constant` wrote `-(SUM)` and `sizeof(SUM)` for `-SUM` and `sizeof SUM`, so the constant value of `PLUS(-SUM)` was wrong before this plan (`constants` in `tests/diagnostics/operand_rules`).
- **`++(int){3}`** was a parse error. The operand is read as a cast expression, and `++(int)x` is the checker's error.
- **Size.** 832 added and 244 removed lines in `src/`, against at most 420 and at least 130, down from 896 with the token rules. About 280 of them ask C about macros. The table, its messages and `check_written`, `reject_unaddressable` and the scalar casts are about 360, and the callers and types the rest: the budget was set for the table alone and forgot the last three.
- **One script.** The table test is one shell script with its Python inside, and no `operand_rules.py`. A macro that keeps its argument whole must change no verdict on it; where another shape makes C report and Cove not, that is allowed, never the reverse.
- **`void` from an `auto`.** `auto x = f();` with a `void f()` is an error at the declaration, and `x` has the silent unknown type, so `x + 1` gives no second one.
- **Chains.** `&p?.b` of a bit-field, and `&` of a call at a chain's end, are errors too, and a chain refused where only a pointer may stand gives no second error for its value (`tests/diagnostics/null_safe`).
- **Cost.** `cove check --tests` of `tests/std` runs 2,833 million instructions, against 2,840 before; time and memory are the same within the noise. A question costs about 6 ms the first time: a file with 1,000 operands that ask takes 6.1 s, and 26 ms from the cache.
