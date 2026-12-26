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

