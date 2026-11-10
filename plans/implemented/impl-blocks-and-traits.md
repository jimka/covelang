---
depends-on: [type-checker]
touches-shared: [src/parse/ast.h, src/parse/ast.cpp, src/parse/parser_internal.h, src/parse/parser.cpp, src/parse/parse_decl.cpp, src/parse/parse_expr.cpp, src/sema/symbols.h, src/program.h, src/sema/collect.cpp, src/sema/resolve.cpp, src/sema/types.h, src/sema/types.cpp, src/sema/check_internal.h, src/sema/check.cpp, src/sema/check_expr.cpp, src/sema/check_type.cpp, src/backend/c_printer.cpp, src/backend/emit_c.cpp, docs/spec.md, docs/tour.md, CLAUDE.md, README.md]
---

# Impl Blocks and Traits — Implementation Plan

## Overview

This plan implements spec section 3 except composition: `impl T { ... }`, `impl Tr for T { ... }` and `trait Tr { ... }`; methods with an implicit `self` of type `T *`; `static` functions that have no `self`; `Self`; the program-wide rules (3.2 unique inherent names, 3.3 conformance and one impl per trait, 3.5 orphan rule and impl scope, 3.6 mangling and collisions); method calls `x.m(args)` resolved per 3.4 steps 1–4 and 6, with step 5 (composition) left for the composition plan; the qualified forms `T::f`, `T::Tr::f` and `Tr::m(p, args)`, also module-qualified (`http::Request::new()`, `impl io::Writer for Logger`); must-use, `[[discardable]]` and `[[export]]` on impl functions; and C emission.

Every stage changes. The parser accepts the blocks as two new top-level group kinds and gives each method a generated first parameter `self` ([src/parse/parse_decl.cpp:233](src/parse/parse_decl.cpp#L233)). Declaration collection gathers traits and impl blocks into a program-wide table, `Program::impls`, and checks the program-wide rules ([src/sema/collect.cpp:371](src/sema/collect.cpp#L371)). Name resolution binds `Self` and resolves `T::f` and `T::Tr::f` ([src/sema/resolve.cpp:324](src/sema/resolve.cpp#L324)). The type checker resolves `x.m()` and `Tr::m(p)`, checks trait conformance, and records each method call on the call expression ([src/sema/check_type.cpp:192](src/sema/check_type.cpp#L192)). The emitter writes prototypes into the impl module's header, definitions into its `.c`, and method calls as plain C calls ([src/backend/c_printer.cpp:106](src/backend/c_printer.cpp#L106)).

The examples in tour sections 3, 4 and 7 compile and run once this lands; section 5 (composition) and section 8 (which uses it) still do not.

---

## Architecture Decisions

### Impl and trait blocks are top-level declaration groups

The parser returns an `impl` or `trait` block as a `DeclGroup` of the new kind `GroupKind::Impl` or `GroupKind::Trait`, holding an `ImplDecl` or `TraitDecl` node, in `Ast::items` in source order. This follows the existing rule that static assertions and preprocessor lines are groups too ([src/parse/ast.h:275](src/parse/ast.h#L275)).[^groups] The blocks are allowed only at file scope.

### `self` is a generated first parameter, and `static` becomes "no self"

For each non-static function in an impl or trait, pass 1 inserts a `Param` named `self` with the type `Self *` at the front of the function's parameter list and sets `Decl::has_self`. For a `static` one, the parser sets `has_self = false` and removes `STORAGE_STATIC` from the group, because inside impls `static` does not mean module-private (spec 3.1). From then on `self` is an ordinary parameter: the resolver binds it like any parameter, the checker types it as `T *`, and the emitter prints it in prototypes and definitions without new code.[^self-param]

### `Self` is a type name the resolver binds to a symbol

The parser reads `Self` as a `TypeKind::Named` type, or as the first segment of a name path (`Self::new()`). The resolver binds it like a type name:

| Where | `NamePath::sym` | `NamePath::c_name` | Semantic type |
|---|---|---|---|
| inside `impl Vec2` (module `geo`) | the `Vec2` tag symbol | `struct geo__Vec2` | `struct Vec2` |
| inside `trait Measure` | the `Measure` trait symbol | empty (traits are never emitted) | the trait's placeholder tag, shown as `Self` |

`TypeTable::trait_self(trait)` makes one placeholder `TagInfo` per trait. Trait conformance substitutes the implementing struct for it.[^self-type]

### Pass 1 records impl function bodies; pass 2 parses them like other bodies

Impl function bodies are recorded as token ranges by `record_function_body` ([src/parse/parse_decl.cpp:405](src/parse/parse_decl.cpp#L405)), now allowed in the `DeclContext::Impl` context, and parsed by `parse_module_bodies` ([src/parse/parser.cpp:66](src/parse/parser.cpp#L66)), which also walks impl groups. The parser tracks where `Self` and `self` are allowed in a new member, `_self_scope`. `Decl::impl` points from each impl function to its block, so pass 2 knows a body belongs to a method or a static function.[^two-pass]

### Declaration collection owns traits, impl tables, mangling and the program-wide rules

Collection already gathers every module's declarations, binds imports, assigns mangled names and checks collisions ([src/sema/collect.cpp:371](src/sema/collect.cpp#L371)). It gains three jobs:

1. `ModuleCollector` declares each trait as a module-level symbol of the new kind `SymbolKind::Trait`.
2. After imports are bound, a new whole-program step `collect_impls` (in `src/sema/collect_impls.cpp`) resolves each impl's struct and trait, creates a `Symbol` per impl function with its mangled name, fills `Program::impls`, and checks spec 3.2 (unique inherent names), 3.3 (one impl per type per trait) and 3.5 (orphan rule).
3. `check_mangled_collisions` includes impl functions (spec 3.6).

Trait conformance needs semantic types, so the type checker does it (decision below).[^collect-stage]

### Impl functions are symbols outside the module namespace

Each impl function becomes a `Symbol` of kind `Function` with `Symbol::impl` pointing at its `ImplInfo`. These symbols live in the new `ModuleScope::impl_functions`, not in `ModuleScope::symbols`, so `new` in `impl Vec2` never clashes with a top-level `new`. Making them symbols lets the existing code that takes a `Symbol` serve them unchanged: `Checker::name_type`, must-use (`is_discardable`), `prototype_text` and the collision check.[^symbols]

### One module-level lookup serves collection and resolution

The resolver's file-scope lookup (`lookup_file_scope`, `lookup_qualified`, [src/sema/resolve.cpp:245](src/sema/resolve.cpp#L245)) moves into a new `src/sema/lookup.cpp` as two free functions: `reference_length` (does a path start with `module::`?) and `lookup_module_level`. Collection needs them to resolve `impl geo::Vec2` and `impl io::Writer for Logger` before name resolution runs. The resolver keeps its existing error messages around them.[^lookup]

### The resolver resolves `T::f` and `T::Tr::f`; the checker resolves `Tr::m`

A qualified value name splits into a head and the rest. The head is one segment, or two when the first is a module bound in the file; `Self` is always a one-segment head.

| Name | Head | Rest | Form | Resolved by |
|---|---|---|---|---|
| `lib::twice` | `lib::twice` | — | plain `module::name` | resolver, as today |
| `Vec2::new` | `Vec2` (struct) | `new` | `T::f` | resolver: `sym` and `c_name` of the function |
| `geo::Vec2::new` | `geo::Vec2` (struct) | `new` | `T::f` | resolver |
| `Self::new` | `Self` | `new` | `T::f` | resolver |
| `Vec2::Default::zero` | `Vec2` (struct) | `Default`, `zero` | `T::Tr::f` | resolver |
| `geo::Vec2::geo::Default::zero` | `geo::Vec2` | `geo::Default`, `zero` | `T::Tr::f` | resolver |
| `Measure::area` | `Measure` (trait) | `area` | `Tr::m` | resolver checks the trait declares `area` and sets `sym` to the trait; the checker picks the impl from the first argument's type |

`T::f` finds a static function with the same precedence as a method call (inherent first, then exactly one trait impl, spec 3.4); methods of that name are ignored (decision 8). `T::Tr::f` must find a static function in `Tr`'s impl for `T`. `Tr::m` must name a method of `Tr`.[^tr-m]

### Method calls resolve in `Checker::lookup_member` and are recorded on the call

`lookup_member` ([src/sema/check_type.cpp:192](src/sema/check_type.cpp#L192)) keeps step 2 (fields) and adds steps 3–4 through `lookup_impl_function`: inherent impls in scope, then trait impls in scope, where exactly one may define a method of that name; static functions of that name are ignored (decision 8). For a resolved method call, the checker sets two new annotations on the `Call` expression: `Expr::method` (the impl function's symbol) and `Expr::receiver` (how `self` is passed). `call_text` prints them. This is the same pattern as `Expr::auto_derefs`, which the type-checker plan's addendum reserved for this use ([plans/implemented/type-checker.md](plans/implemented/type-checker.md), "Addendum: How later plans slot in").[^annotations]

### The receiver is `&x`, the pointer itself, or a one-element array compound literal

| Receiver `x` in `x.m(args)` | `ReceiverKind` | `self` argument in C |
|---|---|---|
| struct lvalue (`v`, `c.pos`, `a[1]`, `*p`, `(Vec2){ 0, 2 }`) | `Address` | `&v`, `&c.pos`, … |
| pointer chain, `auto_derefs` = k ≥ 1 | `Pointer` | `p` (k = 1), `*pp` (k = 2), `**ppp` (k = 3) |
| struct that is not an lvalue (a call result, `?:`, assignment, comma, a member of one of these) | `Temporary` | `(struct geo__Vec2[1]){ geo__Vec2__new(1, 1) }` |
| struct-typed `_Generic` selection, or a non-deref member of one | — | error (decision 5) |

The `Pointer` row is spec 4.1 rule 4: the pointer that points straight at the struct is passed unchanged. The `Temporary` row is spec 3.4 step 6. The one-element array compound literal decays to `struct T *`, and a compound literal lives until the end of its enclosing block, which covers the full expression in standard C. Chains like `v.scale(2).scale(0.25f)` need nothing extra: the inner call returns a pointer, so the outer receiver is `Pointer`.[^temporary]

### Trait conformance compares semantic types with `Self` replaced by `T`

For `impl Tr for T`, the checker compares each trait declaration's type (`decl_type`, which contains the trait's `Self` placeholder) with the impl function's type using the new `matches_trait_type`. It also requires static-ness to match, every declared function to be defined, and nothing else to be defined.

| Trait declares | Impl defines (for `Circle`, or `Vec2` in row 2) | Match | Why |
|---|---|---|---|
| `float area();` | `float area()` | yes | `self`: `Self *` against `struct Circle *`, with `Self` ↦ `Circle` |
| `static Self zero();` | `static Vec2 zero()` | yes | `Self` ↦ `Vec2`; the impl may write `Self` or `Vec2` |
| `void put(int n);` | `void put(const int n)` | yes | top-level parameter qualifiers do not affect a C function type |
| `void set(const char *s);` | `void set(char *s)` | no | qualifiers below the top level must match |
| `float area();` | `double area()` | no | return types differ |
| `size_t len();` | `size_t len()` | yes | `size_t` is a C typedef the frontend cannot see; unknown matches anything |

Parameter names and attributes are not compared.[^matching]

### The impl scope rule lives in one function

`impl_in_scope(from, impl_module)` is true when `impl_module` is `from` or appears in `from.deps` (the directly imported modules). Every lookup of an impl function, by the resolver or the checker, goes through it. A function that exists but is out of scope gives the normal "not found" error with a hint naming the module to import.[^scope]

### Emission reuses the symbol-driven header and the group-driven `.c`

`sorted_symbols` ([src/backend/emit_c.cpp:77](src/backend/emit_c.cpp#L77)) also returns the module's impl functions, so `emit_module_header` writes their prototypes into the impl module's header. Callers can see them, because the scope rule requires callers to import that module directly, and every `.c` includes its direct imports' headers. `emit_top_level_group` ([src/backend/emit_c.cpp:432](src/backend/emit_c.cpp#L432)) emits an impl group's function definitions and the preprocessor lines inside impl and trait bodies, in source order. Mangling follows spec 3.6 and uses the path of `T` and `Tr` (module prefix plus source name), not their C names:

| Declaration | Module of the impl | C name |
|---|---|---|
| `new` in `impl Vec2` (`Vec2` in `geo`) | `geo` | `geo__Vec2__new` |
| `dot` in `impl Vec2` (extension method) | `util::mathx` | `geo__Vec2__dot` |
| `area` in `impl Measure for Circle` (both in `geo`) | `geo` | `geo__Circle__geo__Measure__area` |
| `write` in `impl io::Writer for Request` | `net::http` | `net__http__Request__io__Writer__write` |
| `[[export("vec2_length")]] float length()` | `geo` | `vec2_length` |

[^export-path]

### Where the spec is silent: the user's decisions

Six points have no answer in the spec. The user decided them (see [Decisions](#decisions)), and CLAUDE.md records all six as scaffold choices.

1. Impl targets are structs declared in a Cove module, named by their tag or by a typedef that denotes exactly that struct (`typedef struct Vec2 Vec2;`, `typedef struct Vec2 V;`, or a typedef of such a typedef, with no qualifiers or declarator parts). `impl V`, `V::new()` and `impl Tr for V` all mean `struct Vec2`: the impl registers under the struct's symbol, mangling uses the struct's name (`geo__Vec2__new`), and `Self` is `struct geo__Vec2`. Unions, enums, typedefs of anything else (pointers, qualified structs, C types) and C structs are rejected, also as the `T` of `T::f`. See `struct_behind` under [Impl lookup](#impl-lookup-implscpp).
2. `p->m()` is an error that suggests `.`, because spec 4.2 keeps `->` with its C meaning.
3. `[[discardable]]` on a trait's function declaration has no effect on must-use (the impl function's own attributes decide), and collection warns about it: `"'[[discardable]]' on trait function 'Tr::f' has no effect; put it on the function in each impl (spec 6)"`. The attribute is still stripped from the C output like any Cove attribute.
4. `Tr::m(p, args)` requires `p` to have type `T *` exactly; no auto-deref or `&` is applied.
5. A method call whose receiver is a `_Generic` selection of struct type (directly, through parentheses, or through `.` members that do not auto-deref) is an error, because the frontend cannot tell whether the selected association is an lvalue: `"cannot call method 'm' on a '_Generic' selection; store the result in a variable first"`. A `_Generic` that yields a pointer auto-derefs and is a `Pointer` receiver as usual.
6. Preprocessor lines inside impl and trait bodies pass through to the `.c` in place.

Spec section 8's open questions stay open: no `const self` (a method called on a `const` receiver gets the C compiler's discarded-qualifier warning), and no private impl members (every impl function gets a prototype in its module's header).

---

## Public API

```cpp
// src/parse/ast.h

struct ImplDecl;   // forward declarations next to the existing ones (line 18)
struct TraitDecl;

enum class GroupKind : uint8_t {
    Declarations,
    StaticAssert,
    Directive,
    /** `impl T { ... }` or `impl Tr for T { ... }` at file scope (spec 3.2, 3.3); see DeclGroup::impl. */
    Impl,
    /** `trait Tr { ... }` at file scope (spec 3.3); see DeclGroup::trait. */
    Trait,
};

struct Decl {
    // ... existing fields ...

    /** The impl block that defines this function, or null. Pass 2 uses it to allow `Self` and `self`. */
    ImplDecl *impl = nullptr;

    /** Impl and trait functions: true for methods, which get the generated first parameter `self` (spec 3.1). */
    bool has_self = false;
};

struct DeclGroup {
    // ... existing fields ...

    // Impl, Trait
    ImplDecl *impl = nullptr;
    TraitDecl *trait = nullptr;
};

/** An impl block (spec 3.2, 3.3). It ends at its closing brace (spec 7.2). */
struct ImplDecl {
    Loc loc;

    /** The struct the functions attach to, possibly qualified. Collection fills `sym`. */
    NamePath target;

    /** The trait implemented, possibly qualified; empty for an inherent impl. Collection fills `sym`. */
    NamePath trait;

    /** Function definitions (one per group) and preprocessor lines, in source order. */
    std::vector<DeclGroup *> items;

    bool is_trait_impl() const;   // !trait.segments.empty()
};

/** A trait declaration (spec 3.3). It ends at its closing brace (spec 7.2). */
struct TraitDecl {
    Loc loc;
    Ident name;

    /** Function declarations and preprocessor lines, in source order. */
    std::vector<DeclGroup *> items;

    /** Collection: the trait's symbol. */
    Symbol *sym = nullptr;
};

/** How a method call passes its receiver as `self` (spec 3.4 step 6, 4.1 rule 4). */
enum class ReceiverKind : uint8_t {
    /** No implicit receiver: an ordinary call, or `Tr::m(p, args)`, where `p` is already the first argument. */
    None,
    /** `&x`: the receiver is a struct lvalue. */
    Address,
    /** The receiver after all but one auto-deref level: `p`, `*pp`, `**ppp`. */
    Pointer,
    /** `(struct T[1]){ x }`: the receiver is not an lvalue; the array decays to a pointer to the copy. */
    Temporary,
};

struct Expr {
    // ... existing fields ...

    /** Type checking: for a call of an impl function through `x.m()` or `Tr::m(p)`, the function's symbol. */
    const Symbol *method = nullptr;

    /** Type checking: for `x.m()`, how `x` is passed as `self`. */
    ReceiverKind receiver = ReceiverKind::None;
};

class Ast {
public:
    // ... existing members ...
    ImplDecl *new_impl(const Loc &loc);
    TraitDecl *new_trait(const Loc &loc);

private:
    std::deque<ImplDecl> _impls;
    std::deque<TraitDecl> _traits;
};
```

```cpp
// src/sema/symbols.h

struct ImplInfo;   // forward declaration, defined in sema/impls.h

enum class SymbolKind : uint8_t {
    Function,
    Variable,
    Typedef,
    Tag,
    EnumConstant,
    /** A trait (spec 3.3). Traits share the module namespace but have no C symbol. */
    Trait,
};

struct Symbol {
    // ... existing fields ...

    /** Function: the impl block that defines it, or null for a top-level function. */
    ImplInfo *impl = nullptr;

    /** Trait: its declaration. */
    TraitDecl *trait_def = nullptr;
};

struct ModuleScope {
    // ... existing fields ...

    /**
     * Functions of the impl blocks in this module (spec 3). They are not names in the module's namespace: calls find
     * them through their struct type (spec 3.4).
     */
    std::vector<std::unique_ptr<Symbol>> impl_functions;
};
```

```cpp
// src/sema/impls.h (new)

/** One impl block after collection. */
struct ImplInfo {
    ImplDecl *decl = nullptr;
    Module *module = nullptr;          // the module containing the impl; decides scope (spec 3.5)
    Symbol *type = nullptr;            // the struct T
    Symbol *trait = nullptr;           // Tr, or null for an inherent impl
    std::unordered_map<std::string, Symbol *> functions;   // by name
};

/** Every impl of one struct type. */
struct TypeImpls {
    std::unordered_map<std::string, Symbol *> inherent_functions;   // unique program-wide (spec 3.2)
    std::vector<ImplInfo *> trait_impls;                            // at most one per trait (spec 3.3), in collection order
};

/** The program's impl blocks, by struct type (spec 3). Filled by declaration collection. */
class ImplTable {
public:
    /** Add an impl block; the entry's address never changes. */
    ImplInfo &add(ImplDecl &decl, Module &module, Symbol &type, Symbol *trait);

    /** The impls of `type`, created empty on first use. */
    TypeImpls &impls_of(const Symbol &type);

    /** The impls of `type`, or null if it has none. */
    const TypeImpls *find(const Symbol &type) const;

    /** Every impl block, in collection order. */
    const std::deque<ImplInfo> &all() const;

private:
    std::deque<ImplInfo> _impls;
    std::unordered_map<const Symbol *, TypeImpls> _by_type;
};

/** The outcome of looking up an impl function by name from one module (spec 3.4 steps 3–4, 3.5). */
struct ImplLookup {
    enum class Outcome : uint8_t { Found, NotFound, Ambiguous };

    Outcome outcome = Outcome::NotFound;
    Symbol *function = nullptr;              // Found
    std::vector<Symbol *> candidates;        // Ambiguous: one per trait impl in scope that defines the name
    Symbol *out_of_scope = nullptr;          // NotFound: a function of that name the module cannot see, for a hint
};

/** True if functions of an impl in `impl_module` can be called from `from` (spec 3.5). */
bool impl_in_scope(const Module &from, const Module &impl_module);

/** Look up `name` among the impls of `type` visible from `from`: inherent first, then exactly one trait impl. */
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from);

/** The impl of `trait` for `type`, or null. Scope is not checked. */
const ImplInfo *find_trait_impl(const ImplTable &table, const Symbol &type, const Symbol &trait);

/** The trait's declaration of function `name`, or null. */
const Decl *find_trait_function(const TraitDecl &trait, const std::string &name);

/** How an impl function is named in diagnostics: `Vec2::new`, `Circle::Measure::area`. */
std::string impl_function_spelling(const Symbol &function);
```

```cpp
// src/sema/lookup.h (new)

/** Number of leading segments that name one module-level declaration: 2 for `m::name` when `m` is a module bound in this file, else 1 (spec 2.5). */
size_t reference_length(const Module &module, std::span<const Ident> segments);

/**
 * Look up a one- or two-segment module-level reference in `module`'s file scope (spec 2.5). One segment: the module's
 * own symbols, then selective imports; null without an error if neither has it (a name from C). Two segments: the
 * declaration in the module bound as the first; reports an error and returns null if it is missing or static.
 */
Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference);

/**
 * The Cove struct a type symbol denotes exactly, or null (decision 1). A struct tag denotes itself. A typedef
 * denotes the struct its declared type names when that type is a plain base type (`decl->type == group->base`, no
 * qualifiers, no attributes) of kind `Tag` with a struct reference or `Named`, looked up with `lookup_module_level`
 * from the typedef's own module (`sym.module`), following typedef chains. Anything else is null: unions, enums,
 * pointers, qualified or C types, and names that do not resolve.
 */
Symbol *struct_behind(const Symbol &sym);
```

`struct_behind` runs before name resolution, so it cannot rely on `NamePath::sym` inside the typedef's type; it looks the name up itself. Cove allows use before declaration, so a malformed program can make a typedef cycle (`typedef A B; typedef B A;`); track visited symbols so the walk always ends, and return null on a cycle. `typedef struct X X;` needs no special case: collection already makes that typedef an alias of the tag symbol (`collect_tag_alias`, [collect.cpp:167](src/sema/collect.cpp#L167)).

```cpp
// src/sema/collect_internal.h (new): shared by collect.cpp and collect_impls.cpp

/** How a symbol is described in diagnostics: "function 'f'", "trait 'Measure'", "function 'Vec2::new'". */
std::string describe_symbol(const Symbol &sym);

/** The C name given by `[[export("name")]]` on either attribute list, or empty; reports a malformed attribute. */
std::string export_name(const Attributes &group_attrs, const Attributes &decl_attrs);

/** Collect every impl block into Program::impls and check spec 3.2, 3.3 (one impl per trait) and 3.5 (orphan rule). */
void collect_impls(Program &program);
```

```cpp
// src/sema/types.h

struct TagInfo {
    // ... existing fields ...
    const Symbol *sym = nullptr;     // the module-level tag symbol; null for block-scope, anonymous and C tags
    bool is_trait_self = false;      // the placeholder for `Self` in a trait's declarations; shown as `Self`
};

class TypeTable {
public:
    // ... existing members ...

    /** The placeholder tag for `Self` in `trait`'s declarations, one per trait. */
    TagInfo &trait_self(const Symbol &trait);

private:
    std::unordered_map<const Symbol *, TagInfo *> _trait_selves;
};

/**
 * Type equality for trait signatures (spec 3.3): structural, with qualifiers compared below the top level of each
 * parameter and the return type, parameter lists and variadic-ness compared, the tag `self_placeholder` equal to
 * `self_type`, and unknown equal to anything.
 */
bool matches_trait_type(const SemType *trait, const SemType *impl, const TagInfo *self_placeholder, const TagInfo *self_type);
```

```cpp
// src/program.h, in struct Program
/** Every impl block, by struct type (spec 3); filled by declaration collection. */
ImplTable impls;
```

`check_types(Program &)`, `resolve_names(Program &)`, `collect_declarations(Program &)` and the parser entry points keep their signatures, so `src/main.cpp` does not change.

---

## Internal Structure

### Parser (`parser_internal.h`, `parser.cpp`, `parse_decl.cpp`, `parse_expr.cpp`)

New members of `Parser`:

```cpp
/** Where `Self` and `self` may appear (spec 3.1). */
enum class SelfScope : uint8_t {
    None,        // outside impls and traits: neither
    Signature,   // the items of an impl or trait block: `Self` only
    StaticBody,  // the body of a static impl function: `Self` only; `self` gets a targeted error
    MethodBody,  // the body of a method: both
};

// DeclContext gains Impl and Trait.

DeclGroup *parse_impl();
DeclGroup *parse_impl_function(ImplDecl *impl);
DeclGroup *parse_trait();
DeclGroup *parse_trait_function();
void apply_static(DeclGroup *group);     // static -> has_self, add `self` to methods
void add_self_parameter(Decl *method);
bool at_self_type(size_t ahead) const;   // `Self` not followed by `::`
Expr *parse_self();

SelfScope _self_scope = SelfScope::None;
```

```cpp
/** Parse `impl T { ... }` or `impl Tr for T { ... }` (spec 3.2, 3.3); the block ends at its `}` (spec 7.2). */
DeclGroup *Parser::parse_impl() {
    Loc loc = advance().loc;
    ImplDecl *impl = _ast.new_impl(loc);
    NamePath first = parse_name_path();

    if (accept("for")) {
        impl->trait = std::move(first);
        impl->target = parse_name_path();
    } else {
        impl->target = std::move(first);
    }

    expect("{", "to open the impl block");
    _self_scope = SelfScope::Signature;

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fail(loc, "impl block is never closed");
        }

        if (peek().kind == TokenKind::Directive) {
            impl->items.push_back(parse_directive());
        } else if (!accept(";")) {
            impl->items.push_back(parse_impl_function(impl));
        }
    }

    advance();
    accept(";");
    _self_scope = SelfScope::None;

    DeclGroup *group = _ast.new_group(GroupKind::Impl, loc);
    group->impl = impl;

    return group;
}

/** Parse one function definition inside an impl block. */
DeclGroup *Parser::parse_impl_function(ImplDecl *impl) {
    DeclGroup *group = parse_declaration(DeclContext::Impl, true);
    bool one_function = group->kind == GroupKind::Declarations && group->decls.size() == 1 &&
                        group->decls[0]->is_function() && group->decls[0]->init == nullptr;

    if (!one_function) {
        fail(group->loc, "an impl block can only contain function definitions (spec 3.2)");
    }

    Decl *decl = group->decls[0];

    if (!decl->has_body) {
        fail(decl->name.loc, "'" + decl->name.name + "' in an impl block needs a body (spec 3.2)");
    }

    decl->impl = impl;
    apply_static(group);

    return group;
}

/**
 * Inside impls and traits `static` means only "no self" (spec 3.1): methods get the generated `self` parameter, and
 * the storage class is dropped, because impl functions are never module-private.
 */
void Parser::apply_static(DeclGroup *group) {
    bool is_static = (group->storage & STORAGE_STATIC) != 0;
    group->storage = static_cast<uint8_t>(group->storage & ~STORAGE_STATIC);

    for (Decl *decl : group->decls) {
        decl->has_self = !is_static;

        if (decl->has_self) {
            add_self_parameter(decl);
        }
    }
}

/** Insert `Self *self` as the method's first parameter (spec 3.1). */
void Parser::add_self_parameter(Decl *method) {
    Loc loc = method->name.loc;
    Type *self_type = _ast.new_type(TypeKind::Named, loc);
    self_type->name.segments.push_back(Ident{"Self", loc});

    Type *pointer = _ast.new_type(TypeKind::Pointer, loc);
    pointer->base = self_type;

    Param self;
    self.name = Ident{"self", loc};
    self.type = pointer;

    std::vector<Param> &params = method->type->params;
    params.insert(params.begin(), std::move(self));
}
```

`parse_trait` has the same shape as `parse_impl`: `advance()`, `trait->name = expect_identifier("a trait name")`, `expect("{", "to open the trait")`, the same item loop with the message `"trait is never closed"` and `parse_trait_function()`, then a `GroupKind::Trait` group. `parse_trait_function` calls `parse_declaration(DeclContext::Trait, true)` and requires a `Declarations` group with at least one declarator, every declarator a function with no initializer, else `fail(group->loc, "a trait can only contain function declarations (spec 3.3)")`; then `apply_static(group)`.

Other parser edits:

| Function | Change |
|---|---|
| `parse_top_level_item` ([parse_decl.cpp:233](src/parse/parse_decl.cpp#L233)) | before `reject_unsupported_keyword()`: `if (at("impl")) return parse_impl(); if (at("trait")) return parse_trait();` |
| `reject_unsupported_keyword` ([parser.cpp:195](src/parse/parser.cpp#L195)) | `impl`/`trait`: message becomes `"'" + text + "' blocks are only allowed at file scope (spec 3)"`. The `self`/`Self` branch is deleted. `import` and `compose` stay. |
| `check_specifiers_allowed` ([parse_decl.cpp:489](src/parse/parse_decl.cpp#L489)) | `case DeclContext::Impl: case DeclContext::Trait: storage_ok = (spec.storage & ~STORAGE_STATIC) == 0;` (`inline` and `_Noreturn` stay allowed). The failure message for these two contexts is `"only 'static' is allowed on a function in an impl or trait (spec 3.1)"`. |
| `parse_init_declarator` ([parse_decl.cpp:393](src/parse/parse_decl.cpp#L393)) | skip `declare(...)` when `ctx` is `Impl` or `Trait`: impl function names are not file-scope names. |
| `record_function_body` ([parse_decl.cpp:405](src/parse/parse_decl.cpp#L405)) | first `if (ctx == DeclContext::Trait) fail_here("trait functions cannot have a body; v0 has no default method bodies (spec 3.3)");` then fail as today unless `ctx` is `TopLevel` or `Impl`. |
| `parse_explicit_type_specifier` ([parse_decl.cpp:557](src/parse/parse_decl.cpp#L557)) | before the identifier branch: `if (at_self_type(0))` make a `TypeKind::Named` type whose `name = parse_name_path()`. |
| `parse_name_path` ([parser.cpp:324](src/parse/parser.cpp#L324)) | if `at("Self")`: fail with `"'Self' can only be used inside an impl or trait (spec 3.1)"` when `_self_scope == SelfScope::None`, else push `Ident{"Self", loc}` and advance; otherwise `expect_identifier` as today. The `::` loop is unchanged. |
| `at_type_name_start` ([parser.cpp:276](src/parse/parser.cpp#L276)), `at_declaration_start` ([parser.cpp:302](src/parse/parser.cpp#L302)) | the keyword branch also returns true for `at_self_type(...)`. `Self::new();` starts an expression; `Self v = …;` and `(Self){ … }` start a type. |
| `parse_primary` ([parse_expr.cpp:304](src/parse/parse_expr.cpp#L304)) | after `reject_unsupported_keyword()`: `if (tok.is("self")) return parse_self();` and `if (tok.is("Self") && at("::", 1))` return a `Name` expression whose `name = parse_name_path()`. A lone `Self` falls through to the existing "expected an expression" error. |
| `parse_function_body` ([parser.cpp:99](src/parse/parser.cpp#L99)) | set `_self_scope` to `None` if `function->impl == nullptr`, else `MethodBody` if `function->has_self`, else `StaticBody`; reset to `None` at the end. |
| `parse_module_bodies` ([parser.cpp:66](src/parse/parser.cpp#L66)) | for a `GroupKind::Impl` group, walk `group->impl->items` and parse every declarator with `has_body`. |

```cpp
/** Parse `self` (spec 3.1): a name for the method's generated first parameter. */
Expr *Parser::parse_self() {
    const Token &tok = peek();

    if (_self_scope == SelfScope::StaticBody) {
        fail(tok.loc, "'self' cannot be used in a static function (spec 3.1)");
    }

    if (_self_scope != SelfScope::MethodBody) {
        fail(tok.loc, "'self' can only be used inside a method (spec 3.1)");
    }

    Expr *name = _ast.new_expr(ExprKind::Name, tok.loc);
    name->name.segments.push_back(Ident{"self", advance().loc});

    return name;
}
```

### Collection (`collect.cpp`, `collect_impls.cpp`)

`ModuleCollector::collect` ([collect.cpp:55](src/sema/collect.cpp#L55)) handles `GroupKind::Trait` before the `Declarations` check by calling a new `declare_trait(TraitDecl *)`. That method reports a clash with an existing own symbol through `report_redeclaration`, else adds a `SymbolKind::Trait` symbol with `c_name = _module.mangle_prefix + "__" + name`, sets `sym->trait_def` and `trait->sym`, and reports a duplicate function name inside the trait with `report_redefinition`. It also warns, for each trait function declarator whose own attributes or group attributes include `[[discardable]]`, at the attribute's location: `"'[[discardable]]' on trait function 'Shape::area' has no effect; put it on the function in each impl (spec 6)"` (decision 3; a warning, so `-Werror` makes it an error). Impl groups are skipped there.

`collect_declarations` becomes: collect every module, bind every module's imports, `collect_impls(program)`, `check_mangled_collisions(program)`. `check_mangled_collisions` skips `SymbolKind::Trait` and adds every symbol in `module->scope.impl_functions`. The anonymous-namespace `describe` becomes `describe_symbol`: a new `Trait` case returns `"trait '" + name + "'"`, and a function with `impl != nullptr` returns `"function '" + impl_function_spelling(sym) + "'"`. `ModuleCollector::export_name` becomes the free function `export_name` (body unchanged).

```cpp
// collect_impls.cpp, anonymous namespace

/** Resolve an impl's struct (spec 3): a struct declared in a Cove module. Reports and returns null otherwise. */
Symbol *resolve_impl_struct(const Module &module, const NamePath &path) {
    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a struct (spec 3)");

        return nullptr;
    }

    Symbol *sym = lookup_module_level(module, path.segments);

    if (sym == nullptr) {
        if (!path.is_qualified()) {
            error(path.loc(), "unknown struct '" + path.spelling() + "' in impl; impl blocks need a struct declared in a "
                              "Cove module (spec 3)");
        }

        return nullptr;
    }

    Symbol *target = struct_behind(*sym);

    if (target == nullptr) {
        error(path.loc(), "'" + path.spelling() + "' is not a struct; impl blocks attach functions to structs (spec 3)");

        return nullptr;
    }

    return target;
}
```

`impl.target.sym` is set to the returned struct symbol (not the typedef), so the resolver's `Self` and the emitter see the struct.

`resolve_impl_trait` mirrors it with the messages `"'X' does not name a trait (spec 3)"`, `"unknown trait 'X'"` and `"'X' is not a trait"`.

```cpp
/** Register one impl block (spec 3.2, 3.3, 3.5). */
void collect_impl(ImplTable &table, Module &module, ImplDecl &impl) {
    Symbol *type = resolve_impl_struct(module, impl.target);
    Symbol *trait = impl.is_trait_impl() ? resolve_impl_trait(module, impl.trait) : nullptr;

    if (type == nullptr || (impl.is_trait_impl() && trait == nullptr)) {
        return;
    }

    impl.target.sym = type;
    impl.trait.sym = trait;

    if (trait != nullptr && (!check_orphan_rule(module, impl, *type, *trait) || implements_already(table, impl, *type, *trait))) {
        return;
    }

    TypeImpls &impls = table.impls_of(*type);
    ImplInfo &info = table.add(impl, module, *type, trait);

    for (DeclGroup *item : impl.items) {
        if (item->kind == GroupKind::Declarations) {
            add_impl_function(module, info, impls, *item->decls.front());
        }
    }

    if (trait != nullptr) {
        impls.trait_impls.push_back(&info);
    }
}
```

- `check_orphan_rule`: passes if `&module == type.module || &module == trait.module`; otherwise reports at `impl.loc`: `"impl of trait 'T' for 'P' must be in module 'lib', which declares 'P', or in module 'shapes', which declares 'T' (orphan rule, spec 3.5)"` (with the real names).
- `implements_already`: if `table.find(type)` has a trait impl with the same `trait`, reports `"'P' already implements trait 'T' (spec 3.3)"` at `impl.loc` plus `note(previous->decl->loc, "previous impl is here")`.
- `add_impl_function`: for an inherent impl, an existing `impls.inherent_functions[name]` gives `"'P' already has a function named 'get' (spec 3.2)"` at the new function's name plus `note(previous->loc, "previous definition is here")`. For a trait impl, an existing `info.functions[name]` gives `"redefinition of 'area'"` plus the same note. Otherwise it creates the symbol (`kind = Function`, `name`, `module`, `loc = decl.name.loc`, `decl = definition = &decl`, `impl = &info`, `c_name = impl_function_c_name(info, decl)`), moves it into `module.scope.impl_functions`, records it in `info.functions` (and in `impls.inherent_functions` for an inherent impl), and sets `decl.sym` and `decl.c_name`.

```cpp
/** Spec 3.6: `<path of T>__m` or `<path of T>__<path of Tr>__m`, unless `[[export]]` names the function. */
std::string impl_function_c_name(const ImplInfo &info, const Decl &decl) {
    if (std::string exported = export_name(decl.group->attrs, decl.attrs); !exported.empty()) {
        return exported;
    }

    std::string name = symbol_path(*info.type) + "__";

    if (info.trait != nullptr) {
        name += symbol_path(*info.trait) + "__";
    }

    return name + decl.name.name;
}

/** The path of a module-level declaration as spec 3.6 uses it: module prefix plus source name, ignoring [[export]]. */
std::string symbol_path(const Symbol &sym) {
    return sym.module->mangle_prefix + "__" + sym.name;
}
```

### Impl lookup (`impls.cpp`)

```cpp
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from) {
    ImplLookup result;
    const TypeImpls *impls = table.find(type);

    if (impls == nullptr) {
        return result;
    }

    if (auto it = impls->inherent_functions.find(name); it != impls->inherent_functions.end()) {
        if (impl_in_scope(from, *it->second->impl->module)) {
            result.outcome = ImplLookup::Outcome::Found;
            result.function = it->second;

            return result;
        }

        result.out_of_scope = it->second;
    }

    for (const ImplInfo *impl : impls->trait_impls) {
        auto it = impl->functions.find(name);

        if (it == impl->functions.end()) {
            continue;
        }

        if (impl_in_scope(from, *impl->module)) {
            result.candidates.push_back(it->second);
        } else if (result.out_of_scope == nullptr) {
            result.out_of_scope = it->second;
        }
    }

    if (result.candidates.size() == 1) {
        result.outcome = ImplLookup::Outcome::Found;
        result.function = result.candidates.front();
        result.candidates.clear();
    } else if (result.candidates.size() > 1) {
        result.outcome = ImplLookup::Outcome::Ambiguous;
    }

    return result;
}
```

`impl_in_scope`: `&from == &impl_module || std::find(from.deps.begin(), from.deps.end(), &impl_module) != from.deps.end()`.

Precedence, which the resolver and the checker both inherit from this function. Each lookup asks for one kind, methods for `x.m()` and static functions for `T::f` (decision 8), and the table counts only functions of that kind:

| Lookup of `m` on `T` | In scope | Result |
|---|---|---|
| inherent `m`, `Describe::m` | both | the inherent `m` |
| `Measure::m` only | yes | `Measure::m` |
| `Describe::m`, `Label::m` | both | `Ambiguous` |
| inherent `m` in a module not imported | — | `NotFound`, `out_of_scope` = that `m` |

### Resolver (`resolve.cpp`)

The `Resolver` constructor takes `const ImplTable &impls` (from `resolve_names`, which passes `program.impls`) and gains `Symbol *_self_sym = nullptr`.

- `run()`: a `GroupKind::Impl` group calls `resolve_impl(*group->impl)`. That sets `_self_sym = impl.target.sym`, calls `resolve_group(item, false)` for every item and `resolve_function_body` for every declarator with a body, then resets `_self_sym`. A `GroupKind::Trait` group calls `resolve_trait(*group->trait)`: `_self_sym = trait.sym`, `resolve_group` for every item, reset. These groups never reach `resolve_group` as groups, because `resolve_group` assumes a `base` type.
- `resolve_type_name`: first, an unqualified path spelled `Self` sets `path.sym = _self_sym`, `path.c_name = "struct " + _self_sym->c_name` for a tag (empty for a trait), and returns.
- `lookup_file_scope` becomes a wrapper: unqualified → `lookup_module_level` plus the existing "'x' is a module" error; qualified with a first segment that is not a module binding → the existing `"unknown module 'x' in 'x::y'; is it imported?"`; more than two segments → `"'a::b::c' is not a module-level name; qualified names have the form 'module::name' (spec 2.5)"`; else `lookup_module_level`. `lookup_qualified`, `report_unresolvable_qualified` and `names_type_at_file_scope` are deleted.
- `resolve_value_name`: a qualified path first goes through `resolve_impl_path`. An unqualified name that resolves to a `Trait` symbol reports `"'Shape' is a trait, not a value"`.

```cpp
/**
 * Resolve the impl forms of a qualified value name (spec 3.4): `T::f`, `T::Tr::f` and `Tr::m`, where `T` and `Tr` may
 * be module-qualified and `T` may be `Self`. Returns false for a plain `module::name`, which the caller resolves.
 */
bool resolve_impl_path(NamePath &path) {
    std::span<const Ident> segments = path.segments;
    bool is_self = segments[0].name == "Self";
    size_t head_length = is_self ? 1 : reference_length(_module, segments);

    if (head_length == segments.size()) {
        return false;
    }

    Symbol *head = is_self ? _self_sym : lookup_module_level(_module, segments.first(head_length));
    std::span<const Ident> rest = segments.subspan(head_length);

    if (head == nullptr) {
        if (head_length == 1) {
            report_unknown_head(path);
        }
    } else if (head->kind == SymbolKind::Trait) {
        resolve_trait_method_path(path, *head, rest);
    } else if (Symbol *type = struct_behind(*head)) {
        resolve_static_path(path, *type, rest);
    } else {
        error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait (spec 3.4)");
    }

    return true;
}
```

- `report_unknown_head`: if `find_local(segments[0])` finds something, `"'x' in 'x::f' is not a struct, trait or module"`; else the existing `"unknown module 'x' in 'x::f'; is it imported?"` (keeps `tests/errors/unknown_qualifier` passing).
- `resolve_static_path(path, type, rest)`:
  - `rest.size() == 1` (`T::f`): `lookup_impl_function(_impls, type, f, _module)`. `Found` with `decl->has_self` → `"'get' is a method of 'P', not a static function; call it on a value, as in 'x.get()' (spec 3.4)"`. `Found` and static → bind. `Ambiguous` → `"static function 'k' of 'P' is defined by more than one trait (A, B); call it as 'P::A::k()' or 'P::B::k()' (spec 3.4)"`. `NotFound` → `"'P' has no static function named 'make'"`, plus the scope hint when `out_of_scope` is set.
  - Otherwise (`T::Tr::f`): `trait_length = reference_length(_module, rest)`; unless `trait_length + 1 == rest.size()`, report the "not a module-level name" error. Look up the trait (unknown → `"unknown trait 'X'"`, wrong kind → `"'X' is not a trait"`). `find_trait_impl(_impls, type, trait)` null or out of scope → `"'P' does not implement trait 'Zero'"`, plus the scope hint when the impl exists. Then `functions[f]`: missing → `"trait 'Zero' has no function named 'f'"`; a method → `"'area' is a method; call it as 'Shape::area(p)' (spec 3.4)"`; else bind.
- `resolve_trait_method_path(path, trait, rest)` (`Tr::m`): `rest.size() != 1` → the "not a module-level name" error. `find_trait_function(*trait.trait_def, m)` null → `"trait 'Shape' has no function named 'volume'"`; static → `"'zero' is a static function of trait 'Zero'; call it through a type, as in 'T::Zero::zero()' (spec 3.4)"`; else `path.sym = &trait` (no `c_name`).
- Bind: `path.sym = function; path.c_name = function->c_name;`.
- The scope hint, shared with the checker's: `"; '" + name + "' is defined in an impl in module '" + fn->impl->module->name + "', which this file does not import (spec 3.5)"`.

### Type checker (`check_internal.h`, `check.cpp`, `check_expr.cpp`, `check_type.cpp`, new `check_impl.cpp`)

`Checker(TypeTable &types, const ImplTable &impls)` gains `_impls` and `const Module *_module = nullptr` (set first thing in `check_module`). `check_types` calls `checker.check_impls()` before checking modules.

```cpp
/** The outcome of looking up member `m` in a struct or union (spec 3.4 steps 2–4, 4.1 rule 3). */
struct MemberLookup {
    enum class Outcome : uint8_t {
        Field,
        Method,       // an impl function (method or static); the caller decides what it may do with it
        NotFound,     // complete type, no such field, no impl function in scope
        Ambiguous,    // several trait impls in scope define it (spec 3.4 step 4)
        Incomplete,   // members unknown and no impl function found
    };

    Outcome outcome = Outcome::NotFound;
    const Field *field = nullptr;                // Field
    const Symbol *function = nullptr;            // Method; NotFound: an out-of-scope function, for the hint
    std::vector<const Symbol *> candidates;      // Ambiguous
};
```

```cpp
/** Look up member `name`: own fields first, then impl functions in scope (spec 3.4 steps 2–4). */
MemberLookup Checker::lookup_member(TagInfo &tag, const std::string &name) {
    const std::vector<Field> *fields = fields_of(tag);

    if (fields != nullptr) {
        for (const Field &field : *fields) {
            if (field.name == name) {
                return MemberLookup{.outcome = MemberLookup::Outcome::Field, .field = &field};
            }
        }
    }

    // Spec 3.4 step 5 (composition) will repeat the field and impl lookups over composed structs, one depth at a time.
    if (tag.sym != nullptr) {
        ImplLookup found = lookup_impl_function(_impls, *tag.sym, name, *_module);

        switch (found.outcome) {
        case ImplLookup::Outcome::Found:
            return MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = found.function};
        case ImplLookup::Outcome::Ambiguous:
            return MemberLookup{.outcome = MemberLookup::Outcome::Ambiguous,
                                .candidates = {found.candidates.begin(), found.candidates.end()}};
        case ImplLookup::Outcome::NotFound:
            if (fields != nullptr) {
                return MemberLookup{.outcome = MemberLookup::Outcome::NotFound, .function = found.out_of_scope};
            }

            break;
        }
    }

    return MemberLookup{.outcome = fields == nullptr ? MemberLookup::Outcome::Incomplete : MemberLookup::Outcome::NotFound};
}
```

`find_member(Expr *member)` replaces `member_of_record`. It checks the operand, calls `member_target` once (which counts `auto_derefs`), and returns `Incomplete` for a null or unknown target. For a non-record target it reports the existing spec 4.1 error (for `.` only) and returns `Incomplete`. For a record it calls `lookup_member` and reports:

| Outcome | Message (at `member.loc`) |
|---|---|
| `NotFound`, no `function` | `'struct S' has no member named 'm'` (unchanged) |
| `NotFound`, `function` set | the same, plus the scope hint |
| `Ambiguous` | `'name' is defined by more than one trait implemented by 'struct P' (A, B); call it as 'A::name(p)' or 'B::name(p)' (spec 3.4)` |

Callers:

- `member_type(expr)`: `Field` → the field's type. `Method` → `"'get' is a method of 'struct P'; call it, as in 'x.get()' (spec 3.4)"` and unknown. Anything else → unknown.
- `call_type(expr)`: if the callee is a `Member`, return `member_call_type(expr)`. If it is a `Name` whose `sym` is a `Trait`, return `trait_call_type(expr)`. Otherwise keep today's code, with the pointer-to-function rule moved into `function_result(const SemType *callee)`.
- `name_type`: new case `SymbolKind::Trait` (a `Tr::m` that is not called) → `"'Shape::area' must be called, with the receiver as its first argument (spec 3.4)"` at `path.loc()` and unknown. `lower_named`: new case `SymbolKind::Trait` → `_types.tag_type(_types.trait_self(*path.sym))`.

```cpp
/** The type of `x.m(args)` or `x->m(args)`: a method call, or a call through a field (spec 3.4). */
const SemType *Checker::member_call_type(Expr *call) {
    Expr *member = call->lhs;
    MemberLookup found = find_member(member);

    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        return method_call_type(call, *found.function);
    }

    member->sem = found.outcome == MemberLookup::Outcome::Field ? found.field->type : _types.unknown();

    return function_result(member->sem);
}

/** Record a call of impl function `function` through `.`, with its receiver (spec 3.4 step 6, 4.1 rule 4). */
const SemType *Checker::method_call_type(Expr *call, const Symbol &function) {
    Expr *member = call->lhs;
    const SemType *type = decl_type(function.decl);
    member->sem = type;

    if (member->op == "->") {
        error(member->member.loc, "'" + function.name + "' is a method; call it with '.', since '->' keeps its C meaning (spec 4.2)");

        return _types.unknown();
    }

    if (!function.decl->has_self) {
        const std::string &type_name = function.impl->type->name;
        error(member->member.loc, "'" + function.name + "' is a static function of 'struct " + type_name +
                                      "'; call it as '" + type_name + "::" + function.name + "()' (spec 3.1)");

        return _types.unknown();
    }

    call->method = &function;
    call->receiver = member->auto_derefs > 0 ? ReceiverKind::Pointer
                     : is_lvalue(member->lhs) ? ReceiverKind::Address
                                              : ReceiverKind::Temporary;

    return type->kind == SemKind::Function ? type->base : _types.unknown();
}
```

The static-function message and `member_type`'s "is a method" message name the struct as `'struct ' + function.impl->type->name`, so neither needs the looked-up record type.

`is_lvalue(const Expr *)` (anonymous namespace in `check_impl.cpp`):

| Expression | Lvalue |
|---|---|
| `Name` bound to a variable (`local.decl` that is not a typedef, `local.param`, or `sym` of kind `Variable`) | yes |
| `Paren` | if its operand is |
| `Unary` `*`, `Index`, `CompoundLiteral`, `StringLiteral` | yes |
| `Member` | if `op == "->"`, or `auto_derefs > 0`, or its operand is |
| anything else (`Call`, `Assign`, `Conditional`, `Comma`, `Cast`, …) | no[^lvalue] |

`Generic` never reaches `is_lvalue` as a receiver: before choosing the `ReceiverKind`, `method_call_type` (with `member->auto_derefs == 0`) strips `Paren` and `.` members with `auto_derefs == 0` from `member->lhs`; if that reaches a `Generic`, it reports `"cannot call method 'm' on a '_Generic' selection; store the result in a variable first"` at the receiver and returns unknown (decision 5). Put the walk in a small helper `generic_root(const Expr *)` in `check_impl.cpp`.

```cpp
/** The type of `Tr::m(p, args)`: method `m` of `Tr`'s impl for the struct `p` points to (spec 3.4). */
const SemType *Checker::trait_call_type(Expr *call) {
    Expr *callee = call->lhs;
    const Symbol &trait = *callee->name.sym;
    callee->sem = _types.unknown();

    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    if (call->args.empty()) {
        error(callee->loc, "'" + callee->name.spelling() + "' needs the receiver as its first argument (spec 3.4)");

        return _types.unknown();
    }

    const SemType *receiver = _types.decayed(call->args.front()->sem);
    bool points_to_tag = receiver->kind == SemKind::Pointer && receiver->base->kind == SemKind::Tag;
    const Symbol *type = points_to_tag ? receiver->base->tag->sym : nullptr;

    if (type == nullptr) {
        error(call->args.front()->loc, "the first argument of '" + callee->name.spelling() + "' must point to a struct that "
                                       "implements '" + trait.name + "', but it has type '" +
                                       describe_type(call->args.front()->sem) + "' (spec 3.4)");

        return _types.unknown();
    }

    const ImplInfo *impl = find_trait_impl(_impls, *type, trait);

    if (impl == nullptr || !impl_in_scope(*_module, *impl->module)) {
        // "'struct Q' does not implement trait 'Shape'", plus the scope hint when impl exists but is out of scope.
        report_missing_trait_impl(call, *receiver->base, trait, impl);

        return _types.unknown();
    }

    auto it = impl->functions.find(callee->name.segments.back().name);

    // A missing function was already reported by trait conformance.
    if (it == impl->functions.end()) {
        return _types.unknown();
    }

    callee->sem = decl_type(it->second->decl);
    call->method = it->second;

    return callee->sem->kind == SemKind::Function ? callee->sem->base : _types.unknown();
}
```

`check_impls()` walks `_impls.all()`:

- **Field clash** for every impl: for each item function with `has_self` whose name equals a field of `fields_of(_types.tag_for_symbol(*impl.type))` (skipped when null), report `"method 'x' has the same name as a field of 'struct P' (spec 3.4)"` at the function's name.
- **Conformance** for trait impls:
  - For each function declaration `td` of the trait (walk `trait_def->items`, source order) without a same-named entry in `impl.functions`, report `"impl of trait 'Shape' for 'P' is missing 'perimeter' (spec 3.3)"` at `impl.decl->loc` and `note(td->name.loc, "'perimeter' is declared here")`.
  - For each pair, `td.has_self != fd.has_self` gives `"'zero' is static in trait 'Zero' but not in this impl (spec 3.1)"` or `"'area' is a method in trait 'Shape' but static in this impl (spec 3.1)"`. Otherwise, `!matches_trait_type(decl_type(td), decl_type(fd), &_types.trait_self(*impl.trait), &_types.tag_for_symbol(*impl.type))` gives `"'area' does not match trait 'Shape': the trait declares 'float (Self *, int)', this impl defines 'double (struct P *, int)' (spec 3.3)"`, using `describe_type` on both.
  - For each item function of the impl (walk `impl.decl->items`, source order) that the trait does not declare, report `"'volume' is not a function of trait 'Shape' (spec 3.3)"`.

Traversal: `check_module` handles a `GroupKind::Impl` group by calling `check_group(item)` for each item and `check_stmt(decl->body)` for each body, and a `GroupKind::Trait` group by calling `check_group(item)` for each item.

Must-use: `warn_unused_result` uses a new `called_function(call)`: `call->method` if set; else the parenthesis-stripped callee's `name.sym` when it is a `Function` (this covers `T::f`); else null. The warning is reported at the member name with spelling `m` for a `Member` callee, and at the callee with `name.spelling()` for a `Name` callee. The message format is unchanged: `result of '<spelling>()' is unused; cast it to (void) to discard it (spec 6)`.

### `matches_trait_type` (`types.cpp`)

```cpp
namespace {

/** Trait-signature equality; `top_level` ignores the type's own qualifiers, as C does for parameters and results. */
bool trait_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target, bool top_level) {
    if (a->kind == SemKind::Unknown || b->kind == SemKind::Unknown) {
        return true;
    }

    if (a->kind != b->kind || (!top_level && a->quals != b->quals)) {
        return false;
    }

    switch (a->kind) {
    case SemKind::Unknown:
    case SemKind::Nullptr:
        return true;
    case SemKind::Builtin:
        return a->builtin == b->builtin;
    case SemKind::Pointer:
    case SemKind::Array:
        return trait_types_match(a->base, b->base, placeholder, target, false);
    case SemKind::Function:
        return function_types_match(a, b, placeholder, target);   // variadic, count, result and each parameter with top_level = true
    case SemKind::Tag:
        return a->tag == b->tag || (a->tag == placeholder && b->tag == target);
    }

    return false;
}

} // namespace
```

`function_types_match(a, b, placeholder, target)` returns false if `variadic` or the parameter count differs, then requires `trait_types_match(..., true)` for the result and for each parameter pair. `describe_tag` returns `"Self"` (instead of `struct Name`) when `tag.is_trait_self`. `TypeTable::tag_for_symbol` sets `tag.sym = &sym`. `trait_self` makes (once per trait) a struct `TagInfo` named `Self` with `def == nullptr` and `is_trait_self = true`.

### Emitter (`c_printer.cpp`, `emit_c.cpp`)

```cpp
/** The `self` argument of a method call (spec 3.4 step 6, 4.1 rule 4). */
std::string receiver_text(const Expr *call) {
    const Expr *member = call->lhs;
    std::string object = expr_text(member->lhs);

    switch (call->receiver) {
    case ReceiverKind::None:
        return "";
    case ReceiverKind::Address:
        return "&" + object;
    case ReceiverKind::Pointer:
        return std::string(static_cast<size_t>(member->auto_derefs - 1), '*') + object;
    case ReceiverKind::Temporary:
        return "(struct " + call->method->impl->type->c_name + "[1]){ " + object + " }";
    }

    return "";
}

std::string call_text(const Expr *expr) {
    std::string out = (expr->method != nullptr ? expr->method->c_name : expr_text(expr->lhs)) + "(";
    std::string receiver = receiver_text(expr);
    bool first = receiver.empty();
    out += receiver;

    for (const Expr *arg : expr->args) {
        out += (first ? "" : ", ") + expr_text(arg);
        first = false;
    }

    return out + ")";
}
```

`c_printer.cpp` includes `sema/impls.h` for `Symbol` and `ImplInfo`. In `emit_c.cpp`, `sorted_symbols` also pushes every `module.scope.impl_functions` symbol, and `emit_top_level_group` starts with: for `GroupKind::Impl` or `GroupKind::Trait`, walk the block's `items`, writing a `Directive` item's text plus `"\n"` and calling `emit_function_definition(out, *item, *item->decls.front())` for a `Declarations` item of an impl; then return.

---

## Ordered Implementation Steps

1. **Tests first.** Add every file in [Addendum: Test files](#addendum-test-files): `tests/run/methods/`, `tests/run/traits/`, `tests/run/typedef_impl/`, `tests/diagnostics/must_use_methods/`, `tests/diagnostics/trait_discardable/` and the 43 `tests/errors/` directories. Delete `tests/errors/impl_not_implemented/` (its program becomes valid). Check: `make && make test` → `29 passed, 48 failed`.

2. **`src/parse/ast.h`, `src/parse/ast.cpp`**: add `ImplDecl`, `TraitDecl`, `GroupKind::Impl`, `GroupKind::Trait`, `Decl::impl`, `Decl::has_self`, `DeclGroup::impl`, `DeclGroup::trait`, `ReceiverKind`, `Expr::method`, `Expr::receiver`, `Ast::new_impl`, `Ast::new_trait`, `ImplDecl::is_trait_impl` (Public API). Extend the `DeclGroup` comment (line 275): impl and trait blocks are groups too, at file scope only. Check: `make` builds.

3. **Parser** (`parser_internal.h`, `parser.cpp`, `parse_decl.cpp`, `parse_expr.cpp`): add `DeclContext::Impl` and `DeclContext::Trait`, `SelfScope`, `_self_scope`, the new methods, and every edit in the parser table of Internal Structure. Check: `make test` → the nine parser error tests pass (`impl_in_function`, `impl_needs_body`, `impl_only_functions`, `impl_storage`, `trait_no_bodies`, `trait_only_functions`, `self_outside_method`, `self_in_static`, `self_type_outside_impl`); the 29 old tests still pass. New tests whose programs parse may crash in later stages (the resolver still treats an `Impl` group as declarations) until steps 6–10; that is expected.

4. **`src/sema/impls.h`, `src/sema/impls.cpp`** (new), **`src/sema/symbols.h`**, **`src/program.h`**: `ImplInfo`, `TypeImpls`, `ImplTable`, `ImplLookup`, the five free functions, `SymbolKind::Trait`, `Symbol::impl`, `Symbol::trait_def`, `ModuleScope::impl_functions`, `Program::impls` (program.h includes `sema/impls.h`). Fix the `switch (sym.kind)` sites that `-Werror=switch-enum` now flags: `describe` in collect.cpp (this step: return `"trait '" + name + "'"`), `name_type` and `lower_named` (this step: return unknown; step 9 gives them their real cases). Check: `make` builds; `make test` unchanged from step 3.

5. **`src/sema/lookup.h`, `src/sema/lookup.cpp`** (new) and **`src/sema/resolve.cpp`**: move the module-level lookup into `reference_length` and `lookup_module_level`, and add `struct_behind` (decision 1); rewrite `lookup_file_scope` as the wrapper in Internal Structure; delete `lookup_qualified`, `report_unresolvable_qualified`, `names_type_at_file_scope` (`resolve_impl_path` in step 7 takes over the impl-shaped names). Check: `make test` → the 29 old tests still pass (`unknown_qualifier`, `static_access`, `unknown_module` in particular).

6. **Collection**: create `src/sema/collect_internal.h` and `src/sema/collect_impls.cpp`; in `collect.cpp` rename `describe` to `describe_symbol` (exported through the internal header, with the impl-function case), make `export_name` a free function, add `ModuleCollector::declare_trait` (with the trait `[[discardable]]` warning, decision 3), call `collect_impls` between import binding and `check_mangled_collisions`, and extend `check_mangled_collisions`. Check: `make test` → also `impl_unknown_type`, `impl_not_struct`, `impl_unknown_trait`, `impl_not_trait`, `inherent_duplicate`, `impl_duplicate_function`, `trait_duplicate_function`, `trait_impl_twice`, `orphan_rule`, `impl_mangled_collision`, `impl_typedef_not_struct` pass.

7. **`src/sema/resolve.cpp`**: constructor takes `const ImplTable &`; `resolve_names` passes `program.impls`; add `_self_sym`, `resolve_impl`, `resolve_trait`, the `Self` case in `resolve_type_name`, the trait-as-value error, `resolve_impl_path`, `report_unknown_head`, `resolve_static_path`, `resolve_trait_method_path`. Check: `make test` → also `static_not_found`, `static_out_of_scope`, `method_as_static`, `ambiguous_static`, `trait_not_implemented_static`, `trait_unknown_function`, `trait_as_value`, `trait_static_via_trait` pass.

8. **`src/sema/types.h`, `src/sema/types.cpp`**: `TagInfo::sym`, `TagInfo::is_trait_self`, `TypeTable::trait_self`, `_trait_selves`, `tag_for_symbol` sets `sym`, `describe_tag` prints `Self` for the placeholder, `matches_trait_type` with `trait_types_match` and `function_types_match`. Check: `make` builds.

9. **Type checker**: `check_internal.h` (new members, the new `MemberLookup`, `check_impl.cpp` added to the file comment), `check.cpp` (constructor, `check_module`, `check_types` calls `check_impls`, `called_function`, `warn_unused_result`), `check_expr.cpp` (`call_type` dispatch, `function_result`, `member_type`, `find_member`, `name_type` Trait case; delete `member_of_record`), `check_type.cpp` (`lookup_member`, `lower_named` Trait case), new `check_impl.cpp` (`check_impls`, `check_field_clashes`, `check_trait_conformance`, `check_trait_function`, `member_call_type`, `method_call_type`, `trait_call_type`, `report_missing_trait_impl`, `is_lvalue`, `generic_root`). Check: `make test` → every error test passes; the run tests still fail at the C compiler (callee printed as written).

10. **Emitter**: `c_printer.cpp` (`receiver_text`, `call_text`, include), `emit_c.cpp` (`sorted_symbols`, `emit_top_level_group`). Extend the `c_printer.h` comment (line 39): calls of impl functions print the function's C name and the receiver the type checker recorded. Check: `make test` → `77 passed, 0 failed`.

11. **Manual checks** in [Verification](#verification).

12. **Docs**: every edit in [Documentation Impact](#documentation-impact).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/program.h` |
| Create | `src/sema/impls.h` |
| Create | `src/sema/impls.cpp` |
| Create | `src/sema/lookup.h` |
| Create | `src/sema/lookup.cpp` |
| Create | `src/sema/collect_internal.h` |
| Create | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Create | `src/sema/check_impl.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/methods/main.cove`, `tests/run/methods/geo.cove`, `tests/run/methods/expected.txt` |
| Create | `tests/run/traits/main.cove`, `tests/run/traits/geo.cove`, `tests/run/traits/util/mathx.cove`, `tests/run/traits/expected.txt` |
| Create | `tests/diagnostics/must_use_methods/main.cove`, `tests/diagnostics/must_use_methods/expected.txt` |
| Create | `tests/run/typedef_impl/main.cove`, `tests/run/typedef_impl/expected.txt` |
| Create | `tests/diagnostics/trait_discardable/main.cove`, `tests/diagnostics/trait_discardable/expected.txt` |
| Create | the 43 `tests/errors/<name>/` directories listed in the addendum |
| Delete | `tests/errors/impl_not_implemented/` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |

The Makefile picks up new `.cpp` files on its own.

---

## Expected Behaviour

All cases run through `tests/run.sh`; there is no unit-test harness. Lowering is checked by hand (marked manual).

**Methods** (`tests/run/methods`, tour sections 3 and 7, output checked against a hand-lowered C copy):
- `Vec2::new(3, 4)`, `v.length()`, `v.scale(2)`, the chain `v.scale(2).scale(0.25f)`, the temporary in `Vec2::new(1, 1).length()`, a temporary followed by a pointer receiver (`Vec2::new(3, 4).scale(3).length()`), one and two pointer levels (`p.length()`, `pp.length()`, `pp.scale(2)`), `Self` as a return type, parameter type and call head (`unit_x`, `plus`, `Self::new`), a compound-literal receiver, the `[[export]]` name called from Cove as a C name (`vec2_length(&v)`), and a struct-valued function result as receiver (`make_counter(4).get()`).
- Manual: `cove emit tests/run/methods/main.cove -d /tmp/m` shows in `main.c`: `vec2_length(&v)`, `geo__Vec2__scale(geo__Vec2__scale(&v, 2), 0.25f)`, `vec2_length((struct geo__Vec2[1]){ geo__Vec2__new(1, 1) })`, `vec2_length(p)`, `vec2_length(*pp)`, `vec2_length(&(struct geo__Vec2){0, 2})`. `geo.h` declares `float vec2_length(struct geo__Vec2 *self);` and `struct geo__Vec2 geo__Vec2__new(float x, float y);`, and `geo.c` defines them with no `static`.

**Traits** (`tests/run/traits`, tour section 4, hand-lowered copy checked):
- Trait methods through `.` (`c.area()`), the same through `Measure::area(&r)`, a trait static function through `T::f` and `T::Tr::f`, including the fully module-qualified `geo::Vec2::geo::Default::zero()`.
- Inherent over trait: `s.describe()` is 1 and `Describe::describe(&s)` is 2.
- Two traits defining `describe` for `Rect`, called in qualified form (3 and 4), and `Rect::kind()` finding the only trait static function `kind` (5).
- Orphan rule allows `impl geo::Measure for Square` (type declared here) and `impl Describe for Rect` (trait declared here).
- The extension method `c.pos.dot(r.pos)` from `util::mathx` (15.0).

**Must-use on impl functions** (`tests/diagnostics/must_use_methods`): exactly five warnings in source order: an ignored static function (`Counter::new()`), an ignored method (`c.get()`), the outer call of `c.bump().get()`, an ignored `Tr::m` call (`Named::id(&c)`) and an ignored trait method through `.` (`c.id()`). Nothing for `[[discardable]] bump`, the `void` method, `(void)c.get()` or used results. Exit status 0.

**Typedef targets** (`tests/run/typedef_impl`, decision 1): `impl Q` and `impl Named for R` through a typedef and a typedef chain attach to `struct P`; `R::make`, `P::make`, `r.get()`, `Named::id(&r)` and `r.id()` all resolve, printing `4 2 40 40`.

**Trait `[[discardable]]`** (`tests/diagnostics/trait_discardable`, decision 3): one warning at the trait's attribute, and the ignored `c.bump()` still warns. Exit status 0.

**Errors**: each `tests/errors/` directory in the addendum fails with its `expect` text. Each spec rule has at least one:

| Rule | Tests |
|---|---|
| 3 / 7.2 syntax: file scope, bodies, contents, storage | `impl_in_function`, `impl_needs_body`, `impl_only_functions`, `impl_storage`, `trait_no_bodies`, `trait_only_functions` |
| 3.1 `self`, `Self`, static-ness | `self_outside_method`, `self_in_static`, `self_type_outside_impl`, `trait_static_mismatch`, `static_via_dot`, `method_as_static`, `trait_static_via_trait` |
| 3 impl targets and traits | `impl_unknown_type`, `impl_not_struct`, `impl_typedef_not_struct`, `impl_unknown_trait`, `impl_not_trait`, `trait_as_value` |
| 3.2 unique inherent names | `inherent_duplicate` |
| 3.3 conformance, one impl per trait | `trait_missing_function`, `trait_extra_function`, `trait_signature`, `trait_impl_twice`, `impl_duplicate_function`, `trait_duplicate_function` |
| 3.4 lookup, ambiguity, qualified forms | `ambiguous_method`, `ambiguous_static`, `static_not_found`, `method_field_clash`, `method_not_called`, `trait_not_implemented_static`, `trait_unknown_function`, `trait_call_receiver`, `trait_call_not_implemented`, `trait_call_no_receiver`, `trait_method_not_called` |
| 3.5 orphan rule and scope | `orphan_rule`, `static_out_of_scope`, `method_out_of_scope` |
| 3.6 collisions | `impl_mangled_collision` |
| 4.2 `->` | `arrow_method` |
| decision 5, `_Generic` receivers | `generic_receiver` |

**Existing behaviour**: the 29 remaining old tests pass unchanged; `cove deps` output is unchanged.

---

## Verification

- `make` builds with the clang-tidy gate.
- `make test` → `77 passed, 0 failed`.
- `grep -rn "not implemented yet" src/` → one match, the `compose` message in `parser.cpp`.
- `grep -rn "impl_functions" src/` → matches in `symbols.h`, `collect.cpp`, `collect_impls.cpp` and `emit_c.cpp` only.
- `grep -rn -- "->method\|->receiver" src/backend/` → matches only in `call_text` and `receiver_text` in `c_printer.cpp`.
- The manual `cove emit` checks under Expected Behaviour.
- Tour check: the impl and `Measure`/`Default` blocks in `tests/run/methods/geo.cove` and `tests/run/traits/` are the tour's section 3, 4 and 7 code; the calls in `main.cove` are the tour's call snippets.

---

## Documentation Impact

- **`docs/spec.md` section 7.3**, after the bullet "The generated C carries `#line` directives…", add:
  > - A method call passes the receiver's address as the first argument: `&x` for an lvalue, the pointer itself after auto-deref (`p`, `*pp`), and, when the receiver is not an lvalue, a one-element array compound literal `(struct T[1]){ x }`, which lives until the end of the enclosing block and so covers the full expression (3.4).
- **`docs/spec.md` section 3.5**, replace the Scope bullet's second sentence "Impls in the type's own module are therefore available wherever the type is." with:
  > Impls in the type's own module are therefore available wherever the type is named directly (`T` or `m::T`), since naming it requires importing its module. Code that only receives a `T` value, or names the type through another module's typedef, must import `T`'s module to call them.
- **`docs/tour.md` line 7**: replace the status note with:
  > The `cove` toolchain is an early scaffold. Plain C and modules (sections 1 and 2), impl blocks and `.` on pointers (section 3), traits and extension methods (section 4), must-use warnings (section 6) and working with C (section 7) work today. Composition (section 5) is not implemented yet, so the program in section 8 does not compile yet, and the command-line usage may still change.
- **`README.md`** status line: "Status: early scaffold. `cove` compiles modules, impl blocks, traits and the C23 core to C, auto-derefs `.` on pointers, warns about ignored results, and hands the result to a C compiler. Composition is not implemented yet."
- **`CLAUDE.md`**:
  - Architecture item 2, append: "Impl and trait blocks are top-level groups (`GroupKind::Impl`, `GroupKind::Trait`). Pass 1 gives each method a generated first parameter `self` of type `Self *`; pass 2 parses impl function bodies like other bodies."
  - Architecture item 3, replace "Also binds imports and assigns mangled names." with "Also binds imports, collects traits and impl blocks into `Program::impls` (`src/sema/collect_impls.cpp`, spec 3.2, 3.3, 3.5), and assigns mangled names, impl functions included." and append: "`Self` resolves to the impl's struct (in a trait, to the trait), and `T::f` and `T::Tr::f` resolve to impl functions; `Tr::m` is left to the type checker."
  - Architecture item 4, replace "Method resolution and composition promotion will extend `Checker::lookup_member` (spec 3.4, 5.2). They never happen in the parser." with "Method calls resolve in `Checker::lookup_member` (field, then inherent impl, then trait impl, spec 3.4) and are recorded in `Expr::method` and `Expr::receiver`; trait conformance and method/field clashes are checked before function bodies. Composition promotion will extend `lookup_member` (spec 5.2). Neither method resolution nor promotion happens in the parser."
  - Architecture item 5, append: "Impl functions get prototypes in their impl module's header and definitions in its `.c`."
  - Known gaps: replace "`impl`, `trait`, `compose`, `self` and `T::f` are rejected as not implemented." with "`compose` is rejected as not implemented." Append: "Impl blocks attach only to structs declared in Cove modules (named by tag or by a typedef that denotes exactly that struct), `->` cannot call methods, `[[discardable]]` on a trait declaration has no effect and is warned about, `Tr::m(p)` needs `p` of type `T *` exactly, a method call on a struct-typed `_Generic` selection is an error, and preprocessor lines inside impl and trait bodies pass through in place: scaffold choices the spec does not cover. Trait signatures match leniently where a type the frontend cannot see is involved."
  - Decisions already made, add: "A method call on a receiver that is not an lvalue copies it into a one-element array compound literal, `(struct T[1]){ x }` (spec 3.4 step 6, 7.3)."

---

## Potential Challenges

- **`-Werror=switch-enum`**: new enumerators in `SymbolKind`, `GroupKind`, `DeclContext`, `MemberLookup::Outcome`, `ImplLookup::Outcome` and `ReceiverKind`; list every enumerator in every `switch`, never `default`.
- **Group traversals**: `resolve_group`, `check_group` and `group_text` assume a `Declarations`, `StaticAssert` or `Directive` group; route `Impl` and `Trait` groups before them in `parse_module_bodies`, `Resolver::run`, `Checker::check_module` and `emit_top_level_group`.
- **Parameter pointers**: `add_self_parameter` inserts into `Type::params` during pass 1, before the resolver stores `LocalRef::param` pointers into that vector; nothing may insert later.
- **Counting `auto_derefs` once**: `member_target` increments `auto_derefs`; `find_member` must call it exactly once per member expression.
- **Memo order**: `member_call_type` and `trait_call_type` set `callee->sem` themselves, so `check_expr(callee)` never runs `member_type` or `name_type` on a callee (which would report "is a method" or "must be called").
- **Deterministic diagnostics**: iterate `impl.decl->items`, `trait_def->items`, `ImplTable::all()` and `TypeImpls::trait_impls`, never the `unordered_map`s, when reporting.
- **Pipeline stops**: collection or resolution errors stop before type checking, so each error test triggers one stage's error only; keep the test programs otherwise valid.
- **`Self ::` lookahead**: `at_self_type` must reject `Self` followed by `::`, or `Self::new();` parses as a declaration.
- **Const receivers**: `v.length()` on a `const Vec2 v` passes `const struct Vec2 *` to `struct Vec2 *self`; the C compiler warns. This is spec 8's open "const self" question; do not add a frontend error.
- **Function length**: keep the new checker and resolver functions under ~30 lines each per `~/.claude/CODE_CONVENTIONS.md`; every function gets a `/** */` comment.

---

## Critical Files

- [docs/spec.md](docs/spec.md) sections 2.5, 3, 4.1, 6, 7.2, 7.3, 8 and [docs/tour.md](docs/tour.md) sections 3, 4, 7.
- [plans/implemented/type-checker.md](plans/implemented/type-checker.md) — the annotation pattern and the addendum this plan fills in.
- [src/parse/ast.h](src/parse/ast.h) — group kinds (line 265), `Decl` (241), `Expr` annotations (379–383), the `Ast` arena (428).
- [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp) — `parse_struct_body` (625) is the shape of the block loops; `record_function_body` (405); `check_specifiers_allowed` (489).
- [src/parse/parser.cpp](src/parse/parser.cpp) — `parse_module_bodies` (66), `parse_function_body` (99), lookahead helpers (276–322).
- [src/sema/collect.cpp](src/sema/collect.cpp) — `ModuleCollector`, `export_name` (230), `check_mangled_collisions` (343), `collect_declarations` (371).
- [src/sema/resolve.cpp](src/sema/resolve.cpp) — `run` (23), `resolve_type_name` (158), the lookup functions (245–322) that move, `resolve_value_name` (324).
- [src/sema/check_internal.h](src/sema/check_internal.h), [src/sema/check_expr.cpp](src/sema/check_expr.cpp) (`call_type` 359, `member_target` 389, `member_type` 426), [src/sema/check_type.cpp](src/sema/check_type.cpp) (`lookup_member` 192), [src/sema/check.cpp](src/sema/check.cpp) (`warn_unused_result` 211).
- [src/sema/types.h](src/sema/types.h), [src/sema/types.cpp](src/sema/types.cpp) — `TagInfo`, `tag_for_symbol`, `describe_tag`, `same_type` (not used for traits; see the matching footnote).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) (`member_text` 92, `call_text` 106), [src/backend/emit_c.cpp](src/backend/emit_c.cpp) (`sorted_symbols` 77, `prototype_text` 351, `emit_top_level_group` 432).
- [tests/run.sh](tests/run.sh) — the four test kinds.

---

## Non-Goals

- Composition: `compose`, spec 3.4 step 5, spec 5, and passing the address of a composed field as `self`. See [Addendum: How composition slots in](#addendum-how-composition-slots-in).
- Spec 8 open questions: `const self`, default method bodies, trait objects, generic bounds, private impl members.
- Checking call arguments against parameters; the C compiler does it (its messages count the generated `self`).
- Methods on unions, on C structs, or through typedef names that do not denote exactly a Cove struct.
- Bound methods: `x.m` without a call is an error. `T::f` without a call is an ordinary function name and may be taken as a function pointer.
- Reading C headers through libclang, which would make trait matching exact for C types.

---

## Decisions

The user answered the plan's questions on 2026-11-07. Each answer is built into the sections above.

1. **Impl targets.** Accept a typedef that denotes exactly a Cove struct (`typedef struct Vec2 V; impl V`, `V::new()`), since it is the same type; keep rejecting unions, typedefs of anything else and C structs. (`struct_behind`, used by `resolve_impl_struct` and `resolve_impl_path`.)
2. **`->` and methods.** `p->m()` is an error that suggests `.`. (`method_call_type`.)
3. **`[[discardable]]` on a trait declaration.** The impl function's attributes decide must-use; the trait's attribute draws a warning instead of being silently ignored. (`declare_trait`.)
4. **`Tr::m(p, args)` receiver.** `p` must have type `T *` exactly, with no auto-deref and no implicit `&`; strict now, easy to relax later. (`trait_call_type`.)
5. **Scope rule wording.** Follow the rule (the impl's module must be current or directly imported) and reword spec 3.5's "available wherever the type is" sentence so it does not claim more (Documentation Impact).
6. **Qualified trait paths.** Module-qualified parts are allowed on both sides of `T::Tr::f`, and `T::f` and `x.m()` need only the impl's module imported, not the trait's.
7. **`_Generic` receivers.** A method call on a struct-typed `_Generic` selection is an error, because silently mutating a copy is a trap; it can be relaxed later. (`generic_root` in `method_call_type`.)
8. **Lookup by kind** (decided on 2026-11-07, after the audit found that name-only lookup contradicted spec 3.4). `x.m()` considers only methods (inherent first, then exactly one trait method) and `T::f` only static functions (inherent first, then exactly one trait static function), as spec 3.4 step 3 ("defines method `m`") and its table ("Static function `f` of `T`") already say. A function of the other kind neither hides one of the right kind nor counts toward ambiguity; the wrong-kind messages remain as fallbacks when no function of the right kind exists. This settles no spec section 8 question, and spec 3.4 needs no rewording. (`lookup_impl_function` with `ImplFunctionKind`.)

---

## Addendum: How composition slots in

| Spec rule | Where it goes |
|---|---|
| 3.4 step 5, 5.2 depth search | `Checker::lookup_member`, at the comment before the impl lookup: loop fields, then `lookup_impl_function`, over each depth of composed structs; `MemberLookup` gains the composed-field path and uses `Ambiguous` for same-depth clashes |
| 5.3 promoted methods get `&c.base` | `receiver_text`: the `Address` and `Pointer` forms append the composed-field path before taking the address |
| 5.3 static functions are not promoted | `resolve_static_path` stays depth 0 |
| 5.3 trait impls do not transfer | `find_trait_impl` and `trait_call_type` stay depth 0 |
| 5.5 promoted names in initializers | separate from this plan's code |

---

## Addendum: Test files

Line and column numbers in `expected.txt` were computed from these exact files.

### `tests/run/methods/geo.cove`

```
// Tour sections 3 and 7: an inherent impl with static functions, methods, [[discardable]], [[export]] and Self.
import c "math.h";

struct Vec2 { float x, y; }

impl Vec2 {
    static Vec2 new(float x, float y) { return (Vec2){ x, y }; }

    [[export("vec2_length")]]
    float length() { return sqrtf(self.x * self.x + self.y * self.y); }

    [[discardable]] Vec2 *scale(float k) {
        self.x *= k;
        self.y *= k;
        return self;
    }

    static Self unit_x() { return Self::new(1, 0); }

    Self plus(Self o) { return Vec2::new(self.x + o.x, self.y + o.y); }
}
```

### `tests/run/methods/main.cove`

```
// Tour section 3: static functions, methods, chains, temporaries and pointer receivers (spec 3.4, 4.1 rule 4).
import geo { Vec2 };
import c "stdio.h";

struct Counter { int n; }

impl Counter {
    static Counter new() { return (Counter){ 0 }; }
    int get() { return self->n; }
    void add(int by) { self.n += by; }
}

static Counter make_counter(int n) { Counter c = Counter::new(); c.add(n); return c; }

int main() {
    Vec2 v = Vec2::new(3, 4);                 // geo__Vec2__new(3, 4)
    float len = v.length();                   // vec2_length(&v)
    printf("%.1f\n", len);                    // 5.0
    v.scale(2);
    printf("%.1f %.1f\n", v.x, v.y);          // 6.0 8.0
    v.scale(2).scale(0.25f);                  // chains: scale returns Vec2 *
    printf("%.1f %.1f\n", v.x, v.y);          // 3.0 4.0
    float l2 = Vec2::new(1, 1).length();      // a temporary is made
    printf("%.3f\n", l2);                     // 1.414
    printf("%.1f\n", Vec2::new(3, 4).scale(3).length());   // temporary, then pointer: 15.0

    Vec2 *p = &v;
    Vec2 **pp = &p;
    printf("%.1f %.1f\n", p.length(), pp.length());          // 5.0 5.0
    pp.scale(2);
    printf("%.1f\n", v.x);                    // 6.0

    Vec2 sum = Vec2::unit_x().plus(v);        // Self in static functions and parameters
    printf("%.1f %.1f\n", sum.x, sum.y);      // 7.0 8.0
    printf("%.1f\n", (Vec2){ 0, 2 }.length());   // compound literal receiver: 2.0
    printf("%.1f\n", vec2_length(&v));        // the [[export]] name, called as C: 10.0

    Counter c = Counter::new();
    c.add(2);
    c.add(3);
    printf("%d %d\n", c.get(), make_counter(4).get());   // 5 4
    return 0;
}
```

### `tests/run/methods/expected.txt`

```
5.0
6.0 8.0
3.0 4.0
1.414
15.0
5.0 5.0
6.0
7.0 8.0
2.0
10.0
5 4
```

### `tests/run/traits/geo.cove`

```
// Tour section 4: traits, a trait static function returning Self, and two shapes.
struct Vec2 { float x, y; }

impl Vec2 {
    static Vec2 new(float x, float y) { return (Vec2){ x, y }; }
}

trait Measure {
    float area();
    float perimeter();
}

struct Circle { Vec2 pos; float r; }
struct Rect   { Vec2 pos; float w, h; }

impl Measure for Circle {
    float area()      { return 3.14159f * self.r * self.r; }
    float perimeter() { return 2 * 3.14159f * self.r; }
}

impl Measure for Rect {
    float area()      { return self.w * self.h; }
    float perimeter() { return 2 * (self.w + self.h); }
}

trait Default { static Self zero(); }

impl Default for Vec2 {
    static Self zero() { return (Vec2){ 0, 0 }; }
}
```

### `tests/run/traits/util/mathx.cove`

```
// Tour section 4: an extension method, visible only where this module is imported.
import geo { Vec2 };

impl Vec2 {
    float dot(Vec2 o) { return self.x * o.x + self.y * o.y; }
}
```

### `tests/run/traits/main.cove`

```
// Tour section 4: trait methods, qualified forms, inherent-over-trait preference and the orphan rule (spec 3.3-3.5).
import geo { Vec2, Circle, Rect, Measure, Default };
import util::mathx;                               // brings in Vec2::dot
import c "stdio.h";

trait Describe { int describe(); }
trait Label { int describe(); static int kind(); }

struct Square { float side; }

impl Square {
    int describe() { return 1; }                  // inherent: wins over Describe's
}

impl Describe for Square {
    int describe() { return 2; }
}

impl geo::Measure for Square {                    // allowed: Square is declared here
    float area()      { return self.side * self.side; }
    float perimeter() { return 4 * self.side; }
}

impl Describe for Rect {                          // allowed: Describe is declared here
    int describe() { return 3; }
}

impl Label for Rect {
    int describe() { return 4; }
    static int kind() { return 5; }
}

int main() {
    Circle c = { .pos = Vec2::new(1, 2), .r = 2 };
    Rect r = { .pos = Vec2::new(5, 5), .w = 2, .h = 3 };
    Square s = { 3 };

    printf("%.2f %.2f\n", c.area(), c.perimeter());          // Circle__Measure__area(&c)
    printf("%.2f %.2f\n", r.area(), Measure::area(&r));
    printf("%.1f\n", s.area());

    Vec2 z = Vec2::zero();                                    // or Vec2::Default::zero()
    Vec2 z2 = Vec2::Default::zero();
    Vec2 z3 = geo::Vec2::geo::Default::zero();
    printf("%.1f %.1f %.1f\n", z.x, z2.y, z3.x);

    printf("%d %d\n", s.describe(), Describe::describe(&s));                          // inherent first
    printf("%d %d %d\n", Describe::describe(&r), Label::describe(&r), Rect::kind());  // r.describe() is ambiguous
    printf("%.1f\n", c.pos.dot(r.pos));                                               // extension method
    return 0;
}
```

### `tests/run/traits/expected.txt`

```
12.57 12.57
6.00 6.00
9.0
0.0 0.0 0.0
1 2
3 4 5
15.0
```

### `tests/diagnostics/must_use_methods/main.cove`

```
// Must-use results of impl functions (spec 6): methods, static functions, trait methods and [[discardable]].
struct Counter { int n; }

impl Counter {
    static Counter new() { return (Counter){ 0 }; }
    int get() { return self.n; }
    [[discardable]] Counter *bump() { self.n++; return self; }
    void reset() { self.n = 0; }
}

trait Named { int id(); }

impl Named for Counter {
    int id() { return 7; }
}

int main() {
    Counter c = Counter::new();
    Counter::new();                     // warns
    c.get();                            // warns
    c.bump();                           // [[discardable]]
    c.bump().get();                     // warns for get; bump's result is the receiver
    c.reset();                          // returns void
    Named::id(&c);                      // warns
    (void)c.get();                      // explicit discard
    int n = c.get() + c.id();           // used
    c.id();                             // warns
    return n;
}
```

### `tests/diagnostics/must_use_methods/expected.txt`

```
main.cove:19:5: warning: result of 'Counter::new()' is unused; cast it to (void) to discard it (spec 6)
main.cove:20:7: warning: result of 'get()' is unused; cast it to (void) to discard it (spec 6)
main.cove:22:14: warning: result of 'get()' is unused; cast it to (void) to discard it (spec 6)
main.cove:24:5: warning: result of 'Named::id()' is unused; cast it to (void) to discard it (spec 6)
main.cove:27:7: warning: result of 'id()' is unused; cast it to (void) to discard it (spec 6)
```

### `tests/run/typedef_impl/main.cove`

Decision 1: impls and qualified names through typedefs that denote a Cove struct, including a typedef chain.

```
// Impl blocks through typedef names (decision 1): 'impl Q', 'R::make' and 'impl Named for R' all mean struct P.
import c "stdio.h";

struct P { int x; }
typedef struct P Q;
typedef Q R;

impl Q {
    static Self make(int x) { return (Self){ x }; }
    int get() { return self.x; }
}

trait Named { int id(); }

impl Named for R {
    int id() { return self.x * 10; }
}

int main() {
    R r = R::make(4);
    printf("%d %d %d %d\n", r.get(), P::make(2).get(), Named::id(&r), r.id());
    return 0;
}
```

### `tests/run/typedef_impl/expected.txt`

```
4 2 40 40
```

### `tests/diagnostics/trait_discardable/main.cove`

Decision 3: the trait's `[[discardable]]` warns and does not make the impl's function discardable.

```
// [[discardable]] on a trait function declaration has no effect and is reported (decision 3).
struct Counter { int n; }

trait Bump {
    [[discardable]] int bump();
}

impl Bump for Counter {
    int bump() { return ++self.n; }
}

int main() {
    Counter c = { 0 };
    c.bump();
    return 0;
}
```

### `tests/diagnostics/trait_discardable/expected.txt`

```
main.cove:5:7: warning: '[[discardable]]' on trait function 'Bump::bump' has no effect; put it on the function in each impl (spec 6)
main.cove:14:7: warning: result of 'bump()' is unused; cast it to (void) to discard it (spec 6)
```

### `tests/errors/`

Each directory holds `main.cove` (plus any other listed file) and an `expect` file with the one line shown. Programs are otherwise valid, so the listed error is the first one reported.

**1. `impl_in_function`** — expect: `'impl' blocks are only allowed at file scope (spec 3)`
```
struct P { int x; }
int main() { impl P { } return 0; }
```

**2. `impl_needs_body`** — expect: `'get' in an impl block needs a body (spec 3.2)`
```
struct P { int x; }
impl P { int get(); }
int main() { return 0; }
```

**3. `impl_only_functions`** — expect: `an impl block can only contain function definitions (spec 3.2)`
```
struct P { int x; }
impl P { int y; }
int main() { return 0; }
```

**4. `impl_storage`** — expect: `only 'static' is allowed on a function in an impl or trait (spec 3.1)`
```
struct P { int x; }
impl P { extern int get() { return 1; } }
int main() { return 0; }
```

**5. `trait_no_bodies`** — expect: `trait functions cannot have a body; v0 has no default method bodies (spec 3.3)`
```
trait Shape { int area() { return 1; } }
int main() { return 0; }
```

**6. `trait_only_functions`** — expect: `a trait can only contain function declarations (spec 3.3)`
```
trait Shape { int sides; }
int main() { return 0; }
```

**7. `self_outside_method`** — expect: `'self' can only be used inside a method (spec 3.1)`
```
struct P { int x; }
int get(P *p) { return self.x; }
int main() { return 0; }
```

**8. `self_in_static`** — expect: `'self' cannot be used in a static function (spec 3.1)`
```
struct P { int x; }
impl P { static int get() { return self.x; } }
int main() { return 0; }
```

**9. `self_type_outside_impl`** — expect: `'Self' can only be used inside an impl or trait (spec 3.1)`
```
struct P { int x; }
Self make();
int main() { return 0; }
```

**10. `impl_unknown_type`** — expect: `unknown struct 'Nope' in impl`
```
impl Nope { void f() { } }
int main() { return 0; }
```

**11. `impl_not_struct`** — expect: `'Mode' is not a struct; impl blocks attach functions to structs (spec 3)`
```
enum Mode { OFF, ON }
impl Mode { int f() { return 0; } }
int main() { return 0; }
```

**12. `impl_unknown_trait`** — expect: `unknown trait 'Nope'`
```
struct P { int x; }
impl Nope for P { }
int main() { return 0; }
```

**13. `impl_not_trait`** — expect: `'Q' is not a trait`
```
struct P { int x; }
struct Q { int y; }
impl Q for P { }
int main() { return 0; }
```

**14. `inherent_duplicate`** — expect: `'P' already has a function named 'get' (spec 3.2)`

`lib.cove`:
```
struct P { int x; }
impl P { int get() { return self.x; } }
```
`main.cove`:
```
import lib { P };
impl P { int get() { return 0; } }
int main() { return 0; }
```

**15. `impl_duplicate_function`** — expect: `redefinition of 'area'`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P {
    int area() { return 1; }
    int area() { return 2; }
}
int main() { return 0; }
```

**16. `trait_duplicate_function`** — expect: `redefinition of 'area'`
```
trait Shape { int area(); int area(); }
int main() { return 0; }
```

**17. `trait_impl_twice`** — expect: `'P' already implements trait 'Shape' (spec 3.3)`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P { int area() { return 1; } }
impl Shape for P { int area() { return 2; } }
int main() { return 0; }
```

**18. `orphan_rule`** — expect: `must be in module 'lib', which declares 'P', or in module 'shapes', which declares 'Shape' (orphan rule, spec 3.5)`

`lib.cove`:
```
struct P { int x; }
```
`shapes.cove`:
```
trait Shape { int area(); }
```
`main.cove`:
```
import lib { P };
import shapes { Shape };
impl Shape for P { int area() { return 1; } }
int main() { return 0; }
```

**19. `impl_mangled_collision`** — expect: `collides with function 'A::_b'`
```
struct A { int x; }
struct A_ { int x; }
impl A { void _b() { } }
impl A_ { void b() { } }
int main() { return 0; }
```

**20. `static_not_found`** — expect: `'P' has no static function named 'make'`
```
struct P { int x; }
int main() { return P::make().x; }
```

**21. `static_out_of_scope`** — expect: `'make' is defined in an impl in module 'ext', which this file does not import (spec 3.5)`

`lib.cove` (imports `ext` only to make it part of the program):
```
import ext;
struct P { int x; }
```
`ext.cove`:
```
import lib { P };
impl P { static P make() { return (P){ 1 }; } }
```
`main.cove`:
```
import lib { P };
int main() { return P::make().x; }
```

**22. `method_as_static`** — expect: `'get' is a method of 'P', not a static function`
```
struct P { int x; }
impl P { int get() { return self.x; } }
int main() { P p = { 1 }; return P::get(&p); }
```

**23. `ambiguous_static`** — expect: `static function 'k' of 'P' is defined by more than one trait`
```
struct P { int x; }
trait A { static int k(); }
trait B { static int k(); }
impl A for P { static int k() { return 1; } }
impl B for P { static int k() { return 2; } }
int main() { return P::k(); }
```

**24. `trait_not_implemented_static`** — expect: `'P' does not implement trait 'Zero'`
```
struct P { int x; }
trait Zero { static P zero(); }
int main() { return P::Zero::zero().x; }
```

**25. `trait_unknown_function`** — expect: `trait 'Shape' has no function named 'volume'`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P { int area() { return self.x; } }
int main() { P p = { 1 }; return Shape::volume(&p); }
```

**26. `trait_as_value`** — expect: `'Shape' is a trait, not a value`
```
trait Shape { int area(); }
int main() { return Shape != 0; }
```

**27. `trait_static_via_trait`** — expect: `'zero' is a static function of trait 'Zero'`
```
struct P { int x; }
trait Zero { static P zero(); }
impl Zero for P { static P zero() { return (P){ 0 }; } }
int main() { return Zero::zero().x; }
```

**28. `trait_missing_function`** — expect: `impl of trait 'Shape' for 'P' is missing 'perimeter' (spec 3.3)`
```
struct P { int x; }
trait Shape { int area(); int perimeter(); }
impl Shape for P { int area() { return self.x; } }
int main() { return 0; }
```

**29. `trait_extra_function`** — expect: `'volume' is not a function of trait 'Shape' (spec 3.3)`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P {
    int area() { return self.x; }
    int volume() { return 0; }
}
int main() { return 0; }
```

**30. `trait_signature`** — expect: `'area' does not match trait 'Shape': the trait declares 'float (Self *, int)', this impl defines 'double (struct P *, int)' (spec 3.3)`
```
struct P { int x; }
trait Shape { float area(int scale); }
impl Shape for P { double area(int scale) { return self.x * scale; } }
int main() { return 0; }
```

**31. `trait_static_mismatch`** — expect: `'zero' is static in trait 'Zero' but not in this impl (spec 3.1)`
```
struct P { int x; }
trait Zero { static P zero(); }
impl Zero for P { P zero() { return *self; } }
int main() { return 0; }
```

**32. `method_field_clash`** — expect: `method 'x' has the same name as a field of 'struct P' (spec 3.4)`
```
struct P { int x; }
impl P { int x() { return 1; } }
int main() { return 0; }
```

**33. `ambiguous_method`** — expect: `'name' is defined by more than one trait implemented by 'struct P'`
```
struct P { int x; }
trait A { int name(); }
trait B { int name(); }
impl A for P { int name() { return 1; } }
impl B for P { int name() { return 2; } }
int main() { P p = { 1 }; return p.name(); }
```

**34. `method_out_of_scope`** — expect: `'twice' is defined in an impl in module 'ext', which this file does not import (spec 3.5)`

`lib.cove`:
```
import ext;
struct P { int x; }
```
`ext.cove`:
```
import lib { P };
impl P { int twice() { return 2 * self.x; } }
```
`main.cove`:
```
import lib { P };
int main() { P p = { 1 }; return p.twice(); }
```

**35. `method_not_called`** — expect: `'get' is a method of 'struct P'; call it`
```
struct P { int x; }
impl P { int get() { return self.x; } }
int main() { P p = { 1 }; p.get; return 0; }
```

**36. `static_via_dot`** — expect: `'make' is a static function of 'struct P'; call it as 'P::make()' (spec 3.1)`
```
struct P { int x; }
impl P { static P make() { return (P){ 1 }; } }
int main() { P p = { 1 }; return p.make().x; }
```

**37. `arrow_method`** — expect: `'get' is a method; call it with '.', since '->' keeps its C meaning (spec 4.2)`
```
struct P { int x; }
impl P { int get() { return self.x; } }
int main() { P p = { 1 }; P *q = &p; return q->get(); }
```

**38. `trait_call_receiver`** — expect: `the first argument of 'Shape::area' must point to a struct that implements 'Shape', but it has type 'struct P' (spec 3.4)`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P { int area() { return self.x; } }
int main() { P p = { 1 }; return Shape::area(p); }
```

**39. `trait_call_not_implemented`** — expect: `'struct Q' does not implement trait 'Shape'`
```
struct P { int x; }
struct Q { int y; }
trait Shape { int area(); }
impl Shape for P { int area() { return self.x; } }
int main() { Q q = { 1 }; return Shape::area(&q); }
```

**40. `trait_call_no_receiver`** — expect: `'Shape::area' needs the receiver as its first argument (spec 3.4)`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P { int area() { return self.x; } }
int main() { return Shape::area(); }
```

**41. `trait_method_not_called`** — expect: `'Shape::area' must be called, with the receiver as its first argument (spec 3.4)`
```
struct P { int x; }
trait Shape { int area(); }
impl Shape for P { int area() { return self.x; } }
int main() { int (*f)(P *) = Shape::area; return f != 0; }
```

**42. `impl_typedef_not_struct`** — expect: `'PP' is not a struct; impl blocks attach functions to structs (spec 3)`
```
struct P { int x; }
typedef struct P *PP;
impl PP { int get() { return self.x; } }
int main() { return 0; }
```

**43. `generic_receiver`** — expect: `cannot call method 'get' on a '_Generic' selection; store the result in a variable first`
```
struct P { int x; }
impl P { int get() { return self.x; } }
int main() { P a = { 1 }; return _Generic(0, int: a, default: a).get(); }
```

---

## Notes

[^groups]: Keeping impls and traits in `Ast::items` keeps one source-ordered list of everything at file scope. Order matters because preprocessor lines are passed through in place: a `#define` before an impl must come before the impl's function definitions in the `.c`. Every stage already walks `items` and branches on the group kind, so each stage gains one branch rather than a second list to merge. Separate `Ast::impls`/`Ast::traits` lists were rejected for that ordering reason.

[^self-param]: Treating `self` as a real parameter means the resolver binds it through `LocalRef::param` like any parameter, `param_type` gives it `struct T *`, and `params_text`/`prototype_text` print `struct geo__Vec2 *self` in headers and definitions without a special case. A dedicated expression kind or a resolver special case for `self` would need handling in the resolver, checker and emitter alike. `self` is a keyword, so the generated name can never clash with a user parameter. Clearing `STORAGE_STATIC` is required because `storage_text` prints the group's storage class in the definition and `Symbol::is_static` means "module-private" to the emitter and to imports, while spec 3.1 says `static` in an impl means neither.

[^self-type]: Binding `Self` in an impl to the struct's own tag symbol makes everything downstream (lowering in `lower_named`, the emitted spelling via `c_name`, type order) treat `Self` exactly like `Vec2`. In a trait there is no concrete type. A placeholder `TagInfo` per trait keeps `decl_type` and `param_type` memoization correct, because a trait declaration's type is the same whichever impl is being checked. Two alternatives were rejected: lowering trait types with a "current Self" context (the memo would keep the first impl's substitution), and a new `SemKind` for `Self` (every `switch` over `SemKind` would change for a type that only conformance ever sees).

[^two-pass]: Method bodies use the struct's fields through `self`, other modules' types and `Self`, so they need the type names that only collection provides, exactly like function bodies. Recording them in pass 1 and parsing them in pass 2 is the existing mechanism; only the contexts that allow a body and the loop in `parse_module_bodies` change. `_self_scope` lets the parser report `self` and `Self` outside their contexts, which is where the scaffold already rejects misplaced keywords (`reject_unsupported_keyword`).

[^collect-stage]: Three needs put the tables in collection. Mangling an impl function needs its resolved struct and trait. The spec 3.6 collision check already lives in collection and must see impl functions. The resolver needs the tables to resolve `T::f`. Building the tables in the checker would split the collision check across stages and leave `T::f` unresolvable by the resolver. CLAUDE.md describes collection as gathering every top-level declaration and assigning mangled names, which impl blocks are. Conformance needs semantic types, which only the checker has, so it stays there.

[^symbols]: Spec 3.4 finds methods through the receiver's type, and spec 2.3 gives each module one namespace. A method in `ModuleScope::symbols` would clash with a top-level function of the same name in that module and could be imported selectively, neither of which the spec allows. A separate vector keeps them out of name lookup while still letting `sorted_symbols`, `check_mangled_collisions`, `name_type`, `is_discardable` and `prototype_text` treat them as functions.

[^lookup]: `collect_impls` runs before name resolution and must resolve `impl Vec2` (selective import), `impl geo::Vec2` and `impl io::Writer for Logger`. Copying the resolver's lookup would duplicate its error messages for missing and static declarations. The two extracted functions are the module-level part of the existing `lookup_file_scope`/`lookup_qualified`; block-scope lookup stays in the resolver, which is the only stage that has block scopes.

[^tr-m]: `T::f` and `T::Tr::f` name the struct in the source, so they resolve to one function at name-resolution time, using only the module's imports for the scope rule. `Tr::m(p, args)` names no type: the impl is chosen by the type of `p`, which only the checker knows. The resolver still checks that `Tr` declares a method `m`, because that needs no types and gives the error early.

[^annotations]: The emitter is the one place that knows C spellings, and later stages hand it decisions as annotations on the AST: `c_name` from resolution, `auto_derefs` from type checking. A method call follows the same rule. Rewriting the AST into a plain call with an inserted `&x` argument was rejected for the reasons the type-checker plan gave for `auto_derefs`: new nodes would need types and locations, and the typed AST would no longer mirror the source. The type-checker plan's addendum reserved exactly this: "a call annotation on `Expr`, printed by `call_text`".

[^temporary]: C11 6.5.2.5p5 (unchanged in C23): a compound literal inside a function body has automatic storage duration associated with the enclosing block. It therefore outlives the full expression, which is what spec 3.4 step 6 requires; the longer life is unobservable because the object has no name. A plain `(struct T){ x }` does not work for a struct-valued `x`: a brace list initializes the first member from `x`, which is a type error. A one-element array `(struct T[1]){ x }` initializes its element from `x`, because a struct object with automatic storage may be initialized by a single expression of compatible struct type (C11 6.7.9p13), and the array decays to `struct T *`, the type of `self`. Checked in the scratchpad with gcc 13 (`-std=c99`, `c11`, `c2x`, `-Wall -Wextra -pedantic`) and clang 18: no diagnostics, correct results, including chained calls that keep a pointer into the literal and a literal in a `while` condition. Rejected: hoisting a named temporary before the statement (breaks for receivers in loop conditions, `for` clauses and initializers, and needs generated identifiers); GNU statement expressions (not standard C); a generated helper per struct (more output for no gain).

[^lvalue]: These are C's lvalue rules for the expression kinds the AST has. Conditional, comma, assignment and cast results are never lvalues in C. `_Generic` is an lvalue only if the selected association is, and the frontend does not compute the selection; so a struct-typed `_Generic` receiver is an error instead (decision 5). A `Name` with no binding has unknown type, so it never reaches a method call.

[^matching]: Comparing semantic types resolves typedefs, so a trait written with `typedef int Id;` matches an impl written with `int`, and `Self` maps to the struct by tag identity. Top-level qualifiers on parameters and results are ignored because C ignores them in function types (C11 6.7.6.3p15); everything below the top level must match because `const char *` and `char *` are different C types. Unknown matches anything because the frontend cannot see C typedefs such as `size_t`, consistent with the type checker's rule that unknown switches diagnostics off; libclang import will make it exact. The existing `same_type` is not suitable: it ignores function parameters and pointee qualifiers.

[^scope]: Spec 3.5: "An impl's functions can be called only where the module containing the impl is the current module or is imported directly." `Module::deps` holds exactly the directly imported modules, each once ([src/program.h:35](src/program.h#L35)). Putting the rule in one function keeps the resolver (`T::f`) and the checker (`x.m()`, `Tr::m`) consistent, and the out-of-scope hint costs nothing, because the lookup already found the function.

[^export-path]: Spec 3.6 defines the symbol from the *path* of `T` and `Tr`, and `[[export]]` overrides only the declaration it is written on. A struct with `[[export("vec2")]]` therefore still gives `geo__Vec2__length`, not `vec2__length`; the struct's C tag is `vec2` and its methods' names do not change. Extension methods mangle with the path of `T`, not the module of the impl, which is why spec 3.2's program-wide uniqueness of inherent names is also what keeps their C names unique.

---

## Implementation Notes

- **`struct_behind` takes `Symbol &`**, not `const Symbol &`. It returns a mutable `Symbol *` (the struct itself for a tag), and every caller already holds a mutable symbol, so the non-const parameter avoids a `const_cast`. The walk itself is in a helper, `typedef_target`, which also requires `struct X` in a typedef to resolve to a tag.
- **The scope hint lives in `impls.h`** as `out_of_scope_hint(name, impl_module)`. The plan says the resolver's and the checker's hints are shared but names no home; `impls.h` already holds the scope rule (`impl_in_scope`), so the hint text sits next to it.
- **Extra private helpers** keep functions short (CODE_CONVENTIONS): `Checker::check_definitions` (check one group and its function bodies, used by `check_module`), `Checker::report_member_lookup` (the NotFound and Ambiguous messages of `find_member`), and in anonymous namespaces or as private members `receiver_kind`, `names_variable`, `clashing_function`, `resolve_type_function`, `resolve_trait_function_of_type`, `report_ambiguous_static`, `lookup_trait`, `bind_function`, `report_not_module_level`, `warn_trait_discardable` and the parser's `parse_group_bodies`. None adds behaviour beyond the plan.
- **`MemberLookup::candidates` is written `candidates{}`**: clang's `-Wmissing-field-initializers` (an error under the clang-tidy gate) flags designated initializers that omit a member without a default member initializer.
- **Diagnostic locations the plan leaves open**: `"'struct Q' does not implement trait 'Shape'"` is reported at `Tr::m`'s first argument, like the receiver-type error; the trait errors of `T::Tr::f` (`unknown trait`, `is not a trait`) at the whole path, like the other `resolve_impl_path` errors.
- **`receiver_text` returns early for `ReceiverKind::None`**, before reading `call->lhs->lhs`: `call_text` calls it for every call, and the plan's sketch would dereference the null operand of an ordinary callee. The switch keeps a `None` case only because `-Werror=switch-enum` requires every enumerator.
- **`T::f` and `T::Tr::f` judge by the trait's declaration, not the impl's function** (`bind_trait_function`, `trait_declares_static`). The plan's resolver bullets checked only the impl's table: a function the trait declares but the impl lacks was reported as `"trait 'Zero' has no function named 'f'"`, and a function the trait declares static but the impl defines as a method as `"'zero' is a method; call it as 'Zero::zero(p)'"` (or, for `T::f`, "call it on a value"), advice that leads to the opposite error. Since resolution errors stop before trait conformance, the real error was never shown. These cases now report the conformance messages, `"impl of trait 'Zero' for 'P' is missing 'one' (spec 3.3)"` and `"'zero' is static in trait 'Zero' but not in this impl (spec 3.1)"`, pinned by the extra tests `tests/errors/trait_static_not_defined`, `trait_static_mismatch_qualified` and `trait_static_mismatch_unqualified`.
- **Impl function lookup filters by kind** (decision 8). The plan's `lookup_impl_function` matched by name only and left the kind to the caller, so an inherent static function hid a trait method from `x.m()`, an inherent method hid a trait static function from `T::f`, and a static and a method of the same name from two traits made `x.m()` ambiguous, contrary to spec 3.4. `lookup_impl_function` now takes an `ImplFunctionKind`; `Checker::lookup_impl_member` asks for methods and falls back to a static function only to report it, and the resolver's `report_no_static_function` does the same for `T::f` with methods. `ImplLookup::any()` returns the found function or the first ambiguous candidate for those fallbacks. Out-of-scope hints use whichever kind's lookup found a hidden function. The run test `tests/run/impl_function_kinds` pins all three cases.
- **Manual checks** (plan step 11) were run: the `cove emit tests/run/methods/main.cove` output contains every line the Expected Behaviour section lists, `geo.h` declares the listed prototypes and `geo.c` defines them without `static`; the Verification greps give the expected matches.
- **Test counts**: before this branch the suite had 30 tests, including `tests/errors/impl_not_implemented`, which the plan deletes; that is the plan's "29 old tests". Every expected test file was used exactly as given; no column or wording needed changing. With the four extra tests the suite has 81.
