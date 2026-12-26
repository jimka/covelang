# Passed Macro Strings — Implementation Plan

## Overview

A macro passed to another macro decides how the other arguments are used, and Cove does not see it. With `#define STR(x) #x` and `#define PASSM(m, x) m(x)`, `PASSM(STR, total)` over a Cove variable `total` is "main__total", and `char a[PASSM(BYTES, - 1)];` has a slice longer than the array, both without a message.

Budget: at most 40 added lines in `src/`.

## Architecture Decisions

The roles question (`CReader::macro_roles`) writes a marker for every argument, so for the passed macro too, and `m(x)` is a call of an unknown function with a value. Every role behind a passed macro is therefore wrong: stringized, pasted, a type, a member.

- **The question gets the macro.** `RoleProbe` holds the C of each argument, a marker or the macro's own name, in place of its `shape`. An argument that names a macro has its own role from the question with markers, as today, and gives its name to a second question, whose answer has the roles of the others. A call that passes no macro asks only the first.
- **The macros a call reaches start with the ones it passes.** `note_expansion_locals` walks them once, for the locals they name, their `##`, their `#` (`NamePath::stringizes`) and `__builtin_constant_p`. The four have the same fault, so the walk starts from the passed macros too. The roles answer cannot give `stringizes`: an argument that is a value in one place and stringized in another has the role of a value.

| Call | Role of the last argument today | After |
|---|---|---|
| `PASSM(STR, total)` | value, printed `main__total` | kept as written |
| `PASSM(BYTES, - 1)` | value, printed `-1` | kept as written |
| `PASSTWO(OFFSET, struct Q, b)` | value, an error | member of `struct Q` |
| `PASSM(ADDONE, total)` | value | value |

## Implementation Steps

1. Tests, seen to fail: `tests/run/passed_macros`.
2. `RoleProbe::pieces`, `macro_argument`, `ModuleTypeOracle::macro_roles`, `note_expansion_locals`.
3. The architecture pages 3 and 6, spec 2.4, `.agents/ssot/macro-calls.md`.

## Non-Goals

- A macro that only an expansion names, as by `##` (`gap:stringizing-behind-a-paste`), or one called by the result of another call, `ID(STR)(x)`.

## Verification

The targeted checks, `make lint`, and random calls through macros of the shape `m(x)`, compared with C.
