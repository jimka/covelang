# Const methods

`const` after the parameter list; a method that is not const on a `const` receiver is an error; an impl has the trait's constness exactly; the error's hint names a `_mut` method's const twin, or says to declare the method const only in the source root.

## Decisions

Const methods (spec 3.1, user decisions 2026-11-22): `const` after a method's parameter list, as in C++, makes `self` a `const Self *`, in impls and traits; a method that is not const called on a `const` receiver is a Cove error with a hint, while a copy of a receiver that is not an lvalue takes any method; an impl's method has the trait's constness exactly; `const` on a static function is an error; the `std::ops` traits' functions are const, so an operator passes each operand by address when it is an lvalue qualified at most `const`. `volatile` and `_Atomic` receivers stay with the C compiler (spec 9, Decided: const self); a bound's method that is not const called on a `T` lvalue whose type argument is qualified is an error at the use that makes the copy, and so is a const one where the argument is `volatile` or `atomic` and the copy calls an impl's function (plan choice of `call-targets`, 2026-12-25, not the user's and open to change), while a temporary receiver's copy is unqualified and takes it (spec 8.4, plan `const-type-arguments`, 2026-12-06).

Const receiver hint (user decision "Fix now", 2026-12-09): the hint after a call of a method that is not const on a const receiver must not tell the user to change a method that std or another library decides.

## Plan choices

Methods on what has no address (2026-12-30): on a bit-field and on a vector's lane, a const method gets a copy (`is_lvalue`), and one that is not const is an error, since the copy would lose what it writes. The user asked for the error on a vector's lane, replacing the copy that any method took. Not the user's and open to change: the same error on a bit-field, and on a swizzle of several lanes, `v.xy.bump()`, and on the lanes of a vector that is itself a value.

Plan choices of `plans/implemented/mut-twin-const-hint.md`, not the user's and open to change: the method's trait decides its constness, else its inherent impl; the hint names that trait's or impl's const method whose name is the method's without `_mut` (`call 'at', a const method of the same impl`), else, when the trait or impl is in the source root, says to declare the method const, else is left out.

An object declared `constexpr` or `const auto` is a const receiver (choice of `plans/implemented/code-rewrites.md`, kept by user decision, 2026-12-25); its type is `const`, as in C.

Const in derived types (user decision, 2026-12-25): the checker keeps `const` where C has it, in the type of a member or element of a const object, of `&c.from`, of a decayed array, of a slice of one, and of a `constexpr` or `const auto` object.

Plan choices of `plans/implemented/const-in-derived-types.md`, the first three then decided by the user (2026-12-25), the others not the user's and open to change:

- A plain pointer conversion that drops `const`, `helper(w)` or `int *p = &c.from.x;`, was left to the C compiler's warning there, and became a Cove error with plan `lost-const-error` (user decision, 2026-12-25; [conversions.md](conversions.md)).
- Hovers and the index show C's exact type, `const int` for `x` in `self.x` in a const method, and a C function's parameters as C adjusts them, `int (int *)` for `pipe` (user decision, 2026-12-25).
- `typeof(c.n)` names `const int`, as in C, also as a type argument: `List<typeof(c.n)>` is a `List<const int>`, whose `push` is an error (spec 8.4), as `List<typeof(k)>` with `const int k` always was; `typeof_unqual` names the type without (user decision, 2026-12-25).
- `volatile` follows `const`; `atomic` does not pass to a member, since C leaves access to a member of an atomic structure undefined (C23 6.5.3.4).
- The result of an operator, a cast, `?:`, `??`, a comma or a `?.` chain is a value: its type has no qualifiers, and an array there is a pointer (C23 6.3.2.1), so `typeof(pc + 1) p;` with an `int *const pc` declares a `p` that can change (plan `lost-const-error`).
- A swizzle of several lanes is a new vector, so its type has no qualifiers; one lane has its vector's.

## Known gaps

- Qualified receivers: a method called on a `volatile` or `atomic` receiver, of any impl, outside a generic (`gap:volatile-receiver`, `gap:atomic-receiver`) or where the generic itself writes the qualifier (`volatile T *p`; `gap:volatile-receiver-in-generic`), passes a qualified pointer as `self`, which the C compiler reports (spec 9, Decided: const self), but for the `volatile` receiver of `Tr::m(p)`, an argument that loses its qualifier, which Cove reports ([conversions.md](conversions.md)); a field of an anonymous struct or union member that a C header declares `const`, `const struct { int n; };`, has a type without that `const`, as clang 20 drops it and libclang does not tell, so a write into it is silently accepted (`gap:const-anonymous-member-of-a-header`; a Cove struct's is an error, plan `silent-results`), as is one into a `compose` field of a Cove struct's, which promotes only without a qualifier (`gap:compose-in-a-const-anonymous-member`); `const` after the parameter list of a function outside an impl or trait gets the generic parse error (`gap:const-after-function`).
- `?:` between a pointer to a const array and one to an array that is not const, `b ? G : H` with `const int G[2][3]` and `int H[2][3]`, has C23's type, `const int (*)[3]`, while clang 20 keeps the older rule: it warns of a pointer type mismatch and rejects a subscript of the result's element (`gap:conditional-of-const-arrays`).
