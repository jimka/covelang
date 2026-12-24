# Const methods

`const` after the parameter list; a method that is not const on a `const` receiver is an error; an impl has the trait's constness exactly; the error's hint names a `_mut` method's const twin, or says to declare the method const only in the source root.

## Decisions

Const methods (spec 3.1, user decisions 2026-11-22): `const` after a method's parameter list, as in C++, makes `self` a `const Self *`, in impls and traits; a method that is not const called on a `const` receiver is a Cove error with a hint, while a copy of a receiver that is not an lvalue takes any method; an impl's method has the trait's constness exactly; `const` on a static function is an error; the `std::ops` traits' functions are const, so an operator passes each operand by address when it is an lvalue qualified at most `const`. `volatile` and `_Atomic` receivers stay with the C compiler (spec 9, Decided: const self); a bound's method that is not const called on a `T` lvalue whose type argument is qualified is an error at the use that makes the copy, while a temporary receiver's copy is unqualified and takes it (spec 8.4, plan `const-type-arguments`, 2026-12-06).

Const receiver hint (user decision "Fix now", 2026-12-09): the hint after a call of a method that is not const on a const receiver must not tell the user to change a method that std or another library decides.

## Plan choices

Plan choices of `plans/implemented/mut-twin-const-hint.md`, not the user's and open to change: the method's trait decides its constness, else its inherent impl; the hint names that trait's or impl's const method whose name is the method's without `_mut` (`call 'at', a const method of the same impl`), else, when the trait or impl is in the source root, says to declare the method const, else is left out.

An object declared `constexpr` or `const auto` is a const receiver, though the checker's type of it has no `const` (`object_quals`); before, only the C compiler reported the call (plan choice of `plans/implemented/code-rewrites.md`, 2026-12-24, not the user's and open to change).

## Known gaps

- Qualified receivers: a method called on a `volatile` or `_Atomic` receiver, of any impl, passes a qualified pointer as `self`, which the C compiler reports (spec 9, Decided: const self); a member has its field's declared type, without the qualifiers of the object it belongs to, so `(&h.v).grow()` with `const Holder h`, `Tr::m(h.arr)` for an array member `arr`, and `Tr::m(&p?.v)` call a method that is not const without a Cove error and the C compiler reports the qualifier; `const` after the parameter list of a function outside an impl or trait gets the generic parse error.
