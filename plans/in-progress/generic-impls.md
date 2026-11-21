---
depends-on: [generics]
---

# Generics, Part 2A: Generic Impls — Implementation Plan

## Overview

This plan builds on part 1 ([plans/generics.md](plans/generics.md)) as if it were merged. It is the first of three part 2 plans. The next is [plans/generic-bounds.md](plans/generic-bounds.md) (bounds, operator traits and trait impls on generic structs), and after it comes [plans/builtin-impls.md](plans/builtin-impls.md) (impls on built-in and pointer types). This plan adds four things:

```cove
impl<T> Stack<T> {                                         // 1: a generic impl
    static Stack<T> new() { Stack<T> s = {}; return s; }
    void push(T x) { self.items[self.count++] = x; }
    Stack<U> map<U>(U (*f)(T)) { … }                       // 3: type parameters on an impl function
    static Stack<T> from<U>(const U *items, size_t n, T (*conv)(U)) { … }
}

impl Stack<char> { void push(char x) { … } }               // 2: an impl on one instance; its push wins for Stack<char>
impl Show for Stack<int> { void show() { … } }             //    a trait impl on one instance

inline void push_int(Stack<int> *s, int x) { s.push(x); }  // 4: an exported inline copy may call a generic

Stack<int> s = Stack<int>::new();
s.push(3);
Stack<double> h = s.map<double>(half);
Stack<double> d = Stack<double>::from<int>(ints, 3, to_double);
```

A generic impl's functions are generic functions whose type parameters are the impl's, followed by their own. Part 1's copies, `Scope` and substitution serve them. A method call takes the impl's type arguments from its receiver's instance. An instance's own function hides the generic impl's function of the same name, in ordinary code and in copies. The work touches the parser (`src/parse/`), collection, resolution and the type checker (`src/sema/`), and the backend (`src/backend/`, mostly part 1's `instances.cpp` and `emit_c.cpp`). The spec gets section 8.6.

**Size budget (hard).** About 325 lines of code in `src/`, about 515 with this repo's doc comments and blank lines (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat <part 1 merge> -- src/`: **at most 590 insertions and at most 555 lines of net growth.** If the implementation passes either limit, stop and report instead of trimming by special cases.

Line numbers below are those of `main` at 839144d. Part 1 moves many of them, so find each symbol by its name; part 1's own symbols are named "(part 1)" and have no line number.

---

## Decisions

### Made by the user

- **Everything part 1 decided carries over** (2026-11-12 and 2026-11-21): monomorphization; performance first; `f<int>(x)` syntax; bodies checked once; a `static` copy in each module that uses it; typedefs transparent in type arguments; part 1's six accepted defaults.
- **Generic impls are part 2** (2026-11-21).
- **An inline copy may call a generic** (2026-11-21): a header that holds an exported `inline` function's copy, or an `[[inline]]` callee's, also holds the static generic copies it calls.
- **Impls on one instance are included** (2026-11-21), inherent ones and trait impls alike (`impl Stack<int> { … }`, `impl Show for Stack<int> { … }`).
- **The instance's impl wins** (2026-11-21): a function defined both by a generic impl and by an impl on one of its instances is the instance's for that instance. Every other instance uses the generic one. Plan B applies the same rule to a generic trait impl and a trait impl on one instance.
- **Type parameters on impl functions are included** (2026-11-21), on methods (`s.map<U>(f)`) and on static functions (`Stack<int>::from<double>(x)`). The parser reads `<` after a method name as type arguments. Type parameters on trait functions come with plan B.
- **Part 2 is split into three plans with their own budgets** (2026-11-21).

### Defaults this plan proposes

1. **An instance's function that hides a generic impl's function must have its signature**: the same static-ness, the same number of type parameters of its own, and the generic function's type with the instance's arguments in place of the impl's parameters (G5). Otherwise a generic body, checked once against the generic signature, would call a function of another type in some copies.
2. **Hiding is program-wide.** Once any module defines `push` for `Stack<char>`, the generic `push` is hidden for `Stack<char>` everywhere. Ordinary code that does not import the instance impl's module gets the usual out-of-scope error with its hint (spec 3.5). A copy calls the instance's function wherever it is printed.[^override]
3. **Where an impl on one instance may live:** an inherent one in any module (extension methods, spec 3.5). A trait impl lives in the module that declares the generic struct or the one that declares the trait, the orphan rule with the generic's module standing in for the instance's.
4. **`<` after `.name`, or after a qualified name that part 1's oracle does not know as a generic function, starts type arguments when the token after it starts a type name and the matching `>` is directly followed by `(`.**[^call-args]

---

## Architecture Decisions

### A generic impl's functions are part 1 generic functions

A function of `impl<T> Stack<T>` gets `Symbol::impl_type_params()`, the impl's parameters. Part 1's `Symbol::type_params()` keeps meaning the function's own. `is_generic()` is true when either list is not empty, so part 1's emission skips, copy rules and `Instances` registry apply unchanged. This is part 1's "Impls on generic structs" extension point. A copy is keyed by the impl's arguments followed by the function's own, named as part 1 names copies: `box__Stack__push__int`, `box__Stack__from__double__int`.

### One path, two lists of type arguments

`Stack<int>::from<double>(x)` keeps the struct's arguments in a new `NamePath::head_type_args` and the function's in part 1's `NamePath::type_args`. Resolution checks the first list against `impl_type_params()` and the second against `type_params()`. The checker lowers both and binds them with `bind_function_type_args`. A method call takes the first list from its receiver's instance, recorded in `Expr::receiver_type`. It keeps the second in its Member expression's otherwise unused `Expr::name.type_args`. A `Tr::m(p)` call keeps it in its callee's `name`, so `call->lhs->name` always holds a call's own arguments.

### `Self` in a generic impl carries the impl head's arguments

The resolver copies the impl head's type arguments (`impl.target.type_args`) into every `Self` type name, and into the `head_type_args` of `Self::f()` in a generic impl. Part 1's lowering then makes `Self` the instance `Stack<T>`, and part 1's `Instances::name_text` prints it as the copy's instance. No `Self`-specific code reaches the checker or the backend.[^self-args]

### An impl on one instance gets a symbol as a C struct does

`impl Stack<int>` gets one tag symbol with no module, kept in a new map `ImplTable::type_symbols` keyed by the type's mangled form (`box__Stack__int`) and made by the first impl that names the instance. This follows `c_struct_symbol` ([collect_impls.cpp:20](src/sema/collect_impls.cpp#L20)) and `ImplTable::c_structs` ([impls.h:54](src/sema/impls.h#L54)). The symbol's new field `Symbol::type` holds the instance's semantic type, which collection builds with `impl_head_type`. Plan C puts built-in and pointer types in the same map.[^type-symbols]

### An instance's impls hide the generic's, in lookup and in copies

The impls of an instance are its own impls with the generic's added, minus what its own hide: an inherent function hides the generic inherent function of its name, and an impl of a trait hides the generic impl of that trait. `lookup_impl_function` ([impls.cpp](src/sema/impls.cpp)) applies spec 3.4 to that set when it is given the generic's symbol. A generic body was checked against the generic function. So the printer applies the same hiding when it names a copy: `Instances::copy_name` first asks whether the instance's own symbol defines the function, and calls that instead.

| Impls of `Stack<T>` and `Stack<char>` | `c.push('x')` on a `Stack<char>` | `s.push(1)` on a `Stack<int>` |
|---|---|---|
| `impl<T> Stack<T> { void push(T) }` | the generic copy `box__Stack__push__char` | `box__Stack__push__int` |
| plus `impl Stack<char> { void push(char) }` in `main` | `main__box__Stack__char__push`, also inside a generic copy for `char` | `box__Stack__push__int` |
| plus `impl Stack<char> { long push(char) }` | G5 | — |

### Mangling and C spelling move to `types.cpp`

Part 1's private `Instances::mangled` and `Instances::spelled` become the free functions `mangled_type` and `c_type_spelling` in [src/sema/types.cpp](src/sema/types.cpp), unchanged. Collection needs them to key and name a type symbol. The backend keeps calling them through `Instances`, which adds substitution and registration.

### Header copies guard each generic copy

A generic copy's definition is wrapped in `#ifndef <copy name>__copy__` / `#define` / `#endif`, in headers and `.c` files alike. A header that holds inline copies prints, after them, the generic copies they call, with prototypes before the inline copies. A `.c` file that includes the header and uses the same copy still defines it once.[^guard]

---

## Public API

### Language (spec 8.6)

```cove
impl<T> Stack<T> { void push(T x) { … } }        // every instance; the struct's parameters in order
impl Stack<int> { int total() { … } }            // one instance
impl Show for Stack<int> { void show() { … } }   // a trait impl on one instance
Stack<int> s = Stack<int>::new();                // a static function of a generic impl
Stack<double> d = Stack<double>::from<int>(ints, 3, to_double);   // the struct's arguments, then the function's
s.push(3);                                       // a method; the impl's T comes from the receiver
Stack<double> h = s.map<double>(half);           // a method's own type arguments
```

### AST (`src/parse/ast.h`)

```cpp
struct ImplDecl {                     // existing
    std::vector<TypeParam> type_params;  // new: `impl<T>` (spec 8.6)
};

struct NamePath {                     // existing, with part 1's type_args and type_arg_types
    std::vector<Type *> head_type_args;                // new, parser: `<int>` in `Stack<int>::f`, empty if none
    std::vector<const SemType *> head_type_arg_types;  // new, type checking: head_type_args lowered
};

struct Expr {                         // existing
    // NamePath name: doc gains "For a Member, only `type_args` and `type_arg_types` are used: a method's own type arguments (spec 8.6)."
    /** Type checking: for a call of a generic impl's method, the receiver's instance with type parameters still in it (spec 8.6). */
    const SemType *receiver_type = nullptr;
};
```

Part 1's `Decl::generic_use` is removed (step 15).

### Symbols, impls and types

```cpp
// symbols.h
struct SemType;
struct Symbol {
    /** Tag: the type of a symbol in ImplTable::type_symbols, such as the instance of `impl Stack<int>` (spec 8.6); else null. */
    const SemType *type = nullptr;
    /** Function: the type parameters of the generic impl that defines it, or null (spec 8.6). */
    const std::vector<TypeParam> *impl_type_params() const;
};
// type_params() (part 1): unchanged, the function's own type parameters.
// is_generic() (part 1): also true when impl_type_params() is not empty.
// is_c_struct(): doc becomes "a tag with no module: a C struct an impl names, or a symbol of ImplTable::type_symbols".

// impls.h
struct ImplTable {
    /** The symbol of each type an impl names that has no tag symbol of its own, by mangled_type (spec 8.6). An unordered_map never moves its values. */
    std::unordered_map<std::string, Symbol> type_symbols;
};
/** The symbol of `type`'s own impls: a struct's tag symbol, else its entry in type_symbols; null if none. Qualifiers are ignored. */
const Symbol *impl_type_symbol(const ImplTable &table, const SemType *type);
/** Gains `generic`: for an instance, its generic's symbol, whose impls count where `type`'s own do not hide them (spec 8.6). */
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from,
                                ImplFunctionKind kind, const Symbol *generic = nullptr);
/** The function of `type`'s own impls that hides `function`, a function of a generic impl: an inherent one of its name, or the one of its name in `type`'s impl of its trait; else null. Scope is not checked. */
const Symbol *hiding_function(const ImplTable &table, const Symbol &type, const Symbol &function);
/** The impl of `trait` for `type`: its own symbol's (impl_type_symbol), else, for an instance, its generic's; null if none. Scope is not checked; qualifiers are ignored. */
const ImplInfo *find_type_trait_impl(const ImplTable &table, const SemType *type, const Symbol &trait);

// lookup.h
/** The type an impl head names, built as the checker would lower it, from built-in types, Cove and C structs, C typedefs, Cove typedefs ending at either, pointers and instances; null for anything else, a type parameter included. */
const SemType *impl_head_type(const Module &module, const Type &type, TypeTable &types);
const SemType *impl_head_type(const Module &module, const NamePath &path, TypeTable &types);   // a named head, type arguments included
const SemType *c_typedef_type(const Module &module, std::span<const Ident> reference);        // split out of c_typedef_struct

// types.h, moved from part 1's Instances
std::string mangled_type(const SemType *type);       // part 1's C-name part: `int`, `char_ptr`, `box__Stack__int`
std::string c_type_spelling(const SemType *type);    // part 1's C spelling: bare or through typeof
/** A copy's type arguments in place of `function`'s parameters: impl_type_params() first, then type_params(). */
Substitution bind_function_type_args(const Symbol &function, const std::vector<const SemType *> &args);
```

### Checker, backend and parser

```cpp
// check_internal.h
struct MemberLookup { TagInfo *owner = nullptr; };   // new. Method: the struct whose impls define it
// Checker, new or changed private members
const SemType *impl_target_type(const ImplInfo &impl);
bool lower_type_args(std::vector<Type *> &written, std::vector<const SemType *> &out);   // part 1's type_arguments, split
/** True if `actual` has `expected`'s signature: static-ness, own type parameter count, and type, with `expected` substituted by `substitution` and `actual`'s own parameters read as `expected`'s. */
bool same_signature(const Decl &expected, const Decl &actual, Substitution substitution);
const SemType *method_call_type(Expr *call, const Symbol &function, TagInfo *owner);    // gains `owner`

// instances.h (part 1)
Instances(TypeTable &types, const ImplTable &impls);   // was Instances(TypeTable &)
/** The C name of the copy of generic impl method `method` for the instance `receiver` (null for a non-generic impl) and the method's own `args`, substituted, hidden by the instance's own function if it has one, and registered (spec 8.6). */
std::string method_copy_name(const Symbol &method, const SemType *receiver, const std::vector<const SemType *> &args);
/** `type` after substitution, as a copy spells it (c_type_spelling); registers the instances in it. */
std::string spelled_type(const SemType *type);
/** The modules whose impl functions this module's code and copies call without importing them, each once; cleared by start_module. */
const std::vector<const Module *> &impl_modules() const;

// parser_internal.h
size_t angle_list_end(size_t ahead) const;   // past the `>` matching the `<` `ahead` tokens on, or 0
bool at_call_type_args() const;              // at `<`, the next token starts a type name, and the matching `>` is followed by `(`
```

---

## Internal Structure

### Which impl a head declares

| Head | Kind | `ImplInfo::type` |
|---|---|---|
| `impl<T> Stack<T>`, `impl<A, B> Pair<A, B>` | generic impl | the generic's symbol |
| `impl Stack<int>`, `impl Show for Stack<size_t>` | impl on one instance | its `type_symbols` entry (`box__Stack__int`, `box__Stack__unsigned_long` on LP64) |
| `impl Stack`, `impl<T> Stack<int>`, `impl<T> Pair<T, int>`, `impl<T> Pair<B, A>` | G1 | — |
| `impl<T> Vec2` (not generic) | G1b | — |
| `impl<T> Show for Stack<T>` | G2 (plan B lifts it) | — |

### `impl_head_type`

```
Builtin, no _BitInt width          -> types.builtin(kind) with the qualifiers
Pointer                            -> with_quals(pointer_to(impl_head_type(base)), quals)
Named, a C typedef (c_typedef_type) -> its type with the qualifiers
Named, a Cove symbol               -> chain_end through typedefs: a Tag -> tag_type(tag_for_symbol(sym)),
                                      generic with type arguments -> tag_type(instance_tag(sym, each argument)),
                                      a typedef whose plain_base is a Builtin -> that builtin
Tag, `struct X`                    -> the Cove tag symbol, or find_c_tag
anything else, or a part that is null -> null
```

### `lookup_impl_function` with a generic

```
inherent:  type's function `name` of the wanted kind -> it (out of scope: NotFound with the hint; the generic's stays hidden)
           else the generic's, as today
traits:    candidates from type's trait impls, plus the generic's trait impls of traits type does not implement
           exactly one in scope -> Found; several -> Ambiguous; as today
```

`lookup_own_member`, `lookup_unpromoted` and the resolver's `T::f` pass `generic` for an instance: `impl_type_symbol` gives the instance's own symbol, or a static `no_impls` symbol when it has none, and `generic` is `tag->sym`.

### Naming a copy (`Instances::copy_name`)

```
args = substituted arguments; function = the generic function
function has impl_type_params():
    instance = instance_tag(generic struct, first impl_type_params().size() args)
    own = impl_type_symbol(instance); hider = own ? hiding_function(table, *own, function) : null
    hider is generic  -> return copy_name(*hider, the remaining args)
    hider is set      -> note hider->module in impl_modules; return its inline copy name if is_exported_inline(), else c_name
register and name the copy as part 1 does
```

### Header layout with generic copies

```
#ifndef guard / #define guard / #include "cove_types.h"
declarations                       (emit_declarations, unchanged)
import includes                    (as today, when the header has copies)
copy includes                      (new: part 1's copy includes, plus impl_modules())
generic copy prototypes            (new)
inline copies                      (emit_header_copies' text, printed first into its own CWriter)
generic copy definitions, guarded  (new: part 1's loop for a .c file)
#endif
```

---

## Ordered Implementation Steps

Each step names a cheap check. `make` (clang-tidy as an error gate) must pass after steps 5, 9, 15 and 18.

### Parser

1. **AST fields** in [src/parse/ast.h](src/parse/ast.h): `ImplDecl::type_params` ([ast.h:357](src/parse/ast.h#L357)), `NamePath::head_type_args` and `head_type_arg_types` ([ast.h:51](src/parse/ast.h#L51)), `Expr::receiver_type` and the note on `Expr::name` ([ast.h:463](src/parse/ast.h#L463)). Check: `make` compiles.

2. **Impl heads** in `parse_impl` ([parse_decl.cpp:399](src/parse/parse_decl.cpp#L399)): after `impl`, `<` starts `impl->type_params = parse_type_params()` (part 1). Push a parser scope that declares each as a type name, and pop it after the closing `}`. A new private `parse_impl_type(ImplDecl &impl)` reads one target: the existing `struct` and `parse_name_path()`, then `impl.target.type_args = parse_type_args()` when `<` follows. `parse_impl` calls it once. When the target is not `struct X` and `for` follows, the target read is the trait: move it to `impl->trait` (fatal "a trait takes no type arguments" when it has any), clear `impl->target`, and call `parse_impl_type` again. Check: `cove emit` on `impl<T> Box<T> { T get() { return self.v; } }` gets past parsing.

3. **Type parameters on impl functions** in [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): part 1's `check_generic_declaration` accepts type parameters in `DeclContext::Impl`. `parse_impl_or_trait_function` reports P8 (fatal) for type parameters on a function of a trait or a trait impl; plan B removes P8. Check: `U map<U>(U (*f)(T));` and `static Box<T> from<U>(U x);` parse in an inherent impl, and P8 fires in a trait.

4. **Pass 2 bodies** in [src/parse/parser.cpp](src/parse/parser.cpp) and [src/parse/parser_internal.h](src/parse/parser_internal.h): `parse_group_bodies` ([parser.cpp:40](src/parse/parser.cpp#L40)) and `Parser::parse_function_body` ([parser.cpp:100](src/parse/parser.cpp#L100)) take `const ImplDecl *impl` (null at file scope) in place of `bool in_impl`. `parse_function_body` declares `impl->type_params` as type names after `push_scope()`, before part 1 declares the function's own. `parse_module_bodies` ([parser.cpp:63](src/parse/parser.cpp#L63)) passes `group->impl`. Check: `T x = self.v;` in a generic impl body parses.

5. **Type arguments in expressions** in [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp) and [src/parse/parser.cpp](src/parse/parser.cpp):
   - `angle_list_end(ahead)`: from the `<` at `ahead`, count `<` as +1, `>` as −1 and `>>` as −2, and skip balanced `(…)` and `[…]`. Return the index past the token that brings the count to exactly 0. Return 0 at `;`, `{`, `}`, end of file, an unbalanced bracket, or a `>>` that takes the count below 0. `at_call_type_args()` is `at("<") && at_type_name_start(1) && angle_list_end(0) != 0 && at("(", angle_list_end(0))`.
   - `parse_primary` ([parse_expr.cpp:306](src/parse/parse_expr.cpp#L306)): before `parse_name_path()`, compute `bool generic_head = path_names_type(0) && at("<", path_length(0))`. When it is true, after `parse_name_path()`: `name->name.head_type_args = parse_type_args()`, `expect("::", "after the type arguments, as in 'Stack<int>::new()'")`, and append the segments of a second `parse_name_path()`. Then, for a qualified path that part 1's `at_generic_function` did not take, `at_call_type_args()` starts `name->name.type_args = parse_type_args()`.
   - The member case of the postfix loop ([parse_expr.cpp:278](src/parse/parse_expr.cpp#L278)): after the member name of a `.`, `at_call_type_args()` starts `member->name.type_args = parse_type_args()`.

   Check: `make`; in a body, `Stack<int> s = Stack<int>::new();`, `Stack<double>::from<int>(a, 3, f)`, `s.map<double>(f)` and `bool b = a.n < c > (d);` (variables) parse, the last as two comparisons.

### Collection and lookup

6. **Symbols** in [src/sema/symbols.h](src/sema/symbols.h) and [src/sema/collect.cpp](src/sema/collect.cpp): `Symbol::type`, `impl_type_params()` (`&impl->decl->type_params` when the impl has type parameters, else null), the wider `is_generic()` and the new docs of Public API. Check: `make` compiles.

7. **Types and impls** in [src/sema/types.h](src/sema/types.h), [src/sema/types.cpp](src/sema/types.cpp), [src/sema/impls.h](src/sema/impls.h) and [src/sema/impls.cpp](src/sema/impls.cpp):
   - Move part 1's `mangled` and `spelled` out of `instances.cpp` as `mangled_type` and `c_type_spelling`, with the instance-naming helper they share.
   - `bind_function_type_args`: `bind_type_params(*impl_type_params(), first n args)` when there are impl parameters, then `type_params()` bound to the rest.
   - `ImplTable::type_symbols` and `impl_type_symbol`: an unqualified `Tag` without `type_args` gives `tag->sym`; anything else gives the `type_symbols` entry for `mangled_type`, or null.
   - `lookup_impl_function` ([impls.cpp:32](src/sema/impls.cpp#L32)) gains `generic`, as Internal Structure describes; `hiding_function` and `find_type_trait_impl` beside it.

   Check: `make` compiles; `grep -n 'mangled\|spelled' src/backend/instances.cpp` shows only calls.

8. **Impl heads** in [src/sema/lookup.h](src/sema/lookup.h) and [src/sema/lookup.cpp](src/sema/lookup.cpp): split `c_typedef_type` out of `c_typedef_struct` ([lookup.cpp:202](src/sema/lookup.cpp#L202)), and add both `impl_head_type` overloads as Internal Structure describes. Check: `make` compiles.

9. **Generic impls and impls on one instance** in [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp):
   - `type_symbol(program, type)`, beside `c_struct_symbol`: `try_emplace(mangled_type(type))` in `type_symbols`. A new symbol gets kind `Tag`, `name = describe_type(type)`, `c_name = c_type_spelling(type)` and `type`.
   - `collect_impl` ([collect_impls.cpp:193](src/sema/collect_impls.cpp#L193)), after resolving the struct, replaces part 1's C2 with the table of Internal Structure. "In order" means `impl.type_params`, `impl.target.type_args` and the struct's `type_params()` have the same size, and each argument is an unqualified `TypeKind::Named` type whose one segment is that parameter's name. A generic struct with type arguments and no impl parameters is an impl on one instance. Its type is `impl_head_type(module, impl.target, program.types)`, where null reports G4. Its `ImplInfo::type` and `impl.target.sym` are `type_symbol(program, type)`. Each error skips the impl.
   - `check_orphan_rule` ([collect_impls.cpp:92](src/sema/collect_impls.cpp#L92)): for an instance's symbol, the generic's module (`type.type->tag->sym->module`) stands in for the type's module.
   - `impl_function_c_name` ([collect_impls.cpp:131](src/sema/collect_impls.cpp#L131)): for a symbol with `type`, `<impl module>__<mangled_type(type)>` stands for the path of T (table in [Expected Behaviour](#c-names)).

   Check: `make`; `tests/diagnostics/generic_impls` (step 21) passes once written.

### Resolution

10. **Generic impls and paths** in [src/sema/resolve.cpp](src/sema/resolve.cpp):
    - `resolve_impl` ([resolve.cpp:89](src/sema/resolve.cpp#L89)): `push_type_params(impl.type_params)` (part 1) when there are any, then `resolve_type` each of `impl.target.type_args`. Set two new members: `_self_type_args = &impl.target.type_args` when that list is not empty, and `_self_type_sym`, which is the generic's symbol for an impl on one instance and `_self_sym` otherwise. After the items, pop and reset both.
    - `resolve_type_name` ([resolve.cpp:196](src/sema/resolve.cpp#L196)): `Self` takes `_self_type_sym` and, when set, copies `*_self_type_args` into `path.type_args`.
    - `resolve_impl_path` ([resolve.cpp:426](src/sema/resolve.cpp#L426)): with `is_self` in a generic impl, copy `*_self_type_args` into `path.head_type_args`. For a generic struct head with `head_type_args`, look up the static function with `impl_type_symbol` of `impl_head_type(_module, head, types)` and `generic` set to the struct's symbol, so an instance's own static function wins. When the head has a type parameter, `impl_head_type` is null and only the generic's impls count. A function found in an impl on one instance takes no `head_type_args`; clear them.
    - `resolve_expr`'s `Member` case resolves each of `expr->name.type_args` with `resolve_type`.
    - `resolve_type_args` (part 1) checks `type_args` against `type_params()` as before, and `head_type_args` against `impl_type_params()`: missing reports R2, a count that differs R3, extra on a non-generic impl R1.

    Check: `Self::new()` and `Self *self` in `impl<T> Stack<T>` resolve without R2, and `Self *self` in `impl Stack<int>` names the instance.

### Checker

11. **Declarations and lookup** in [src/sema/check_internal.h](src/sema/check_internal.h) and [src/sema/check_type.cpp](src/sema/check_type.cpp):
    - `MemberLookup::owner`, set by `lookup_at_depth` ([check_type.cpp:299](src/sema/check_type.cpp#L299)) as `hit.owner = entry.tag` on a `Method` hit before `add_candidate`.
    - `lookup_own_member` ([check_type.cpp:280](src/sema/check_type.cpp#L280)) and `lookup_unpromoted` ([check_type.cpp:348](src/sema/check_type.cpp#L348)) pass `generic` for an instance, as Internal Structure describes; `lookup_impl_member` takes it through.
    - `impl_target_type(impl)`: `impl.type->type` when set; for a generic impl, `tag_type(instance_tag(*impl.type, each impl parameter's type_param))`; else `tag_type(tag_for_symbol(*impl.type))`.
    - Split part 1's `type_arguments` into `lower_type_args(written, out)`, which it calls.
    - `same_signature(expected, actual, substitution)`: different `has_self` or own type parameter counts give false. Otherwise add each of `actual`'s own parameters, mapped to the matching `expected` parameter's `type_param`, to a copy of `substitution`. Then compare `substitute(decl_type(&expected), substitution)` with `substitute(decl_type(&actual), own map)` by `matches_trait_type` (null placeholders until plan B).

    Check: `make`.

12. **Impls and calls** in [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
    - `check_field_clashes` ([check_impl.cpp:86](src/sema/check_impl.cpp#L86)) takes its fields from `impl_target_type(impl)` when that type `is_record`.
    - `check_trait_function` ([check_impl.cpp:138](src/sema/check_impl.cpp#L138)) takes its target tag from `impl_target_type(impl)`, so a trait impl on one instance is checked against the instance.
    - `trait_call_type` ([check_impl.cpp:219](src/sema/check_impl.cpp#L219)) finds the impl with `find_type_trait_impl` on the pointee, so `Show::show(&s)` reaches a trait impl on one instance.
    - `check_impls` ([check_impl.cpp:72](src/sema/check_impl.cpp#L72)): for each function of an inherent impl on one instance whose name the generic's `inherent_functions` holds, `same_signature(generic function, function, bind_type_params(*generic function's impl_type_params(), instance's type_args))`; false reports G5.
    - `member_call_type` ([check_impl.cpp:164](src/sema/check_impl.cpp#L164)) passes `found.owner`.
    - `method_call_type` ([check_impl.cpp:182](src/sema/check_impl.cpp#L182)), for a generic `function`:
      - The arguments are `owner->type_args` when it has `impl_type_params()`, then the own ones. `lower_type_args(member->name.type_args, member->name.type_arg_types)` lowers the own ones; M2 reports written ones on a function with none, and M1 a count that differs.
      - Substitute `type` with `bind_function_type_args(function, args)` and set `member->sem`. For a generic impl, also set `call->receiver_type = _types.tag_type(*owner)`.
      - All of this happens before part 1's `check_argument_conversions`, which must see the substituted parameters.

    Check: `make`; `int t = s.total();` and `s.push(1);` on a `Stack<int>` check.

13. **Generic function types** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp): part 1's `generic_function_type` lowers `head_type_args` into `head_type_arg_types` and `type_args` into `type_arg_types`, then substitutes with `bind_function_type_args(sym, head ++ own)`. Remove part 1's `note_generic_use` and its call. Check: `make`.

14. **Bodies** in [src/sema/check.cpp](src/sema/check.cpp): part 1's call of `check_generic_function` in `check_definitions` ([check.cpp:35](src/sema/check.cpp#L35)) runs when `decl->sym != nullptr && decl->sym->is_generic()`. Check: a `static` local in a generic impl's method reports part 1's K4.

15. **The inline lift** in [src/sema/check_inline.cpp](src/sema/check_inline.cpp), [src/sema/check_internal.h](src/sema/check_internal.h) and [src/parse/ast.h](src/parse/ast.h): remove part 1's third parameter of `copy_blocker` and its K6 reason, `Decl::generic_use`, and `note_generic_use`. K5 (`[[inline]]` on a generic callee) stays. Check: `make`; `grep -rn 'generic_use' src` finds nothing.

### Backend

16. **Instances** in [src/backend/instances.h](src/backend/instances.h) and [src/backend/instances.cpp](src/backend/instances.cpp) (part 1):
    - The constructor takes `const ImplTable &`.
    - Factor the function branch of part 1's `name_text` into a private `copy_name(const Symbol &generic, std::vector<const SemType *> args)` with the hiding of Internal Structure. `name_text` passes the substituted `head_type_arg_types` followed by `type_arg_types`.
    - `method_copy_name` builds its arguments, the substituted `receiver->tag->type_args` (none when `receiver` is null) followed by the substituted own `args`, and calls `copy_name`.
    - A copy's `Scope` binds with `bind_function_type_args`. `spelled_type` substitutes, registers the instances inside, and calls `c_type_spelling`. `start_module` clears `_impl_modules`.

    Check: `make` compiles.

17. **Printer** in [src/backend/c_printer.cpp](src/backend/c_printer.cpp): in `call_text` ([c_printer.cpp:179](src/backend/c_printer.cpp#L179)), a generic `method` prints `active_instances().method_copy_name(*method, call->receiver_type, call->lhs->name.type_arg_types)`. In `receiver_text`'s `Temporary` case ([c_printer.cpp:142](src/backend/c_printer.cpp#L142)), the type is `spelled_type(receiver_type)` when `receiver_type` is set; otherwise it is as today. Check: `make`.

18. **Emitter** in [src/backend/emit_c.cpp](src/backend/emit_c.cpp):
    - `emit_top_level_group` ([emit_c.cpp:567](src/backend/emit_c.cpp#L567)): an impl with type parameters emits its preprocessor lines and no definitions. An impl on one instance emits as any impl.
    - Part 1's copy-definition printing wraps each definition in `#ifndef <C name>__copy__`, `#define <C name>__copy__` and `#endif`.
    - Factor part 1's copy loop out of `emit_module_source` ([emit_c.cpp:611](src/backend/emit_c.cpp#L611)) into one helper. It returns the copy includes (part 1's, plus `impl_modules()`), the prototypes and the definitions as three texts.
    - `emit_module_header` ([emit_c.cpp:500](src/backend/emit_c.cpp#L500)) takes `Instances &` and calls `start_module()`. It prints `emit_header_copies` ([emit_c.cpp:484](src/backend/emit_c.cpp#L484)) into its own `CWriter`, runs the helper, and writes the parts in the order of Internal Structure.
    - `emit_program` constructs `Instances(program.types, program.impls)`.

    Check: `make`; `make test` passes every existing test and part 1's.

### Tests and documents

19. **Run test** `tests/run/generic_impls/` with `main.cove`, `box.cove`, `wrap.cove` and `expected.txt`, as [Run test](#run-test-testsrungeneric_impls) describes. Check: `make test` passes it under `-pedantic-errors -Werror`.

20. **Project test** `tests/project/test_generic_impls.sh`, as [Verification](#verification) describes. Check: `make test`.

21. **Diagnostics and error tests**: `tests/diagnostics/generic_impls/` (collection), `tests/diagnostics/generic_methods/` (checker), `tests/errors/generic_trait_function_params` (P8) and `tests/errors/generic_impl_needs_args` (R2), as [Errors](#errors) describes. Collection errors stop the build before checking, so the phases need separate tests. Check: `make test`.

22. **Spec** [docs/spec.md](docs/spec.md) as [Documentation Impact](#documentation-impact) lists. Check: every `(spec 8.6)` in `src/` names that section.

23. **Tour, CLAUDE.md, NOTES.md**, and the documentation-set layout if it has landed, as [Documentation Impact](#documentation-impact) lists. Check: the tour's new example is the code of `tests/run/generic_impls/box.cove`.

24. **Budget check**: `git diff --shortstat <part 1 merge> -- src/` within the limits of the Overview.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_inline.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/generic_impls/{main.cove,box.cove,wrap.cove,expected.txt}` |
| Create | `tests/diagnostics/generic_impls/{main.cove,expected.txt}` |
| Create | `tests/diagnostics/generic_methods/{main.cove,expected.txt}` |
| Create | `tests/errors/generic_trait_function_params/{main.cove,expect}` |
| Create | `tests/errors/generic_impl_needs_args/{main.cove,expect}` |
| Create | `tests/project/test_generic_impls.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `docs/rationale.md`, `docs/from-c.md` (only after plans/documentation-set.md) |

---

## Expected Behaviour

All of this is testable with `make test`; none needs manual verification.

### Parsing `<`

| Source in a body | Parsed as |
|---|---|
| `Stack<int> s = Stack<int>::new();` | `head_type_args` `<int>` on `Stack::new` |
| `Stack<double>::from<int>(a, 3, f)` | `head_type_args` `<double>`, `type_args` `<int>` |
| `Vec2::scaled<float>(2)` | `type_args` `<float>` on an impl function of a struct that is not generic |
| `Stack<double> h = s.map<double>(half);` | a method call with type arguments |
| `x = s.get<Pair<int, int>>(k);` | type arguments; `>>` closes both lists |
| `bool b = a.n < c > (d);` with variables `c`, `d` | two comparisons, as in C: `c` does not start a type name |
| `bool b = a.n < size;` | a comparison: no `>` follows |
| `Stack<int>::reset(&s);` at the start of a statement | a declaration, so a parse error (known gap; write `(void)Stack<int>::reset(&s);`) |

### C names

| Declaration | C name |
|---|---|
| copy of `push` in `impl<T> Stack<T>`, module `box`, for `Stack<int>` | `box__Stack__push__int` |
| copy of `new` for `Stack<const char *>` | `box__Stack__new__const_char_ptr` |
| copy of `map<U>` for `Stack<int>` and `U = double` | `box__Stack__map__int__double` |
| copy of `from<U>` for `Stack<double>` and `U = int` | `box__Stack__from__double__int` |
| `int total()` in `impl Stack<int>`, module `main` | `main__box__Stack__int__total` |
| `void show()` in `impl Show for Stack<int>`, module `main` | `main__box__Stack__int__main__Show__show` |

### Calls

With `impl<T> Stack<T>`, `impl Stack<int> { int total() }` and `impl Stack<char> { void push(char) }` in scope, `Stack<int> s`, `Stack<int> *ps`, `Stack<char> c` and `struct Bag { compose Stack<int> st; } bag`:

| Call | Lowers to |
|---|---|
| `s.push(4)` | `box__Stack__push__int(&s, 4)` |
| `ps.push(4)` | `box__Stack__push__int(ps, 4)` |
| `Stack<int>::of(6).pop()` | `box__Stack__pop__int((struct box__Stack__int[1]){ box__Stack__of__int(6) })` |
| `s.total()` | `main__box__Stack__int__total(&s)` |
| `bag.push(3)` | `box__Stack__push__int(&bag.st, 3)` |
| `c.push('b')` | `main__box__Stack__char__push(&c, 'b')` |
| `s.push(x)` inside `of`, in the copy `box__Stack__of__char` | `main__box__Stack__char__push(&s, x)` |
| `Self::new()` inside `impl<T> Stack<T>`, in the copy for `int` | `box__Stack__new__int()` |

### Generated C

- A generic impl prints no definition; its module has no `.c` when it defines nothing else.
- An impl on one instance prints its functions in its module's `.c`, with prototypes in its header, as any impl.
- With `wrap.cove` holding `inline void push_int(Stack<int> *s, int x) { s.push(x); }`, `wrap.cove.h` holds `push_int`'s inline copy, the prototype of `box__Stack__push__int` before it, and the guarded definition after it. `main.c` includes `wrap.cove.h`, calls `s.push` itself, and still has one definition per translation unit.
- A copy that calls a hiding function of a module it does not import includes that module's header.

### Run test (`tests/run/generic_impls`)

`box.cove` imports `stddef.h` and defines `struct Stack<T> { T items[8]; size_t count; }` with `impl<T> Stack<T>`, which has six functions:

- `static Stack<T> new()`;
- `static Stack<T> of(T x)`, which calls `Self::new()` and `s.push(x)` on a local;
- `static Stack<T> from<U>(const U *items, size_t n, T (*conv)(U))`;
- `void push(T x)` and `T pop()`;
- `Stack<U> map<U>(U (*f)(T))`, which pushes `f` of each item onto a `Stack<U>`.

`wrap.cove` imports `box` and defines `inline void push_int(box::Stack<int> *s, int x)`, which calls `s.push(x)`.

`main.cove` imports `box { Stack }`, `wrap`, `stdio.h` and `stddef.h`. It defines `double half(int x)`, `double to_double(int x)`, `struct Bag { compose Stack<int> st; }` and `trait Show { void show(); }`, and three impls on instances:

- `impl Stack<int> { int total() }`, which sums the items;
- `impl Show for Stack<int>`, which prints the items in brackets;
- `impl Stack<char> { void push(char x) }`, which pushes `x` twice.

| # | Case | Prints |
|---|---|---|
| 1 | `Stack<int> s = Stack<int>::new();`, push `4`, `9`, `2`, then `s.pop()` and `s.count` | `2 2` |
| 2 | `s.total()` | `13` |
| 3 | `Stack<double> h = s.map<double>(half);`, then `h.items[1]` with `%.1f` | `4.5` |
| 4 | `Stack<const char *> w = Stack<const char *>::of("hi");`, then `w.pop()` | `hi` |
| 5 | `Stack<int> *ps = &s;`, `ps.push(7)`, then `ps.count` | `3` |
| 6 | `Stack<int>::of(5).total()`, then `Stack<int>::of(6).pop()` | `5 6` |
| 7 | `wrap::push_int(&s, 1)`, then `s.count` | `4` |
| 8 | `Bag bag = {};`, `bag.push(3)`, then `bag.total()` | `3` |
| 9 | `Stack<char> c = Stack<char>::of('a');`, `c.push('b')`, then `c.count` (the instance's `push` in the copy and in `main`) | `4` |
| 10 | `Stack<double> d = Stack<double>::from<int>(ints, 3, to_double);` with `ints = {1, 2, 3}`, then `d.items[2]` with `%.1f` | `3.0` |
| 11 | `Stack<int>::of(8).show()` | `[8]` |

### Errors

| ID | Where | Message (test text in bold) |
|---|---|---|
| P8 | parser | **a function of a trait or a trait impl cannot have type parameters yet (spec 8.6)** |
| G1 | collection | **an impl of generic struct 'Box' is written 'impl<T> Box<T>', with the struct's type parameters in order, or names one instance, as in 'impl Box<int>' (spec 8.6)** |
| G1b | collection | **'Vec2' is not generic, so its impl takes no type parameters (spec 8.6)** |
| G2 | collection | **a trait impl for every instance of generic struct 'Box' is not supported yet (spec 8.6)** |
| G4 | collection | **an impl on one instance takes built-in types, structs, typedefs, pointers and instances as type arguments (spec 8.6)** |
| G5 | checker | **'get' for 'struct Box<int>' must have the signature of the generic impl's 'get': 'int (struct Box<int> *)' (spec 8.6)** |
| M1 | checker | **'map' takes 1 type argument, but 2 were given (spec 8.6)** |
| M2 | checker | **'get' is not generic, so it takes no type arguments (spec 8.6)** |
| R2 | resolution | **'new' is generic; write the type arguments of its struct, as in 'Box<int>::new' (spec 8.6)** |

Part 1's C2 and K6 are gone. Part 1's R1 and R3 also cover `head_type_args`, naming the struct.

Test programs:

- `tests/errors/generic_trait_function_params`: `trait Mapper { U apply<U>(U x); }` → P8.
- `tests/errors/generic_impl_needs_args`: `Box::new()` in `main` with `impl<T> Box<T> { static Box<T> new() { … } }` → R2.
- `tests/diagnostics/generic_impls`, with `struct Box<T> { T v; }`, `struct Vec2 { float x; }` and `trait Show { void show(); }`: `impl Box { … }` and `impl<T> Box<int> { … }` → G1; `impl<T> Vec2 { … }` → G1b; `impl<T> Show for Box<T> { … }` → G2; `impl Box<int[2]> { … }` → G4.
- `tests/diagnostics/generic_methods`, with `impl<T> Box<T> { T get() { … } U map<U>(U (*f)(T)) { … } }` and `impl Box<int> { long get() { … } }` → G5. In `main`: `b.map<int, int>(f)` → M1, `b.map(f)` → M1 ("but 0 were given"), and `Box<float> fb; fb.get<int>()` → M2.

---

## Verification

- `make` builds with clang-tidy as an error gate, after steps 5, 9, 15 and 18.
- `make test`: every existing test and part 1's still pass, plus the six new ones: one run, one project, two diagnostics and two error tests. The run test's C compiles under `-pedantic-errors -Werror`.
- With gcc 13 and clang 18: `cove run tests/run/generic_impls/main.cove --cc gcc` and `--cc clang`, each with `--cflag -pedantic-errors --cflag -Werror`, print `expected.txt`.
- `tests/project/test_generic_impls.sh` writes `box`, `wrap` and `main` as in the run test, runs `prints … "$COVE" run`, and checks with `grep -q`. Adjust spacing to what the printer prints, keeping the names. It looks for:
  - in `build/debug/c/main.c`: `box__Stack__push__int(&s, 4)`, `box__Stack__map__int__double(&s, half)`, `box__Stack__from__double__int(ints, 3, to_double)`, `main__box__Stack__int__total(struct box__Stack__int *self)` and `(struct box__Stack__int[1]){ box__Stack__of__int(6) }`;
  - `main__box__Stack__char__push(&s, x)` inside the copy `box__Stack__of__char`, also in `main.c`;
  - `#ifndef box__Stack__push__int__copy__` in both `wrap.cove.h` and `main.c`;
  - no `build/debug/c/box.c`;
  - after editing `push`'s body, `rebuilt "$COVE" build` prints `main.o` and `wrap.o`.
- Budget: `git diff --shortstat <part 1 merge> -- src/` within 590 insertions and 555 net.

---

## Documentation Impact

Section numbers are those after part 1: generics are section 8 (8.1 to 8.5), open questions section 9.

- **[docs/spec.md](docs/spec.md):**
  - Section 1: the generics item names generic impls.
  - 3.5: the orphan rule for a trait impl on one instance (the generic's module or the trait's).
  - 3.6: rows for a copy of a generic impl's function (`<path of T>__m__<arguments>`, 8.5) and for `m` in an impl on one instance (`<impl module>__<instance>__m`).
  - 7.4: the copies bullet says a header may hold generic copies, each guarded.
  - 7.5: after "An exported `inline` function must follow both rules too": "A copy may call generic functions; the header then also holds their copies (8.5), guarded so each translation unit defines one."
  - 8 (intro): the "not part of Cove yet" list drops impls on generic structs; it keeps trait impls for every instance and type parameters on trait functions until plan B.
  - 8.2: "no impls yet" becomes a pointer to 8.6.
  - New **8.6, Generic impls**:
    - `impl<T> S<T>` with the parameters in order; `Self` is `S<T>`; calls `s.m()`, `S<int>::f()` and `Self::f()`; a copy per function and list of arguments, named as 8.5 names copies.
    - Impls on one instance, inherent and trait impls, and where they may live.
    - Hiding: the instance's function or trait impl wins, program-wide, in ordinary code and in copies; a hiding function has the generic one's signature (the calls table and the hiding table).
    - Type parameters on impl functions: the path `S<A>::f<B>`, the rule for `<` after `.name` with the parsing table, and the copy's arguments, the impl's then the function's.
- **[docs/tour.md](docs/tour.md):** part 1's §8 "Generics" gets a subsection "Methods on generic structs" with the code of `tests/run/generic_impls/`: `impl<T> Stack<T>`, `Stack<int>::new()`, `s.push(x)`, `s.map<double>(half)`, `impl Stack<int>` and `impl Stack<char>`'s own `push`. It loses part 1's note that methods come later.
- **[CLAUDE.md](CLAUDE.md):**
  - Architecture item 2: impl heads with type parameters, `NamePath::head_type_args`, `<` after `.name` and qualified names (`at_call_type_args`).
  - Item 3: generic impls, `ImplTable::type_symbols`, `Symbol::type`, `impl_type_params()`, `impl_head_type`, `Self` carrying the impl's type arguments, hiding in `lookup_impl_function`.
  - Item 4: `MemberLookup::owner`, `Expr::receiver_type`, `bind_function_type_args`, `same_signature`, G5.
  - Item 5: method copies, hiding in `Instances::copy_name`, guarded copies, generic copies in headers.
  - A "Decisions already made" bullet with the user's decisions and the accepted defaults.
  - Known gaps (below).
- **[NOTES.md](NOTES.md):** the status paragraph; a feature-table row; "What is left" lists plans B and C.
- **After plans/documentation-set.md:** part 1's `## Generics` section in `docs/rationale.md` gains a paragraph on methods of generic structs and hiding, and "Not chosen" gains "making a hiding instance impl an error"; `docs/from-c.md` gains a row mapping a macro-generated container's functions (`stack_int_push(&s, x)`) to `s.push(x)`.
- **Known gaps** to add to CLAUDE.md:
  - A statement that starts with `Stack<int>::f(…)` is read as a declaration.
  - A generic impl's static functions are not reached through a typedef of an instance.
  - `x.m < A > (y)`, where `A` names a type, is read as a call with type arguments; no C program writes it.

---

## Potential Challenges

- **Substitution before conversion checks.** In `method_call_type`, part 1's `check_argument_conversions` must see the substituted function type, or every call of a generic impl's method reports K2.
- **One instance, one tag.** Collection builds `Stack<int>` for an impl head with the same `TypeTable` calls the checker's lowering makes, and `same_signature` relies on both meaning one `TagInfo`. If part 1's `instance_tag` keys its map by argument pointers and a qualified argument is not interned, `impl Stack<const int>` would build a second tag. Lookups still match, because `type_symbols` is keyed by `mangled_type`. If two such tags ever reach `cove_types.h` or G5 fires wrongly, key part 1's `_instances` map by `mangled_type` of the arguments.
- **Hiding in two places.** `lookup_impl_function` and `Instances::copy_name` must agree on what hides what; both go through `hiding_function`'s rule (same name, same impl kind, same trait).
- **Shared `type_args` pointers for `Self`.** Resolving them twice is harmless. Never store results on the `Type` nodes themselves; the lowered types belong to each `NamePath`.
- **Header copies and `start_module`.** The header and the `.c` of one module each start a fresh registry, so a copy appears in both. The guard is what keeps one definition per translation unit.
- **`Expr::name` on a Member.** Only `type_args` and `type_arg_types` are used there. The printer's `member_text` must keep ignoring `name`.

---

## Critical Files

- [plans/generics.md](plans/generics.md): part 1, especially "Extension points for part 2", `Instances`, the `.c` layout and the K tables.
- [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): `c_struct_symbol`, `collect_impl`, `check_orphan_rule`, `impl_function_c_name`; the precedent for type symbols.
- [src/sema/impls.h](src/sema/impls.h), [src/sema/impls.cpp](src/sema/impls.cpp): `ImplTable`, `lookup_impl_function`, `find_trait_impl`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `check_impls`, `check_field_clashes`, `check_trait_function`, `member_call_type`, `method_call_type`, `receiver_kind`.
- [src/sema/check_type.cpp](src/sema/check_type.cpp): `lookup_member`, `lookup_own_member`, `lookup_at_depth`, `lookup_unpromoted`.
- [src/sema/resolve.cpp](src/sema/resolve.cpp): `resolve_impl`, `resolve_type_name`, `resolve_impl_path`, `resolve_type_function`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `chain_end`, `plain_base`, `c_typedef_struct`.
- [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): `parse_primary` and the postfix loop.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `receiver_text`, `call_text`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_header_copies`, `emit_module_header`, `emit_top_level_group`, `emit_module_source`.
- [docs/spec.md](docs/spec.md) sections 3.2 to 3.7 and 7.5.

---

## Non-Goals

- **Bounds, operator traits, trait impls for every instance of a generic struct, and type parameters on trait functions:** plan B.
- **Impls on built-in and pointer types:** plan C.
- **`->` with method type arguments:** `->` cannot call methods (spec 4.2).

---

## Addendum: Size estimate

Code lines (no comments or blank lines), then the total with this repo's doc comments and blank lines.

| File | Code | Total | What |
|---|---|---|---|
| `src/parse/ast.h` | 3 | 8 | `ImplDecl::type_params`, `head_type_args`, `receiver_type`; `generic_use` removed |
| `src/parse/parser_internal.h`, `parser.cpp` | 22 | 35 | impl parameters in pass 2, `angle_list_end`, `at_call_type_args` |
| `src/parse/parse_decl.cpp` | 14 | 22 | impl heads, type parameters on impl functions, P8 |
| `src/parse/parse_expr.cpp` | 16 | 24 | `Stack<int>::f<A>`, `s.m<A>(…)` |
| `src/sema/symbols.h`, `collect.cpp` | 7 | 14 | `Symbol::type`, `impl_type_params()`, `is_generic()` |
| `src/sema/types.h`, `types.cpp` | 10 | 16 | `bind_function_type_args`; moved mangling and spelling (declarations only) |
| `src/sema/impls.h`, `impls.cpp` | 30 | 50 | `type_symbols`, `impl_type_symbol`, hiding in lookup, `hiding_function`, `find_type_trait_impl` |
| `src/sema/lookup.h`, `lookup.cpp` | 25 | 38 | `impl_head_type`, `c_typedef_type` |
| `src/sema/collect_impls.cpp` | 24 | 37 | head kinds, G1, G1b, G2, G4, `type_symbol`, orphan, C names; C2 removed |
| `src/sema/resolve.cpp` | 32 | 48 | impl scope, `Self` arguments, static functions of instances, two lists, member arguments |
| `src/sema/check_internal.h`, `check_type.cpp` | 25 | 42 | owner, lookups with `generic`, `impl_target_type`, `lower_type_args`, `same_signature` |
| `src/sema/check_impl.cpp` | 42 | 62 | field clashes, trait target, G5, generic method calls, M1, M2 |
| `src/sema/check_expr.cpp`, `check.cpp` | 3 | 4 | two lists in `generic_function_type`; `note_generic_use` removed |
| `src/sema/check_inline.cpp` | −8 | −14 | the K6 path removed |
| `src/backend/instances.h`, `instances.cpp` | 40 | 62 | `ImplTable`, `copy_name` with hiding, `method_copy_name`, `spelled_type`, `impl_modules` |
| `src/backend/c_printer.cpp` | 10 | 15 | method copies, temporaries |
| `src/backend/emit_c.cpp` | 33 | 50 | generic impls, guards, header copies, includes |
| **Total** | **~325** | **~515** | |

The deletions (C2, K6, `generic_use`) are about 30 lines, so insertions come to about 545.

---

## Notes

[^override]: Hiding has to hold in copies, or `Stack<char>::of('a')` would call the generic `push` while `c.push('b')` calls the instance's. A copy is printed in whatever module uses it, so the printer cannot apply each module's imports to it. Making hiding program-wide gives one answer for every module. Ordinary code still follows spec 3.5, so a module that calls a hidden name without importing the hiding impl's module gets the error and the import hint, never the generic function behind its back.

[^call-args]: A method's name is not known when the parser reads `s.m<`, and `a.b < c` is a common comparison. The rule needs two signs at once: the token after `<` starts a type name, and the matching `>` is directly followed by `(`. A type name can never be a comparison's operand in C, so no C program changes meaning. The only Cove form it misreads is `x.m < S<A>::f() > (y)`: a member compared with a static call's result, then compared again. The rule costs `angle_list_end`, about 14 lines. Two alternatives were rejected: `s.m::<A>(x)`, since the user turned down `::<` for functions, and type arguments taken only from the arguments, which is inference, and inference is deferred.

[^self-args]: The alternative is a checker-side rule mapping `Self` to the instance in a generic impl. It would need the checker to know which impl it is in, and the printer to substitute a type with no `NamePath`. Copying the arguments into the path makes `Self` an ordinary written instance, `Stack<T>`, for every later stage.

[^type-symbols]: `ImplTable::by_type` is keyed by `const Symbol *`, and every impl lookup, the scope rule, uniqueness and conformance go through that key. One symbol per instance keeps all of them unchanged, as spec 3.7 did for C structs. The map is keyed by `mangled_type` because a semantic type is not interned by structure (qualified types are copies), while its mangled form is unique per type, as part 1's copy names already rely on.

[^guard]: Without the guard, a header's copy of `box__Stack__push__int` and the `.c` file's own copy would be two definitions of one `static` function in one translation unit, which C rejects. Two alternatives were rejected. A header-only name would give a second copy in the same translation unit. Leaving copies out of the `.c` when a header has them would make the `.c` depend on its includes.

---

## Implementation Notes

- **Size budget (user decision, 2026-11-21).** The first complete implementation measured 1,055 inserted and 735 net lines in `src/`, against the plan's 590 and 555. About 105 of the insertions are the move of the mangling and spelling functions from `instances.cpp` to `types.cpp`, which the plan requires but estimated as declarations only, so no implementation of this plan could meet the insertion limit. The user chose "cut, then raise": behaviour-preserving cuts first (G5's check folded into `check_impls`, one M1/M2 message, the in-order check folded into `generic_impl_type`, shorter `angle_list_end` exits, one include merge in `emit_generic_copies`), keeping every behaviour the plan specifies and no comment trimmed. The limits then became what remained, insertions counting the move: **1,045 inserted and 724 net** (`git diff --shortstat ee19017 -- src/`: 25 files changed, 1,045 insertions, 321 deletions). The audit fixes and the user decisions below grew that, mostly the typedef-transparent `impl_head_type`, to the **final size: 1,092 inserted and 768 net** (25 files changed, 1,092 insertions, 324 deletions).
- **A statement may start with `Stack<int>::f(…)`.** The plan lists it as a known gap. `Parser::at_generic_head` (a type name, its `<…>` and `::`) was needed anyway: without it `f(Stack<int>::of(5))` read the argument as a type (`ExprKind::TypeArg`) and `(Stack<int>::of(5))` as a cast. A type-name start never matches a generic head, and neither does a declaration start, which is one more line and removes the gap; the run test calls `Stack<int>::of(8).show();` bare, and spec 8.6 has the row.
- **Hiding looks only at inherent functions of the generic.** A generic struct cannot have trait impls until plan B (G2), so `lookup_impl_function`'s `generic` and `hiding_function` consider the generic's inherent functions only, and `find_type_trait_impl` is `impl_type_symbol` followed by `find_trait_impl` in `trait_call_type`. Plan B adds the trait half.
- **P8 is reported by `check_generic_declaration`,** which runs before `parse_impl_or_trait_function` for every declarator; it reads the impl being parsed from a new `Parser::_impl`, which also lets it apply part 1's return-list and variadic checks to every function of a generic impl, since those are generic too.
- **A type parameter's mangled form is `<T>`.** `mangled_type` read a `Param` as a builtin, so `Stack<T>` in a generic body mangled like `Stack<int>` and would have found that instance's impls; no type symbol's key contains `<`.
- **Helpers the plan did not name:** `copy_c_name` (the naming helper the plan moves, public in `types.h` because `Instances` needs it), `Checker::lookup_tag_impls` (the own-then-generic lookup the plan describes for `lookup_own_member` and `lookup_unpromoted`, in one place), `Checker::generic_method_type` (the generic half of `method_call_type`, split for length), `emit_generic_copies` with `GenericCopies` (the plan's "one helper" returning three texts), and `struct_reference_type` (`struct X` in an impl head, split out of `impl_head_type`). The resolver builds the instance of `S<int>::f` from the head's arguments with `impl_head_type` on each, not with the `NamePath` overload, which would need a non-const symbol.
- **`impl Vec2<int>` on a struct that is not generic** is reported in collection with part 1's R1 text ("'Vec2' is not generic, so it takes no type arguments (spec 8.3)"), and `impl<T> Vec2` with G1b.
- **Part 1's `tests/errors/generic_impl`** now expects G1, and the K6 line left `tests/diagnostics/generics_bodies`.
- **Audit round 1 fixes.** Each restores one rule:
  - *A generic function prints only its copies, wherever it is defined.* `emit_top_level_group` skipped the functions of an impl with type parameters, so a function with type parameters of its own in an impl of a struct that is not generic (`Vec2::of<int>`) was also printed as plain C naming `U`. The plan's step 18 tested the impl, not the function; the emitter now asks the function's symbol, `is_generic()`, which `emit_declarations` and part 1's file-scope check already read, so prototypes and definitions agree.
  - *`Self`'s type arguments are resolved once, in the impl's scope.* `Self` and `Self::f` share the impl head's `Type` nodes, and `resolve_type_args` resolved them again wherever `Self` was named, so a local `typedef long T` or a function's own `T` rebound `Self` for the whole impl (a G5 error in an unrelated function, or a copy whose `self` had the wrong instance). The plan's Potential Challenges called the second resolution harmless. `resolve_type_args` now leaves a `Self` path's arguments alone; `resolve_impl` resolves them, before any item. Readers: the checker lowers each `NamePath`'s own `type_arg_types`, so nothing else reads the nodes' bindings.
  - *Typedefs are transparent in an impl head's type arguments, as in every type argument (spec 8.3).* `impl_head_type` followed only plain typedef chains to a struct or a built-in, so `impl Box<TM>` with `typedef struct tm TM;` failed with G4 and `Stack<Text>::word()` with a pointer typedef missed the instance's own static function (or, unimported, called it without the 3.5 error). A Cove typedef is now its declared type read in its own module, so it covers what the checker's lowering covers; a typedef that contains itself names no type (the `expanding` list), since collection runs before the types header reports such a cycle. This also removed the known gaps "a typedef of an instance or a Cove typedef of a pointer is no impl head type argument".
  - *Tests the plan's Expected Behaviour implies:* the run test now covers type parameters on a non-generic struct's impl functions, the three `<` parsing rows, a function's own `T` hiding the impl's, `Tr::m(&s)` on an instance's trait impl, a typedef in `S<…>::f` and a module that calls a copy whose hider is in a module it does not import (`user.cove`, whose `.c` the project test checks for `main.cove.h`); the diagnostics tests cover the orphan rule on an instance and the 3.5 error for a hidden function out of scope. Each new case failed on the round 1 compiler where it covers a fixed bug.
  - The tour no longer says hiding needs the impl in scope, and `hiding_function`'s doc states both ways it is used.
- **Audit round 2 fixes.**
  - *Only `Self`'s copied arguments skip resolution.* The round 1 fix skipped every type argument of a path starting with `Self`, so the function's own arguments of `Self::conv<T>(…)` or `Self::conv<Pair<int, int>>(…)`, written by the user, stayed unresolved and lowered to unknown. `resolve_type_args` now skips `type_args` only for the unqualified `Self` type name, which `resolve_type_name` filled from the head, and `head_type_args` for any path starting with `Self`, which `resolve_impl_path` filled. The run test's `Cell<T>` calls both forms.
- **Audit round 3 fix (tests only).** No test covered the half of the `Self` rule that leaves `Self::f`'s copied head arguments alone: re-resolving them in the impl's last function, where a local typedef named `T` hides the impl's, rebinds `Self` for every function. `Cell<T>::reset`, the impl's last function, declares `typedef long T;` and calls `Self::make(self.v)`, and the run test fails with that guard removed.
- **Strict C warnings after the rebase onto main.** main's run tests compile the C with `-Wall -Wextra` and declaration warnings. A `.c` file that includes a header holding a generic copy printed the copy's prototype again (`-Wredundant-decls`), so `emit_generic_copies` guards each prototype as well as each definition. `x.m < A > (y)` with a value `A` is `X<Y>Z` to gcc's `-Wparentheses` in every spelling, so that case moved from the run test to `tests/diagnostics/generic_methods`, whose C is not compiled. `Cell<T>::reset` uses its local typedef in `(void)sizeof(T);`, and the project test expects `self`'s `[[maybe_unused]]`.
- **User decisions after the audit (2026-11-21).**
  - *A function's own type parameter may not reuse a name of its impl's type parameters.* The audit's round 2 fix had allowed it as shadowing; the user chose an error instead: "type parameter 'T' already names a type parameter of the impl (spec 8.6)", reported by `check_generic_declaration` at the parameter (`tests/errors/generic_impl_param_reuse`). Spec 8.6 states the rule in place of the shadowing sentence. No code existed only for shadowing: the guard on `Self`'s copied arguments still serves a local typedef named like the impl's parameter, which the run test's `Cell<T>::reset` covers.
  - *`Self` takes no written type arguments in a generic impl or an impl on one instance,* as already in an impl of a struct that is not generic. `Self<int>` there was accepted and meant `S<T…>`; `resolve_type_name` now reports part 1's R1 text ("'Self' is not generic, so it takes no type arguments (spec 8.3)") before giving `Self` the head's arguments (`tests/diagnostics/generic_self_args`).
