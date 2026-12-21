---
depends-on: [impl-resolution-one-source]
---

# Traits with Type Parameters — Implementation Plan

## Overview

A trait may take type parameters, so one trait can name its implementer's element type: `trait Matrix<T> { Self transpose() const; T determinant() const; Self inverse() const; }`, with `impl Matrix<float> for Mat2f` and `impl Matrix<double> for Mat2d`. A bound states the trait's arguments, `X: Matrix<float>` or `X: Matrix<T>`. A call that leaves out a type parameter which only a bound's arguments name reads it from the impl of the type the call decided. `Matrix<float>::determinant(&m)` calls through the trait with its arguments. A type keeps at most one impl of a trait, whatever its arguments. Today `trait Matrix<T>` is the parse error "expected '{' to open the trait, found '<'". This is plan 1 of the lane-type generics redo ([research/lane-type-generics.md](../research/lane-type-generics.md), section 5.1); the line numbers below are at a2f0f4af, the tip of `feature/impl-resolution-one-source`.

The work extends the single sources plan 0 made ([plans/implemented/impl-resolution-one-source.md](implemented/impl-resolution-one-source.md)) instead of adding checks beside them. A trait impl's arguments are read from its entry in the table, `TraitFunctions::arguments`, as its functions are. A type parameter's are read from its one bound naming the trait. Every list of trait arguments is lowered in one pass before any bound is checked, and resolution counts every list, so each reader sees complete lists of the right length. The parser, resolution, the checker ([src/sema/check_type.cpp](../src/sema/check_type.cpp), [check_impl.cpp](../src/sema/check_impl.cpp), [check_infer.cpp](../src/sema/check_infer.cpp)), the table ([src/sema/impls.h](../src/sema/impls.h)), the editor index and unused imports change. `std::math` then has one `Vector<T>` and one `Matrix<T>` in place of `FloatVector`, `DoubleVector`, `FloatMatrix` and `DoubleMatrix`.

**Budget.** `src/`: at most 320 added code lines, counted by the formula in `## Verification`, and at most 240 more added than removed. The estimate is about 300 added and 80 removed ([Addendum: Size](#addendum-size)). With comments and blank lines, at most 520 added lines. `tests/`: at most 450 added lines. `lib/std/math.cove` ends about 300 lines shorter.

---

## Architecture Decisions

### Seven rules change, each answered in one place

| Rule on the base | Readers | New single answer |
|---|---|---|
| A. A type implements a trait or not, and a bound names a trait alone. | 9: `satisfies` (check_type.cpp:203, :233), `check_bounds` (:243), `struct_operator_type` (check_impl.cpp:710), `trait_call_type` (:596), `infer_type_args` (check_infer.cpp:109), `settle_type_args` (:186), `bound_methods` (index.cpp:649), `implements_already` (collect_impls.cpp:274) | a trait impl's arguments: `TraitFunctions::arguments(types, type)`; any type's, a type parameter's included: `Checker::implemented_arguments(type, trait)`; satisfaction: `satisfies(type, trait, args)`. `implements_already` keeps reading the trait alone (one impl per trait, user decision). |
| B. A trait's declarations are read with `Self` put in. | 4: check_impl.cpp:330, :565, :575, index.cpp:653 | `bind_trait_params(trait, self, args)`: `Self` and the trait's parameters |
| C. Two bounds are the same when they name the same trait. | 2: `same_bounds` (check_impl.cpp:376), the type-parameter branch of `satisfies` (check_type.cpp:207) | a bound is its trait with its arguments; a type parameter names a trait in at most one bound |
| D. Type-parameter lists belong to functions, structs and impls. | 9: parser (`parse_type_params` callers, `reject_impl_param_names` parse_decl.cpp:651), resolution (`declare_type_params` at resolve.cpp:172, :198, :434), `unused_imports.cpp:568-587` (three loops), the index (`type_params` at index.cpp:961, :994, :1009; `scope_blocks` :406-416) | `Ast::each_type_param_list` for the walkers over a whole module; traits added to the parser's and resolution's scopes |
| E. `<` after a name in an expression starts type arguments only after a generic function, or a type before `::`. | 3: `names_generic_function` (collect.cpp:951), `at_generic_function` (parser.cpp:849, read at parse_expr.cpp:615), `at_generic_head` (parser.cpp:793) | `names_generic` and `at_generic_name`, true for a trait with type parameters too |
| F. An instance's own trait impl replaces the generic's whole, whatever it declares. | 2: `hidden_function` (impls.cpp:244), `check_impls` (check_impl.cpp:138) | `replaced_trait(table, impl)`; the replacing impl must give the generic impl's arguments |
| G. Lowering a type checks the bounds of each instance it names at once. | 1: `lower_named` (check_type.cpp:153), through `check_bounds` | during `lower_trait_arguments`, every bound check waits until all lists are lowered |

[Addendum: Readers on the base](#addendum-readers-on-the-base) gives each reader's change. The precedent is plan 0's table: `TraitFunctions` already answers which impl and which functions a type has for a trait, with `find` and `scope_of` as members. `impl_arguments` already binds a generic impl's parameters for an instance ([src/sema/impls.cpp:264](../src/sema/impls.cpp#L264)). The trait's arguments are one more member, read the same way.[^precedent]

### A trait impl's arguments come from its entry in the table

`TraitFunctions::arguments(types, type)` returns the arguments with which `type` implements the trait through the entry's impl. They are the arguments its head writes, with a generic impl's parameters bound by `impl_arguments(impl, type)`:

| Impl | `type` | `arguments` |
|---|---|---|
| `impl Measure<long> for Point` | `Point` | `long` |
| `impl<T> Measure<T> for Box<T>` | `Box<long>` | `long` |
| the same | `Box<char>` with `impl Measure<char> for Box<char>` | `char`, from the instance's own impl, which `functions_of` gives |
| `impl grid::Measure<int> for struct node` in `opaque` | `CNode` in `main` | `int`, from the declaration's impl |

The head's arguments are stored where every other written type argument is, `NamePath::type_arg_types`, on `ImplDecl::trait`. `Checker::implemented_arguments(type, trait)` is the one answer for any type. For a type parameter it is its bound naming `trait`, for any other type `TraitFunctions::arguments` of `functions_of(type).implemented(trait)`, and none when the type does not implement the trait. `satisfies`, `check_bounds`' message, inference, inference's error and `Tr<A>::m(p)` all read it.

### Every list of trait arguments is lowered before any bound is checked

`Checker::lower_trait_arguments`, a new first step of `check_types` ([src/sema/check.cpp:692](../src/sema/check.cpp#L692)), lowers every impl head's and every bound's list of trait arguments. Each list is lowered with `lower_type_args`, in the module that writes it. Lowering a type such as `Box<X>` checks `Box`'s bounds ([check_type.cpp:153](../src/sema/check_type.cpp#L153)), and that check reads other lists of trait arguments. So while the pass runs, `check_bounds` records each check in `_waiting_bounds` instead of running it. When every list is lowered, the waiting checks run, among them the check of each list against its trait's parameters' bounds.[^order]

No list is ever read while it is being lowered, and no list is read partly lowered. The first attempt's error "these type arguments are needed to check the bounds of the types they name, which Cove cannot decide" has no case left: every such check now gets its exact answer.[^cannot-decide]

```cove
trait Tr<T> { int get() const; }
struct Box<T: Tr<int>> { T v; }
struct Xs { int n; }
impl Tr<Box<Xs>> for Xs { int get() const { return self.n; } }
```

The pass lowers `Box<Xs>` with its bound check waiting, stores `Tr<struct Box<struct Xs>>` for `Xs`, then runs the check: `'struct Xs' does not satisfy the bound 'Tr<int>' of type parameter 'T' of 'Box': it implements 'Tr<struct Box<struct Xs>>' (spec 8.7)`.

### Resolution counts every list, so the checker only sees complete ones

Resolution checks the count of each list of trait arguments: an impl head's, a bound's and the one before `::` in `Tr<A>::m`. It uses `check_type_arg_count` ([src/sema/resolve.cpp:608](../src/sema/resolve.cpp#L608)), which already counts every generic's arguments. Resolution stops the build on any error ([resolve.cpp:1981](../src/sema/resolve.cpp#L1981)), so the checker never meets a miscounted list. No reader needs a length check, and no second error can follow a count error.

| Written | Error, at the trait's name |
|---|---|
| `impl Matrix for P`, or the bound `X: Matrix` | `'Matrix' takes 1 type argument, but 0 were given (spec 8.3)` |
| `impl Show<int> for P`, `Show` without parameters | `'Show' is not generic, so it takes no type arguments (spec 8.3)` |
| `Matrix<float, int>::determinant(&m)` | `'Matrix' takes 1 type argument, but 2 were given (spec 8.3)` |

`Tr::m(p)` without arguments stays valid for a trait with type parameters: the type of `p` picks the impl. Only a written list is counted.

### A type parameter names a trait in at most one bound

`X: Matrix<float> + Matrix<double>` is an error at the second bound, `type parameter 'X' names trait 'Matrix' in two bounds (spec 8.7)`, reported by resolution. A type has one impl of a trait, so such a bound can never be met, and `X: Show + Show` already makes every call of `Show`'s methods ambiguous. With the rule, a type parameter implements a trait with one list of arguments, as any other type does.[^one-bound]

### One substitution reads a trait's declarations

`bind_trait_params(trait, self, args)` in [src/sema/types.h](../src/sema/types.h), beside `bind_type_params`, binds the trait's `Self` to `self` and each of its type parameters to `args`. Conformance, a bound's method call and the index's bound methods call it in place of their three inline `Self` substitutions. Conformance passes the impl's type and its head's arguments, the other two the type parameter and its bound's arguments.

### Satisfaction compares lists of arguments

A type satisfies `Tr<A…>` when `implemented_arguments(type, Tr)` equals `A…`, and, for a generic impl, the instance's arguments satisfy the impl's bounds (spec 8.7). Two lists are equal when each pair is the same type, or either is unknown, an earlier error's (`same_arguments`). An operator trait a type satisfies as C does stays satisfied with no impl; `std::ops`' traits take no arguments.

`check_bounds` takes a `Substitution` of the parameters a bound's arguments may name besides its own list's: a function's impl parameters, or a trait's `Self` and parameters. It binds its own parameters to `args` on top. Its error names the bound with its arguments, and the arguments the type implements the trait with when they differ:

| Type | Bound | Result |
|---|---|---|
| `Mat2f`, `impl Matrix<float> for Mat2f` | `Matrix<float>` | satisfied |
| `Mat2f` | `Matrix<double>` | `'float<2,2>' does not satisfy the bound 'Matrix<double>' of type parameter 'X' of 'f': it implements 'Matrix<float>' (spec 8.7)` |
| `Stack<int>`, `impl<T> Holder<T> for Stack<T>` | `Holder<int>` | satisfied |
| `Stack<Vec2>`, `impl<T: Show> Holder<T> for Stack<T>`, `Vec2` not `Show` | `Holder<Vec2>` | `'struct Stack<struct Vec2>' does not satisfy the bound 'Holder<struct Vec2>' …` with no "it implements" clause: the arguments match, the impl's bound fails |
| `Y`, with `Y: Matrix<U>` | `Matrix<U>` | satisfied |
| `Y`, with `Y: Matrix<U>` | `Matrix<float>` | not satisfied: it implements `Matrix<U>` |

A default is checked against its bounds at its declaration with only its own parameter bound, as today. The other parameters a bound names stay themselves, so the default must satisfy the bound whatever they are: `struct Grid<T, X: Holder<T> = Stack<int>>` is an error at `X`, since `Stack<int>` implements `Holder<int>`, not `Holder<T>`.[^default]

### Inference: a bound fills only what is open

After each pass of `infer_type_args` over the call's arguments (spec 8.3: the arguments that are no constants, then the constants), `infer_from_bounds` runs. For each own type parameter already decided and each of its bounds `Tr<A…>`, it matches `A…` with `implemented_arguments(decided type, Tr)`, part by part, as an argument's type is matched with its parameter's. It repeats until nothing new is decided. A match only fills a parameter still open. It never records a clash, and never changes what is decided. Where a bound's arguments disagree with what is decided, the bound check that every call runs reports it (`check_function_bounds`, spec 8.7). So two bounds that disagree, or one parameter named twice in a bound, give one bound error, not a clash between two call arguments.

| Call | Gives |
|---|---|
| `total(&d)`, `Mat3d d`, `T total<X: Matrix<T>, T>(const X *m)` | `X = double<3,3>` from argument 1, then `T = double` from `Mat3d`'s impl |
| `scaled(&d, 2)`, `T scaled<X: Matrix<T>, T>(const X *m, T k)` | `T = double` from the impl after the first pass; the constant 2 must then keep its value in `double` |
| `scaled(&d, k)`, `float k` | `T = float` from argument 2; then `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'scaled': it implements 'Matrix<double>' (spec 8.7)` |
| `both(&a, &d)`, `T both<X: Matrix<T>, Y: Matrix<T>, T>(const X *a, const Y *b)`, `Mat2f a` | `T = float` from `X`'s impl; then the bound error for `Y`, which implements `Matrix<double>` |
| `same(&p)`, `T same<X: Pair<T, T>, T>`, `impl Pair<int, long> for Point` | `T = int`; then `'struct Point' does not satisfy the bound 'Pair<int, int>' … it implements 'Pair<int, long>'` |
| `total(m)` in `U outer<Y: Matrix<U>, U>(const Y *m)` | `X = Y`, then `T = U` from `Y`'s bound |

A parameter still open after inference is reported as today, "no argument decides it, and …". The clause after "and" is computed from the bounds when the error is written (`undecided_reason`), not recorded on the way. It names the first bound of a decided parameter whose arguments hold the open one:

| Call | Clause |
|---|---|
| `total(&q)`, `struct Q` with no `Matrix` impl | `'struct Q', the type of 'X', does not implement trait 'Matrix'` |
| `pointed(&st)`, `T pointed<S: Holder<T *>, T>`, `Stack<int> st` | `'struct Stack<int>', the type of 'S', implements 'Holder<int>', which does not match 'Holder<T *>'` |
| `make()`, no bound names `T` | `it has no default`, as today |

### `Tr<A>::m(p)` calls through a trait with its arguments

The parser's oracle question `names_generic_function` becomes `names_generic`, true for a generic function or a trait with type parameters, and `at_generic_function` becomes `at_generic_name`. `at_generic_head` accepts such a name, so `Matrix<float>::` puts `float` in `NamePath::head_type_args`, as `Box<long>::` does. `trait_call_type` lowers the written list into a local list and compares it with `TraitFunctions::arguments` for the receiver's type: `'float<2,2>' implements 'Matrix<float>', not 'Matrix<double>' (spec 3.4)`. The local list keeps `head_type_arg_types` empty, which the backend reads as a copy's arguments ([src/backend/c_printer.cpp:897](../src/backend/c_printer.cpp#L897)).

### An instance's own trait impl gives the generic impl's arguments

An instance's own impl of a trait replaces the generic impl of that trait for the instance (spec 8.6). Generic code was checked against the generic impl, so the replacing impl must give the trait the arguments the generic impl gives that instance. `check_impls` reports `impl Measure<int> for Box<char>` beside `impl<T> Measure<T> for Box<T>`: `'struct Box<char>' implements 'Measure<int>', but the generic impl it replaces gives 'Measure<char>' (spec 8.6)`. `replaced_trait(table, impl)` in `impls.cpp` finds the replaced entry, and `hidden_function`'s trait branch calls it too.[^replaced]

### A trait's type parameters: bounds yes, defaults and shadowing no

`trait Tr<T: ops::Ord>` bounds its parameter. Each list given to `Tr`, at an impl head or in a bound, is checked against those bounds when the pass's waiting checks run. A default on a trait's parameter is the parse error `reject_type_defaults` gives an impl's, its text naming "a trait's" too. A trait function's own type parameter may not be named like one of the trait's: `reject_impl_param_names` becomes `reject_outer_param_names(decl, outer, owner)`, called for a generic impl's functions and a trait's.

### The index and the API reference

- A trait's type parameters get `decl` lines (`typeParameter`) through the one walk over `each_type_param_list`, and a trait with type parameters gets a `generic` block from `trait` to its `}`, as a generic struct and a generic impl do, so completion offers `T` inside it.
- A trait's `span` line ends its signature after `<T>`: `TraitDecl::signature_end`, as `ImplDecl::signature_end` does. The API reference's heading and hover then read `trait Measure<T>`.
- `bound_methods` gives a bound's methods with `bind_trait_params`, so `x.` in `T total<X: Measure<T>, T>` offers `size` typed `T (const X *)`.
- Impl headings in the API reference come from the source text, `impl Measure<long> for Point`; `tools/docs/gen_api.py` does not change.

### `std::math` has one `Vector<T>` and one `Matrix<T>`

`FloatVector` becomes `trait Vector<T>`, with `T` for `float` in its declarations, and `DoubleVector` is deleted. `FloatMatrix` becomes `trait Matrix<T>`, and `DoubleMatrix` is deleted. The twelve impls name their element type, `impl Vector<float> for Vec2f`, with their bodies unchanged. Where the two traits' doc comments differ, the merged text states both, `float` first, each introduced by its type ("In `float`, …; in `double`, …"). The first attempt's commit 2f2b24bc made exactly this change to the same `math.cove` (the file is unchanged between its base and this one), and step 12 applies its diff.[^math]

---

## Public API

### Language

```cove
trait Matrix<T> {                        // type parameters after the name: bounds allowed, defaults not
    Self transpose() const;
    T determinant() const;
    Self inverse() const;
}

impl Matrix<float> for Mat2f { … }       // one argument per parameter, any type argument of spec 8.3
impl<T> Holder<T> for Stack<T> { … }     // a generic impl's parameters may be arguments

bool invertible<X: Matrix<float>>(const X *m);   // a bound writes every argument
T total<X: Matrix<T>, T>(const X *m);            // T, which only the bound names, comes from X's impl

float d = Matrix<float>::determinant(&m);        // Tr<A>::m(p): p's type must implement Matrix<float>
```

### Compiler

```cpp
// src/parse/ast.h
struct TraitDecl {
    std::vector<TypeParam> type_params;   // `trait Tr<T>` (spec 3.3); empty otherwise
    Loc signature_end;                    // parser: after the head's last token, before `{` (span lines)
    // … existing fields
};

class Ast {
    /** Call `visit` with every list of type parameters the module writes: functions', structs', impls', traits'. */
    template <typename Visit> void each_type_param_list(Visit &&visit);
    template <typename Visit> void each_type_param_list(Visit &&visit) const;
};

// src/parse/parser.h, class TypeOracle (was names_generic_function)
/** True if `name` names a generic function or a trait with type parameters at file scope (spec 3.4, 8.3). */
virtual bool names_generic(std::string_view module, std::string_view name) const = 0;

// src/parse/parser_internal.h, class Parser
bool at_generic_name(size_t ahead) const;   // was at_generic_function
void reject_outer_param_names(const Decl &decl, const std::vector<TypeParam> &outer,
                              const std::string &owner) const;   // was reject_impl_param_names
const TraitDecl *_trait = nullptr;          // the trait whose items are being parsed, as _impl is the impl

// src/sema/impls.h
struct TraitFunctions {
    /**
     * The type arguments with which `type` implements the trait through `impl`: those its head writes, a generic
     * impl's parameters bound by impl_arguments; empty before Checker::lower_trait_arguments.
     */
    std::vector<const SemType *> arguments(TypeTable &types, const SemType *type) const;
    // … existing members
};

/** The entry of `impl`'s trait in its type's shared symbol, which `impl` replaces (spec 8.6); or null. */
const TraitFunctions *replaced_trait(const ImplTable &table, const ImplInfo &impl);

// src/sema/types.h
/** `trait`'s `Self` bound to `self` and its type parameters to `args` (spec 3.3, 8.7). */
Substitution bind_trait_params(const TraitDecl &trait, const SemType *self, const std::vector<const SemType *> &args);

class TypeTable {
    /** Each of `types` with `substitution` put in. */
    std::vector<const SemType *> substitute_all(const std::vector<const SemType *> &types,
                                                const Substitution &substitution);
};

// src/sema/check_internal.h
std::string spelled_args(const std::vector<const SemType *> &args);   // moved out of check_copies.cpp's namespace

struct MemberLookup {
    const NamePath *bound = nullptr;   // Bound: the bound whose trait declares the function; replaces `trait`
    // … existing fields
};

class Checker {
    void lower_trait_arguments();                          // check.cpp calls it before check_impls
    void lower_trait_list(NamePath &trait, const SemType *self);
    std::vector<std::function<void()>> *_waiting_bounds = nullptr;   // set while lower_trait_arguments runs
    std::optional<std::vector<const SemType *>> implemented_arguments(const SemType *type, const Symbol &trait);
    bool satisfies(const SemType *type, const Symbol &trait, const std::vector<const SemType *> &args);
    static bool same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b);
    void check_bounds(std::span<const TypeParam> params, const std::vector<const SemType *> &args, const Loc &loc,
                      const std::string &generic, Substitution binding = {});
    void check_replaced_arguments(const ImplInfo &impl);
    Substitution read_as(const Decl &expected, const Decl &actual);   // actual's own parameters as expected's
    bool same_bounds(const Decl &declared, const Decl &defined, const Substitution &trait);   // was static
    void infer_from_bounds(InferredTypeArgs &inferred);
    std::string undecided_reason(const InferredTypeArgs &inferred, size_t open);
};
```

Removed: `names_generic_function`, `at_generic_function`, `reject_impl_param_names`, `MemberLookup::trait`, the static `same_bounds(const std::vector<TypeParam> &, const std::vector<TypeParam> &)`, the one-argument-list `satisfies(type, trait)`, and the parse error "a trait takes no type arguments" ([parse_decl.cpp:773](../src/parse/parse_decl.cpp#L773)).

---

## Internal Structure

The table's answer, in `impls.cpp`:

```cpp
std::vector<const SemType *> TraitFunctions::arguments(TypeTable &types, const SemType *type) const {
    return types.substitute_all(impl->decl->trait.type_arg_types,
                                bind_type_params(impl->decl->type_params, impl_arguments(*impl, type)));
}

const TraitFunctions *replaced_trait(const ImplTable &table, const ImplInfo &impl) {
    const TypeFunctions *own = owned(table, impl.type);
    const TypeFunctions *shared = own != nullptr ? owned(table, own->shared) : nullptr;

    return shared != nullptr && impl.trait != nullptr ? shared->implemented(*impl.trait) : nullptr;
}
```

The pass, in `check_type.cpp`:

```cpp
void Checker::lower_trait_arguments() {
    std::vector<std::function<void()>> waiting;
    _waiting_bounds = &waiting;

    for (const ImplInfo &impl : _impls.all) {
        if (impl.trait != nullptr) {
            _module = impl.module;
            lower_trait_list(impl.decl->trait, impl_target_type(impl));
        }
    }

    for (const auto &module : _program.modules) {
        _module = module.get();
        module->ast.each_type_param_list([&](std::vector<TypeParam> &params) {
            for (TypeParam &param : params) {
                for (NamePath &bound : param.bounds) {
                    lower_trait_list(bound, _types.type_param(param));
                }
            }
        });
    }

    _waiting_bounds = nullptr;

    for (const std::function<void()> &check : waiting) {
        check();
    }

    _module = nullptr;
}

/** Lower `trait`'s arguments once, then check them against its parameters' bounds, `Self` being `self` (spec 3.3). */
void Checker::lower_trait_list(NamePath &trait, const SemType *self) {
    if (trait.sym == nullptr) {
        return;
    }

    const TraitDecl &decl = *trait.sym->trait_def;
    lower_type_args(trait.type_args, trait.type_arg_types);
    check_bounds(decl.type_params, trait.type_arg_types, trait.loc(), trait.sym->name,
                 bind_trait_params(decl, self, trait.type_arg_types));
}
```

`check_bounds`, its first lines and its error:

```cpp
    if (_waiting_bounds != nullptr) {
        _waiting_bounds->push_back([=, this, module = _module] {
            _module = module;   // satisfies records bound_impls for the module that uses the impl
            check_bounds(params, args, loc, generic, binding);
        });

        return;
    }

    for (size_t i = 0; i < params.size() && i < args.size(); i++) {
        binding[&params[i]] = args[i];
    }

    // per bound of params[i]:
    std::vector<const SemType *> required = _types.substitute_all(bound.type_arg_types, binding);
    // if !satisfies(args[i], *bound.sym, required):
    std::optional<std::vector<const SemType *>> implemented = implemented_arguments(args[i], *bound.sym);
    bool other = implemented.has_value() && !same_arguments(*implemented, required);
    error(loc, "'" + describe_type(args[i]) + "' does not satisfy the bound '" + bound.sym->name +
                   spelled_args(required) + "' of type parameter '" + params[i].name.name + "' of '" + generic + "'" +
                   (other ? ": it implements '" + bound.sym->name + spelled_args(*implemented) + "'" : "") +
                   " (spec 8.7)");
```

`satisfies` keeps its order: a type parameter, then an operator trait as C defines it, then the impl:

```cpp
bool Checker::satisfies(const SemType *type, const Symbol &trait, const std::vector<const SemType *> &args) {
    const SemType *unqualified = _types.without_quals(type);
    const OperatorTrait *row = find_operator_trait(trait);

    if (unqualified->kind != SemKind::Param && row != nullptr && satisfies_intrinsically(unqualified, row->trait)) {
        return true;    // std::ops' traits take no arguments
    }

    std::optional<std::vector<const SemType *>> implemented = implemented_arguments(unqualified, trait);
    const TraitFunctions *entry =
        unqualified->kind == SemKind::Param ? nullptr : functions_of(_impls, unqualified).implemented(trait);

    if (!implemented.has_value() || !same_arguments(*implemented, args)) {
        return false;
    }

    // then, for `entry`, as today: record bound_impls, and check the generic impl's parameters' bounds with
    // binding = bind_type_params(params, impl_arguments(*entry->impl, unqualified)), each bound's arguments put
    // through `binding`, each parameter's argument `_types.substitute(_types.type_param(param), binding)`.
}

std::optional<std::vector<const SemType *>> Checker::implemented_arguments(const SemType *type, const Symbol &trait) {
    const SemType *unqualified = _types.without_quals(type);

    if (unqualified->kind == SemKind::Param) {
        const std::vector<NamePath> &bounds = unqualified->param->bounds;
        auto bound = std::ranges::find(bounds, &trait, &NamePath::sym);

        return bound != bounds.end() ? std::optional(bound->type_arg_types) : std::nullopt;
    }

    const TraitFunctions *entry = functions_of(_impls, unqualified).implemented(trait);

    return entry != nullptr ? std::optional(entry->arguments(_types, unqualified)) : std::nullopt;
}
```

Inference, in `check_infer.cpp`. `infer_type_args` calls `infer_from_bounds(inferred)` inside its `for (bool late …)` loop, after the arguments are matched and before the loop that sets `fixed` ([check_infer.cpp:168](../src/sema/check_infer.cpp#L168)), so a parameter a bound decides is fixed before the constants:

```cpp
void Checker::infer_from_bounds(InferredTypeArgs &inferred) {
    const std::vector<TypeParam> &own = inferred.own;

    for (bool changed = true; std::exchange(changed, false);) {
        for (size_t j = 0; j < own.size(); j++) {
            for (const NamePath &bound : inferred.types[j] != nullptr ? own[j].bounds : std::vector<NamePath>{}) {
                std::optional<std::vector<const SemType *>> implemented =
                    bound.sym != nullptr ? implemented_arguments(inferred.types[j], *bound.sym) : std::nullopt;
                // A scratch inference, so a bound only fills what is open and its clashes are never recorded.
                InferredTypeArgs found{own, std::vector<const SemType *>(own.size()),
                                       std::vector<size_t>(own.size(), SIZE_MAX), std::vector<bool>(own.size()), {}};

                for (size_t k = 0; implemented.has_value() && k < implemented->size(); k++) {
                    match_type_args(_types, bound.type_arg_types[k], (*implemented)[k], found, inferred.by[j]);
                }

                for (size_t i = 0; i < own.size(); i++) {
                    if (inferred.types[i] == nullptr && found.types[i] != nullptr) {
                        inferred.types[i] = found.types[i];
                        inferred.by[i] = inferred.by[j];
                        changed = true;
                    }
                }
            }
        }
    }
}
```

`settle_type_args`' missing case ([check_infer.cpp:243](../src/sema/check_infer.cpp#L243)) writes `"no argument decides it, and " + undecided_reason(inferred, i)`. `undecided_reason` walks the decided parameters `j` and their bounds in order, and for the first bound one of whose `type_arg_types` holds own parameter `i` (a small recursive `holds` over `type_parts`, comparing `type->param` with `&own[i]`), returns the clause of the inference table above from `implemented_arguments(types[j], *bound.sym)`. Otherwise it returns `"it has no default"`.

Resolution, in `resolve.cpp`:

```cpp
/** Report a trait named with as many type arguments as it has no parameters for (spec 3.3, 8.7). */
static void check_trait_arg_count(const NamePath &path, const Symbol &trait, size_t given) {
    const std::vector<TypeParam> &params = trait.trait_def->type_params;
    check_type_arg_count(path, trait.name, params.empty() ? nullptr : &params, given);
}
```

- `resolve_impl` ([resolve.cpp:196](../src/sema/resolve.cpp#L196)): after `declare_type_params(impl.type_params)`, `resolve_type` each of `impl.trait.type_args`, then `check_trait_arg_count(impl.trait, *impl.trait.sym, impl.trait.type_args.size())` when `impl.trait.sym` is set.
- `resolve_trait` ([resolve.cpp:239](../src/sema/resolve.cpp#L239)): `push_scope()` and `declare_type_params(trait.type_params)` before the items, `pop_scope()` after.
- `declare_type_params` ([resolve.cpp:1386](../src/sema/resolve.cpp#L1386)): in the first loop, after `bound.sym` is set, report an earlier bound of the same parameter with the same `sym` (the error of _A type parameter names a trait in at most one bound_). In the second loop, before the default, `resolve_type` each bound's `type_args` and call `check_trait_arg_count` for each bound with a `sym`. Resolving the arguments after every parameter is declared lets `X: Matrix<T>` name a later `T`.
- `resolve_trait_method_path` ([resolve.cpp:1356](../src/sema/resolve.cpp#L1356)): when `path.head_type_args` is not empty, `check_trait_arg_count(path, trait, path.head_type_args.size())`. `resolve_type_args` already resolves the head's arguments before it returns for a trait ([resolve.cpp:557](../src/sema/resolve.cpp#L557)).

`Ast::each_type_param_list`, in `ast.h`, one private static template that both overloads call:

```cpp
template <typename Self, typename Visit>
static void visit_type_param_lists(Self &ast, Visit &visit) {
    for (auto &decl : ast.template all<Decl>()) visit(decl.type_params);
    for (auto &tag : ast.template all<TagDecl>()) visit(tag.type_params);
    for (auto &impl : ast.template all<ImplDecl>()) visit(impl.type_params);
    for (auto &trait : ast.template all<TraitDecl>()) visit(trait.type_params);
}
```

(Written on four lines each with braces, as the conventions lay out a loop.)

---

## Ordered Implementation Steps

1. **Tests first.** Extend `tests/project/test_impl_grid.sh` with the grid of `## Expected Behaviour` and its other cases, and create `tests/diagnostics/trait_type_parameters/` and `tests/run/trait_type_parameters/` as that section specifies. Add the format cases to `tests/format/types/main.cove` and `expected.cove`. Against the tip's compiler every new case fails, since `trait Measure<T>` does not parse; check once by hand that plan 0's own cells still pass with only the fixture's new lines removed.

2. **AST and parser.**
    - [src/parse/ast.h:628](../src/parse/ast.h#L628), `TraitDecl`: add `type_params` and `signature_end`. `TypeParam::bounds`' comment: each bound with its type arguments, which the checker's `lower_trait_arguments` lowers. `Ast`: add `each_type_param_list` (`## Internal Structure`).
    - [src/parse/parse_decl.cpp:884](../src/parse/parse_decl.cpp#L884), `parse_trait`: after the name, `if (at("<"))` read `trait->type_params = parse_type_params()` and call `reject_type_defaults` on them. Then `push_type_params(trait->type_params)`, `trait->signature_end = previous_end_loc()`, and `_trait = trait` before the items; `_trait = nullptr` and `pop_scope()` after `accept(";")`.
    - `parse_type_params` ([parse_decl.cpp:666](../src/parse/parse_decl.cpp#L666)): after each `bounds.push_back(parse_name_path())`, `if (at("<"))` set that bound's `type_args = parse_type_args()`. `close_angle` already splits the `>>` of `<X: Matrix<T>>`. Its doc comment names traits and bounds' arguments.
    - `parse_impl` ([parse_decl.cpp:772](../src/parse/parse_decl.cpp#L772)): delete the "a trait takes no type arguments" check.
    - `reject_impl_param_names` ([parse_decl.cpp:651](../src/parse/parse_decl.cpp#L651)) becomes `reject_outer_param_names(decl, outer, owner)`, message `"type parameter '" + name + "' already names a type parameter of the " + owner`. `check_generic_declaration` ([parse_decl.cpp:605](../src/parse/parse_decl.cpp#L605)) calls it with `_impl->type_params, "impl (spec 8.6)"` where it called the old one, and with `_trait->type_params, "trait (spec 3.3)"` when `ctx == DeclContext::Trait`. Its early return must not skip the trait case: return only when `decl.type_params` is empty.
    - `reject_type_defaults`' message ([parse_decl.cpp:646](../src/parse/parse_decl.cpp#L646)): "an impl's, a trait's, a trait's function's and a trait impl's function's take none (spec 8.2)". Update `tests/errors/type_default_trait/expect`, `type_default_trait_impl/expect` and `type_default_impl/expect` if they hold that part.
    - [src/parse/parser.h:34](../src/parse/parser.h#L34): `names_generic_function` becomes `names_generic` (Public API). [src/sema/collect.h:62](../src/sema/collect.h#L62) and [src/sema/collect.cpp:951](../src/sema/collect.cpp#L951): the same rename; its predicate also accepts `sym->kind == SymbolKind::Trait && !sym->trait_def->type_params.empty()`.
    - [src/parse/parser.cpp:849](../src/parse/parser.cpp#L849): `at_generic_function` becomes `at_generic_name`, calling `names_generic`; its caller at [parse_expr.cpp:615](../src/parse/parse_expr.cpp#L615) follows. `at_generic_head` ([parser.cpp:793](../src/parse/parser.cpp#L793)): `bool generic = self || path_names_type(ahead) || at_generic_name(ahead);` before `at("<", args)`.
    - [src/parse/parser_internal.h](../src/parse/parser_internal.h): the renames and `_trait`.

    Check: `grep -rn "names_generic_function\|at_generic_function\|reject_impl_param_names\|a trait takes no type arguments" src/` finds nothing.

3. **Resolution**, [src/sema/resolve.cpp](../src/sema/resolve.cpp): `check_trait_arg_count`, and the changes to `resolve_impl`, `resolve_trait`, `declare_type_params` and `resolve_trait_method_path` listed in `## Internal Structure`.

4. **Types and the table.**
    - [src/sema/types.h](../src/sema/types.h) and `types.cpp`: `bind_trait_params` beside `bind_type_params` (types.cpp:1451), and `TypeTable::substitute_all`.
    - [src/sema/impls.h:47](../src/sema/impls.h#L47) and `impls.cpp`: `TraitFunctions::arguments` and `replaced_trait` (`## Internal Structure`). `hidden_function`'s trait branch ([impls.cpp:251](../src/sema/impls.cpp#L251)) becomes `const TraitFunctions *replaced = replaced_trait(table, *function.impl); return replaced != nullptr ? replaced->find(function.name) : nullptr;`.

5. **The pass and satisfaction**, [src/sema/check_type.cpp](../src/sema/check_type.cpp), with the declarations in [src/sema/check_internal.h](../src/sema/check_internal.h) and `#include <functional>`:
    - Add `lower_trait_arguments`, `lower_trait_list` and `_waiting_bounds`; call `checker.lower_trait_arguments()` in `check_types` ([check.cpp:692](../src/sema/check.cpp#L692)) between `decide_enum_types` and `check_impls`.
    - `check_bounds` (line 243): the waiting branch, the `binding` parameter and the message (`## Internal Structure`).
    - `satisfies` (line 203) and `implemented_arguments`, and `same_arguments`. `struct_operator_type` ([check_impl.cpp:710](../src/sema/check_impl.cpp#L710)) passes `{}`.
    - `check_function_bounds` (line 273): `Substitution binding = bind_function_type_args(function, args);`, passed to both `check_bounds` calls.
    - `bound_member` (line 302): `.bound = &bound` in place of `.trait = bound.sym`.
    - Move `spelled_args` out of `check_copies.cpp`'s anonymous namespace (line 27) and declare it in `check_internal.h`.

    Check: `grep -n "satisfies(" src/sema/*.cpp` shows only three-argument calls.

6. **Conformance, bound calls and qualified calls**, [src/sema/check_impl.cpp](../src/sema/check_impl.cpp):
    - `check_impls` (line 138): for a trait impl, call `check_replaced_arguments(impl)` after `check_trait_conformance(impl)`. `check_replaced_arguments` takes `replaced_trait(_impls, impl)`; when it is not null, it compares `impl.decl->trait.type_arg_types` with `replaced->arguments(_types, impl_target_type(impl))` by `same_arguments` and reports the error of _An instance's own trait impl gives the generic impl's arguments_ at `impl.decl->trait.loc()`.
    - Add `read_as(expected, actual)`, the own-parameter map `same_signature` builds (line 218), and use it there.
    - `check_trait_function` (line 289): `Substitution trait = bind_trait_params(*impl.trait->trait_def, impl_target_type(impl), impl.decl->trait.type_arg_types);`, passed to `same_bounds(declared, defined, trait)` (line 323) and `same_signature` (line 330).
    - `same_bounds` (line 376): compare the sizes, then at each position the sets of `(bound.sym, substitute_all(bound.type_arg_types, binding))`, `declared`'s through `trait` and `defined`'s through `read_as(declared, defined)`.
    - `bound_method_call_type` (line 530): `const NamePath &bound = *found.bound; const Symbol &trait = *bound.sym;` and `Substitution outer = bind_trait_params(*trait.trait_def, self, bound.type_arg_types);`. Infer with `decl_type` put through `outer`; call `check_bounds(own, …, outer)`; then `outer.merge(bind_type_params(own, member->name.type_arg_types))` gives `member->sem`.
    - `trait_call_type` (line 596): after the function is found, when `callee->name.head_type_args` is not empty, `check_type_args` and `lower_type_args` them into a local list, and compare it with `implemented->arguments(_types, _types.without_quals(receiver->base))`; on a difference, the error of _`Tr<A>::m(p)` calls through a trait with its arguments_ at `callee->loc`, and return unknown.
    - [src/sema/check_expr.cpp:2541](../src/sema/check_expr.cpp#L2541): `found.bound->sym->name`.

    Check: `grep -rn "self_param, \|found\.trait\b\|\.trait = bound" src/sema/` finds nothing.

7. **Inference**, [src/sema/check_infer.cpp](../src/sema/check_infer.cpp): `infer_from_bounds`, its call in `infer_type_args`, `undecided_reason` with `holds`, and the missing case of `settle_type_args` (`## Internal Structure`).

8. **The index and unused imports.**
    - [src/sema/index.cpp](../src/sema/index.cpp): `bound_methods` (line 649) uses `bind_trait_params(*trait, type, bound.type_arg_types)`. The trait loop (line 964) spans to `trait.signature_end` and writes `block(trait.loc, trait.end_loc, "generic")` in `scope_blocks` (line 406) for a trait with type parameters. Delete the `type_params(…)` calls at lines 961, 994 and 1009 and write them in one loop `_module->ast.each_type_param_list([this](const std::vector<TypeParam> &params) { type_params(params); });`.
    - [src/sema/unused_imports.cpp:568-587](../src/sema/unused_imports.cpp#L568): delete the three `bounds(…)` calls, and the `Decl` loop that only made one, and call `module.ast.each_type_param_list(bounds)` once.

9. **Build and the new tests.** `flock … make PROFILE=release` and `make`. Run `tests/project/test_impl_grid.sh`, the new diagnostics, run and format tests, `test_index.sh` and `test_query.sh`, one at a time under the heavy lock.

10. **Documentation**, per `## Documentation Impact`.

11. **ARCHITECTURE.md**: stage 2 (`parse_trait`'s type parameters, `names_generic`, `at_generic_name`), stage 3 (resolution counts every list of trait arguments and rejects a trait named in two bounds), stage 4 (`lower_trait_arguments` before `check_impls`, `_waiting_bounds`, `TraitFunctions::arguments`, `implemented_arguments`, `satisfies` with arguments, `bind_trait_params`, `infer_from_bounds`, `check_replaced_arguments`) and the editor index's sentence on `bound_methods`.

12. **`std::math`.** Apply the first attempt's library change: `git -C <worktree> diff 2f2b24bc~1 2f2b24bc -- lib/std/math.cove tests/std/source/math_test.cove | git -C <worktree> apply`. Then `make PROFILE=release api-docs`, `flock … cove test` in `tests/std` with `--filter math_test`, and `tests/project/test_api_docs.sh`. Rewrite `docs/std/math.md` lines 75–76 and 93–94 for the two traits.

13. **Full run.** `make lint`, then the full `make test` once, through this repo's guarded runs. Count the size (`## Verification`).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/collect.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_infer.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `tests/project/test_impl_grid.sh` |
| Create | `tests/diagnostics/trait_type_parameters/main.cove` |
| Create | `tests/diagnostics/trait_type_parameters/expected.txt` |
| Create | `tests/run/trait_type_parameters/main.cove` |
| Create | `tests/run/trait_type_parameters/expected.txt` |
| Modify | `tests/format/types/main.cove` |
| Modify | `tests/format/types/expected.cove` |
| Modify | `tests/errors/type_default_trait/expect`, `type_default_trait_impl/expect`, `type_default_impl/expect` (if they hold the changed text) |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/traits.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `docs/conventions.md` |
| Modify | `docs/std/math.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/impls-and-traits.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/std-math.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |

---

## Expected Behaviour

### The grid

`tests/project/test_impl_grid.sh` gains five columns, C7 to C11: the five kinds of trait impl of plan 0's C2 to C6, each with trait arguments. C2 to C6 stay as they are and are the "without arguments" half. Additions to `grid.cove`, each declaration with the doc comment the API reference checks (`DOC`, `DOC x`):

```cove
/**
 * A type with a measure of type `T`.
 *
 * Example:
 * ```cove
 * long n = Point::Measure::unit();
 * ```
 */
trait Measure<T> {
    /** DOC */
    T size() const;

    /** DOC */
    static int unit();
}

impl Measure<long> for Point { long size() const { return 26; } static int unit() { return 27; } }           // C7
impl<T> Measure<T> for Box<T> { T size() const { return self.v; } static int unit() { return 37; } }      // C8
impl Measure<char> for Box<char> { char size() const { return 46; } static int unit() { return 47; } }    // C9
impl Measure<int> for IntBox { int size() const { return 56; } static int unit() { return 57; } }         // C10

/** DOC x */
T measure_of<X: Measure<T>, T>(const X *x) { return x.size(); }

/** DOC x */
long long_measure<X: Measure<long>>(const X *x) { return x.size(); }
```

`impl<T> Box<T>` gains `/** DOC */ T calls_size() const { return self.size(); }`, and `main.cove`'s `bl` becomes `{ .v = 36 }`, so the generic `size` gives 36. C11 is `impl grid::Measure<int> for struct node { int size() const { return 66; } static int unit() { return 67; } }` in `opaque.cove`. `main.cove` adds `static T local_measure<X: grid::Measure<T>, T>(const X *x) { return x.size(); }` for the index row and prints each call cell as `R<row> C<column> <value>`, casting to `int` for `%d`. The fixed-bound example's whole-file label is left off, as in plan 0's grid.

| Way the function is reached | C7 trait with arguments on a struct, `impl Measure<long> for Point` | C8 generic impl, `impl<T> Measure<T> for Box<T>`, on `Box<long> bl` | C9 an instance's own impl beside C8, `impl Measure<char> for Box<char>` | C10 a typedef of an instance as the head, `impl Measure<int> for IntBox` | C11 on a C struct's declaration, in `opaque`, on `CNode n` |
|---|---|---|---|---|---|
| R1 `x.m()` | `p.size()` 26 | `bl.size()` 36 | `bc.size()` 46 | `bi.size()` 56 | `n.size()` 66 |
| R2 `Tr::m(&x)` | `grid::Measure::size(&p)` 26 | 36 | 46 | 56 | 66 |
| R2a `Tr<A>::m(&x)` | `grid::Measure<long>::size(&p)` 26 | `grid::Measure<long>::size(&bl)` 36 | `grid::Measure<char>::size(&bc)` 46 | `grid::Measure<int>::size(&bi)` 56 | `grid::Measure<int>::size(&n)` 66 |
| R3 `T::f` | `grid::Point::unit()` 27 | `grid::Box<long>::unit()` 37 | `grid::Box<char>::unit()` 47 | `grid::IntBox::unit()` 57 | `CNode::unit()` 67 |
| R4 `T::Tr::f` | `grid::Point::grid::Measure::unit()` 27 | 37 | 47 | 57 | `CNode::grid::Measure::unit()` 67 |
| R5 bound, argument inferred | `grid::measure_of(&p)` 26, `T = long` | 36, `T = long` | 46, `T = char` | 56, `T = int` | 66, `T = int` |
| R5a bound, argument fixed | `grid::long_measure(&p)` 26 | `grid::long_measure(&bl)` 36 | none: the bound fails; diagnostics case D6 pins the error | none: likewise | none: likewise |
| R6 operator trait | none: `std::ops`' traits take no type arguments | none | none | none | none |
| R7 generic copy | none: no generic impl | `bl.calls_size()` 36 | `bc.calls_size()` 46, Box<char>'s `size` | `bi.calls_size()` 56 | none: no generic impl |
| R8 mock target | `grid::Point::grid::Measure::size`: `p.size()` 99, `p.name()` 21 | `grid::Box<long>::grid::Measure::size`: `bl.size()` 99, `bc.size()` 46 | `grid::Box<char>::grid::Measure::size`: `bc.size()` and `bc.calls_size()` 99, `bl.size()` 36 | `grid::IntBox::grid::Measure::size`: `bi.size()` 99, `bl.size()` 36 | `CNode::grid::Measure::size`: `n.size()` 99, `n.name()` 63 |
| R9 editor index | `member` `size` at `p.` is `long (const struct Point *)`; `static` `unit` at `Point::` is `int (void)` | `member` `size` at `bl.` is `long (const struct Box<long> *)`, the generic's | `member` `size` at `bc.` is Box<char>'s, `char (const struct Box<char> *)`; `static` `unit` at `Box<char>::` is Box<char>'s | `member` `size` at `bi.` is `impl Measure<int> for IntBox`'s, `int (const struct Box<int> *)` | `member` `size` at `n.` is opaque's, `int (const struct node *)`; `static` `unit` at `CNode::` is opaque's |
| R9b editor index, the trait | in `grid.cove`: a `decl` line for `T` of `Measure`, kind `typeParameter`; `Measure`'s `span` line ends its signature after `<T>`; a `block` line from `trait` to its `}`, kind `generic`; in `main.cove`, `member` `size` at `x.` in `local_measure` is `T (const X *)` | | | | |
| R10 API reference | `Point`'s Impls line gains `` [`impl Measure<long> for Point`](#impl-Measure-long-for-Point) `` after `impl Named for Point`; `Measure`'s heading is `trait Measure<T>` | `Box`'s Impls line gains `impl<T> Measure<T> for Box<T>`, `impl Measure<char> for Box<char>` and `impl Measure<int> for IntBox` | `CharBox`'s gains `impl Measure<char> for Box<char>` | `IntBox`'s gains `impl<T> Measure<T> for Box<T>` and `impl Measure<int> for IntBox` | none: the API reference documents only `lib/` |

The R10 links follow `gen_api.py`'s anchors, as plan 0's cells do; the order is the impls' order in `grid.cove`. Plan 0's R10 lines for C1, C3, C4 and C5 change with them. R9's exact `static` and `member` lines carry line and column numbers of the fixture, which the implementer writes as plan 0's cells do. A cell with no check is a `none` line with its reason, so an untested combination is visible.

### Other cases in the grid script

Checked after the grid with plan 0's `other` helper and `fails`, each in its own `cove check`, since these errors stop the build:

| Case | Result |
|---|---|
| `impl Matrix for P` | `'Matrix' takes 1 type argument, but 0 were given (spec 8.3)` |
| `impl Show<int> for P`, `trait Show` without parameters | `'Show' is not generic, so it takes no type arguments (spec 8.3)` |
| `bool f<X: Matrix>(const X *m) { return m.determinant() > 0; }` | the first row's error at the bound, and no other |
| `Matrix<float, int>::determinant(&m)` | `'Matrix' takes 1 type argument, but 2 were given (spec 8.3)` |
| `Named<int>::name(&p)` | `'Named' is not generic, so it takes no type arguments (spec 8.3)` |
| `bool g<X: Matrix<float> + Matrix<double>>(const X *m)` | `type parameter 'X' names trait 'Matrix' in two bounds (spec 8.7)` |
| `trait Tr<T, U = int> { T get() const; }` | the parse error of spec 8.2, naming "a trait's" |
| `trait Tr<T> { T get<T>() const; }` | `type parameter 'T' already names a type parameter of the trait (spec 3.3)` |
| `impl Matrix<double> for Mat2f` beside `impl Matrix<float> for Mat2f` | `implements_already`'s existing error, `'…' already implements trait 'Matrix' (spec 3.3)`: one impl per trait, whatever its arguments |

### Diagnostics: `tests/diagnostics/trait_type_parameters`

One file, every checker error in it reported in one run (`cove emit`). It declares `trait Matrix<T> { T determinant() const; }`, `typedef float<2,2> Mat2f;`, `typedef double<3,3> Mat3d;`, `impl Matrix<float> for Mat2f`, `impl Matrix<double> for Mat3d`, and the generics named below. `expected.txt` holds exactly these errors, at the places named:

| # | Source | Error |
|---|---|---|
| D1 | `trait Ordered<T: ops::Ord> { T key() const; }`, `impl Ordered<Point> for Item`, `Point` not `Ord` | at the impl's `Ordered`: `'struct Point' does not satisfy the bound 'Ord' of type parameter 'T' of 'Ordered' (spec 8.7)` |
| D2 | `T low<X: Ordered<T>, T>(const X *x)` | at the bound: `'T' does not satisfy the bound 'Ord' of type parameter 'T' of 'Ordered' (spec 8.7)` |
| D3 | `trait Picker<T> { U pick<U: Holder<T>>(U a) const; }`, `impl Picker<int> for Item { U pick<U: Holder<long>>(U a) const … }` | `'pick' does not match trait 'Picker': its type parameters or their bounds differ (spec 3.3, 8.7)` |
| D4 | `struct Grid<T, X: Holder<T> = Stack<int>> { X cells; }` | at `X`: `'struct Stack<int>' does not satisfy the bound 'Holder<T>' of type parameter 'X' of 'Grid': it implements 'Holder<int>' (spec 8.7)` |
| D5 | `struct Box<T: Tr<int>> { T v; }`, `impl Tr<Box<Xs>> for Xs` | at `Box<Xs>`: `'struct Xs' does not satisfy the bound 'Tr<int>' of type parameter 'T' of 'Box': it implements 'Tr<struct Box<struct Xs>>' (spec 8.7)`, and no other error |
| D6 | `invertible(&d)`, `Mat3d d`, `bool invertible<X: Matrix<float>>(const X *m)` | `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'invertible': it implements 'Matrix<double>' (spec 8.7)` |
| D7 | `scaled(&d, k)`, `float k` | the same error for `'scaled'` |
| D8 | `both(&a, &d)` | the same error for `Y` of `'both'`; no clash between arguments 1 and 2 |
| D9 | `same(&p)`, `impl Pair<int, long> for Point` | `'struct Point' does not satisfy the bound 'Pair<int, int>' of type parameter 'X' of 'same': it implements 'Pair<int, long>' (spec 8.7)`; no clash |
| D10 | `total(&q)`, `struct Q` without impls | `cannot infer type parameter 'T' of 'total': no argument decides it, and 'struct Q', the type of 'X', does not implement trait 'Matrix'; write the type arguments after its name, as in 'total<struct Q, int>(…)' (spec 8.3)` |
| D11 | `pointed(&st)`, `Stack<int> st` | `cannot infer type parameter 'T' of 'pointed': no argument decides it, and 'struct Stack<int>', the type of 'S', implements 'Holder<int>', which does not match 'Holder<T *>'; write … (spec 8.3)` |
| D12 | `Matrix<double>::determinant(&a)`, `Mat2f a` | `'float<2,2>' implements 'Matrix<float>', not 'Matrix<double>' (spec 3.4)` |
| D13 | `int n = m.determinant();` in `total`'s body | spec 8.4's error: `T` converts only to and from itself |
| D14 | `impl<T> Measure<T> for Stack<T>` and `impl Measure<int> for Stack<char>` | at the second impl's `Measure`: `'struct Stack<char>' implements 'Measure<int>', but the generic impl it replaces gives 'Measure<char>' (spec 8.6)` |
| D15 | `Grid<long, Stack<int>> h;` beside D4 | `'struct Stack<int>' does not satisfy the bound 'Holder<long>' of type parameter 'X' of 'Grid': it implements 'Holder<int>' (spec 8.7)` |

D5 is the case the first attempt reported as one it "cannot decide". D8, D9 and D11 are its review's defects of a false clash and a wrong cause; D1 to D15 hold no second error after a first one.

### Run: `tests/run/trait_type_parameters`

`main.cove` prints one line per case, and `expected.txt` holds them:

| Case | Prints |
|---|---|
| `get(&s)`, `T get<S: Holder<T>, T>(const S *s)`, `impl<T> Holder<T> for Stack<T>`, `Stack<int> s` with first item 7 | `7`, an `int` |
| `outer(&d)`, `U outer<Y: Matrix<U>, U>(const Y *m) { return total(m); }`, `Mat3d d` with determinant 2 | `2.0`, a `double` |
| `scaled(&d, 2)` | `T = double`; `2.0 * determinant` |
| `top(&item)`, `trait Ordered<T: ops::Ord>`, `impl Ordered<int> for Item`, `T top<X: Ordered<T>, T: ops::Ord>` | the item's key |
| `item.pick(s)`, `impl Picker<int> for Item { U pick<U: Holder<int>>(U a) const … }` | conforms and runs |
| `Matrix<double>::determinant(&d)` | `2.0` |
| `struct Box<T: Tr<int>>` with `impl Tr<int> for Xs`, `Box<Xs> b` | accepted; `b.v.get()` |

### Format: `tests/format/types`

`trait Measure<T> {`, a bound `X: Measure<T>`, `<X: Measure<T>>` closing on `>>`, and `Measure<long>::size(&p)` keep their spacing: no space before `<`, none inside the brackets, one after `,`.

### Tests that change

- `tests/project/test_impl_grid.sh`: plan 0's R10 lines for C1, C3, C4 and C5 gain the new impls, and `bl` is `{ .v = 36 }`.
- `tests/std/source/math_test.cove`: `math::FloatVector` and `math::DoubleVector` become `math::Vector<float>` and `math::Vector<double>`, and a test reads a determinant's type from the matrix's impl (the first attempt's lines).
- `tests/errors/type_default_*`: the message's new part, where they hold it.
- `docs/api/`: regenerated. `std/math.md` loses the `Double…` traits, and the matrix and vector pages' impl lines name `Vector<float>` and the others.

Any other test that fails is a defect of the implementation, unless its expectation contradicts a case above; record such a test in Implementation Notes.

All cases are checked by `make test`. Only hover and completion in VS Code need a look by hand, and they read the same index lines as R9.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- No old entry point is left:

    ```sh
    grep -rnE 'names_generic_function|at_generic_function|reject_impl_param_names|a trait takes no type arguments' src/ ARCHITECTURE.md   # nothing
    grep -rnE '\{&[a-z_.>-]*self_param, |found\.trait\b|\.trait = bound' src/sema/                                                     # nothing
    grep -rn 'FloatVector\|DoubleVector\|FloatMatrix\|DoubleMatrix' lib/ tests/ docs/std docs/api .agents/ssot                     # nothing
    ```

- Size, from the worktree, against the commit the branch starts from:

    ```sh
    base=a2f0f4af
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # added code, at most 320
    git diff $base -U0 -- src/ | grep '^-[^-]' | grep -vE '^-\s*(//|/?\*|$)' | wc -l    # removed code; added − removed at most 240
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 520
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 450
    ```

- The grid, diagnostics, run and format tests of `## Expected Behaviour` pass, and so does all of `make test`.
- `make api-docs` leaves no diff once the regenerated pages are committed.
- Manual: in VS Code, completion inside `trait Measure<T> { … }` offers `T`, and after `x.` in `local_measure` offers `size` typed `T (const X *)`; hover on `Measure` shows `trait Measure<T>`.

---

## Documentation Impact

- **[docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md)**:
    - 3.3: `trait Tr<T, U> { … }` declares type parameters, type names in its declarations, which may have bounds (8.7) and take no default (8.2). `impl Tr<A, B> for X` gives one type argument (8.3) per parameter, a generic impl's own parameters included, and none to a trait without parameters. Its functions match the trait's with `Self` replaced by `X` and each parameter by its argument. A type implements a trait at most once, whatever the arguments: `impl Matrix<double> for Mat2f` beside `impl Matrix<float> for Mat2f` is an error. A trait function's own type parameter is not named like one of the trait's.
    - 3.4: a row `Tr<A>::m(p, args)`: as `Tr::m`, and the type `p` points to must implement `Tr<A>`, with the D12 error. `T::Tr::f` takes no trait arguments: `T` picks the impl.
    - 3.6: the names do not spell a trait's arguments, since a type has one impl of a trait.
- **[docs/spec/8-generics.md](../docs/spec/8-generics.md)**:
    - 8.2: a trait's type parameters take no default, in the list and the table's row; a row for `struct Grid<T, X: Holder<T> = Stack<int>>` (D4).
    - 8.3: a trait with type parameters is named with all of its arguments in an impl head, a bound and before `::`. `<` after a name in an expression also starts type arguments for a trait with type parameters. Inference gains the bullet **Bounds** with the inference table of `## Architecture Decisions` and the rule that a bound fills only what is open. The errors table gains the two clauses of `undecided_reason`.
    - 8.6, Hiding: an instance's own impl of a trait gives the arguments the generic impl gives the instance (D14).
    - 8.7: a bound names a trait with its arguments, `X: Matrix<float>`, `X: Matrix<T>` with `T` any type parameter in scope; a type parameter names a trait in at most one bound. Satisfaction: a type implements `Tr<A…>` when its impl's arguments, a generic impl's put through the instance's, or its bound's, are `A…`; the satisfaction table gains the rows of `## Architecture Decisions`. Where bounds are checked: a list given to a trait is checked against the trait's parameters' bounds, at the impl head and at the bound. Calling a bound's methods: the declaration with `Self` as `T` and the trait's parameters as the bound's arguments. Trait functions with type parameters: a bound is compared with its arguments (D3).
- **[docs/rationale/traits.md](../docs/rationale/traits.md)**: a second example, a trait with a type parameter and a generic over it, with its generated C from `cove emit`; Why (one trait for several element types, the arguments a function of the type, so a call infers them), Cost (none: the names do not change and a copy is made per type, as for any generic), Not chosen (associated typedefs, the user's decision of 2026-12-20; several impls of one trait per type, as Rust's `Add<Rhs>`).
- **[docs/tour.md](../docs/tour.md)**, section 8, "Bounds and operators": a short paragraph and fragment, `trait Measure<T>`, an impl, and `T total<X: Measure<T>, T>` called as `total(&r)`.
- **[README.md:68](../README.md#L68)**: "Traits: compile-time contracts, which may take type parameters, `trait Vector<T>`, checked by the compiler".
- **[docs/conventions.md](../docs/conventions.md)**, near line 418: a trait whose impls differ only in a type takes it as a type parameter, `trait Vector<T>`, not one trait per type; where a function's contract or cost differs by argument, its doc comment states each, the first argument's first ("In `float`, …; in `double`, …").
- **[docs/std/math.md](../docs/std/math.md)**, lines 75 and 93: `Vector<T>`, implemented as `Vector<float>` by `Vec2f` to `Vec4f` and `Vector<double>` by `Vec2d` to `Vec4d`, so a generic takes `<V: math::Vector<float>>` or reads the element type, `<V: math::Vector<T>, T>`; `Matrix<T>` likewise.
- **[docs/build/editor-index.md](../docs/build/editor-index.md)**: line 126, a type parameter's members are its bounds' methods "with the parameter for `Self` and the bound's arguments for the trait's parameters"; line 282, a trait with type parameters has a `generic` block from `trait` to its `}`.
- No change to [docs/from-c.md](../docs/from-c.md): its table lists C that a port must rewrite, and its names table is unchanged, since names do not spell trait arguments.
- **`.agents/ssot/`**:
    - `impls-and-traits.md`: the user's decisions (trait type parameters; associated typedefs rejected; one impl per trait whatever its arguments; `Tr<A>::m(p)` works), and this plan's choices: counts in resolution, every list lowered before any bound is checked, `TraitFunctions::arguments`, a replacing impl gives the generic's arguments, one bound per trait per type parameter. Known gap: `T::Tr<A>::f` is a parse error, since `T` already picks the impl.
    - `bounds-and-operator-traits.md`: satisfaction by arguments, the "it implements" clause, a default's bound checked with the other parameters as themselves.
    - `generics.md`: inference from bounds, filling only what is open, after each pass; the reason computed when the error is written.
    - `std-math.md` lines 3–4, 75, 91, 128–129 and `README.md`'s index lines for impls-and-traits and std::math: `Vector<T>` and `Matrix<T>`.
- **`docs/api/`**: regenerated.

---

## Potential Challenges

- **A waiting check runs with another `_module`.** Each closure saves `_module` and sets it back, since `satisfies` records `bound_impls` for the module that uses the impl.
- **`lower_type_args` lowers a list once, testing `out.empty()`.** The pass is the first to lower trait lists, so later readers find them filled; an empty list stays empty and is never lowered again, which is correct for a trait without parameters.
- **`each_type_param_list` and index order.** Index records keep the first line written at each offset; a type parameter's name has only its own `decl` line, so writing them in one loop changes no output.
- **The early return of `check_generic_declaration`** skips a function without type parameters of its own outside a generic impl; it must still reach `reject_outer_param_names` for a trait's function that has some.
- **`at_generic_head` now accepts a generic function's name too.** `max<int>::x` was a parse error and becomes a resolution error; no valid program changes.
- **`satisfies` and plan 0's advisory.** `impl_arguments` gives a generic impl no arguments only for the generic's own tag type, which no type argument can be; binding through `substitute` keeps that case harmless.[^advisory]
- **The math diff.** If `git apply` refuses, the base's `math.cove` has moved since 2f2b24bc; make the same change by hand, trait by trait.

---

## Critical Files

- [src/sema/impls.h](../src/sema/impls.h) and [impls.cpp](../src/sema/impls.cpp): `TraitFunctions`, `impl_arguments`, `hidden_function`, the precedent.
- [src/sema/check_type.cpp:137-310](../src/sema/check_type.cpp#L137): `lower_named`, `satisfies`, `check_bounds`, `bound_member`.
- [src/sema/check_impl.cpp:138-390](../src/sema/check_impl.cpp#L138) and [:520-690](../src/sema/check_impl.cpp#L520): `check_impls`, conformance, `same_bounds`, bound and qualified calls.
- [src/sema/check_infer.cpp](../src/sema/check_infer.cpp): `match_type_args`, `infer_type_args`, `settle_type_args`.
- [src/sema/resolve.cpp:196-250](../src/sema/resolve.cpp#L196), [:540-620](../src/sema/resolve.cpp#L540), [:1356-1400](../src/sema/resolve.cpp#L1356).
- [src/parse/parse_decl.cpp:600-790](../src/parse/parse_decl.cpp#L600) and [:884](../src/parse/parse_decl.cpp#L884); [src/parse/parser.cpp:785-870](../src/parse/parser.cpp#L785).
- [tests/project/test_impl_grid.sh](../tests/project/test_impl_grid.sh): plan 0's grid, extended here.
- [docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md) (3.3, 3.4) and [docs/spec/8-generics.md](../docs/spec/8-generics.md) (8.2, 8.3, 8.6, 8.7).
- The first attempt, reference only: `.worktrees/trait-type-parameters/plans/implemented/trait-type-parameters.md` (its Implementation Notes list the defects this design prevents) and its commits 957f2445 and 2f2b24bc.

---

## Non-Goals

- **`ops::Float`, constants of `T`, `T<N>` and `T<C,R>`:** plan 2. A body generic over both precisions can call a bound's methods and return their results, but cannot compute with `T` until then.
- **Family impls on vector and matrix types, per-function hiding and one body for `std::math`'s twins:** plans 3 and 4. The twelve `std::math` impls stay.
- **Associated typedefs and several impls of one trait per type:** decided against (user decisions, 2026-12-20).
- **`T::Tr<A>::f`:** stays the parse error it is ("expected an expression, found 'float'"), recorded as a known gap. `T` already picks the impl, and `T::Tr::f` reaches it.
- **Inference for generic structs from their bounds:** only calls infer (spec 8.3).
- **C names, mocks' targets and the index's containers** do not spell trait arguments, since a type has one impl of a trait.

---

## Addendum: Readers on the base

| Rule | File and line | Change |
|---|---|---|
| A | check_type.cpp:203-238 `satisfies` | three arguments; a type parameter through `implemented_arguments`; compare lists |
| A | check_type.cpp:243 `check_bounds` | `binding`, required arguments, the "it implements" clause, the waiting branch |
| A | check_impl.cpp:710 `struct_operator_type` | passes `{}` |
| A | check_impl.cpp:596 `trait_call_type` | compares a written list |
| A | check_infer.cpp:109, :186 | `infer_from_bounds`, `undecided_reason` |
| A | index.cpp:649 `bound_methods` | the bound's arguments |
| A | collect_impls.cpp:274 `implements_already` | none: one impl per trait whatever its arguments |
| B | check_impl.cpp:330, :565, :575; index.cpp:653 | `bind_trait_params` |
| C | check_impl.cpp:376 `same_bounds`; check_type.cpp:207 | bounds with arguments; one bound per trait (resolve.cpp:1391) |
| D | parse_decl.cpp:884 `parse_trait`, :651; resolve.cpp:239; index.cpp:961, :994, :1009, :406; unused_imports.cpp:568-587 | trait scopes; `each_type_param_list` |
| E | collect.cpp:951; parser.cpp:849, :793; parse_expr.cpp:615 | `names_generic`, `at_generic_name` |
| F | impls.cpp:244 `hidden_function`; check_impl.cpp:138 | `replaced_trait`, `check_replaced_arguments` |
| G | check_type.cpp:153 through `check_bounds` | waits during `lower_trait_arguments` |

## Addendum: Size

Estimated code lines, by the `## Verification` formula, braces on lines of their own included:

| Part | Added | Removed |
|---|---|---|
| `ast.h`: `TraitDecl` fields, `each_type_param_list` | 18 | 0 |
| Parser: `parse_trait`, bound arguments, `reject_outer_param_names`, `_trait`, the renames, the deleted check | 28 | 16 |
| `collect.cpp`, `collect.h`: `names_generic` | 7 | 5 |
| `resolve.cpp`: counts, trait scope, bound arguments, one bound per trait | 25 | 0 |
| `types.h`, `types.cpp`: `bind_trait_params`, `substitute_all` | 14 | 0 |
| `impls.h`, `impls.cpp`: `TraitFunctions::arguments`, `replaced_trait` | 16 | 4 |
| `check_type.cpp`: the pass, `check_bounds`, `satisfies`, `implemented_arguments`, `same_arguments` | 70 | 20 |
| `check_impl.cpp`: `check_replaced_arguments`, `read_as`, `same_bounds`, conformance, bound and qualified calls | 50 | 22 |
| `check_infer.cpp`: `infer_from_bounds`, `undecided_reason`, `holds` | 42 | 1 |
| `check_internal.h`, `check.cpp`, `check_expr.cpp`, `check_copies.cpp` | 18 | 4 |
| `index.cpp`, `unused_imports.cpp` | 12 | 10 |
| **Total** | **≈ 300** | **≈ 82** |

The first attempt added 285 code lines without the qualified call, and 314 with it. This plan is about as large: its lazy lowering, in-progress guard, count checks in the checker and recorded reasons (about 80 lines) are gone, and the pass, the counts in resolution, the replacing impl's check, `each_type_param_list` and the trait's `generic` block take their place.

## Notes

[^precedent]: Searched for how a type's trait impl is already answered and how a generic impl's parameters are bound for a type: `TypeFunctions::implemented` with `TraitFunctions::find` and `scope_of`, and `impl_arguments`, all from plan 0. A trait's arguments are a fact of the impl, bound per type as its functions' types are, so a member of `TraitFunctions` that binds them with `impl_arguments` is the same idiom. Storing lowered arguments in `TraitFunctions` was rejected: an instance without impls of its own has no entry (it reads its generic's), so the arguments for each instance must be bound when read anyway, and the head's list already has its place, `NamePath::type_arg_types`.

[^order]: The first attempt lowered each list lazily on first use, which let a list be asked for while it was being lowered; its guard then had to report an error or return a partial list, and one review round found that it returned the partial list silently. Lowering every list in one pass at the start of checking, as `check_impls` already runs before every body "so conformance errors come first" and `decide_enum_types` before both, removes the question: when a check runs, every list it may read exists. Deferring only the bound checks keeps lowering itself unchanged.

[^cannot-decide]: The user's decision kept "Cove reports that it cannot decide" for a trait argument whose bounds need the same list. With the pass, that check reads a finished list and answers exactly (D5). Checking stays finite: a satisfaction check recurses only into the type arguments of an instance, which are smaller than the instance. The report asks the user to confirm that the error goes.

[^one-bound]: A type parameter with two bounds naming one trait would need `satisfies` to accept either list and inference to pick one, a rule per case. With one impl per trait per type, such a parameter can only be satisfied when both lists are equal, which makes the second bound redundant. Rejecting it gives every type, parameter or not, at most one list per trait, so `implemented_arguments` has one answer.

[^default]: A default names no type parameter (spec 8.2: it is read in collection, which cannot read one), so a default can satisfy a bound naming another parameter only for one value of that parameter. The first attempt skipped the declaration's check for such a default, a rule for one case. Checking it with the other parameters as themselves needs no code, and its error is true: the default does not satisfy the bound for every `T`.

[^replaced]: The first attempt let `impl Measure<int> for Box<char>` stand beside `impl<T> Measure<T> for Box<T>`. A generic body checked against the generic impl, such as `calls_size` returning `T`, would then call Box<char>'s `size` returning `int` where its copy expects `char`, and the C compiler or a wrong value would be the first sign. This is the trait-impl counterpart of the signature check spec 8.6 makes for an instance's inherent functions. A C struct's definition cannot replace its declaration's trait impl (`implements_already` reports a second impl there), so only instances reach the check.

[^math]: `git diff f7b2f2ec a2f0f4af -- lib/std/math.cove tests/std/source/math_test.cove docs/std/math.md` is empty: the first attempt's base and this one hold the same files, so its diff applies as it is. Its doc-comment merge follows `docs/conventions.md`'s rule that a trait function's `Cost:` states the cost of each impl of the library; the alternative, a doc comment on each `double` impl function that differs, would repeat each text three times.

[^advisory]: Plan 0's review noted that `satisfies` skips a generic impl's bounds when `impl_arguments` is empty. That happens only for the generic's own tag, which `Box::` names while typing and which no type argument, impl head or receiver can be: lowering `Box` without arguments gives unknown. Binding each parameter through `substitute`, which leaves an unbound parameter as itself, makes that case check the impl's parameters against their own bounds, which they satisfy, and keeps every reachable case exact. Trait arguments add nothing to it, since they are bound by the same `impl_arguments`.

## Implementation Notes

- **Pending user review: the "cannot decide" error.** The planner's question 1 — drop the first attempt's error "these type arguments are needed to check the bounds of the types they name, which Cove cannot decide" in favour of the exact error — chose to drop it, as the plan recommends, because with every list lowered by `lower_trait_arguments` before any bound check runs, the check reads a finished list: D5 reports `'struct Xs' does not satisfy the bound 'Tr<int>' of type parameter 'T' of 'Box': it implements 'Tr<struct Box<struct Xs>>' (spec 8.7)` and nothing else.
- **Pending user review: the three plan-choice rules.** The planner's question 2 — accept counts in resolution, one bound per trait per type parameter, and a replacing impl giving the generic impl's arguments — chose to accept all three, as the plan recommends, because each gives every reader one complete answer (`implemented_arguments` has one list per type and trait) and each error is exact. Recorded as plan choices in `.agents/ssot/impls-and-traits.md`.
- **Pending user review: `T::Tr<A>::f`.** The planner's question 3 — chose to keep it the known gap it is (the parse error "expected an expression, found …"), as the plan recommends, because `T` already picks the impl and `T::Tr::f` reaches it. Recorded under Known gaps in `.agents/ssot/impls-and-traits.md`.
- **Pending user review: size.** The plan's budget is 320 added code lines and 240 net by the Verification formula; the branch adds 371 and removes 101 (net 270), 568 added lines in all against 520, and `tests/` adds 619 lines against 450, after the audit's fixes. The code is the plan's design throughout; the overrun is spread over the parts the Addendum estimates (the pass, `satisfies` and `check_bounds` in `check_type.cpp` 88 against 70, inference 51 against 42, `each_type_param_list` 25 against 18), and `tests/` is over because the grid's 50 new cells, its doc markers and its nine other cases take more lines than estimated. Chose to keep the plan's design rather than cut a check, because no part repeats another.
- `names_generic` is true for every trait, not only one with type parameters: the plan's other case `Named<int>::name(&p)` must give the count error `'Named' is not generic, so it takes no type arguments (spec 8.3)`, which needs the parser to read `<int>` before `::` as a trait's arguments for a trait without parameters too. A trait's name is no value, so `<` after it never compares; spec 8.3 and ARCHITECTURE.md say "a generic function or a trait".
- `hidden_function` and `replaced_trait` both start from the shared symbol's entry of an impl's type; that lookup is one function, `shared_of` in `impls.cpp`, which both call, rather than two copies of the two lines. `hidden_function`'s trait branch now comes first and calls `replaced_trait`.
- `infer_from_bounds` and `undecided_reason` loop over each parameter's bounds and skip an undecided one, where the plan's sketch looped over `decided ? bounds : std::vector<NamePath>{}`, which copies the bounds on every pass. `holds` is a function of the anonymous namespace of `check_infer.cpp`, since C++20 has no recursive lambda without a helper.
- The grid's R10 cell for C10: `IntBox`'s Impls line lists `impl Measure<int> for IntBox` and not `impl<T> Measure<T> for Box<T>`, which its own impl hides, as plan 0's rule (`add_unhidden`) already leaves `impl<T> Named for Box<T>` out of `CharBox`'s line; the plan's table said it gains both. `Box`'s line gains all three, as the plan says.
- The grid's doc markers take the return type, `/** DOC -> T */` and `/** DOC x -> long */`, since the API reference checks that a function's `Returns:` item names its type; `/** DOC */` and `/** DOC x */` still give `int`. The mock tests compare with `test::equal<char>` and `test::equal<long>`, the type the mocked function returns, since `equal`'s parameters are `[[exact]]`, and the printed cells cast to `int` for `%d`.
- The run test is the first attempt's `tests/run/trait_type_parameters`, which covers the plan's run cases but one, with `struct Box<T: Tr<int>>`, `impl Tr<int> for Xs` and `b.v.get()` added for it. The format test adds `Pick<int>::pick(c)` for the qualified call's spacing.
- Steps 1 and 9: plan 0's grid cells pass with the extended fixture, their line numbers in `grid.cove` moved by the new declarations. Targeted checks run: the grid, `test_index.sh`, `test_query.sh`, `test_api_docs.sh` and `test_vscode.sh`, the run, diagnostics, errors and format cases whose names touch traits, generics, bounds, inference, impls and operators (106), `cove test --filter math_test` in `tests/std` (124 passed), `cove fmt --check --libraries` on a copy of `tests/std`, `gen_api.py --check` and `--examples`, the whole-file blocks of each changed document, and the website's strict build. The full `make test` is left to the end of the redo chain (user decision, 2026-12-21).
- Audit round 1, `same_bounds`: argument lists are compared in one place, `same_arguments`, where an unknown, an earlier error's, matches anything; `same_bounds` compared sets of `(trait, arguments)` with `==` and so gave a second, wrong-cause error after `'void' cannot be a type argument`. It now matches, per parameter, as many bounds, each declared bound with a defined bound of the same trait and `same_arguments` lists, which is a set comparison because a parameter names each trait once. The diagnostics test pins it with `Chooser`.
- Audit round 1, the fitting message: a parameter a bound decided records the decided parameter and the bound's trait in `InferredTypeArgs::via`, and the 7.13 ending names the decided type and what it implements the trait with, "from 'struct Stack<int>', the type of 'S', which implements 'Holder<int>'", in `undecided_reason`'s words, where it named the decided parameter's argument as if it gave the type; it holds for a type parameter, which implements the trait by its bound and has no impl (round 2). Spec 8.3's sentence on the ending says so. Round 3 found no BLOCKING item; its advisories (store the implemented list in `via` rather than look it up again, one helper for the "implements" phrase, now in five places) are left. The diagnostics test pins it with `plus`, called with a `Stack<int>` and from the generic `added`.
- Audit round 1, advisories taken: `tests/diagnostics/unused_imports` pins a trait parameter's bound (`tkey`) and a bound's argument (`targ`) as uses of their modules; the README line reads "compile-time contracts, which may take type parameters, …, checked by the compiler"; `own_members`'s comment names the bound's arguments. Left: `satisfies`'s second lookup of the entry, the hand-built "implements" phrase in four places, `undecided_reason` printing a generic impl's bound as written, and the grid's R5a cells, which the plan wrote.
