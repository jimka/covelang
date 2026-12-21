# Generic impls

`impl<T> S<T>`, impls on one instance that win with the same signature, type parameters on impl functions.

## Decisions

Generic impls (spec 8.6, user decisions 2026-11-21): `impl<T> S<T>` with the struct's parameters in order, whose functions are generic functions taking the impl's type arguments, then their own; impls on one instance, inherent and trait impls (`impl S<int>`, `impl Tr for S<int>`); the instance's function wins over the generic impl's of its name, program-wide, in ordinary code and inside copies, and must have its signature; type parameters on impl functions, methods and static functions; an exported `inline` copy or `[[inline]]` callee may call a generic, its header holding the guarded copies. An inherent impl on one instance may be in any module; a trait impl on one lives in the generic's module or the trait's. A function's own type parameter may not reuse a name of its impl's type parameters, and `Self` takes no written type arguments in any impl or trait (user decisions, 2026-11-21 and 2026-11-22). A typedef of an instance passes its type arguments to the generic's static functions as `Self` passes its impl's, so `IntBox::make()` with `typedef Box<int> IntBox;` calls `Box<int>::make()` (user decision, 2026-12-19, plan `typedef-instance-static-calls`). A Cove typedef of an instance is an impl head naming that instance, `impl IntBox` being `impl Box<int>`, one symbol, so the same clashes apply and `Self` is the instance (user decision 2026-12-21, plan `impl-resolution-one-source`).

## Details

- **Generic impls (2026-11-21):** impls on one instance are included, and the instance's function hides the generic impl's of its name, program-wide and inside copies, with the generic one's signature; type parameters on impl functions are included; an inline copy may call a generic, its header holding guarded copies. The `src/` budget became the size after behaviour-preserving cuts, by the user's decision (cut, then raise); the final numbers are in the plan's Implementation Notes.

## Known gaps

- Generic impls: `x.m < A > (y)`, where `A` names a type, is read as a call with type arguments, which no C program writes; a struct the frontend cannot see, `void` or another type a copy cannot hold may be a type argument of an impl head `impl S<…>` whose functions are all static, and the C compiler reports the instance; a static function of a generic impl called as a method gets the hint `S::f()` without type arguments.
