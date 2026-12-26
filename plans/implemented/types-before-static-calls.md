# Types Before Static Calls — Implementation Plan

## Overview

`T::f()` calls a static function of the type `T` names. Name resolution finds that function, so it must read `T` before the type checker runs. Today it reads `T`, and the type arguments in `Box<L>::f()`, before their names are bound to declarations. Four small programs therefore call another type's function without a message, and `typedef list::List<int (*)(int)> Hooks; Hooks::make()` is an error.

This plan builds design B of [research/one-type-lowering.md](../research/one-type-lowering.md), in two code commits:

1. `T::f` reads its types after their names are bound, and sees a block's typedefs and type parameters ([src/sema/resolve.cpp:1083](../src/sema/resolve.cpp#L1083), [src/sema/lookup.cpp:212](../src/sema/lookup.cpp#L212)).
2. The two ways `lookup.cpp` follows a typedef become one, and an impl head that cannot be read says why ([src/sema/collect_impls.cpp:200](../src/sema/collect_impls.cpp#L200)).

**Size budget (hard), code lines of `src/`** (not blank, not comments; a changed line counts as one added and one removed):

| | Added, at most | Removed, about |
|---|---|---|
| Commit 1 | **165** | 85 |
| Commit 2 | **75** | 145 |
| Both | **240** | 230 |

The net growth is at most **25** code lines, and at most 60 with comments and blank lines. The study estimated +125 and −105, so +20 net. The net agrees; the gross is about twice as large.[^size] If a count passes its limit, stop and report.

---

## Architecture Decisions

### Decided by the user (2026-12-25)

1. Design B is built. Design C, one lowering of types for all stages, is not.
2. A block-scope typedef works before `::`. `B::f()` means the block's `B`.
3. `typeof` in an impl head, and `typeof(expression)` before `::`, stay errors, with an exact message that says so.
4. `impl MYINT`, with `MYINT` a header's macro that names a type, is an error of its own. It says that `MYINT` is a macro and points to a typedef.

Everything below is a plan choice.

### The rule that changes

Today `lookup.cpp` reads every type *by spelling*: it looks each name up at file scope again. That is right during collection, when nothing is bound, and wrong after binding. The new rule: **a name that resolution has bound is read by what it is bound to; only an unbound name is looked up.** `named_head_type` ([lookup.cpp:387](../src/sema/lookup.cpp#L387)) is the one place that reads a type's name in `lookup.cpp`, so the rule lives there.

These read types before the checker, and all go through it afterwards:

| Reader | Today | After |
|---|---|---|
| `qualifier_type`, `resolve.cpp:1180` | `typedef_head_type`, `struct_behind` | `bound_type` |
| `instance_type`, `resolve.cpp:1225` | `impl_head_type` for each argument | gone; part of `bound_type` |
| `note_hidden_by_module`, `resolve.cpp:700` | `struct_behind` | `qualifier_type` |
| `resolve_impl`, `resolve.cpp:233` | `struct_behind` | `impl.head` itself |
| `resolve_impl_path`, `resolve.cpp:1127` | `struct_behind` | the symbol's kind |
| `resolve_impl_struct`, `collect_impls.cpp:200` | five helpers | `impl_head_type` |
| `generic_impl_type`, `collect_impls.cpp:162` | `impl_head_type` | the same |
| `is_callable_variable`, `lookup.cpp:548` | `typedef_target`, `chain_end` | a loop of its own |
| the index, `index.cpp:1382` | `typedef_head_type` | the checker's type, `Decl::sem` |

### Binding happens once, in this order

1. `resolve_names` binds the file-scope typedefs of every module, then everything else. A typedef group is one with `STORAGE_TYPEDEF`. The loop is shaped as `lower_type_defaults` is ([src/sema/collect.cpp:793](../src/sema/collect.cpp#L793), the precedent): one pass over the modules per value of a flag.
2. `resolve_value_name` binds the type arguments before `::` first, before it looks for the function. `resolve_type_args` no longer does.

Each name must be bound exactly once. `bind_c_name` drops `m::` from the path, warns and records findings, so a second call would go wrong.

A typedef that names a function in `typeof` or an array length may still be read before another typedef is bound. An unbound name is then looked up at file scope, as today. Such a typedef is an error already (spec 7.4).

### A block's type wins before `::`, a module wins over it

What the first segment of `T::f` names, by the first row that applies:

| Order | `T` is | Result |
|---|---|---|
| 1 | a module bound in the file | the module (spec 2.5, unchanged) |
| 2 | a typedef of the innermost block that has a type of that name | its type |
| 2 | a type parameter | today's error, `'T' in 'T::f' is not a struct, trait or module` |
| 2 | a struct, union or enum defined in a block | an error: no impl can be on it |
| 3 | a C typedef, when no Cove declaration takes the name | its type (unchanged) |
| 4 | a declaration at file scope | as today |

A variable or parameter named `T` hides nothing here, as today: with `int P = 1;`, `P::make()` still calls the struct's function.

`Qualifier` ([src/parse/ast.h:96](../src/parse/ast.h#L96)) gets a field `LocalRef local`, so that the editor index records `B` in `B::f()` as a use of the block's typedef. Rename and `cove query refs` need that record.

### Before `::`, every type is read but `typeof(expression)`

Impl heads and type-parameter defaults refuse some types by decision (spec 8.2, 8.6). `T::f` has no reason to. `HeadRead` gets a flag `bound`, set only by `bound_type`, under which `head_type` also reads function pointers, arrays, `bitint(N)`, `atomic(T)`, `typeof(type)`, a macro's type and an undeclared tag.

A type argument that spec 8.3 forbids is not judged here. The checker reports it, as today.

### A type that cannot be read is an error that names the cause

When `T` cannot be read, the error is, at the name:

```text
'Y::f' cannot be resolved: the type before '::' takes typedef 'Y', which names 'typeof' of an expression, whose type Cove knows only after it has resolved names (spec 3.4)
```

The part after `the type before '::'` is `HeadProblem::why`. When `why` is empty the cause has been reported already, and nothing is added.

**One exception keeps working code working.** In `Box<typeof(x)>::make()`, the generic impl `impl<T> Box<T>` may define `make` for every instance. The call is then right without knowing the argument: where an impl on one instance hides that function, `copied_function` ([src/sema/impls.cpp:395](../src/sema/impls.cpp#L395)) already picks the hiding one later. So the error is given only where the generic's own impls do not answer:[^generic]

| Call, `x` an `int` | The generic's impls define | Result |
|---|---|---|
| `Box<typeof(x)>::make()` | an inherent `make` | the call, as today |
| `Box<typeof(x)>::Tr::make()` | `make` in an impl of `Tr` | the call, as today |
| `Box<typeof(x)>::make()` | `make` only in a trait's impl | the error; an instance may have an inherent `make`, which wins. Today this silently calls the trait's |
| `Box<typeof(x)>::only()` | no `only` | the error; today `'Box' has no static function named 'only'` |

### One reading of a typedef, in `lookup.cpp`

`plain_base`, `typedef_target`, `chain_end`, `struct_behind`, `c_struct_behind`, `c_typedef_struct` and `typedef_head_type` go. `resolve_impl_struct` reads a head's name once with `impl_head_type`, and a new `type_owner` picks the symbol from the type:

| The type | The symbol |
|---|---|
| a Cove struct, unqualified | the struct's own |
| a C struct, unqualified | `c_struct_symbol` |
| an instance, unqualified | `type_symbol` |
| a type `allowed_type` accepts | `type_symbol` |
| anything else, `const P` too | none: `'C' is not a struct; …`, as today |

A head that names a struct tag or a generic directly keeps its symbol without a reading.

### A head that cannot be read says why

`HeadProblem` gets `bool form`: true when the only cause is that heads do not take this kind of type, as for a function pointer. Those heads keep today's messages. For every other cause the error is `this impl's head <why>`, as `generic_impl_type` already writes it:

| Head | Error |
|---|---|
| `impl MYINT`, `impl MYINT *`, `impl Box<MYINT>` | `this impl's head names 'MYINT', a macro: name its type through a typedef instead, as in 'typedef MYINT Name;'` |
| `typedef typeof(P) Q; impl Q`, `impl typeof(P)`, `impl Box<typeof(P)>` | `this impl's head [takes typedef 'Q', which] names 'typeof', whose type Cove does not know yet where it reads impl heads and defaults; write the type itself` |
| `typedef Nope N; impl N` | `this impl's head takes typedef 'N', which names 'Nope', which is not a declared type` |
| `typedef m::Gone G; impl G` | nothing beyond the error at `m::Gone`, which is reported already |

The suffix stays `(spec 8.6)` for a head on one instance, and is `(spec 3)` for the others. A default with one of these causes gets the same clause after `the default of type parameter …`.

The typedef the macro's message names must work, so `typedef MYINT M; impl M { … }` becomes valid: inside a typedef a macro's type is read, directly in a head or default it is not. Collection finds the macro in `CDeclarations::macros`, with `CName::names_type`.

---

## Public API

`src/sema/lookup.h`:

```cpp
struct HeadProblem {
    Loc loc;
    std::string why;
    bool form = false;  // new: the type is only of a kind that neither a head nor a default takes
};

/**
 * The type `head` names, the part of a name before `::`, its type arguments included, once resolution has bound it
 * (spec 3.4): any type but `typeof` of an expression. Null with the cause in `problem`.
 */
const SemType *bound_type(const Module &module, const NamePath &head, TypeTable &types, HeadProblem &problem);

/** The macro a reference names whose expansion is a type, where no Cove declaration takes the name; else null. */
const CName *c_type_macro(const Module &module, std::span<const Ident> reference);
```

Removed from it: `struct_behind`, `c_struct_behind`, `c_typedef_struct`, `typedef_head_type`.

`src/parse/ast.h`, `Qualifier`: `Symbol *sym` (no longer `const`) and the new `LocalRef local`.

---

## Internal Structure

`src/sema/lookup.cpp`, the start of `named_head_type`, in place of its first `if`:

```cpp
// What resolution bound the name to; at collection nothing is bound.
if (path.local.type_param != nullptr) {
    return types.type_param(*path.local.type_param);
}

if (path.local.tag != nullptr) {
    read.problem = {path.loc(), UNTAGGED};

    return nullptr;
}

if (path.local.decl != nullptr) {
    return typedef_type(*path.local.decl, module, path.loc(), types, read);
}

if (path.c_decl != nullptr && (path.c_decl->kind == CKind::Typedef || path.c_decl->names_type)) {
    return path.c_decl->type;
}
```

`typedef_type` takes the `Decl` and its module instead of the `Symbol`, and keys the cycle check by the `Decl`.

The kinds only `T::f` reads, called from `head_type` where `read.bound`, before the final `else`:

```cpp
/** head_type of a kind of type that heads and defaults refuse, for a name before `::` (bound_type). */
const SemType *late_type(const Module &module, const Type &type, TypeTable &types, HeadRead &read);
```

| `type.kind` | Result |
|---|---|
| `Builtin` with `bitint_width` | `types.bit_int(unsigned, N)`, `N` the literal's value, 1 for a width that is wrong. The checker reports a wrong width |
| `Array` | `types.array_of(element, std::nullopt, true)`. No impl or argument can be an array, so the length never matters |
| `Function` | `types.function(result, parameters, type.variadic)`, which adjusts parameters as C does |
| `AtomicSpecifier` | the inner type with `QUAL_ATOMIC` |
| `Macro` | `type.macro_answer->type` |
| `Typeof` with `typeof_type` | that type, without qualifiers for `typeof_unqual` |
| `Typeof` with `typeof_expr` | null, `TYPEOF_EXPRESSION` |
| `Tag` with a body | null, `UNTAGGED` |

A part that is null makes the whole null, with the part's problem.

The clauses, beside `UNTAKEN_FORM`:

```cpp
constexpr const char *UNTAGGED = "names a struct, union or enum declared without a tag or at block scope, which no "
                                 "impl can be on and no type argument can be";
constexpr const char *TYPEOF_EXPRESSION = "names 'typeof' of an expression, whose type Cove knows only after it has "
                                          "resolved names";
constexpr const char *TYPEOF_IN_HEAD = "names 'typeof', whose type Cove does not know yet where it reads impl heads "
                                       "and defaults; write the type itself";
```

`src/sema/resolve.cpp`:

```cpp
/**
 * What the first `length` segments of `path`, which stand before `::`, name (spec 3.4): a type of a block, a C typedef,
 * else a declaration at file scope.
 */
Qualifier read_head(const NamePath &path, size_t length) const;

/** The type `named` gives, with `path`'s type arguments before `::`; null with the cause in `problem`, or none. */
const SemType *qualifier_type(const NamePath &path, const Qualifier &named, std::optional<HeadProblem> &problem);
```

The test in `resolve_type_path`, before it looks the function up:

```cpp
// Without the arguments, only what the generic's impls give every instance is sure (spec 8.6): an inherent function
// or, in `T::Tr::f`, one of a trait. An impl on one instance that hides it is found with the copy (copied_function).
auto sure = [&](const Symbol *function) {
    return function->name == rest.back().name && (function->impl->trait == nullptr) == (rest.size() == 1);
};

if (problem.has_value() && std::ranges::none_of(functions.every_function(), sure)) {
    // … report, unless problem->why is empty …
    return;
}
```

---

## Ordered Implementation Steps

Before step 1, build the base and keep its binary: `make PROFILE=release`, then `cp build/release/cove build/release/cove.base`.

### Commit 1. `T::f` reads bound types

1. **Tests first.** Add `tests/run/types_before_static_calls` and `tests/diagnostics/types_before_static_calls` with the grids of Expected Behaviour. Run them against `cove.base` and see the four silent cases fail.
2. **`src/parse/ast.h`:** change `Qualifier` as above.
3. **`src/sema/lookup.cpp`, `lookup.h`:**
    - Add `HeadRead::bound`, `late_type`, `bound_type` and the clauses `UNTAGGED` and `TYPEOF_EXPRESSION`.
    - Change `named_head_type` and `typedef_type` as above.
    - `struct_reference_type` returns `name.c_tag` whenever resolution set it, not only with `by_c_name`. Under `bound`, a tag that nothing declares gives `types.c_tag(tag.kind, name.spelling())`, as `Checker::lower_tag` does ([src/sema/check_type.cpp:465](../src/sema/check_type.cpp#L465)).
4. **`src/sema/resolve.cpp`, binding:**
    - `Resolver::run(bool typedefs)` handles only typedef groups, or only the others. `resolve_names` calls it for all modules with `true`, then with `false`.
    - Take the loop over `head_type_args` out of `resolve_type_args`, with its `_type_arguments` exchange, into a helper that takes one list. `resolve_type_args` uses it for `type_args`.
    - `resolve_value_name` calls the helper for `head_type_args` as its first statement, before the test for a name not yet typed. It skips `Self`, whose arguments are the impl head's own and are bound there.
5. **`src/sema/resolve.cpp`, reading:**
    - `find_local` takes `bool types_only = false`, and then skips names that are no type (`is_local_type`).
    - Add `read_head`. `resolve_impl_path` and `record_unfinished_head` both use it for a head other than `Self`.
    - In `resolve_impl_path`, one branch now serves a block's typedef, a C typedef and a Cove typedef: type arguments after it are the error of `check_type_arg_count`, else `resolve_type_path`. A type parameter goes to `report_unknown_head`.
    - `qualifier_type` handles `Self` as today and returns a C typedef's type. Otherwise it builds a `NamePath` from `named` and `path.head_type_args` and calls `bound_type`. A generic named without arguments gives its own type and no problem, as today. A struct whose arguments cannot be read gives its own type and the problem.
    - `instance_type` goes.
    - `resolve_type_path` takes the problem and gets the test above.
6. **`src/sema/index.cpp`:**
    - Split the branches of `name_target` that read a `LocalRef` into `local_target`. `qualifiers` uses it to record a segment with `Qualifier::local`, and then calls `statics_at`.
    - In `typedef_names`, use `sym->decl->sem` instead of `typedef_head_type(*sym, …)`. The index is written after the checker, which sets it for every typedef ([src/sema/check.cpp:169](../src/sema/check.cpp#L169)).
7. **Tests of the tools:** in `tests/project/test_index.sh`, the lines of Expected Behaviour, Tools; in `tests/project/test_query.sh`, `impls Q`.
8. Check: `grep -n 'instance_type\|typedef_head_type' src/sema/resolve.cpp src/sema/index.cpp` finds nothing.

### Commit 2. One reading of a typedef, and heads that say why

1. **Tests first.** Add `tests/diagnostics/impl_head_causes`, and `impl M` through `typedef MYINT M;` to `tests/run/types_before_static_calls`.
2. **`src/sema/lookup.cpp`, `lookup.h`:**
    - Split `c_typedef_name`: the choice of the `CDeclarations` a reference is looked up in becomes a helper, which `c_typedef_name` and the new `c_type_macro` share.
    - Add `HeadProblem::form`. Set it with `UNTAKEN_FORM`, and pass it on where `typedef_type` rewrites the problem, except for a cycle.
    - Add `HeadRead::in_typedef`, set by `typedef_type` while it reads. For a name nothing else gives, `named_head_type` asks `c_type_macro`: inside a typedef it returns the macro's type, else it sets the macro's clause.
    - Add `TYPEOF_IN_HEAD` for a `typeof` read without `bound`.
    - Rewrite `is_callable_variable` as below, then delete `plain_base`, `typedef_target`, `chain_end`, `struct_behind`, `c_struct_behind`, `c_typedef_struct` and `typedef_head_type`.
3. **`is_callable_variable`:** with a `sem`, that decides. Else follow the variable's declared type while it is a type name, each declaration once, by `NamePath::sym`. For an unbound name use `find_unqualified`, or `exported_declarations` for `m::name` when it gives exactly one. The last declared type decides: a pointer to a function is callable. This function has no `TypeTable`, so it cannot use `head_type`. It reports nothing.
4. **`src/sema/collect_impls.cpp`:** add `type_owner`, and rewrite the part of `resolve_impl_struct` after the family.
    - A head written as a type (`impl.type`): read it with a problem. `type_owner` or, when the type is null and not `form`, the error with the cause.
    - `impl struct X`: as today, with `owner->kind == SymbolKind::Tag ? owner : nullptr` for `struct_behind(*owner)`.
    - A name of a struct tag: its symbol. A name of a typedef, a C typedef or a type macro: `impl_head_type`, then `type_owner`.
    - `impl.head` is set as today: the module-level symbol, null for a C name.
    - For a Cove struct, `type_owner` returns `type->tag->def->name.sym`. A C struct's `def` is null.
    - The messages for a name nothing declares, with its suggestions, and for a name that is no type stay.
5. **`src/sema/resolve.cpp`:** the three other callers of `struct_behind`, by the table in Architecture Decisions. `note_hidden_by_module` calls `qualifier_type` and `functions_of`, so its note now also covers a typedef of a built-in type or an instance.
6. Check: `grep -rnE '\b(struct_behind|c_struct_behind|chain_end|plain_base|typedef_target|c_typedef_struct|typedef_head_type)\b' src ARCHITECTURE.md` finds nothing.

### Documents, in the commit whose behaviour they describe

Do Documentation Impact.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `src/sema/lookup.h`, `src/sema/lookup.cpp`, `src/sema/resolve.cpp`, `src/sema/collect_impls.cpp`, `src/sema/index.cpp` |
| Create | `tests/run/types_before_static_calls/` (`main.cove`, `m.cove`, `names.h`, `expected.txt`) |
| Create | `tests/diagnostics/types_before_static_calls/` (`main.cove`, `m.cove`, `names.h`, `expected.txt`) |
| Create | `tests/diagnostics/impl_head_causes/` (`main.cove`, `names.h`, `expected.txt`) |
| Modify | `tests/diagnostics/builtin_impls/expected.txt`, `tests/diagnostics/type_parameter_defaults_lowering/expected.txt` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_query.sh` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md`, `docs/spec/8-generics.md`, `docs/tour.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/impls-on-built-in-and-pointer-types.md`, `.agents/ssot/impls-and-traits.md`, `.agents/ssot/generics.md` |

---

## Expected Behaviour

All rows are tests the suite can run.

### The grid, `tests/run/types_before_static_calls`

`main.cove` declares at file scope a type of every name a block or a type parameter uses, of another size: `typedef long L;`, `typedef long cnum;`, `struct T { char c[99]; }`. `names.h`, which module `m` exports, holds `typedef int cnum;` and `#define MYINT int`.

`impl char`, `impl int` and `impl long` each define `static int size()`, giving 1, 4 and 8. `impl Box<char>`, `impl Box<int>` and `impl Box<long>` each define `static int only()`, giving the same. `impl<T> Box<T>` defines `static int size_of()`, giving `sizeof(T)`, and `impl Box<struct T>` hides it with one that gives 99. A cell is what the call returns; **bold** is a silent wrong result today, *italic* an error today.

| How the name reaches `::` | `X::size()` | `Box<X>::only()` | `BX::only()`, `typedef Box<X> BX;` at the same scope |
|---|---|---|---|
| file typedef, `typedef char F;` | 1 | 1 | 1 |
| block typedef, `typedef char L;` | **1**, today 8 | **1**, today 8 | *1* |
| type parameter `T`, in `h<int>()` | an error (below) | `Box<T>::size_of()`: **4**, today 99 | *4*, in a block |
| C typedef through a module, `typedef m::cnum X;` above its use | **4**, today 8 | **4**, today 8 | **4**, today 8 |
| the same typedef below its use | 4 | 4 | 4 |
| C typedef directly, `m::cnum` | 4 | 4 | **4**, today 8 |
| `typeof(type)`, `typedef typeof(char) Q;` | *1* | *1* | *1* |
| `Box<typeof(char)>` | no form | *1* | *1* |
| macro, `typedef MYINT M;` | *4* | *4* | *4* |
| `Box<MYINT>` | no form | *4* | *4* |
| `typedef atomic(int) A;` | *4* | `size_of`, 4 | *`size_of`, 4* |

And these calls:

| Program | Result |
|---|---|
| `typedef list::List<int (*)(int)> Hooks;`, `Hooks::make()` | an empty list; today an error |
| `typedef int (*Cb)(int); typedef Box<Cb> BC;`, `BC::size_of()` | 8 |
| `typedef Box<bitint(24)> BB;`, `BB::size_of()` | 4 |
| `typedef Box<struct Nowhere *> BN;`, `BN::size_of()` | 8 |
| `L::Tr::f()`, `L` a block typedef | the block type's |
| `L::size();` as a statement, `[[discardable]]` | compiles |
| an inner block's `typedef short L;` inside the outer's `typedef char L;` | the inner; the outer again after the block |
| `int F = 1; F::size()` | 1, the typedef's, as today |
| `typedef int m; m::sum()`, `m` a module | the module's `sum` |
| `Box<typeof(x)>::size_of()`, `x` an `int` | 4, as today |
| `impl M { static int twice() … }` with `typedef MYINT M;` (commit 2) | `M::twice()` works |

### Errors, `tests/diagnostics/types_before_static_calls`

| Program | Error |
|---|---|
| `Tag` implemented only for `Box<int>` and `Box<struct T>`; `Box<T>::tag()` in `h<T>` | `'Box' has no static function named 'tag'`; today it calls the struct's[^study-row] |
| `T::size()` in `h<T>`, `struct T` with a `size` in the file | `'T' in 'T::size' is not a struct, trait or module`; today it calls the struct's |
| block `typedef char L;`, `Box<L>::wide()`, defined only for `Box<long>` | `'Box' has no static function named 'wide'` |
| `struct P { char c; }` in a block, `P::make()`, a `make` on the file's `P` | `'P::make' cannot be resolved: the type before '::' names a struct, union or enum declared without a tag or at block scope, …`; today it calls the file's |
| `typedef struct { int x; } Pt; typedef Box<Pt> B; B::size_of()` | `… takes typedef 'B', which takes typedef 'Pt', which names a struct, union or enum declared without a tag …` |
| `typedef typeof(((P *)0)->y) Y; Y::size()` | the message under Architecture Decisions |
| `Box<typeof(x)>::only()` | `'Box::only' cannot be resolved: the type before '::' names 'typeof' of an expression, …` |
| `Box<typeof(x)>::tr()`, `tr` only in a trait's generic impl | the same cause |
| `Box<Undeclared>::only()` | `… names 'Undeclared', which is not a declared type` |
| `Box<m::Nope>::only()` | only `module 'm' has no declaration named 'Nope'`; today a second error follows |
| block `typedef Box<int> B;`, `B::nope()` | `'B' has no static function named 'nope'` |

### Heads, `tests/diagnostics/impl_head_causes`

The rows of the table under *A head that cannot be read says why*, and these, which keep today's message: `typedef const P C; impl C`; `typedef int (*Cb)(int); impl Cb`; `impl U` for a union; `impl Nothing`.

### Tools

| Program | Result |
|---|---|
| index of `B::f()`, `B` a block typedef | a `use` line at `B` whose target is the block's typedef, and its `static` lines |
| index of `Box<P>::only()`, `only` on `Box<P>` alone | the `use` line at `P` has the struct as its target; today it has none, so `cove query refs P` and rename miss it |
| `typedef typeof(P) Q;`, `cove query impls Q` | the impls on `P`; today `(none)` |

---

## Verification

1. Build: `make PROFILE=release` and `make lint`.
2. Targeted checks, after each commit:

```sh
make test ONLY='run/types_before* run/typedef* run/*impl* run/generic* run/type_parameter* run/c_struct* run/*statics'
make test ONLY='diagnostics/types_before* diagnostics/impl_head* diagnostics/*impl* diagnostics/typedef* diagnostics/generic* diagnostics/type_parameter* diagnostics/qualified_heads diagnostics/import_aliases'
make test ONLY='errors/impl* errors/*static* errors/typedef* errors/unknown_qualifier project/test_index* project/test_query* project/test_typedef_statics* project/test_vscode'
```

3. Compare with the base over the existing tests, taken from the base commit. `OUT` is an empty directory of its own and `REPO` this checkout:

    ```sh
    git worktree add "$OUT/tree" "$BASE"
    for main in "$OUT"/tree/tests/run/*/main.cove "$OUT"/tree/tests/errors/*/main.cove "$OUT"/tree/tests/diagnostics/*/main.cove; do
        for cove in cove.base cove; do
            (cd "$(dirname "$main")" && "$REPO/build/release/$cove" emit -d "$OUT/c" main.cove && cat "$OUT"/c/*
             "$REPO/build/release/$cove" check --index main.cove) > "$OUT/$cove.txt" 2>&1
            rm -rf "$OUT/c"
        done
        cmp "$OUT/cove.base.txt" "$OUT/cove.txt" || echo "$main"
    done
    ```

    Then compare `cove check --tests --index` in `$OUT/tree/tests/std` the same way, and remove the worktree. The generated C must be identical. Allowed differences:

    - `use` lines at type arguments before `::`, which get a target;
    - new `alias`, `spelling` and `unreached` lines for typedefs that had no type before;
    - a typedef's warnings and errors printed before those of the declarations above it;
    - `builtin_impls`: the second errors at lines 24, 25, 35 and 36 are gone, since each repeats a cause already reported;
    - `type_parameter_defaults_lowering`: the clause for `typeof` at lines 5 and 26.

    Explain any other.
4. Time: `cove check --index` in `tests/std`, five runs with each binary. The median must not rise by more than 2 %.
5. Size: over `git diff <base> -- src`, count the added and the removed lines that are not blank and do not start with `//`, `/*` or `*`.

---

## Documentation Impact

- **`docs/spec/3-impl-blocks-and-traits.md`:**
    - 3.4: `T` may also be a typedef declared in a block, and the innermost type of that name wins. A module still wins over it, and a variable of the name hides nothing. `typeof` of an expression, in the typedef or in a type argument, is an error, with the exception for functions the generic's impls give every instance.
    - 3.7 and 3.8: a head names no macro and no `typeof`; the two errors; a typedef of a macro's type works.
- **`docs/spec/8-generics.md`:** 8.2 and 8.6 list what a default and a head on one instance take. Add that a typedef of a header's macro for such a type counts, and that `typeof` and a macro written directly do not.
- **`docs/tour.md:338`:** a typedef in a block works too, in one clause.
- **`ARCHITECTURE.md`:**
    - Item 3, name resolution: typedefs first in every module, `read_head`, `qualifier_type` with `bound_type`, `Qualifier::local`, the arguments before `::` bound by `resolve_value_name`.
    - Item 3, impl heads: `resolve_impl_struct` with `type_owner`, `HeadProblem::form`, `c_type_macro`; the mentions of `typedef_head_type`, `c_typedef_struct` and `struct_behind`.
- **`.agents/ssot/impls-on-built-in-and-pointer-types.md`,** under *Static functions through typedefs*: the user's decisions 1 and 2, and the plan's choices for a type parameter, a block's struct and the generic's functions.
- **`.agents/ssot/impls-and-traits.md`:**
    - Decisions: the user's decisions 3 and 4.
    - Known gaps, two new: `typeof(expression)` before `::` is an error, except for a function the generic's impls give every instance; `typeof` in an impl head or a default is an error. Reason for both: Cove finds impls and functions before it types expressions, and only design C would change that.
    - Known gaps, the first entry: a head's typedef denotes the struct after the typedefs are followed, so its wording "a typedef that denotes exactly that struct" stays true for an unqualified type.
- **`.agents/ssot/generics.md`,** *Causes of a failed default or impl head*: add the causes `typeof` and macro.
- `lib/` does not change, so the API pages do not. `docs/from-c.md`, the README and the rationale need nothing: no feature is added.

---

## Potential Challenges

- **The plan `silent-wrong-results` changes the same file.** Both orders work:

    | Lines of `resolve.cpp` | That plan | This plan |
    |---|---|---|
    | `bind_c_name`, 741–787 | adds a call of `reject_hidden_by_local` | does not touch it. It reads `path.c_decl`, so dropping `m::` no longer matters |
    | `resolve_value_name`, 1018–1036 | takes the lookup of a local out into `local_at` | adds a statement above the first `if` |
    | `find_local`, 1543 | calls it from `local_at` | adds a parameter with a default |
    | `declare_local` to `redeclares`, 1464–1515; `resolve_params` | changes them | does not touch them |

    `Box<m::num>::f()` with a local `int num` gets that plan's error once, since the argument is still bound once.
- **An error in a typedef prints earlier.** An expected output may need its lines moved. Change it only where the set of messages stays the same.
- **`Decl::sem` of a typedef over a C struct** is the type as its module sees it (`Checker::view_in`), where `typedef_head_type` gave the header's own. If the comparison shows a lost `alias` line, look there first.
- **`impl C` with `typedef const P C;`** must stay an error. `type_owner` checks `quals == 0` before anything else.

---

## Critical Files

- `research/one-type-lowering.md`: sections 3 and 4.
- `src/sema/lookup.cpp:139-439` and `:548-800`: the reading, its causes and what goes.
- `src/sema/resolve.cpp:69`, `:561-620`, `:1018-1233`, `:2106`: binding and `T::f`.
- `src/sema/collect_impls.cpp:144-329`: heads.
- `src/sema/check_type.cpp:19-190` and `:465`: the checker's lowering, which the new cases must agree with.
- `src/sema/collect.cpp:785-830`: the precedent for two passes over the modules.
- `src/sema/impls.cpp:32-57` and `:222-229`: how a type finds its functions.
- `src/sema/index.cpp:1366-1395`, `:2438-2475`, `:2537-2567`.
- `tests/CLAUDE.md`, Targeted checks.

---

## Non-Goals

- **Design C,** and with it `typeof` in heads and `typeof(expression)` before `::`. Decided by the user.
- **One lookup for C names** (section 3.3 of the report). A later plan; `bind_c_name`, `c_typedef_name` and `replacing_macro` keep their order.
- **`MYINT::f()`,** a macro directly before `::`. It stays the error `'MYINT' in 'MYINT::f' is a C name, not a struct, trait or module`, which is true.
- **`T::f()` through a type parameter's bound.** Spec 8.7 says it cannot be called yet.
- **More types in defaults and heads on one instance.** Spec 8.2 and 8.6 list them.

---

## Notes

[^size]: Estimated by step, code lines added: commit 1, `lookup.cpp` 72 (of which `late_type` 45), `resolve.cpp` 75, `index.cpp` 16, `ast.h` 2; commit 2, `lookup.cpp` 35, `collect_impls.cpp` 35, `resolve.cpp` 5. The study's 125 did not count three things: the index's record of a block typedef, the errors that name a cause in heads (decisions 3 and 4 were taken after it), and lines that are rewritten in place, as in `resolve_impl_path` and `resolve_impl_struct`, which count on both sides. The rewritten lines are also why more is removed than its 105.

[^generic]: The user decided that `typeof(expression)` before `::` stays an error. The study's examples of that error are calls that fail today. `Box<typeof(x)>::any()`, with `any` in `impl<T> Box<T>`, compiles today and gives the right function, also where `impl Box<int>` hides `any`: both were run. Turning it into an error would reject correct programs and gain nothing. The trait row is different: with `tr` in a generic impl of a trait and an inherent `tr` in `impl Box<int>`, `Box<typeof(x)>::tr()` calls the trait's today, and spec 3.4 says the inherent one wins.

[^study-row]: The study says this program should return 1. Its `h<T>` is checked once with `T` opaque (spec 8.4), and no impl gives `tag` to every `Box`, so the call is an error, as it is today when the parameter has a name that no struct has.

---

## Implementation Notes

- **Size, over the budget (pending review).** The two commits add 278 code lines of `src/` and remove 208, net +70, where the plan allows 240 added and net +25; with comments and blank lines the net is +74, where it allows 60. A first version added 315. Three things the plan did not count: 9 lines for the generated C's `[[maybe_unused]]` (next note), the loop that `clang-tidy`'s `-Wswitch-enum` makes list every kind in `late_type`, and the null checks its analyzer wants in `type_owner`. Fewer lines are removed because `c_typedef_name` and the argument loop of `named_head_type` stay.
- **`Decl::used_by_type` (deviation, pending review).** With the plan alone, `typedef char L; L::size();` in a block compiled, but the generated C spells no `L`, so `-Wall` said `unused typedef 'L'` at the user's line; `Box<L>::f()` and `Box<L> b;` did so before. Resolution now marks a block's typedef used before `::` or in type arguments, and the C prints it `[[maybe_unused]]`. A typedef nothing uses is still reported.
- **One lookup of a C type name.** `c_typedef_name` and the planned `c_type_macro` are one function, `c_type_name`, which gives the typedef or else the type macro, and `CName::kind` tells them apart; `c_typedef_type` had no caller left. Same answers, one lookup.
- **`local_target` is not split off** in `index.cpp`: `qualifiers` asks `name_target` about a path that holds the block's declaration.
- **`resolve_type_path` takes the `Qualifier`** and asks `qualifier_type` itself, as nothing else calls it.
- **`T::Tr::f` is sure by its trait.** The plan's test took a function of any trait's generic impl as sure; for `Box<typeof(x)>::Tag::tag()`, with another trait's generic impl giving a `tag`, that would have reported that `Box` does not implement `Tag`, which an instance may. The test now compares the trait.
- **`is_callable_variable` uses `lookup_module_level`** for a type name not bound yet, as the code before it did: an error it reports is the one resolution reports at the same name, given once.
- **`type_owner` finds a Cove struct by its symbol's module,** not by `tag->def`, which is null for `struct X;`, a struct only declared, that an impl through a typedef may be on.
- **`impl<T> IntBox<T>`, `IntBox` a typedef of `Box<int>`,** was accepted as `impl<T> Box<T>`. It is now the error that `IntBox` takes no type arguments. `named_head_type` reads arguments only for a generic, so the count is the error given.
- **A name resolution has reported is not reported again** before `::` where it is no type (`Box<x>::f()`, `Box<m::number>::f()`).
- **Comparison with the base** over `tests/run`, `tests/errors` and `tests/diagnostics`: the generated C is identical, and the output differs only in the allowed ways: `builtin_impls`, `type_parameter_defaults_lowering`, one `use` line in `run/generic_impls` that gets its target, and `static` lines there and in `std::pool` that show the function's type with the argument written instead of the impl's own parameter. `cove check --tests --index` of `tests/std` differs in one such `static` line of 304552 lines.
- **Time** of that check, seven runs each: median user time 1.98 s, base 2.07 s; memory unchanged.
