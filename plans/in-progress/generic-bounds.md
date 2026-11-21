---
depends-on: [generic-impls]
---

# Generics, Part 2B: Bounds, Operator Traits and Generic Trait Impls — Implementation Plan

## Overview

This plan builds on part 1 ([plans/generics.md](plans/generics.md)) and plan A ([plans/generic-impls.md](plans/generic-impls.md)) as if both were merged. It is the second of three part 2 plans; [plans/builtin-impls.md](plans/builtin-impls.md) follows it. It adds trait bounds, operator traits, trait impls for every instance of a generic struct, and type parameters on trait functions:

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }       // a bound, and an operator on a bounded T
struct Sorted<T: ops::Ord> { T items[8]; size_t count; }      // a bound on a generic struct
impl<T: ops::Ord> Sorted<T> { void insert(T x) { … } }        // the impl repeats it
impl<T: ops::Eq> ops::Eq for Stack<T> { bool equals(const Self *other) { … } }   // a trait impl for every instance
impl show::Show for Stack<int> { void show() { … } }          // one instance's own impl wins for Stack<int>
trait Mapper { U apply<U>(U (*f)(int)); }                     // a trait function with a type parameter

impl ops::Ord for Point { int compare(const Self *other) { … } }
bool before = p < q;                                           // operators on structs, in ordinary code too
```

In the copy `max<int>`, `a < b` stays C's `<`. In the copy `max<Point>`, and in ordinary code, `p < q` becomes `(geo__Point__std__ops__Ord__compare(&p, &q) < 0)`, a direct call the C compiler can inline. The operator traits are declared in a new standard module, `std::ops` (`lib/std/ops.cove`). The work touches the parser, collection, resolution and the type checker (`src/sema/`), and the backend (`src/backend/`, mostly `instances.cpp` and `c_printer.cpp`). The spec gets sections 8.7 and 8.8.

**Size budget (hard).** About 250 lines of code in `src/`, about 385 with this repo's doc comments and blank lines (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat <plan A merge> -- src/`: **at most 465 insertions and at most 425 lines of net growth.** If the implementation passes either limit, stop and report instead of trimming by special cases.

Line numbers below are those of `main` at 839144d. Part 1 and plan A move many of them, so find each symbol by its name; their own symbols are named "(part 1)" or "(A)" and have no line number.

---

## Decisions

### Made by the user

- **Everything part 1 decided carries over** (2026-11-12 and 2026-11-21), including bodies checked once against bounds, as in Rust.
- **Bodies are checked once against bounds, with operator traits** (2026-11-21): a bounded generic body writes the operator itself. Built-in types satisfy these traits with no impl written, and their copies keep C's operator. A struct satisfies one by an explicit impl, and the operator lowers to a direct call of the impl's function.
- **Operators on structs work in ordinary code too** (2026-11-21): with `impl ops::Ord for Point`, `p < q` lowers to the impl call outside generic code as well, for every operator trait. The impl is found program-wide, as a bound's is.
- **The six operator traits live in `std::ops`** (2026-11-21): `Eq`, `Ord`, `Add`, `Sub`, `Mul`, `Div`. The compiler recognises them by module and name.
- **Their shapes** (2026-11-21): `bool equals(const Self *other)`, `int compare(const Self *other)`, and `Self add(const Self *other)` (likewise `sub`, `mul`, `div`). `!=` is `!equals(…)`, `<` is `compare(…) < 0`, and so on.
- **Built-in types satisfy them as C defines** (2026-11-21): `Eq` — arithmetic types, enums and pointers; `Ord` — arithmetic types, enums and pointers to objects; `Add`, `Sub`, `Mul`, `Div` — arithmetic built-in types.
- **A bounded `T` uses an operator trait only through its operators** (2026-11-21).
- **Bounds are allowed on generic structs** (2026-11-21), checked at each instantiation.
- **Trait impls for every instance of a generic struct are included** (2026-11-21): `impl<T: ops::Eq> ops::Eq for Stack<T>`, so instances satisfy bounds.
- **A trait impl on one instance wins over a generic trait impl** (2026-11-21): with `impl<T> Show for Stack<T>` and `impl Show for Stack<int>`, `Stack<int>` uses its own impl and every other instance the generic one. Plan A applies the same rule to inherent functions.
- **Type parameters on trait functions are included** (2026-11-21).
- **A bound is satisfied by an impl anywhere in the program** (2026-11-21).
- **An operator's left operand is passed as `&a` when it is a modifiable lvalue, and copied otherwise** (2026-11-21).
- **Part 2 is split into three plans with their own budgets** (2026-11-21).

### Defaults this plan proposes

1. **A bound on a generic struct is repeated by whatever names the struct with a type parameter**, as in Rust: `impl<T: ops::Ord> Sorted<T>`, `void f<T: ops::Ord>(Sorted<T> *s)`. A missing bound is error B2 where the struct is named. An impl head is checked once, and `Self` inside the impl is not checked again.[^repeat]
2. **What satisfaction sees for an instance:** its own impl of the trait if it has one, with no further condition; otherwise the generic trait impl, if that impl's bounds hold for the instance's arguments. So `Stack<int>` satisfies `Show` through `impl Show for Stack<int>` even when the generic impl needs `T: Show` and `int` has none.
3. **Both impls are checked against the trait as usual,** each with its own `Self`. They may live in different modules: each follows the orphan rule, with the generic struct's module standing in for the instance's (plan A).
4. **A trait function's type parameters must match the impl's:** the same number, and the same set of bounds at each position. The types are compared with the impl's parameters read as the trait's (T1).
5. **Operators on structs need both operands of the same struct type.** Any other mix, such as `p < 3`, is left to the C compiler, as today.

---

## Architecture Decisions

### Bounds ride on part 1's extension points

Bounds attach to `TypeParam` and are checked where `Checker::type_arguments` (part 1) validates arguments. They replace part 1's rejections in `reject_type_parameter` (part 1) with a lookup in the bound. These are part 1's "Extension points for part 2"; no parallel structure is added. A trait impl's lookups go through plan A's `find_type_trait_impl`, which already tries an instance's own symbol before its generic's, so the instance rule needs no code here beyond satisfaction.

### A trait's `Self` becomes a type parameter

`Self` in a trait's declarations lowers to a `SemKind::Param` type of a `TypeParam` the trait owns (`TraitDecl::self_param`). Today it lowers to the placeholder tag `TypeTable::trait_self` ([types.cpp:318](src/sema/types.cpp#L318)) makes. Part 1's `TypeTable::substitute` then gives a trait function's type for any `Self`: the impl's type when checking conformance, and a `T` when a generic body calls a bound's method. `matches_trait_type` loses its two placeholder parameters. Conformance becomes plan A's `same_signature` with `Self` substituted, plus a comparison of bounds, which also covers trait functions with type parameters.[^trait-self]

### Bound calls and operators are resolved while the C is printed

The checker records the trait (`Expr::bound_trait`) and the receiver's type (`Expr::receiver_type`, from plan A). In a generic body that type still contains `T`. Printing substitutes it and looks up the impl function, as part 1 finds copies while printing.[^print-time] Ordinary code takes the same path with nothing to substitute. A built-in type with no impl prints C's operator. A generic trait impl's function, or one with type parameters, prints through plan A's `method_copy_name`, which also applies an instance's hiding impl. An exported `inline` one prints through its inline copy. The impl's module joins plan A's `impl_modules`, so its prototype is visible.

### Operator traits are a table

One table in `src/sema/impls.cpp` maps each of ten operators to its trait, its method and the text around the call. The checker uses it to find the bound or the impl, and the printer to build the call. `satisfies_intrinsically`, beside it, decides which types satisfy a trait with no impl. The compiler recognises the traits by module and name (`std::ops::Ord`). This is a new pattern; the only precedent is that `std` is reserved for the system directory (spec 2.6).[^std-ops]

---

## Public API

### Language

```cove
// 8.7 bounds: on generic functions, structs and impls, and on trait and impl functions' own parameters
T max<T: ops::Ord>(T a, T b) { … }
size_t find<T: ops::Eq + Show>(const T *items, size_t n, T x) { … }
struct Sorted<T: ops::Ord> { … }
impl<T: ops::Ord> Sorted<T> { … }
impl<T: ops::Eq> ops::Eq for Stack<T> { … }      // every instance whose T is Eq
impl show::Show for Stack<int> { … }             // one instance; wins over a generic Show impl
trait Mapper { U apply<U>(U (*f)(int)); }        // called as p.apply<double>(half), Mapper::apply<double>(&p, half)

// 8.8 operator traits (lib/std/ops.cove)
trait Eq  { bool equals(const Self *other); }
trait Ord { int compare(const Self *other); }
trait Add { Self add(const Self *other); }     // Sub, Mul, Div alike: sub, mul, div
```

### AST (`src/parse/ast.h`)

```cpp
struct TypeParam {                    // part 1
    Ident name;
    std::vector<NamePath> bounds;     // new: the traits after `:`, joined by `+` (spec 8.7); resolution fills `sym`
};

struct TraitDecl {                    // existing
    TypeParam self_param;             // new: what `Self` lowers to in the trait's declarations, named `Self`
};

struct Expr {                         // existing; receiver_type comes from plan A
    /** Type checking: an operator trait's operator on two structs or two `T`, or a bound's method called on a `T` (spec 8.7, 8.8): the trait. */
    const Symbol *bound_trait = nullptr;
    /** Type checking: for such an operator, how its right operand is passed; `receiver` holds the left one. */
    ReceiverKind rhs_receiver = ReceiverKind::None;
};
```

### Impls and lookup

```cpp
// impls.h
/** An operator an operator trait provides (spec 8.8). The call prints as `before + function(lhs, rhs) + after`. */
struct OperatorTrait {
    std::string_view op;
    std::string_view trait;
    std::string_view method;
    std::string_view before;
    std::string_view after;
    bool compares;   // the result is `int`; else it is the operands' type
};

const OperatorTrait *find_operator(std::string_view op);            // null for any other operator
std::string_view operator_trait_name(const Symbol &trait);           // "Ord" for std::ops::Ord, empty for any other trait
bool satisfies_intrinsically(const SemType *type, std::string_view trait);
/** The impl of operator trait `name` for `type`: the instance's own first, then its generic's; null if none. */
const ImplInfo *find_operator_impl(const ImplTable &table, const SemType *type, std::string_view name);

// lookup.h: moved from collect_impls.cpp's resolve_impl_trait, for bounds too
Symbol *lookup_trait_path(const Module &module, const NamePath &path);
```

### Types and checker

```cpp
// types.h: TypeTable::trait_self and _trait_selves are removed
bool matches_trait_type(const SemType *trait, const SemType *impl);   // `Self` already substituted

// check_internal.h
struct MemberLookup {
    enum class Outcome : uint8_t { Field, Method, Bound /* new */, NotFound, Ambiguous, Clash, Incomplete };
    const Symbol *trait = nullptr;       // new. Bound: the bound
    const Decl *declared = nullptr;      // new. Bound: the trait's declaration of the method
    const SemType *bound_type = nullptr; // new. Bound: the `T` looked into
};
bool is_lvalue(const Expr *expr);        // moved out of check_impl.cpp's anonymous namespace

// Checker, new private members
bool satisfies(const SemType *type, const Symbol &trait);
void check_bounds(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args, const Loc &loc,
                  const std::string &generic);
static bool same_bounds(const std::vector<TypeParam> &a, const std::vector<TypeParam> &b);
MemberLookup bound_member(const Ident &member, const SemType *target);
const SemType *bounded_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *lhs, const SemType *rhs);
const SemType *struct_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *lhs, const SemType *rhs);
const SemType *record_operator(Expr *expr, const OperatorTrait &entry, const Symbol &trait, const SemType *type);
const SemType *bound_method_call_type(Expr *call, const MemberLookup &found);
/** Plan A's generic part of method_call_type, shared with trait_call_type: own arguments, bounds, substitution. */
const SemType *generic_call_type(Expr *call, NamePath &written, const Symbol &function, const SemType *receiver,
                                 const SemType *type);
```

### Backend

```cpp
// instances.h
/** The C name to call for `method` of `trait` on `type` with the method's own `args`, all after substitution: the impl function, its inline copy, or a copy; empty when no impl defines it (a built-in that satisfies an operator trait as C). Its module joins impl_modules() (A). */
std::string bound_callee(const SemType *type, const Symbol &trait, std::string_view method,
                         const std::vector<const SemType *> &args);
```

---

## Internal Structure

### The operator table

| `op` | `trait` | `method` | `before` | `after` | `compares` |
|---|---|---|---|---|---|
| `==` | `Eq` | `equals` | | | yes |
| `!=` | `Eq` | `equals` | `!` | | yes |
| `<` | `Ord` | `compare` | `(` | ` < 0)` | yes |
| `<=` | `Ord` | `compare` | `(` | ` <= 0)` | yes |
| `>` | `Ord` | `compare` | `(` | ` > 0)` | yes |
| `>=` | `Ord` | `compare` | `(` | ` >= 0)` | yes |
| `+` | `Add` | `add` | | | no |
| `-` | `Sub` | `sub` | | | no |
| `*` | `Mul` | `mul` | | | no |
| `/` | `Div` | `div` | | | no |

`operator_trait_name(trait)` is `trait.name` when `trait.module != nullptr && trait.module->name == "std::ops"` and some row's `trait` equals it; else empty. `satisfies_intrinsically(type, name)`, on an unqualified type: `Eq` — `is_arithmetic(type)` or a pointer; `Ord` — `is_arithmetic(type)` or a pointer whose base is not a function; any other — a `Builtin` that `is_arithmetic`.

### Satisfaction (`Checker::satisfies`)

```
t = without_quals(type)
t is Param               -> some bound of t->param has sym == &trait
operator_trait_name(trait) is not empty and satisfies_intrinsically(t, it) -> true
impl = find_type_trait_impl(_impls, t, trait) (A); impl == null -> false
impl's ImplDecl has type parameters (the generic trait impl of an instance with no impl of its own)
                         -> every bound of each impl parameter i is satisfied by t->tag->type_args[i]
else                     -> true   (a plain impl, or the instance's own)
```

| `Stack<T>`'s impls | `Stack<int>: Show`? | `Stack<Point>: Show`? (`Point: Show`) | `Stack<Vec2>: Show`? |
|---|---|---|---|
| `impl<T: Show> Show for Stack<T>` | B2 (`int` has no `Show`) | yes, generic | B2 |
| plus `impl Show for Stack<int>` | yes, its own | yes, generic | B2 |

`check_bounds` reports error B2 for each argument and bound that `satisfies` rejects. `generic` names the generic in the message: its name, `impl_function_spelling` for an impl function (`Stack::largest`), or the struct's name for an instance.

### Where bounds are checked

| Use | Parameters | Arguments | Call site |
|---|---|---|---|
| `max<Point>(…)`, `Stack<int>::from<double>(…)` | the impl's, then the function's | `head_type_args`, then `type_args` | `generic_function_type` (part 1, A) |
| `Sorted<Vec2> s;`, `Sorted<T> *p` | the struct's | the written ones | `lower_named` (part 1), not for `Self` |
| `s.largest()`, `s.map<U>(f)`, `p.apply<double>(f)`, `Mapper::apply<double>(&p, f)` | the impl's, then the function's | the receiver's instance, then the written ones | `generic_call_type` |
| `impl<T> Sorted<T>`, `impl Sorted<int>` | the struct's | the impl's parameters, or the instance's arguments | `check_impls`, once per impl |

### Operators (`binary_type`)

```
entry = find_operator(op); entry == null -> as today
either operand is a Param        -> bounded_operator_type
both are the same struct type    -> struct_operator_type    (unqualified tags equal, kind Struct)
else                             -> as today

bounded_operator_type: left, right without qualifiers; left not a Param or !same_type(left, right) -> O2
                       trait = the bound of left->param whose operator_trait_name is entry.trait; null -> O1
                       return record_operator(expr, entry, *trait, left)
struct_operator_type:  impl = find_operator_impl(_impls, left, entry.trait)
                       impl == null or !satisfies(left, *impl->trait) -> O3
                       return record_operator(expr, entry, *impl->trait, left)
record_operator:       expr->bound_trait = &trait; expr->receiver_type = type
                       expr->receiver     = is_lvalue(lhs) && lhs not const ? Address : Temporary
                       expr->rhs_receiver = is_lvalue(rhs) ? Address : Temporary
                       return entry.compares ? builtin(Int) : type
```

### Printing an operator (`c_printer.cpp`)

```
callee = active_instances().bound_callee(expr->receiver_type, *expr->bound_trait, entry->method, {})
callee empty -> print `lhs op rhs` as today
else         -> entry->before + callee + "(" + operand(lhs, receiver) + ", " + operand(rhs, rhs_receiver) + ")" + entry->after
operand(e, Address)   = "&" + expr_text(e)
operand(e, Temporary) = "(" + spelled_type(receiver_type) + "[1]){ " + expr_text(e) + " }"
```

`bound_callee`: substitute the type and the arguments. `impl = find_type_trait_impl` (A); none gives "". Take the function by name. A generic one gives `method_copy_name(*fn, fn->impl_type_params() ? type : nullptr, args)` (A), which notes modules itself. Otherwise note the impl's module in `impl_modules` and give `inline_copy_name(*fn, false)` for one that `is_exported_inline()`, else its `c_name`.

---

## Ordered Implementation Steps

Each step names a cheap check. `make` (clang-tidy as an error gate) must pass after steps 7, 11 and 15.

### Parser, collection and resolution

1. **AST fields** in [src/parse/ast.h](src/parse/ast.h): `TypeParam::bounds`, `TraitDecl::self_param` ([ast.h:377](src/parse/ast.h#L377)), `Expr::bound_trait` and `Expr::rhs_receiver` ([ast.h:463](src/parse/ast.h#L463)). Check: `make` compiles.

2. **Bounds and trait functions** in [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): in `parse_type_params` (part 1), after each name, `accept(":")` starts a bound list: `parse_name_path()`, repeated after each `accept("+")`. Remove plan A's P8, so trait and trait impl functions take type parameters. `parse_trait` ([parse_decl.cpp:479](src/parse/parse_decl.cpp#L479)) sets `trait->self_param.name = Ident{"Self", loc}`. Check: `T id<T: Show + Print>(T x) { return x; }`, `struct S<T: Show> { T x; }` and `trait Mapper { U apply<U>(U (*f)(int)); }` parse.

3. **Operator traits** in [src/sema/impls.h](src/sema/impls.h) and [src/sema/impls.cpp](src/sema/impls.cpp): the `OperatorTrait` table as a `constexpr std::array`, `find_operator`, `operator_trait_name`, `satisfies_intrinsically` and `find_operator_impl`. The last walks the instance's own symbol's `TypeImpls::trait_impls`, then the generic's (or the struct's), for a trait whose `operator_trait_name` is `name`. `impls.cpp` includes `sema/types.h`. Check: `make` compiles them.

4. **Traits by path** in [src/sema/lookup.h](src/sema/lookup.h), [src/sema/lookup.cpp](src/sema/lookup.cpp) and [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): move `resolve_impl_trait` ([collect_impls.cpp:78](src/sema/collect_impls.cpp#L78)) to `lookup_trait_path`. In `collect_impl`, remove plan A's G2, so a trait impl on a generic struct is collected like any trait impl: the orphan rule and one impl per trait apply to the generic's symbol. Check: `grep -rn 'resolve_impl_trait\|not supported yet' src/sema/collect_impls.cpp` finds nothing.

5. **Resolution** in [src/sema/resolve.cpp](src/sema/resolve.cpp): `push_type_params` (part 1) also sets each bound's `sym = lookup_trait_path(_module, bound)`, for functions, structs, impls and trait functions alike. `resolve_trait` ([resolve.cpp:100](src/sema/resolve.cpp#L100)) pushes a trait function's own parameters around its declaration, as `resolve_definitions` does. `resolve_type_args` (part 1) resolves the type arguments of `Tr::m<A>` but leaves their count to the checker, since the trait symbol is not the function. Check: `T id<T: Vec2>(T x)` reports `'Vec2' is not a trait`.

### Types and the checker

6. **Trait `Self` as a type parameter, and conformance** in [src/sema/types.h](src/sema/types.h), [src/sema/types.cpp](src/sema/types.cpp), [src/sema/check_type.cpp](src/sema/check_type.cpp) and [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
   - Remove `TypeTable::trait_self` and `_trait_selves`. Drop the `placeholder` and `target` parameters from `trait_types_match` ([types.cpp:104](src/sema/types.cpp#L104)), its two helpers, and the Tag case's placeholder test. `matches_trait_type` takes two types; `results_match` and plan A's `same_signature` call the two-parameter form.
   - `lower_named` ([check_type.cpp:73](src/sema/check_type.cpp#L73)): the `Trait` case returns `_types.type_param(path.sym->trait_def->self_param)`.
   - `check_trait_function` ([check_impl.cpp:138](src/sema/check_impl.cpp#L138)), after its static-ness test: different own parameter counts, or `!same_bounds(declared.type_params, defined.type_params)`, report T1. Otherwise `same_signature(declared, defined, Substitution{{&impl.trait->trait_def->self_param, impl_target_type(impl)}})` (A) replaces the placeholder comparison; false reports today's "does not match trait" error.
   - `same_bounds`: the same size, and at each position the same set of bound symbols.

   Check: `make`; `make test` passes the existing trait tests unchanged, since `describe_type` prints the `Param` as `Self`.

7. **Declarations** in [src/sema/check_internal.h](src/sema/check_internal.h) and [src/sema/check_impl.cpp](src/sema/check_impl.cpp): the `MemberLookup` fields and `Bound` outcome, `is_lvalue`, and the new `Checker` members of Public API. Move `names_variable` and `is_lvalue` ([check_impl.cpp:15](src/sema/check_impl.cpp#L15), [:26](src/sema/check_impl.cpp#L26)) out of the anonymous namespace. Check: `make` compiles.

8. **Satisfaction and bound lookup** in [src/sema/check_type.cpp](src/sema/check_type.cpp):
   - `satisfies` and `check_bounds` as Internal Structure describes.
   - In part 1's generic-struct branch of `lower_named`, after `type_arguments`, call `check_bounds` unless the path is `Self`.
   - `bound_member(member, target)`: with no bounds on `target->param`, report part 1's K1 for `'.m'` and return Incomplete. Otherwise look the name up with `find_trait_function` in each bound's `trait_def`. None reports B3, and two or more report B5, naming the traits; both return Incomplete. One returns `Bound` with `trait`, `declared` and `bound_type = target`.

   Check: `make`.

9. **Expressions** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp):
   - `binary_type` ([check_expr.cpp:256](src/sema/check_expr.cpp#L256)): the dispatch of Internal Structure, before part 1's `reject_type_parameter`.
   - `find_member` ([check_expr.cpp:419](src/sema/check_expr.cpp#L419)): a `Param` target returns `bound_member(member->member, target)` in place of part 1's K1.
   - `member_type` ([check_expr.cpp:558](src/sema/check_expr.cpp#L558)): a `Bound` outcome reports "'m' is a method of trait 'Tr'; call it, as in 'x.m()' (spec 3.4)".
   - `generic_function_type` (part 1, A) calls `check_bounds` for the impl's parameters with the `head_type_arg_types`, then for the function's own with the `type_arg_types`.

   Check: `make`.

10. **Impls and calls** in [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
    - `check_impls` ([check_impl.cpp:72](src/sema/check_impl.cpp#L72)): when `impl_target_type(impl)` is an instance, call `check_bounds` with the struct's `type_params()` and the instance's `type_args`, at the impl head.
    - Extract plan A's generic part of `method_call_type` into `generic_call_type(call, written, function, receiver, type)`. It lowers `written`'s own arguments with M1 and M2, and calls `check_bounds` for the impl's parameters with `receiver`'s arguments, then for the own ones. Then it substitutes, sets `call->receiver_type` for a generic impl, and returns the type, all before part 1's `check_argument_conversions`. `method_call_type` calls it with `member->name`.
    - `trait_call_type` ([check_impl.cpp:219](src/sema/check_impl.cpp#L219)) finds the impl with `find_type_trait_impl` (A). For a generic function it calls `generic_call_type` with `callee->name` and the pointee as receiver.
    - `member_call_type` ([check_impl.cpp:164](src/sema/check_impl.cpp#L164)) sends a `Bound` outcome to `bound_method_call_type`.
    - `bound_method_call_type(call, found)`: `->` reports the error `method_call_type` reports; an operator trait reports B4; a static function reports B6; each returns unknown. Otherwise lower the own arguments of `member->name` (M1, M2) and `check_bounds(found.declared->type_params, them)`. Substitute `decl_type(found.declared)` with `Self` → `without_quals(found.bound_type)` and each own parameter → its argument. Then set `member->sem`, `call->bound_trait = found.trait`, `call->receiver_type = without_quals(found.bound_type)` and `call->receiver = receiver_kind(member)`. Call part 1's `check_argument_conversions(type, call->args, 1)` and return the result type.

    Check: `make`; `tests/diagnostics/generic_bounds` (step 17) passes once written.

11. **Must-use** in [src/sema/check.cpp](src/sema/check.cpp): `warn_unused_result` ([check.cpp:242](src/sema/check.cpp#L242)) also warns for a call with `bound_trait` whose type is not `void`. Check: `make`; `a.print();` with an `int print()` bound method warns.

### Backend

12. **Instances** in [src/backend/instances.h](src/backend/instances.h) and [src/backend/instances.cpp](src/backend/instances.cpp): `bound_callee` as Internal Structure describes. Check: `make` compiles.

13. **Printer** in [src/backend/c_printer.cpp](src/backend/c_printer.cpp):
    - `call_text` ([c_printer.cpp:179](src/backend/c_printer.cpp#L179)): with `bound_trait`, the callee is `bound_callee(receiver_type, *bound_trait, member name, call->lhs->name.type_arg_types)`.
    - `receiver_text` ([c_printer.cpp:142](src/backend/c_printer.cpp#L142)): a call with `bound_trait` has a receiver, as a call with `method` does.
    - `expr_text`'s `Binary` case ([c_printer.cpp:454](src/backend/c_printer.cpp#L454)): with `bound_trait` set, the operator text of Internal Structure.

    Check: `make`.

14. **Includes** in [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_module_source` ([emit_c.cpp:611](src/backend/emit_c.cpp#L611)) and `emit_module_header` ([emit_c.cpp:500](src/backend/emit_c.cpp#L500)) write the headers of `impl_modules()` (A) also when there are no copies, since ordinary code and inline copies call impl functions through operators. Check: `make`.

15. **`std::ops`**: new [lib/std/ops.cove](lib/std/ops.cove) with the six traits of Public API and a comment pointing at spec 8.8. Check: `make`; `make test` passes every existing test, part 1's and plan A's.

### Tests and documents

16. **Run test** `tests/run/generic_bounds/` with `main.cove`, `box.cove`, `geo.cove`, `show.cove` and `expected.txt`, as [Run test](#run-test-testsrungeneric_bounds) describes. Check: `make test` passes it under `-pedantic-errors -Werror`.

17. **Diagnostics and error tests**: `tests/diagnostics/generic_bounds/` and `tests/errors/generic_bound_not_trait`, as [Errors](#errors) describes. Check: `make test`.

18. **Project test** `tests/project/test_generic_bounds.sh`, as [Verification](#verification) describes. Check: `make test`.

19. **Spec** [docs/spec.md](docs/spec.md) as [Documentation Impact](#documentation-impact) lists. Check: every `(spec 8.7)` and `(spec 8.8)` in `src/` names the right section.

20. **Tour, CLAUDE.md, NOTES.md, std reference**, and the documentation-set layout if it has landed, as [Documentation Impact](#documentation-impact) lists. Check: the tour's new examples are the code of `tests/run/generic_bounds/`.

21. **Budget check**: `git diff --shortstat <plan A merge> -- src/` within the limits of the Overview.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `lib/std/ops.cove` |
| Create | `tests/run/generic_bounds/{main.cove,box.cove,geo.cove,show.cove,expected.txt}` |
| Create | `tests/diagnostics/generic_bounds/{main.cove,expected.txt}` |
| Create | `tests/errors/generic_bound_not_trait/{main.cove,expect}` |
| Create | `tests/project/test_generic_bounds.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `lib/std/README.md`, or `docs/std/README.md` and new `docs/std/ops.md` after plans/documentation-set.md |
| Modify | `docs/rationale.md`, `docs/from-c.md`, `README.md` (only after plans/documentation-set.md) |

---

## Expected Behaviour

All of this is testable with `make test`; none needs manual verification.

### Which types satisfy a bound

`Point` has `impl ops::Ord for Point` and `impl Show for Point`. `Vec2` has no impls, and `enum Color` is an enum. `Stack<T>` has `impl<T: ops::Eq> ops::Eq for Stack<T>`, and `T` is a parameter bounded by `ops::Ord`.

| Type argument | `ops::Eq` | `ops::Ord` | `ops::Add` | `Show` |
|---|---|---|---|---|
| `int`, `const int` | yes | yes | yes | B2 (plan C adds impls on `int`) |
| `double` | yes | yes | yes | B2 |
| `enum Color` | yes | yes | B2 | B2 |
| `const char *` | yes | yes | B2 | B2 |
| `int (*)(int)` | yes | B2 | B2 | B2 |
| `Point` | B2 | yes (impl) | B2 | yes (impl) |
| `Vec2` | B2 | B2 | B2 | B2 |
| `Stack<int>` | yes (generic impl; `int: Eq`) | B2 | B2 | B2 |
| `Stack<Vec2>` | B2 (`Vec2` is not `Eq`) | B2 | B2 | B2 |
| `T` | B2 | yes (its bound) | B2 | B2 |

Satisfaction through an instance's own impl follows the table in [Satisfaction](#satisfaction-checkersatisfies).

### Where B2 is reported

With `struct Sorted<T: ops::Ord>` and `impl<T: ops::Ord> Stack<T> { T largest() { … } }`:

| Source | Result |
|---|---|
| `Sorted<int> a;`, `Sorted<Point> b;` | accepted |
| `Sorted<Vec2> c;` | B2 at `Sorted` |
| `void f<T>(Sorted<T> *p)` | B2 at `Sorted`: `T` has no bound `Ord` |
| `void f<T: ops::Ord>(Sorted<T> *p)` | accepted |
| `impl<T> Sorted<T> { … }` | B2 once, at the impl head; `Self` and `self` inside report nothing more |
| `s.largest()` on a `Stack<Vec2>` | B2 at `largest`, for `'Stack::largest'` |

### A generic body may do with a bounded `T`

With `T: ops::Ord + show::Show + Mapper`, `T a, b` and `const T *p`; part 1's table holds for everything not listed.

| Expression | Result |
|---|---|
| `a < b`, `a >= b`, `*p < a` | allowed; type `int` |
| `a == b` | O1: needs `Eq` |
| `a + b`, `a - b` | O1: needs `Add`, `Sub` |
| `a < 1`, `a < p` | O2 |
| `a.show()`, `p.show()`, `max<T>(a, b).show()` | allowed; `p` is passed as `self`, the call result through a temporary |
| `a.apply<double>(half)` | allowed; type `double` |
| `a.apply(half)`, `a.apply<int, int>(half)` | M1 (A) |
| `a.compare(&b)` | B4 |
| `a.print()` (no bound declares `print`) | B3 |
| `a += b`, `-a`, `a % b`, `a && b`, `!a` | part 1's K1, unchanged |

### Trait functions with type parameters

`trait Mapper { U apply<U>(U (*f)(int)); }` and `trait Picker { U pick<U: ops::Ord>(U a, U b); }`:

| Impl | Result |
|---|---|
| `impl Mapper for Point { V apply<V>(V (*f)(int)) { … } }` | conforms: `V` reads as `U` |
| `impl Mapper for Point { double apply(double (*f)(int)) { … } }` | T1 |
| `impl Picker for Point { U pick<U>(U a, U b) { … } }` | T1: the bound `Ord` is missing |
| `impl Picker for Point { U pick<U: ops::Ord + ops::Eq>(U a, U b) { … } }` | T1 |

`p.apply<double>(half)` and `Mapper::apply<double>(&p, half)` both call the copy `geo__Point__geo__Mapper__apply__double`.

### Operators in copies and in ordinary code

`max` is `T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }` in module `box`. `Point` is in module `geo`, with `impl ops::Ord for Point`, `impl ops::Eq for Point` and `impl ops::Add for Point`.

| Source | `int` | `Point` |
|---|---|---|
| copy of `max`: `return a < b ? b : a;` | `return a < b ? b : a;` | `return (geo__Point__std__ops__Ord__compare(&a, &b) < 0) ? b : a;` |
| copy, `T: ops::Eq`, `const T *x, *y`: `return *x != *y;` | `return *x != *y;` | `return !geo__Point__std__ops__Eq__equals((struct geo__Point[1]){ *x }, &*y);` |
| copy, `T: ops::Add`: `return a + b + c;` | `return a + b + c;` | `return geo__Point__std__ops__Add__add((struct geo__Point[1]){ geo__Point__std__ops__Add__add(&a, &b) }, &c);` |
| copy of `max`, with `compare` defined `inline` | `return a < b ? b : a;` | `return (geo__Point__std__ops__Ord__compare__inline__(&a, &b) < 0) ? b : a;` |
| ordinary code: `bool lt = p < q;` | — | `bool lt = (geo__Point__std__ops__Ord__compare(&p, &q) < 0);` |
| ordinary code: `Point r = p + q;` | — | `struct geo__Point r = geo__Point__std__ops__Add__add(&p, &q);` |
| ordinary code, `Stack<int> s, t`: `s == t` | — | `box__Stack__std__ops__Eq__equals__int(&s, &t)` |
| ordinary code: `v < w` with `Vec2 v, w` | — | O3 |
| ordinary code: `p < 3` | — | left to the C compiler, as today |

### Run test (`tests/run/generic_bounds`)

The modules:

- `geo.cove` imports `std::ops` and defines `struct Point { int x; int y; }`, `impl ops::Ord for Point` (by `x`, then `y`), `impl ops::Add for Point`, `trait Mapper { U apply<U>(U (*f)(int)); }` and `impl Mapper for Point`, which returns `f(self.x)`.
- `show.cove` imports `stdio.h` and `geo`, and defines `trait Show { void show(); }` and `impl Show for geo::Point` (prints `(x, y)`).
- `box.cove` imports `std::ops`, `show`, `stdio.h` and `stddef.h`.
  - Generic functions: `max<T: ops::Ord>`, `sum<T: ops::Add>(const T *items, size_t n, T start)`, `index_of<T: ops::Eq>(const T *items, size_t n, T x)` and `show_twice<T: show::Show>(T x)`.
  - `struct Stack<T> { T items[8]; size_t count; }` with `impl<T> Stack<T>` (`new`, `of`, `push`, `pop`) and `impl<T: ops::Ord> Stack<T>`, which has `T largest()`.
  - `impl<T: ops::Eq> ops::Eq for Stack<T>`, which compares the counts and then each item with `!=`.
  - `impl<T: show::Show> show::Show for Stack<T>`, which prints `[`, each item, `]`, and `impl show::Show for Stack<int>`, which prints `<n ints>`.
  - `struct Sorted<T: ops::Ord> { T items[8]; size_t count; }` with `impl<T: ops::Ord> Sorted<T>`, which has `void insert(T x)` (keeps the items in order with `<`) and `T first()`.
- `main.cove` imports `box { Stack, Sorted }`, `geo`, `stdio.h` and `stddef.h`, and defines `double half(int x)`.

| # | Case | Prints |
|---|---|---|
| 1 | `box::max<int>(3, 5)` | `5` |
| 2 | `box::max<double>(2.5, 1.5)` with `%.1f` | `2.5` |
| 3 | `box::max<geo::Point>(p, q)` with `p = {3, 4}`, `q = {1, 9}`, both fields | `3 4` |
| 4 | `box::sum<int>` of `{1, 2, 3, 4}` from `0` | `10` |
| 5 | `box::sum<geo::Point>` of `{{1, 2}, {3, 4}}` from `{0, 0}` | `4 6` |
| 6 | `box::index_of<const char *>(names, 3, names[1])` | `1` |
| 7 | `box::show_twice<geo::Point>(q)` | `(1, 9)(1, 9)` |
| 8 | `Stack<int> s = Stack<int>::new();`, push `4`, `9`, `2`, then `s.largest()` | `9` |
| 9 | `Stack<geo::Point> sp = Stack<geo::Point>::of(q);`, `Stack<geo::Point> *ps = &sp;`, `ps.push(p)`, then `ps.largest().x` | `3` |
| 10 | `Sorted<int> z = {};`, insert `5`, `1`, `3`, then `z.first()` | `1` |
| 11 | `p < q`, `q < p`, then `geo::Point r = p + q;` and its fields | `0 1 4 13` |
| 12 | `Stack<int> a = Stack<int>::of(1);`, `Stack<int> b = Stack<int>::of(1);`, `a == b`; then `b.push(2)` and `a != b` | `1 1` |
| 13 | `box::index_of<Stack<int>>(stacks, 2, b)` with `stacks = {a, b}` | `1` |
| 14 | `box::show_twice<Stack<geo::Point>>(Stack<geo::Point>::of(q))` (the generic impl) | `[(1, 9)][(1, 9)]` |
| 15 | `box::show_twice<Stack<int>>(b)` (the instance's own impl) | `<2 ints><2 ints>` |
| 16 | `p.apply<double>(half)`, then `geo::Mapper::apply<double>(&p, half)` with `%.1f` | `1.5 1.5` |

### Errors

| ID | Where | Message (test text in bold) |
|---|---|---|
| B2 | checker | **'struct Vec2' does not satisfy the bound 'Ord' of type parameter 'T' of 'max' (spec 8.7)** |
| B3 | checker | **'T' has no method 'missing': no bound of type parameter 'T' declares it (spec 8.7)** |
| B4 | checker | **'compare' of trait 'Ord' is reached through its operator, as in 'a < b' (spec 8.8)** |
| B5 | checker | **'show' is declared by more than one bound of type parameter 'T' (Show, Print) (spec 8.7)** |
| B6 | checker | **'zero' is a static function of trait 'Print'; a generic body cannot call a bound's static functions yet (spec 8.7)** |
| O1 | checker | **'==' on type parameter 'T' needs the bound 'Eq' from std::ops, as in '<T: ops::Eq>' (spec 8.8)** |
| O2 | checker | **both operands of '<' must have type 'T' (spec 8.8)** |
| O3 | checker | **'<' on 'struct Vec2' needs an impl of 'Ord' from std::ops that applies to it (spec 8.8)** |
| T1 | checker | **'pick' does not match trait 'Picker': its type parameters or their bounds differ (spec 3.3, 8.7)** |
| — | resolution | **'Vec2' is not a trait** (the existing `lookup_trait` message, for a bound) |

Plan A's G2 and P8 are gone. Part 1's K1 stays for operators outside the table and for `.m` on an unbounded `T`.

Test programs:

- `tests/errors/generic_bound_not_trait`: `struct Vec2 { float x; }` and `T id<T: Vec2>(T x) { return x; }` → `'Vec2' is not a trait`.
- `tests/diagnostics/generic_bounds` uses `Vec2`, `trait Show { void show(); }`, `trait Print { void show(); int print(); static Self zero(); }`, `trait Picker { U pick<U: ops::Ord>(U a, U b); }`, `max<T: ops::Ord>`, `struct Sorted<T: ops::Ord>`, `struct Stack<T>`, `impl<T: ops::Ord> Stack<T> { T largest() { … } }` and `impl<T: ops::Eq> ops::Eq for Stack<T> { … }`.
  - `impl Picker for Vec2 { U pick<U>(U a, U b) { return a; } }` → T1.
  - In `void body<T: ops::Ord + Show + Print>(T a, T b, const T *p)`, the allowed `bool lt = *p < a;` reports nothing. Then one line each: `a == b` → O1; `a + b` → O1 (`Add`); `a < 1` → O2; `a.compare(&b);` → B4; `a.show();` → B5; `a.missing();` → B3; `a.zero();` → B6; `a.print();` → the unused-result warning.
  - `void loose<T>(Sorted<T> *s)` → B2, and `impl<T> Sorted<T> { int one() { return 1; } }` → B2, reported once.
  - In `main`: `max<Vec2>(v, v)` → B2; `Sorted<Vec2> z;` → B2; `s.largest()` on a `Stack<Vec2>` → B2; `v < w` → O3; `x == y` on two `Stack<Vec2>` → O3.

---

## Verification

- `make` builds with clang-tidy as an error gate, after steps 7, 11 and 15.
- `make test`: every existing test, part 1's and plan A's still pass, plus the four new ones: one run, one diagnostics, one error and one project test. The run test's C compiles under `-pedantic-errors -Werror`.
- With gcc 13 and clang 18: `cove run tests/run/generic_bounds/main.cove --cc gcc` and `--cc clang`, each with `--cflag -pedantic-errors --cflag -Werror`, print `expected.txt`.
- `tests/project/test_generic_bounds.sh` writes `box` (with `max`), `geo` (with `inline int compare` and `impl ops::Add`) and `main`. `main` uses `box::max<int>` and `box::max<geo::Point>` and writes `p < q` and `p + q`. The test runs `prints … "$COVE" run` and checks with `grep -q`. Adjust spacing to what the printer prints, keeping the names. It looks for:
  - `return a < b ? b : a;` in `build/debug/c/main.c` (the `int` copy);
  - `geo__Point__std__ops__Ord__compare__inline__(&a, &b) < 0` and `geo__Point__std__ops__Ord__compare__inline__(&p, &q) < 0` in `main.c`;
  - `geo__Point__std__ops__Add__add(&p, &q)` in `main.c`;
  - no `build/debug/c/std__ops.c`.
- Budget: `git diff --shortstat <plan A merge> -- src/` within 465 insertions and 425 net.

---

## Documentation Impact

Section numbers are those after part 1 and plan A: generics are section 8 (8.1 to 8.6), open questions section 9.

- **[docs/spec.md](docs/spec.md):**
  - Section 1: the generics item names trait bounds and operator traits.
  - 3.3: "v0 has no default method bodies, trait objects or generic bounds" loses "generic bounds" and points at 8.7. A trait function may have type parameters; an impl's must match in number and bounds (8.7).
  - 3.4: a sentence pointing at 8.8 for operators on structs.
  - 8 (intro): the "not part of Cove yet" list drops trait bounds, trait impls for every instance and type parameters on trait functions.
  - 8.2: a struct's type parameters may have bounds (8.7).
  - 8.4: the allowed/rejected table points at 8.7 and 8.8 for what bounds add.
  - 8.6: trait impls for every instance (`impl<T: B> Tr for S<T>`), conformance with `Self` as `S<T>`, one per trait, the orphan rule on the generic's module; an instance's own trait impl wins (defaults 2 and 3).
  - New **8.7, Bounds**:
    - Syntax and placement on functions, structs, impls and trait functions.
    - Satisfaction: a type parameter's own bounds, an impl anywhere in the program (the instance's own, else the generic trait impl when its bounds hold), or an operator trait as C. The satisfaction tables.
    - The table of where bounds are checked, and that a bound on a struct is repeated by whatever names it with a type parameter.
    - Calling a bound's methods: one bound must declare the name; own type arguments as for methods (8.6); `->` keeps its C meaning; no static functions.
    - The copy calls the impl function directly, or its inline copy or copy.
    - Conformance of trait functions with type parameters (the T1 table).
  - New **8.8, Operator traits**:
    - `std::ops`'s six traits, the operator table, and which types satisfy them with no impl. A built-in's copy keeps C's operator.
    - Operators on structs, in generic bodies and in ordinary code, need both operands of one struct type and an impl anywhere in the program.
    - The lowering with its receivers (the table of operators), and why each form has the C23 meaning: the call converts nothing, and `compare(…) < 0` is an `int` as `<` is.
    - A body reaches the traits' methods only through operators. Result types.
  - 9: "Trait extensions" drops "generic bounds". No open question is added for operators, which are specified.
- **[docs/tour.md](docs/tour.md):** part 1's §8 "Generics" gets a subsection "Bounds and operators": `max<T: ops::Ord>` with `int` and `Point`, `impl ops::Ord for Point` and `p < q` in ordinary code, `impl<T: ops::Eq> ops::Eq for Stack<T>`, with the code of `tests/run/generic_bounds/`. It loses part 1's note that bounds come later. A cheat-sheet row maps `qsort`'s `int (*)(const void *, const void *)` to `T: ops::Ord`.
- **[CLAUDE.md](CLAUDE.md):**
  - Architecture item 2: bounds in type parameter lists; type parameters on trait functions.
  - Item 3: bounds resolved by `lookup_trait_path`; trait impls on generic structs.
  - Item 4: a trait's `Self` as `TraitDecl::self_param`; conformance through `same_signature` and `same_bounds`; `check_bounds` and where it runs; `MemberLookup::Bound`; operators in `bounded_operator_type` and `struct_operator_type`; `Expr::bound_trait`; `generic_call_type`.
  - Item 5: bound calls and operators resolved while printing through `Instances::bound_callee`; `impl_modules` in the includes.
  - A "Decisions already made" bullet with the user's decisions and the accepted defaults.
  - Known gaps (below).
- **[NOTES.md](NOTES.md):** the status paragraph; a feature-table row; "What is left" drops plan B; the spec section 9 list drops generic bounds.
- **Standard library reference:** before plans/documentation-set.md, a `std::ops` entry in [lib/std/README.md](lib/std/README.md): the six traits, which types satisfy them with no impl, and a struct's impl in its own module. After it, a new `docs/std/ops.md` with that content and a row in `docs/std/README.md`.
- **After plans/documentation-set.md** also:
  - Part 1's `## Generics` section in `docs/rationale.md` gains a paragraph and a Cove/C pair for `max<Point>`, showing the copy's `compare` call. Its "Not chosen" gains "C++'s per-copy checking".
  - `docs/from-c.md` "C patterns and their Cove form" gains the `qsort` comparator row in place of the tour's cheat-sheet row.
  - The README's generics bullet names bounds and operators.
- **Known gaps** to add to CLAUDE.md:
  - A C struct cannot implement an operator trait, since the orphan rule puts its impl in `std::ops` (spec 3.7); plan C lifts this.
  - A bound's method called on a `const` receiver passes a `const` pointer as `self`, which the C compiler reports (spec 9, const self).
  - An `[[inline]]` statement does not count a bound call or a struct operator as a Cove call.

---

## Potential Challenges

- **The trait `Self` change touches conformance.** Run the existing trait and C-struct impl tests right after step 6. Their messages must not change, since `describe_type` prints a `Param` by its name, `Self`.
- **`same_type` on `Param`.** `bounded_operator_type` relies on part 1's `same_type` comparing `param`. Check it ignores top-level qualifiers, so `*p < a` with `const T *p` passes.
- **Bounds before substitution.** In `generic_call_type`, check bounds on the unsubstituted arguments; substitution comes after, then part 1's conversion checks.
- **A generic trait impl's conformance.** `impl_target_type` (A) gives `Stack<T>` from the impl's own parameters, the same `TagInfo` the impl's `Self` lowers to. Check that `instance_tag` returns one tag for one generic and list of `type_param` types.
- **Own and generic impls must agree everywhere.** Satisfaction, `find_operator_impl`, `bound_callee` and plan A's hiding all try an instance's own impl first. Use `find_type_trait_impl` (A) rather than `find_trait_impl` on `tag->sym`.
- **Includes without copies.** A module whose ordinary code writes `p < q` has no copies but calls `geo`'s function. Step 14 must write the `impl_modules` includes in that case too.

---

## Critical Files

- [plans/generics.md](plans/generics.md) and [plans/generic-impls.md](plans/generic-impls.md): `Instances`, `type_arguments`, `reject_type_parameter`, `impl_target_type`, `same_signature`, `find_type_trait_impl`, `method_copy_name`, `receiver_type`.
- [src/sema/impls.h](src/sema/impls.h), [src/sema/impls.cpp](src/sema/impls.cpp): `ImplTable`, `find_trait_impl`, `find_trait_function`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `is_lvalue`, `receiver_kind`, `check_impls`, `check_trait_function`, `member_call_type`, `trait_call_type`; the precedent for receivers.
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `binary_type`, `find_member`, `member_type`.
- [src/sema/check_type.cpp](src/sema/check_type.cpp): `lower_named`.
- [src/sema/types.cpp](src/sema/types.cpp): `trait_types_match`, `trait_self`, `matches_trait_type`.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `receiver_text`, `call_text`, `expr_text`.
- [docs/spec.md](docs/spec.md) sections 3.3 to 3.7.

---

## Non-Goals

- **Impls on built-in and pointer types,** so `int` can satisfy `Show`, and trait impls for C structs outside the trait's module: plan C.
- **Static functions of a bound** (`T::zero()`): rejected (B6); a generic body takes a starting value as an argument instead.
- **`Tr::m(p)` with `p` a `T *`,** and calling an operator trait's methods by name in a generic body: rejected (B4).
- **`%`, compound assignment, unary minus and the bitwise operators** on a bounded `T` or on structs: no operator trait yet; part 1's K1 stays.
- **Implied bounds**, where an impl or function would inherit a struct's bounds: default 1 repeats them instead.

---

## Addendum: Size estimate

Code lines (no comments or blank lines), then the total with this repo's doc comments and blank lines.

| File | Code | Total | What |
|---|---|---|---|
| `src/parse/ast.h` | 4 | 10 | bounds, trait `Self`, two `Expr` fields |
| `src/parse/parse_decl.cpp` | 4 | 6 | bounds, trait `Self`; P8 removed |
| `src/sema/impls.h`, `impls.cpp` | 36 | 58 | operator table, intrinsic rule, `find_operator_impl` |
| `src/sema/lookup.h`, `lookup.cpp`, `collect_impls.cpp` | −5 | −7 | `lookup_trait_path` moved; G2 removed |
| `src/sema/resolve.cpp` | 4 | 6 | bounds, trait function parameters, `Tr::m<A>` |
| `src/sema/types.h`, `types.cpp` | −4 | −6 | trait `Self` as a parameter, simpler matching |
| `src/sema/check_internal.h` | 10 | 18 | `MemberLookup` fields, declarations |
| `src/sema/check_type.cpp` | 52 | 80 | `satisfies`, `check_bounds`, `same_bounds`, `bound_member`, lowering |
| `src/sema/check_expr.cpp` | 47 | 72 | operators in generic and ordinary code, `find_member`, `member_type`, bound checks |
| `src/sema/check_impl.cpp` | 58 | 86 | conformance, impl heads, `generic_call_type`, `Tr::m<A>`, bound calls |
| `src/sema/check.cpp` | 2 | 2 | must-use |
| `src/backend/instances.h`, `instances.cpp` | 18 | 28 | `bound_callee` |
| `src/backend/c_printer.cpp` | 19 | 28 | callee, receiver, operator text |
| `src/backend/emit_c.cpp` | 2 | 3 | includes without copies |
| **Total** | **~250** | **~385** | |

The deletions (G2, P8, the placeholder matching, the moved helper) are about 35 lines, so insertions come to about 420.

---

## Notes

[^repeat]: Rust's way needs no new mechanism: bounds are checked wherever type arguments are given, and a type parameter satisfies only its own bounds. Inheriting the struct's bounds would need each impl parameter linked to the struct's, and every reader of bounds (`satisfies`, `bound_member`, `bounded_operator_type`) would have to follow the link. Checking the impl head once, and skipping `Self`, keeps a forgotten bound from being reported at every `Self` in the impl.

[^trait-self]: The placeholder tag makes `Self` a struct to every helper, which is why conformance threads the placeholder and target parameters through `trait_types_match` and its two helpers. A bound call needs the trait function's type with `Self` replaced by `T`, which is a substitution, and part 1's `substitute` already replaces a `Param`. Keeping the tag would need a second substitution routine for tags. As a `Param`, `Self` is also "not a record, not arithmetic" to every helper, which suits a type that could be anything. Plan A's `same_signature` already maps an impl's own type parameters onto the expected ones, so trait functions with type parameters cost only `same_bounds`.

[^print-time]: The checker cannot name the impl function: in a generic body it does not know `T`. Part 1 already finds copies while printing, and the substitution that names a copy is the one that picks the impl, so the lookup costs one call. Recording a per-copy table in sema would need the instantiation pass part 1 chose not to build.

[^std-ops]: The alternative is traits built into the language, visible everywhere with no import. That needs declarations the compiler makes without source, symbols with no module, and a rule for a user trait of the same name. A module in `std` is ordinary Cove source and costs nothing to a program that does not import it. No user module can be called `std::ops` (spec 2.6), so recognising `std::ops::Ord` by module and name is safe.

---

## Implementation Notes

- **Size budget (user decision, 2026-11-21).** The complete implementation, after the behaviour-preserving cuts (the `->` check once in `member_call_type`, a shared `trait_impls_of`, a shorter `hiding_function` and `satisfies_intrinsically`, `lookup_impl_function` gathering its trait impls without re-indenting its loop, `Instances::impl_function_name` shared by `copy_name` and `bound_callee`, a shorter temporary receiver), measured **637 inserted and 468 net** lines (`git diff --shortstat 72f2664 -- src/`: 18 files changed, 637 insertions, 169 deletions), against the plan's 465 and 425. The user raised the limits to that size, keeping the `T::Tr::f` fix. The overrun has two causes: plan A's notes deferred the trait half of instance lookup to this plan, which the estimate assumed already existed (`find_type_trait_impl` with its `own_or_generic_impl` helper, the generic's trait impls in `lookup_impl_function`, and `hiding_function` for trait functions, about 40 lines), and rewritten blocks count as insertions (`generic_method_type` became `generic_call_type`, `trait_call_type`'s lookup changed, and `resolve_impl_trait`'s move to `lookup_trait_path` counts 10 insertions).
- **Helpers the plan did not name.** `find_type_trait_impl` (plan A's notes named it but left it inline) and `own_or_generic_impl`, which `find_operator_impl` shares; `trait_impls_of`; `Checker::own_type_arguments`, the M1/M2 count check split out of plan A's `generic_method_type` so that bound calls reuse it; `Checker::check_function_bounds`, which checks a generic function's impl parameters and then its own, as `bind_function_type_args` binds them; `Instances::impl_function_name`. `operator_trait_name` became `find_operator_trait`, which returns the trait's first row, so B4 can name its operator.
- **`generic_call_type` takes the written arguments' location and the receiver type** (`call, written, loc, function, receiver`) rather than the plan's `type`: it reads the function's declared type itself, and `method_call_type` passes the owner instance's type.
- **The operator checks live in `check_impl.cpp`,** not `check_expr.cpp`: `bounded_operator_type`, `struct_operator_type` and `record_operator` record impl calls, beside method calls, so `is_lvalue` and `names_variable` stay in that file's anonymous namespace and `is_lvalue` is not declared in `check_internal.h`.
- **`bound_member` is reached only for a `T` with bounds,** and `find_member` keeps part 1's K1 for an unbounded `T`; `bound_member` takes no K1 path. `->` on a method or a bound's method is reported once, in `member_call_type`, before either call path.
- **Unbounded table operators report O1, not K1.** `a + b`, `a < b` and `a == b` on a `T` with no bound now give "'+' on type parameter 'T' needs the bound 'Add' from std::ops …", as the plan's Errors section implies (K1 stays only for operators outside the table); `tests/diagnostics/generics_bodies/expected.txt` has the three new lines.
- **`TypeTable::substitute` substitutes return type lists.** With `Self` a type parameter, traits returning `(Self, Self)` failed conformance in the existing multiple-return tests, since part 1's `substitute` left `SemType::results` alone.
- **`T::Tr::f` finds a static function of the generic's trait impl** for an instance with no impl of that trait (`resolve_trait_function_of_type`'s `generic`), so every form of call reaches a trait impl for every instance.
- **A struct's bounds are checked once per name:** `lower_named` checks them only on the lowering that fills `type_arg_types`, since a declaration's type may be lowered more than once (`Sorted<Vec2> z;` reported B2 twice).
- **Step 14 needed no change to `emit_c.cpp`.** `emit_generic_copies` already adds `impl_modules()` to the includes it returns, which a `.c` file always writes and a header writes whenever it holds copies, the only header code that can call an impl function through an operator or a bound.
- **G2's and P8's tests:** `tests/errors/generic_trait_function_params` is gone, and G2's line left `tests/diagnostics/generic_impls/expected.txt`, whose source line is now a valid trait impl for every instance.
- **Audit round 1 fixes.**
  - *An operand is passed by address only where its address converts to the impl function's parameter:* the left operand only when the object it designates has no qualifiers, the right one only when it has at most `const`, counting the qualifiers of every object it is a member of (C23 6.5.2.3) and, in a copy, those its type arguments bring. `record_operator` read only the operand's own `const`, so `h.p < q` with `const Holder h`, and `a < b` in the copy `max<const Point>`, printed `&h.p` and `&a` and failed to compile. The checker now walks the operand (`object_quals` in `check_impl.cpp`: a `.` member adds its object's qualifiers, `->` and auto-deref the pointee's), and the printer copies an operand whose substituted type has a qualifier its side does not allow (`operand_text`, through `Instances::substituted`). A temporary copy is modifiable, so `Instances::spelled_type` spells it without top-level qualifiers, which its other reader, a method's temporary receiver, also wants. The run test covers `box::max<const geo::Point>`, `h.p < q` and `hp.p < q`.
  - *Tests for the paths the round 1 review found untested,* each printing correct C already: a bound's method through a `T *` and on a call's result, with its own type arguments (`show_both`, `apply_to`), `a + b + c` (`sum3`), a trait impl for every instance reached by a member call, by `Tr::m(p)`, by `S<A>::Tr::f()` and, through hiding, from inside a generic impl's copy (`trait Size` with `Stack<char>`'s own impl), B2 at the head of an impl on one instance, and M1 on bound calls.
- **Audit round 2 fix.** *An array element has the qualifiers of the array it is in* (C23 6.7.4), so `object_quals` counts an `Index` or a unary `*` on an array operand like a `.` member, adding the array's object's qualifiers: `row.a[1] < p` with `const Row row`, and `s.items[0] < x` through a `const Stack<T> *s` in a generic body, printed `&…` and failed to compile. A pointer operand keeps the pointee's qualifiers, which its type already holds. The run test covers both, and a `volatile` operand on each side.
- **Final size:** the audit fixes brought `src/` to **690 inserted and 517 net** lines (`git diff --shortstat 72f2664 -- src/`: 18 files changed, 690 insertions, 173 deletions), 53 inserted lines past the approved 637, all from the two rounds of operand fixes.
