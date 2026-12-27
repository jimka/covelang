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

## Implementation Notes

Choices of the implementation, pending the user's review:

- **A binding counts as local by its kind.** A name that a macro call declares (`DECLARE(x);`) is bound as a C name, as
  resolution treated it before, and `Binding::is_local` is false for it.
- **`ImplDecl::type_sym`.** An impl's head was bound twice in one name: to what it names as written (a typedef, a
  generic, a C name) and to the symbol of the type the functions attach to. The head's name now holds the first and
  `type_sym` the second; `ImplDecl::head`, which kept the first beside it, is gone.
- **`T::f` where a macro call declares `T`** says that Cove cannot tell the type, with the reason. It said that `T` is no
  struct, trait or module, which was wrong; resolution runs before the checker asks libclang about the call, so the
  type's functions cannot be found there. Test: `tests/errors/static_of_macro_declared_type`.
- **An array length that calls C's function through parentheses**, `char a[(__builtin_popcount)(7)]`, was refused as a
  variable length. Test: `parenthesized` in `tests/run/macro_initializers`.
- **A hidden function called in parentheses inside a macro's argument**, `ID((real)(3))` with a macro `real` too: the
  record names the function, as C does not expand the macro there. As an array's length it is now refused by Cove; the
  start point printed C that the C compiler rejects. Test: `tests/errors/hidden_call_array_length`.

The audit's first round found two regressions of the branch, both fixed in the commit that made them, with cases in
`tests/project/test_index.sh` that failed before: the index crashed on `ID((hidden)(3))`, and numbered the arguments of
`(*p_scale)(&p, 3, 4)`, a method called through its exported C name, as if the receiver were a parameter.

An array's length that leaves a macro's name a name, `char a[ID((ONLY)(3))]`, says so, where the change made the error
name another cause (the second round's finding). Test: `tests/errors/macro_name_in_array_length`.

Deviation from the budget: `src/` gains 874 lines and loses 813, 61 net. About half of the added lines are reads that
name a binding's accessor in place of a field; `Binding`, the documentation of `Callee` and the messages above are the
net gain. The review's estimate of 200 lines fewer did not hold.

Measured on std's tests with warm caches, start point beside this branch: 2.906 and 2.907 billion instructions for
`cove check --tests`, 4.378 and 4.377 billion with `--index`; peak memory 248 and 240 MB, 278 and 269 MB with `--index`.
`NamePath` takes 112 bytes, not 168, `Expr` 328, not 384, `Type` 304, not 360, and `CallDetails` 136, not 120.
