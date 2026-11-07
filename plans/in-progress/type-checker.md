---
touches-shared: [src/parse/ast.h, src/sema/resolve.cpp, src/program.h, src/support/diag.h, src/support/diag.cpp, src/main.cpp, src/backend/c_printer.cpp, tests/run.sh, docs/spec.md, docs/tour.md, CLAUDE.md, README.md]
---

# Type Checker — Implementation Plan

## Overview

This plan adds architecture stage 4, the type checker. It runs after name resolution and before emission, and gives every expression a semantic type (`Expr::sem`). On top of those types it delivers two spec features: auto-deref on `.` (spec 4.1–4.3), where `n.value` on a `Node *n` is emitted as `n->value`, and must-use warnings (spec 6), where an ignored result of a Cove function warns and `-Werror` makes the warning an error.

The checker lives in new files under `src/sema/` (`types.h/.cpp` for semantic types, `check.h`, `check_internal.h`, `check.cpp`, `check_expr.cpp`, `check_type.cpp`). It reads two kinds of facts the resolver leaves on the AST: `NamePath::sym` for module-level names, and a new `NamePath::local` for block-scope names. It writes two annotations: `Expr::sem` (the typed AST) and `Expr::auto_derefs`, which the emitter's `expr_text` reads ([src/backend/c_printer.cpp:289](src/backend/c_printer.cpp#L289)). The driver calls it from `run_frontend` ([src/main.cpp:120](src/main.cpp#L120)).

Names from C headers and macros are invisible to the frontend today (`import c` becomes `#include`; macros pass through uninterpreted). Their type is **unknown**: a dedicated semantic type that spreads through expressions and switches off auto-deref and diagnostics wherever it appears. All existing tests keep passing. Impl blocks, traits and composition stay unimplemented. The member lookup is shaped so their plans extend it in place (see [Addendum: How later plans slot in](#addendum-how-later-plans-slot-in)).

---

## Architecture Decisions

### Lowering is an annotation the emitter reads — no AST rewriting

The checker records auto-deref as an integer on the member expression, `Expr::auto_derefs`. The emitter prints the C form from it. This mirrors how the resolver hands C spellings to the emitter: it fills `NamePath::c_name`, `Decl::c_name` and `Enumerator::c_name` ([src/parse/ast.h:39](src/parse/ast.h#L39), [src/parse/ast.h:240](src/parse/ast.h#L240)), and `expr_text` prints them via `NamePath::emitted()` ([src/backend/c_printer.cpp:263](src/backend/c_printer.cpp#L263)). The AST header states the convention: fields filled by later stages are marked, and the parser leaves them empty ([src/parse/ast.h:12](src/parse/ast.h#L12)).[^annotate]

### The checker mirrors the resolver's shape

`check_types(Program &)` follows `resolve_names` ([src/sema/resolve.cpp:463](src/sema/resolve.cpp#L463)): it runs one checker over every module and returns false if the error count grew. The `Checker` class walks declarations, types, statements and expressions in the same places `Resolver` does ([src/sema/resolve.cpp:42](src/sema/resolve.cpp#L42) to [:453](src/sema/resolve.cpp#L453)), so no expression is missed. The class is split across three `.cpp` files with a private shared header, as the parser is split through `parser_internal.h` ([src/parse/parser_internal.h:10](src/parse/parser_internal.h#L10)).

### The resolver records what block-scope names refer to

The resolver gets a new field, `NamePath::local` (a `LocalRef`). It points at the local `Decl`, function `Param`, local `TagDecl` or local `Enumerator` a name binds to. This follows `NamePath::sym`, which the resolver already fills for module-level names ([src/sema/resolve.cpp:340](src/sema/resolve.cpp#L340)). With both fields set, every name carries its binding, so the checker keeps no scope stack of its own.[^local-ref]

### Semantic types are a separate representation owned by the program

`SemType` (in `src/sema/types.h`) is distinct from the syntactic `Type`. Typedefs are resolved to their targets. Each struct, union and enum has exactly one `TagInfo`, so two types name the same tag only if they share the `TagInfo` pointer. `Program` owns a `TypeTable` that holds every `SemType` and `TagInfo` in deques, the same arena pattern as `Ast` ([src/parse/ast.h:405](src/parse/ast.h#L405)).[^table-in-program]

### Unknown types spread, and stop at fixed result types

`SemKind::Unknown` is the type of anything the frontend cannot see. An operator whose result depends on an unknown operand gives unknown. An operator whose result type does not depend on its operands keeps a known result.

| Source of unknown | Examples |
|---|---|
| A name with no binding (C functions, C globals, macros) | `printf`, `stdin`, `NULL`, `SQUARE(x)` (the callee) |
| A type name with no Cove binding | `uint32_t`, `FILE`, `div_t` (from `c_type_names.cpp` or unresolved) |
| `sizeof`, `alignof` | their type is `size_t`, a C typedef[^sizeof-unknown] |
| Prefixed character and string literals, `wb` integer suffixes, decimal-float suffixes | `u8"x"`, `L'a'`, `5wb`, `1.0df` |
| `_Generic` whose associations differ in type | `_Generic(x, int: 1, default: 2.0)` |

| Expression | Result when an operand is unknown |
|---|---|
| `&u` | pointer to unknown (the pointer level is known) |
| `u == 1`, `!u`, `u && b` | `int` |
| `(T)u`, `(T){ u }` | `T` |
| `x = u` | the type of `x` |
| `p + u` (`p` a pointer) | the type of `p` |
| `c ? p : u` (`p` a pointer) | the type of `p`[^cond-pointer] |
| `u.m`, `u(1)`, `u[0]`, `-u`, `u + 1` | unknown |

### `.` auto-derefs the known pointer levels, then behaves as C

For `expr.m`, the checker strips pointer levels from the operand's type while the type is a pointer, counting them into `auto_derefs` (spec 4.1 rule 1, any depth). What happens next depends on the type left over:

| Operand type | `auto_derefs` | Result | Diagnostic |
|---|---|---|---|
| struct or union `S` | 0 | type of member `m` | `'struct S' has no member named 'm'` if `S` is complete and has no `m` |
| pointer chain ending in struct or union `S` | number of levels | type of member `m` | same as above |
| struct or union with unknown members (a tag from C, or a Cove tag never defined) | number of levels | unknown | none |
| pointer chain ending in unknown (`FILE *`) | known levels only | unknown | none[^known-levels] |
| unknown (`div(7, 2)`, `stdin`, a macro call) | 0, emitted as written | unknown | none[^unknown-dot] |
| any other known type, or a pointer chain ending in one (`int`, `int *`, enum, array, function, `void *`, `nullptr_t`) | — | unknown | `'.m' needs a struct or union, but the operand has type 'T' (spec 4.1)`[^arrays] |

`->` keeps its C meaning (spec 4.2): `auto_derefs` stays 0. If the operand is a pointer (or an array) to a struct or union, the checker looks up `m` there and reports a missing member the same way. Any other operand type gives unknown with no diagnostic, because the C compiler reports it.[^member-errors]

### The emitter prints `->` for the last level and `*` for the others

| Cove | `auto_derefs` | Emitted C |
|---|---|---|
| `v.x` (`Vec2 v`) | 0 | `v.x` |
| `n.value` (`Node *n`) | 1 | `n->value` |
| `pp.value` (`Node **pp`) | 2 | `(*pp)->value` |
| `ppp.value` (`Node ***ppp`) | 3 | `(**ppp)->value` |
| `n.next.value` | 1, then 1 | `n->next->value` |
| `second(&a).value` (returns `Node *`) | 1 | `second(&a)->value` |
| `list[0].value` (`Node *list[2]`) | 1 | `list[0]->value` |

The object of a member expression is always a postfix expression in the source, so `lhs->m` and `(*lhs)` need no extra parentheses.[^arrow-form]

### Must-use follows C's discarded-value rules

A call warns when its value is thrown away, its callee (looking through parentheses) is a `Name` whose `sym` is a Cove `SymbolKind::Function`, its return type is not `void`, and neither the function's first declaration nor its definition carries `[[discardable]]` (on the group or on the declarator).[^discarded]

| Statement | Warns? |
|---|---|
| `parse("1");` | yes |
| `(parse("2"));` | yes: parentheses make no difference |
| `(void)parse("3");` | no: explicit discard |
| `int n = parse("4");` | no |
| `parse("5"), parse("6");` | yes, for both |
| `n ? parse("7") : parse("8");` | yes, for both |
| `n = (parse("9"), 1);` | yes: the left operand of a comma is always thrown away |
| `reset(&counter);` (`[[discardable]]`) | no |
| `log_line("hi");` (returns `void`) | no |
| `printf("%d\n", n);` | no: not a Cove function |
| `fp("1");` (`fp` points to `parse`) | no: calls through function pointers are not checked |
| `lib::twice(n);` (Cove function in another module) | yes |
| `for (...; ...; step(&i))` | yes: the third clause is thrown away |

The message is `result of '<callee as written>()' is unused; cast it to (void) to discard it (spec 6)`, reported at the callee's location.[^warn-loc]

### `-Werror` is a frontend option that turns Cove warnings into errors

`cove emit|build|run -Werror file.cove` makes every warning from `cove::warning` print as `error: <message> [-Werror]` and count in `error_count()`, so the frontend fails before emitting. It does not reach the C compiler; `--cflag -Werror` does that. The switch is a global in `diag.cpp`, next to `g_error_count` ([src/support/diag.cpp:10](src/support/diag.cpp#L10)).[^werror-scope]

### Diagnostics get their own test kind

`tests/run.sh` gets a fourth kind, `tests/diagnostics/<name>/`. `cove emit` runs on `main.cove`, with extra options from an optional `flags` file. The diagnostic lines it prints (with the test directory stripped from the path) must equal `expected.txt` exactly. It must fail if and only if `expected.txt` contains an `error:` line. This pins warnings, the absence of warnings, several errors per file, and `-Werror` in one mechanism.[^diag-tests]

### Decisions on the spec readings (answered by the user)

The design forced three readings of the spec. The user settled them; the spec text changes are listed under [Documentation Impact](#documentation-impact):

1. **`.` on an array operand does not decay.** `arr.x` (with `Node arr[2]`) is the spec 4.1 rule-2 error, not `arr[0].x`. The user's reasoning: `.` on an array addresses the array itself, never one of its elements, so `arr.x` would mean a member or method of the array as a whole.
2. **`.` on macro results is plain C.** Macros are a C feature, not a Cove one: the frontend never expands function-like macros, so `FIRST(list).value` has no Cove type and `.` is emitted as written. A pointer result needs `->`. Spec 2.4 says so.
3. **Auto-deref applies at any depth.** This closes the spec 8 open question; spec 8 records the decision.

---

## Public API

```cpp
// src/parse/ast.h — new forward declarations next to the existing ones (line 18)
struct Param;
struct Enumerator;
struct SemType;

/**
 * Resolution: the block-scope declaration a name refers to. At most one pointer is set; all are null for
 * module-level names (see NamePath::sym) and for names from C.
 */
struct LocalRef {
    Decl *decl = nullptr;              // block-scope variable or typedef
    Param *param = nullptr;            // function parameter
    TagDecl *tag = nullptr;            // block-scope struct, union or enum definition
    Enumerator *enumerator = nullptr;  // constant of a block-scope enum
};

struct NamePath {
    // ... existing fields ...
    /** Resolution: the block-scope declaration this names, if it names one. */
    LocalRef local;
};

struct Expr {
    // ... existing fields ...
    /** Type checking: the expression's semantic type; null until checked. Unknown for types from C or macros. */
    const SemType *sem = nullptr;

    /** Type checking: for `.`, how many pointer levels auto-deref removes from `lhs` (spec 4.1); 0 otherwise. */
    int auto_derefs = 0;
};
```

```cpp
// src/sema/types.h
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag };

struct TagInfo;

/** A semantic type, with typedefs resolved. Owned by TypeTable. */
struct SemType {
    SemKind kind = SemKind::Unknown;
    uint8_t quals = 0;                       // QUAL_* bits from ast.h
    BuiltinKind builtin = BuiltinKind::Int;  // Builtin
    const SemType *base = nullptr;           // Pointer: pointee; Array: element; Function: return type
    std::vector<const SemType *> params;     // Function, after parameter adjustment
    bool variadic = false;                   // Function
    TagInfo *tag = nullptr;                  // Tag
};

/** A named member of a struct or union. */
struct Field {
    std::string name;
    const SemType *type = nullptr;
};

enum class FieldsState : uint8_t { NotBuilt, Building, Built };

/** A struct, union or enum. There is one per tag, so pointer identity is type identity. */
struct TagInfo {
    TagKind kind = TagKind::Struct;
    std::string name;                  // source name; empty for anonymous tags
    const TagDecl *def = nullptr;      // the definition with a body; null when the members are unknown
    FieldsState fields_state = FieldsState::NotBuilt;
    std::vector<Field> fields;         // own fields, C11 anonymous members flattened; see Checker::fields_of
};

/** Owns every semantic type of the program. */
class TypeTable {
public:
    const SemType *unknown();
    const SemType *builtin(BuiltinKind kind);
    const SemType *nullptr_type();
    const SemType *with_quals(const SemType *type, uint8_t quals);   // adds quals; returns type if quals == 0
    const SemType *without_quals(const SemType *type);
    const SemType *pointer_to(const SemType *pointee);
    const SemType *array_of(const SemType *element);
    const SemType *function(const SemType *result, std::vector<const SemType *> params, bool variadic);
    const SemType *tag_type(TagInfo &tag);

    TagInfo &tag_for_symbol(const Symbol &sym);                       // module-level tags
    TagInfo &tag_for_definition(const TagDecl &def);                  // block-scope and anonymous tags
    TagInfo &c_tag(TagKind kind, const std::string &name);            // tags no Cove module declares

    const SemType *decayed(const SemType *type);                      // array -> pointer to element, function -> pointer
    const SemType *promoted(const SemType *type);                     // integer promotion
    const SemType *common_arithmetic(const SemType *a, const SemType *b);  // usual arithmetic conversions

private:
    const SemType *make(SemType type);

    std::deque<SemType> _types;
    std::deque<TagInfo> _tags;
    const SemType *_unknown = nullptr;
    const SemType *_nullptr = nullptr;
    std::unordered_map<BuiltinKind, const SemType *> _builtins;
    std::unordered_map<const TagInfo *, const SemType *> _tag_types;
    std::unordered_map<const Symbol *, TagInfo *> _symbol_tags;
    std::unordered_map<const TagDecl *, TagInfo *> _definition_tags;
    std::map<std::pair<TagKind, std::string>, TagInfo *> _c_tags;
};

/** How a type is shown in diagnostics: `int`, `const char *`, `char[]`, `int (void)`, `struct Node`, `<unknown>`. */
std::string describe_type(const SemType *type);

bool is_void(const SemType *type);
bool is_integer(const SemType *type);     // integer builtins including bool and char, and enums
bool is_arithmetic(const SemType *type);  // is_integer, plus float, double and long double
bool is_record(const SemType *type);      // struct or union
bool same_type(const SemType *a, const SemType *b);  // structural, ignoring top-level quals; unknown equals nothing
```

```cpp
// src/sema/check.h
/**
 * Type checking (architecture stage 4): give every expression in every module its semantic type.
 *
 * Records auto-deref on `.` for the emitter (spec 4.1) and warns about ignored results of Cove functions (spec 6).
 * Names from C headers and macros have unknown type, which spreads and turns off auto-deref and diagnostics.
 *
 * @returns false if any error was reported (warnings count only under -Werror).
 */
bool check_types(Program &program);
```

```cpp
// src/program.h, in struct Program
/** Semantic types made by the type checker; Expr::sem points into it. */
TypeTable types;
```

```cpp
// src/support/diag.h
/**
 * Report later warnings as errors (`-Werror`, spec 6): they print as errors with " [-Werror]" appended and count in
 * error_count().
 */
void set_warnings_as_errors(bool enabled);
```

CLI: `-Werror` is a new option of `emit`, `build` and `run` (accepted by every command, like the others).

---

## Internal Structure

### `src/sema/check_internal.h`

```cpp
// Private to the type checker: the Checker class shared by check.cpp (traversal, statements, must-use),
// check_expr.cpp (expression types, auto-deref) and check_type.cpp (semantic types, member lookup).

/** The outcome of looking up member `m` in a struct or union (spec 4.1 rule 3). */
struct MemberLookup {
    enum class Outcome : uint8_t {
        Found,
        /** The type is complete and has no such member. */
        NotFound,
        /** The members are unknown: a tag from C, a Cove tag never defined, or a tag whose fields are being built. */
        Incomplete,
    };

    Outcome outcome = Outcome::NotFound;
    const Field *field = nullptr;
};

class Checker {
public:
    explicit Checker(TypeTable &types);

    void check_module(Module &module);

private:
    // check.cpp: traversal, mirroring Resolver
    void check_group(DeclGroup *group);
    void check_type_exprs(Type *type);     // mirrors Resolver::resolve_type
    void check_derived_exprs(Type *type);  // mirrors Resolver::resolve_derived (array sizes, parameter types)
    void check_base_exprs(Type *type);     // mirrors Resolver::resolve_base
    void check_tag(TagDecl *tag);          // member groups and enumerator values
    void check_initializer(Initializer *init);
    void check_stmt(Stmt *stmt);

    // check.cpp: must-use (spec 6)
    void warn_if_discarded(const Expr *expr);
    void warn_unused_result(const Expr *call);
    static bool is_discardable(const Symbol &function);

    // check_expr.cpp
    const SemType *check_expr(Expr *expr);   // memoized in expr->sem; null in, null out
    const SemType *compute_type(Expr *expr); // one switch over ExprKind, one helper call per case
    const SemType *name_type(const NamePath &path);
    const SemType *literal_type(const Expr *expr);
    const SemType *unary_type(Expr *expr);
    const SemType *binary_type(Expr *expr);
    const SemType *conditional_type(Expr *expr);
    const SemType *comma_type(Expr *expr);
    const SemType *call_type(Expr *expr);
    const SemType *index_type(Expr *expr);
    const SemType *member_type(Expr *expr);
    const SemType *generic_type(Expr *expr);

    // check_type.cpp
    const SemType *lower_type(const Type *type);
    const SemType *lower_base(const Type *base);
    const SemType *lower_named(const NamePath &path);
    const SemType *lower_tag(const TagDecl *tag);
    const SemType *decl_type(const Decl *decl);
    const SemType *param_type(const Param &param);
    const std::vector<Field> *fields_of(TagInfo &tag);
    void collect_fields(const TagDecl &def, std::vector<Field> &out);
    MemberLookup lookup_member(TagInfo &tag, const std::string &name);

    TypeTable &_types;
    std::unordered_map<const Decl *, const SemType *> _decl_types;
    std::unordered_set<const Decl *> _decls_in_progress;
    std::unordered_map<const Param *, const SemType *> _param_types;
};
```

### `check_expr` memoizes, which makes checking order irrelevant

```cpp
const SemType *Checker::check_expr(Expr *expr) {
    if (expr == nullptr) {
        return nullptr;
    }

    if (expr->sem != nullptr) {
        return expr->sem;
    }

    // Set first, so an expression that reaches itself (typeof of its own declaration) sees unknown.
    expr->sem = _types.unknown();
    expr->sem = compute_type(expr);

    return expr->sem;
}
```

Every expression is computed once, so its diagnostics are reported once, even when `decl_type` checks an `auto` initializer early or `lower_type` checks a `typeof` operand.[^memo]

### Lowering syntactic types (`check_type.cpp`)

Derived layers: `Pointer` → `with_quals(pointer_to(lower(base)), quals)`; `Array` → `array_of(lower(base))`; `Function` → `function(lower(base), param types, variadic)`. Bases:

| Syntactic base | Semantic type |
|---|---|
| `Builtin` | `with_quals(builtin(kind), quals)` |
| `Named`, `sym` is a `Typedef` | `decl_type(*sym->decl)` |
| `Named`, `sym` is a `Tag` (including `typedef struct X X;` aliases) | `tag_type(tag_for_symbol(*sym))` |
| `Named`, `local.decl` set (block-scope typedef) | `decl_type(*local.decl)` |
| `Named`, `local.tag` set | `tag_type(tag_for_definition(*local.tag))` |
| `Named`, no binding | unknown |
| `Tag` | see the next table |
| `Typeof` with an expression | `check_expr(typeof_expr)`; `typeof_unqual` applies `without_quals` |
| `Typeof` with a type | `lower_type(typeof_type)`, same `typeof_unqual` rule |
| `AtomicSpecifier` | `with_quals(lower_type(base), QUAL_ATOMIC)` |
| `Inferred` | only reached through `decl_type`, below |

Base qualifiers (`quals` on the base node) are applied with `with_quals` in every row.

A `TagDecl` maps to its `TagInfo` by the first rule that applies:

| Rule | Example | `TagInfo` |
|---|---|---|
| 1. `name.sym` set | `struct Node`, `struct Node { … }` at file scope | `tag_for_symbol(*name.sym)` |
| 2. `name.local.tag` set | `struct Pair p;` after a local `struct Pair { … }` | `tag_for_definition(*name.local.tag)` |
| 3. `has_body` | `struct { int x, y; }`, a local `struct Pair { … }` itself | `tag_for_definition(*tag)` |
| 4. otherwise | `struct tm` (declared by no Cove module) | `c_tag(kind, name.spelling())`, with `def == nullptr`[^c-tags] |

`tag_for_symbol(sym)` creates the `TagInfo` with `kind = sym.tag_kind`, `name = sym.name`, `def = sym.tag_def`. `tag_for_definition(def)` uses `def.kind`, `def.name.spelling()` and `&def`.

`decl_type(decl)`: return the memo if present. If `decl` is in `_decls_in_progress`, return unknown. Otherwise mark it, compute, store, unmark. If `decl->type->kind == TypeKind::Inferred` (C23 `auto`), the type is `without_quals(decayed(check_expr(decl->init->expr)))` when `decl->init` is a plain expression, else unknown. Otherwise it is `lower_type(decl->type)`.

`param_type(param)`: memoized `lower_type(param.type)`, then the C parameter adjustment: an array becomes a pointer to its element, a function a pointer to it.

`fields_of(tag)`: return null if `tag.def == nullptr` or `fields_state == Building`. If `NotBuilt`, set `Building`, call `collect_fields(*tag.def, tag.fields)`, set `Built`. Return `&tag.fields`. `collect_fields` walks `def.members`:

- `Directive` and `StaticAssert` groups add nothing.
- A `Declarations` group with declarators adds `Field{decl->name.name, lower_type(decl->type)}` for each declarator with a non-empty name. Unnamed bit-fields add nothing.
- A `Declarations` group with no declarators whose base is a `Tag` with a body and no name (a C11 anonymous member) recurses into that tag's members, adding to the same list.
- Any other group adds nothing.

| Definition | Fields |
|---|---|
| `struct Flags { unsigned ready : 1; unsigned : 0; union { int raw; char bytes[4]; }; }` | `ready` (`unsigned int`), `raw` (`int`), `bytes` (`char[]`) |
| `struct Node { int value; struct Node *next; }` | `value` (`int`), `next` (`struct Node *`, without building `Node`'s fields again) |

`lookup_member(tag, name)`: `fields_of(tag)` null → `Incomplete`. A field with that name → `Found`. Otherwise → `NotFound`. This searches depth 0 only (the struct's own members). It is the single place spec 3.4 steps 2–5 and spec 5.2 extend.[^no-dead-groundwork]

### Expression types (`check_expr.cpp`)

Each handler checks every operand it owns (including the expressions inside `expr->type` via `check_type_exprs`, and `expr->init` via `check_initializer`), then computes the result.

| `ExprKind` | Result type |
|---|---|
| `Name` | `name_type(name)`, below |
| `IntLiteral`, `FloatLiteral`, `CharLiteral`, `StringLiteral`, `BoolLiteral`, `NullptrLiteral` | `literal_type`, below |
| `Paren` | the operand's type |
| `Unary` `&` | `pointer_to(operand)` |
| `Unary` `*` | pointer → pointee; array → element; function → itself; else unknown |
| `Unary` `+`, `-`, `~` | `promoted(operand)` if `is_arithmetic`, else unknown |
| `Unary` `!` | `int` |
| `Unary` `++`, `--`; `PostIncDec` | the operand's type |
| `Binary` `*`, `/`, `%`, `&`, `^`, `|` | `common_arithmetic(lhs, rhs)` |
| `Binary` `+` | with both decayed: exactly one pointer → that pointer; else `common_arithmetic` |
| `Binary` `-` | with both decayed: pointer minus `is_integer` → the pointer; two pointers or a pointer and unknown → unknown; else `common_arithmetic` |
| `Binary` `<<`, `>>` | `promoted(lhs)` if `is_integer`, else unknown |
| `Binary` `<`, `>`, `<=`, `>=`, `==`, `!=`, `&&`, `||` | `int` |
| `Assign` (all operators) | `without_quals(lhs)` |
| `Conditional` | table below |
| `Comma` | the right operand's type (after the left operand's must-use check, see `check.cpp`) |
| `Call` | decayed callee is a pointer to a function → its return type; else unknown. Arguments are always checked |
| `Index` | decayed `lhs` is a pointer → pointee; else decayed `rhs` is a pointer → pointee (`i[a]`); else unknown |
| `Member` | `member_type`, per the `.` table in Architecture Decisions |
| `Cast`, `CompoundLiteral` | `lower_type(expr->type)` |
| `SizeofExpr`, `SizeofType`, `AlignofType` | unknown, with the operand still checked |
| `Generic` | controlling expression and every association checked; if all association expressions have `same_type`, that type, else unknown |

`common_arithmetic(a, b)` and `promoted(t)`. Integer ranks, low to high: `bool` < `char`/`signed char`/`unsigned char` < `short` < `int` < `long` < `long long` (a signed type and its unsigned partner share a rank). Real floating, low to high: `float` < `double` < `long double`. Other builtins (complex, decimal, `_BitInt`) are not arithmetic here.

- `promoted`: an integer of rank below `int`, and any enum, becomes `int`. Any other arithmetic type is unchanged. Anything else becomes unknown.
- `common_arithmetic`: if either side is not `is_arithmetic`, the result is unknown. If either side is floating, the result is the higher floating type (the floating side if only one is floating). Otherwise, promote both. If they are now equal, that type. If both have the same signedness, the higher rank. If the unsigned one's rank is at least the signed one's, the unsigned one. Otherwise, the signed one.[^lp64]

Ranks are an `enum class IntegerRank` in `types.cpp`, not numbers.

| a | b | `common_arithmetic` |
|---|---|---|
| `int` | `double` | `double` |
| `char` | `short` | `int` |
| `unsigned int` | `long` | `long` |
| `unsigned long` | `long` | `unsigned long` |
| `float` | `long double` | `long double` |
| `int` | unknown | unknown |

`Conditional`, with both branches decayed:

| Branches | Result |
|---|---|
| `same_type` | that type |
| both `is_arithmetic` | `common_arithmetic` |
| a pointer and a `nullptr_t`, an integer or unknown | the pointer |
| two pointers, one pointing to `void` | the `void` pointer |
| two other pointers | the left one |
| anything else | unknown |

`name_type(path)`:

| Name binds to | Type |
|---|---|
| `sym`, `SymbolKind::Variable` | `decl_type(sym->definition` if set, else `sym->decl)` |
| `sym`, `SymbolKind::Function` | `decl_type(sym->decl)` |
| `sym`, `SymbolKind::EnumConstant` | `int` |
| `local.decl` | `decl_type(local.decl)` |
| `local.param` | `param_type(*local.param)` |
| `local.enumerator` | `int` |
| nothing | unknown |

`literal_type(expr)`, from `expr->text`:[^literals]

| Literal | Type |
|---|---|
| `42`, `0x1f` | `int` |
| `42u` | `unsigned int` |
| `42l` | `long` |
| `42ul`, `42lu` | `unsigned long` |
| `42ll` | `long long` |
| `42ull` | `unsigned long long` |
| `5wb`, `5uwb` (ends in `wb`, any case, after an optional `u`) | unknown |
| `1.0`, `0x1p-2` | `double` |
| `1.0f`, `1e5F`, `0x1p-2f` | `float` |
| `1.0L` | `long double` |
| `1.0df`, `1.0dd`, `1.0dl` (any case) | unknown |
| `'a'` | `int` |
| `u8'a'`, `u'a'`, `U'a'`, `L'a'` | unknown |
| `"abc"` (text starts with `"`) | `char[]` |
| `u8"x"`, `L"x"` (any prefix) | unknown |
| `true`, `false` | `bool` |
| `nullptr` | `nullptr_t` (`nullptr_type()`) |

Integer suffix rule: take the trailing run of characters from `uUlL` (hex digits are never in it); count `l`/`L` (0, 1 or 2) and note any `u`/`U`.

`member_type(expr)`:

```cpp
const SemType *object = check_expr(expr->lhs);
const SemType *target = object;

if (expr->op == ".") {
    while (target->kind == SemKind::Pointer) {
        target = target->base;
        expr->auto_derefs++;
    }
} else {
    target = _types.decayed(target);
    // `->` on a non-pointer: the C compiler reports it.
    if (target->kind != SemKind::Pointer) { return _types.unknown(); }
    target = target->base;
}

if (target->kind == SemKind::Unknown) { return _types.unknown(); }

if (!is_record(target)) {
    // `->` to a non-record: the C compiler reports it.
    if (expr->op == "->") { return _types.unknown(); }

    error(expr->member.loc, "'." + expr->member.name + "' needs a struct or union, but the operand has type '" +
                            describe_type(object) + "' (spec 4.1)");
    return _types.unknown();
}

MemberLookup found = lookup_member(*target->tag, expr->member.name);
// switch over found.outcome: Found -> found.field->type; Incomplete -> unknown;
// NotFound -> error(expr->member.loc, "'" + describe_type(target) + "' has no member named '" + name + "'"), unknown
```

The struct-or-union error is for `.` only. Write the braces and blank lines out per the conventions; the block above is compressed.

### Traversal and must-use (`check.cpp`)

`check_module` mirrors `Resolver::run` ([src/sema/resolve.cpp:22](src/sema/resolve.cpp#L22)): `check_group` for each top-level group, then `check_stmt(decl->body)` for each declarator with a body.

- `check_group`: static assertions check `assert_cond`; directives are skipped; otherwise `check_base_exprs(base)`, `check_type_exprs(align_type)`, `check_expr(align_expr)`, then per declarator `check_derived_exprs(type)`, `check_expr(bit_width)`, `check_initializer(init)`.
- `check_type_exprs`/`check_derived_exprs`/`check_base_exprs`/`check_tag` visit the same expressions as `resolve_type`/`resolve_derived`/`resolve_base`/`resolve_tag`: array sizes, parameter types, `_BitInt` widths, `typeof` operands, `_Atomic(T)`, member groups, enumerator values.
- `check_initializer` checks `init->expr`, each designator's `index`, and each item's value.
- `check_stmt` visits `decl`, `init`, `expr`, `inc`, `items`, `body`, `else_body`, as `resolve_stmt` does. After checking, a `StmtKind::Expr` calls `warn_if_discarded(stmt->expr)`, and a `StmtKind::For` calls `warn_if_discarded(stmt->inc)`. A `for`'s first clause is an `Expr` statement, so it is covered.
- `compute_type`'s `Comma` case runs `check_expr(lhs)`, then `warn_if_discarded(lhs)`, then returns `check_expr(rhs)`.

`warn_if_discarded(expr)`: null → return. `Paren` → recurse into `lhs`. `Comma` → recurse into `rhs` only (its left operand was handled when the comma was checked). `Conditional` → recurse into `lhs`, then `rhs`. `Call` → `warn_unused_result(expr)`. Anything else, including `Cast`, → nothing. This order reports warnings in source order within a statement.

`warn_unused_result(call)`: strip `Paren` from `call->lhs`. If it is a `Name` whose `name.sym` has `kind == SymbolKind::Function`, its result `decl_type(sym->decl)->base` is not `is_void`, and `!is_discardable(*sym)`, call `warning(callee->loc, "result of '" + callee->name.spelling() + "()' is unused; cast it to (void) to discard it (spec 6)")`.

`is_discardable(fn)`: `find_attribute(..., "discardable")` on `decl->attrs` or `decl->group->attrs` for `fn.decl` and, if set, `fn.definition`.

---

## Ordered Implementation Steps

1. **`tests/run.sh`**: add the diagnostics kind after the `errors` loop. Update the header comment with the line `#   tests/diagnostics/<name>/  `cove emit` (plus options in an optional `flags` file) must print exactly the diagnostic lines in expected.txt, paths relative to the test directory, and fail only if one is an error`. Loop body:
   ```bash
   for dir in tests/diagnostics/*/; do
       [ -d "$dir" ] || continue
       name="diagnostics/$(basename "$dir")"
       flags=$(cat "$dir/flags" 2>/dev/null)

       # $flags is unquoted on purpose: it holds zero or more separate options.
       "$COVE" emit "$dir/main.cove" -d "$TMP/out" $flags >/dev/null 2>"$TMP/stderr"
       status=$?
       actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$TMP/stderr" | sed "s|^$dir||")
       should_fail=0
       grep -q ': error: ' "$dir/expected.txt" && should_fail=1

       if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ]; then
           pass=$((pass + 1))
       else
           diff <(echo "$actual") "$dir/expected.txt" >>"$TMP/stderr"
           report_failure "$name"
       fi
   done
   ```
   Check: `make test` → `23 passed, 0 failed`.

2. **Add the new tests** exactly as given in [Addendum: Test files](#addendum-test-files): `tests/run/auto_deref/`, `tests/run/unknown_types/`, `tests/diagnostics/must_use/`, `tests/diagnostics/must_use_werror/`, `tests/diagnostics/expression_types/`. Check: `make test` → 23 passed, 5 failed (the new ones).

3. **`src/parse/ast.h`**: add the forward declarations `struct Param; struct Enumerator; struct SemType;`, the `LocalRef` struct before `NamePath`, `NamePath::local`, `Expr::sem` and `Expr::auto_derefs`, as in Public API. Change the header comment (line 12–14) to say later stages mark their fields "resolution" or "type checking".

4. **`src/sema/resolve.cpp`**: record block-scope bindings.
   - `struct Local` (line 12) gains `LocalRef ref;`.
   - `declare_local` (line 355) gains a fourth parameter `LocalRef ref` and stores it.
   - Callers: `resolve_group` (line 62) passes `LocalRef{.decl = decl}`; `resolve_function_body` (line 75) and `resolve_params` (line 122) pass `LocalRef{.param = &param}`; `resolve_tag` (line 190) passes `LocalRef{.tag = tag}`; the enumerator loop (line 203) passes `LocalRef{.enumerator = &enumerator}`.
   - `resolve_type_name` (line 158–165) and `resolve_value_name` (line 319–325) set `path.local = local->ref;` in their local branches.
   - `resolve_tag_reference` (line 212) replaces the early return with: look up the local, set `path.local = local->ref`, then return.
   Check: `make test` → the 23 existing tests still pass (the 5 new ones still fail).

5. **`src/sema/types.h`, `src/sema/types.cpp`**: create `SemKind`, `SemType`, `Field`, `FieldsState`, `TagInfo`, `TypeTable` and the free functions from Public API. `describe_type`: quals as prefix keywords (`const int`); pointer `<base> *`; array `<element>[]`; function `<result> (<params joined by ", ">)` with `void` for none and `, ...` when variadic; tag `struct Name` (or `struct <anonymous>`); unknown `<unknown>`; `nullptr_t`. `same_type`: kinds equal and builtin kinds equal, or pointers/arrays with `same_type` bases (pointee quals ignored), or functions with `same_type` results, or the same `TagInfo`, or both `Nullptr`; unknown is never equal. Every `switch` over `SemKind` or `BuiltinKind` lists every enumerator (`-Werror=switch-enum`).

6. **`src/program.h`**: `#include "sema/types.h"` and add `TypeTable types;` to `Program` (line 43).

7. **`src/sema/check.h`, `src/sema/check_internal.h`**: create them as in Public API and Internal Structure.

8. **`src/sema/check_type.cpp`**: implement `lower_type`, `lower_base`, `lower_named`, `lower_tag`, `decl_type`, `param_type`, `fields_of`, `collect_fields`, `lookup_member` per the tables in Internal Structure.

9. **`src/sema/check_expr.cpp`**: implement `check_expr` (snippet above), `compute_type` as one `switch` over every `ExprKind` with a one-line call per case, and the per-kind helpers.

10. **`src/sema/check.cpp`**: implement the `Checker` constructor, `check_module`, the traversal functions, the must-use functions, and `check_types`:
    ```cpp
    bool check_types(Program &program) {
        int errors_before = error_count();
        Checker checker(program.types);

        for (const auto &module : program.modules) {
            checker.check_module(*module);
        }

        return error_count() == errors_before;
    }
    ```

11. **`src/support/diag.h`, `src/support/diag.cpp`**: add `set_warnings_as_errors` and a `bool g_warnings_as_errors = false;` beside `g_error_count`. `warning()` becomes: if set, `g_error_count++` and `report("error", loc, message + " [-Werror]")`; otherwise unchanged.

12. **`src/main.cpp`**:
    - `#include "sema/check.h"`.
    - `Options` gains `bool warnings_as_errors = false;`.
    - `parse_options`: between the `takes_value` branch and the unknown-option branch, add `else if (arg == "-Werror") { opts.warnings_as_errors = true; }`.
    - `USAGE`: after the `--cflag` line add `  -Werror         make cove's warnings errors (for the C compiler's, use --cflag -Werror)`.
    - `run_frontend` (line 137): `return ok && cove::resolve_names(program) && cove::check_types(program) && cove::error_count() == 0;` and its doc comment becomes "Parse, collect, resolve and type-check every module."
    - `run_command` (line 210): first statement `cove::set_warnings_as_errors(opts.warnings_as_errors);`.

13. **`src/backend/c_printer.cpp`**: add `member_text(const Expr *)` in the anonymous namespace and call it from the `ExprKind::Member` case (line 289):
    ```cpp
    /** `lhs.m`, or with auto-deref (spec 4.1) `lhs->m`, `(*lhs)->m`, `(**lhs)->m` for one, two, three levels. */
    std::string member_text(const Expr *expr) {
        std::string object = expr_text(expr->lhs);

        if (expr->auto_derefs == 0) {
            return object + expr->op + expr->member.name;
        }

        if (expr->auto_derefs > 1) {
            object = "(" + std::string(static_cast<size_t>(expr->auto_derefs - 1), '*') + object + ")";
        }

        return object + "->" + expr->member.name;
    }
    ```
    In `src/backend/c_printer.h` (line 9), extend the comment: names use resolution's spellings, and member accesses apply the auto-deref the type checker recorded.

14. **Build and test**: `make` (clang-tidy gate) then `make test` → `28 passed, 0 failed`. Then the manual checks in Verification.

15. **Docs**: apply every edit in Documentation Impact.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/types.h` |
| Create | `src/sema/types.cpp` |
| Create | `src/sema/check.h` |
| Create | `src/sema/check_internal.h` |
| Create | `src/sema/check.cpp` |
| Create | `src/sema/check_expr.cpp` |
| Create | `src/sema/check_type.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/program.h` |
| Modify | `src/support/diag.h` |
| Modify | `src/support/diag.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/run/auto_deref/main.cove`, `tests/run/auto_deref/expected.txt` |
| Create | `tests/run/unknown_types/main.cove`, `tests/run/unknown_types/expected.txt` |
| Create | `tests/diagnostics/must_use/main.cove`, `tests/diagnostics/must_use/lib.cove`, `tests/diagnostics/must_use/expected.txt` |
| Create | `tests/diagnostics/must_use_werror/main.cove`, `tests/diagnostics/must_use_werror/flags`, `tests/diagnostics/must_use_werror/expected.txt` |
| Create | `tests/diagnostics/expression_types/main.cove`, `tests/diagnostics/expression_types/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |

The Makefile picks up new `.cpp` files on its own (`find src -name "*.cpp"`).

---

## Expected Behaviour

All cases are automated through `tests/run.sh` unless marked manual. There is no unit-test harness; typing rules are observed through the `.` error message, which prints the operand's type.

**Auto-deref** (`tests/run/auto_deref`, output verified against a hand-lowered copy):
- The tour section 3 `sum(Node *n)` compiles and returns 6 for a three-node list.
- One, two and three pointer levels: `pa.value`, `pp.value`, `ppp.value` all print 1.
- Chains, function results, array elements, typedef'd pointers, casts, `(&a).value`, member-of-member through a pointer (`hp.head.next.value`), an array member reached through a pointer (`hp.nodes[1].value`), assignment through auto-deref (`pp.value = 10`), compound assignment (`vp.x += 2`) and `sizeof pa.value` all work.
- `->` still works next to `.` (`vp->y`).
- Manual: `cove emit tests/run/auto_deref/main.cove -d /tmp/x` shows `n->next`, `(*pp)->value`, `(**ppp)->value`, `second(&a)->value` and `hp->nodes[1].value` in `main.c`.

**Unknown types** (`tests/run/unknown_types`):
- `.` on values of C types (`d.quot` with `div_t d`, `div(9, 4).quot`, `MAKE_DIV().rem`) is emitted as written and runs.
- A pointer to a C struct auto-derefs: `mp.tm_year` with `struct tm *mp`.
- `(p != NULL ? p : NULL).value` auto-derefs: the known pointer branch decides the conditional's type.
- `FIRST(nodes)->value` (a macro result) compiles with `->`.
- None of these print a diagnostic.

**Expression types and member errors** (`tests/diagnostics/expression_types`): each line of `expected.txt` pins one type rule (`long`, `unsigned long`, `int`, `float`, `double`, `int *`, `char[]`, `char`, `int (void)`, `nullptr_t`), plus `'struct P' has no member named 'y'` for `(&p).y`. `printf("x").x`, `file.x` (`FILE *`) and `(sizeof i).x` print nothing. Exit status is non-zero.

**Must-use** (`tests/diagnostics/must_use`): exactly the nine warnings in its `expected.txt`, in source order, and nothing for the explicit discard, the used result, `[[discardable]]`, the `void` function, `printf` and the function-pointer call. Exit status 0.

**`-Werror`** (`tests/diagnostics/must_use_werror`): the same warning prints as `error: … [-Werror]` and `cove emit` fails.

**Existing behaviour**: the 23 existing tests pass unchanged. `cove deps` output is unchanged.

**Manual: C23 `auto` and `typeof`.** These are not in the run tests, because the generated C would need a C23 compiler (the prelude in `emit_c.cpp` keeps output building on gcc 11). With the local gcc 13:
```
struct Node { int value; struct Node *next; }
int main() { Node n = { 1, nullptr }; Node *p = &n; auto q = p; typeof(p) r = p; return q.value + r.value - 2; }
```
`cove run` on it exits with status 0, and `cove emit` shows `q->value + r->value`.

---

## Verification

- `make` builds with the clang-tidy gate and no warnings-as-errors failures.
- `make test` → `28 passed, 0 failed`.
- `grep -rn "auto_derefs" src/` → matches only in `src/parse/ast.h`, `src/sema/check_expr.cpp` and `src/backend/c_printer.cpp`.
- `grep -rn "LocalRef{" src/sema/resolve.cpp` → five call sites (group, two parameter sites, tag, enumerator).
- `build/debug_checked/cove help` lists `-Werror`.
- The two manual checks under Expected Behaviour.
- Tour section 3's "Dot works on pointers" block is the `sum` function in `tests/run/auto_deref/main.cove`, verbatim.

---

## Documentation Impact

- **`docs/spec.md` section 6**: after the bullet "Casting a call to `void` discards its result explicitly, as in C.", add:
  > - A result is ignored when the call's value is thrown away: the call is an expression statement or the first or third clause of a `for`, the left operand of a comma, or the right operand of a comma or a branch of `?:` whose own value is thrown away. Parentheses make no difference. Calls through function pointers are not checked, because the property belongs to the function, not to its type.

- **`docs/spec.md` section 4.1**: after rule 2, add the sentence:
  > Arrays do not decay for `.`: an array operand is not a pointer, so `arr.m` is an error rather than `arr[0].m`. `.` on an array addresses the array itself, never one of its elements.
- **`docs/spec.md` section 2.4**: after the bullet about `#define`, add:
  > - Macros are a C feature, not a Cove one. The result of a function-like macro has no Cove type, so `.` on it is plain C member access with no auto-deref; a pointer result needs `->`.
- **`docs/spec.md` section 8**: remove the open question "**Auto-deref depth:** keep any depth, or limit to one level so indirection stays visible." and add after the list, beside the const-by-default note:
  > **Decided: auto-deref depth.** Auto-deref applies through any number of pointer levels (4.1), rather than one level to keep indirection visible.
- **`docs/tour.md` line 7**: replace the status note with: "> The `cove` toolchain is an early scaffold. Plain C and modules (sections 1 and 2), `.` on pointers (section 3, "Dot works on pointers") and must-use warnings (section 6) work today; impl blocks, traits and composition are not implemented yet, and the command-line usage may still change."
- **`README.md`** status line: "Status: early scaffold. `cove` compiles modules and the C23 core to C, auto-derefs `.` on pointers, warns about ignored results, and hands the result to a C compiler. Impl blocks, traits and composition are not implemented yet."
- **`CLAUDE.md`**:
  - Building and testing, the `make test` bullet: add "each `tests/diagnostics/<name>/main.cove`, run through `cove emit` with the options in an optional `flags` file, must print exactly the diagnostic lines in `expected.txt` (paths relative to the test directory) and fail only if one of them is an error;".
  - CLI bullet: `cove deps|emit|build|run [-Werror] <file.cove>`.
  - Architecture item 3: append "Block-scope names record their declaration in `NamePath::local`."
  - Architecture item 4 becomes: "**Type checker** (`src/sema/check*.cpp`, semantic types in `src/sema/types.h`): gives every expression a semantic type (`Expr::sem`, owned by `Program::types`), records auto-deref on `.` in `Expr::auto_derefs` for the emitter (spec 4.1), and warns about ignored results (spec 6; `-Werror` makes them errors). Method resolution and composition promotion will extend `Checker::lookup_member` (spec 3.4, 5.2)."
  - Decisions already made: add "Auto-deref on `.` applies at any pointer depth, and arrays do not decay for `.` (spec 4.1). Macros are C, not Cove: `.` on a macro result is plain C."
  - Known gaps: replace "`.` on pointers is emitted as written; there are no must-use warnings." with "The frontend cannot see the types of names from C headers or macros, so their type is unknown: `.` on an operand of unknown type is emitted as written (a pointer then needs `->`, and the C compiler reports the mistake), auto-deref stops at a pointer to an unknown type, and calls to C functions are never must-use."

---

## Potential Challenges

- **`-Werror=switch-enum`**: switches over `ExprKind`, `TypeKind`, `SemKind`, `BuiltinKind` and `MemberLookup::Outcome` must list every enumerator, as `expr_text` does; never rely on `default`.
- **`-Werror=shadow` and `-Werror=conversion`**: `auto_derefs` is `int`, so cast it with `static_cast<size_t>` when building the `*` string; avoid locals named like members (`type`, `tag`).
- **Duplicate diagnostics**: never compute an expression's type outside `check_expr`; the memo in `Expr::sem` is what keeps each error and comma warning single.
- **Line numbers in diagnostics tests**: `expected.txt` holds `line:column` positions derived from the files in the addendum; edit both together.
- **Pointer stability**: `LocalRef` points into `std::vector<Param>` and `std::vector<Enumerator>`; nothing appends to those vectors after parsing.[^params-stable]
- **Typedefs of pointers from C** (`typedef struct S *SP;` in a header): `sp.x` cannot auto-deref, because `SP` is unknown. The C compiler reports `.` on a pointer at the Cove line via `#line`. This is the documented known gap.
- **Function length**: keep `compute_type` a dispatcher and each helper under ~30 lines, per `~/.claude/CODE_CONVENTIONS.md`; every function gets a `/** */` doc comment.

---

## Critical Files

- [src/sema/resolve.cpp](src/sema/resolve.cpp) — the traversal the checker mirrors, the error-count pattern of `resolve_names`, and the local scopes that gain `LocalRef`.
- [src/parse/ast.h](src/parse/ast.h) — annotation conventions (`c_name`, `sym`), the `Ast` arena pattern, `Expr` operand layout (line 335–341).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `expr_text`, where annotations become C.
- [src/parse/parser_internal.h](src/parse/parser_internal.h) — the precedent for a class split across files.
- [src/sema/collect.cpp](src/sema/collect.cpp) — how `Symbol::decl`, `definition`, `tag_def` are set, including `typedef struct X X;` aliases (line 167).
- [src/sema/symbols.h](src/sema/symbols.h), [src/program.h](src/program.h) — symbol fields and program ownership.
- [src/support/diag.cpp](src/support/diag.cpp) — `warning`, `error`, global counters.
- [src/main.cpp](src/main.cpp) — stage order in `run_frontend`, option parsing.
- [tests/run.sh](tests/run.sh), [tests/run/c_core/main.cove](tests/run/c_core/main.cove) — the runner and the C23 forms (anonymous unions, local types, function pointers) the checker must type without false errors.
- [docs/spec.md](docs/spec.md) sections 3.4, 4, 5.2, 6, 8.

---

## Non-Goals

- Impl blocks, traits, `compose`, `self`, `Self`, `T::f` and method calls: the parser keeps rejecting them; their plans extend this one.
- Value categories (lvalue or not) and temporaries for method receivers (spec 3.4 step 6): needed only for method calls.
- Promoted names in designated initializers (spec 5.5).
- Full C checking: assignment and argument compatibility, argument counts, qualifier rules, value-based literal types, target-specific sizes. The C compiler still reports these.
- Reading C headers through libclang, and interpreting macros.
- Must-use for C functions marked `[[nodiscard]]` in headers (needs libclang), and for calls through function pointers.
- Warning controls other than `-Werror`.
- Resolving spec section 8's other open questions (auto-deref depth is decided, see decision 3).

---

## Addendum: How later plans slot in

| Spec rule | Where it goes |
|---|---|
| 3.4 step 1, auto-deref before member lookup | already done: `member_type`'s pointer loop |
| 3.4 steps 2–4, field, then inherent method, then trait method | `lookup_member`: after the field search at a depth, search methods; `MemberLookup` gains a member kind and the method's symbol |
| 3.4 step 5 and 5.2, depth search over composed structs | `lookup_member` becomes a loop over depths; `TagInfo` gains the composed fields found by `collect_fields`; `MemberLookup` gains the path of composed fields and an `Ambiguous` outcome for same-depth clashes |
| 4.1 rule 4, `self` gets the original pointer when it pointed straight at the struct | `auto_derefs == 1` on the callee's member expression says so |
| 3.4 step 6, `self = &expr` or a temporary | a call annotation on `Expr`, printed by `call_text` in `c_printer.cpp` |
| 5.3, promoted methods get `&c.base` | the composed-field path from `MemberLookup` |
| 6 for methods, `[[discardable]]` on impl functions | `warn_unused_result` learns to read a method callee |

---

## Addendum: Test files

Line and column numbers in each `expected.txt` were computed from these exact files.

### `tests/run/auto_deref/main.cove`

```
// Auto-deref on '.' (spec 4): any pointer depth, through calls, array elements, casts and typedefs.
import c "stdio.h";

struct Vec2 { float x, y; }
struct Node { int value; struct Node *next; }
struct Holder { Node *head; Node nodes[2]; }

typedef Node *NodePtr;

// Tour section 3, "Dot works on pointers".
int sum(Node *n) {
    int total = 0;
    for (; n; n = n.next)        // n->next
        total += n.value;        // n->value
    return total;
}

static Node *second(Node *n) { return n.next; }

int main() {
    Node c = { 3, nullptr }, b = { 2, &c }, a = { 1, &b };
    Node *pa = &a;
    Node **pp = &pa;
    Node ***ppp = &pp;
    printf("%d\n", sum(&a));                                    // 6
    printf("%d %d %d\n", pa.value, pp.value, ppp.value);        // 1 1 1
    printf("%d\n", pa.next.next.value);                         // 3
    printf("%d\n", second(&a).value);                           // 2: a function result
    Node *list[2] = { &a, &c };
    printf("%d %d\n", list[0].value, list[1].value);            // 1 3: array elements
    NodePtr np = &b;
    printf("%d\n", np.value);                                   // 2: a typedef of a pointer
    Holder h = { &a, { { 7, nullptr }, { 8, nullptr } } };
    Holder *hp = &h;
    printf("%d %d\n", hp.head.next.value, hp.nodes[1].value);   // 2 8
    pp.value = 10;                                              // assignment through two levels
    printf("%d %d\n", a.value, (&a).value);                     // 10 10
    printf("%d\n", ((Node *)hp.head).value);                    // 10: a cast
    printf("%d\n", (int)(sizeof pa.value == sizeof(int)));      // 1: inside sizeof
    Vec2 v = { 1, 2 };
    Vec2 *vp = &v;
    vp.x += 2;
    printf("%.1f %.1f\n", vp.x, vp->y);                         // 3.0 2.0: '->' still works
    return 0;
}
```

`tests/run/auto_deref/expected.txt`:

```
6
1 1 1
3
2
1 3
2
2 8
10 10
10
1
3.0 2.0
```

### `tests/run/unknown_types/main.cove`

```
// Expressions typed by C headers or macros, which cove cannot see yet (CLAUDE.md, known gaps).
import c "stdio.h";
import c "stdlib.h";
import c "time.h";

#define FIRST(list) ((list)[0])
#define MAKE_DIV() div(17, 5)

struct Node { int value; struct Node *next; }

int main() {
    // Values of unknown type: '.' is emitted as written.
    div_t d = div(7, 2);
    printf("%d %d\n", d.quot, d.rem);                 // 3 1
    printf("%d %d\n", div(9, 4).quot, MAKE_DIV().rem); // 2 2

    // A pointer to a struct from C: the pointer level is known, so '.' auto-derefs.
    struct tm moment = { 0 };
    struct tm *mp = &moment;
    mp.tm_year = 124;
    printf("%d\n", mp.tm_year);                       // 124

    // NULL is a macro of unknown type; the known pointer branch decides the conditional's type.
    Node n = { 5, NULL };
    Node *p = &n;
    printf("%d\n", (p != NULL ? p : NULL).value);     // 5

    // A macro result of unknown type gets no auto-deref, so a pointer needs '->'.
    Node *nodes[1] = { &n };
    printf("%d\n", FIRST(nodes)->value);              // 5
    return 0;
}
```

`tests/run/unknown_types/expected.txt`:

```
3 1
2 2
124
5
5
```

### `tests/diagnostics/must_use/`

`main.cove`:

```
// Must-use results (spec 6): which ignored calls warn.
import lib;
import c "stdio.h";

int parse(const char *s) { return s[0] - '0'; }
[[discardable]] int reset(int *counter) { *counter = 0; return 0; }
void log_line(const char *s) { printf("%s\n", s); }
static int step(int *i) { return ++*i; }

int main() {
    int counter = 5;
    int (*fp)(const char *) = parse;

    parse("1");                         // warns
    (parse("2"));                       // warns
    (void)parse("3");                   // explicit discard
    int n = parse("4");                 // used
    parse("5"), parse("6");             // warns twice
    n ? parse("7") : parse("8");        // warns twice
    n = (parse("9"), 1);                // warns: left operand of a comma
    reset(&counter);                    // [[discardable]]
    log_line("hi");                     // returns void
    printf("%d\n", n);                  // a C function
    fp("1");                            // a call through a pointer
    lib::twice(n);                      // warns: a function from another module
    for (int i = 0; i < 2; step(&i))    // warns: the increment clause
        ;
    return 0;
}
```

`lib.cove`:

```
int twice(int x) { return 2 * x; }
```

`expected.txt`:

```
main.cove:14:5: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:15:6: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:18:5: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:18:17: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:19:9: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:19:22: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:20:10: warning: result of 'parse()' is unused; cast it to (void) to discard it (spec 6)
main.cove:25:5: warning: result of 'lib::twice()' is unused; cast it to (void) to discard it (spec 6)
main.cove:26:28: warning: result of 'step()' is unused; cast it to (void) to discard it (spec 6)
```

### `tests/diagnostics/must_use_werror/`

`main.cove`:

```
// -Werror turns must-use warnings into errors (spec 6).
int parse(const char *s) { return s[0]; }

int main() {
    parse("1");
    return 0;
}
```

`flags`:

```
-Werror
```

`expected.txt`:

```
main.cove:5:5: error: result of 'parse()' is unused; cast it to (void) to discard it (spec 6) [-Werror]
```

### `tests/diagnostics/expression_types/`

`main.cove`:

```
// Expression types, observed through the error for '.' on an operand that is not a struct (spec 4.1).
import c "stdio.h";

struct P { int x; }
enum E { A }
typedef P *PP;
int f(void);
static double g(int a) { return a; }

int main() {
    int i = 0;
    int *ip = &i;
    P p = { 1 };
    PP pp = &p;
    char s[4] = "abc";
    long l = 0;
    unsigned u = 0;
    FILE *file = stdout;

    (1u + l).x;              // long
    (u + 1ul).x;             // unsigned long
    ('a' + (char)1).x;       // int
    (1.0f * 2).x;            // float
    (1.0 + 2.0f).x;          // double
    (i < l).x;               // int
    ip.x;                    // int *
    (ip + 1).x;              // int *
    s.x;                     // char[]
    s[0].x;                  // char
    A.x;                     // int
    f.x;                     // int (void)
    g(1).x;                  // double
    (i ? ip : nullptr).x;    // int *
    nullptr.x;               // nullptr_t
    pp.x.x;                  // int, after auto-deref through the typedef
    (&p).y;                  // no member named 'y'
    printf("x").x;           // unknown type: no diagnostic
    file.x;                  // pointer to an unknown type: no diagnostic
    (sizeof i).x;            // unknown type (size_t): no diagnostic
    return 0;
}
```

`expected.txt`:

```
main.cove:20:14: error: '.x' needs a struct or union, but the operand has type 'long' (spec 4.1)
main.cove:21:15: error: '.x' needs a struct or union, but the operand has type 'unsigned long' (spec 4.1)
main.cove:22:21: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:23:16: error: '.x' needs a struct or union, but the operand has type 'float' (spec 4.1)
main.cove:24:18: error: '.x' needs a struct or union, but the operand has type 'double' (spec 4.1)
main.cove:25:13: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:26:8: error: '.x' needs a struct or union, but the operand has type 'int *' (spec 4.1)
main.cove:27:14: error: '.x' needs a struct or union, but the operand has type 'int *' (spec 4.1)
main.cove:28:7: error: '.x' needs a struct or union, but the operand has type 'char[]' (spec 4.1)
main.cove:29:10: error: '.x' needs a struct or union, but the operand has type 'char' (spec 4.1)
main.cove:30:7: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:31:7: error: '.x' needs a struct or union, but the operand has type 'int (void)' (spec 4.1)
main.cove:32:10: error: '.x' needs a struct or union, but the operand has type 'double' (spec 4.1)
main.cove:33:24: error: '.x' needs a struct or union, but the operand has type 'int *' (spec 4.1)
main.cove:34:13: error: '.x' needs a struct or union, but the operand has type 'nullptr_t' (spec 4.1)
main.cove:35:10: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:36:10: error: 'struct P' has no member named 'y'
```

---

## Notes

[^annotate]: The alternative was a separate lowering step that rewrites the AST, inserting `Unary *` nodes in front of member operands. It was rejected for three reasons. The codebase's only precedent for handing later stages' results to the emitter is annotation (`c_name`, `sym`). New nodes would need their own semantic types and locations, which blurs what "the typed AST" means. And the impl plan's method calls (`c.inc(2)` → `Counter__inc(&c, 2)`) fit the same pattern: an annotation on the call that `call_text` prints. The emitter stays the one place that knows C spellings.

[^local-ref]: Without `NamePath::local`, the checker would need its own block-scope stack that repeats the resolver's push/pop rules (compound statements, `for`, parameter scopes, local tags and enumerators). Two copies of those rules can drift apart and resolve a name differently. Recording the binding where it is decided also makes expression checking independent of context, which is what lets `decl_type` check an `auto` initializer early and still get the right answer.

[^table-in-program]: Struct types cross modules (`b::Point` used by value in `main`), so the table cannot be per module. `Expr::sem` pointers must outlive the checker, because the emitter runs later and future stages (method calls) read them. `Program` already owns everything that lives for the whole compilation.

[^sizeof-unknown]: `size_t` is a typedef from `<stddef.h>`, which the frontend cannot see. Inventing `unsigned long` would be wrong on LLP64 targets and would make the type spellings in diagnostics depend on the host. Nothing in this plan needs the integer type of a `sizeof`; the operand is still checked, so auto-deref inside `sizeof` works.

[^cond-pointer]: In valid C, a conditional with one pointer branch has pointer type: the other branch is a null pointer constant (`NULL`, `0`) or another pointer. Taking the known pointer makes the common `c ? p : NULL` idiom typeable. The answer is only wrong when the unknown branch is a genuine `void *` of a different pointee. Then `.` on the result is invalid C anyway, and the C compiler reports it.

[^known-levels]: The checker knows those levels are pointers, so dereferencing them is exactly what spec 4.1 asks. If the unknown pointee is itself a pointer (a C typedef of a pointer), one more level was needed. The emitted `->` or `.` is then rejected by the C compiler, at the Cove line thanks to `#line`. Stopping with an error instead would reject valid code such as `FILE *` uses whenever the pointee happens to be a struct.

[^unknown-dot]: A diagnostic here would fire on every member access to a value of a C type (`d.quot` with `div_t d`), which is valid C and must keep compiling (spec 1: most valid C remains valid Cove). `.` on a pointer is never valid C, so the only case the frontend misses is one the C compiler always rejects, pointing at the Cove line via `#line`. When libclang import lands, most of these operands get real types and the case shrinks to macro results, which stay plain C by design (decision 2).

[^arrays]: Spec 4.1 rule 1 reads "while the type of `expr` is a pointer type". Array-to-pointer decay is a conversion, not part of an array's type, so the plan does not apply it before `.`. The user decided against decay (decision 1); changing it is a one-line change in `member_type` plus the `s.x` line of the `expression_types` test.

[^member-errors]: A missing member in a complete struct is a C error too, but the checker cannot give the member a type without finding it, and composition (spec 5.2) will make member lookup a Cove rule, with Cove-specific errors such as same-depth clashes. Reporting it now keeps one code path for all member errors. `->` on a non-pointer stays with the C compiler because spec 4.2 keeps `->` as plain C.

[^arrow-form]: Spec 4 writes the lowering as `(*n).value` and `(**pp).value`. The plan emits the equivalent `n->value` and `(*pp)->value`, which match the spec's own comments ("same as n->value", "n->next->value") and read like hand-written C.

[^discarded]: These are C's "discarded-value expression" rules, which `[[nodiscard]]` (spec 6) is defined by. In C the attribute belongs to the function declaration, not to the function's type, so a call through a function pointer is never a "nodiscard call". The spec 6 bullet in Documentation Impact writes this down, since spec 6 only says "a call whose result is ignored".

[^warn-loc]: A `Call` node's location is its `(` token (`parse_postfix_tail` takes the location before accepting `(`). The callee's location points at the function name, which is what the user looks for, and works for qualified names (`lib::twice` reports at `lib`).

[^werror-scope]: Spec 6 says the check "is done by the Cove frontend, so it does not depend on the C compiler or backend. `-Werror` makes it an error." Passing `-Werror` on to the C compiler as well would fail builds on warnings in generated code, which the user cannot fix in Cove source. `--cflag -Werror` already exists for anyone who wants that. Appending ` [-Werror]` follows gcc's way of saying why a warning became an error.

[^diag-tests]: The `errors` kind matches one substring and requires failure, so it cannot check that a warning appears without failing, that no warning appears, or several errors in one file. Run tests ignore stderr. Comparing exact diagnostic lines catches wrong locations, wrong order and extra diagnostics, and `flags` covers `-Werror` without a second mechanism. Keeping `errors` unchanged avoids touching 18 existing tests.

[^memo]: Memoizing on the node also makes the order in which declarations are visited irrelevant: a global `auto` variable used in an earlier function is typed when first needed. Recursion (an `auto` initializer that names its own variable, or a typedef that reaches itself through `typeof`) is invalid C; the in-progress markers turn it into unknown instead of infinite recursion.

[^lp64]: The last case of the usual arithmetic conversions depends on whether the signed type can represent every value of the unsigned one (C23 6.3.1.8). The plan picks the signed type, which is right on LP64 targets (Linux, macOS). On LLP64 (Windows) `unsigned int + long` would be `unsigned long`. Only diagnostics' type spellings can observe this; auto-deref and must-use never depend on integer types.

[^literals]: C picks an unsuffixed literal's type from its value (`3000000000` is `long` on LP64), which depends on target sizes. Suffix-only typing is exact for all but very large literals and, like the previous footnote, can only show up in diagnostic spellings.

[^c-tags]: Tags that no Cove module declares come from C headers. Keying them by kind and name gives `struct tm` the same `TagInfo` everywhere, so `same_type` works across declarations. They have `def == nullptr`, so their members are unknown and `lookup_member` returns `Incomplete` rather than a false "no member" error.

[^no-dead-groundwork]: A depth loop over composed fields that can never exist (the parser rejects `compose`) would be dead code with nothing to test it. Routing every member lookup through `lookup_member`, with an outcome enum the caller switches on, is enough for the composition and impl plans to extend the function and the result type in place. Callers do not change. The addendum lists the exact extensions.

[^params-stable]: Function `Param`s live in `Type::params` and enumerators in `TagDecl::enumerators`. Both vectors are filled once by the parser. Nodes are never moved, because `Ast` stores them in deques ([src/parse/ast.h:418](src/parse/ast.h#L418)).

---

## Implementation Notes

One small deviation: `check_internal.h` has helpers the plan's Internal Structure does not list (`operand_type`, `assign_type`, `sizeof_type`, `additive_type`, `pointer_branch_type`, `cast_type`, `integer_literal_type`, `float_literal_type`, `member_target`, `member_of_record`). They keep `compute_type` a one-line-per-case dispatcher and every function under about 30 lines, as the plan and `CODE_CONVENTIONS.md` require; `TypeTable` also gained a private `make_tag`. CLAUDE.md adds one sentence that method resolution and composition promotion never happen in the parser. Beyond the plan's tests, `tests/run/local_types` and `tests/diagnostics/member_errors` were added to pin block-scope types, C11 anonymous members, `_Generic`, recursive structs and the missing-member errors, which the plan's tests did not reach.

Manual check of C23 `auto` and `typeof` (gcc 13): the plan's sample program run with `cove run` exits with status 0, and `cove emit` shows `q->value + r->value` in the generated C.
