---
depends-on: [no-declaration-lists]
touches-shared: [src/parse/ast.h, src/parse/parser_internal.h, src/parse/parser.cpp, src/parse/parse_decl.cpp, src/parse/parse_stmt.cpp, src/sema/types.h, src/sema/types.cpp, src/sema/check_internal.h, src/sema/check.cpp, src/sema/check_expr.cpp, src/sema/check_type.cpp, src/sema/resolve.cpp, src/backend/c_printer.h, src/backend/c_printer.cpp, src/backend/c_statements.cpp, src/backend/emit_c.cpp, docs/spec.md, docs/tour.md, CLAUDE.md, README.md]
---

# Multiple Return Values — Implementation Plan

## Overview

A Cove function can return several values. Its return type is a parenthesized list of two or more types, `(int, Error) parse(const char *s)`, at file scope, in impl blocks and traits, and in block-scope function declarations. Inside it, `return a, b;` returns one value per type and `return g();` forwards a call with the same list. A call that returns several values is taken apart by a statement: the destructuring declaration `int n, Error err = parse(s);`, the destructuring assignment `n, err = parse(s);`, with `_` discarding one value, or `(void)parse(s);` discarding all of them. A call statement `parse(s);` throws the result away and gets the usual must-use warning. Anywhere else such a call is an error. This is not first-class tuples: there are no tuple values, variables or expressions.

Four stages change. The parser reads the list as a new base type, `TypeKind::ResultList`, in `Parser::parse_decl_specifiers` ([src/parse/parse_decl.cpp:581](src/parse/parse_decl.cpp#L581)), and turns the `,` after a block-scope declarator into a destructuring declaration, a new `GroupKind::Destructure` group. The `,` seam is `Parser::parse_one_declarator`, which the sibling plan [no-declaration-lists](no-declaration-lists.md) adds in place of `parse_declarators` ([src/parse/parse_decl.cpp:367](src/parse/parse_decl.cpp#L367)). The resolver walks the new nodes. The type checker gives a multi-value call the new semantic kind `SemKind::Results` ([src/sema/types.h:16](src/sema/types.h#L16)), rejects it outside the allowed positions in `Checker::check_expr` ([src/sema/check_expr.cpp:33](src/sema/check_expr.cpp#L33)), recognizes `return a, b;` and `a, b = f();`, and records what the emitter needs on the AST. The backend defines one C struct per distinct list in the shared `cove_types.h` ([src/backend/emit_c.cpp:334](src/backend/emit_c.cpp#L334)) and lowers each statement to a temporary plus field reads or writes.

The spec's section 6 becomes "Return values", with must-use as 6.1 and the new feature as 6.2 to 6.4. Section 3.6 gains the tag encoding, 7.4 the lowering, and section 8 three entries. The tour gains a section 7. Line numbers in `parse_decl.cpp` below are from `main` before the sibling plan; find the functions by name.

---

## Architecture Decisions

### A multi-value result is its own semantic kind

A call that returns several values has a semantic type of the new kind `SemKind::Results`, whose `SemType::elements` holds one type per value. A function returning `(int, Error)` has type `SemKind::Function` with that `Results` type as its `base`, so `function_result`, `method_call_type` and `trait_call_type` hand it on unchanged. This follows `SemKind::Nullptr`, a dedicated kind for a C-level type that behaves like no other.[^new-semkind]

### A return type list is a base type

The list parses as a declaration's type specifier, a `Type` of the new base kind `TypeKind::ResultList` whose `results` hold the element type names. Storage classes, `inline` and attributes in front of it work as for any return type, as `TypeKind::Typeof` and `TypeKind::AtomicSpecifier` already do for specifiers that are not keywords. The parser then requires the declarator to be a function whose own return type is the list.[^list-is-base]

| Context | `(int, Error) …` |
|---|---|
| file scope, impl block, trait | accepted |
| block scope | accepted when the parentheses hold a `,` at their top level |
| struct member, parameter, `for` clause, type name | `a return type list can only be the return type of a function, as in '(int, Error) f()' (spec 6.2)` |

| Declarator after the list | Result |
|---|---|
| `f(void)` | accepted |
| `x` (a variable), `*f(void)` (function returning a pointer) | the "only the return type of a function" error |
| `(*fp)(void)` | `a pointer to a function that returns several values cannot be declared in v0 (spec 6.4, 8)` |
| `typedef … F(void)` | `a function type that returns several values cannot be typedef'd in v0 (spec 6.4, 8)` |

### The parser tells a list from a cast by a top-level comma

`Parser::result_list_shape` classifies a `(` where a declaration's type is expected. A list needs a type name after the `(` and a `,` directly inside the parentheses, which no cast or parenthesized expression can have. At block scope `at_declaration_start` uses it, so `(int, Error) g(void);` is a declaration and `(int)x;` stays a cast. This mirrors `at_compound_literal_shape` ([src/parse/parser.cpp:306](src/parse/parser.cpp#L306)), which decides from the token shape alone.[^block-lookahead]

| Tokens | Shape | Meaning at block scope |
|---|---|---|
| `(int, Error) g(void);` | List | declaration |
| `(int) x;`, `(void)f();`, `(struct P){ 1, 2 }.x;` | Single | expression (cast, compound literal) |
| `(int (*)(int, int)) fp;` | Single (the `,` is nested) | expression (cast) |
| `(a, b);` | None (`a` is not a type) | expression |

A Single shape where only a declaration can stand, at file scope, in an impl or trait, or after a storage class, is the error `a return type list needs at least two types; for one, write the type alone, as in 'int f()' (spec 6.2)`.[^single-element]

### A destructuring declaration is a new group kind at the `,` seam

When `Parser::parse_one_declarator` meets a `,` in a block (`DeclContext::Block`) and the next tokens start another typed name or a `_`, it parses a destructuring declaration instead of calling `reject_declarator_list`. Everywhere else, and for `int a, b;` in a block, the sibling's error stays. The result is a `DeclGroup` of the new kind `GroupKind::Destructure`, holding one `DestructureName` per value and the call in `source`. This follows `GroupKind::StaticAssert` and `GroupKind::Directive`, groups that are not declarations but stand wherever declarations do ([src/parse/ast.h:284](src/parse/ast.h#L284)).[^sibling-seam]

| Block-scope source | Parsed as |
|---|---|
| `int n, Error err = f();` | destructuring declaration |
| `int n, _ = f();`, `_, Error err = f();` | destructuring declaration |
| `int a, b;`, `int a = 1, b = 2;` | the sibling's declaration-list error |
| `_, _ = f();`, `n, err = f();` | expression statement (the checker decides) |

A declaration that starts with `_` is found by `Parser::at_leading_discards` in `parse_block_item`: it skips `_ ,` pairs and asks `at_declaration_start` about what follows.[^leading-discard]

### The checker recognizes `return a, b;` and `a, b = f();`

Whether a comma means "several values" depends on types the parser cannot see, so the checker decides. In a function whose type returns `Results`, `return`'s top-level comma operands are the values. An expression statement `t1, …, tn = call` whose call returns `Results` is a destructuring assignment. Otherwise both stay C's comma operator. The checker records its decision on the `Stmt` (`results_tag`, `results_parts`, `results_source`) and the emitter prints it, the way `Checker::method_call_type` records `Expr::method` and `Expr::receiver` ([src/sema/check_impl.cpp:197](src/sema/check_impl.cpp#L197)) for `receiver_text` to print.[^checker-reinterprets]

### One allowed site gates a multi-value call

`Checker::check_expr` reports any expression whose type is `Results` unless it is, after stripping parentheses, the checker's current `_results_site`. The only code that sets the site is `check_results_operand`, which the allowed positions call. The error replaces the type with unknown, so nothing reports it twice.[^site]

| Position | Calls `check_results_operand` | Example |
|---|---|---|
| source of a destructuring declaration | `check_destructuring_declaration` | `int n, Error e = f();` |
| source of a destructuring assignment | `check_destructuring_assignment` | `n, e = f();` |
| sole value of `return` | `check_return` | `return f();` |
| operand of a cast to `void` | `cast_type` | `(void)f();` |
| expression statement, `for` clauses 1 and 3 | `check_discarded` | `f();` |
| anything else | — | `int x = f();`, `g(f())`, `f() + 1` give the error below |

The error is `'f()' returns several values, '(int, struct Error)'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)`, at the callee's name. A callee that is not a name, as in `(*fp)()`, is quoted as `this call`.

### Must-use covers the whole result

A multi-value result is must-use as a whole (spec 6.1). The existing `warn_unused_result` already treats any non-void return as a value, so only the positions change.[^must-use]

| Statement | Warning |
|---|---|
| `f();`, `(f());`, `for (f(); …; f())` | `result of 'f()' is unused; cast it to (void) to discard it (spec 6)` |
| the same with `[[discardable]]` on `f` | none |
| `(void)f();` | none |
| `_, _ = f();` | none: every value is discarded explicitly[^all-discards] |
| `int n, _ = f();` | none: the result is used |

### One struct per distinct list, registered by the checker, defined last in `cove_types.h`

Each distinct list lowers to `struct <tag> { T0 _0; T1 _1; … };`. `Checker::check_result_list` computes the tag for every `ResultList` it checks, stores it in `Type::results_tag`, and records the struct in `TypeTable::add_result_struct`, which keeps the first record per tag. `emit_types_header` writes every recorded struct after the type definitions `TypeOrder` sorted ([src/backend/emit_c.cpp:100](src/backend/emit_c.cpp#L100)). Nothing can contain a result struct, so this end position is a valid by-value dependency order.[^append-order] A list whose element is a trait's `Self` placeholder gets no tag and no struct; trait declarations are never emitted.

### The tag encodes the element types

The tag is `cove__tup__<n>` followed by `__<code>` for each element, computed by `result_struct_tag` from the semantic types. The code of each element is self-delimiting: names are length-prefixed, and every construct starts with a distinct letter.[^tag-encoding]

| Type | Code |
|---|---|
| builtin | a word: `void`, `bool`, `char`, `schar`, `uchar`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`, `llong`, `ullong`, `float`, `double`, `ldouble`, `cfloat`, `cdouble`, `cldouble`, `dec32`, `dec64`, `dec128` |
| struct, union, enum | `S`, `U` or `E`, then the length and the tag's C name |
| anonymous tag named by a file-scope typedef | `N`, then the length and the typedef's C name |
| C type name the frontend cannot see | `T`, then the length and the name |
| pointer | `P`, then the pointee's code |
| qualifiers | `K` (const), `V` (volatile), `R` (restrict), `A` (_Atomic), in that order, before the qualified type's code |
| function | `F`, the result's code, `_` and the code of each parameter, `_Z` if variadic, then `X` |

| List (in module `main`) | Tag |
|---|---|
| `(int, Error)` | `cove__tup__2__int__S11main__Error` |
| `(size_t, const char *)` | `cove__tup__2__T6size_t__PKchar` |
| `(geo::Vec2 *, void (*)(int))` | `cove__tup__2__PS9geo__Vec2__PFvoid_intX` |
| `(Point, float)`, `typedef struct { … } Point;` | `cove__tup__2__N11main__Point__float` |

Top-level qualifiers of an element are dropped before encoding, as C drops them from a return type, and so are the top-level qualifiers of a function type's result and parameters.[^qualifiers-dropped]

### C type names keep their spelling

A type name the frontend cannot see, such as `size_t`, lowers to an unknown type that remembers its spelling: `TypeTable::c_type_name(spelling)` returns a `SemType` of kind `Unknown` whose new `c_spelling` holds the name, shared by spelling. Every existing test of unknown types looks at the kind, so nothing else changes. This mirrors `TypeTable::c_tag` ([src/sema/types.cpp:401](src/sema/types.cpp#L401)), which shares a C struct tag by name though its members are unknown. `TypeTable::with_quals` keeps qualifiers on such a type, so `const size_t *` is encoded and printed with its `const`.[^named-unknown]

### An anonymous struct is named by its file-scope typedef

`typedef struct { int x; int y; } Point;` makes an anonymous `TagInfo`. When `Checker::lower_named` lowers a file-scope typedef whose declarator is directly such a definition, it stores the typedef's C name in the new `TagInfo::typedef_name`. The tag encoding (`N`) and the C printer (the typedef name, no `struct` keyword) use it. This keeps `(Point, float)` working, as composition already accepts `compose V base;` for a typedef of an anonymous struct.[^typedef-name]

### Result structs are printed from semantic types

`result_struct_text` prints each field with the new `sem_type_text`, a C declarator printer for `SemType`, in `c_printer.cpp`. A tag stands for every list with the same semantic types, written in any module with any typedef, so the struct is printed from the types the tag was computed from rather than from one function's source.[^sem-printer]

| Element type | Field |
|---|---|
| `int` | `int _0;` |
| `struct main__Error` | `struct main__Error _1;` |
| `const char *` | `const char *_1;` |
| `void (*)(int)` | `void (*_0)(int);` |
| `size_t` | `size_t _0;` |
| `Point` (anonymous, typedef `main__Point`) | `main__Point _0;` |

### Lowering: the checker records, the printer synthesizes C

Each form lowers to plain C on one output line, so one `#line` covers it. The temporary is named `cove__r<line>_<column>` after the statement's source location; Cove identifiers cannot contain `__`, so it cannot clash with a Cove name.[^temp-name] This follows the receiver copy `(struct T[1]){ x }` in `receiver_text` ([src/backend/c_printer.cpp:154](src/backend/c_printer.cpp#L154)) and the composed-field paths in `member_text` ([src/backend/c_printer.cpp:120](src/backend/c_printer.cpp#L120)): the checker records a decision on the AST, the printer writes the C.

| Cove (in `main`, at line 3 column 5) | C |
|---|---|
| `(int, Error) parse(const char *s)` | `struct cove__tup__2__int__S11main__Error main__parse(const char *s)` |
| `return v, (Error){ 0 };` | `{ struct cove__tup__2__int__S11main__Error cove__r3_5; cove__r3_5._0 = v; cove__r3_5._1 = (struct main__Error){0}; return cove__r3_5; }` |
| `return parse(t);` | `return main__parse(t);` |
| `int n, Error err = parse(s);` | `struct cove__tup__2__int__S11main__Error cove__r3_5 = main__parse(s); int n = cove__r3_5._0; struct main__Error err = cove__r3_5._1;` |
| `n, _ = parse(s);` | `{ struct cove__tup__2__int__S11main__Error cove__r3_5 = main__parse(s); n = cove__r3_5._0; }` |
| `_, _ = parse(s);` | `(void)main__parse(s);` |

`return a, b;` evaluates its values left to right, like the destructuring assignment's targets.[^left-to-right]

### Element rules

`Checker::check_result_list` reports each element it rejects at the element's base type. A list with a rejected element gets no tag.

| Element | Error |
|---|---|
| `void` | `'void' cannot be one of several return types (spec 6.2)` |
| an array, `int[2]` | `an array cannot be one of several return types (spec 6.2)` |
| a function type | `a function cannot be one of several return types; return a pointer to it (spec 6.2)` |
| a Cove struct with no definition, `Fwd` (a pointer to it is fine) | `'struct Fwd' has no definition, so it cannot be one of several return types (spec 6.2)` |
| a struct declared in a block, anywhere inside the element | `'struct Local' is declared in a block, so it cannot appear in a return type list (spec 6.2)` |
| an anonymous struct not named by a file-scope typedef | `'struct <anonymous>' can appear in a return type list only through a file-scope typedef (spec 6.2)` |
| unknown without a spelling, `typeof(getchar())` | `the compiler cannot see this type, so it cannot appear in a return type list; write it with a type name (spec 6.2)` |
| `_BitInt(N)`, `nullptr_t`, a pointer to an array | `'_BitInt' cannot appear in a return type list in v0 (spec 6.2)` (the type as `describe_type` spells it) |
| `const int`, `Fwd *`, `Point`, `size_t`, `Self` | accepted |

A struct element in `cove_types.h` sees every C header, because `emit_types_header` includes them all before any definition, as it does for struct members that use C types today.

### Traits and methods follow the same rules

Impl functions and trait declarations may have return type lists. `trait_types_match` compares two `Results` types element by element, with `Self` mapped to the implementing struct and unknown matching anything, as for other types ([src/sema/types.cpp:186](src/sema/types.cpp#L186)). A call through `x.m()`, `T::f()` or `Tr::m(p)` follows the allowed positions. `describe_type` spells a list `(int, struct Error)`, so a mismatch reads `the trait declares '(int, Self) (Self *)', this impl defines '(int, int) (struct P *)'`.

### Function pointers have no declarator in v0

The parser rejects a pointer declarator and a typedef for a function that returns several values. A pointer made by `auto fp = f;` or `typeof(f) *fp` needs no declarator, lowers correctly, and its calls go through `function_result` like any call, so they follow the same positions. They are not must-use, as spec 6 already says for calls through pointers.[^fn-pointers]

### `return g();` needs the identical list

Forwarding requires the call's tag to equal the function's tag; anything else is `'return' forwards 'g()', which returns '(long, int)', but 'f' returns '(int, int)' (spec 6.2)`.[^forward-exact]

### Spec section 6 becomes "Return values"

Must-use moves unchanged into 6.1, and the feature takes 6.2 to 6.4. Every existing `(spec 6)` citation, in source and test expectations, still points at the right section and is left alone.[^spec-placement]

---

## Public API

### `src/parse/ast.h`

```cpp
enum class TypeKind : uint8_t {
    // Base kinds, produced by declaration specifiers.
    Builtin,
    Named,
    Tag,
    Typeof,
    AtomicSpecifier,
    /** No type specifier, only `auto`: C23 type inference. */
    Inferred,
    /** `(T1, T2, ...)`: a function's list of return types (spec 6.2). */
    ResultList,

    // Derived kinds, produced by declarators.
    Pointer,
    Array,
    Function,
};

struct Type {
    // ... existing fields ...

    // ResultList: the element types, each a complete type name (spec 6.2).
    std::vector<Type *> results;

    /** Type checking: ResultList: the C tag of the struct the list lowers to (spec 3.6, 7.4); empty for a trait's `Self`. */
    std::string results_tag;
};

enum class GroupKind : uint8_t {
    // ... existing ...
    /** `int n, Error e = f();` at block scope (spec 6.3); see DeclGroup::destructured. */
    Destructure,
};

/** One name of a destructuring declaration (spec 6.3): its own declaration with one declarator, or `_`. */
struct DestructureName {
    /** A Declarations group with one Decl and no initializer; null for `_`. */
    DeclGroup *group = nullptr;
    Loc loc;
};

struct DeclGroup {
    // ... existing fields ...

    // Destructure: the names in order, and the call after `=`.
    std::vector<DestructureName> destructured;
    Expr *source = nullptr;

    /** Type checking: Destructure: the C tag of the source's result struct (spec 7.4). */
    std::string results_tag;
};

struct Stmt {
    // ... existing fields ...

    /**
     * Type checking: for `return a, b;` in a function with several return types (spec 6.2) and for a destructuring
     * assignment `a, b = f();` (spec 6.3), the C tag of the result struct; empty for every other statement.
     */
    std::string results_tag;

    /** Type checking, with results_tag: the values of `return a, b;`, or the targets of `a, b = f();`, null for `_`. */
    std::vector<Expr *> results_parts;

    /** Type checking, with results_tag on a destructuring assignment: the call. */
    Expr *results_source = nullptr;
};
```

`DestructureName` goes directly before `struct DeclGroup`; `DeclGroup` is already forward-declared at the top of the file.

### `src/sema/types.h`

```cpp
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results };

struct SemType {
    // ... existing fields ...
    std::vector<const SemType *> elements;   // Results: one type per value, without top-level qualifiers (spec 6.2)
    std::string c_spelling;                  // Unknown: a C type name the frontend cannot see, such as `size_t`
};

struct TagInfo {
    // ... existing fields ...

    /** An anonymous tag defined by a file-scope typedef: the typedef's C name, which generated C uses for it (6.2). */
    std::string typedef_name;
};

/** The C struct one list of return types lowers to (spec 7.4): its tag, its Results type, where it was first written. */
struct ResultStruct {
    std::string tag;
    const SemType *type = nullptr;
    Loc loc;
};

class TypeTable {
public:
    // ... existing ...

    /** A C type name the frontend cannot see, such as `size_t`: unknown, but keeping its spelling. Shared by name. */
    const SemType *c_type_name(const std::string &spelling);

    /** The type of a call that returns several values (spec 6.2). */
    const SemType *results(std::vector<const SemType *> elements);

    /** Record that the backend defines struct `tag` for `results`; a later record of the same tag is ignored. */
    void add_result_struct(const std::string &tag, const SemType *results, const Loc &loc);

    /** Every result struct recorded, in the order first recorded. */
    const std::vector<ResultStruct> &result_structs() const;

private:
    // ... existing ...
    std::unordered_map<std::string, const SemType *> _c_type_names;
    std::vector<ResultStruct> _result_structs;
    std::unordered_set<std::string> _result_tags;
};

/**
 * The name generated C knows `tag` by: a Cove tag's mangled name, a C tag's own name, or for an anonymous tag the
 * file-scope typedef that names it. Empty for a trait's `Self`, block-scope tags and other anonymous tags.
 */
std::string tag_c_name(const TagInfo &tag);

/** The C tag of the struct a Results type lowers to (spec 3.6), `cove__tup__2__int__S11main__Error`; empty if an element has no code. */
std::string result_struct_tag(const SemType *results);
```

`types.h` adds `#include <unordered_set>`.

### `src/parse/parser_internal.h`

```cpp
/** What a `(` holds where a declaration's type is expected (spec 6.2). */
enum class ResultListShape : uint8_t {
    /** Not a return type list. */
    None,
    /** `(T)`: one type, which is a cast at block scope and an error elsewhere. */
    Single,
    /** `(T1, T2, ...)`. */
    List,
};

class Parser {
    // parser.cpp: scopes and type-name decisions
    bool at_declaration_start(bool &force_type_name, size_t ahead = 0) const;   // gains `ahead`
    ResultListShape result_list_shape(size_t ahead, bool force_type_name) const;
    bool at_destructured_name_start(size_t ahead) const;
    bool at_leading_discards() const;

    // parse_decl.cpp: declarations
    DeclGroup *parse_one_declarator(DeclGroup *group, DeclContext ctx);   // was void; returns the group to use
    Type *parse_result_list(DeclContext ctx, ResultListShape shape);
    void check_result_list_declarator(const Decl &decl) const;

    // parse_decl.cpp: destructuring declarations (spec 6.3)
    DeclGroup *parse_destructuring(const Loc &loc, std::vector<DestructureName> names);
    DestructureName parse_destructured_name();
    void check_destructured_name(const DeclGroup &group, const Decl &decl) const;
};
```

### `src/sema/check_internal.h`

```cpp
/** `expr` without the parentheses around it. */
inline Expr *strip_parens(Expr *expr);
inline const Expr *strip_parens(const Expr *expr);

/** Where a call is reported, and the name it is quoted by (spec 6, 6.4). */
struct CallSite {
    Loc loc;
    /** `f` for `f()`, `lib::f` for `lib::f()`, `m` for `x.m()`; empty for a callee that is not a name, or a non-call. */
    std::string name;
};

/** Where `call` is reported: at the callee's name when it has one, else at the expression itself. */
CallSite call_site(const Expr *call);

/** `'f()'` for a call site with a name, else `this call`. */
std::string quoted_call(const CallSite &site);

class Checker {
    // check.cpp: traversal
    void check_stmt_exprs(Stmt *stmt);
    void check_discarded(Expr *expr);
    void report_destructuring_in_for(const Stmt *init);

    // check_type.cpp
    const SemType *typedef_type(const Symbol &sym);

    // check_results.cpp: several return values (spec 6.2-6.4)
    void check_result_list(Type &list);
    const SemType *check_results_operand(Expr *expr);
    void report_misplaced_results(const Expr *expr);
    const SemType *current_results();
    void check_return(Stmt &stmt);
    void check_forwarded_return(const Stmt &stmt, const Expr &call, const SemType *forwarded, const SemType *returns);
    bool check_destructuring_assignment(Stmt &stmt);
    void check_destructuring_declaration(DeclGroup &group);

    /** The function whose body is being checked, for `return` (spec 6.2); null outside bodies. */
    const Decl *_function = nullptr;

    /** The one expression a call returning several values may be right now, parentheses stripped (spec 6.4). */
    const Expr *_results_site = nullptr;
};
```

The file comment at the top of `check_internal.h` gains `check_results.cpp (several return values)` in its list.

### `src/backend/c_printer.h`

```cpp
#include "sema/types.h"

/** The field of a result struct that holds value `index` (spec 7.4): `_0`, `_1`, ... */
std::string result_field_name(size_t index);

/** The temporary a statement at `loc` keeps a result struct in (spec 7.4): `cove__r12_5` for line 12, column 5. */
std::string results_temp_name(const Loc &loc);

/** A declaration of `inner` (empty for a type name) with semantic type `type`, as C. */
std::string sem_type_text(const SemType *type, const std::string &inner);

/** `struct <tag> { int _0; struct main__Error _1; };`, the definition of a result struct (spec 7.4). */
std::string result_struct_text(const ResultStruct &result);
```

---

## Internal Structure

### Parser

`parser.cpp`. `result_list_shape` scans to the `)` that closes the `(` at `ahead`, counting `(`, `[` and `{` together:

```cpp
/**
 * What a `(` `ahead` tokens on holds where a declaration's type is expected (spec 6.2): a list when a type name follows
 * and a `,` appears directly inside the parentheses, which no cast or parenthesized expression can have.
 *
 * @param force_type_name - accept an unknown identifier as the first type, as at file scope in pass 1.
 */
ResultListShape Parser::result_list_shape(size_t ahead, bool force_type_name) const {
    bool type_follows = at_type_name_start(ahead + 1) || (force_type_name && at_identifier(ahead + 1));

    if (!at("(", ahead) || !type_follows) {
        return ResultListShape::None;
    }

    int depth = 0;
    bool has_comma = false;

    for (size_t i = ahead;; i++) {
        const Token &tok = peek(i);

        if (tok.kind == TokenKind::Eof) {
            return ResultListShape::None;
        }

        if (tok.is("(") || tok.is("[") || tok.is("{")) {
            depth++;
        } else if (tok.is(")") || tok.is("]") || tok.is("}")) {
            depth--;

            if (depth == 0) {
                return has_comma ? ResultListShape::List : ResultListShape::Single;
            }
        } else if (depth == 1 && tok.is(",")) {
            has_comma = true;
        }
    }
}
```

`at_declaration_start` ([src/parse/parser.cpp:318](src/parse/parser.cpp#L318)) gains the `ahead` parameter (its first line becomes `size_t i = skip_attribute_tokens(ahead);`) and, directly after `force_type_name = false;`:

```cpp
    // `(int, Error) g(void);`: a block-scope function that returns several values (spec 6.2).
    if (tok.is("(")) {
        return result_list_shape(i, false) == ResultListShape::List;
    }
```

The two lookahead helpers:

```cpp
/** True if a name of a destructuring declaration starts `ahead` tokens on: `_` before `,` or `=`, or a declaration. */
bool Parser::at_destructured_name_start(size_t ahead) const {
    if (at("_", ahead) && (at(",", ahead + 1) || at("=", ahead + 1))) {
        return true;
    }

    bool force_type_name = false;

    return at_declaration_start(force_type_name, ahead);
}

/** True for `_, ... T name ...`: a destructuring declaration whose first names are `_` (spec 6.3). */
bool Parser::at_leading_discards() const {
    size_t ahead = 0;

    while (at("_", ahead) && at(",", ahead + 1)) {
        ahead += 2;
    }

    bool force_type_name = false;

    return ahead > 0 && at_declaration_start(force_type_name, ahead);
}
```

`parse_decl.cpp`, anonymous namespace:

```cpp
/** Where a return type list may not stand (spec 6.2). */
constexpr std::string_view RESULT_LIST_PLACEMENT =
    "a return type list can only be the return type of a function, as in '(int, Error) f()' (spec 6.2)";
```

In `parse_decl_specifiers`, a new branch directly before the `else if (Type *type = explicit_type == nullptr && builtins.empty() ? parse_explicit_type_specifier(...` branch:

```cpp
        } else if (explicit_type == nullptr && builtins.empty() &&
                   result_list_shape(0, force_type_name) != ResultListShape::None) {
            explicit_type = parse_result_list(ctx, result_list_shape(0, force_type_name));

            // The declarator follows the list.
            break;
        } else if (...
```

```cpp
/** Parse `(T1, T2, ...)` as a declaration's type (spec 6.2); `shape` is what result_list_shape found at the cursor. */
Type *Parser::parse_result_list(DeclContext ctx, ResultListShape shape) {
    bool allowed = ctx == DeclContext::TopLevel || ctx == DeclContext::Block || ctx == DeclContext::Impl ||
                   ctx == DeclContext::Trait;

    if (!allowed) {
        fail_here(std::string(RESULT_LIST_PLACEMENT));
    }

    if (shape == ResultListShape::Single) {
        fail_here("a return type list needs at least two types; for one, write the type alone, as in 'int f()' (spec 6.2)");
    }

    Type *list = _ast.new_type(TypeKind::ResultList, advance().loc);

    do {
        Type *element = parse_type_name(true);
        const Type *base = element;

        while (is_derived(base->kind)) {
            base = base->base;
        }

        if (base->kind == TypeKind::Tag && base->tag->has_body) {
            fail(base->loc, "a return type list cannot define a type; define it separately (spec 6.2)");
        }

        list->results.push_back(element);
    } while (accept(","));

    expect(")", "to close the return type list");

    return list;
}

/** A return type list must be the declared function's own return type (spec 6.2, 6.4). */
void Parser::check_result_list_declarator(const Decl &decl) const {
    const Type *list = decl.group->base;

    if ((decl.group->storage & STORAGE_TYPEDEF) != 0) {
        fail(decl.name.loc, "a function type that returns several values cannot be typedef'd in v0 (spec 6.4, 8)");
    }

    if (decl.type->kind == TypeKind::Function && decl.type->base == list) {
        return;
    }

    for (const Type *layer = decl.type; layer != list; layer = layer->base) {
        bool points_to_function = layer->kind == TypeKind::Pointer && layer->base->kind == TypeKind::Function &&
                                  layer->base->base == list;

        if (points_to_function) {
            fail(decl.name.loc, "a pointer to a function that returns several values cannot be declared in v0 (spec 6.4, 8)");
        }
    }

    fail(decl.name.loc, std::string(RESULT_LIST_PLACEMENT));
}
```

`parse_init_declarator` calls the check right after `decl->attrs = name.attrs;`:

```cpp
    if (group->base->kind == TypeKind::ResultList) {
        check_result_list_declarator(*decl);
    }
```

`parse_one_declarator`, replacing the sibling's body (its doc comment's second paragraph becomes "Cove has no declaration lists (spec 7.3), so a `,` after the declarator is an error, except where it starts a destructuring declaration at block scope (spec 6.3).", and it gains `@returns the group to use: `group`, or the destructuring declaration that holds it.`):

```cpp
DeclGroup *Parser::parse_one_declarator(DeclGroup *group, DeclContext ctx) {
    Decl *decl = parse_init_declarator(group, ctx);
    group->decls.push_back(decl);

    if (decl->has_body) {
        return group;
    }

    if (at(",")) {
        // In a block, a `,` before another typed name or `_` starts a destructuring declaration (spec 6.3).
        if (ctx != DeclContext::Block || !at_destructured_name_start(1)) {
            reject_declarator_list(ctx);
        }

        check_destructured_name(*group, *decl);
        advance();

        return parse_destructuring(group->loc, {DestructureName{.group = group, .loc = group->loc}});
    }

    expect(";", "after declaration");

    return group;
}
```

`parse_declaration`'s last two lines `parse_one_declarator(group, ctx); return group;` become `return parse_one_declarator(group, ctx);`.

```cpp
/**
 * Parse the rest of a destructuring declaration (spec 6.3): names separated by `,`, then `= value;`.
 *
 * @param loc - where the declaration starts.
 * @param names - the names already parsed: the first declarator, or none when the declaration starts with `_`.
 */
DeclGroup *Parser::parse_destructuring(const Loc &loc, std::vector<DestructureName> names) {
    do {
        names.push_back(parse_destructured_name());
    } while (accept(","));

    if (!accept("=")) {
        fail_here("a destructuring declaration ends with '=' and a call that returns several values (spec 6.3)");
    }

    DeclGroup *group = _ast.new_group(GroupKind::Destructure, loc);
    group->destructured = std::move(names);
    group->source = parse_assignment();
    expect(";", "after the destructuring declaration");

    return group;
}

/** One name of a destructuring declaration: `_`, or specifiers and one declarator (spec 6.3). */
DestructureName Parser::parse_destructured_name() {
    Loc loc = peek().loc;

    if (at("_") && (at(",", 1) || at("=", 1))) {
        advance();

        return DestructureName{.group = nullptr, .loc = loc};
    }

    bool force_type_name = false;

    if (!at_declaration_start(force_type_name)) {
        fail_here("each name in a destructuring declaration needs its own type, as in 'int a, Error b = f();' (spec 6.3)");
    }

    DeclGroup *group = make_group(parse_decl_specifiers(DeclContext::Block, force_type_name));
    Decl *decl = _ast.new_decl();
    decl->group = group;
    DeclaratorName name;
    decl->type = parse_declarator(group->base, DeclaratorMode::Named, name);
    decl->name = name.name;
    decl->attrs = name.attrs;
    group->decls.push_back(decl);

    if (group->base->kind == TypeKind::ResultList) {
        check_result_list_declarator(*decl);
    }

    check_destructured_name(*group, *decl);
    declare(decl->name.name, false);

    return DestructureName{.group = group, .loc = loc};
}

/** The rules every name of a destructuring declaration follows (spec 6.3). */
void Parser::check_destructured_name(const DeclGroup &group, const Decl &decl) const {
    if ((group.storage & ~STORAGE_AUTO) != 0 || group.is_inline || group.is_noreturn) {
        fail(group.loc, "a destructuring declaration allows no storage class other than 'auto' (spec 6.3)");
    }

    if (group.defined_tag() != nullptr) {
        fail(group.loc, "a destructuring declaration cannot define a type (spec 6.3)");
    }

    if (decl.is_function()) {
        fail(decl.name.loc, "a destructuring declaration declares variables, not functions (spec 6.3)");
    }

    if (decl.init != nullptr) {
        fail(decl.name.loc, "only the last name of a destructuring declaration is followed by '=' (spec 6.3)");
    }
}
```

`parse_stmt.cpp`, `parse_block_item` ([src/parse/parse_stmt.cpp:6](src/parse/parse_stmt.cpp#L6)), directly after the directive branch:

```cpp
    if (at_leading_discards()) {
        Stmt *stmt = _ast.new_stmt(StmtKind::Decl, loc);
        stmt->decl = parse_destructuring(loc, {});

        return stmt;
    }
```

### Semantic types (`types.cpp`)

```cpp
/** `type` with `quals` added; an unknown type stays unqualified unless it keeps a C spelling. */
const SemType *TypeTable::with_quals(const SemType *type, uint8_t quals) {
    bool drops_quals = type->kind == SemKind::Unknown && type->c_spelling.empty();

    if (quals == 0 || drops_quals) {
        return type;
    }
    // ... unchanged
}

/** A C type name the frontend cannot see, made on first use. */
const SemType *TypeTable::c_type_name(const std::string &spelling) {
    auto it = _c_type_names.find(spelling);

    if (it != _c_type_names.end()) {
        return it->second;
    }

    SemType type;
    type.c_spelling = spelling;

    return _c_type_names[spelling] = make(std::move(type));
}

/** The type of a call returning `elements`. */
const SemType *TypeTable::results(std::vector<const SemType *> elements) {
    SemType type;
    type.kind = SemKind::Results;
    type.elements = std::move(elements);

    return make(std::move(type));
}

void TypeTable::add_result_struct(const std::string &tag, const SemType *results, const Loc &loc) {
    if (_result_tags.insert(tag).second) {
        _result_structs.push_back(ResultStruct{.tag = tag, .type = results, .loc = loc});
    }
}
```

`result_structs()` returns `_result_structs`. The switch cases:

- `describe_type`: `case SemKind::Results:` returns `(` + each element's `describe_type` joined with `, ` + `)`.
- `same_type`: `case SemKind::Results:` is true when both have the same number of elements and each pair is `same_type`.
- `trait_types_match`: `case SemKind::Results:` is true when both have the same number of elements and each pair matches with `trait_types_match(a_element, b_element, placeholder, target, true)`.

The tag (anonymous namespace helpers, then the two public functions):

```cpp
/** The word for a builtin type in a result struct tag (spec 3.6); empty for `_BitInt`, whose width is not tracked. */
std::string_view builtin_code(BuiltinKind kind);  // one case per BuiltinKind, words as in the Architecture Decisions table

/** `<length><name>`, so the name reads back unambiguously (spec 3.6). */
std::string length_prefixed(const std::string &name) {
    return std::to_string(name.size()) + name;
}

bool append_type_code(const SemType *type, bool drop_quals, std::string &out);

/** `F`, the result, `_` and each parameter, `_Z` if variadic, `X`; top-level qualifiers dropped, as C ignores them. */
bool append_function_code(const SemType *function, std::string &out) {
    out += "F";

    if (!append_type_code(function->base, true, out)) {
        return false;
    }

    for (const SemType *param : function->params) {
        out += "_";

        if (!append_type_code(param, true, out)) {
            return false;
        }
    }

    out += function->variadic ? "_ZX" : "X";

    return true;
}

/** Append the code of `type` (spec 3.6); false if it has none. `drop_quals` leaves out its top-level qualifiers. */
bool append_type_code(const SemType *type, bool drop_quals, std::string &out) {
    if (!drop_quals) {
        out += (type->quals & QUAL_CONST) != 0 ? "K" : "";
        out += (type->quals & QUAL_VOLATILE) != 0 ? "V" : "";
        out += (type->quals & QUAL_RESTRICT) != 0 ? "R" : "";
        out += (type->quals & QUAL_ATOMIC) != 0 ? "A" : "";
    }

    switch (type->kind) {
    case SemKind::Builtin: {
        std::string_view word = builtin_code(type->builtin);
        out += word;

        return !word.empty();
    }
    case SemKind::Tag: {
        const TagInfo &tag = *type->tag;
        std::string name = tag_c_name(tag);
        bool via_typedef = tag.sym == nullptr && !tag.typedef_name.empty();
        std::string_view letter = via_typedef ? "N" : tag.kind == TagKind::Union ? "U" : tag.kind == TagKind::Enum ? "E" : "S";
        out += std::string(letter) + length_prefixed(name);

        return !name.empty();
    }
    case SemKind::Unknown:
        out += "T" + length_prefixed(type->c_spelling);

        return !type->c_spelling.empty();
    case SemKind::Pointer:
        out += "P";

        return append_type_code(type->base, false, out);
    case SemKind::Function:
        return append_function_code(type, out);
    case SemKind::Nullptr:
    case SemKind::Array:
    case SemKind::Results:
        return false;
    }

    return false;
}

std::string tag_c_name(const TagInfo &tag) {
    if (tag.is_trait_self) {
        return "";
    }

    if (tag.sym != nullptr) {
        return tag.sym->c_name;
    }

    if (!tag.typedef_name.empty()) {
        return tag.typedef_name;
    }

    // A tag from C has no definition the frontend can see; a block-scope tag has one.
    return tag.def == nullptr ? tag.name : "";
}

std::string result_struct_tag(const SemType *results) {
    std::string tag = "cove__tup__" + std::to_string(results->elements.size());

    for (const SemType *element : results->elements) {
        tag += "__";

        if (!append_type_code(element, true, tag)) {
            return "";
        }
    }

    return tag;
}
```

### Checker

`check_type.cpp`:

- `lower_type`: `case TypeKind::ResultList:` joins the base kinds that return `lower_base(type)`.
- `lower_base`: before `case TypeKind::Inferred:`,

  ```cpp
      case TypeKind::ResultList: {
          // Qualifiers on the list itself are ignored, as C ignores them on a return type (spec 6.2).
          std::vector<const SemType *> elements;

          for (const Type *element : base->results) {
              elements.push_back(_types.without_quals(lower_type(element)));
          }

          return _types.results(std::move(elements));
      }
  ```

- `lower_named`: the `SymbolKind::Typedef` case returns `path.sym->decl != nullptr ? typedef_type(*path.sym) : _types.unknown()`, and the final `return _types.unknown();` becomes

  ```cpp
      // A name the frontend cannot see, such as `size_t` from a C header: unknown, keeping its spelling (spec 6.2).
      return path.is_qualified() ? _types.unknown() : _types.c_type_name(path.spelling());
  ```

- New, after `lower_named`:

  ```cpp
  /** The type a file-scope typedef names; an anonymous tag it defines learns the typedef's C name (spec 6.2). */
  const SemType *Checker::typedef_type(const Symbol &sym) {
      const SemType *type = decl_type(sym.decl);
      const Type *written = sym.decl->type;
      bool defines_anonymous = written->kind == TypeKind::Tag && written->tag->has_body && !written->tag->has_name();

      if (defines_anonymous && type->kind == SemKind::Tag && type->tag->typedef_name.empty()) {
          type->tag->typedef_name = sym.c_name;
      }

      return type;
  }
  ```

`check_expr.cpp`:

```cpp
const SemType *Checker::check_expr(Expr *expr) {
    // ... unchanged up to and including `expr->sem = compute_type(expr);`

    // A call that returns several values may stand only where check_results_operand allows it (spec 6.4).
    if (expr->sem->kind == SemKind::Results && strip_parens(expr) != _results_site) {
        report_misplaced_results(expr);
        expr->sem = _types.unknown();
    }

    return expr->sem;
}

/** The type of a cast or compound literal: the written type. `(void)f()` may discard several values (spec 6.4). */
const SemType *Checker::cast_type(Expr *expr) {
    check_type_exprs(expr->type);

    const SemType *type = lower_type(expr->type);

    if (expr->kind == ExprKind::Cast && is_void(type)) {
        check_results_operand(expr->lhs);
    } else {
        check_expr(expr->lhs);
    }

    check_initializer(expr->init, type);

    return type;
}
```

`check.cpp`:

```cpp
void Checker::check_definitions(DeclGroup *group) {
    check_group(group);

    for (Decl *decl : group->decls) {
        if (decl->body != nullptr) {
            _function = decl;
            check_stmt(decl->body);
            _function = nullptr;
        }
    }
}
```

`check_group` gains, directly after the `Directive` early return:

```cpp
    if (group->kind == GroupKind::Destructure) {
        check_destructuring_declaration(*group);

        return;
    }
```

`check_base_exprs` gains `case TypeKind::ResultList: check_result_list(*type); break;`.

```cpp
/** Check one statement and its children, then warn about ignored results (spec 6). */
void Checker::check_stmt(Stmt *stmt) {
    if (stmt == nullptr) {
        return;
    }

    if (stmt->decl != nullptr) {
        check_group(stmt->decl);
    }

    check_stmt(stmt->init);

    if (stmt->kind == StmtKind::For) {
        report_destructuring_in_for(stmt->init);
    }

    check_stmt_exprs(stmt);

    for (Stmt *item : stmt->items) {
        check_stmt(item);
    }

    check_stmt(stmt->body);
    check_stmt(stmt->else_body);
}

/** Check a statement's own expressions: `return` (spec 6.2), destructuring assignments (6.3), discarded values (6.1). */
void Checker::check_stmt_exprs(Stmt *stmt) {
    if (stmt->kind == StmtKind::Return) {
        check_return(*stmt);

        return;
    }

    if (stmt->kind == StmtKind::Expr) {
        if (!check_destructuring_assignment(*stmt)) {
            check_discarded(stmt->expr);
        }

        return;
    }

    check_expr(stmt->expr);

    if (stmt->kind == StmtKind::For) {
        check_discarded(stmt->inc);
    }
}

/** Check a value thrown away as a whole, which may be a call returning several values, and warn if it is must-use. */
void Checker::check_discarded(Expr *expr) {
    check_results_operand(expr);
    warn_if_discarded(expr);
}

/** A destructuring assignment lowers to a block, which the first clause of a `for` cannot hold (spec 6.3). */
void Checker::report_destructuring_in_for(const Stmt *init) {
    if (init != nullptr && init->kind == StmtKind::Expr && !init->results_tag.empty()) {
        error(init->loc, "a destructuring assignment is a statement of its own; it cannot be the first clause of a "
                         "'for' (spec 6.3)");
    }
}
```

`warn_unused_result` keeps its checks and reports with the shared helpers; `call_site` and `quoted_call` are defined in `check.cpp` after it:

```cpp
    CallSite site = call_site(call);
    warning(site.loc, "result of " + quoted_call(site) + " is unused; cast it to (void) to discard it (spec 6)");
```

```cpp
CallSite call_site(const Expr *call) {
    if (call->kind != ExprKind::Call) {
        return CallSite{.loc = call->loc, .name = ""};
    }

    const Expr *callee = strip_parens(call->lhs);

    if (callee->kind == ExprKind::Member) {
        return CallSite{.loc = callee->member.loc, .name = callee->member.name};
    }

    if (callee->kind == ExprKind::Name) {
        return CallSite{.loc = callee->loc, .name = callee->name.spelling()};
    }

    return CallSite{.loc = call->loc, .name = ""};
}

std::string quoted_call(const CallSite &site) {
    return site.name.empty() ? "this call" : "'" + site.name + "()'";
}
```

`called_function` replaces its own parenthesis loop with `strip_parens`.

`check_results.cpp` (new):

```cpp
#include <algorithm>

#include "sema/check_internal.h"
#include "support/diag.h"

// Several return values (spec 6.2-6.4): return type lists, `return a, b;`, destructuring, and the positions a call that
// returns several values may take. The emitter prints what this records: Type::results_tag, Stmt::results_* and
// DeclGroup::results_tag.

namespace cove {

namespace {

/** The operands of `expr`'s top-level commas, left to right; a parenthesized comma is one operand; none for null. */
std::vector<Expr *> comma_operands(Expr *expr) {
    std::vector<Expr *> operands;

    while (expr != nullptr && expr->kind == ExprKind::Comma) {
        operands.push_back(expr->rhs);
        expr = expr->lhs;
    }

    if (expr != nullptr) {
        operands.push_back(expr);
    }

    std::reverse(operands.begin(), operands.end());

    return operands;
}

/** True for a bare `_`, which discards a value in a destructuring statement (spec 6.3). */
bool is_discard(const Expr *expr) {
    return expr->kind == ExprKind::Name && !expr->name.is_qualified() && expr->name.segments[0].name == "_";
}

/** `3 names are declared`, `1 target is given`. */
std::string counted(size_t count, const std::string &noun, const std::string &participle) {
    return std::to_string(count) + " " + noun + (count == 1 ? " is " : "s are ") + participle;
}

/** Where a type as written is reported: its base type, which starts the type name. */
Loc base_loc(const Type *type) {
    while (is_derived(type->kind)) {
        type = type->base;
    }

    return type->loc;
}

std::string unsupported_element(const SemType *type) {
    return "'" + describe_type(type) + "' cannot appear in a return type list in v0 (spec 6.2)";
}

/** Why a tag cannot be named in the shared types header (spec 6.2); empty if it can. */
std::string tag_element_problem(const SemType *type) {
    const TagInfo &tag = *type->tag;

    if (tag.is_trait_self || !tag_c_name(tag).empty()) {
        return "";
    }

    if (!tag.name.empty()) {
        return "'" + describe_type(type) + "' is declared in a block, so it cannot appear in a return type list (spec 6.2)";
    }

    return "'" + describe_type(type) + "' can appear in a return type list only through a file-scope typedef (spec 6.2)";
}

std::string nameable_problem(const SemType *type);

std::string function_element_problem(const SemType *function) {
    std::string problem = nameable_problem(function->base);

    for (const SemType *param : function->params) {
        if (!problem.empty()) {
            break;
        }

        problem = nameable_problem(param);
    }

    return problem;
}

/** Why `type`, an element or a type inside one, cannot be named in the shared types header; empty if it can. */
std::string nameable_problem(const SemType *type) {
    switch (type->kind) {
    case SemKind::Builtin: {
        bool bit_int = type->builtin == BuiltinKind::BitInt || type->builtin == BuiltinKind::UnsignedBitInt;

        return bit_int ? unsupported_element(type) : "";
    }
    case SemKind::Tag:
        return tag_element_problem(type);
    case SemKind::Unknown:
        return type->c_spelling.empty() ? "the compiler cannot see this type, so it cannot appear in a return type "
                                          "list; write it with a type name (spec 6.2)"
                                        : "";
    case SemKind::Pointer:
        return type->base->kind == SemKind::Array ? unsupported_element(type) : nameable_problem(type->base);
    case SemKind::Function:
        return function_element_problem(type);
    case SemKind::Nullptr:
    case SemKind::Array:
    case SemKind::Results:
        return unsupported_element(type);
    }

    return "";
}

/** Why `element` cannot be one of several return types (spec 6.2); empty if it can. */
std::string element_problem(const SemType *element) {
    if (is_void(element)) {
        return "'void' cannot be one of several return types (spec 6.2)";
    }

    if (element->kind == SemKind::Array) {
        return "an array cannot be one of several return types (spec 6.2)";
    }

    if (element->kind == SemKind::Function) {
        return "a function cannot be one of several return types; return a pointer to it (spec 6.2)";
    }

    bool undefined = element->kind == SemKind::Tag && element->tag->sym != nullptr && element->tag->def == nullptr;

    if (undefined) {
        return "'" + describe_type(element) + "' has no definition, so it cannot be one of several return types (spec 6.2)";
    }

    return nameable_problem(element);
}

} // namespace
```

The `Checker` methods in the same file, in this order:

- `check_result_list(Type &list)`: `check_type_exprs` on each element; `results = lower_base(&list)`; for each element, report `element_problem` at `base_loc(list.results[i])` and remember that one failed; if none failed, set `list.results_tag = result_struct_tag(results)` and, when it is not empty, call `_types.add_result_struct(list.results_tag, results, list.loc)`.
- `check_results_operand(Expr *expr)`: return null for null; save `_results_site`, set it to `strip_parens(expr)`, `check_expr(expr)`, restore it, return the type.
- `report_misplaced_results(const Expr *expr)`: `CallSite site = call_site(expr)`; `error(site.loc, quoted_call(site) + " returns several values, '" + describe_type(expr->sem) + "'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)")`.
- `current_results()`: null when `_function` is null; else `decl_type(_function)`, and its `base` when it is a `Function` whose base is `Results`, else null.
- `check_return(Stmt &stmt)`:

  ```cpp
  void Checker::check_return(Stmt &stmt) {
      const SemType *returns = current_results();

      if (returns == nullptr) {
          check_expr(stmt.expr);

          return;
      }

      std::vector<Expr *> values = comma_operands(stmt.expr);

      if (values.size() == 1 && strip_parens(values[0])->kind == ExprKind::Call) {
          const SemType *forwarded = check_results_operand(values[0]);

          if (forwarded->kind == SemKind::Results) {
              check_forwarded_return(stmt, *strip_parens(values[0]), forwarded, returns);

              return;
          }
      }

      for (Expr *value : values) {
          check_expr(value);
      }

      size_t count = returns->elements.size();

      if (values.size() != count) {
          std::string given = values.empty() ? "none" : std::to_string(values.size());
          error(stmt.loc, "'" + _function->name.name + "' returns " + std::to_string(count) +
                              " values, but this 'return' gives " + given + " (spec 6.2)");

          return;
      }

      stmt.results_tag = result_struct_tag(returns);
      stmt.results_parts = std::move(values);
  }
  ```

- `check_forwarded_return`: compute both tags; if both are non-empty and differ, `error(stmt.loc, "'return' forwards " + quoted_call(call_site(&call)) + ", which returns '" + describe_type(forwarded) + "', but '" + _function->name.name + "' returns '" + describe_type(returns) + "' (spec 6.2)")`.
- `check_destructuring_assignment(Stmt &stmt)`:

  ```cpp
  bool Checker::check_destructuring_assignment(Stmt &stmt) {
      std::vector<Expr *> targets = comma_operands(stmt.expr);
      Expr *last = targets.empty() ? nullptr : targets.back();
      bool shaped = last != nullptr && last->kind == ExprKind::Assign && last->op == "=" &&
                    strip_parens(last->rhs)->kind == ExprKind::Call;

      if (!shaped) {
          return false;
      }

      const SemType *source = check_results_operand(last->rhs);

      // Not several values: C's comma expression, which the caller checks as usual.
      if (source->kind != SemKind::Results) {
          return false;
      }

      targets.back() = last->lhs;

      for (Expr *&target : targets) {
          if (is_discard(target)) {
              target = nullptr;
          } else {
              check_expr(target);
          }
      }

      size_t count = source->elements.size();

      if (targets.size() != count) {
          CallSite site = call_site(strip_parens(last->rhs));
          error(site.loc, quoted_call(site) + " returns " + std::to_string(count) + " values, but " +
                              counted(targets.size(), "target", "given") + " (spec 6.3)");

          return true;
      }

      stmt.results_tag = result_struct_tag(source);
      stmt.results_parts = std::move(targets);
      stmt.results_source = last->rhs;

      return true;
  }
  ```

- `check_destructuring_declaration(DeclGroup &group)`:

  ```cpp
  void Checker::check_destructuring_declaration(DeclGroup &group) {
      const SemType *source = check_results_operand(group.source);

      for (DestructureName &name : group.destructured) {
          if (name.group != nullptr) {
              check_group(name.group);
          }
      }

      CallSite site = call_site(strip_parens(group.source));

      if (source->kind != SemKind::Results) {
          error(site.loc, "a destructuring declaration needs a call that returns several values, but this has type '" +
                              describe_type(source) + "' (spec 6.3)");

          return;
      }

      size_t count = source->elements.size();

      if (group.destructured.size() != count) {
          error(site.loc, quoted_call(site) + " returns " + std::to_string(count) + " values, but " +
                              counted(group.destructured.size(), "name", "declared") + " (spec 6.3)");

          return;
      }

      for (size_t i = 0; i < count; i++) {
          const DeclGroup *name = group.destructured[i].group;

          // `auto n` takes its value's type, as an initializer would give it (C23 6.7.10).
          if (name != nullptr && name->decls.front()->type->kind == TypeKind::Inferred) {
              _decl_types[name->decls.front()] = source->elements[i];
          }
      }

      group.results_tag = result_struct_tag(source);
  }
  ```

### Resolver (`resolve.cpp`)

`resolve_group` ([src/sema/resolve.cpp:57](src/sema/resolve.cpp#L57)) gains, after the `Directive` early return:

```cpp
        if (group->kind == GroupKind::Destructure) {
            resolve_destructuring(*group, declares_locals);

            return;
        }
```

```cpp
    /** The call first, then the names, which come into scope after it (spec 6.3). */
    void resolve_destructuring(DeclGroup &group, bool declares_locals) {
        resolve_expr(group.source);

        for (DestructureName &name : group.destructured) {
            if (name.group != nullptr) {
                resolve_group(name.group, declares_locals);
            }
        }
    }
```

`resolve_base` gains `case TypeKind::ResultList:` that calls `resolve_type` on each of `type->results`.

### Emitter

`c_printer.cpp`:

- `base_type_text`: `case TypeKind::ResultList: return "struct " + base->results_tag;` (qualifiers on the list are dropped).
- `declarator_text`: `case TypeKind::ResultList:` joins the base kinds that `break`.
- `group_text`: first line `if (group.kind == GroupKind::Destructure) { return destructuring_declaration_text(group); }`.
- New, in the anonymous namespace:

  ```cpp
  /** `struct T tmp = f(); int n = tmp._0; ...` for a destructuring declaration; `_` names read nothing (spec 7.4). */
  std::string destructuring_declaration_text(const DeclGroup &group) {
      std::string temp = results_temp_name(group.loc);
      std::string out = "struct " + group.results_tag + " " + temp + " = " + expr_text(group.source) + ";";

      for (size_t i = 0; i < group.destructured.size(); i++) {
          const DeclGroup *name = group.destructured[i].group;

          if (name == nullptr) {
              continue;
          }

          std::string declaration = group_text(*name, 0);
          declaration.pop_back();
          out += " " + declaration + " = " + temp + "." + result_field_name(i) + ";";
      }

      return out;
  }

  /** `struct main__Error` for a tag, or the typedef name of an anonymous tag (spec 6.2). */
  std::string tag_spelling(const TagInfo &tag) {
      bool via_typedef = tag.sym == nullptr && !tag.typedef_name.empty();

      return via_typedef ? tag_c_name(tag) : std::string(tag_keyword(tag.kind)) + " " + tag_c_name(tag);
  }

  /** `base inner`, or `base` alone for a type name. */
  std::string with_declarator(const std::string &base, const std::string &inner) {
      return inner.empty() ? base : base + " " + inner;
  }

  std::string sem_params_text(const SemType *function) {
      std::string out;

      for (const SemType *param : function->params) {
          out += (out.empty() ? "" : ", ") + sem_type_text(param, "");
      }

      if (function->variadic) {
          out += out.empty() ? "..." : ", ...";
      }

      return out.empty() ? "void" : out;
  }
  ```

- New, public, after `type_text`:

  ```cpp
  std::string sem_type_text(const SemType *type, const std::string &inner) {
      switch (type->kind) {
      case SemKind::Pointer: {
          std::string text = "*" + qualifiers_text(type->quals) + inner;
          bool needs_parens = type->base->kind == SemKind::Function || type->base->kind == SemKind::Array;

          return sem_type_text(type->base, needs_parens ? "(" + text + ")" : text);
      }
      case SemKind::Function:
          return sem_type_text(type->base, inner + "(" + sem_params_text(type) + ")");
      case SemKind::Builtin:
          return with_declarator(qualifiers_text(type->quals) + std::string(builtin_spelling(type->builtin)), inner);
      case SemKind::Tag:
          return with_declarator(qualifiers_text(type->quals) + tag_spelling(*type->tag), inner);
      case SemKind::Unknown:
          return with_declarator(qualifiers_text(type->quals) + type->c_spelling, inner);
      case SemKind::Nullptr:
      case SemKind::Array:
      case SemKind::Results:
          // Rejected by Checker::check_result_list, the only source of the types printed here.
          break;
      }

      return inner;
  }

  std::string result_struct_text(const ResultStruct &result) {
      std::string out = "struct " + result.tag + " {";

      for (size_t i = 0; i < result.type->elements.size(); i++) {
          out += " " + sem_type_text(result.type->elements[i], result_field_name(i)) + ";";
      }

      return out + " };";
  }

  std::string result_field_name(size_t index) {
      return "_" + std::to_string(index);
  }

  std::string results_temp_name(const Loc &loc) {
      return "cove__r" + std::to_string(loc.line) + "_" + std::to_string(loc.col);
  }
  ```

`c_statements.cpp`, anonymous namespace, and the two `emit_simple` cases:

```cpp
/** `{ struct T tmp = f(); a = tmp._0; ... }`, or `(void)f();` when every target is `_` (spec 7.4). */
std::string destructuring_assignment_text(const Stmt &stmt) {
    bool all_discarded = std::all_of(stmt.results_parts.begin(), stmt.results_parts.end(),
                                     [](const Expr *target) { return target == nullptr; });

    if (all_discarded) {
        return "(void)" + expr_text(stmt.results_source) + ";";
    }

    std::string temp = results_temp_name(stmt.loc);
    std::string out = "{ struct " + stmt.results_tag + " " + temp + " = " + expr_text(stmt.results_source) + "; ";

    for (size_t i = 0; i < stmt.results_parts.size(); i++) {
        if (stmt.results_parts[i] != nullptr) {
            out += expr_text(stmt.results_parts[i]) + " = " + temp + "." + result_field_name(i) + "; ";
        }
    }

    return out + "}";
}

/** `return x;`, or for several values a temporary filled left to right and returned (spec 7.4). */
std::string return_text(const Stmt &stmt) {
    if (stmt.results_tag.empty()) {
        return stmt.expr != nullptr ? "return " + expr_text(stmt.expr) + ";" : "return;";
    }

    std::string temp = results_temp_name(stmt.loc);
    std::string out = "{ struct " + stmt.results_tag + " " + temp + "; ";

    for (size_t i = 0; i < stmt.results_parts.size(); i++) {
        out += temp + "." + result_field_name(i) + " = " + expr_text(stmt.results_parts[i]) + "; ";
    }

    return out + "return " + temp + "; }";
}
```

```cpp
    case StmtKind::Expr:
        out.write((stmt->results_tag.empty() ? expr_text(stmt->expr) + ";" : destructuring_assignment_text(*stmt)) + "\n");
        break;
    // ...
    case StmtKind::Return:
        out.write(return_text(*stmt) + "\n");
        break;
```

`c_statements.cpp` adds `#include <algorithm>`.

`emit_c.cpp`:

- `TypeOrder::collect_type_deps`: `case TypeKind::ResultList:` with a comment `// Only a function's return type, which no type definition holds (spec 6.2).` joins `case TypeKind::Inferred:` before its `break`.
- `emit_types_header`, directly after the `for (const DeclGroup *group : order)` loop:

  ```cpp
      // Result structs (spec 7.4) come last: nothing contains one, and each needs its element types complete.
      for (const ResultStruct &result : program.types.result_structs()) {
          out.sync(result.loc);
          out.write(result_struct_text(result) + "\n");
      }
  ```

---

## Ordered Implementation Steps

0. **Precondition.** The sibling plan is implemented: `ls plans/implemented/no-declaration-lists.md` succeeds, `grep -n 'parse_one_declarator\|reject_declarator_list' src/parse/parse_decl.cpp` matches, and `make test` reports `111 passed, 0 failed`. Stop if not.

1. **Add the tests** from _Addendum: Test files_: one run test, three diagnostics tests and fourteen error tests. Check: `make test` reports the new ones as `FAIL`, except `errors/destructure_in_for` and `errors/destructure_file_scope`, which already pass through the sibling's error.

2. **Semantic types** (`src/sema/types.h`, `src/sema/types.cpp`): add `SemKind::Results`, `SemType::elements`, `SemType::c_spelling`, `TagInfo::typedef_name`, `ResultStruct`, the four `TypeTable` methods with their members, `tag_c_name` and `result_struct_tag`, all as in _Public API_ and _Internal Structure_. Change `with_quals`. Add the `Results` cases to `describe_type`, `same_type` and `trait_types_match`. Check: `make` builds (`-Werror=switch-enum` catches a missed case).

3. **Return type lists end to end.**
   1. `src/parse/ast.h`: add `TypeKind::ResultList`, `Type::results` and `Type::results_tag`.
   2. `src/parse/parser_internal.h`: add `ResultListShape`, the `ahead` parameter of `at_declaration_start`, `result_list_shape`, `parse_result_list` and `check_result_list_declarator`.
   3. `src/parse/parser.cpp`: `result_list_shape`; the `ahead` parameter and the `(` check in `at_declaration_start`.
   4. `src/parse/parse_decl.cpp`: `RESULT_LIST_PLACEMENT`, the new branch in `parse_decl_specifiers`, `parse_result_list`, `check_result_list_declarator` and its call in `parse_init_declarator`.
   5. `src/sema/resolve.cpp`: the `ResultList` case of `resolve_base`.
   6. `src/sema/check_internal.h`: `typedef_type`, `check_result_list`; create `src/sema/check_results.cpp` with `check_result_list` and the anonymous-namespace helpers it uses (`base_loc`, `unsupported_element`, `tag_element_problem`, `function_element_problem`, `nameable_problem`, `element_problem`); `comma_operands`, `is_discard` and `counted` come in step 4, so no helper is unused.
   7. `src/sema/check_type.cpp`: the `lower_type` and `lower_base` cases, the `lower_named` changes, `typedef_type`.
   8. `src/sema/check.cpp`: the `ResultList` case of `check_base_exprs`.
   9. `src/backend/c_printer.h`, `src/backend/c_printer.cpp`: the `base_type_text` and `declarator_text` cases, `tag_spelling`, `with_declarator`, `sem_params_text`, `sem_type_text`, `result_struct_text`, `result_field_name`, `results_temp_name`.
   10. `src/backend/emit_c.cpp`: the `collect_type_deps` case and the result-struct loop in `emit_types_header`.

   Check: `make` builds; the six `errors/results_*` tests, `errors/trait_results_signature` and `diagnostics/results_types` pass.

4. **Multi-value calls, `return` and destructuring assignments.**
   1. `src/parse/ast.h`: add `Stmt::results_tag`, `results_parts`, `results_source`.
   2. `src/sema/check_internal.h`: `strip_parens`, `CallSite`, `call_site`, `quoted_call`, the remaining `Checker` declarations of _Public API_ except `check_destructuring_declaration`, and the two fields.
   3. `src/sema/check.cpp`: `check_definitions`, `check_stmt`, `check_stmt_exprs`, `check_discarded`, `report_destructuring_in_for`, `call_site`, `quoted_call`, and the `warn_unused_result` and `called_function` changes.
   4. `src/sema/check_expr.cpp`: the gate in `check_expr`, and `cast_type`.
   5. `src/sema/check_results.cpp`: `comma_operands`, `is_discard`, `counted`, `check_results_operand`, `report_misplaced_results`, `current_results`, `check_return`, `check_forwarded_return`, `check_destructuring_assignment`.
   6. `src/backend/c_statements.cpp`: `destructuring_assignment_text`, `return_text` and the two `emit_simple` cases.

   Check: `make` builds; `make test` shows no regressions in existing tests (the must-use diagnostics still match exactly). `diagnostics/results_must_use`, `diagnostics/results_uses` and `run/multiple_returns` still fail: each uses a destructuring declaration, which step 5 adds.

5. **Destructuring declarations.**
   1. `src/parse/ast.h`: add `GroupKind::Destructure`, `DestructureName`, `DeclGroup::destructured`, `source` and `results_tag`.
   2. `src/parse/parser_internal.h`: `at_destructured_name_start`, `at_leading_discards`, the new return type of `parse_one_declarator`, `parse_destructuring`, `parse_destructured_name`, `check_destructured_name`.
   3. `src/parse/parser.cpp`: `at_destructured_name_start`, `at_leading_discards`.
   4. `src/parse/parse_decl.cpp`: the new `parse_one_declarator`, its call in `parse_declaration`, and the three destructuring functions.
   5. `src/parse/parse_stmt.cpp`: the `at_leading_discards` branch in `parse_block_item`.
   6. `src/sema/resolve.cpp`: the `Destructure` branch of `resolve_group` and `resolve_destructuring`.
   7. `src/sema/check_internal.h`, `src/sema/check_results.cpp`, `src/sema/check.cpp`: `check_destructuring_declaration` and its branch in `check_group`.
   8. `src/backend/c_printer.cpp`: `destructuring_declaration_text` and its branch in `group_text`.

   Check: `make && make test` reports `129 passed, 0 failed`.

6. **Spec** (`docs/spec.md`), using _Addendum: Spec text_:
   1. Section 1: replace the first sentence.
   2. Section 3.6: add the table row and the paragraph and table after the existing paragraphs.
   3. Replace the whole of section 6 with the new section 6.
   4. Section 7.3 (the sibling's "One declarator per declaration"): add the destructuring bullet after the bullet about the `for` loop.
   5. Section 7.4 Lowering: add the three bullets after the bullet about promoted members.
   6. Section 8: add the three entries after "Pointer composition".

   Check: `grep -n '^### 6\.' docs/spec.md` lists 6.1 to 6.4; `grep -c 'cove__tup__2__int__S11main__Error' docs/spec.md` is at least 2.

7. **Tour** (`docs/tour.md`), using _Addendum: Tour text_: line 5, the status note at line 7, the new section 7 between "## 6. Return values must be used" and "## 7. Working with C", the renumbering of sections 7 to 9 to 8 to 10, and the cheat-sheet row. Check: `grep -n '^## ' docs/tour.md` lists 1 to 10 in order; the tour's `parse_digit` matches `tests/run/multiple_returns/main.cove`.

8. **README.md**: in the first line, change `struct composition, and must-use return values` to `struct composition, multiple return values, and must-use return values`; in the status line, change `struct composition and the C23 core` to `struct composition, multiple return values and the C23 core`.

9. **CLAUDE.md**, using _Addendum: CLAUDE.md text_.

10. **Final check:** `make && make test` reports `129 passed, 0 failed`; run the manual checks in _Verification_.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Create | `src/sema/check_results.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Create | `tests/run/multiple_returns/main.cove`, `shapes.cove`, `expected.txt` |
| Create | `tests/diagnostics/results_must_use/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/results_types/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/results_uses/main.cove`, `expected.txt` |
| Create | `tests/errors/results_single_type/main.cove`, `expect` |
| Create | `tests/errors/results_not_function/main.cove`, `expect` |
| Create | `tests/errors/results_member/main.cove`, `expect` |
| Create | `tests/errors/results_function_pointer/main.cove`, `expect` |
| Create | `tests/errors/results_typedef/main.cove`, `expect` |
| Create | `tests/errors/results_defines_type/main.cove`, `expect` |
| Create | `tests/errors/destructure_needs_type/main.cove`, `expect` |
| Create | `tests/errors/destructure_needs_value/main.cove`, `expect` |
| Create | `tests/errors/destructure_initializer/main.cove`, `expect` |
| Create | `tests/errors/destructure_storage/main.cove`, `expect` |
| Create | `tests/errors/destructure_function/main.cove`, `expect` |
| Create | `tests/errors/destructure_in_for/main.cove`, `expect` |
| Create | `tests/errors/destructure_file_scope/main.cove`, `expect` |
| Create | `tests/errors/trait_results_signature/main.cove`, `expect` |

---

## Expected Behaviour

Accepted, all in `run/multiple_returns` (program output in its `expected.txt`):

| Source | Behaviour |
|---|---|
| `(int, bool) parse_digit(char c)` with `return 0, false;` and `return c - '0', true;` | returns both values |
| `(int, Error) parse_again(char c) { return parse_code(c); }` | forwards the call |
| `static (size_t, const char *) measure(const char *s)` | a C type name and a qualified pointer as elements, with `static` |
| `[[discardable]] (int, int) swap(...)` and `swap(a, b);` | no warning |
| `(Point, float) halve(Point p)`, `Point` an anonymous typedef'd struct | accepted; `Point p, float k = halve(...)` |
| `(int, int) in_order() { return next(), next(); }` | `1 2`: values evaluated left to right |
| `int comma_last(int a, int b) { return a++, a + b; }` | C's comma operator: `comma_last(8, 9)` is 18 |
| `int d, bool ok = parse_digit('7');` then `d, ok = parse_digit('x');` | declares, then assigns |
| `int e, _ = parse_digit('3');`, `_, Error late = parse_code('q');` | `_` discards, also first |
| `(void)parse_digit('4');`, `_, _ = parse_digit('2');` | discards with no warning |
| `size_t len, const char *text = measure("cove");` | full declarators as names |
| `auto x, auto y = swap(5, 6);` | inferred `int`s |
| `q++, r = 7;` | C's comma expression, unchanged |
| `static (Rect, bool) make(...)` in `impl Rect`; `(float, float) size()` and `static (Self, bool) unit()` in a trait and its impl | conformance passes; `unit` forwards `Rect::make(1, 1)` |
| `rect.size()`, `rect.area_and_corners()`, `Rect::make(2, 3)`, `Rect::unit()` | method, static and trait calls destructure |
| `int rows, int cols = shapes::grid(7);` | `(int, int)` from another module: the same struct as `swap`'s |

Warnings, `diagnostics/results_must_use`:

| Source | Warning |
|---|---|
| `pair();` at 6:5, `(pair());` at 7:6 | `result of 'pair()' is unused; cast it to (void) to discard it (spec 6)` |
| `for (pair(); a < 0; pair())` at 12:10 and 12:25 | the same, twice |
| `(void)pair();`, `_, _ = pair();`, `int a, _ = pair();`, `loose();` (`[[discardable]]`) | none |

Element errors, `diagnostics/results_types`: `void`, `int[2]`, undefined `Fwd`, `typeof(getchar())`, `_BitInt(8)`, block-scope `struct Local`, block-scope anonymous typedef `Inner`, each with the message in _Element rules_. `(Fwd *, Point, const int)` and block-scope `(int, int) h(void);` are accepted.

Use errors, `diagnostics/results_uses`:

| Source | Error |
|---|---|
| `int single() { return pair(); }` | misplaced call |
| `return;`, `return 1;`, `return 1, 2, 3;` in a `(int, int)` function | `'bad_returns' returns 2 values, but this 'return' gives none` / `1` / `3` |
| `return other();` with `other` returning `(long, int)` | the forwarding error |
| `int x = pair();`, `take(pair());`, `x = pair() + 1;` | misplaced call |
| `int a, int b, int c = pair();` | `'pair()' returns 2 values, but 3 names are declared (spec 6.3)` |
| `a, b, c = pair();`, `x = pair();` | `... but 3 targets are given`, `... but 1 target is given` |
| `int d, int e = single();` | `a destructuring declaration needs a call that returns several values, but this has type 'int' (spec 6.3)` |
| `for (a, b = pair(); a < b; a++)` | `a destructuring assignment is a statement of its own; it cannot be the first clause of a 'for' (spec 6.3)` |

Parse errors (fatal), one test each:

| Source | Error | Test |
|---|---|---|
| `(int) f() { return 1; }` | single type | `errors/results_single_type` |
| `(int, int) x;` | only the return type of a function | `errors/results_not_function` |
| `struct S { (int, int) f; }` | only the return type of a function | `errors/results_member` |
| `(int, int) (*fp)(void);` | pointer to such a function | `errors/results_function_pointer` |
| `typedef (int, int) Pair(void);` | typedef | `errors/results_typedef` |
| `(struct { int a; }, int) f(void);` | cannot define a type | `errors/results_defines_type` |
| `int a, int b, c = three();` | each name needs its own type | `errors/destructure_needs_type` |
| `int a, int b;` in a block | ends with `=` | `errors/destructure_needs_value` |
| `int a = 1, int b = pair();` | only the last name is followed by `=` | `errors/destructure_initializer` |
| `static int a, int b = pair();` | storage class | `errors/destructure_storage` |
| `int f(void), int b = pair();` | declares variables, not functions | `errors/destructure_function` |
| `for (int i, int n = pair(); …)` | `… (spec 7.3); declare the other names before the loop` (the sibling's error) | `errors/destructure_in_for` |
| `int a, int b = pair();` at file scope | `… (spec 7.3); declare each name in a separate declaration` | `errors/destructure_file_scope` |
| trait `(int, Self) split();`, impl `(int, int) split()` | `'split' does not match trait 'Split': the trait declares '(int, Self) (Self *)', this impl defines '(int, int) (struct P *)' (spec 3.3)` | `errors/trait_results_signature` |

Unchanged (existing tests): `int a, b;` and `int a = 1, b = 2;` in a block keep the sibling's message and location; `(void)x;`, `(int)x` and compound literals at block scope stay expressions; every existing must-use expectation stays byte for byte.

Manual (the harness checks program output, not generated C): the emitted `cove_types.h` and `main.c` of `run/multiple_returns`, listed in _Verification_.

---

## Verification

- `make` builds `build/debug_checked/cove` with clang-tidy as the error gate.
- `make test` reports `129 passed, 0 failed`.
- `grep -rn 'SemKind::Results' src | wc -l` is at least 10, and `grep -rn 'reject_declarator_list(' src/parse/parse_decl.cpp` shows the call inside `parse_one_declarator` guarded by the `DeclContext::Block` test.
- Generated C: `build/debug_checked/cove emit tests/run/multiple_returns/main.cove -d /tmp/mrv`, then:
  - `grep '^struct cove__tup' /tmp/mrv/cove_types.h` lists exactly these, in some order: `struct cove__tup__2__int__bool { int _0; bool _1; };`, `struct cove__tup__2__int__S11main__Error { int _0; struct main__Error _1; };`, `struct cove__tup__2__T6size_t__PKchar { size_t _0; const char *_1; };`, `struct cove__tup__2__int__int { int _0; int _1; };`, `struct cove__tup__2__N11main__Point__float { main__Point _0; float _1; };`, `struct cove__tup__2__S12shapes__Rect__bool { struct shapes__Rect _0; bool _1; };`, `struct cove__tup__2__float__float { float _0; float _1; };`, `struct cove__tup__2__float__int { float _0; int _1; };`. No line mentions `Self`.
  - Each result struct line in `cove_types.h` comes after every struct, enum and typedef definition, and is preceded by a `#line` naming the `.cove` file that first wrote the list.
  - `grep -n 'cove__r' /tmp/mrv/main.c` shows one-line lowerings matching the _Lowering_ table: a declaration with `= cove__rL_C._0;`, an assignment block `{ struct … }`, and `return cove__rL_C; }`.
  - `grep -n '(void)main__parse_digit' /tmp/mrv/main.c` shows two lines: `(void)parse_digit('4')` and the all-`_` assignment.

---

## Documentation Impact

- `docs/spec.md`: section 1's list of additions, 3.6's tag encoding, the new section 6 (6.1 to 6.4), a bullet in 7.3, three bullets in 7.4, three entries in section 8 (step 6; text in the addendum).
- `docs/tour.md`: a new section 7, renumbered sections 8 to 10, the intro and status note, and a cheat-sheet row (step 7). The tour's `parse_digit` example is copied verbatim in `tests/run/multiple_returns/main.cove`, so it compiles as a test.
- `README.md`: two phrases (step 8).
- `CLAUDE.md`: the feature list, architecture items 2, 4 and 5, the known gaps, and a "Decisions already made" bullet replacing the sibling's forward reference (step 9).
- `NOTES.md` in the main tree is the user's untracked file and is not edited.

---

## Potential Challenges

- **`-Werror=switch-enum`:** every switch over `SemKind` or `TypeKind` must name the new enumerator. Steps 2 and 3 add each enumerator together with all of its switch cases, so the build stays green.
- **Memoized types and the site:** `check_expr` memoizes in `Expr::sem`, so a multi-value call must be checked first through `check_results_operand`, before any generic `check_expr` reaches it. `check_return` and `check_destructuring_assignment` do this; do not reorder them after a generic check.
- **Pass 1 has no oracle:** at file scope `(Error, int)` may name a type declared further down, so `parse_decl_specifiers` passes its `force_type_name` (true there) to `result_list_shape`, and elements parse with `parse_type_name(true)`.
- **`-Werror=shadow`:** names such as `results`, `source` or `name` must not shadow a member of the enclosing class; the Checker and Parser have none of these as members.
- **Diagnostics columns:** the expected files pin exact columns; keep the test sources byte for byte, including the four-space indents.
- **C23 `auto`:** the run test's `auto x, auto y` needs a C compiler with C23 type inference, as the toolchain (gcc 13.3) has; the existing `TypeKind::Inferred` support already relies on it.
- **Line numbers after the sibling plan:** `parse_decl.cpp` shifts by the sibling's edit; find `parse_one_declarator`, `parse_init_declarator` and `parse_decl_specifiers` by name.

---

## Critical Files

- [plans/no-declaration-lists.md](no-declaration-lists.md) — the sibling plan: `parse_one_declarator`, `reject_declarator_list`, `DeclContext::ForInit`, spec 7.3 and 7.4.
- [src/parse/parse_decl.cpp:581](src/parse/parse_decl.cpp#L581) — `parse_decl_specifiers`, where the list is parsed; [src/parse/parse_decl.cpp:384](src/parse/parse_decl.cpp#L384) — `parse_init_declarator`.
- [src/parse/parser.cpp:306](src/parse/parser.cpp#L306) — `at_compound_literal_shape` and `at_declaration_start`, the lookahead precedents.
- [src/parse/ast.h:273](src/parse/ast.h#L273) — `GroupKind` and `DeclGroup`, the precedent for non-declaration groups.
- [src/sema/types.h:16](src/sema/types.h#L16) and [src/sema/types.cpp:401](src/sema/types.cpp#L401) — `SemKind`, `TypeTable::c_tag` and `TypeTable::trait_self`.
- [src/sema/check.cpp:157](src/sema/check.cpp#L157) — `check_stmt`, `warn_if_discarded`, `warn_unused_result`.
- [src/sema/check_expr.cpp:33](src/sema/check_expr.cpp#L33) — `check_expr`, `call_type`, `function_result`, `cast_type`.
- [src/sema/check_impl.cpp:197](src/sema/check_impl.cpp#L197) — `method_call_type`, the precedent for the checker recording a lowering decision.
- [src/sema/check_type.cpp:40](src/sema/check_type.cpp#L40) — `lower_base` and `lower_named`.
- [src/backend/c_printer.cpp:133](src/backend/c_printer.cpp#L133) — `receiver_text` and `member_text`, the precedent for synthesized C.
- [src/backend/emit_c.cpp:100](src/backend/emit_c.cpp#L100) — `TypeOrder` and `emit_types_header`.
- [tests/run.sh](tests/run.sh) — how `run/`, `errors/` and `diagnostics/` tests are judged.

---

## Non-Goals

- **First-class tuples:** no tuple values, variables, fields (`f()._0`), comparisons, or spreading `f()` into the arguments of `g`.
- **Destructuring at file scope, in a struct, or in a `for` clause:** these keep the sibling's declaration-list error, and a destructuring assignment in a `for` clause is an error.
- **A declarator or typedef for pointers to multi-return functions,** and must-use through pointers: proposed in spec section 8.
- **`_BitInt(N)`, `nullptr_t` and pointer-to-array elements:** the semantic types do not record `_BitInt` widths or array lengths; proposed in spec section 8.
- **Checking `[[export]]` struct names against result struct tags:** proposed in spec section 8.
- **Frontend checks that destructuring targets are modifiable lvalues and that values convert to their element types:** the C compiler reports these at the statement's `#line`, as it does for ordinary assignments today.
- **Block-scope declarations of Cove functions** keep their source name in C, so calling one does not link. This already holds for every function and is not changed; no test calls one.
- **Renumbering `(spec 6)` in existing must-use messages** and rewriting plans in `plans/implemented/`.
- **Editing `NOTES.md`.**

---

## Open Questions

The plan implements each recommendation below. Confirm or change them with the user before `/implement`, and record the answers here.

1. **Trait signatures and methods.** Recommendation: return type lists are allowed in traits and impls; conformance compares the lists element by element with `Self` mapped to the implementing struct and unknown matching anything; `x.m()`, `T::f()` and `Tr::m(p)` follow the same positions as plain calls.
2. **Function pointers.** Recommendation: no declarator (`(int, Error) (*fp)(void)`) and no typedef in v0, both errors; pointers made with `auto` or `typeof` work and are not must-use. Proposed spec 8 entry "Pointers to multi-return functions".
3. **C typedefs and unknown types as elements.** Recommendation: allowed by spelling (`size_t`, `FILE *`); they are visible because `cove_types.h` includes every C header before any definition, as for struct members today; a macro used as a type fails from `cove_types.h` like a struct member; different spellings of one C type are different lists, so forwarding between them is an error. A type with no spelling (`typeof` of a C call) is rejected.
4. **Tag mangling.** Recommendation: `cove__tup__<n>__<code>…` with the length-prefixed codes of spec 3.6 (pointers `P`, qualifiers `KVRA`, function pointers `F…X`, Cove and C tags `S`/`U`/`E` with their C names, module-qualified names through their mangled C name, anonymous typedef'd structs `N`, C names `T`). It is injective, and the digit segment keeps it from equalling any mangled Cove name; `[[export]]` names are not checked. Arrays, pointers to arrays and `_BitInt` have no code. Proposed spec 8 entry "Result struct tags".
5. **Single-element lists.** Recommendation: `(int) f()` is an error wherever a declaration is expected, since at block scope it already parses as a cast.
6. **Every value to `_`.** Recommendation: `_, _ = f();` counts as an explicit discard and does not warn, like `(void)f();`.
7. **A bare call statement `f();`.** Recommendation: it is a discarded result under must-use (warns unless `[[discardable]]`), as are the first and third `for` clauses, rather than an error, so `[[discardable]]` keeps a meaning for multi-return functions.
8. **Evaluation order of `return a, b;`.** Recommendation: left to right, by filling a temporary field by field, to match the destructuring assignment and the comma's look; a compound literal would leave the order unspecified.
9. **Element types v0 rejects.** Recommendation: `void`, arrays, functions, undefined Cove structs, block-scope types, anonymous structs without a file-scope typedef, `_BitInt(N)`, `nullptr_t` and pointers to arrays. Proposed spec 8 entry "More return type list elements".
10. **`_`.** Recommendation: special only as an element of a destructuring statement, in any position including first (`_, Error e = f();`), and an ordinary identifier everywhere else.
11. **`auto` names.** Recommendation: `auto x, auto y = f();` takes each element's type; no other storage class is allowed on a name.

---

## Addendum: Spec text

### Section 1, first sentence

```
Cove is C23 plus six additions: file-level modules, impl blocks and traits that attach functions to struct types, automatic pointer dereferencing on member access, struct composition with member promotion, must-use return values by default, and functions that return several values.
```

### Section 3.6

New last row of the symbol table:

```
| A list of return types `(T1, …, Tn)` (6.2) | The struct tag `cove__tup__<n>__<T1>__…__<Tn>`, each element encoded as below |
```

After the existing paragraphs of 3.6:

````
In a result struct tag, each element is written as a code for its type, after typedefs are resolved and without its top-level qualifiers:

| Type | Code | Example |
| --- | --- | --- |
| Builtin | A word: `void` (inside function types), `bool`, `char`, `schar`, `uchar`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`, `llong`, `ullong`, `float`, `double`, `ldouble`, `cfloat`, `cdouble`, `cldouble`, `dec32`, `dec64`, `dec128` | `int` |
| Struct, union or enum | `S`, `U` or `E`, then the length and the C name of its tag | `S11main__Error` |
| Anonymous struct, union or enum named by a file-scope typedef | `N`, then the length and the C name of the typedef | `N11main__Point` |
| Type name from C the compiler cannot see | `T`, then the length and the name | `T6size_t` |
| Pointer | `P` before the code of the pointee | `PKchar` for `const char *` |
| Qualifiers | `K` (`const`), `V` (`volatile`), `R` (`restrict`), `A` (`_Atomic`), in that order, before the qualified type | |
| Function | `F`, the result, `_` before each parameter, `_Z` for `...`, then `X` | `PFvoid_intX` for `void (*)(int)` |

So `(int, Error)` in module `main` has the tag `cove__tup__2__int__S11main__Error`, and `(size_t, const char *)` has `cove__tup__2__T6size_t__PKchar`. The length prefixes make every tag read back one way, and the element count, which starts with a digit, keeps a tag from matching any mangled Cove name. `[[export]]` names are not checked against these tags (section 8).
````

### Section 6, replacing the whole section

````
## 6. Return values

Results of Cove functions are must-use (6.1), and a function can return several values (6.2 to 6.4).

### 6.1 Must-use results

<the existing text of section 6, from "Every Cove function with a non-void return type" through the last bullet, unchanged>
- A function that returns several values (6.2) is must-use as a whole: `f();` warns, while `(void)f();` and destructuring every value into `_` (6.3) discard the result.

### 6.2 Multiple return values

A function returns several values when its return type is a parenthesized list of two or more types:

```
(int, Error) parse(const char *s);

impl Reader {
    (size_t, Error) read(char *buf, size_t n) { ... }
}

trait Source {
    (size_t, Error) read(char *buf, size_t n);
}
```

- The list stands where a return type goes, after any storage class, `inline` or attributes: `static (int, int) minmax(const int *v, size_t n)`. It is allowed at file scope, in impl blocks and traits, and in block-scope function declarations.
- It can only be a function's own return type. Variables, struct members, parameters, typedefs and pointers to such functions cannot be declared with it (6.4).
- The list holds at least two types. `(int) f()` is an error where a declaration is expected; write `int f()`. In a statement, `(int) f()` is a cast, as in C.
- Each element is a type name. It may not be `void`, an array, a function, a struct or union without a definition, or a type declared in a block, and it may not define a type. An anonymous struct is allowed through the file-scope typedef that names it. `_BitInt(N)`, `nullptr_t` and pointers to arrays are not allowed in v0 (section 8).
- Qualifiers at the top of an element are ignored, as C ignores them on a return type: `(const int, Error)` is `(int, Error)`.
- Two lists are the same type when their elements are the same types after typedefs are resolved. A type name from C counts as itself, so `(size_t, int)` and `(unsigned long, int)` are different lists.

In such a function, `return` takes one value per type, separated by commas:

```
(int, Error) parse(const char *s) {
    if (s == nullptr) {
        return 0, (Error){ EINVAL };
    }

    return atoi(s), (Error){ 0 };
}
```

- There must be exactly one value per type. The values are evaluated left to right.
- The comma is reinterpreted only here. In a function with one return type, `return a, b;` is C's comma operator, and a parenthesized `(a, b)` is always one value.
- `return g();` passes on a call that returns the same list of types.

### 6.3 Destructuring

A statement takes the values of a call apart:

```
int n, Error err = parse("42");   // declares n and err
n, err = parse("7");              // assigns existing lvalues
int m, _ = parse("9");            // _ discards a value
(void)parse("x");                 // discards the whole result
```

- **Declaration:** one name per value, each with its own type, then `=` and the call. Each name is a full declarator, such as `const char *text`, and `auto` takes the value's type. The call is evaluated first; then the names come into scope and are initialized left to right. Only `auto` is allowed as a storage class, only the last name is followed by `=`, and a name may not be a function or define a type.
- A destructuring declaration is a statement. At file scope, in a struct and in the first clause of a `for`, a `,` after a declarator is the error of 7.3.
- **Assignment:** `a, b = f();`, where `f()` returns several values, assigns each value to an existing lvalue. The call is evaluated first, then the targets are assigned left to right. When the right side is not a call that returns several values, the statement is C's comma expression, unchanged. A destructuring assignment cannot be the first clause of a `for`.
- `_` in place of a name or target discards that value, in any position: `_, Error err = parse(s);`. It is special only as an element of a destructuring statement; elsewhere `_` is an ordinary identifier.
- There must be exactly one name or target per value.
- Every form in 6.2 and 6.3 involves a function that returns several values, which C cannot declare, so no C program changes meaning.

### 6.4 Using a call that returns several values

Such a call has no single value. It may appear only:

1. as the value of a destructuring declaration or assignment (6.3);
2. as the value of `return` in a function with the same return types (6.2);
3. where its result is thrown away as a whole: cast to `void`, as an expression statement, or as the first or third clause of a `for`, where 6.1 applies.

Anywhere else, as in `int n = f();`, `g(f())` or `f() + 1`, it is an error. Parentheses around the call make no difference.

- Methods and static functions of impls may return several values, and calls through `x.m()`, `T::f()` and `Tr::m(p)` follow the same rules. A trait impl's function matches the trait's declaration element by element, with `Self` as the implementing struct (3.3).
- v0 has no declarator for a pointer to such a function: `(int, Error) (*fp)(void)` and `typedef (int, Error) F(void);` are errors (section 8). A pointer made with `auto` or `typeof`, as in `auto fp = parse;`, can be called, and its calls follow these rules, but they are not must-use (6.1).
````

### Section 7.3, new bullet after the `for` bullet

```
- A destructuring declaration (6.3), `int n, Error err = f();`, is not a declaration list: each name has its own type, and the declaration needs a call that returns several values.
```

### Section 7.4, new bullets after the promoted-member bullet

```
- A list of return types lowers to a struct with one field per value, `_0`, `_1`, …, defined once in the shared types header after every other type definition, under the tag of 3.6: `(int, Error)` becomes `struct cove__tup__2__int__S11main__Error { int _0; struct main__Error _1; };`, and the function returns that struct. C code that calls the function gets the struct.
- `return a, b;` assigns the values to a temporary of the struct, left to right, and returns it; `return g();` is unchanged.
- A destructuring declaration stores the call in a temporary and declares each name from its field: `int n, Error err = parse(s);` becomes `struct cove__tup__2__int__S11main__Error cove__r3_5 = main__parse(s); int n = cove__r3_5._0; struct main__Error err = cove__r3_5._1;`, where the temporary is named after the statement's line and column. A destructuring assignment does the same inside braces, assigning instead of declaring; when every target is `_`, it is `(void)f();`.
```

### Section 8, new entries after "Pointer composition"

```
- [ ] **Pointers to multi-return functions:** a declarator for a pointer to a function that returns several values, such as `(int, Error) (*fp)(void)`, typedefs of such function types, and must-use through the pointer (6.4).
- [ ] **More return type list elements:** `_BitInt(N)`, `nullptr_t` and pointers to arrays, which need the compiler to track `_BitInt` widths and array lengths (6.2).
- [ ] **Result struct tags:** the encoding in 3.6 is provisional. Tags grow long, and an `[[export]]` struct name could still collide with one.
```

---

## Addendum: Tour text

Line 5: change `struct composition, and must-use return values` to `struct composition, multiple return values, and must-use return values`.

Line 7, the status note: change `must-use warnings (section 6) and working with C (section 7) work today, and the program in section 8 compiles and runs` to `must-use warnings (section 6), multiple return values (section 7) and working with C (section 8) work today, and the program in section 9 compiles and runs`.

Renumber `## 7. Working with C` to `## 8.`, `## 8. Putting it together` to `## 9.`, `## 9. Cheat sheet` to `## 10.`, and insert before "Working with C":

````
## 7. Multiple return values

A function can return several values. List the types in parentheses where the return type goes, and return one value per type:

```
(int, bool) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, false;
    }

    return c - '0', true;
}
```

Take the result apart with one name per value, each with its own type:

```
int d, bool ok = parse_digit('7');     // d = 7, ok = true
d, ok = parse_digit('x');              // d = 0, ok = false
int e, _ = parse_digit('3');           // e = 3; _ drops a value
(void)parse_digit('4');                // drops both
```

- **A multi-value call is not a value.** `int x = parse_digit('7');` or `printf("%d", parse_digit('7'))` is an error: destructure it first. A function with the same return types can pass a call straight on with `return parse_digit(c);`.
- **The comma means "several values" only in these places:** in `return a, b;` of such a function, and before `=` when the right side returns several values. Everywhere else it is C's comma operator.
- **Results are still must-use** (section 6): `parse_digit('7');` on its own warns.
- **Methods and traits work too:** with `(float, float) size()` in an impl, write `float w, float h = r.size();`.

Under the hood, each distinct list of types becomes one C struct with fields `_0`, `_1` and so on, and destructuring reads the fields of a temporary. C code that calls such a function gets the struct back.
````

Cheat sheet, new last row:

```
| `int parse(const char *s, Error *err);` | `(int, Error) parse(const char *s);` |
```

---

## Addendum: CLAUDE.md text

- First line: change `struct composition with member promotion, and must-use return values` to `struct composition with member promotion, multiple return values, and must-use return values`.
- Architecture item 2 (Parser): replace the sibling's sentence `A declaration has at most one declarator: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3).` with:

  ```
  A declaration has at most one declarator: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3), except in a block, where a `,` before another typed name or `_` starts a destructuring declaration, a `GroupKind::Destructure` group (spec 6.3). A return type list `(int, Error)` is a base type, `TypeKind::ResultList`; at block scope `at_declaration_start` recognizes it by a `,` directly inside the parentheses (spec 6.2).
  ```

- Architecture item 4 (Type checker): append:

  ```
  A call returning several values has a `SemKind::Results` type; `check_expr` rejects it except at the site `check_results_operand` allows (spec 6.4). `check_return` and `check_destructuring_assignment` (`src/sema/check_results.cpp`) recognize `return a, b;` and `a, b = f();` and record them on the `Stmt` (`results_tag`, `results_parts`, `results_source`), and `check_result_list` computes each list's struct tag (spec 3.6) and registers it in `TypeTable::result_structs()`.
  ```

- Architecture item 5 (Backend v0): append:

  ```
  Each distinct list of return types becomes a struct `cove__tup__…` with fields `_0`, `_1`, …, defined at the end of `cove_types.h` from its semantic types (`sem_type_text`); destructuring and `return a, b;` lower to a temporary named after the statement's location (spec 7.4).
  ```

- Known gaps: append:

  ```
  A return type list cannot hold `_BitInt(N)`, `nullptr_t` or a pointer to an array, there is no declarator or typedef for a pointer to a function returning several values, and a list element whose type is a macro fails to compile from `cove_types.h`, like a struct member: scaffold choices the spec lists in section 8.
  ```

- Decisions already made: replace the sibling's last sentence `The `,` after a declarator is kept free for destructuring multiple return values (`int n, Error e = f();`), planned separately.` with `The `,` after a block-scope declarator starts a destructuring declaration instead (spec 6.3).`, and add after that bullet:

  ```
  - Multiple return values, not tuples: `(int, Error) f()` returns several values, `return a, b;` and `return g();` produce them, and only `int n, Error e = f();`, `n, e = f();` (with `_` discarding) and `(void)f();` consume them (spec 6.2-6.4). Each distinct list lowers to one struct whose tag encodes the element types (spec 3.6), so every module names the same C type.
  ```

---

## Addendum: Test files

Every file ends in a newline. Keep the indentation exactly as shown: diagnostics expectations pin columns.

### `tests/run/multiple_returns/shapes.cove`

```
// Multiple return values in impl blocks and traits (spec 6.2, 6.4), called from main.cove.

struct Rect { float w; float h; }

trait Sized {
    (float, float) size();
    static (Self, bool) unit();
}

impl Rect {
    static (Rect, bool) make(float w, float h) {
        if (w < 0 || h < 0) {
            return (Rect){ 0, 0 }, false;
        }

        return (Rect){ w, h }, true;
    }

    (float, int) area_and_corners() { return self.w * self.h, 4; }
}

impl Sized for Rect {
    (float, float) size() { return self.w, self.h; }
    static (Self, bool) unit() { return Rect::make(1, 1); }
}

(int, int) grid(int cells) { return cells / 3, cells % 3; }
```

### `tests/run/multiple_returns/main.cove`

```
// Multiple return values (spec 6.2-6.4): returning, forwarding and destructuring, across two modules.
import shapes { Rect, Sized };
import c "stdio.h";
import c "stddef.h";

struct Error { int code; }

typedef struct { int x; int y; } Point;

// The example from tour section 7.
(int, bool) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, false;
    }

    return c - '0', true;
}

(int, Error) parse_code(char c) {
    int digit, bool ok = parse_digit(c);

    return digit, (Error){ ok ? 0 : 1 };
}

(int, Error) parse_again(char c) { return parse_code(c); }

static (size_t, const char *) measure(const char *s) {
    size_t n = 0;

    while (s[n] != '\0') {
        n++;
    }

    return n, s;
}

[[discardable]] (int, int) swap(int a, int b) { return b, a; }

(Point, float) halve(Point p) { return (Point){ p.x / 2, p.y / 2 }, 0.5f; }

int counter = 0;

int next() { return ++counter; }

(int, int) in_order() { return next(), next(); }

int comma_last(int a, int b) { return a++, a + b; }

int main() {
    int d, bool ok = parse_digit('7');
    d, ok = parse_digit('x');
    int e, _ = parse_digit('3');
    (void)parse_digit('4');
    printf("%d %d %d\n", d, ok, e);

    int n, Error err = parse_code('7');
    printf("%d %d\n", n, err.code);
    n, err = parse_again('x');
    printf("%d %d\n", n, err.code);
    _, Error late = parse_code('q');
    printf("%d\n", late.code);

    size_t len, const char *text = measure("cove");
    printf("%zu %s\n", len, text);

    int a = 1;
    int b = 2;
    a, b = swap(a, b);
    swap(a, b);
    _, _ = parse_digit('2');
    auto x, auto y = swap(5, 6);
    printf("%d %d %d %d\n", a, b, x, y);

    Point p, float k = halve((Point){ 8, 4 });
    printf("%d %d %.1f\n", p.x, p.y, k);

    int first, int second = in_order();
    printf("%d %d %d\n", first, second, comma_last(8, 9));

    int q = 0;
    int r = 0;
    q++, r = 7;
    printf("%d %d\n", q, r);

    Rect rect, bool made = Rect::make(2, 3);
    float w, float h = rect.size();
    float area, int corners = rect.area_and_corners();
    printf("%d %.1f %.1f %.1f %d\n", made, w, h, area, corners);

    Rect unit, bool unit_ok = Rect::unit();
    _, bool bad = Rect::make(-1, 1);
    printf("%.1f %d %d\n", unit.w, unit_ok, bad);

    int rows, int cols = shapes::grid(7);
    printf("%d %d\n", rows, cols);

    return 0;
}
```

### `tests/run/multiple_returns/expected.txt`

```
0 0 3
7 0
0 1
1
4 cove
2 1 6 5
4 2 0.5
1 2 18
1 7
1 2.0 3.0 6.0 4
1.0 1 0
2 1
```

### `tests/diagnostics/results_must_use/main.cove`

```
// Must-use (spec 6.1, 6.4): a call returning several values warns when its whole result is thrown away.
(int, int) pair() { return 1, 2; }
[[discardable]] (int, int) loose() { return 3, 4; }

int main() {
    pair();                             // warns
    (pair());                           // warns
    (void)pair();                       // explicit discard
    _, _ = pair();                      // explicit discard: every value to '_'
    int a, _ = pair();                  // used
    loose();                            // [[discardable]]
    for (pair(); a < 0; pair()) {       // warns twice
    }
    return a;
}
```

### `tests/diagnostics/results_must_use/expected.txt`

```
main.cove:6:5: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
main.cove:7:6: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
main.cove:12:10: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
main.cove:12:25: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
```

### `tests/diagnostics/results_types/main.cove`

```
// Return type lists (spec 6.2): which element types are rejected.
struct Fwd;
typedef struct { int x; } Point;

(void, int) a();
(int[2], int) b();
(Fwd, int) c();
(typeof(getchar()), int) d();
(_BitInt(8), int) e();
(Fwd *, Point, const int) ok();

int main() {
    struct Local { int v; };
    typedef struct { int z; } Inner;
    (struct Local, int) f(void);
    (Inner, int) g(void);
    (int, int) h(void);
    return 0;
}
```

### `tests/diagnostics/results_types/expected.txt`

```
main.cove:5:2: error: 'void' cannot be one of several return types (spec 6.2)
main.cove:6:2: error: an array cannot be one of several return types (spec 6.2)
main.cove:7:2: error: 'struct Fwd' has no definition, so it cannot be one of several return types (spec 6.2)
main.cove:8:2: error: the compiler cannot see this type, so it cannot appear in a return type list; write it with a type name (spec 6.2)
main.cove:9:2: error: '_BitInt' cannot appear in a return type list in v0 (spec 6.2)
main.cove:15:6: error: 'struct Local' is declared in a block, so it cannot appear in a return type list (spec 6.2)
main.cove:16:6: error: 'struct <anonymous>' can appear in a return type list only through a file-scope typedef (spec 6.2)
```

### `tests/diagnostics/results_uses/main.cove`

```
// Using calls that return several values (spec 6.2-6.4): where they may appear, value counts, and returns.
(int, int) pair() { return 1, 2; }
(long, int) other() { return 1, 2; }
void take(int v) { (void)v; }
int single() { return pair(); }

(int, int) bad_returns(int k) {
    if (k == 0) {
        return;
    }

    if (k == 1) {
        return 1;
    }

    if (k == 2) {
        return 1, 2, 3;
    }

    return other();
}

int main() {
    int x = pair();
    take(pair());
    x = pair() + 1;
    int a, int b, int c = pair();
    a, b, c = pair();
    x = pair();
    int d, int e = single();
    for (a, b = pair(); a < b; a++) {
    }
    return a + b + c + d + e + x;
}
```

### `tests/diagnostics/results_uses/expected.txt`

```
main.cove:5:23: error: 'pair()' returns several values, '(int, int)'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)
main.cove:9:9: error: 'bad_returns' returns 2 values, but this 'return' gives none (spec 6.2)
main.cove:13:9: error: 'bad_returns' returns 2 values, but this 'return' gives 1 (spec 6.2)
main.cove:17:9: error: 'bad_returns' returns 2 values, but this 'return' gives 3 (spec 6.2)
main.cove:20:5: error: 'return' forwards 'other()', which returns '(long, int)', but 'bad_returns' returns '(int, int)' (spec 6.2)
main.cove:24:13: error: 'pair()' returns several values, '(int, int)'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)
main.cove:25:10: error: 'pair()' returns several values, '(int, int)'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)
main.cove:26:9: error: 'pair()' returns several values, '(int, int)'; destructure it, return it from a function with the same return types, or discard it with '(void)' (spec 6.4)
main.cove:27:27: error: 'pair()' returns 2 values, but 3 names are declared (spec 6.3)
main.cove:28:15: error: 'pair()' returns 2 values, but 3 targets are given (spec 6.3)
main.cove:29:9: error: 'pair()' returns 2 values, but 1 target is given (spec 6.3)
main.cove:30:20: error: a destructuring declaration needs a call that returns several values, but this has type 'int' (spec 6.3)
main.cove:31:10: error: a destructuring assignment is a statement of its own; it cannot be the first clause of a 'for' (spec 6.3)
```

### `tests/errors/`

Each directory holds `main.cove` and a one-line `expect`.

| Directory | `main.cove` | `expect` |
|---|---|---|
| `results_single_type` | `(int) f() { return 1; }` | `a return type list needs at least two types; for one, write the type alone, as in 'int f()' (spec 6.2)` |
| `results_not_function` | `(int, int) x;` | `a return type list can only be the return type of a function, as in '(int, Error) f()' (spec 6.2)` |
| `results_member` | `struct S { (int, int) f; }` | `a return type list can only be the return type of a function, as in '(int, Error) f()' (spec 6.2)` |
| `results_function_pointer` | `(int, int) (*fp)(void);` | `a pointer to a function that returns several values cannot be declared in v0 (spec 6.4, 8)` |
| `results_typedef` | `typedef (int, int) Pair(void);` | `a function type that returns several values cannot be typedef'd in v0 (spec 6.4, 8)` |
| `results_defines_type` | `(struct { int a; }, int) f(void);` | `a return type list cannot define a type; define it separately (spec 6.2)` |
| `destructure_needs_type` | see below | `each name in a destructuring declaration needs its own type, as in 'int a, Error b = f();' (spec 6.3)` |
| `destructure_needs_value` | `int main() { int a, int b; return a + b; }` | `a destructuring declaration ends with '=' and a call that returns several values (spec 6.3)` |
| `destructure_initializer` | see below | `only the last name of a destructuring declaration is followed by '=' (spec 6.3)` |
| `destructure_storage` | see below | `a destructuring declaration allows no storage class other than 'auto' (spec 6.3)` |
| `destructure_function` | see below | `a destructuring declaration declares variables, not functions (spec 6.3)` |
| `destructure_in_for` | see below | `a declaration declares only one name in Cove (spec 7.3); declare the other names before the loop` |
| `destructure_file_scope` | see below | `a declaration declares only one name in Cove (spec 7.3); declare each name in a separate declaration` |
| `trait_results_signature` | see below | `'split' does not match trait 'Split': the trait declares '(int, Self) (Self *)', this impl defines '(int, int) (struct P *)' (spec 3.3)` |

`destructure_needs_type/main.cove`:

```
(int, int, int) three() { return 1, 2, 3; }
int main() {
    int a, int b, c = three();
    return a + b + c;
}
```

`destructure_initializer/main.cove`, `destructure_storage/main.cove` and `destructure_function/main.cove` share the first line `(int, int) pair() { return 1, 2; }` and a second line:

| Directory | Second line |
|---|---|
| `destructure_initializer` | `int main() { int a = 1, int b = pair(); return a + b; }` |
| `destructure_storage` | `int main() { static int a, int b = pair(); return a + b; }` |
| `destructure_function` | `int main() { int f(void), int b = pair(); return b; }` |

`destructure_in_for/main.cove`:

```
(int, int) pair() { return 1, 2; }
int main() {
    for (int i, int n = pair(); i < n; i++) {
    }
    return 0;
}
```

`destructure_file_scope/main.cove`:

```
(int, int) pair() { return 1, 2; }
int a, int b = pair();
int main() { return 0; }
```

`trait_results_signature/main.cove`:

```
struct P { int x; }
trait Split { (int, Self) split(); }
impl Split for P { (int, int) split() { return self.x, 0; } }
int main() { return 0; }
```

---

## Notes

[^new-semkind]: The precedent search found two ways the checker models a type that is not a plain C type: `SemKind::Nullptr`, a dedicated kind, and `TypeTable::trait_self`, a synthetic `TagInfo` standing in for `Self` in a trait. A synthetic struct `TagInfo` with fields `_0`, `_1` would be the trait_self pattern, but `Self` is meant to behave like a struct, while a multi-value result must behave like no value at all. As a struct it would pass `is_record`, so `f()._0`, `f().m()` and brace initializers would type-check, and describe_type, trait matching and the position check would each need a special case for "a struct that is really a result list". A new kind makes every existing switch handle it explicitly (the build enforces this with `-Werror=switch-enum`) and makes every predicate (`is_record`, `is_arithmetic`, `is_pointer`) false for it by default. The C struct still exists, but only in the backend.

[^list-is-base]: Parsing the list in the specifier position reuses everything a return type already gets: storage classes, `inline`, attributes, the `Type` printed by `base_type_text` once per declaration, and `prototype_text` in module headers. A separate "return list" field on `Decl` would have needed its own paths through the parser, resolver, checker and printer. The cost is that the parser must reject the list wherever a base type can stand but a list cannot, which `check_result_list_declarator` does in one place for every declarator.

[^block-lookahead]: Inside parentheses where a type name follows, C can only have a cast `(T)`, a compound literal `(T){...}` or a `sizeof`/`alignof` operand; none of them has a `,` at the top level of the parentheses, because a type name cannot contain one outside nested parentheses or braces. So a top-level comma after a type name is a list and nothing else. The scan counts `(`, `[` and `{` together, so commas inside a function-pointer parameter list, an array size expression or a struct body do not count.

[^single-element]: At block scope `(int) f();` is a valid cast of `f()`'s result, so a one-type list cannot be recognized there without changing a valid C statement. Allowing `(int) f()` only at file scope would give the same text two meanings depending on scope. Rejecting it everywhere costs nothing: `int f()` says the same.

[^sibling-seam]: The sibling plan routes every `,` after a first declarator to `reject_declarator_list(ctx)` precisely so this feature can replace that one call. Destructuring is allowed only in `DeclContext::Block`: at file scope an initializer must be constant and a call is not, members and parameters cannot have initializers, and `DeclContext::ForInit` would need a lowering into a `for` clause that cannot hold several declarations of different types. A `,` followed by a bare name (`int a, b;`) is still a declaration list, so the sibling's message and its tests are unchanged. A destructuring declaration needs a different type per name, which one `DeclGroup` cannot express, so each name is its own one-declarator `Declarations` group inside the `Destructure` group; every existing consumer handles those groups unchanged.

[^leading-discard]: Without this lookahead, `_, Error err = f();` would parse as an expression statement and fail at `Error`, and users could not skip a first value they do not need, which is common (`_, err = …`). The lookahead is cheap and cannot misfire: after the `_ ,` pairs, either a declaration starts or the statement is the assignment form, which stays an expression.

[^checker-reinterprets]: `n, err = f();` is valid C when `f` returns one value, and whether `f` returns several is a fact about its type, which the parser does not have (pass 2 knows type names, not function types). CLAUDE.md records the same split for method calls and promotion: "Neither method resolution nor promotion happens in the parser." Recording the decision on the `Stmt` keeps the AST as the parser built it, the way `Expr::method`, `Expr::receiver` and `Expr::composed_path` do.

[^site]: The allowed positions are few and known statically, but a multi-value call can hide anywhere inside an expression. Checking at the one place every expression's type is computed catches all of them, including inside `typeof`, `sizeof`, `_Generic` and initializers, without touching each helper. A single saved-and-restored pointer is enough: the only nesting is a void cast inside an allowed call's arguments, and restoring the previous site after the inner check covers it. Comparing with parentheses stripped lets `(f())` stand wherever `f()` may, as spec 6 already says about parentheses.

[^must-use]: The user decided that must-use applies to the whole result. `warn_unused_result` asks only whether the function's result is `void`, so a `Results` result is a value to it; the change is that a bare call statement must be allowed as a position at all. Making `f();` an error instead would make `[[discardable]]` meaningless for multi-return functions and would treat the statement differently from every other ignored result.

[^all-discards]: Writing `_` for every value is as deliberate as `(void)`, and Go accepts `_, _ = f()` for the same reason. Warning there would only push users to `(void)f()`, which says the same thing. The user asked for this to be surfaced; it is open question 6.

[^append-order]: `TypeOrder` sorts type definitions so each follows what it uses by value. A result struct uses its element types by value (or through pointers, which need no order, since every Cove tag is forward-declared at the top of `cove_types.h`), and nothing in `cove_types.h` uses a result struct: no struct member, typedef or other result struct can have one as its type. So every result struct is a sink of the dependency graph, and placing all of them after the sorted definitions is a valid topological order without adding them to `TypeOrder`.

[^tag-encoding]: The user chose a structural tag so every module names the same C type; this matters for any future separate compilation and for C code that calls a Cove function. Injective: every code is self-delimiting. A builtin word is a run of lowercase letters and digits, ended by `_`, an uppercase letter or the end; every other construct starts with its own uppercase letter; names are length-prefixed, so a `__` inside `main__Error` cannot be mistaken for a separator. Decoding is therefore deterministic, and two different lists cannot share a tag. No collision with mangled Cove names: a mangled name is identifiers joined by `__`, and no Cove identifier contains `__` or starts with a digit. For a mangled name to equal `cove__tup__2__…`, its first segment would have to be `cove` and its second `tup` (the alternatives `cove_` and `tup_` would need a third `_` that is not there), and its third would start with `2`, which no identifier can. Only an `[[export]]` name could match, which is left to section 8. Rejected: numbering the lists program-wide (`cove__tup_3`), which is stable only while every module is emitted together; hashing, which is not injective; and joining source spellings, which is ambiguous as soon as a name contains `__` and differs between modules that spell one type differently.

[^qualifiers-dropped]: C23 6.7.6.3 makes a function's return type the unqualified version of the declared type, so `const int f()` returns `int`. Keeping qualifiers on elements would also make `const` fields, which break the field-by-field assignment of `return a, b;`. Parameter and result qualifiers inside a function-pointer element are dropped for the same reason: C ignores them when comparing function types, so `void (*)(const int)` and `void (*)(int)` are one type and must have one code.

[^named-unknown]: Without the spelling, `(size_t, int)` and `(FILE *, int)` would both encode as "unknown, int" and share a struct, and the printer could not write the field type at all. The frontend already shares C struct tags by name (`c_tag`), so sharing C type names by spelling follows the same idea one step further. Nothing compares unknown types by pointer (all tests use `kind == SemKind::Unknown`), so giving each spelling its own `SemType` changes no existing behaviour. `with_quals` dropping qualifiers on unknown types is right for the anonymous unknown, which has nothing to print, but would turn `const size_t *` into `size_t *` and lose the `const` in the generated struct.

[^typedef-name]: An anonymous struct has no tag, so neither the encoding nor the printer could name it, and rejecting it would break `typedef struct { … } Point;`, the common C style that composition already supports. A file-scope typedef that defines an anonymous struct is the only file-scope name it can have, and the sibling plan's one-declarator rule guarantees there is exactly one such typedef. Every path to the type goes through that typedef name (a variable declared with it, `typeof` of such a variable), so `lower_named` always sees it before the element is encoded. A block-scope typedef is deliberately not recorded: its type cannot be named in the shared header.

[^sem-printer]: There is no existing printer for semantic types; the emitter prints the AST. Printing from one function's AST was considered and rejected: the representative would be whichever function was checked first, a `typeof(x)` element would print an expression naming `x`, which `cove_types.h` cannot see because module headers come after it, and the same struct could print differently depending on which module was checked first. Printing from the semantic types makes the struct a function of its tag alone. The new printer is small because it only has to handle what `check_result_list` accepts: builtins, tags, named unknowns, pointers and function types.

[^temp-name]: A counter would need state in the printer, which today is pure functions over the AST. The statement's line and column are unique within a file, and a temporary only has to be unique within its function. Cove identifiers cannot contain `__`, so `cove__r…` cannot clash with a Cove local or global; C identifiers with `__` are reserved for the implementation, so a C header cannot reasonably define one either.

[^left-to-right]: A compound literal, `return (struct T){ a, b };`, would be shorter, but C leaves the evaluation order of initializer-list items unspecified, so `return next(), next();` could return `2, 1`. The destructuring assignment already assigns left to right, and `return a, b;` looks like the comma operator, which is sequenced, so users will expect left to right. Filling a temporary field by field guarantees it at the cost of one more line of C. Elements have no top-level qualifiers, so the fields are assignable. The run test's `in_order` pins this.

[^fn-pointers]: The user asked whether to give function pointers a declarator syntax or disallow them. The natural syntax, `(int, Error) (*fp)(void)`, parses with the same machinery, but it brings typedefs, pointer parameters and must-use through pointers with it, and spec 6 already exempts calls through pointers from must-use. Rejecting the declarator keeps v0 small, while `auto fp = f;` needs no extra code: C infers `struct cove__tup__… (*)(void)`, and the call's semantic type comes from `function_result`, so it is checked like any call. A test of `auto` function pointers is left out because nothing about them is new code.

[^forward-exact]: Two different tags are two different C structs, so `return g();` across them would not compile, and converting field by field would hide a type mismatch the user probably did not intend, such as `long` into `int`. Requiring the same tag also gives a clear rule for C type names: `(size_t, int)` and `(unsigned long, int)` may be the same C type on a platform, but the frontend cannot know that.

[^spec-placement]: A new top-level section before section 7 would renumber 7 and 8, which the sibling plan has just used for its new error messages and tests (`spec 7.3`, `spec 7.4`), and every `section 8` reference. Must-use and multiple returns are both about return values, so an umbrella section 6 keeps every existing citation valid: `(spec 6)` in the must-use warning still names the section that holds must-use. Appending a section 9 after the open questions was the other option and reads out of place.

