# Type-Parameter Defaults — Implementation Plan

## Overview

The trailing type parameters of a generic struct or a generic function may take a default: `struct Pool<T, I: Index = uint32_t> { … }` and `Ref<T, I> ref<T, I: Index = uint32_t>(const T *p)` in an inherent impl. A written type argument list may then stop before them. `Pool<int>` is `Pool<int, uint32_t>`, the same type with the same C name, `struct box__Pool__int__unsigned_int`. `arena.ref<Item>(p)` calls `ref<Item, uint32_t>`, the same copy as `arena.ref<Item, uint32_t>(p)`. Every place that names an instance or a copy takes the defaults: a type name, `Self` in an impl on one instance, an impl head on one instance (`impl Pool<char>`), the struct's arguments before `::` (`Pool<int>::new()`), a call by name (`width<char>()`) and a member call (`s.ref<int>(p)`). A generic impl still lists every parameter, `impl<T, I: Index> Pool<T, I>`. This plan is the compiler half of the defaults. Plan `type-argument-inference` builds on it next, letting a call leave out its whole list. Plan `std-link-widths` then uses both for std's `Pool`, `Handle` and `Ref`.

The work touches four stages. The parser reads `= type` after a type parameter ([src/parse/parse_decl.cpp:517](src/parse/parse_decl.cpp#L517)). Collection lowers each default once, as an impl head's type argument is lowered ([src/sema/lookup.cpp:174](src/sema/lookup.cpp#L174)). One helper, `fill_type_defaults`, then appends the defaults a use leaves out wherever arguments are lowered. Resolution counts the arguments against a range and resolves each default for the index. The checker checks each default against its parameter's bounds at the declaration ([src/sema/check.cpp:419](src/sema/check.cpp#L419), [src/sema/check.cpp:142](src/sema/check.cpp#L142)).

**Budget:** at most 140 added lines of code under `src/` (240 with comments and blank lines), counted by the formula in `## Verification`. About 20 lines are changed in place, which the formula counts as added. At most 280 added test lines. Extending defaults to functions grew the budget by 30 code lines (from 110) and 50 lines in all (from 190), and the tests by 80 lines (from 200).

---

## Decisions made by the user

Recorded in [.agents/ssot/generics.md](.agents/ssot/generics.md) ("Type-parameter defaults" and "Type-argument inference"), [.agents/ssot/pools.md](.agents/ssot/pools.md) ("Link widths from the start") and [.agents/ssot/memory.md](.agents/ssot/memory.md) ("Arena links"), from [research/relative-pointers.md](research/relative-pointers.md) sections 8.3 (spelling option A) and 10:

- 2026-12-16: type-parameter defaults are no longer deferred. std's link types need them.
- 2026-12-16: the width of a link is a defaulted type parameter, `Pool<T, I: Index = uint32_t>`, so `Pool<T>` keeps meaning the 32-bit form and only a large structure writes `Pool<Item, uint64_t>`.
- 2026-12-17: inference of type arguments from a call's arguments is no longer deferred. Generic functions, impl functions included, may have trailing type-parameter defaults too (`ref<T, I: Index = uint32_t>(const T *p)`). A type parameter no argument decides takes its default. Type arguments are still written all or none. Inference itself is plan `type-argument-inference`, after this one and before `std-link-widths`.
- Integer parameters and specialisation stay deferred.

Every other choice below is this plan's, open to change.

---

## Architecture Decisions

### A default is lowered once, as an impl head's type argument is

A default is a type an impl on one instance could name as its type argument: a built-in type, a struct, a typedef, a pointer or an instance, qualifiers allowed. It is read in its generic's module by `head_type`, the lowering that impl heads and `typedef_head_type` use ([src/sema/lookup.cpp:123](src/sema/lookup.cpp#L123), [src/sema/lookup.cpp:159](src/sema/lookup.cpp#L159)). The result is kept on the `TypeParam` as a `SemType`. Each use appends these `SemType`s; nobody lowers the default's `Type` again in another module.[^head-lowering]

The precedent is `typedef_type`: a Cove typedef is read in its own module, and a typedef that contains itself stops. `type_default` reads a default the same way and keeps the result. It marks the parameter read before reading it, so a default that leads back to itself reads as null, the way `typedef_type`'s `expanding` list stops a typedef.[^memo-guard]

### One helper fills the defaults wherever arguments are lowered

`fill_type_defaults(generic, args, types)` takes a generic struct or function `generic` and the arguments lowered for it. It appends the defaults of the parameters they leave out, and returns true only when the list then fits the parameters, every default lowered. Its six callers are the places that turn written arguments into an instance or a copy:

| Caller | Stage | Use it serves |
| --- | --- | --- |
| `named_head_type` ([src/sema/lookup.cpp:174](src/sema/lookup.cpp#L174)) | collection | `impl Pool<char>`, `typedef Pool<int> P;` then `impl P`, a default naming `Pool<int>` |
| `Resolver::resolve_type_path` ([src/sema/resolve.cpp:1139](src/sema/resolve.cpp#L1139)) | resolution | finding the impls of `Pool<int>` in `Pool<int>::new()` |
| `Checker::type_arguments` ([src/sema/check_type.cpp:171](src/sema/check_type.cpp#L171)) | checker | every type name, `Self` in an impl on one instance |
| `Checker::generic_function_type`, head ([src/sema/check_expr.cpp:838](src/sema/check_expr.cpp#L838)) | checker | the struct's arguments of `Pool<int>::new()` |
| `Checker::generic_function_type`, own | checker | a call by name, `width<char>()`, `Self::make<int>()` |
| `Checker::generic_call_type` ([src/sema/check_impl.cpp:465](src/sema/check_impl.cpp#L465)) | checker | a member call, `s.ref<int>(p)` |

After these, every later step sees a full argument list: bounds, instance tags, C names, copies, the backend and the index. `NamePath::type_args` keeps the arguments as written.[^written-kept]

### A written list may stop before the defaults, for functions as for structs

A function's written type arguments follow the struct rule: the list gives every parameter before the first default, then any number of the defaulted ones, in order. `width<char>()` is `width<char, uint32_t>()`, and `s.ref<int>(p)` is `s.ref<int, uint32_t>(p)`. A call that writes no list stays an error in this plan. Plan `type-argument-inference` adds that case, inferring what the arguments decide and taking the defaults for the rest. A written list is never completed by inference, so type arguments stay all or none.[^function-lists]

| Declaration | Call | Means |
| --- | --- | --- |
| `size_t width<T, I = uint32_t>()` | `width<char>()` | `width<char, uint32_t>()`, copy `box__width__char__unsigned_int` |
| the same | `width<char, uint64_t>()` | copy `box__width__char__unsigned_long` |
| `Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const` in `impl Store` | `s.ref<int>(p)` | `s.ref<int, uint32_t>(p)`, a `Ref<int, uint32_t>` |
| the same | `s.ref(p)` | error: `'ref' takes 1 to 2 type arguments, but 0 were given (spec 8.6)` until plan `type-argument-inference` |

### Where defaults are allowed

- A generic struct's type parameters, and a generic function's own type parameters where the function is declared at file scope or in an inherent impl, generic or not, take defaults.
- An impl's type parameters, and the type parameters of a function declared in a trait or defined in a trait impl, take none. That is a parse error.[^where-defaults]
- The first type parameter takes none, so a generic is still named, and a generic function still called, with at least one type argument (spec 8.3). `Pool` alone and `width()` stay errors.[^not-first]
- After a parameter with a default, every later one has one.
- A default names no type parameter, its own generic's or an enclosing impl's, and does not lead back to itself, directly or through another default.[^no-params]

| Declaration | Result |
| --- | --- |
| `struct Pool<T, I: Index = uint32_t>` | accepted |
| `struct Map<K, V, H = Hasher, A = Heap *>` | accepted: `Map<int, int>`, `Map<int, int, Mine>` and all four |
| `T id<T, U = int>(T x)`, at file scope or in `impl Store` or `impl<T> Box<T>` | accepted |
| `struct Pair<A, B = int, C>` | parse error: `C` needs a default |
| `struct Box<T = int>`, `T make<T = int>()` | parse error: the first parameter takes no default |
| `impl<T, I = int> Pool<T, I>`, `int m<U, V = int>() const;` in a trait or a trait impl | parse error: only a struct's or such a function's parameters take a default |
| `struct Own<T, U = T *>`, `void g<T, U = T *>()` | error: names a type parameter |
| `struct Loop<T, U = Loop<int> *>` | error: leads back to itself |
| `struct Odd<T, U = typeof(1)>`, `struct Fn<T, U = int (*)(int)>` | error: not a type an impl on one instance can name |

### A generic impl lists every parameter; everything else takes defaults

`impl<T, I: Index> Pool<T, I>` is the only form of a generic impl, as today: the head lists the struct's parameters in order ([src/sema/collect_impls.cpp:90](src/sema/collect_impls.cpp#L90)). `impl<T> Pool<T>` stays the error `report_generic_impl_head` gives, which spells the full form.[^impl-heads] An impl on one instance, `impl Pool<char>`, is a type spelled with fewer arguments, so it attaches to `Pool<char, uint32_t>`.

Inside `impl<T, I: Index> Pool<T, I>`, `Pool<T>` is `Pool<T, uint32_t>`, not `Self`. The checker already reports a conversion between the two as structures that are not compatible (spec 8.4), so the mistake cannot pass silently. The spec says so in 8.6.

### A hiding function has the hidden one's defaults

A function of an impl on one instance that hides a generic impl's function must already have its signature (spec 8.6). Its own type parameters must also have the same defaults, compared as lowered `SemType`s, which the type table keeps one of per type. Otherwise `x.f<int>()` would fill one default inside the generic's copies and another outside them, for the same instance. `Checker::check_impls` reports a difference at the hiding function ([src/sema/check_impl.cpp:174](src/sema/check_impl.cpp#L174)).

### Checked at the declaration, against its bounds and as a type argument

The checker checks each default where it is declared: a struct's in `Checker::check_tag`, a function's in `Checker::check_group`. It must be a usable type argument (`unusable_type_argument`, spec 8.3) and satisfy every bound of its parameter (`check_bounds`, spec 8.7). Bounds need the program's impls, so this check is the checker's, not collection's. A use that takes a default is still checked against the bounds with the full list, as today. So a default that breaks its bound is reported at the declaration and again at each use that takes it, each line true of the type it names.[^use-reports]

### An instance prints with every argument

Messages, hover, `cove check --index` and `cove query` print `Pool<int>` as `Pool<int, unsigned int>`, as they print any instance: one type has one spelling, the one its C name carries. Nothing in the printing changes.[^print-full]

### A default is resolved in its generic's scope, for the index

Resolution resolves each default where the generic's type parameters are declared, `declare_type_params` ([src/sema/resolve.cpp:1340](src/sema/resolve.cpp#L1340)), for structs and functions alike. So `cove check --index` records its names as `use` lines and unused imports count them. Both walk every `Type` of a module ([src/sema/index.cpp:1431](src/sema/index.cpp#L1431), [src/sema/unused_imports.cpp:556](src/sema/unused_imports.cpp#L556)), so they need no code. A name in a default that resolves to a type parameter in scope is an error there. That covers the one case collection lowers without complaint: a default spelling `T` where a file-scope type is also called `T`.[^param-scope]

---

## Public API

Language syntax (spec 8.2):

```text
type-parameter:  identifier ( ':' bound ( '+' bound )* )? ( '=' type-name )?
                 # '= type-name' on a struct's, or on a function's at file scope or in an inherent impl, never the first
```

Internal declarations, all in `namespace cove`:

```cpp
// src/parse/ast.h — TypeParam gains:
Type *default_type = nullptr;            // parser
const SemType *default_sem = nullptr;    // collection (type_default)
bool default_lowered = false;            // collection: set before default_sem is read, so a default that leads back
                                         // to itself reads null

// src/sema/lookup.h
const SemType *type_default(const Module &module, TypeParam &param, TypeTable &types);
bool fill_type_defaults(const Symbol &generic, std::vector<const SemType *> &args, TypeTable &types);
size_t required_type_args(const std::vector<TypeParam> &params);
std::string expected_type_args(const std::vector<TypeParam> &params);  // "1 type argument", "1 to 2 type arguments"

// src/parse/parser_internal.h — changed and new
void close_angle(const char *purpose = "to close the type argument list");
void reject_type_defaults(const std::vector<TypeParam> &params) const;

// src/sema/check_internal.h — changed and new
void check_bounds(std::span<const TypeParam> params, const std::vector<const SemType *> &args, const Loc &loc,
                  const std::string &generic);
void check_type_defaults(const std::vector<TypeParam> &params, const std::string &generic);
```

---

## Internal Structure

`type_default` and `fill_type_defaults` in `src/sema/lookup.cpp`, each an internal form taking `expanding`, the Cove typedefs being read that `head_type` passes on, and a public wrapper that makes an empty one, as `impl_head_type` wraps `head_type` ([src/sema/lookup.cpp:475](src/sema/lookup.cpp#L475)):

```cpp
/**
 * The default of type parameter `param` of a generic of `module`, read once there as an impl head's type argument is
 * (spec 8.2); null if it cannot be. Marked read before it is read, so a default that leads back to itself reads null.
 */
const SemType *type_default(const Module &module, TypeParam &param, TypeTable &types,
                            std::vector<const Symbol *> &expanding) {
    if (!std::exchange(param.default_lowered, true)) {
        param.default_sem = head_type(module, *param.default_type, types, expanding);
    }

    return param.default_sem;
}

bool fill_type_defaults(const Symbol &generic, std::vector<const SemType *> &args, TypeTable &types,
                        std::vector<const Symbol *> &expanding) {
    std::vector<TypeParam> &params =
        generic.kind == SymbolKind::Tag ? generic.tag_def->type_params : generic.decl->type_params;

    for (size_t i = args.size(); i < params.size() && params[i].default_type != nullptr; i++) {
        args.push_back(type_default(*generic.module, params[i], types, expanding));
    }

    return args.size() == params.size() && std::ranges::find(args, nullptr) == args.end();
}
```

`fill_type_defaults` is called only for a symbol whose `type_params()` is not null, so `tag_def` or `decl` is set. For a function it fills the function's own parameters, never its impl's. It appends nothing to a list that is already full, so calling it again on a memoised `NamePath::type_arg_types` is harmless. A list shorter than `required_type_args` stops at the first parameter without a default and returns false; a list too long returns false.

`required_type_args(params)` is the number of parameters before the first with a default (`std::ranges::find_if`), which is `params.size()` for a generic with none. `expected_type_args(params)` is `"2 type arguments"` when that equals `params.size()`, `"1 type argument"` for one, and `"2 to 3 type arguments"` otherwise. Resolution and the checker's member-call check both build their count messages from it.

---

## Ordered Implementation Steps

1. **AST** — [src/parse/ast.h:53](src/parse/ast.h#L53): add the three fields of `## Public API` to `TypeParam`, each with a one-line doc comment naming the stage that fills it and spec 8.2. Update the struct's comment at line 52 to say a struct's or a function's parameter may have a default. Check: `make` builds.

2. **Parser** — [src/parse/parse_decl.cpp:517](src/parse/parse_decl.cpp#L517) `parse_type_params`, signature unchanged. After the bound loop of each parameter:
    - At `=`: if it is the first parameter, `fatal(peek().loc, "the first type parameter takes no default: a generic is always named with at least one type argument (spec 8.2)")`; else advance and set `default_type = parse_type_name(true)`.
    - Without `=`, after a parameter that has a default: `fatal(name.loc, "type parameter 'C' needs a default, as 'B' before it has one (spec 8.2)")`, with the two names.
    - Close the list with `close_angle("to close the type parameter list")` instead of `expect`, so a `>>` that ends a default and the list, `struct A<T, U = Box<int>>`, closes both.

   `close_angle` ([src/parse/parse_decl.cpp:559](src/parse/parse_decl.cpp#L559)) takes the `purpose` its `expect` prints, defaulting to today's text. Add `Parser::reject_type_defaults(params)` beside `reject_impl_param_names` (line 505). It finds the first parameter with a `default_type` and, if there is one, reports at its `default_type->loc`:
    `a type parameter takes a default only on a struct, or on a function declared at file scope or in an inherent impl; an impl's, a trait's function's and a trait impl's function's take none (spec 8.2)`.
   Call it in `parse_impl` after `parse_type_params` (line 599), and in `check_generic_declaration` (line 477), after its early return, when `ctx == DeclContext::Trait || (ctx == DeclContext::Impl && !_impl->trait.segments.empty())`. The struct (line 1090) and the function (line 1317) callers are unchanged. Declare `reject_type_defaults` and the new `close_angle` in `parser_internal.h` (line 245). Check: `grep -n 'reject_type_defaults(' src/parse/*.cpp` shows the definition and two calls.

3. **Lowering defaults** — [src/sema/lookup.cpp](src/sema/lookup.cpp): add `type_default` and `fill_type_defaults` as in `## Internal Structure`, internal forms in the file's anonymous namespace before `named_head_type`, public wrappers beside `impl_head_type` (line 475), and `required_type_args` and `expected_type_args`. Declare the four public ones in [src/sema/lookup.h](src/sema/lookup.h) after `typedef_head_type` (line 125), with doc comments. In `named_head_type` (line 174), compute `fits` after the written arguments are lowered, as `params == nullptr ? args.empty() : fill_type_defaults(*sym, args, types, expanding)`. The `return` after it, which returns null for anything but a tag, is unchanged. Check: `make`.

4. **Collection pass** — [src/sema/collect.cpp:751](src/sema/collect.cpp#L751): add `lower_type_defaults(Program &)` in the anonymous namespace and call it in `collect_declarations` after the `check_c_docs` loop and before `collect_impls`, so module lookups work and impl heads find the defaults lowered. It walks each module's `ast.all<TagDecl>()` and `ast.all<Decl>()`, struct and function definitions alike, with no need for their symbols. For each `TypeParam` with a `default_type` whose `type_default(*module, param, program.types)` is null, it reports at the parameter's name, with the tag's or declaration's name:
    `the default of type parameter 'U' of 'Loop' must be a type an impl on one instance can name: a built-in type, a struct, a typedef, a pointer or an instance, naming no type parameter and not leading back to itself (spec 8.2)`.
   Check: the `type_parameter_defaults_lowering` diagnostics test of step 10.

5. **Impl heads** — [src/sema/collect_impls.cpp:102](src/sema/collect_impls.cpp#L102) `generic_impl_type`: the condition for an impl on one instance becomes `impl.type_params.empty() && args.size() >= required_type_args(*generic.type_params()) && args.size() <= count`. The generic impl's `in_order` test is unchanged. Check: `impl Pool<char>` in the run test of step 10 attaches.

6. **Resolution** — [src/sema/resolve.cpp](src/sema/resolve.cpp):
    - `check_type_arg_count` (line 592) accepts a count from `required_type_args(*params)` to `params->size()`, for a struct and a function alike. Its message is `'<name>' takes <expected_type_args(*params)>, but 1 was given (spec 8.3)`: today's text when the two bounds are equal, `'Map' takes 2 to 3 type arguments, but 1 was given (spec 8.3)` otherwise.
    - `example_args` (line 605) writes one `int` per required parameter, so the missing-arguments message suggests `Pair<int>`.
    - `resolve_type_args` (lines 577 to 585): for an impl function, count and suggest the arguments before `::` against the struct's parameters, `function->impl->type->type_params()`, which carry the defaults, in place of `impl_params`. Keep `impl_params != nullptr` as the test that the function is a generic impl's.
    - `resolve_type_path` (line 1139): replace the `named` test with `fill_type_defaults(*generic, args, _types)`, which also rejects a null argument.
    - `declare_type_params` (line 1340): after the loop that declares every parameter, resolve each parameter's `default_type` with a new member `bool _in_default` set around the loop. Declare it beside `_self_type_args` (line 1873), with a doc comment. Structs (line 432) and functions (line 172) both reach it; an impl's parameters have no defaults.
    - `resolve_type_name` (line 346): where a local is found (line 369), if `_in_default` and it is a type parameter, `error(path.loc(), "a type parameter's default cannot name type parameter 'T' (spec 8.2)")`.

   Check: the `type_parameter_defaults_counts` diagnostics test and the `type_default_names_param` error test of step 10.

7. **Checker, uses** — [src/sema/check_type.cpp:171](src/sema/check_type.cpp#L171) `type_arguments`: `usable` becomes `lower_type_args(…) && fill_type_defaults(*path.sym, path.type_arg_types, _types)`. [src/sema/check_expr.cpp:838](src/sema/check_expr.cpp#L838) `generic_function_type`:
    - for a function with `impl_type_params()`, `heads_usable` also requires `fill_type_defaults(*path.sym->impl->type, path.head_type_arg_types, _types)`;
    - the own arguments' test becomes `lower_type_args(path.type_args, path.type_arg_types) && fill_type_defaults(*path.sym, path.type_arg_types, _types)`;
    - both before the head and own arguments are joined.

   [src/sema/check_impl.cpp:490](src/sema/check_impl.cpp#L490) `own_type_arguments` accepts a count from `required_type_args(own)` to `own.size()`, its message built with `expected_type_args(own)`, still ending `(spec 8.6)`. A trait's function has no defaults, so the bound-method call that also uses it (line 544) keeps an exact count. `generic_call_type` (line 465) returns null unless `fill_type_defaults(function, written.type_arg_types, _types)` also holds after `own_type_arguments`. Check: `width<char>()` and `s.ref<int>(…)` in the run test.

8. **Checker, declaration** — `check_bounds` ([src/sema/check_type.cpp:216](src/sema/check_type.cpp#L216), [src/sema/check_internal.h:532](src/sema/check_internal.h#L532)) takes `std::span<const TypeParam>`; its callers pass vectors unchanged. Add `Checker::check_type_defaults(params, generic)` beside it. For each parameter with a `default_sem`, at the parameter's name:
    - a non-empty `unusable_type_argument(default_sem, true)` reports `'void' cannot be a type argument: <reason> (spec 8.3)`, the message `lower_type_args` gives;
    - `check_bounds({&param, 1}, {param.default_sem}, param.name.loc, generic)` reports a broken bound with its usual message.

   Call it from `check_tag` ([src/sema/check.cpp:419](src/sema/check.cpp#L419)) with the struct's name. Call it from `check_group`'s loop over `group->decls` ([src/sema/check.cpp:142](src/sema/check.cpp#L142)) for each declaration, after `check_derived_exprs`. Pass the name `check_function_bounds` gives at a use, `impl_function_spelling(*sym)` for an impl function and the declaration's name otherwise, so both lines name the generic alike. A declaration without type parameters checks nothing. Check: the `type_parameter_defaults_bounds` diagnostics test.

9. **Checker, hiding** — [src/sema/check_impl.cpp:174](src/sema/check_impl.cpp#L174) `check_impls`: after the `same_signature` error, add an `else if` for a hidden function whose own parameters' `default_sem`s differ from the hiding one's (`std::ranges::equal` over the two `type_params` by `&TypeParam::default_sem`; `same_signature` has already matched their counts). It reports at `function->loc`:
    `'f' for 'struct Pair<char, int>' must give its type parameters the defaults of the generic impl's 'f' (spec 8.6)`, spelled from `function->name`, `impl.type->name` and `hidden->name` as the error above it is. Check: row 29 in the `type_parameter_defaults_bounds` test.

10. **Tests** — write each expected output from `## Expected Behaviour`, not from the compiler's output, and run each new test alone before the whole suite:
    - `tests/run/type_parameter_defaults/` (`box.cove`, `main.cove`, `expected.txt`). `box` declares:
        - `trait Index { size_t to_size() const; void set_size(size_t n); }` with impls for `uint32_t` and `uint64_t`;
        - `struct Pool<T, I: Index = uint32_t> { T items[4]; I count; }` and `impl<T, I: Index> Pool<T, I>` with `static Self new()`, `void push(T x)` and `size_t size() const`;
        - `struct Ref<T, I: Index = uint32_t> { I offset; }`, and `struct Store { int items[4]; }` with `impl Store { Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const }`, whose body sets `offset` by `set_size(p != nullptr ? 1 : 0)`;
        - `size_t width<T, I = uint32_t>()`, returning `sizeof(T) + sizeof(I)`.

      `main` adds `impl Pool<char> { int first() const }`, a function taking `const Pool<int, uint32_t> *`, and `struct Wrap<T, P = Pool<int>> { T tag; P pool; }`, whose default ends in `>>` and is an instance that takes a default itself. It declares:
        - `Pool<int> a = Pool<int>::new(); a.push(7); Pool<int, uint32_t> b = a;`
        - a `Pool<int, uint64_t> w` with one push;
        - `Pool<char> c = Pool<char, uint32_t>::new(); c.push('x');` and `Wrap<char> r = {};`
        - `Store s = {};`, `Ref<int> q = s.ref<int>(&s.items[2]);` and `Ref<int, uint64_t> q8 = s.ref<int, uint64_t>(&s.items[1]);`

      It prints `1 1 4 8 120 0 5 9 4 8`: the function on `&a`, `b.size()`, `sizeof(a.count)`, `sizeof(w.count)`, `c.first()`, `r.pool.size()`, `width<char>()`, `width<char, uint64_t>()`, `sizeof(q.offset)` and `sizeof(q8.offset)`.
    - `tests/diagnostics/type_parameter_defaults_counts/`: resolution errors of `## Expected Behaviour` rows 8 to 13.
    - `tests/diagnostics/type_parameter_defaults_lowering/`: collection errors, rows 19 to 23.
    - `tests/diagnostics/type_parameter_defaults_bounds/`: checker errors, rows 24 to 29.
    - `tests/errors/type_default_order/`, `type_default_first/`, `type_default_impl/`, `type_default_trait/`, `type_default_trait_impl/` and `type_default_names_param/`: rows 14, 15, 16, 17, 18 and 30, one `main.cove` and `expect` each. `type_default_first` uses the function form of row 15.
    - [tests/project/test_generics.sh](tests/project/test_generics.sh): a case after the C-names block, `names.cove` with:
        - `struct Pool<T, I = unsigned int> { T v; I n; }`, `Pool<int> p1;` and `Pool<int, unsigned int> p2;`;
        - `size_t w<T, I = unsigned int>() { return sizeof(T) + sizeof(I); }` and a `main` calling `w<int>()` and `w<int, unsigned int>()`.

      It checks one `^struct names__Pool__int__unsigned_int {` in `names.cove.h` and no `names__Pool__int {`, and one definition of `names__w__int__unsigned_int` in `names.c` and no `names__w__int(`.
    - [tests/project/test_index.sh](tests/project/test_index.sh): one assertion that a struct named in a default from another module, `struct Holder<T, P = geo::Point *>`, gives a `use` line at `Point` with kind `struct` and `geo.cove`'s declaration as target.

11. **Documentation** — as in `## Documentation Impact`: spec 8, tour, rationale, from-c, README, ARCHITECTURE.md, `.agents/ssot/generics.md` and its index line. Check: `make docs` and the document blocks of `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `tests/run/type_parameter_defaults/box.cove`, `main.cove`, `expected.txt` |
| Create | `tests/diagnostics/type_parameter_defaults_counts/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/type_parameter_defaults_lowering/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/type_parameter_defaults_bounds/main.cove`, `expected.txt` |
| Create | `tests/errors/type_default_order/main.cove`, `expect` |
| Create | `tests/errors/type_default_first/main.cove`, `expect` |
| Create | `tests/errors/type_default_impl/main.cove`, `expect` |
| Create | `tests/errors/type_default_trait/main.cove`, `expect` |
| Create | `tests/errors/type_default_trait_impl/main.cove`, `expect` |
| Create | `tests/errors/type_default_names_param/main.cove`, `expect` |
| Modify | `tests/project/test_generics.sh` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

`box` is the run test's module of step 10: `trait Index`, its impls for `uint32_t` and `uint64_t`, `struct Pool<T, I: Index = uint32_t>` with `impl<T, I: Index> Pool<T, I>`, `struct Ref<T, I: Index = uint32_t>`, `struct Store` with its generic method `ref<T, I: Index = uint32_t>`, and `size_t width<T, I = uint32_t>()`. In the diagnostics tests, `Pair<A, B = int>` and `Map<K, V, H = int>` have no bounds, and `Pair` has `impl<A, B> Pair<A, B> { static Self new() … }`. Every row but 7 is tested by `make test`; row 7 is checked by hand (`## Verification`).

| # | Source | Result |
| --- | --- | --- |
| 1 | `Pool<int> a; Pool<int, uint32_t> b = a;` | accepted: one type, `struct box__Pool__int__unsigned_int` |
| 2 | `Pool<int, uint64_t> w;` | `sizeof(w.count)` is 8, `sizeof(a.count)` 4 |
| 3 | `Pool<int> a = Pool<int>::new();` | calls `box__Pool__new__int__unsigned_int` |
| 4 | `impl Pool<char> { int first() const { … } }` in `main` | attaches to `Pool<char, uint32_t>`; `Pool<char, uint32_t>::new()` gives a value with `first()` |
| 5 | `width<char>()`, `width<char, uint64_t>()` | 5 and 9, from copies `box__width__char__unsigned_int` and `box__width__char__unsigned_long` |
| 6 | `Ref<int> q = s.ref<int>(&s.items[2]);`, `Ref<int, uint64_t> q8 = s.ref<int, uint64_t>(&s.items[1]);` | accepted: `sizeof(q.offset)` is 4, `sizeof(q8.offset)` 8 |
| 7 | hover or a message on `a` | `Pool<int, unsigned int>` |
| 8 | `Pair p;` | `'Pair' is generic; write its type arguments, as in 'Pair<int>' (spec 8.3)` |
| 9 | `Map<int> m;` | `'Map' takes 2 to 3 type arguments, but 1 was given (spec 8.3)` |
| 10 | `Pair<int, int, int> q;` | `'Pair' takes 1 to 2 type arguments, but 3 were given (spec 8.3)` |
| 11 | `Pair<int, int, int>::new();` | the same message as row 10, at the call |
| 12 | `Pair::new();` | `'new' is generic; write the type arguments of its struct, as in 'Pair<int>::new' (spec 8.6)` |
| 13 | `width<char, int, int>();` with `size_t width<T, I = int>()` in the file | `'width' takes 1 to 2 type arguments, but 3 were given (spec 8.3)` |
| 14 | `struct P<A, B = int, C> { … }` | `type parameter 'C' needs a default, as 'B' before it has one (spec 8.2)` |
| 15 | `struct Box<T = int> { … }`, or `T make<T = int>() { … }` | `the first type parameter takes no default: a generic is always named with at least one type argument (spec 8.2)` |
| 16 | `impl<T, I = int> Pool<T, I> { }` | at `int`: `a type parameter takes a default only on a struct, or on a function declared at file scope or in an inherent impl; an impl's, a trait's function's and a trait impl's function's take none (spec 8.2)` |
| 17 | `trait Tr { int m<U, V = int>() const; }` | the same message as row 16 |
| 18 | `impl Tr for S { int m<U, V = int>() const { … } }` | the same message as row 16 |
| 19 | `struct Loop<T, U = Loop<int> *> { … }` | at `U`: `the default of type parameter 'U' of 'Loop' must be a type an impl on one instance can name: …, naming no type parameter and not leading back to itself (spec 8.2)` |
| 20 | `struct Odd<T, U = typeof(1)> { … }` | the same message for `U` of `Odd` |
| 21 | `struct Own<T, U = T *> { … }`, no file-scope `T` | the same message for `U` of `Own` |
| 22 | `void g<T, U = T *>() { }`, no file-scope `T` | the same message for `U` of `g` |
| 23 | `impl<A> Pair<A> { }` | today's message: `an impl of generic struct 'Pair' is written 'impl<A, B> Pair<A, B>', …` |
| 24 | `struct Keyed<T, K: ops::Ord = Point> { … }`, `Point` not `Ord` | at `K`: `'Point' does not satisfy the bound 'Ord' of type parameter 'K' of 'Keyed' (spec 8.7)` |
| 25 | `Keyed<int> k = {};` in the same file | the same message at the use's `Keyed` |
| 26 | `void pick<T, K: ops::Ord = Point>() { }` and the statement `pick<int>();` | at `K`: the same message for `K` of `pick`, and again at the call's `pick` |
| 27 | `struct Empty<T, U = void> { T v; }` | at `U`: `'void' cannot be a type argument: <unusable_type_argument's reason> (spec 8.3)` |
| 28 | `int n = s.get();` with `impl S { int get<T, U = int>() const { … } }` | `'get' takes 1 to 2 type arguments, but 0 were given (spec 8.6)` |
| 29 | `impl<A, B> Pair<A, B> { int f<U = int>() const { … } }` and `impl Pair<char> { int f<U = long>() const { … } }` | at the second `f`: `'f' for 'struct Pair<char, int>' must give its type parameters the defaults of the generic impl's 'f' (spec 8.6)` |
| 30 | `typedef int T;` and `struct Own<T, U = T *> { … }` | at the default's `T`: `a type parameter's default cannot name type parameter 'T' (spec 8.2)` |
| 31 | `struct Wrap<T, P = Pool<int>> { … }` and `Wrap<char> r = {};` | accepted: `>>` closes the default's list and the parameter list; `r.pool` is a `Pool<int, uint32_t>` |
| 32 | `cove check --index` on `struct Holder<T, P = geo::Point *>` | a `use` line at `Point`, kind `struct`, target `geo.cove`'s `Point` |

Rows 19 to 23 come from collection, which stops the build, so they share one diagnostics test and no other stage's errors. Rows 8 to 13 come from resolution; rows 24 to 29 from the checker; rows 14 to 18 and 30 each stop the build alone. Plan `type-argument-inference` turns row 28 into an inferred call.

---

## Verification

- `make` and `make lint` pass.
- Size, from the worktree, against `main`:

    ```sh
    git diff main --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 240
    git diff main -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 140
    ```

- `grep -rn 'default type arguments' docs/spec/8-generics.md` finds nothing.
- The new `tests/run`, `tests/diagnostics` and `tests/errors` directories and the two project-test additions pass, then the whole `make test`, run through the project's memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- `make docs` builds with `--strict`.
- Manual, in VS Code with the packaged extension: hover over `Pool<int>` in the run test's `main.cove` shows `Pool<int, unsigned int>`, and go to definition on `uint32_t` in the default opens its typedef.

---

## Documentation Impact

- **[docs/spec/8-generics.md](docs/spec/8-generics.md):**
    - Line 19: drop `default type arguments` from the list not yet in Cove, keeping type inference there; "Every use writes its type arguments" becomes "Every use writes its type arguments, up to the defaults of 8.2".
    - 8.1: a bullet saying a generic function's type parameters may have defaults as a struct's do (8.2), and that a call by name or through `.` may stop its list before them.
    - 8.2: a **Defaults** bullet with the rules of *Where defaults are allowed* and its table, for structs and functions; the lowering rule ("a type an impl on one instance can name, read in the generic's module"); the check against bounds at the declaration and at each use that takes it; the order of resolution (a default names no type parameter).
    - 8.3: "as many as it has parameters" becomes "as many as it has parameters, or fewer, down to those before the first default (8.2)", for a struct and a function alike; add that `Pool<int>` and `Pool<int, uint32_t>` are one type, which messages and the editor print with every argument, and that `width<char>()` and `width<char, uint32_t>()` call one copy.
    - 8.5: two rows in the names table, `Pool<int>` with `struct Pool<T, I = uint32_t>` in module `box`, `struct box__Pool__int__unsigned_int`, and `width<char>` with `size_t width<T, I = uint32_t>()`, `box__width__char__unsigned_int`.
    - 8.6: a generic impl lists every parameter, defaulted ones included, and its own take no default; an impl on one instance and the arguments before `::` take defaults; an impl function's own parameters may have defaults in an inherent impl, which a member call takes (`s.ref<int>(p)`); a hiding function's own parameters have the hidden one's defaults; inside `impl<T, I> Pool<T, I>`, `Pool<T>` is the default instance, not `Self`.
    - 8.7: a function declared in a trait or defined in a trait impl takes no type-parameter default.
- **[docs/tour.md](docs/tour.md)** section 8 (line 683): a short paragraph after the paragraph that follows the first example, with a fragment (no file label): `struct Pool<T, I = uint32_t> { … }`, `Pool<Item> small;` and `Pool<Item, uint64_t> large;`, one sentence that a generic function's trailing parameters take defaults the same way (`width<char>()`), and a link to spec 8.2.
- **[docs/rationale/generics.md](docs/rationale/generics.md):** a paragraph on defaults before **Cost**, with a whole-file block `// pool.cove` (`import std::types;`, `struct Pool<T, I = uint32_t> { T *items; I count; }`, `size_t total(const Pool<int> *small, const Pool<int, uint64_t> *large)` returning `small.count + large.count`) beside its generated C (`struct pool__Pool__int__unsigned_int` and `struct pool__Pool__int__unsigned_long`), and one sentence that a function's defaults work alike, so `arena.ref<Item>(p)` gives the 32-bit link. Why: one name per type and the common case unchanged. Cost: none; the defaults are filled in while compiling. Not chosen: separate names (`Pool64<T>`), the width always written, a default naming an earlier parameter, defaults on impls and on trait functions, and `Pool<>` or a bare name for a struct whose every parameter has a default.
- **[docs/from-c.md](docs/from-c.md)** C-patterns table, after the `DEFINE_STACK` rows (line 268): `A width chosen by a macro, #ifndef POOL_INDEX / #define POOL_INDEX uint32_t` → `struct Pool<T, I = uint32_t>`, used as `Pool<Item>` or `Pool<Item, uint64_t>`, linking `rationale/generics.md`.
- **[README.md](README.md)** line 89: the generics item adds "defaults for trailing type parameters, `Pool<T, I = uint32_t>`".
- **[ARCHITECTURE.md](ARCHITECTURE.md):**
    - line 6 (parser): `parse_type_params` reads a parameter's default (`TypeParam::default_type`) and its order rules; `reject_type_defaults` in `parse_impl` and `check_generic_declaration`;
    - line 7 (collection and resolution): `lower_type_defaults` and `type_default` in collection; `fill_type_defaults` in `named_head_type` and `resolve_type_path`; `check_type_arg_count`'s range; defaults resolved in `declare_type_params` with `_in_default`;
    - line 8 (checker): `type_arguments`, `generic_function_type` and `generic_call_type` fill defaults, `own_type_arguments`' range, `check_type_defaults` from `check_tag` and `check_group`, the hiding check of `check_impls`.
- **[.agents/ssot/generics.md](.agents/ssot/generics.md):**
    - the decision at line 13 ends "Implemented by plan `type-parameter-defaults`" with the date, in place of "Planned as `type-parameter-defaults`";
    - the inference decision at line 15 adds that its defaults on generic functions were implemented by the same plan;
    - a plan-choices paragraph lists this plan's choices: defaults on a struct's parameters and on a function's own at file scope or in an inherent impl, never an impl's, a trait's or a trait impl's function's; not the first, trailing; a written list may stop before the defaults, for functions as for structs, and a call with no list waits for inference; lowered as an impl head's type argument; no type parameter and no way back to itself; checked at the declaration and at uses; printed with every argument; a generic impl lists every parameter; a hiding function has the hidden one's defaults.
- Its index line in [.agents/ssot/README.md](.agents/ssot/README.md) (line 66) says "type-parameter defaults on the trailing parameters of structs and functions (plan `type-parameter-defaults`)", keeping the inference decision.
- No change: `docs/conventions.md` (no new way of writing code beyond the spec's rule), `docs/std/` and `lib/` (plan `std-link-widths`), the VS Code grammar (no keyword).

---

## Potential Challenges

- **`>>` after a default** — `parse_type_params` closes with `close_angle`, so `U = Box<int>>` closes both lists; row 31 tests it in the run test.
- **Two lowerings must agree** — `Pool<int>` gets `uint32_t` from `head_type`, `Pool<int, uint32_t>` from `lower_type`. They already agree for impl heads such as `impl Stack<size_t>`, and rows 1, 4 and 5 and the C-name checks of `test_generics.sh` fail if they did not.
- **A failed default is final** — `type_default` marks a default read before reading it, so a default met again while it is read gives null and stays null. That is right: any default that meets itself while being read is an endless type, whichever default of a cycle was read first.
- **Collection stops at its first errors** — a bad default is reported by `lower_type_defaults` before `collect_impls`, so an impl head relying on it is not reached and gives no second, misleading error. No later stage sees a null default, which `lower_type_args`' `is_unknown` could not take.
- **`Pool<T>` inside the generic impl** — it is the default instance, not `Self`; the checker's compatible-struct rule reports a mix, and spec 8.6 says so.
- **A member call fills the function's own defaults only** — `generic_call_type` takes the impl's arguments from the receiver's instance, already full, and fills `written.type_arg_types` from the function's own parameters; the backend's method copy reads that list.

---

## Critical Files

- [src/sema/lookup.cpp](src/sema/lookup.cpp) — `head_type`, `typedef_type` (the precedent: a type read in its module, stopping where it contains itself), `named_head_type`, `impl_head_type`.
- [src/sema/resolve.cpp](src/sema/resolve.cpp) — `resolve_type_args`, `check_type_arg_count`, `resolve_type_path`, `declare_type_params`.
- [src/sema/check_type.cpp](src/sema/check_type.cpp) — `lower_named`, `type_arguments`, `lower_type_args`, `unusable_type_argument`, `check_bounds`, `check_function_bounds`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp) — `check_impls`, `same_signature`, `generic_call_type`, `own_type_arguments`.
- [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp) — `generic_impl_type`, `report_generic_impl_head`.
- [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp) — `parse_type_params`, `close_angle`, `check_generic_declaration`, `reject_impl_param_names`.
- [docs/spec/8-generics.md](docs/spec/8-generics.md) — sections 8.1, 8.2, 8.3, 8.5, 8.6, 8.7.
- [tests/diagnostics/generics_names](tests/diagnostics/generics_names) — the shape of a generics diagnostics test.

---

## Non-Goals

- Type-argument inference, a call that writes no type arguments: plan `type-argument-inference`, which builds on these defaults. Until then such a call is the count or missing-arguments error it is today.
- A default on a function's first type parameter: it could only be used by a call with no list, which plan `type-argument-inference` decides.
- Defaults on an impl's type parameters or on the functions of traits and trait impls.
- A default that names an earlier parameter, as `struct Map<K, H = Hash<K>>`: it needs substitution at every use and in collection. It can be added later without changing what existing code means.
- `Pool<>` or a bare `Pool` for a struct whose every parameter has a default.
- Printing an instance with its defaults left out.
- Integer parameters and specialisation (user decision: deferred).
- std's `Pool`, `Handle`, `Ref`, `Arena::ref` and the `Index` trait: plan `std-link-widths`. The run test declares its own `Index`, `Ref` and `Store`.

---

## Notes

[^head-lowering]: Collection must know a struct's default before resolution, since `impl Pool<char>` is collected then, through `named_head_type`, and the impls of `Pool<int>` are looked up during resolution. Lowering the default's `Type` in each user's checker instead would also check a `typeof` or array size of one module in another module's context, and would leave collection without the default. The lowering of an impl head's argument is the one that exists at collection, so it decides what a default may be: the same set an impl on one instance may name (spec 8.6), which covers `uint32_t`, `uint64_t`, structs, pointers and instances. A function's defaults are not needed before the checker, but are lowered the same way, so one rule says what any default may be. Appending the default's `Type *` nodes to a use's `type_args` at resolution, as `Self` takes its impl head's nodes ([src/sema/resolve.cpp:360](src/sema/resolve.cpp#L360)), was rejected for the same reason: those nodes belong to another module, and collection runs before resolution.

[^memo-guard]: `typedef_type` is read again at each use, so it needs its `expanding` list to find a typedef it is already reading. A default is read once and kept, so the flag that says it was read can be set first and serve as that list. This also lets collection lower a function's defaults without its symbol: an impl's function symbols are made by `collect_impls`, after the defaults are lowered. `struct Loop<T, U = Loop<int> *>` reads `U`'s default, meets `Loop<int>`, fills `U` again, finds it marked and gets null, so the default fails and collection reports it. `Loop<int, int> *` as the default fills nothing and is accepted, a finite type.

[^written-kept]: `NamePath::type_args` stays as written, so the parser's view, `check_type_args` over written nodes and the index's walk of every `Type` see only what the source spells. Only the lowered lists, `type_arg_types` and `head_type_arg_types`, carry the defaults.

[^function-lists]: One rule for every generic means one count check (`check_type_arg_count`, `own_type_arguments`) and one helper for structs and functions, and it gives `arena.ref<Item>(p)` a meaning before inference exists. Plan `type-argument-inference` only adds the call with no list, so a call that compiles now keeps its meaning then. The alternative, defaults on functions parsed and stored but every call still writing every argument, was rejected: a function's count rule would differ from a struct's, and a declared default would do nothing until the next plan.

[^where-defaults]: An impl's parameters repeat the struct's in order (spec 8.6), so a default there would only restate the struct's. A trait impl's function conforms to the trait's declaration, and a bound's method call (`a.apply<double>(half)`) is checked against the trait's declaration, so defaults there would add a conformance rule and a second filling path for no std need. Value defaults make the same cut, none in traits and trait impls (spec 7.15). The parser already knows the context in `check_generic_declaration`, so the rejection costs one helper and two calls.

[^not-first]: Cove has no empty argument list, and spec 8.3 says a generic is always named with its type arguments; a bare `Pool` is the error `'Pool' is generic; write its type arguments`. Allowing a default on every parameter of a struct would need either `Pool<>` or a bare name meaning an instance, both new rules. For a function, a default on the first parameter could only be used by a call that writes no list. Before inference, letting such a call take every default would make `f(2.5)` with `void f<T = int>(T x)` mean `f<int>` now and `f<double>` once inference lands, a silent change of meaning. Keeping the rule for every generic now costs one check; plan `type-argument-inference` may lift it for functions.

[^no-params]: A default naming an earlier parameter (`struct Map<K, H = Hash<K>>`) is what Rust and C++ allow, but it needs each use to substitute the earlier arguments into the default, and collection would have to do that before resolution. No std type needs it. A default that leads back to itself, as `Loop<int>` inside `Loop`'s default, describes an endless type (`Loop<int, Loop<int, …> *>`), so it is an error rather than something to support. A function's own default may not name its impl's parameters either, since those are type parameters too.

[^impl-heads]: `impl<T> Pool<T>` could have meant an impl for every `T` of `Pool<T, uint32_t>` only, a partly generic impl, which Cove does not have (`impl<T> S<int>` is an error, spec 8.6). Reading it as the full form would make the head mean something its text does not show. Keeping the full-list rule needs no code: `generic_impl_type`'s `in_order` test already rejects it with a message that spells the right head.

[^use-reports]: Checking only the written arguments at a use would hide the repeated line in `lower_named`, but the other bound checks (impl heads, static calls, member calls) see full lists too, so the behaviour would differ by where the type is named. Each repeated line is true of the type it names, and the declaration's line points at the cause.

[^print-full]: Eliding defaults when printing, as clang does for C++ templates, would need each instance to know which arguments were defaults, which an instance tag keyed by its full list does not, and would make `Pool<int>` and `Pool<int, uint32_t>` print differently for one type. The C name carries every argument anyway.

[^param-scope]: Collection reads a default at file scope, before resolution has bound any local. For `struct Own<T, U = T *>` with no file-scope `T`, that lowering fails and row 21's message, which says a default names no type parameter, is reported. With a file-scope typedef `T`, collection would silently read that typedef; resolving the default inside the parameter scope binds `T` to the parameter, and the `_in_default` check reports it (row 30). Both cases end in an error that names the rule. Resolving in `declare_type_params` covers structs and functions, and a function in a generic impl, whose impl's parameters are in scope there too.

---

## Implementation Notes

- **Size:** 559 added lines under `src/`, 366 of code by the plan's formula, against a budget of 240 and 140: more than twice the budget. Round 1 of the implementation came to 251 and 149, and the audit's first fixes to 298 and 182. The rest is the user's answer to the audit (2026-12-18): `impl_head_type` returns why it read no type (`HeadProblem`), and reading a default tracks what it is inside (`HeadRead`), so an undeclared name, a wrong argument count, a default taken that failed and a cycle through several generics each get their own message, for defaults and impl heads alike; `Self` in a default gets its own; and a pointer to one instance converting to a pointer to another is Cove's error. The user chose to trim and accept the rest: the read-state enum became a flag, the copy of an impl's items a `std::span`, and the instance-pointer check a helper beside `check_conversion`; what remains is accepted. Tests add 339 lines (budget 280), for the new causes and the pointer conversions.
- **Internal forms of the helpers:** as the plan had it, `type_default` and `fill_type_defaults` have internal forms, `read_default` and `fill_defaults`, which take `head_type`'s reading state; the state is no longer a list of typedefs but a `HeadRead`: the typedefs and defaults being read, a cycle met among them, and the problem. The public functions start a fresh one. Round 1 had one public function each, with a read state on the parameter in place of the list; the user's answer to the audit, a default that names the failed default it takes and every default on a cycle, needed the shared state back.
- **A writable `Ast::all()`:** `lower_type_defaults` fills `TypeParam::default_sem` of every `TagDecl` and `Decl`, but `Ast::all()` gave only const nodes. `src/parse/ast.h` gained a non-const overload beside it rather than `mutable` fields, which nothing in the AST uses.
- **Impls are not collected after a default fails:** the plan expected a failed default to stop collection before `collect_impls`, but `collect_declarations` stopped only at its end, so `impl Loop<char>` on a struct whose default failed was reported again, wrongly, as `an impl on one instance takes built-in types, …`. `lower_type_defaults` now returns whether it reported nothing, and `collect_impls` runs only then (invariant: a head that takes a failed default is never reported a second time). So row 23, an impl-head error of `collect_impls`, could not share the lowering test with rows 19 to 22: it is the error test `tests/errors/type_default_impl_head/`, and the lowering test holds `impl Loop<char> { }` in its place, pinning that no second error is reported.
- **Row 29 written `f<U, V = int>`:** the plan's `int f<U = int>()` puts a default on the first type parameter, which row 15 makes a parse error. The test declares `int f<U, V = int>()` in the generic impl and `int f<U, V = long>()` in `impl Pair<char>`.
- **Messages spell `'struct Point'`:** rows 24 to 26 say `'Point' does not satisfy …`; the checker's `describe_type` spells a Cove struct `struct Point`, as every existing bound message does, so the tests expect that.
- **Checker order:** in `type_parameter_defaults_bounds`, `check_impls` runs before the declarations are checked, so row 29's line comes first.
- **`test_index.sh`** checks `cove check --index source/holder.cove`: a project's index covers only the modules its `main` reaches, and `holder` is imported by none.
- **`test_generics.sh`:** `names.cove` gets no `main`, as the project's `main.cove` has one; `names::widths()` calls `w<int>()` and `w<int, unsigned int>()`, and `main.cove` prints it.
- **Row 7, checked through the index:** VS Code is not available to this run. Hover shows the type `cove check --index` records, and the index of the run test's `main.cove` gives `count_of`'s parameter the type `const struct Pool<int, unsigned int> *`, and a `use` of `uint32_t` in `box.cove`'s default whose target is its typedef in `stdint-uintn.h`, which go to definition opens.
- **The cause of a failed default (audit BLOCKING 1, rounds 1 to 3, and the user's answer):** the plan's one message listed every rule, which named the wrong cause for most failures. Each default now reports its own cause, at the place in its text where it fails: `lower_type_defaults` first reports each default that spells `Self` or a type parameter of its generic or impl (`named_type_param`), counting it read, so a default that takes it says so; then `type_default` reads the others through `head_type`, which leaves a `HeadProblem`, a place and a clause: `names 'uint32', which is not a declared type`, `names 'geo::Point', which is not a module-level name of a module this file imports`, `gives 'Pair' 3 type arguments, but it takes 1 to 2 type arguments`, `names here a type that neither a default nor an impl on one instance takes: …` (the forms, bit-precise ones excluded), `takes the default of type parameter 'U' of 'Odd', which has an error of its own`, or, for a name `lookup_module_level` reported, nothing more. `HeadRead::inside` holds the typedefs and defaults being read; meeting one again records the cycle from it, and each default on the cycle reports `leads back to itself through` the others, in order from the one it takes, at the place where it takes it; a cycle that starts at a typedef is the problem of what takes it. An impl head on one instance gets the same clause after `this impl's head` (`generic_impl_type`), in place of the older list of forms, which spec 8.6 now gives as 8.2 does. Invariant: each failed default gets exactly one line, by its first cause, placed in the text that holds the default or the impl head; collection's messages name an impl's function `Pair::h`, not the bare `h` (the checker's, as before, `struct Pair<char, int>::h`). The plan's resolver-side check for a default naming a type parameter (`_in_default` in `resolve_type_name`, step 6) is not there: collection's `named_type_param` finds the name before any default is lowered, so the resolver, which runs only after collection succeeds, never meets one.
- **Audit round 1 of the user's answer (2026-12-18):** BLOCKING 1, an undeclared tag (`struct Nope *`) got the list of forms, which lists struct pointers: `struct_reference_type` gave it a clause of its own, which round 2 found false for a tag a Cove module declares but the file does not see by that name; see round 2. BLOCKING 2, a failure inside a Cove typedef was reported at the typedef, possibly in another module, as if the default named what the typedef names: `typedef_type` now makes any failure inside it the problem of what takes it, at the take site, `takes typedef 'Far', which names 'Missing', …`, as a cycle starting at a typedef already was (invariant: a problem's place is always in the text of the default or impl head being reported, since every typedef on the way rewrites it to its own take site, and a cycle still open is left to the default that closes it). BLOCKING 3, the clauses without a test: the lowering test gains a name that is no type, arguments to a non-generic struct, a typedef cycle taken by a default, a typedef of a form neither takes, a typedef in another module naming an undeclared type (`alias.cove`) and an undeclared tag; `generic_impls` gains an undeclared tag and a typedef cycle in impl heads. ADVISORY taken: the list of forms now says `Cove typedefs of them and C typedefs`, as `c_typedef_type` takes a C typedef of any type (spec 8.2 and 8.6 too), and the rationale says Cove reports the conversion, not every meeting of the two pointers (a comparison stays the C compiler's).
- **`Pool<T>` beside `Self` (audit round 1, BLOCKING 2, and the user's answer):** spec 8.6 said the two convert only as compatible structures do, but a pointer to one converting to a pointer to the other was left to the C compiler, which only warns. The user decided (2026-12-18) that Cove reports it: `check_conversion` reports a pointer to an instance of a generic struct converting, as if by assignment, to a pointer to another instance of it, through as many pointers as both have (`other_instance_pointers`), at the value, naming both instances (spec 7.1). It is in `check_conversion` and not in `check_type_parameter_conversion`, which `?:` also calls, so that two such branches of `?:` keep their one error, `pointer_branches_type`'s; casts stay allowed. Recorded in [Conversions](../../.agents/ssot/conversions.md).
- **Audit round 2 of the user's answer:** BLOCKING A, the struct-tag path: `struct_reference_type` returned null without a cause in four more ways, and its round-1 clause was false for `struct Point` naming a struct of a module the file imports without listing it. It now writes the `HeadProblem` itself, as `named_head_type` does: nothing more where `lookup_module_level` reported (`struct alias::Nope`, an ambiguous name), `which is not a module-level name of a module this file imports` (`struct zz::Nope`), `a generic struct, without its type arguments` (`struct Pair`), `but 'fn' is no struct, union or enum`, and for an unqualified tag no Cove type the file sees and no C file or header declares, `which is neither a Cove type this file sees by that name nor a tag a C file or header declares`. The reviewer's other shape, taking such a tag as the checker's shared incomplete C tag (`TypeTable::c_tag`, as `Checker::lower_tag` does for a type argument), was not taken: making that tag during collection would let `find_c_tag`, which before type checking means a tag a header made, find it for a later `impl struct Nope`, which would then attach instead of being reported as an unknown struct, and the answer would depend on the order of declarations. So a default or an impl head on one instance names a declared tag, which spec 8.2 now states, while a type argument written at a use may still name an undeclared one, as on main for impl heads; the user made this rule a decision on 2026-12-18 ([Generics](../../.agents/ssot/generics.md)). BLOCKING B, a Cove typedef whose vector attribute fails: `typedef_type` reports the attribute's error itself at the attribute, as `head_type` reports lanes, and clears the problem so nothing more is said (invariant: a failure is reported once, by the declaration it belongs to, or at the take site when it is a failure to name a type). The lowering test gains rows for each tag case and the vector typedef, `generic_impls` a generic tag and a vector typedef in impl heads.
- **Audit round 3 of the user's answer, the cap:** EARLIER A and B CLOSED. BLOCKING C, from round 2's fix: a generic function spelled as a tag, `struct g *`, was called `a generic struct`, as `Symbol::is_generic` holds for functions too; the clause now needs the symbol to be a tag, which, a plain tag having been returned before, means a generic struct (invariant: the generic-struct clause only for a `Tag` symbol), and the lowering test gains `FnTag`. BLOCKING D: ARCHITECTURE.md now says that `typedef_type` reports a failing vector attribute at the attribute. Both were fixed after the third and last round and were not reviewed again by an auditor, and the user chose no fourth round (2026-12-18); the lowering and `generic_impls` tests, lint and `make test` pass with them. Both rounds 2 and 3 found a defect of the previous round's fix, which the audit standard treats as a sign to ask the user.
