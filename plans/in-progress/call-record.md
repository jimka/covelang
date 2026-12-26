# One record of what a call calls — Implementation Plan

## Overview

The type checker writes down once what a call or an operator calls, in a `Callee` on its `CallDetails`
([src/parse/ast.h](../../src/parse/ast.h)), and the later checks, the backend, the index and the quick fixes read it.
What a name is bound to becomes one value with a kind, `Binding`, in place of the alternatives side by side in
`NamePath`. This is section 3.2 of [research/compiler-review.md](../../research/compiler-review.md).

Budget: at most 480 added lines in `src/`, nearly all of them existing lines that read a field another way, of which at
most 150 are new, and no more lines in `src/` at the end than at the start.

---

## Architecture Decisions

### Where it belongs

The call forms of the checker (`call_type`, `member_call_type`, `bound_method_call_type`, `trait_call_type` and
`record_operator`) already find the callee. They write the record there, and nothing beside them decides it.
`CallDetails` holds three of its fields today (`method`, `bound_trait`, `receiver_type`), which the record replaces.

### What the record says

| Kind | Written as | Symbol | Declaration |
|---|---|---|---|
| `None` | `fp(x)`, `s.fp(x)`, `(*fp)(x)`, C's own operator, a call in error or never checked | | |
| `Function` | `f(x)`, `m::f(x)`, `T::f(x)`, in parentheses too | the function | its trait's, or its own |
| `Method` | `x.m()`, `Tr::m(p)`, `a + b` on a struct | the impl's function | its trait's, or its own |
| `Bound` | `t.m()`, `a < b` on a type parameter | the trait | the trait's function |
| `C` | a name C gives, or only the C compiler knows | | |

The declaration is the one whose parameter names, defaults and `[[exact]]` apply. `C` also has C's record of the name,
null for one only the C compiler knows.

### What goes away

`called_function`, `calls_impl` and `impl_method_name` (`src/sema/impls.h`), the index's own `called_function`, and the
tests of `lhs`, parentheses and `name.sym` that worked the callee out again.

### One binding

`Binding` holds one of the pointers a name can be bound to, with its kind. `NamePath::to` replaces `sym`, `local` and
`c_decl`; `Qualifier::to` replaces `sym`, `local` and `c_typedef`; `LocalRef` goes, as a block's scope maps names to the
same `Binding`.[^two] That at most one is set, which every reader relies on, becomes the type's own rule.

---

## Ordered Implementation Steps

1. `Callee` in `src/parse/ast.h`, written by the five call forms, read by all others. Check: `grep -rnE
   'called_function\b|calls_impl|impl_method_name' src` finds nothing.
2. `Binding`, `NamePath::to`, `Qualifier::to`. Check: `grep -rn 'LocalRef' src` finds nothing.
3. Compare the generated C, the diagnostics and the index with the start point's compiler; measure lines, sizes,
   instructions and peak memory.
4. The architecture pages that name the old fields.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `ast.cpp`; the files of `src/sema/` and `src/backend/` that read a binding or a callee |
| Modify | `architecture/` and `.agents/ssot/` where they name the fields |

## Expected Behaviour

- **Bug 9 of the review**, `(s.area)()` rejected: fixed earlier in this stack by `0e8f9b63`, with
  `tests/diagnostics/parenthesized_callees` and `tests/run/type_argument_inference`. Nothing to fix here.
- A wrong result met on the way gets a test that fails first.
- Everything else prints what it printed: the generated C, the diagnostics and the index.

## Verification

The comparison of step 3 over `tests/run`, `tests/diagnostics` and `tests/errors`; `make test` for those, the project
scripts of the index, fixes, queries, extract, mocks, VS Code, and std in debug; `make lint`.

## Non-Goals

The operand rules, the stage that finds copies, diagnostics as records, the other fields of `Expr`, the index's format,
splitting `c_headers.cpp`.

## Notes

[^two]: Two facts hold at once today: a `struct X` bound to a Cove type by its C name has both `sym` and `c_tag`. The
    tag follows from the symbol, so the symbol is the binding.
