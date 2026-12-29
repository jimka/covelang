# Clearer notes for beginners' errors — Implementation Plan

## Overview

Three errors that a beginner meets get clearer: passing a struct where the part it composes is wanted, using a type without the impls a container needs, and passing a `List` where a `Slice` is wanted. The changes are in `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_infer.cpp` and `src/support/diag.cpp`. Only messages change: no program becomes valid or invalid. The user asked for the three (2026-12-28); wording and design are this plan's. Budget: `src/` grows by at most 55 lines net.

---

## Architecture Decisions

### A composed part is a note of the conversion error

`check_conversion` is the one place that judges a conversion. After its error, a note names each path to a part of the wanted type, at any depth, as `'&letter.to'`, or as `'letter.to'` where the target is no pointer. It names every match and prefers none. The error leaves out its cast, which is wrong unless the part is the first member. There is no note where the written path would not compile: the part's address would lose a qualifier, or the value is no lvalue and has no address. The precedent is the note `the address of 'n' is '&n'` beside it. Implicit upcasting stays open (spec section 9).

### One error per type and trait is a rule of the report

`Diagnostic` gets `about`, what an error is about where one such error is enough. `count` in `src/support/diag.cpp`, which already drops an error with the same place and text, also drops one with the same `about`.[^report] `check_bounds` sets it to the type, the trait and the trait's arguments, by identity, not by name, so two structs of one name each get their error.

| Second error | Reported |
|---|---|
| same type, same trait, another parameter, generic or place | no |
| the type with `const` added | no, but for `ops::Float`, which wants no qualifier |
| same type, another trait, or the same trait with other arguments | yes |
| another type | yes |

An error in unfinished text is counted and not shown, so it does not stand for a later one.

### A container beside a slice parameter is matched by its element

`infer_type_args` matches an array beside a `Slice<T>` parameter by its element. It now matches a container that `[:]` takes, or a pointer to one, the same way, but only for what no other argument that is not a constant decides. The call then has its type arguments, and the conversion of the argument gives the error and its note, as with `sort_with`, so one place writes the suggestion.

### The slice is a note of the conversion error

`note_slice_refusal` notes `'list[:]'` where `list` is a type that `std_subscripts` says owns its elements and has parts, its module is in scope, the value is an lvalue, and the slice's element converts to the target's.

---

## Ordered Implementation Steps

1. `tests/diagnostics/composed_parts`, then the note in `check_conversion` (`src/sema/check_expr.cpp`).
2. `tests/diagnostics/bound_errors_once`, then `Diagnostic::about` and `check_bounds`. Tests that used one type at several places to show that each is checked get a type per place.
3. `tests/diagnostics/container_for_slice`, then `note_slice_refusal` and `infer_type_args`.
4. Spec 5.6, 7.14, 8.3 and 8.7, the architecture pages and the area files of `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_infer.cpp`, `src/sema/check_internal.h`, `src/support/diag.h`, `src/support/diag.cpp` |
| Create | `tests/diagnostics/composed_parts/`, `tests/diagnostics/bound_errors_once/`, `tests/diagnostics/container_for_slice/` |
| Modify | the programs and expected files of tests that show these errors |
| Modify | `docs/spec/`, `architecture/`, `.agents/ssot/` |

---

## Expected Behaviour

| Input | Note or error |
|---|---|
| `greet(&letter)`, `greet(p)`, `greet(letter)` | `'&letter.to'`, `'&p.to'`, `'&letter.to'` |
| `visit(letter)`, `visit(*p)`, `visit(&letter)` | `'letter.to'`, `'(*p).to'`, `'letter.to'` |
| nested composition | `'&parcel.office.place'` |
| two parts of the type | both paths |
| a `const` whole for `Address *`, `greet(make())` | no note |
| `Set<Square>` with free, insert and len | `Hash` once and `Eq` once |
| `sort::sort(list)`, `sort::sort_with(list, down)` | one error each, noting `'list[:]'` |
| a `const` list for a `Slice<int>` | no note |

---

## Verification

`make test ONLY='run/* errors/* diagnostics/* gaps/* project/test_query project/test_vscode'` on release, errors and diagnostics on the sanitized build, and `make lint`.

---

## Non-Goals

- Implicit upcasting (spec section 9).
- Quick fixes for the new notes.
- A slice of a container that `[:]` does not take.

---

## Notes

[^report]: Checks can run in a `DiagnosticScope` whose errors are dropped, and in unfinished text whose errors are not shown. A record kept in the checker would count such an error as given and leave a later one unreported. The report knows what it gave.

---

## Implementation Notes

- `note_slice_refusal` does not ask for an lvalue: `make()[:]` compiles, and the generated C keeps the value until the enclosing block ends.
- `src/` grows by 55 lines of code net, as budgeted, and by 93 with comments and blank lines.
- The first review found that a container took part in inference beside the other arguments and clashed with them, against this plan, so `both(s, list)` with a `Slice<const int> s` and a `const` list got a wrong error. It has a pass of its own now, as planned.
- The first review found that `take(lists)`, for a `Slice<List<int>>` and a pointer to lists, had lost the note about its length, and that a parameter declared as an array was read as one list. The note of a container's slice now stands only where that slice converts, and `array_parameter`, which `pointed_element` uses too, leaves out such a parameter.
- A suggestion for a value read through `?.` shows `(…)`, as `(q?.p).to` would read through a null pointer.
- Tests that showed the same type at several places have a type per place, or fewer lines.
