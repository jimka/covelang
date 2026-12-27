# Type Identity — Implementation Plan

## Overview

Cove decides "the same type" by several rules, and finds the impls on pointer, built-in and instance types by a C name. Five wrong results follow (`research/compiler-review.md`, section 1, bugs 1 to 5). This plan gives one answer to "is this the same type" and one walk for C's compatible types, both in `src/sema/types.cpp`, keys impls by the interned type, and replaces the type table's copied keys by a hash set over the types.

Budget: at most 220 added lines in `src/`, comments and blank lines included, and fewer lines after than before if possible.

---

## Architecture Decisions

### The type table is a set of its own types

`TypeTable::make` hashes and compares `SemType`s by structure in an `unordered_set<const SemType *>`. `make` also fills three derived fields: `unqualified` (the type without top-level qualifiers, itself where it has none), `c_tag` (some part is a tag no Cove module defines) and `declared_tag` (some part is a tag a C file only declares).

### Same type

`same_type(a, b)` is `a->unqualified == b->unqualified`, and false for an unknown type. One case needs more: two C files may mean one tag by two `TagInfo`s, one a declaration and one a definition.

### A declaration and a definition of one C tag

`one_tag(a, b)`, in the compatibility walk, is the only place that decides it. Two tags are one when they are the same `TagInfo`, instances of one generic whose arguments are each the same type, or a tag a C file only declares and a tag of its kind that C spells alike and that is not a block's (C23 6.2.7, spec 2.4).

| a | b | one? |
|---|---|---|
| `struct foo;` of `fwd.h` | `struct foo { … }` of `full.h` | yes |
| `struct foo { … }` of `a.h` | another `struct foo { … }` of `b.h` | no |
| a header's `struct P` | a block's `struct P` | no |
| `Box<struct foo *>` over the first | the same over the second | yes |

The relation is not transitive, so no type can stand for both. `same_type` therefore asks the walk when one side holds a declared tag.

### One walk, four rules

`compatible_as` takes a `Rule`: `Compatible` (C23 6.2.7), `Signature` (spec 3.3 and 6.2: without the allowance for an enum and its underlying type; an unknown matches), `Same` (also one array length), and `Exact` (spec 7.13: without qualifiers below the top level and function parameters). `trait_types_match`, `function_types_match`, `results_types_match` and `results_match` go away. Mocks compare by `compatible`, which closes a known gap of `.agents/ssot/tests.md`.

### Impls are keyed by the type

`ImplTable::type_symbols` is keyed by the unqualified `const SemType *`. `ImplTable::declared` lists each type an impl names that holds a declared tag, or a C tag's definition, with its symbol, and replaces `declared_c_structs`. A definition's type takes the functions of the declaration's impls after its own, as spec 2.4 says for structs. A type seen only by a declaration takes those of its definition's impls, where the program has one definition. Pointers did so until now, by their shared C name.

### The clash of C name forms goes

Two impl heads whose types share a C name form are no error any more. Two functions that would get one C name are reported where all C names are claimed (`claim_symbol_names`).

### One rebuild of a type

`TypeTable::with_parts(type, part)` is `type` with each part mapped. `substitute` and `Checker::view_in` use it. `type_parts` gives a result list's elements too.

### std's declarations are recognised in one function

`is_std(sym, module, name)`. A pointer per known declaration would need a program at each place that asks, for no measured gain.

---

## Ordered Implementation Steps

1. `types.h`, `types.cpp`: the hash set, the derived fields, the silent unknown type in a member, `with_parts`; `check_type.cpp`: `view_in` through it. Generated C and index unchanged.
2. `types.cpp`: `Rule`, `one_tag`, `same_type`; the callers in `check_exact.cpp`, `check_impl.cpp`, `check_results.cpp`, `check_infer.cpp`, `check_expr.cpp`, `impls.cpp`, `tests.cpp`. Tests for bugs 1 and 2.
3. `impls.h`, `impls.cpp`, `collect_impls.cpp`: impls by type. Tests for bugs 3 to 5.
4. `is_std`.
5. Spec 2.4, 8.5; `architecture/`; `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `types.cpp`, `impls.h`, `impls.cpp`, `collect_impls.cpp`, `check_type.cpp`, `check_expr.cpp`, `check_exact.cpp`, `check_impl.cpp`, `check_infer.cpp`, `check_results.cpp`, `tests.cpp` |
| Modify | `docs/spec/2-modules.md`, `docs/spec/8-generics.md`, `architecture/3-…`, `4-…`, `8-tests.md`, `.agents/ssot/` |
| Create | `tests/diagnostics/type_identity/`, `tests/run/c_tag_pointer_impls/` |

---

## Expected Behaviour

| Program | Result |
|---|---|
| `int (*[2])(const char *)` to `Slice<int (*)(int)>` | error 7.14 |
| `char *[1]` to `Slice<const char *>` | error 7.14 |
| `char *[1]` to `Slice<char *const>` | accepted |
| impl's `int (*)[2]` for the trait's `int (*)[4]` | error 3.3 |
| `Box<Arr *>::one()` beside `impl Box<int *>` | error: no function |
| a block's `struct P *` beside `impl struct P *` | error: no method |
| `impl struct foo *` in two modules, one with a declaration only | accepted, each function called |
| `[[exact]] const char **` from `char **` | unchanged: clang's |
| `[[exact]] int (*)[2]` from `int (*)[4]` | error 7.13 |

---

## Verification

The two new tests, `run/*`, `diagnostics/*`, `errors/*`, std's tests, `project/test_query`, `project/test_vscode`; the comparison of generated C, diagnostics and index with the start point; instructions and peak memory of a check of `tests/std`; `make lint`.

---

## Non-Goals

- Pointers of incompatible types converted outside slices: the C compiler checks them (spec 7.1).
- `check_macros.cpp`, `check_constant.cpp`: another branch changes them.

---

## Implementation Notes

Choices made while implementing, all pending the user's review:

- **Size.** `src/` gains 287 lines and loses 350, against a budget of 220 added. The two walks of `types.cpp` and the lookups of `impls.cpp` are replaced rather than edited, so their new lines count in full; the net is 63 lines fewer.
- **`ImplTable::c_types`** stands for the plan's `ImplTable::declared`: every type an impl names that is or holds a tag no Cove module defines, definitions included, so that either side finds the other.
- **Twins share both ways.** `add_shared_functions` first copies each twin's own functions, then adds the generic's or family's. The first form gave one side only a pointer to the other's symbol, so a type seen by a declaration that had an impl of its own missed those on the definition, and a bound on it failed. `TypeFunctions::shared` is gone.
- **Two definitions.** Where a program defines a declared tag twice, the declaration's type takes neither definition's impls, as which one it means cannot be told; the definitions still take the declaration's.
- **The error "has the C name form … of" is gone.** Two impl heads whose types share a mangled form compile unless two of their functions get one C name, which `claim_symbol_names` reports.
- **Mocks compare by `compatible`**, so a fake that takes an enum's underlying type is accepted, as C accepts it; the gap entry in `.agents/ssot/tests.md` is removed.
- **`is_std` compares names** and keeps no pointer to each known declaration: there was no measured gain, and it would need the program at every place that asks.

Measured on a copy of `tests/std` with warm caches, five runs each beside other work, against `5d4815e8`: `cove check --tests` runs 3.31 instead of 3.68 billion instructions (−10 %) at a peak of 238.5 instead of 240.5 MB; `cove check --index --tests` 5.58 instead of 5.99 billion (−7 %) at 293.0 instead of 295.0 MB. The generated C, diagnostics and index of the 588 programs of `tests/run`, `tests/errors` and `tests/diagnostics` differ in `diagnostics/builtin_impls` alone, which loses the removed error.

The audit's one round found no wrong result in code people write. Its two blocking findings are fixed: spec 7.9 says that a mock's fake may have a compatible type, and `diagnostics/c_tag_two_definitions` tests a tag the program defines twice. Specs 3.3 and 7.13 say how array lengths compare. Left as known gaps (`.agents/ssot/c-headers.md`): the error for a bound that fails because a tag has two definitions does not name them, and a type over several C tags takes the functions of one other spelling only. `implements_already` scans every impl, which costs 80 ms at 4,000 impls and nothing measurable at std's size.
