# Const methods

`const` after the parameter list; a method that is not const on a `const` receiver is an error; an impl has the trait's constness exactly.

## Decisions

Const methods (spec 3.1, user decisions 2026-11-22): `const` after a method's parameter list, as in C++, makes `self` a `const Self *`, in impls and traits; a method that is not const called on a `const` receiver is a Cove error with a hint, while a copy of a receiver that is not an lvalue takes any method; an impl's method has the trait's constness exactly; `const` on a static function is an error; the `std::ops` traits' functions are const, so an operator passes each operand by address when it is an lvalue qualified at most `const`. `volatile` and `_Atomic` receivers stay with the C compiler (spec 9, Decided: const self); a bound's method that is not const called on a `T` lvalue whose type argument is qualified is an error at the use that makes the copy, while a temporary receiver's copy is unqualified and takes it (spec 8.4, plan `const-type-arguments`, 2026-12-06).

## Known gaps

- Qualified receivers: a method called on a `volatile` or `_Atomic` receiver, of any impl, passes a qualified pointer as `self`, which the C compiler reports (spec 9, Decided: const self); a member has its field's declared type, without the qualifiers of the object it belongs to, so `(&h.v).grow()` with `const Holder h`, `Tr::m(h.arr)` for an array member `arr`, and `Tr::m(&p?.v)` call a method that is not const without a Cove error and the C compiler reports the qualifier; `const` after the parameter list of a function outside an impl or trait gets the generic parse error.
