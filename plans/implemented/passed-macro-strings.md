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
2. `RoleProbe::pieces`, `passed_macro`, `ModuleTypeOracle::macro_roles`, `note_expansion_locals`.
3. The architecture pages 3 and 6, spec 2.4, `.agents/ssot/macro-calls.md`.

## Non-Goals

- A macro that only an expansion names, as by `##` (`gap:stringizing-behind-a-paste`), or one called by the result of another call, `ID(STR)(x)`.

## Verification

The targeted checks, `make lint`, and random calls through macros of the shape `m(x)`, compared with C.

## Implementation Notes

- The change is 97 added and 38 removed lines in `src/`, against a budget of 40: `passed_macro`, the check which argument passes a macro on, takes 20 with its comment, as `m::STR` and an object-like alias (`#define ALIAS STR`) pass one too, while a macro with a value, as a version string, must not, or lengths told today would no longer be.
- Of 2,948 random expressions with macros of the shape `m(x)`, over file-scope variables and locals, all have C's type and value; before, 413 had another one and 252 a type Cove could not tell.
- A syntax error in the second question may hide an argument, as `b` in `((t)a + (b))`, whose `t` is no type to it. `read_roles` says so (`MacroRole::perhaps` of an `Other` one), and the first question's role stays. Such an argument that is also stringized has the text of a value.
- Two gaps nearby, both older, got entries: an argument that is a value and stringized, and the arguments of `ID(STR)(total)`.
