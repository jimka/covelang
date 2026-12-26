# Found Fixes — Implementation Plan

## Overview

Six faults that the plans `operand-rules` and `diagnostic-records` found and left: four wrong or missing answers of the operand rules, two errors for one fault in an array's length, and a `cove query` that loses diagnostics. Each gets a test seen to fail first, then a fix in one commit.

Budget: at most 300 added lines in `src/`, comments and blank lines included.

## Architecture Decisions

### Whether an expansion holds together is a fact of the macro

An expansion *holds together* when no operator beside it can take a part of it: one token, one literal, one parenthesised or postfix expression. The parse that types an object-like macro's expansion already has its syntax tree, so the kind of its outermost node is recorded with the macro (`CName`), in the header cache too. For a function-like macro's call, the question that types the call (`MacroAnswer`) records the same of its expansion, and which arguments stand in it without parentheses or commas around them.

Three cases, by C's grammar (C23 6.5):

| Expansion | Example | What takes it apart |
|---|---|---|
| Whole | `(1 + 2)`, `4`, `x.a`, `f(x)` | nothing |
| Prefix | `-1`, `(char *)p`, `*p` | `[]`, `.`, `->`, a call, postfix `++` and `--`, and `sizeof` |
| Loose | `1 + 2`, `a ? b : c` | any operator |

### The outermost expression asks C

`-SUM * 3` with `#define SUM 1 + 2` is `-1 + 2 * 3` to C, in which `-SUM` is no expression at all. So the type and the constant value are asked for the outermost expression that nothing takes apart, which `Checker::as_c_reads` finds already for errors. Code whose macros hold together asks nothing.

### Arguments

`AT(2 * p)` with `#define AT(x) x[0]` is `2 * p[0]`. Today's question writes `(*(T *)0)` for the argument, which holds together, so its answer is about another expression. Where the answer says that the argument stands bare and the argument is an operator's expression, the call is asked about again with the argument as written.

### `?:` asks clang to be as strict as Cove

Cove refuses `i ? p : 1`, and clang only warns. The question for an error about the branches of `?:` turns those warnings into errors, so C's answer says whether Cove's error stands.

### Vectors declared with `ext_vector_type`

`SemType` records it for a vector, set where the header reader makes the type. The two kinds are compatible to C, so `same_type` and `compatible_as` count them as one, as they do for a tag that one C file declares and another defines.

### One undeclared name, one error

The error that a macro reads a name the generated C does not declare is for a name the module does declare in Cove, as an enumerator. A name nothing declares has its own error where it is written.

### Ending early sends what was found

A query's check sends its results when its process ends, however it ends, instead of only after its last stage. An error without a place that ended both checks is shown once.

## Ordered Implementation Steps

Each step: the test, seen to fail, then the fix, then the entries of `.agents/ssot/`, the spec and `architecture/` it changes.

1. Two errors for one undeclared name: `length_operand` in `src/sema/check_constant.cpp`; `tests/diagnostics/variable_length_arrays`.
2. `cove query` without libclang: `src/main.cpp`, `src/sema/libclang.cpp`; `tests/project/test_c_header_cache.sh`.
3. The three small operand gaps: `+=` on an atomic pointer, `_Float16` operands, `nullptr == sizeof(x)`, in `src/sema/check_operands.cpp` and `null_pointer_constant`; `tests/project/test_operand_rules.sh`.
4. `ext_vector_type`: `src/sema/types.*`, `c_declarations.cpp`, `c_cache.cpp`, `check_operands.cpp`; the table test, `tests/diagnostics/vector_types`.
5. `?:` beside a macro: `branches_type` and `as_c_reads`; `tests/diagnostics/operand_rules`, `tests/run/operand_rules`.
6. Macros that do not hold together: `c_macros.cpp`, `c_questions.cpp`, `c_cache.cpp`, `check_macros.cpp`, `check_constant.cpp`, `check_expr.cpp`; the table test compares types and values with clang's.

## Expected Behaviour

| Input | Today | Expected |
|---|---|---|
| `int a[ID((nosuch)(3))];`, `ID(nosuch(3))`, `ID(nosuch)` | two errors | `'nosuch' is not declared`, once |
| `int a[ID(kd)];` with a Cove enumerator `kd` | one error | the same |
| `cove query` of a program with a warning, no libclang | the load error alone | the warning, then the load error once |
| `aq += 1`, `h % 2`, `*h`, `nullptr == sizeof(int)` | nothing | an error |
| `h + 1`, `h < 2`, `nullptr == 0` | nothing | nothing |
| `!vf`, `vf && vf`, `vi ? 1 : 2` for `vector_size` vectors | nothing | an error |
| the same for `ext_vector_type` vectors | nothing | nothing |
| an `X4f *` to a `float<4> *` | nothing | nothing |
| `VALUE(p ? 5 : c)` with `x.value` | an error | nothing |
| `ID(i ? p : 1)`, `VALUE(i ? p : 1)` | an error | an error |
| `-SUM` with `1 + 2` | -3 | 1 |
| `auto x = !SUMP;` with `p + 1` | `int` | `int *`'s or C's error |
| `v4[2 * SUM - 5]` | lane past the last or none | C's index |
| `auto t = AT(2 * p)` | `int` by the argument alone | C's answer |

## Non-Goals

- Modelling how C groups the tokens of an expansion: three audits of `operand-rules` each found valid C that such a model refused.
- `_Float16` as a type Cove models.

## Critical Files

`src/sema/check_operands.cpp` (`as_c_reads`), `plans/implemented/operand-rules.md`, `plans/implemented/type-identity.md` (precedent for types that C counts as one).
