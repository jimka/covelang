# Why a double has no hash, and dropping a result with `_ =` — Implementation Plan

## Overview

Two errors that a beginner meets say more: `Set<double>` says why a floating-point type has no hash and what to use instead, and `_ = f();` says how to drop a result. Only messages change: no program becomes valid or invalid. The user asked for the two (2026-12-29); wording and design are this plan's. Budget: `src/` grows by at most 30 lines of code, 45 with comments and blank lines.

---

## Architecture Decisions

### One function says why a type lacks a trait

`check_bounds` ends its error with a reason for one trait, `ops::Float`. That reason moves to `why_lacking(type, trait)` in `src/sema/impls.cpp`, which also knows `hash::Hash` with a floating-point type. Every report of a type without a trait asks it: `check_bounds`, `report_missing_trait_impl`, and `find_member` for a method that the type lacks. The last knows only a name, so it asks which trait gives an `int` a method of that name here.

The reason is the one plan `std-hash` recorded as a non-goal: `-0.0 == 0.0` and `NaN != NaN`, so equal values could hash differently. The orphan rule lets no other module add the impl, so the reason holds in every program. The message suggests an integer, or `std::ordered`, whose maps and sets need `ops::Ord` and no hash.

Not chosen: a reason written in `lib/`, such as an attribute on the trait. It needs syntax, a spec rule and more code for one sentence.

### The finding of `_` knows the assignment it stands in

`report_unknown` sees a name and not its statement. `check_statement_expr`, which has the statement and its types, records on the finding of `_` the statement's assignment (`NameFinding::discards`), beside the place where a destructuring assignment drops the finding. `report_unknown` then adds the advice and a fix.

It is recorded only where replacing `_ =` by `(void)` is valid and drops something: the whole statement is `_ = f(…);`, parentheses around the call aside, and the call returns something. A function-like macro's call is left out, since its expansion can hold an operator that the cast would split. A call of several values gets the same advice, as spec 6.4 allows `(void)two();`.

---

## Ordered Implementation Steps

1. `tests/diagnostics/floating_point_keys`, then `why_lacking` and its three callers.
2. `tests/diagnostics/discard_assignment`, then `NameFinding::discards` and `report_unknown`, with the fix in `tests/project/test_index_creates.sh` or its neighbour.
3. Spec 6.3, `docs/std/hash.md`, the architecture pages and the area files of `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h`, `src/sema/impls.cpp`, `src/sema/check_type.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_expr.cpp` |
| Modify | `src/program.h`, `src/sema/check_results.cpp`, `src/sema/names.cpp` |
| Create | `tests/diagnostics/floating_point_keys/`, `tests/diagnostics/discard_assignment/` |
| Modify | a `tests/project/test_index_*.sh`, `docs/spec/`, `docs/std/hash.md`, `architecture/`, `.agents/ssot/` |

---

## Expected Behaviour

| Input | Message |
|---|---|
| `Set<double>`, `Map<float, int>`, `Set<long double>` | the bound error with the reason and what to use |
| `self.x.hash(seed)` and `hash::Hash::hash(&x)` on a `double` | their errors with the same reason |
| `Set<Point>` with a struct without impls, `x.hash(seed)` on a `double` without `std::hash` in scope | as before |
| `_ = f();`, `_ = (p.m());`, `_ = two();` | not declared, with the advice and a fix |
| `_ = x;`, `_ = v();` with a `void` function, `_ = f() + 1;`, `_ += f();`, `x = _;`, a clause of a `for` | not declared, without advice |
| `int _ = 1; _ = f();`, `_, _ = two();` | no error |

---

## Verification

`make test ONLY='run/* errors/* diagnostics/* gaps/* project/test_query project/test_vscode project/test_index*'` on release, errors and diagnostics on the sanitized build, and `make lint`.

---

## Non-Goals

- A hash for floating-point types.
- `_ = f();` as a way to drop a result.

---

## Implementation Notes

- A double's `x.hash(seed)` gives the reason also where `std::hash` is somewhere in the program but not in scope, where the plan left it as before: importing it would not help, and the reason says so.
- A complex type gets no reason, since what the message suggests, an integer or `std::ordered`, does not fit it.
- `_ = f?.m();` and `_ = (int)f();` keep the plain error; the plan did not name them.
- The fix's test is in `tests/project/test_index_imports.sh`, beside the one of "Cast to (void)".
