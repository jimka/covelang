---
depends-on: [type-checker, impl-blocks-and-traits]
touches-shared: [src/parse/ast.h, src/parse/parser_internal.h, src/parse/parser.cpp, src/parse/parse_decl.cpp, src/sema/types.h, src/sema/types.cpp, src/sema/check_internal.h, src/sema/check.cpp, src/sema/check_expr.cpp, src/sema/check_type.cpp, src/backend/c_printer.h, src/backend/c_printer.cpp, docs/spec.md, docs/tour.md, CLAUDE.md, README.md]
---

# Struct Composition — Implementation Plan

## Overview

This plan implements spec section 5: `compose T name;` fields in struct bodies, with `T` possibly module-qualified (5.1); member lookup that searches the composed structs one depth at a time and promotes their fields and methods (spec 3.4 step 5, 5.2); promoted method calls whose `self` is the composed field's address (5.3, 3.4 step 6), also through auto-deref and for receivers that are not lvalues; static functions and trait impls that are not promoted (5.3); no overriding (5.4); designated initializers with promoted names and the error for mixing them with `.base = { … }` (5.5); and no implicit conversions (5.6). A promoted access lowers to the full field path in C.

Four stages change. The parser reads `compose T name;` in a struct body as an ordinary member group marked `DeclGroup::is_compose` ([src/parse/parse_decl.cpp:795](src/parse/parse_decl.cpp#L795)). The type checker validates the composed type, turns `Checker::lookup_member` into a depth search ([src/sema/check_type.cpp:195](src/sema/check_type.cpp#L195)), records the composed fields of each promoted access in `Expr::composed_path`, and checks designated initializers against the type they initialize, recording `Designator::composed_path` ([src/sema/check.cpp:137](src/sema/check.cpp#L137)). The emitter prints both paths ([src/backend/c_printer.cpp:94](src/backend/c_printer.cpp#L94)). Resolution, collection and type ordering need no change, because a composed field is an ordinary by-value member.

Tour sections 5 and 8 become run tests, and the spec, tour, README and CLAUDE.md drop "not implemented". Where the spec is silent the plan picks a default; each one is listed under [Decisions](#decisions), where the user accepted it.

---

## Architecture Decisions

### A composed field is an ordinary member group with a flag

`compose T name;` parses into a `GroupKind::Declarations` group with `base` set to a `TypeKind::Named` type for `T`, one `Decl` for `name`, and the new flag `DeclGroup::is_compose`. Every stage that walks struct members (resolver, checker, type ordering, `group_text`) then handles it unchanged, and the emitted C is `struct shapes__Shape base;`. This mirrors `Decl::has_self`, a flag on an ordinary node that tells later stages about a Cove feature ([src/parse/ast.h:265](src/parse/ast.h#L265)).[^group-flag]

The parser accepts exactly `compose <type name> <field name> ;` and only in a struct body (also a block-scope struct or an anonymous struct member), never in a union. Anything else is a parse error:

| Source | Error |
|---|---|
| `union U { compose S s; }` | `'compose' is only allowed in a struct body, not in a union (spec 5.1)` |
| `compose S s;` outside a struct body | `'compose' declares a struct member; it is only allowed in a struct body (spec 5.1)` |
| `compose struct S s;` | `expected a struct type name after 'compose' (spec 5.1)` |
| `compose S *p;` | `cannot compose through a pointer; v0 composes by value only (spec 5.1, 8)` |
| `compose S;` | `expected the name of the composed field, found ';'` |
| `compose S a, b;`, `compose S a : 3;`, `compose S a[2];` | `a compose member declares one field by value, as in 'compose T name;' (spec 5.1)` |

### The checker validates the composed type

`check_tag` ([src/sema/check.cpp:126](src/sema/check.cpp#L126)) calls the new `check_composed_fields`, which lowers each composed field's type and requires an unqualified, complete struct defined in Cove. The test is the new free function `composable_struct(const SemType *)` in `types.cpp`; member lookup uses the same function, so lookup never promotes through a type validation rejected. Typedefs are resolved by lowering, so `compose V base;` with `typedef struct Vec2 V;` is accepted.[^validate-in-checker]

| `compose X f;` where `X` is | Error at `X` |
|---|---|
| a union, enum or non-struct (`union U`, `int`, `enum Mode`) | `cannot compose 'X', which is 'union U': compose needs a struct type (spec 5.1)` |
| a qualified struct (`typedef const S CS;`) | `cannot compose 'CS', which is 'const struct S': compose needs an unqualified struct type (spec 5.1)` |
| a struct with no visible definition (`struct Fwd;`) | `cannot compose 'Fwd': 'struct Fwd' has no definition the compiler can see; compose needs a struct defined in Cove (spec 5.1)` |
| unknown (a C typedef such as `FILE`) | `cannot compose 'FILE': its type comes from C or is unknown, and compose needs a struct defined in Cove (spec 5.1)` |

### Member lookup is a depth search in `lookup_member`

`Checker::lookup_member` keeps its signature and becomes a loop over depths, at the slot the impls plan reserved ([plans/implemented/impl-blocks-and-traits.md](plans/implemented/impl-blocks-and-traits.md), "Addendum: How composition slots in"). Depth 0 is the struct itself. Depth d + 1 holds, for each struct at depth d, each of its composed fields, in field order. In each struct the old per-struct rule applies unchanged (spec 3.4 steps 2–4): an own field, else an inherent method in scope, else exactly one trait method in scope.[^depth-search]

At one depth:

| Structs at the depth that provide `m` | Result |
|---|---|
| none | go one depth further |
| one | that member, with the composed fields leading to it as the path |
| two or more, of any kind (field and field, field and method, a diamond) | the new outcome `Clash`, reported only when used: `'x' is ambiguous in 'struct D': 'left.a.x' and 'right.a.x' are at the same depth; write the full path (spec 5.2)` |

| Lookup | Found | Why |
|---|---|---|
| `c.x`, `Circle { compose Shape base; float r; }` | field `x` of `Shape`, path `base` | depth 1 |
| `c.area()` with `impl Circle { area }` and `impl Shape { area }` | `Circle::area`, no path | depth 0 shadows depth 1 |
| `s.area` with `Sized { compose Shape base; float area; }` | field `area`, no path | a field shadows a deeper method |
| `t.x()` with `impl Spot { float x() }` and `Spot` composing `Shape` | `Spot::x` | a method shadows a deeper field |
| `g.y`, `Ring { compose Circle outer; int x; }` | field `y` of `Shape`, path `outer.base` | depth 2 |
| `d.x`, `D { compose B left; compose C right; }`, both composing `A` | `Clash` | diamond: two paths at depth 2 |

`MemberLookup` gains `path` (the composed `Field`s, outermost first) and `clashes` (the dotted candidates for the message). Same-depth clashes get their own outcome rather than reusing `Ambiguous`.[^clash-outcome]

### Static functions count only at depth 0, and only as a fallback

A static function is never promoted (spec 5.3). The depth search looks only for fields and methods. When no depth provides the name, `lookup_unpromoted` returns a static function of the struct itself as before, so `c.new()` with `impl Circle { static … new }` still says "call it as `Circle::new()`". A static function of a composed struct is ignored, so `c.new()` with only `Shape::new` gives `'struct Circle' has no member named 'new'`. `T::f` stays at depth 0 in the resolver (`resolve_static_path`), and `Tr::m(p)` and `find_trait_impl` stay at depth 0 in the checker, so trait impls do not transfer.[^statics]

### Promoted methods follow the impl scope rule

A composed struct's methods are found with the same `lookup_impl_function` call, from the current module, so spec 3.5 applies unchanged: the impl's module must be the current module or imported directly. An out-of-scope method is not a candidate, so the search goes on to other structs and deeper depths. If nothing is found, the first out-of-scope function found at any depth gives the existing hint (`out_of_scope_hint`). Promoted fields need no import.[^scope]

### A promoted access is an annotation the emitter prints

`find_member` copies the lookup's path into the new `Expr::composed_path` (field names, outermost first). `member_text` prints it between the operator and the member, and `receiver_text` prints it into the receiver. Initializers get the same annotation on `Designator::composed_path`, printed by `designator_text`. This is the same pattern as `Expr::auto_derefs`, `Expr::method` and `Expr::receiver` ([src/parse/ast.h:440](src/parse/ast.h#L440)): the checker decides, the AST mirrors the source, and the emitter prints the C form.[^annotation]

| Cove | `auto_derefs` | `composed_path` | Emitted C |
|---|---|---|---|
| `c.x` | 0 | `base` | `c.base.x` |
| `p.x` (`Circle *p`) | 1 | `base` | `p->base.x` |
| `pp.x` (`Circle **pp`) | 2 | `base` | `(*pp)->base.x` |
| `g.y` (`Ring g`) | 0 | `outer`, `base` | `g.outer.base.y` |
| `pin.x`, composed field `at` inside an anonymous struct member | 0 | `at` | `pin.at.x` |
| designator `.x` in a `Circle` list | — | `base` | `.base.x = 1` |
| designator `.base.x` in a `Ring` list | — | `outer` on `.base` | `.outer.base.x = 6` |

### Promoted method receivers keep the three receiver kinds

`ReceiverKind` and `receiver_kind` ([src/sema/check_impl.cpp:76](src/sema/check_impl.cpp#L76)) do not change. `receiver_text` appends the call's `composed_path` to the receiver it already prints:

| Receiver of `x.move(1, 1)` (`move` from `Shape`) | `ReceiverKind` | `self` argument |
|---|---|---|
| `c` (`Circle` lvalue) | `Address` | `&c.base` |
| `g` (`Ring` lvalue, depth 2) | `Address` | `&g.outer.base` |
| `p` (`Circle *`) | `Pointer` | `&p->base` |
| `pp` (`Circle **`) | `Pointer` | `&(*pp)->base` |
| `self` inside a `Circle` method | `Pointer` | `&self->base` |
| `make_circle(5)` (not an lvalue) | `Temporary` | `(struct shapes__Shape[1]){ main__make_circle(5).base }` |
| `c` calling its own `Circle::area` (no path) | `Address` | `&c`, as today |

The temporary holds a copy of the composed field, not of the whole receiver.[^temporary-field] All forms were compiled with gcc 13 and clang 18.[^validated-c]

### `->` does not promote

`p->x` where `x` is promoted is an error that suggests `.`: `'b' is promoted through 'left'; use '.' or write the full path 'left.b', since '->' keeps its C meaning (spec 4.2, 5.2)`. `p->base` and `p->base.x` work, because `base` is an own field. This matches the user's earlier decision that `p->m()` is an error that suggests `.`; `method_call_type` already reports promoted methods called through `->` with that message.[^arrow]

### C11 anonymous members are depth 0

The fields of an anonymous struct or union member are the struct's own fields, as in C and as `collect_fields` already flattens them. A `compose` member inside an anonymous struct member is flattened too and promotes into the enclosing struct like one declared directly: `pin.x` lowers to `pin.at.x`, which is valid C.[^anonymous]

### By-value cycles cannot loop the search

`next_depth` skips a composed struct that is already the root or on the entry's own path. A by-value cycle (`struct A { compose B b; }`, `struct B { compose A a; }`) is still reported later by the emitter's `TypeOrder` ("type definitions contain each other by value", [src/backend/emit_c.cpp:137](src/backend/emit_c.cpp#L137)).

### Initializers are checked against the type they initialize

`check_initializer` gains a `target` parameter: the type the initializer initializes, or null when unknown. `check_group` passes `decl_type(decl)` and `cast_type` passes the compound literal's type. A brace list is walked item by item (`check_initializer_list`, in the new `check_compose.cpp`). Each field designator is looked up with `lookup_member`, like `.` (spec 5.5), in the type the previous designator reached, and its path is recorded. Each nested list is checked against the type of the subobject it initializes.[^designators]

| Designator in a list of type | Result |
|---|---|
| `.x` in `Circle` | field `x`, path `base`: `.base.x` |
| `.base.x` in `Ring` | `.base` has path `outer`; then `x` in `Shape`: `.outer.base.x` |
| `.sum` in `Circle` (`sum` a method of `Shape`) | `'sum' names a function of 'struct Shape', not a field; a designator names a field (spec 5.5)` |
| `.z` in `Circle` | `'struct Circle' has no member named 'z'` (new: the C compiler reported this before) |
| `.v` in `Two { compose A a; compose B b; }` | the `Clash` error |
| any designator in a list of unknown type | emitted as written |

A positional item (no designator) needs to know which subobject it initializes. The checker follows C's position rule only while it is certain (C11 6.7.9p17–20), using a cursor:

| List type | Positional item's type | Position is lost after |
|---|---|---|
| array of `E` | `E` | an item whose value is not a brace list while its subobject is a struct, union or array of a different type (brace elision), or an item with two or more designators |
| struct | the next top-level member in declaration order (an anonymous member counts as one member; unnamed bit-fields are skipped) | the same, or a designator that is not a single top-level member of this struct |
| union | the first member, for the first positional item only | the same |
| anything else, or unknown | unknown | — |

A single designator of the list's own object restarts the cursor after that member (`.r = 1` in a struct, `[2] = …` in an array), as in C. While the position is lost, positional items have unknown type, and designators in their nested lists are emitted as written.[^cursor]

### The mixing rule compares resolved field paths

For each designated item the checker keeps the field path its leading field designators reach, composed fields included, and marks which entries promotion inserted. An item initializes a composed field as a whole when every designator is a field, all resolved, and the last field is composed. Another item in the same list is an error when its path extends the whole item's path and promotion inserted the whole item's last field.[^mixing]

| Items in one list | Paths | Error? |
|---|---|---|
| `.x = 1, .base = { 0, 0 }` (Circle) | `base*, x` and `base` | yes, at `.x`, note at `.base` |
| `.base = { 0, 0 }, .base.x = 1` | `base` and `base, x` | no: the path is written out, C's meaning |
| `.outer = { … }, .y = 2` (Ring) | `outer` and `outer*, base*, y` | yes, through `outer` |
| `.outer.base = { 1, 2 }, .x = 3` (a `Ring` with no own `x`, as in `compose_initializers`) | `outer, base` and `outer*, base*, x` | yes, through `outer.base` |
| `.outer = { .r = 1 }, .x = 3` (Ring's own `x`) | `outer` and `x` | no |

(`*` marks an entry promotion inserted.) The message is `'.x' is promoted through 'base', which this initializer also initializes as a whole; use one form or the other (spec 5.5)`, at the promoted designator, with the note `'base' is initialized as a whole here` at the whole item's first designator.

### A positional item cannot follow a promoted designator

`{ .x = 1, 2 }` for a `Circle` is an error at `2`: `a positional initializer cannot follow the promoted designator '.x'; designate it as well (spec 5.5)`. It is reported once per list. Any designated item clears the condition.[^positional]

### Where the spec is silent

The plan implements a default for each point below, which the user accepted (see [Decisions](#decisions)). Spec section 8's open questions (implicit upcasting, downcasting, pointer composition, const self) stay open: `compose T *p;` is a parse error, and passing `&c` where a `Shape *` is expected is left to the C compiler (spec 5.6).

---

## Public API

All declarations are internal to the compiler; nothing outside `src/` sees them.

### `src/parse/ast.h`

```cpp
struct DeclGroup {
    // ... existing members ...

    /** A `compose T name;` struct member (spec 5.1): `base` is the type name T and `decls` holds the one field. */
    bool is_compose = false;
};

struct Designator {
    bool is_field = false;
    Ident field;
    Expr *index = nullptr;

    /** Type checking: for a field designator naming a promoted field, the composed fields before it, outermost first (spec 5.5). */
    std::vector<std::string> composed_path;
};

struct Expr {
    // ... existing members, after `receiver` ...

    /** Type checking: for `.m` found in a composed struct, the composed fields leading to it, outermost first (spec 5.2). */
    std::vector<std::string> composed_path;
};
```

### `src/sema/types.h`

```cpp
/** A named member of a struct or union. */
struct Field {
    std::string name;
    const SemType *type = nullptr;
    bool is_composed = false;  // declared with `compose` (spec 5.1)
};

/** The struct a `compose` field of type `type` promotes from: an unqualified struct with a definition; else null. */
TagInfo *composable_struct(const SemType *type);
```

### `src/sema/check_internal.h`

```cpp
/** The outcome of looking up member `m` in a struct or union (spec 3.4 steps 2–5, 4.1 rule 3, 5.2). */
struct MemberLookup {
    // Existing members keep their comments; only `Clash`, `path` and `clashes` are new.
    enum class Outcome : uint8_t {
        Field,
        Method,
        NotFound,
        Ambiguous,
        /** Two or more structs at the same composition depth provide the name (spec 5.2). */
        Clash,
        Incomplete,
    };

    Outcome outcome = Outcome::NotFound;
    const Field *field = nullptr;
    const Symbol *function = nullptr;
    std::vector<const Symbol *> candidates{};

    /** Field, Method, Ambiguous: the composed fields the member was found through, outermost first; empty at depth 0. */
    std::vector<const Field *> path{};

    /** Clash: each candidate as a dotted path, `left.a.x`, in search order. */
    std::vector<std::string> clashes{};
};

/** A struct the depth search reaches (spec 5.2): the composed fields leading to it from the searched struct, and its tag. */
struct ComposedStruct {
    std::vector<const Field *> path;
    TagInfo *tag = nullptr;
};

/** A top-level member of a struct, for positional initializers: its name (empty for an anonymous member) and type. */
struct InitMember {
    std::string name;
    const SemType *type = nullptr;
};

/** Where the next positional item of a brace list goes, while the checker can follow C's rule (C11 6.7.9p17). */
struct InitCursor {
    const SemType *element = nullptr;         // array lists: the element type
    std::vector<InitMember> members;          // struct lists: top-level members; union lists: the first member only
    size_t next = 0;                          // struct and union lists: index into `members`
    bool lost = false;                        // the position can no longer be followed
    const Ident *after_promoted = nullptr;    // the previous item's promoted designator, if it had one (spec 5.5)
};

/** A designated item of a brace list after lookup (spec 5.5). */
struct DesignatedFields {
    std::vector<const Field *> fields{};      // the fields the leading field designators reach, composed fields included
    std::vector<bool> inserted{};             // per entry of `fields`: true if promotion inserted it
    const Ident *promoted_at = nullptr;       // the first designator resolved through promotion
    const Ident *first = nullptr;             // the first designator, if it names a field
    bool is_whole = false;                    // all designators are fields, all resolved, the last one composed
};

/** True for a C11 anonymous struct or union member: no declarators and an unnamed tag definition. */
bool is_anonymous_member(const DeclGroup &group);

/** The names of `path`'s fields, for `Expr::composed_path` and `Designator::composed_path`. */
std::vector<std::string> field_names(const std::vector<const Field *> &path);

/** `path`'s field names joined with `.`, as in `outer.base`. */
std::string dotted_path(const std::vector<const Field *> &path);

class Checker {
    // ... existing members; changed and new private members:

    // check.cpp
    void check_initializer(Initializer *init, const SemType *target);   // was check_initializer(Initializer *)

    // check_expr.cpp
    void report_member_lookup(const Ident &member, const SemType *target, const MemberLookup &found);  // was const Expr *

    // check_type.cpp
    MemberLookup lookup_member(TagInfo &tag, const std::string &name);             // rewritten
    MemberLookup lookup_own_member(TagInfo &tag, const std::string &name);         // new
    MemberLookup lookup_impl_member(const Symbol &type, const std::string &name);  // now methods only
    MemberLookup lookup_at_depth(const std::vector<ComposedStruct> &level, const std::string &name);
    std::vector<ComposedStruct> next_depth(const std::vector<ComposedStruct> &level, const TagInfo &root);
    MemberLookup lookup_unpromoted(TagInfo &tag, const std::string &name, const Symbol *hidden);

    // check_compose.cpp: composed fields and designated initializers (spec 5.1, 5.5)
    void check_composed_fields(const TagDecl &tag);
    void check_composed_type(const Type &written);
    void check_initializer_list(Initializer &list, const SemType *target);
    InitCursor start_cursor(const SemType *target);
    std::vector<InitMember> init_members(const TagInfo &tag);
    const SemType *designated_type(InitItem &item, const SemType *target, DesignatedFields &out);
    const SemType *designated_field(Designator &designator, const SemType *record, DesignatedFields &out, bool leading);
};
```

### `src/parse/parser_internal.h`

```cpp
    // parse_decl.cpp: specifiers
    DeclGroup *parse_compose_member(const TagDecl &tag);   // new, next to parse_struct_body
```

---

## Internal Structure

### Parser (`parse_decl.cpp`, `parser.cpp`)

`parse_struct_body` ([src/parse/parse_decl.cpp:795](src/parse/parse_decl.cpp#L795)) gains one branch, before `parse_declaration`:

```cpp
        if (peek().kind == TokenKind::Directive) {
            tag->members.push_back(parse_directive());
        } else if (at("compose")) {
            tag->members.push_back(parse_compose_member(*tag));
        } else if (!accept(";")) {
            tag->members.push_back(parse_declaration(DeclContext::Member, true));
        }
```

```cpp
/** Parse `compose T name;` (spec 5.1): a member group whose one declarator has the type name T as its type. */
DeclGroup *Parser::parse_compose_member(const TagDecl &tag) {
    Loc loc = advance().loc;

    if (tag.kind == TagKind::Union) {
        fail(loc, "'compose' is only allowed in a struct body, not in a union (spec 5.1)");
    }

    if (!at_identifier()) {
        fail_here("expected a struct type name after 'compose' (spec 5.1)");
    }

    Type *type = _ast.new_type(TypeKind::Named, peek().loc);
    type->name = parse_name_path();

    if (at("*")) {
        fail_here("cannot compose through a pointer; v0 composes by value only (spec 5.1, 8)");
    }

    DeclGroup *group = _ast.new_group(GroupKind::Declarations, loc);
    group->base = type;
    group->is_compose = true;

    Decl *decl = _ast.new_decl();
    decl->name = expect_identifier("the name of the composed field");
    decl->type = type;
    decl->group = group;
    group->decls.push_back(decl);

    if (!accept(";")) {
        fail_here("a compose member declares one field by value, as in 'compose T name;' (spec 5.1)");
    }

    return group;
}
```

`reject_unsupported_keyword` ([src/parse/parser.cpp:226](src/parse/parser.cpp#L226)) changes the `compose` message to `"'compose' declares a struct member; it is only allowed in a struct body (spec 5.1)"` and its comment to "Diagnose Cove keywords that are misplaced here." The call in `parse_explicit_type_specifier` (line 733) stays; it now gives that message for `compose` in specifier position.

### Composed fields and `composable_struct` (`types.cpp`, `check_type.cpp`, `check_compose.cpp`)

```cpp
TagInfo *composable_struct(const SemType *type) {
    bool is_struct = type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;

    return is_struct && type->quals == 0 && type->tag->def != nullptr ? type->tag : nullptr;
}
```

In `collect_fields` ([src/sema/check_type.cpp:172](src/sema/check_type.cpp#L172)), build `Field{decl->name.name, lower_type(decl->type), group->is_compose}` and replace the inline anonymous-member test with `is_anonymous_member(*group)` (same condition, moved into the new free function). Flattened anonymous members keep their `is_composed` flags, which gives the depth-0 rule for anonymous members.

`check_tag` calls `check_composed_fields(*tag)` after its existing loops. `check_composed_fields` calls `check_composed_type(*member->base)` for each member group with `is_compose`. `check_composed_type` returns at once if `composable_struct(lower_type(&written))` is non-null. Otherwise it reports one row of the validation table at `written.loc`, testing in this order: an unknown type gives the unknown row; a type that is not a struct tag gives the first row; a qualified struct gives the qualified row; anything left gives the no-definition row. The name in the message is `written.name.spelling()` and the type is `describe_type(type)`.

### Lookup (`check_type.cpp`)

```cpp
/**
 * Look up member `name` in `tag` (spec 3.4, 5.2): the struct's own fields and methods, then the structs it composes,
 * one depth at a time. A static function counts only when no depth provides the name (spec 5.3).
 */
MemberLookup Checker::lookup_member(TagInfo &tag, const std::string &name) {
    std::vector<ComposedStruct> level{ComposedStruct{.path = {}, .tag = &tag}};
    const Symbol *hidden = nullptr;

    while (!level.empty()) {
        MemberLookup found = lookup_at_depth(level, name);

        if (found.outcome != MemberLookup::Outcome::NotFound) {
            return found;
        }

        hidden = hidden != nullptr ? hidden : found.function;
        level = next_depth(level, tag);
    }

    return lookup_unpromoted(tag, name, hidden);
}
```

- `lookup_own_member(tag, name)`: the old body of `lookup_member` for one struct. An own field (when `fields_of(tag)` is non-null) gives `Field`; else, when `tag.sym` is set, `lookup_impl_member(*tag.sym, name)`; else `NotFound`. It never returns `Incomplete`.
- `lookup_impl_member(type, name)`: methods only. `Found` gives `Method`, `Ambiguous` gives `Ambiguous` with `candidates`, and otherwise `NotFound` with `function = methods.out_of_scope`. The static-function fallback moves to `lookup_unpromoted`.
- `lookup_at_depth(level, name)`: calls `lookup_own_member` for each entry, sets `found.path = entry.path` on each hit, and merges hits with a file-local helper `add_candidate`. The first hit becomes the result. A second hit turns it into `Clash`, pushing `member_path(result.path, name)` for the first hit and then `member_path(entry.path, name)` for each further hit. `member_path` is `dotted_path(path) + "." + name`, or `name` alone for an empty path. A depth with no hit returns `NotFound` whose `function` is the first `NotFound.function` seen.
- `next_depth(level, root)`: for each entry and each field of `fields_of(*entry.tag)` (skip a null result) whose `composable_struct(field.type)` is non-null and `field.is_composed`, append `ComposedStruct{entry.path + &field, composed}`. Skip `composed` when it is `&root` or the tag of any field already in `entry.path`.
- `lookup_unpromoted(tag, name, hidden)`: when `tag.sym` is set and `lookup_impl_function(..., ImplFunctionKind::Static).any()` finds a function, return `Method` with it; take `statics.out_of_scope` as `hidden` if `hidden` is still null. Then return `Incomplete` if `fields_of(tag)` is null, else `NotFound` with `function = hidden`.

These keep every depth-0 result the old `lookup_member` gave: field, method, trait ambiguity, static fallback, `Incomplete` and the out-of-scope hint.

### `find_member` and diagnostics (`check_expr.cpp`)

After the lookup in `find_member` ([src/sema/check_expr.cpp:433](src/sema/check_expr.cpp#L433)):

```cpp
    MemberLookup found = lookup_member(*target->tag, member->member.name);
    report_member_lookup(member->member, target, found);
    member->composed_path = field_names(found.path);

    if (member->op == "->" && found.outcome == MemberLookup::Outcome::Field && !found.path.empty()) {
        const std::string &name = member->member.name;
        std::string path = dotted_path(found.path);
        error(member->member.loc, "'" + name + "' is promoted through '" + path + "'; use '.' or write the full path '" +
                                      path + "." + name + "', since '->' keeps its C meaning (spec 4.2, 5.2)");
    }

    return found;
```

`report_member_lookup` takes `const Ident &member` (it only used `member->member`) and gains a `Clash` branch:

```cpp
    } else if (found.outcome == MemberLookup::Outcome::Clash) {
        error(member.loc, "'" + name + "' is ambiguous in '" + record + "': " + quoted_list(found.clashes) +
                              " are at the same depth; write the full path (spec 5.2)");
    }
```

`quoted_list` is a file-local helper: `'a.x' and 'b.x'` for two, `'a.x', 'b.x' and 'c.x'` for three or more.

`cast_type` ([src/sema/check_expr.cpp:499](src/sema/check_expr.cpp#L499)) lowers the type first and passes it on:

```cpp
const SemType *Checker::cast_type(Expr *expr) {
    check_type_exprs(expr->type);
    check_expr(expr->lhs);

    const SemType *type = lower_type(expr->type);
    check_initializer(expr->init, type);

    return type;
}
```

### Initializers (`check.cpp`, `check_compose.cpp`)

`check_initializer(init, target)` checks `init->expr` as before, then calls `check_initializer_list(*init, target)` for a list. `check_group` calls `check_initializer(decl->init, decl->init != nullptr ? decl_type(decl) : nullptr)`.

```cpp
/** Check a brace list for an object of type `target` (null when unknown), item by item (spec 5.5). */
void Checker::check_initializer_list(Initializer &list, const SemType *target) {
    InitCursor cursor = start_cursor(target);
    std::vector<DesignatedFields> designated;

    for (InitItem &item : list.items) {
        for (Designator &designator : item.designators) {
            check_expr(designator.index);
        }

        const SemType *type = nullptr;

        if (item.designators.empty()) {
            type = positional_type(cursor, item);
        } else {
            DesignatedFields resolved;
            type = designated_type(item, target, resolved);
            follow_designators(cursor, item, resolved);
            designated.push_back(std::move(resolved));
        }

        check_initializer(item.value, type);
        cursor.lost = cursor.lost || might_elide_braces(*item.value, type);
    }

    check_whole_and_promoted(designated);
}
```

File-local helpers in `check_compose.cpp` (anonymous namespace):

- `positional_type(InitCursor &cursor, const InitItem &item)`: if `cursor.after_promoted` is set, report the positional error at `item.value->loc`, clear `after_promoted`, set `lost` and return null. Else return null if `lost`; `cursor.element` for an array list; else `cursor.members[cursor.next++].type` while `next < members.size()`, then null.
- `follow_designators(InitCursor &cursor, const InitItem &item, const DesignatedFields &resolved)`: set `cursor.after_promoted = resolved.promoted_at`. If the item has one designator and `promoted_at` is null: an index designator in an array list sets `lost = false`; a field designator equal to `members[i].name` sets `next = i + 1` and `lost = false`. Every other case sets `lost = true`.
- `might_elide_braces(const Initializer &value, const SemType *type)`: false for a brace list; true for a null or unknown `type`; otherwise true when `type` is a record or array and `!same_type(value.expr->sem, type)`.
- `promotes_through(const DesignatedFields &part, const DesignatedFields &whole)`: `part.promoted_at != nullptr`, `part.fields` longer than `whole.fields`, `whole.fields` equal to the start of `part.fields`, and `part.inserted[whole.fields.size() - 1]`.
- `check_whole_and_promoted(const std::vector<DesignatedFields> &items)`: for each `part`, in order, find the first `whole` with `whole.is_whole && promotes_through(part, whole)`; report the mixing error at `part.promoted_at` and the note at `whole.first`, using `dotted_path(whole.fields)`.

Checker members in `check_compose.cpp`:

- `start_cursor(target)`: array type gives `element = target->base`; a record with `tag->def` gives `members = init_members(*target->tag)`; anything else (null, unknown, scalar, record without members) sets `lost = true`.
- `init_members(tag)`: for each `Declarations` group of `tag.def->members`, an anonymous member adds `{"", lower_tag(group->base->tag)}` and each named declarator adds `{decl->name.name, lower_type(decl->type)}`. For a union keep only the first entry.
- `designated_type(item, target, out)`: set `out.first` to the first designator's `field` if it is a field designator. Walk the designators with `current = target` and `leading = true`. Stop with null when `current` is null or unknown. A field designator calls `designated_field(designator, current, out, leading)` if `is_record(current)`, else gives null. An index designator sets `leading = false` and gives `current->base` for an array, else null. At the end set `out.is_whole = leading && current != nullptr && out.fields.back()->is_composed`, and return `current`.
- `designated_field(designator, record, out, leading)`: `lookup_member(*record->tag, name)`. `Method` or `Ambiguous` reports `'<name>' names a function of 'struct <T>', not a field; a designator names a field (spec 5.5)`, with `T` from `found.function`, or `found.candidates.front()` for `Ambiguous`, as `->impl->type->name`, and returns null. Any other non-`Field` outcome goes to `report_member_lookup(designator.field, record, found)` (which says nothing for `Incomplete`) and returns null. For `Field`, set `designator.composed_path = field_names(found.path)`, set `out.promoted_at` to `&designator.field` if the path is non-empty and `promoted_at` is still null, and when `leading` append the path's fields (`inserted` true) and then `found.field` (`inserted` false). Return `found.field->type`.

### Emitter (`c_printer.cpp`)

Two file-local helpers:

```cpp
/** `outer.base` for a composed-field path (spec 5.2). */
std::string joined_path(const std::vector<std::string> &path);

/** The object of `->` after `auto_derefs` levels of auto-deref: `p`, `(*pp)`, `(**ppp)`. */
std::string arrow_object(const std::string &object, int auto_derefs);
```

```cpp
std::string member_text(const Expr *expr) {
    std::string object = expr_text(expr->lhs);
    std::string path = joined_path(expr->composed_path);
    std::string member = (path.empty() ? "" : path + ".") + expr->member.name;

    if (expr->auto_derefs == 0) {
        return object + expr->op + member;
    }

    return arrow_object(object, expr->auto_derefs) + "->" + member;
}
```

In `receiver_text`, with `path = joined_path(member->composed_path)` and `suffix = path.empty() ? "" : "." + path`:

- `Address`: `"&" + object + suffix`.
- `Pointer`: without a path as today; with one, `"&" + arrow_object(object, member->auto_derefs) + "->" + path`.
- `Temporary`: `"(struct " + call->method->impl->type->c_name + "[1]){ " + object + suffix + " }"`. The impl type is already the composed struct for a promoted method.

`designator_text` prints `"." + (path.empty() ? "" : path + ".") + designator.field.name` for a field designator.

---

## Ordered Implementation Steps

1. **Tests first.** Add every file in [Addendum: Test files](#addendum-test-files): three run tests, three diagnostics tests and seven error tests. Check: `make && make test` → `81 passed, 13 failed`.

2. **`src/parse/ast.h`**: add `DeclGroup::is_compose`, `Designator::composed_path`, `Expr::composed_path` (Public API). Check: `make` builds.

3. **Parser**: `parser_internal.h` (declare `parse_compose_member`), `parse_decl.cpp` (`parse_struct_body` branch, `parse_compose_member`), `parser.cpp` (`reject_unsupported_keyword` message and comment). Check: `make test` → `88 passed, 6 failed`; the six error tests `compose_pointer`, `compose_in_union`, `compose_outside_struct`, `compose_one_field`, `compose_needs_name`, `compose_needs_type`, plus `compose_static_function` (a resolver error once the struct parses), now pass.

4. **`src/sema/types.h`, `src/sema/types.cpp`**: `Field::is_composed`, `composable_struct` (next to `is_record`). Check: `make` builds.

5. **`src/sema/check_internal.h`**: the new `MemberLookup` members and `Clash`, `ComposedStruct`, `InitMember`, `InitCursor`, `DesignatedFields`, the three free functions, the changed and new `Checker` members. Add `check_compose.cpp` to the file comment at the top ("check_compose.cpp (composed fields, designated initializers)"). Update the `MemberLookup` comment to cite spec 3.4 steps 2–5 and 5.2.

6. **`src/sema/check_type.cpp`**: `is_anonymous_member`, `field_names`, `dotted_path`; `collect_fields` sets `is_composed`; replace `lookup_member` and `lookup_impl_member` and add `lookup_own_member`, `lookup_at_depth`, `next_depth`, `lookup_unpromoted` and the file-local `add_candidate` and `member_path`. Remove the comment "Spec 3.4 step 5 (composition) will repeat …" (line 206).

7. **`src/sema/check_expr.cpp`**: `find_member` (path and `->` check), `report_member_lookup` (new parameter, `Clash` branch, `quoted_list`), `cast_type`. The `switch`-free `if` chains need no new cases; check that no `switch` over `MemberLookup::Outcome` exists (`grep -rn "switch (found.outcome" src/sema/` → no matches).

8. **`src/sema/check_compose.cpp`** (new) and **`src/sema/check.cpp`**: `check_composed_fields`, `check_composed_type`, the initializer functions and helpers; in `check.cpp`, `check_tag` calls `check_composed_fields`, `check_initializer` takes `target`, `check_group` passes `decl_type(decl)`. Check: `make` builds; `make test` → every diagnostics and error test passes; the run tests still fail in the C compiler (paths not printed).

9. **Emitter**: `c_printer.cpp` (`joined_path`, `arrow_object`, `member_text`, `receiver_text`, `designator_text`); extend the `c_printer.h` file comment: "member accesses apply the auto-deref and the composed-field path the type checker recorded". Check: `make test` → `94 passed, 0 failed`.

10. **Manual checks** in [Verification](#verification).

11. **Docs**: every edit in [Documentation Impact](#documentation-impact).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Create | `src/sema/check_compose.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/run/compose_rules/main.cove`, `tests/run/compose_rules/shapes.cove`, `tests/run/compose_rules/expected.txt` |
| Create | `tests/run/composition/main.cove`, `tests/run/composition/geo.cove`, `tests/run/composition/expected.txt` |
| Create | `tests/run/tour/main.cove`, `tests/run/tour/geo.cove`, `tests/run/tour/util/mathx.cove`, `tests/run/tour/expected.txt` |
| Create | `tests/diagnostics/compose_lookup/main.cove`, `base.cove`, `ext.cove`, `lib.cove`, `expected.txt` |
| Create | `tests/diagnostics/compose_initializers/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/compose_fields/main.cove`, `expected.txt` |
| Create | `tests/errors/compose_pointer/`, `compose_in_union/`, `compose_outside_struct/`, `compose_one_field/`, `compose_needs_name/`, `compose_needs_type/`, `compose_static_function/` (each `main.cove` and `expect`) |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |

The Makefile picks up `check_compose.cpp` on its own.

---

## Expected Behaviour

All cases run through `tests/run.sh`; there is no unit-test harness. Lowering is checked by hand (marked manual).

**Spec 5 rules** (`tests/run/compose_rules`, output checked against a hand-lowered C copy):
- A qualified composed type (`compose shapes::Shape base;`) and an unqualified one; promoted fields (`c.x`) next to explicit paths (`c.base.y`).
- Shadowing: `c.area()` is `Circle`'s (12.0), `c.base.area()` is `Shape`'s (0.0); `c.describe()` prints `area 0.0` (no overriding, spec 5.4); a field shadows a promoted method (`s.area`), a method shadows a promoted field (`t.x()`).
- A promoted trait method through `.` (`c.id()` is 7).
- Receivers: `Pointer` with a path (`p.move`, `pp.move`, `self.move` inside `Circle::grow`, `gp.grow()` at depth 1), `Temporary` with a path (`make_circle(5).sum()` is 3.0), `Address` at depth 2 (`g.move`).
- Depth 2 fields and methods (`g.y`, `g.area()`), and an own field that shadows a depth-2 one (`g.x` is 9).
- Initializers: promoted designators at depth 1 and 2 (`{ .y = 4, .r = 1, .x = 9 }`), a nested list typed by its designator (`.outer = { .x = 5, .r = 1 }`), a promoted name in a nested designator (`.base.x = 6`), positional lists typed by the array element (`cs`), a whole composed field set from an expression (`.base = Shape::new(1, 2)`), and a compound literal (`make_circle`).
- A typedef as composed type (`Pt`), a `compose` member inside an anonymous struct member (`pin.x`), and a block-scope struct composing a module struct (`Local`).
- Manual: `cove emit tests/run/compose_rules/main.cove -d <dir>` shows in `main.c`: `shapes__Shape__move(&c.base, 1, 1)`, `shapes__Shape__move(&p->base, 1, 0)`, `shapes__Shape__move(&(*pp)->base, 0, 1)`, `shapes__Shape__move(&self->base, 1, 0)`, `shapes__Shape__sum((struct shapes__Shape[1]){ main__make_circle(5).base })`, `shapes__Shape__move(&g.outer.base, 1, 1)`, `main__Circle__grow(&gp->outer)`, `(*pp)->base.x`, `{.outer.base.y = 4, .outer.r = 1, .x = 9}`, `{.outer.base.x = 6, .x = 1}` and `{.at.x = 7, .id = 8, .z = 9}`; `cove_types.h` defines `struct main__Circle` with the member `struct shapes__Shape base;` after `struct shapes__Shape`.

**Tour section 5** (`tests/run/composition`): the section's program, plus a `Rect` initialized with `.body = { … }` whose `describe()` is `Body`'s. Prints `0.5 2.0`, `circle r=1.0`, `body at 1.0, 2.0`, `body at 5.0, 5.0`.

**Tour section 8** (`tests/run/tour`): `main.cove` is the tour's program verbatim; `geo.cove` and `util/mathx.cove` hold the tour's sections 2 to 5. Prints the four lines the tour shows.

**Lookup diagnostics** (`tests/diagnostics/compose_lookup`), in source order, exit status non-zero: same-depth clashes for a diamond field, method and composed field (`d.x`, `d.get()`, `d.a`); a field/method clash (`g.n`); `->` on a promoted field (`dp->b`); a static function that is not promoted (`b.new()`); a trait impl that does not transfer (`Named::id(&b)`); an out-of-scope promoted extension method with the import hint (`h.extra()`); the must-use warning on a promoted method (`b.get();`); a promoted method used as a value (`b.get`). Nothing for the explicit paths and single-candidate promotions on the `fine` line.

**Initializer diagnostics** (`tests/diagnostics/compose_initializers`): the mixing error and note for each table row marked "yes", including inside a nested list; the positional error; a designator naming a method; one naming no member; a designator clash. Nothing for `.base = { 0, 0 }, .base.x = 1`.

**Field validation** (`tests/diagnostics/compose_fields`): one error per row of the validation table (union, `int` typedef, `const` typedef, undefined struct, C type), plus a block-scope struct composing an enum. Nothing for `compose S ok;`.

**Errors**: each `tests/errors/compose_*` directory fails with its `expect` text: the six parse errors of the syntax table, and `Circle::new()` not finding `Shape::new` (spec 5.3).

**Existing behaviour**: the 81 existing tests pass unchanged. Lookups that never reach a composed struct return exactly what they did before, including the static-function fallback, the out-of-scope hint, `Incomplete` and trait ambiguity.

**Not tested automatically**: passing `&c` (`Circle *`) to a `Shape *` parameter is diagnosed by the C compiler, not by Cove (spec 5.6; gcc 13 warns, gcc 14 errors).

---

## Verification

- `make` builds with the clang-tidy gate.
- `make test` → `94 passed, 0 failed`.
- `grep -rn "not implemented" src/` → no matches.
- `grep -rn "composed_path" src/backend/` → matches only in `member_text`, `receiver_text` and `designator_text` in `c_printer.cpp`.
- `grep -rn "check_initializer(" src/sema/` → every call passes two arguments.
- The manual `cove emit` checks under Expected Behaviour.
- `cove run tests/run/tour/main.cove` prints exactly the output block of tour section 8, and `diff <(awk '/^## 8\./{f=1} f&&/^```$/{n++; if(n==1){p=1; next} if(n==2) exit} p' docs/tour.md) tests/run/tour/main.cove` is empty.

---

## Documentation Impact

- **`docs/spec.md` section 3.4**:
  - Step 6 (line 141): replace with "6. `self` receives `&expr`, or the address of the composed field the member was found in. If `expr` is not an lvalue, it is stored in a temporary that lives until the end of the full expression; for a promoted method only the composed field the method was found in is stored."
  - Line 151, replace "A method with the same name as a field of its struct is an error." with "A method with the same name as one of its struct's own fields, composed fields included, is an error. A method may share its name with a promoted field, which it then shadows (5.2)."
- **`docs/spec.md` section 5.1**, after the bullet "The field name is required…", add:
  > - `T` is a type name, possibly qualified or a typedef, that denotes an unqualified struct with a definition in a Cove module. Unions, enums, other types and structs whose members the compiler cannot see are rejected.
  > - `compose` declares exactly one field, by value: no array, bit-field, initializer or second declarator. It may appear in any struct body, including a block-scope struct and a C11 anonymous struct member, but not in a union.
  > - Macros see the C layout, as C code does: write `offsetof(Circle, base.x)`, not `offsetof(Circle, x)`.
- **`docs/spec.md` section 5.2**, add two bullets:
  > - The fields of a C11 anonymous struct or union member are the struct's own fields (depth 0), as in C. A `compose` field inside an anonymous struct member promotes into the enclosing struct like one declared directly.
  > - Promoted methods are found only where their impl is in scope (3.5). An impl function out of scope is not a candidate, so the search continues.
- **`docs/spec.md` section 5.3**, after the first bullet, add:
  > - Through auto-deref the address is computed without a copy: with `Circle *p`, `p.move(1, 1)` becomes `Shape__move(&p->base, 1, 1)`. For a receiver that is not an lvalue only the composed field is copied: `make().move(1, 1)` becomes `Shape__move((struct Shape[1]){ make().base }, 1, 1)`.
- **`docs/spec.md` section 5.5**, replace the paragraph with:
  > Designated initializers may use promoted field names, resolved by the same lookup rules: `(Circle){ .x = 1, .r = 2 }` lowers to `{ .base.x = 1, .r = 2 }`. Each field designator is looked up in the type the previous one reached, and nested brace lists in the type they initialize, so `.pos.x = 1` and fields promoted from deeper structs work too.
  >
  > - Initializing the composed field as a whole (`.base = { … }`) also works. Using both forms for the same composed field in one brace list is an error. This covers every composed field on the promoted path: `.outer = { … }` together with a `.y` promoted through `outer.base` is an error. Writing the path out (`.base = { … }, .base.x = 1`) keeps its C meaning.
  > - A designator that names a method, or no member, is an error.
  > - A positional item directly after a promoted designator is an error, because C would continue inside the composed field: write `{ .x = 1, .y = 2 }`, not `{ .x = 1, 2 }`.
- **`docs/spec.md` section 7.3**, after the method-call bullet (line 336), add:
  > - A promoted member lowers to its full field path: `c.x` to `c.base.x`, `p.x` to `p->base.x`, and the designator `.x` to `.base.x`. A promoted method receives `&c.base`, `&p->base`, or a copy of the composed field when the receiver is not an lvalue (5.3).
- **`docs/tour.md` line 7**: replace the status note with:
  > The `cove` toolchain is an early scaffold. Plain C and modules (sections 1 and 2), impl blocks and `.` on pointers (section 3), traits and extension methods (section 4), composition (section 5), must-use warnings (section 6) and working with C (section 7) work today, and the program in section 8 compiles and runs. The command-line usage may still change.
- **`docs/tour.md` section 5**, "A few more rules" (after line 261), add:
  > - **Promotion works with `.`.** On a `Circle *p`, write `p.pos` or `p->body.pos`; `p->pos` is an error, because `->` keeps its C meaning.
- **`README.md`** status line: "Status: early scaffold. `cove` compiles modules, impl blocks, traits, struct composition and the C23 core to C, auto-derefs `.` on pointers, warns about ignored results, and hands the result to a C compiler."
- **`CLAUDE.md`**:
  - Architecture item 2, append: "`compose T name;` in a struct body is an ordinary member group marked `DeclGroup::is_compose`."
  - Architecture item 4, replace "Composition promotion will extend `lookup_member` (spec 5.2)." with "`lookup_member` searches composed structs one depth at a time (spec 5.2); a promoted access records the composed fields it goes through in `Expr::composed_path`, and a designator in `Designator::composed_path` (spec 5.5), which the emitter prints as the full field path."
  - Known gaps: delete "`compose` is rejected as not implemented." and append: "`compose` needs an unqualified struct defined in Cove, possibly through a typedef (a C struct's members are invisible until headers are read), `->` does not reach promoted members (the error suggests `.`), and a positional brace list whose place the frontend cannot follow (after brace elision or a nested designator) keeps its designators as written, so a promoted name there reaches the C compiler unresolved: scaffold choices the spec does not cover."
  - Decisions already made, extend the compose bullet: "A promoted method's `self` is the composed field's address, `&c.base` or `&p->base`, or a copy of just that field, `(struct Shape[1]){ f().base }`, when the receiver is not an lvalue."

---

## Potential Challenges

- **Field pointer stability**: `MemberLookup::field`, `path` and `DesignatedFields::fields` point into `TagInfo::fields`. Nothing may append to a tag's `fields` after `fields_state` is `Built`.
- **`-Wmissing-field-initializers`** (an error under the clang-tidy gate): every new member of `MemberLookup` and `DesignatedFields` that designated initializers may omit needs a default (`{}`), as `candidates{}` already has.
- **Designator annotation needs mutable items**: `check_initializer_list` takes `Initializer &` and loops with `InitItem &`, so `designated_field` can write `Designator::composed_path`.
- **`DesignatedFields` pointers**: `promoted_at` and `first` point at `Designator::field` inside `list.items`, which is not modified during the walk. Build each `DesignatedFields` as a local and push it after use, as the snippet does.
- **Memoization**: `check_expr` runs `find_member` once per member expression, so assigning `composed_path` there (not appending) is enough.
- **Diagnostic order**: in `compose_initializers` the mixing check runs after a list's items, so keep each case in its own declaration, as the test file does.
- **Function length**: keep each function under about 30 lines per `~/.claude/CODE_CONVENTIONS.md`; the helpers listed above are the split. Every function gets a `/** */` comment.
- **`-Werror=switch-enum`**: `MemberLookup::Outcome` gains `Clash`. Today no `switch` covers it; if one is added, list every enumerator.

---

## Critical Files

- [docs/spec.md](docs/spec.md) sections 3.4, 3.5, 4, 5, 7.3, 8 and [docs/tour.md](docs/tour.md) sections 5 and 8.
- [plans/implemented/impl-blocks-and-traits.md](plans/implemented/impl-blocks-and-traits.md) — Decisions, Implementation Notes and "Addendum: How composition slots in"; [plans/implemented/type-checker.md](plans/implemented/type-checker.md) — the annotation pattern and "Addendum: How later plans slot in".
- [src/sema/check_type.cpp](src/sema/check_type.cpp) — `fields_of` (157), `collect_fields` (172), `lookup_member` (195), `lookup_impl_member` (222).
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp) — `member_target` (411), `find_member` (433), `report_member_lookup` (459), `member_type` (482), `cast_type` (499).
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp) — `is_lvalue` (26), `receiver_kind` (76), `check_field_clashes` (101), `member_call_type` (179), `method_call_type` (197).
- [src/sema/check.cpp](src/sema/check.cpp) — `check_group` (44), `check_tag` (126), `check_initializer` (137), `called_function` (259).
- [src/sema/check_internal.h](src/sema/check_internal.h) — `MemberLookup` (18), `Checker` (47); [src/sema/types.h](src/sema/types.h) — `Field` (32), `TagInfo` (40); [src/sema/impls.h](src/sema/impls.h) — `lookup_impl_function` (94), `out_of_scope_hint` (110).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `designator_text` (76), `member_text` (94), `receiver_text` (109), `initializer_text` (355).
- [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp) — `parse_explicit_type_specifier` (720), `parse_struct_body` (795); [src/parse/parser.cpp](src/parse/parser.cpp) — `reject_unsupported_keyword` (215); [src/parse/ast.h](src/parse/ast.h) — `DeclGroup` (291), `Designator` (347), `Expr` (417).
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp) — `TypeOrder` (99), which orders composed fields like any by-value member.
- [tests/run.sh](tests/run.sh) and [tests/diagnostics/member_errors](tests/diagnostics/member_errors) — test kinds and the diagnostics format.

---

## Non-Goals

- Spec section 8's open questions: implicit upcasting, downcasting, pointer composition (`compose T *p;` stays a parse error) and const self.
- Checking call arguments against parameter types; passing `&c` where `Shape *` is expected is left to the C compiler (spec 5.6).
- Composing structs from C headers; their members are invisible until `import c` reads headers.
- Promoting static functions or transferring trait impls (spec 5.3 forbids both).
- `->` reaching promoted members.
- Following C's position rule through brace elision or nested designators in initializer lists.

---

## Decisions

Each point is one where the spec is silent or loose. On 2026-11-10 the user accepted every default below as stated, but considers them provisional, to be revisited once there is more experience with how Cove behaves. CLAUDE.md should therefore describe them as scaffold choices, not settled design.

1. **`->` on a promoted field.** Default: `p->x` is an error that suggests `.` or the full path `p->base.x`, as `p->m()` already is. The alternative is to promote through `->` too. (Decision "`->` does not promote".)
2. **Promoted names in nested and deep designators.** Default: every field designator is looked up like `.` in the type the previous designator reached, so `.pos.x = 1`, `.base.x` in a `Ring`, and `.y` at depth 2 all work, and so do lists nested by designator or by array position. (Decision "Initializers are checked against the type they initialize".)
3. **Unions.** Default: `compose` in a union body is a parse error, and composing a union type is an error. An ordinary union member of a struct is unaffected. (Syntax and validation tables.)
4. **C11 anonymous members.** Default: their fields are depth 0, as in C, and a `compose` member inside an anonymous struct member promotes into the enclosing struct. (Decision "C11 anonymous members are depth 0".)
5. **`compose V base;` through a typedef.** Default: accepted when `V` denotes an unqualified struct with a Cove definition, including a typedef of an anonymous struct; a qualified typedef (`typedef const S CS;`) is rejected. This is looser than impl targets, which must be named structs because methods need a symbol. (Validation table.)
6. **A field and a method with the same name at different depths.** Default: the shallower one shadows the deeper one (spec 5.2), with no error. Spec 3.4's "method with the same name as a field" error applies only to a struct's own fields, including composed fields themselves; spec 3.4 is reworded to say so. (Lookup table rows `s.area`, `t.x()`.)
7. **`offsetof` and other macros.** Default: no special handling. Macros see the C layout, so `offsetof(Circle, base.x)` works and `offsetof(Circle, x)` is a C compiler error; spec 5.1 says so.
8. **Composing a C struct.** Default: an error, because its members are invisible until `import c` reads headers; CLAUDE.md lists it as a scaffold gap.
9. **`compose` inside a block-scope struct.** Default: allowed. Its promoted fields and the composed module struct's methods work; the block-scope struct itself can have no impls.
10. **Impl scope for promoted methods.** Default: spec 3.5 applies to the composed struct's impl module, and an out-of-scope method is not a candidate, so the search continues to other structs and deeper depths; the hint names the module to import if nothing is found. A consequence: importing a module can change what `c.m()` resolves to, as it can for extension methods today. The alternative would make an out-of-scope method block the name at its depth.
11. **A positional item after a promoted designator** (`{ .x = 1, 2 }`). Default: an error, because C would place `2` in `base.y`, which the user never named. The alternative is to keep C's meaning silently.
12. **Designator errors in the frontend.** Default: a designator naming a method, or no member of a Cove struct, is a Cove error; until now the C compiler reported unknown designators.
13. **What a temporary receiver copies.** Default: only the composed field (`(struct Shape[1]){ make().base }`), not the whole receiver, which needs only the impl struct's C name; spec 3.4 step 6 is reworded. The difference is not observable.
14. **Syntax strictness.** Default: only `compose <type name> <field name>;`. No `struct` keyword, qualifiers, attributes, several fields, bit-fields, arrays or initializers.
15. **Scope of the mixing rule.** Default: whole-initializing any composed field on the promoted path conflicts (`.outer = { … }` with `.y` through `outer.base`, and `.outer.base = { … }` with `.x`), while an explicit path to the same field (`.base = { … }, .base.x = 1`) keeps C's override meaning without a Cove error.

---

## Addendum: Test files

Line and column numbers in `expected.txt` were computed from these exact files. The run tests' output was checked against hand-lowered C compiled with gcc 13 and clang 18.

### `tests/run/compose_rules/shapes.cove`

```
// Spec 5: a struct composed from another module, with an inherent impl and a trait impl.
import c "stdio.h";

struct Shape { float x, y; }

impl Shape {
    static Shape new(float x, float y) { return (Shape){ x, y }; }
    void move(float dx, float dy) { self.x += dx; self.y += dy; }
    float area() { return 0; }
    float sum() { return self.x + self.y; }
    void describe() { printf("area %.1f\n", self.area()); }
}

trait Named { int id(); }

impl Named for Shape {
    int id() { return 7; }
}
```

### `tests/run/compose_rules/main.cove`

```
// Spec 5: promoted fields and methods, depth and shadowing, receivers, and initializers with promoted names.
import shapes { Shape };
import c "stdio.h";

struct Circle {
    compose shapes::Shape base;                      // a qualified composed type (spec 5.1)
    float r;
}

impl Circle {
    float area() { return 3 * self.r * self.r; }     // shadows Shape's area for Circle's callers (spec 5.4)
    void grow() { self.r += 1; self.move(1, 0); }    // a promoted method on self: &self->base
}

struct Ring {
    compose Circle outer;                            // depth 1: Circle's members; depth 2: Shape's
    int x;                                           // shadows the depth-2 x
}

struct Sized { compose Shape base; float area; }    // a field shadows a promoted method

struct Spot { compose Shape base; }

impl Spot {
    float x() { return self.base.x * 10; }           // a method shadows a promoted field
}

typedef Shape Pt;

struct Pin {
    struct { compose Pt at; int id; };               // an anonymous member's fields are Pin's own (depth 0)
    int z;
}

static Circle make_circle(float r) { return (Circle){ .x = 1, .y = 2, .r = r }; }

int main() {
    Circle c = { .x = 0, .y = 0, .r = 2 };
    c.move(1, 1);                                    // shapes__Shape__move(&c.base, 1, 1)
    printf("%.1f %.1f\n", c.x, c.base.y);            // 1.0 1.0
    printf("%.1f %.1f\n", c.area(), c.base.area());  // 12.0 0.0
    c.describe();                                    // area 0.0: no overriding (spec 5.4)
    printf("%d\n", c.id());                          // 7: a promoted trait method

    Circle *p = &c;
    Circle **pp = &p;
    p.move(1, 0);                                    // &p->base
    pp.move(0, 1);                                   // &(*pp)->base
    p.grow();                                        // main__Circle__grow(p)
    printf("%.1f %.1f %.1f\n", pp.x, p.y, c.r);      // 3.0 2.0 3.0
    printf("%.1f\n", make_circle(5).sum());          // 3.0: (struct shapes__Shape[1]){ main__make_circle(5).base }

    Ring g = { .y = 4, .r = 1, .x = 9 };
    g.move(1, 1);                                    // &g.outer.base
    printf("%d %.1f %.1f %.1f\n", g.x, g.outer.x, g.y, g.area());   // 9 1.0 5.0 3.0
    Ring *gp = &g;
    gp.grow();                                       // main__Circle__grow(&gp->outer)
    printf("%.1f %.1f\n", gp.r, gp.outer.base.x);    // 2.0 2.0

    Ring h = { .outer = { .x = 5, .r = 1 }, .x = 3 };            // the inner list is a Circle
    Ring k = { .base.x = 6, .x = 1 };                             // .outer.base.x
    Circle cs[2] = { { .x = 1, .r = 1 }, { .x = 2, .r = 2 } };   // each inner list is a Circle
    printf("%.1f %.1f %.1f %.1f\n", h.outer.x, k.outer.base.x, cs[1].x, cs[1].r);   // 5.0 6.0 2.0 2.0

    Circle q = { .base = Shape::new(1, 2), .r = 1 };
    Sized s = { .x = 1, .area = 2.5f };
    Spot t = { .base = { 4, 0 } };
    Pin pin = { .x = 7, .id = 8, .z = 9 };                        // .at.x
    printf("%.1f %.1f %.1f %.1f %.1f %d\n", q.y, s.area, s.base.area(), t.x(), pin.x, pin.id);
    // 2.0 2.5 0.0 40.0 7.0 8

    struct Local { compose Shape base; int n; };
    Local l = { .x = 1, .n = 2 };
    l.move(1, 1);
    printf("%.1f %d\n", l.y, l.n);                   // 1.0 2
    return 0;
}
```

### `tests/run/compose_rules/expected.txt`

```
1.0 1.0
12.0 0.0
area 0.0
7
3.0 2.0 3.0
3.0
9 1.0 5.0 3.0
2.0 2.0
5.0 6.0 2.0 2.0
2.0 2.5 0.0 40.0 7.0 8
1.0 2
```

### `tests/run/composition/geo.cove`

```
// Tour section 5: a Body composed into two shapes, and a method that shadows a promoted one.
import c "stdio.h";

struct Vec2 { float x, y; }

impl Vec2 {
    static Vec2 new(float x, float y) { return (Vec2){ x, y }; }
}

struct Body { Vec2 pos; Vec2 vel; }

impl Body {
    void step(float dt) {
        self.pos.x += self.vel.x * dt;
        self.pos.y += self.vel.y * dt;
    }
    void describe() { printf("body at %.1f, %.1f\n", self.pos.x, self.pos.y); }
    void report()   { self.describe(); }
}

struct Circle { compose Body body; float r; }
struct Rect   { compose Body body; float w, h; }

impl Circle {
    void describe() { printf("circle r=%.1f\n", self.r); }
}
```

### `tests/run/composition/main.cove`

```
// Tour section 5: promoted fields and methods, the explicit path, and shadowing without overriding.
import geo { Vec2, Circle, Rect };
import c "stdio.h";

int main() {
    Circle c = { .pos = Vec2::new(0, 0), .vel = Vec2::new(1, 2), .r = 1 };

    c.step(0.5f);           // Body__step(&c.body, 0.5f)
    float x = c.pos.x;      // c.body.pos.x
    c.body.step(0.5f);      // the explicit path still works
    printf("%.1f %.1f\n", x, c.pos.y);

    c.describe();   // Circle__describe(&c)        "circle r=1.0"
    c.report();     // Body__report(&c.body)       "body at 1.0, 2.0"

    Rect r = { .body = { .pos = Vec2::new(5, 5) }, .w = 2, .h = 3 };   // the composed field as a whole
    r.step(1.0f);
    r.describe();   // Body__describe(&r.body)     "body at 5.0, 5.0"
    return 0;
}
```

### `tests/run/composition/expected.txt`

```
0.5 2.0
circle r=1.0
body at 1.0, 2.0
body at 5.0, 5.0
```

### `tests/run/tour/geo.cove`

```
// Tour sections 2 to 5: the finished geo module.
import c "math.h";
import c "stdio.h";

struct Vec2 { float x, y; }

static float sq(float v) { return v * v; }      // private to geo

float distance(Vec2 a, Vec2 b) {
    return sqrtf(sq(a.x - b.x) + sq(a.y - b.y));
}

impl Vec2 {
    static Vec2 new(float x, float y) { return (Vec2){ x, y }; }

    float length() { return sqrtf(self.x * self.x + self.y * self.y); }

    [[discardable]] Vec2 *scale(float k) {
        self.x *= k;
        self.y *= k;
        return self;
    }
}

trait Measure {
    float area();
    float perimeter();
}

trait Default { static Self zero(); }

impl Default for Vec2 {
    static Self zero() { return (Vec2){ 0, 0 }; }
}

struct Body { Vec2 pos; Vec2 vel; }

impl Body {
    void step(float dt) {
        self.pos.x += self.vel.x * dt;
        self.pos.y += self.vel.y * dt;
    }
    void describe() { printf("body at %.1f, %.1f\n", self.pos.x, self.pos.y); }
    void report()   { self.describe(); }
}

struct Circle { compose Body body; float r; }
struct Rect   { compose Body body; float w, h; }

impl Measure for Circle {
    float area()      { return 3.14159f * self.r * self.r; }
    float perimeter() { return 2 * 3.14159f * self.r; }
}

impl Measure for Rect {
    float area()      { return self.w * self.h; }
    float perimeter() { return 2 * (self.w + self.h); }
}

impl Circle {
    void describe() { printf("circle r=%.1f\n", self.r); }
}
```

### `tests/run/tour/util/mathx.cove`

```
// Tour section 4: an extension method, visible only where this module is imported.
import geo { Vec2 };

impl Vec2 {
    float dot(Vec2 o) { return self.x * o.x + self.y * o.y; }
}
```

### `tests/run/tour/main.cove`

The program in tour section 8, verbatim:

```
// main.cove
import geo { Vec2, Circle, Rect };
import util::mathx;                       // brings in Vec2::dot
import c "stdio.h";

int main() {
    Circle c = { .pos = Vec2::new(0, 0), .vel = Vec2::new(1, 2), .r = 1 };
    Rect   r = { .pos = Vec2::new(5, 5), .vel = Vec2::zero(), .w = 2, .h = 3 };

    for (int i = 0; i < 3; i++) {
        c.step(1.0f);                     // promoted from Body
        r.step(1.0f);
    }

    printf("circle area %.2f\n", c.area());          // trait method
    printf("rect area   %.2f\n", r.area());
    printf("dot         %.1f\n", c.pos.dot(r.pos));   // extension method
    c.describe();                                    // Circle's own method
    return 0;
}
```

### `tests/run/tour/expected.txt`

```
circle area 3.14
rect area   6.00
dot         45.0
circle r=1.0
```

### `tests/diagnostics/compose_lookup/base.cove`

```
// A struct whose extension method lives in module ext.
struct Base { int v; }
```

### `tests/diagnostics/compose_lookup/ext.cove`

```
// An extension method on Base. main does not import this module (spec 3.5).
import base { Base };

impl Base {
    int extra() { return self.v; }
}
```

### `tests/diagnostics/compose_lookup/lib.cove`

```
// Holder composes Base. Importing ext here puts it in the program without making it visible to main.
import base { Base };
import ext;

struct Holder { compose Base b; }
```

### `tests/diagnostics/compose_lookup/main.cove`

```
// Member lookup through composition: clashes, diamonds, '->', and what is not promoted (spec 3.5, 5.2, 5.3).
import lib { Holder };

struct A { int x; }

impl A {
    static A new() { return (A){ 1 }; }
    int get() { return self.x; }
}

trait Named { int id(); }

impl Named for A {
    int id() { return 2; }
}

struct B { compose A a; int b; }
struct C { compose A a; int n; }
struct D { compose B left; compose C right; }

struct E { int n; }
struct F { int pad; }

impl F {
    int n() { return 3; }
}

struct G { compose E e; compose F f; }

int main() {
    D d = {};
    D *dp = &d;
    G g = {};
    B b = {};
    Holder h = {};

    int diamond = d.x + d.get() + d.a.x;
    int kinds = g.n;
    int arrow = dp->b;
    int fine = d.b + d.n + d.left.a.x + dp.right.a.get() + dp->left.b;
    int statics = b.new().x;
    int traits = Named::id(&b);
    int hidden = h.extra();
    b.get();
    int value = b.get;
    return diamond + kinds + arrow + fine + statics + traits + hidden + value;
}
```

### `tests/diagnostics/compose_lookup/expected.txt`

```
main.cove:37:21: error: 'x' is ambiguous in 'struct D': 'left.a.x' and 'right.a.x' are at the same depth; write the full path (spec 5.2)
main.cove:37:27: error: 'get' is ambiguous in 'struct D': 'left.a.get' and 'right.a.get' are at the same depth; write the full path (spec 5.2)
main.cove:37:37: error: 'a' is ambiguous in 'struct D': 'left.a' and 'right.a' are at the same depth; write the full path (spec 5.2)
main.cove:38:19: error: 'n' is ambiguous in 'struct G': 'e.n' and 'f.n' are at the same depth; write the full path (spec 5.2)
main.cove:39:21: error: 'b' is promoted through 'left'; use '.' or write the full path 'left.b', since '->' keeps its C meaning (spec 4.2, 5.2)
main.cove:41:21: error: 'struct B' has no member named 'new'
main.cove:42:28: error: 'struct B' does not implement trait 'Named'
main.cove:43:20: error: 'struct Holder' has no member named 'extra'; 'extra' is defined in an impl in module 'ext', which this file does not import (spec 3.5)
main.cove:44:7: warning: result of 'get()' is unused; cast it to (void) to discard it (spec 6)
main.cove:45:19: error: 'get' is a method of 'struct A'; call it, as in 'x.get()' (spec 3.4)
```

### `tests/diagnostics/compose_initializers/main.cove`

```
// Designated initializers with promoted names: mixing forms, positional items, methods, clashes (spec 5.5).
struct Shape { float x, y; }

impl Shape {
    float sum() { return self.x + self.y; }
}

struct Circle { compose Shape base; float r; }
struct Ring { compose Circle outer; int n; }
struct A { int v; }
struct B { int v; }
struct Two { compose A a; compose B b; }

int main() {
    Circle mixed = { .x = 1, .base = { 0, 0 }, .r = 1 };
    Circle mixed_after = { .base = { 0, 0 }, .y = 1 };
    Ring deep = { .outer = { .r = 1 }, .y = 2 };
    Ring nested = { .outer.base = { 1, 2 }, .x = 3 };
    Circle positional = { .x = 1, 2 };
    Circle method = { .sum = 1 };
    Circle missing = { .z = 1 };
    Two clash = { .v = 1 };
    Circle allowed = { .base = { 0, 0 }, .base.x = 1, .r = 2 };
    Ring inner = { .outer = { .x = 1, .base = { 0, 0 } } };
    return 0;
}
```

### `tests/diagnostics/compose_initializers/expected.txt`

```
main.cove:15:23: error: '.x' is promoted through 'base', which this initializer also initializes as a whole; use one form or the other (spec 5.5)
main.cove:15:31: note: 'base' is initialized as a whole here
main.cove:16:47: error: '.y' is promoted through 'base', which this initializer also initializes as a whole; use one form or the other (spec 5.5)
main.cove:16:29: note: 'base' is initialized as a whole here
main.cove:17:41: error: '.y' is promoted through 'outer', which this initializer also initializes as a whole; use one form or the other (spec 5.5)
main.cove:17:20: note: 'outer' is initialized as a whole here
main.cove:18:46: error: '.x' is promoted through 'outer.base', which this initializer also initializes as a whole; use one form or the other (spec 5.5)
main.cove:18:22: note: 'outer.base' is initialized as a whole here
main.cove:19:35: error: a positional initializer cannot follow the promoted designator '.x'; designate it as well (spec 5.5)
main.cove:20:24: error: 'sum' names a function of 'struct Shape', not a field; a designator names a field (spec 5.5)
main.cove:21:25: error: 'struct Circle' has no member named 'z'
main.cove:22:20: error: 'v' is ambiguous in 'struct Two': 'a.v' and 'b.v' are at the same depth; write the full path (spec 5.2)
main.cove:24:32: error: '.x' is promoted through 'base', which this initializer also initializes as a whole; use one form or the other (spec 5.5)
main.cove:24:40: note: 'base' is initialized as a whole here
```

### `tests/diagnostics/compose_fields/main.cove`

```
// A composed field's type must be an unqualified struct defined in Cove (spec 5.1).
import c "stdio.h";

struct S { int s; }
union U { int i; }
typedef const S CS;
typedef int I;
struct Fwd;

struct Bad {
    compose U u;
    compose I i;
    compose CS cs;
    compose Fwd f;
    compose FILE file;
    compose S ok;
}

int main() {
    enum Mode { OFF, ON };
    struct Local { compose Mode m; };
    return 0;
}
```

### `tests/diagnostics/compose_fields/expected.txt`

```
main.cove:11:13: error: cannot compose 'U', which is 'union U': compose needs a struct type (spec 5.1)
main.cove:12:13: error: cannot compose 'I', which is 'int': compose needs a struct type (spec 5.1)
main.cove:13:13: error: cannot compose 'CS', which is 'const struct S': compose needs an unqualified struct type (spec 5.1)
main.cove:14:13: error: cannot compose 'Fwd': 'struct Fwd' has no definition the compiler can see; compose needs a struct defined in Cove (spec 5.1)
main.cove:15:13: error: cannot compose 'FILE': its type comes from C or is unknown, and compose needs a struct defined in Cove (spec 5.1)
main.cove:21:28: error: cannot compose 'Mode', which is 'enum Mode': compose needs a struct type (spec 5.1)
```

### `tests/errors/`

Each directory holds `main.cove` and a one-line `expect`.

| Directory | `main.cove` | `expect` |
|---|---|---|
| `compose_pointer` | `struct S { int a; }`<br>`struct T { compose S *p; }`<br>`int main() { return 0; }` | `cannot compose through a pointer; v0 composes by value only (spec 5.1, 8)` |
| `compose_in_union` | `struct S { int a; }`<br>`union U { compose S s; }`<br>`int main() { return 0; }` | `'compose' is only allowed in a struct body, not in a union (spec 5.1)` |
| `compose_outside_struct` | `struct S { int a; }`<br>`int main() { compose S s; return 0; }` | `'compose' declares a struct member; it is only allowed in a struct body (spec 5.1)` |
| `compose_one_field` | `struct S { int a; }`<br>`struct T { compose S a, b; }`<br>`int main() { return 0; }` | `a compose member declares one field by value, as in 'compose T name;' (spec 5.1)` |
| `compose_needs_name` | `struct S { int a; }`<br>`struct T { compose S; }`<br>`int main() { return 0; }` | `expected the name of the composed field` |
| `compose_needs_type` | `struct S { int a; }`<br>`struct T { compose struct S s; }`<br>`int main() { return 0; }` | `expected a struct type name after 'compose' (spec 5.1)` |
| `compose_static_function` | `struct Shape { int x; }`<br>`impl Shape { static Shape new() { return (Shape){ 1 }; } }`<br>`struct Circle { compose Shape base; }`<br>`int main() { return Circle::new().x; }` | `'Circle' has no static function named 'new'` |

Each `<br>` is a line break in `main.cove`; the file ends with a newline.

---

## Notes

[^group-flag]: A new `GroupKind::Compose` was rejected: every `switch` over `GroupKind` (resolver, checker, `group_text`, type ordering) would need a case that does exactly what `Declarations` does, because a composed field is an ordinary C member (spec 5.1: "C code sees a normal struct member"). A flag on `Decl` was rejected because the group is what `compose` introduces and holds the type; one declarator per group is enforced by the parser, so the group flag and the field correspond one to one. The type is parsed as a bare name path, so no type-name decision is needed in pass 1, and the resolver resolves it like any member type.

[^validate-in-checker]: Whether `T` is a struct needs the semantic type, with typedefs resolved, which only the checker has; impl targets are checked in collection only because mangling needs them there. `check_tag` already visits every tag body once, at file and block scope, so every composed field is checked exactly once. Using one predicate, `composable_struct`, for validation and for `next_depth` means an invalid composed field is never searched, so no lookup error piles onto the validation error.

[^depth-search]: Go's embedding rules, which CLAUDE.md names as the model, are a breadth-first search by depth that stops at the first depth with a match and reports ambiguity only on use. Spec 5.2's "at each depth, fields come first, then inherent methods, then trait methods, as in 3.4" is read per struct: within one struct the 3.4 order applies, and two different structs at one depth that both provide the name clash (5.2's second bullet), whatever the kinds. Reading it across the whole depth (any field at depth d beats any method at depth d) would contradict "if two composed structs at the same depth both provide m, then expr.m is an error".

[^clash-outcome]: `Ambiguous` means one struct's trait impls define the name twice, and its message suggests `Tr::m(p)`. A same-depth clash needs the candidate paths and a message suggesting the full path, so a separate `Clash` outcome keeps both messages exact. The impls plan's addendum suggested reusing `Ambiguous`; the separate outcome is the only deviation from that sketch.

[^statics]: The user's decision 8 for impls says a function of the wrong kind neither hides nor clashes. Keeping static functions out of the depth search follows it: an inherent static `area` on `Circle` does not hide `Shape`'s method `area` at depth 1. Keeping the depth-0 fallback preserves today's targeted message for `c.new()` when `Circle::new` exists. Statics of composed structs are not promoted (spec 5.3), so they give no fallback either.

[^scope]: Treating out-of-scope methods as absent is what `lookup_impl_function` already does at depth 0: an out-of-scope inherent method does not hide an in-scope trait method. Doing the same at every depth keeps one rule. Fields have no scope rule in the spec, so promoted fields need no import.

[^annotation]: Rewriting `c.x` into a nested `Member` node `(c.base).x` was rejected for the reasons the type-checker plan gave for `auto_derefs`: new nodes need types and locations, and the typed AST would stop mirroring the source, which `#line` mapping and diagnostics rely on. Names rather than `Field` pointers keep `ast.h` free of semantic types and are all the emitter needs.

[^temporary-field]: Spec 3.4 step 6 says a non-lvalue `expr` "is stored in a temporary". Copying the whole receiver would print `&(struct main__Circle[1]){ main__make_circle(5) }->base`, which needs the receiver struct's C name; block-scope and anonymous structs have no symbol and so no C name the emitter can print. The composed struct always has one, because only module-level structs have impls. The copied object has no name, so which object holds the copy is not observable. The spec 3.4 step 6 rewording records it.

[^validated-c]: A scratch C file using `&c.base`, `&p->base`, `&(*pp)->base`, `&g.outer.base`, `&gp->outer.base`, `(struct Shape[1]){ make().base }`, the designators `.base.x`, `.outer.base.x` and `.at.x` (a member of an anonymous struct), and arrays of structs with designated inner lists compiled without diagnostics under `gcc -std=c2x` and `-std=c11`, and `clang -std=c2x`, all with `-Wall -Wextra -pedantic`, and printed the expected values. A hand-lowered copy of `tests/run/compose_rules` printed exactly its `expected.txt` under gcc and clang.

[^arrow]: Spec 4.2 keeps `->` with its C meaning, and in C `p->x` names a member of `*p`, which `x` is not. The user decided the same for methods (`p->m()` is an error suggesting `.`). Promoting through `->` would also work technically (`p->base.x`); the question list asks the user to confirm.

[^anonymous]: C makes an anonymous member's fields members of the enclosing struct, and `collect_fields` already flattens them into depth 0. A composed field inside an anonymous struct member is reachable in C as `pin.at`, so the promoted path `pin.at.x` and the designator `.at.x` are valid C, and no special case is needed. Rejecting `compose` there would add a check for no gain.

[^designators]: Spec 5.5 says promoted designators resolve "by the same lookup rules", so `lookup_member` is reused, including its method and clash outcomes. Lists must be typed because a designator's meaning depends on the type of the object the list initializes, which the checker did not track before: `check_initializer` only checked expressions. The designated type of a declaration is `decl_type`, already memoized; a compound literal's is its written type. Reporting a designator that names no member is new; the C compiler used to report it with C names, which would now be confusing next to promoted names.

[^cursor]: C's rules for positional initializers (C11 6.7.9p17–20, unchanged in C23) let a scalar initialize the first scalar of an aggregate without braces (brace elision), and a designator such as `.base.x` move the position inside `base`. Tracking that exactly needs a stack of current objects. The cursor instead stops at the first item that might elide braces or that moves the position into a subobject, and from then on positional items have unknown type. That is exact for the common forms (arrays of structs with braced elements, structs with braced members) and never wrong, because unknown only means "emit as written". The `same_type` test keeps `.base = Shape::new(1, 2)` and string literals for `char` arrays from losing the position, since a struct expression of the member's own type never elides braces (C11 6.7.9p13).

[^mixing]: The rule compares resolved field paths, so it treats `.x`, `.pos.x` and deeper promotions alike, and it covers a whole composed field written with a nested designator (`.outer.base = { … }`). The `inserted` mark separates "promoted through" from "written out": `.base = { … }, .base.x = 1` writes the path out, which is C's ordinary override (`-Woverride-init` territory) and not the spec's "both forms". The check runs per brace list, because a nested list initializes a different object whose designators resolve in its own type.

[^positional]: After `.x = 1` lowers to `.base.x = 1`, C places the next positional item in `base.y`, a field the user never named, while a reader of the Cove source would expect `r`. An error removes the ambiguity, and writing `.y = 2` or `.r = 2` costs one designator. Only the item directly after a promoted designator is affected; any designated item resets the condition.

---

## Implementation Notes

- The `->` check on a promoted field lives in a small private member, `Checker::report_arrow_promotion`, called from `find_member`, instead of inline in `find_member` as the plan sketched. It keeps `find_member` short.
- `report_member_lookup` names the composed struct (not the searched one) in the `Ambiguous` message when the member was promoted, because trait impls do not transfer (spec 5.3) and the searched struct implements neither trait. Its hint then passes the composed field instead of `p`, since `Tr::m` needs a pointer to the composed struct exactly: `'T1::id(&c.base)'`, `'T1::id(&p->base)'` through a pointer, `'T1::id(&(*pp)->base)'` through two. For a receiver that is not a plain name it says `call it as 'T1::id(p)' … with 'p' pointing at the composed 'struct Shape'`. The non-promoted wording is unchanged. `report_member_lookup` gained an `access` parameter (the member expression, null for a designator) for this, and each outcome is reported by its own file-local function (`report_missing_member`, `report_ambiguous_traits`, `report_clash`).
- `might_elide_braces` guards a null `Expr::sem`; that guard is the only deviation from the plan's version, which already returned false for non-aggregate targets.
- The mixing rule (spec 5.5) follows the designator path through array indexes, so `[0].base = { … }, [0].x = 1` is an error while `[0].base = { … }, [1].x = 1` is not. The plan's `DesignatedFields::fields` and `inserted` became one `steps` list of `DesignatedStep` (a field or an element index), `first` became a `Loc` so the note can point at an index designator, `designated_field`'s `leading` parameter became `recording` (true while the path is still being recorded, which an index no longer ends), and the message and note print the path as written, `'[0].base'`. An index the frontend cannot evaluate (anything but an integer literal, such as a macro) ends the recorded path, so the check skips it; CLAUDE.md lists this limit.
- Tests added beyond the plan's addendum: `tests/errors/compose_index_mixing`, `tests/run/compose_index_designators`, `tests/diagnostics/compose_trait_ambiguity` (the promoted `Ambiguous` message and hint for each receiver form, and a three-way same-depth clash), `tests/errors/compose_cycle` (lookup terminates on a by-value compose cycle), `tests/run/compose_anonymous_typedef` (Decision 5), `tests/errors/compose_method_named_like_field` (the spec 3.4 rewording), and `tests/errors/compose_self` and `tests/errors/contains_self`.
- The plan says the emitter's `TypeOrder` reports by-value cycles, but it skipped a struct's dependency on itself, so `struct S { compose S me; }` and `struct S { S me; }` reached the C compiler. `TypeOrder` now reports `'struct S' contains itself by value`. To make that check exact, `collect_group_deps` collects a group's base type only through its declarators (each declarator's type ends in the base), and alone only when the group has none. Before, it also collected the base as a by-value use, which reported each cycle twice and wrongly treated mutual pointers (`struct A { struct B *p; }`, `struct B { struct A *q; }`) as a by-value cycle, an existing bug the self check would have extended to every linked-list node.
- The shared `is_unknown` (null or the unknown type) moved from `check_expr.cpp` to `check_internal.h`, inline so clang-tidy's null analysis sees it, and replaces the file-local `is_unseen` in `check_compose.cpp`.
- The plan says the positional-after-promoted error is "reported once per list". The code reports it once per promoted designator: each positional item directly after a promoted designator is reported, and any designated item re-arms the check. This follows the plan's own helper description (`follow_designators` sets `after_promoted` for every designated item), so the prose was the inaccurate part.
- Every manual check in Expected Behaviour and Verification was run on the final branch and passed: the eleven `cove emit` strings in `main.c`, the `cove_types.h` order of `struct shapes__Shape` before `struct main__Circle` with its `struct shapes__Shape base;` member, the `not implemented`, `composed_path` and `check_initializer(` greps, `cove run tests/run/tour/main.cove` printing the tour's output block, and the empty tour diff.
- The CLAUDE.md gap on initializer positions names every way the place is lost: possible brace elision, including any member whose type the frontend cannot see, and a designator that is not a single top-level member, such as a nested designator or an anonymous member's field.
