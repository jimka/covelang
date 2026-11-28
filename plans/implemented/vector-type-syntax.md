# Vector Type Syntax — Implementation Plan

## Overview

Today a Cove vector type exists only through a typedef with an attribute: `typedef float Vec4 [[vector(4)]];` (Cove's, lanes) or `typedef float V8 [[gnu::vector_size(32)]];` (C's, bytes). This plan replaces Cove's attribute with a type syntax: the lane type, then the lane count in angle brackets, `float<4>`, `unsigned char<16>`, `int32_t<4>`. The new form works wherever a type does, so a vector no longer needs a typedef. `[[gnu::vector_size(n)]]` on a typedef stays as C's form. `[[vector(n)]]` becomes an error that shows the new spelling. Every other rule of spec 7.11 (lane types, lane counts, 3 lanes stored as 4, masks, swizzles, the `==` reduction) is unchanged.

The parser stores the count on the base `Type` node ([src/parse/ast.h:222](src/parse/ast.h#L222)), the way `bitint_width` rides on a `_BitInt` ([src/parse/ast.h:230](src/parse/ast.h#L230)). The checker turns it into the existing `SemKind::Vector` in `Checker::lower_type` ([src/sema/check_type.cpp:36](src/sema/check_type.cpp#L36)), impl heads do the same in `head_type` ([src/sema/lookup.cpp:105](src/sema/lookup.cpp#L105)), and the backend prints it with the `typeof(… __attribute__((vector_size(…))))` spelling it already uses for vector types without a typedef ([src/sema/types.cpp:830](src/sema/types.cpp#L830)). The attribute's handling in the parser, the checker's messages and the backend's declarator printer shrinks. Messages spell vector types `float<4>` instead of `float [[vector(4)]]`. `lib/std/types/vector.cove`, the tests, the spec, rationale, tour, from-c, README, `docs/std/types.md` and `CLAUDE.md` follow.

**Budget: `src/` grows by at most 40 lines of code and 70 lines in total** (insertions minus deletions from `git diff --numstat main -- src`; code lines are lines that are neither blank nor comments, braces included). A prototype of exactly this design measured +35 code lines (87 written, 52 deleted) and +65 lines in total, and passed `tests/run.sh` except for the tests and the doc block this plan updates.[^prototype] Tests, docs and `lib/` are outside the budget.

---

## Decisions Made by the User

Decided on 2026-11-28, not open:

1. Replace `[[vector(n)]]` with the type syntax `float<4>`: the lane type, then the lane count in angle brackets. This reverses the 2026-11-26 choice of the attribute, and the rationale's "Not chosen" entry about a type syntax changes accordingly.
2. Keep `[[gnu::vector_size(bytes)]]` as C's form, which the frontend still reads in headers, pasted C and Cove typedefs.

Everything else in this plan is a plan choice, open to change.

---

## Architecture Decisions

### The lane count rides on the base `Type` node

`Type` gets one field, `Ident lanes`: the count's text as written (`"4"`) and its place, empty when the type is no vector. The parser sets it on whatever base type the declaration specifiers produced. Lowering, impl heads and printing read it from the same node. This follows `bitint_width`, a number written in the specifiers and stored on the builtin node, and `quals`, which live on the base node too.[^no-new-kind]

### `<n>` closes the declaration specifiers; a number after `<` decides

After `parse_decl_specifiers` has collected every specifier, a `<` is the start of a lane count. The specifiers before it may come in any order, so `unsigned char<16>`, `char unsigned<16>` and `long long<2>` all work, and `const float<4>` and `float const<4>` are a `const` vector. Nothing but the declarator follows `<n>`: write qualifiers and storage classes before the type.

For a named type, `<` is already the start of type arguments (`Stack<int>`). The token after the `<` decides: a number starts a lane count, anything else starts type arguments. A type argument never starts with a number, so the two never overlap.[^no-ambiguity]

| Source | Read as |
|---|---|
| `float<4> v;` | a vector of 4 `float` |
| `int32_t<4> v;` (with `int32_t` a known type name) | a vector of 4 `int32_t` |
| `Stack<int> s;` | type arguments, as today |
| `Pair<float<2>> p;` | type arguments holding a vector; `close_angle` splits the `>>` |
| `n < 4 > m` (with `n` a value) | two comparisons, as today |
| `float<N> v;` | parse error: a lane count is a number |
| `float<4> const v;` | parse error at `const` (qualifiers go before the type) |
| `struct S<4>`, `char *<2>` | parse error, as today |

The impl head reader needs the same test, so that `impl int32_t<4>` reads a type and not a generic struct with arguments (`Parser::parse_impl_type`, [src/parse/parse_decl.cpp:569](src/parse/parse_decl.cpp#L569)). `impl float<4>` already works there, since it starts with a keyword.

### The count is checked by the checker, with the attribute's rules

The parser accepts any number token after `<` and stores its text. `Checker::lower_vector` reads it with `decimal_count`, the attribute's current literal check renamed (`attribute_count`, [src/sema/types.cpp:737](src/sema/types.cpp#L737)). A count that is not a decimal integer literal (`4u`, `0x4`, `04`, `4.0`) gets the message the parser gives for no number at all, `LANE_COUNT_RULE`. The lane type and count then go through a new `vector_type`, which holds the checks that `vector_attribute_type` does today. `vector_attribute_type` keeps only what is about bytes and calls `vector_type` for the rest.[^checker-not-parser]

### Bad lane types fall out of the lane-type check, with no rule of their own

`vector_type` accepts only a lane type that `lane_size` knows: the integer types other than `bool`, `float` and `double`, also through a typedef. Every other type fails there with the existing message, so these need no extra code:

| Written | Message names the lane type as |
|---|---|
| `bool<4>`, `long double<2>` | `'bool'`, `'long double'` |
| `CharPtr<2>` with `typedef char *CharPtr;` | `'char *'` |
| `Vec4<2>` with `typedef float<4> Vec4;` (a vector of vectors) | `'float<4>'` |
| `T<4>` inside `T f<T>(T a)` | `'T'` |
| `typedef float<4> Both [[gnu::vector_size(16)]];` (both forms on one typedef) | `'float<4>'` |

`T<4>` stays an error because a type parameter is opaque: the body is checked once, before any argument is known, and nothing in it could check that the lanes fit.[^type-param]

### Messages spell a vector type with its lane type's built-in name

`describe_type` prints a vector as its lane type's description, then `<count>`: `float<4>`, `const float<4>`, `unsigned char<16>`. A typedef lane shows as its built-in type, so `int32_t<4>` is `int<4>` in messages, the same rule every other type follows, since semantic types keep no typedef names. The editor index's details and member lines use the same spelling; the VS Code extension reads nothing out of it.[^editor]

### The C output is the existing `typeof` spelling, also for typedefs

A base type with a lane count prints as `vector_spelling(<lane text>, <count>)`: `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`, 3 lanes as 4, with the type's own qualifiers before it and the lane type as written, so `int32_t<4>` prints `typeof(int32_t __attribute__((vector_size(4 * sizeof(int32_t)))))`. A typedef therefore prints `typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) main__Vec3;` instead of today's `typedef float main__Vec3 [[gnu::vector_size(4 * sizeof(float))]];`. The branch of `named_declarator_text` that rewrote `[[vector(n)]]` goes ([src/backend/c_printer.cpp:617](src/backend/c_printer.cpp#L617)). A typedef in C's form still prints its attribute as written.[^typedef-output]

### `[[vector(n)]]` is a parse error wherever it appears

`Parser::parse_attribute` ([src/parse/parser.cpp:530](src/parse/parser.cpp#L530)) rejects an attribute named `vector` with no prefix, in any position, with a message that shows the new form. The placement error in `parse_init_declarator` ([src/parse/parse_decl.cpp:365](src/parse/parse_decl.cpp#L365)) goes, and `vector` leaves `is_cove_attribute` ([src/parse/ast.cpp:37](src/parse/ast.cpp#L37)). One error in the attribute reader also covers the parameter position, where the attribute is silently ignored today.[^attribute-error]

### Matrices stay open

The parser reads one number and then `close_angle`, so `float<4, 4>` is a parse error ("expected '>' to close the type argument list, found ','"). A later matrix plan can read a second count there without changing anything this plan adds.

---

## Public API

Internal C++ only. In `src/parse/ast.h`, before `struct Type`:

```cpp
/** The rule a vector's lane count breaks, reported by the parser for no number and by the checker for another (7.11). */
inline constexpr std::string_view LANE_COUNT_RULE =
    "a vector's lane count is a decimal integer literal, as in 'float<4>' (spec 7.11)";
```

In `struct Type`, after `Attributes attrs;`:

```cpp
    /** A base kind: the lane count `4` of `float<4>`, which makes a vector of this type, and its place (spec 7.11). */
    Ident lanes;
```

`src/parse/parser_internal.h`, after `at_generic_head`:

```cpp
    bool at_lane_count(size_t ahead = 0) const;
```

`src/sema/check_internal.h`, after `lower_base`:

```cpp
    const SemType *lower_vector(Type *type);
```

`src/sema/types.h`, replacing the declarations of `vector_attribute`, `attribute_count` and `vector_attribute_type` ([src/sema/types.h:201](src/sema/types.h#L201)):

```cpp
/**
 * A vector type as C spells it without a typedef, from its lane type's C text and lane count (spec 7.11):
 * `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`.
 */
std::string vector_spelling(const std::string &lane, long long lanes);

/** A typedef's vector attribute, `[[gnu::vector_size(n)]]`, or null (spec 7.11). */
const Attribute *vector_attribute(const Attributes &attrs);

/** The value of `text` if it is a decimal integer literal, as a lane count or an attribute's argument; else -1. */
long long decimal_count(const std::string &text);

/**
 * The vector of `lanes` lanes of `lane` (spec 7.11), qualified as `lane` is, or unknown when the frontend cannot see
 * `lane`; null, with `problem` set to the message, when the lane type or count is not allowed.
 */
const SemType *vector_type(TypeTable &types, const SemType *lane, long long lanes, std::string &problem);

/**
 * The type a typedef with vector attribute `attr` declares over `lane` (spec 7.11): vector_type for the lanes its bytes
 * hold, or null, with `problem` set to the message, when the attribute does not fit.
 */
const SemType *vector_attribute_type(TypeTable &types, const Attribute &attr, const SemType *lane,
                                     std::string &problem);
```

---

## Implementation

### Parser

In `parse_decl_specifiers`, directly after `explicit_type->quals |= quals;` ([src/parse/parse_decl.cpp:773](src/parse/parse_decl.cpp#L773)):

```cpp
    // `float<4>`, `unsigned char<16>`: a vector of the type the specifiers name (spec 7.11).
    if (at("<") && explicit_type->kind != TypeKind::Inferred) {
        advance();

        if (peek().kind != TokenKind::Number) {
            fail_here(std::string(LANE_COUNT_RULE));
        }

        explicit_type->lanes = Ident{std::string(peek().text), advance().loc};
        close_angle();
    }
```

A `<` can reach this point only for a lane count: the keyword loop stops at it, `parse_explicit_type_specifier` has already taken any type arguments, and a tag specifier has already taken any type parameters. The `Inferred` test leaves `auto<4>` to the declarator's own parse error. `close_angle` is the generics helper ([src/parse/parse_decl.cpp:492](src/parse/parse_decl.cpp#L492)), so `Pair<float<2>>` closes both lists.

In `parse_explicit_type_specifier` ([src/parse/parse_decl.cpp:918](src/parse/parse_decl.cpp#L918)), `if (at("<"))` becomes `if (at("<") && !at_lane_count())`, so the named type's `<4>` is left for the block above.

`Parser::at_lane_count`, in `src/parse/parser.cpp` before `at_self_type` ([src/parse/parser.cpp:455](src/parse/parser.cpp#L455)):

```cpp
/** True at the `<` of a vector's lane count, `<4>` (spec 7.11): a number, which no type argument starts. */
bool Parser::at_lane_count(size_t ahead) const {
    return at("<", ahead) && peek(ahead + 1).kind == TokenKind::Number;
}
```

In `parse_impl_type` ([src/parse/parse_decl.cpp:569](src/parse/parse_decl.cpp#L569)), compute `bool vector = at_lane_count(head);    // impl int32_t<4> (spec 7.11)` before `head` moves past the angle list, and take the type-name branch when `head > tag && (vector || at("*", head))`.

In `parse_attribute`, after the optional `prefix::name` is read ([src/parse/parser.cpp:546](src/parse/parser.cpp#L546)):

```cpp
    if (attr.prefix.empty() && attr.name == "vector") {
        fatal(attr.loc, "a vector type is written with its lane count after the lane type, as in 'typedef float<4> "
                        "Vec4;' or 'float<4> v;', not with [[vector(n)]] (spec 7.11)");
    }
```

### Checker

`Checker::lower_type`'s last line ([src/sema/check_type.cpp:36](src/sema/check_type.cpp#L36)) becomes `return type->lanes.name.empty() ? lower_base(type) : lower_vector(type);`, and below it:

```cpp
/** Lower `float<4>`, a vector of the base `type` names (spec 7.11); unknown after reporting why it cannot be one. */
const SemType *Checker::lower_vector(Type *type) {
    std::string problem;
    long long lanes = decimal_count(type->lanes.name);
    const SemType *vector = lanes < 0 ? nullptr : vector_type(_types, lower_base(type), lanes, problem);

    if (lanes < 0) {
        problem = std::string(LANE_COUNT_RULE);
    }

    if (vector == nullptr) {
        error(type->lanes.loc, problem);
    }

    return vector != nullptr ? vector : _types.unknown();
}
```

`lower_base` applies the node's qualifiers to the lane type, and `vector_type` moves a lane type's qualifiers onto the vector, so `const float<4>` is a `const` vector. A type lowered twice reports its error once, since identical diagnostics are printed once (`g_reported`).

In `head_type` ([src/sema/lookup.cpp:121](src/sema/lookup.cpp#L121)), the return becomes:

```cpp
    base = base != nullptr ? types.with_quals(base, type.quals) : nullptr;
    std::string problem;

    // `impl float<4>`, `impl int32_t<4>` (spec 7.11).
    return base != nullptr && !type.lanes.name.empty() ? vector_type(types, base, decimal_count(type.lanes.name), problem)
                                                        : base;
```

A head whose vector does not fit gets null here and so the impl error, and the checker's own lowering of the head reports the vector problem too. A typedef head (`impl Vec4` with `typedef float<4> Vec4;`) needs nothing more: `typedef_type` reads the typedef's `Type` through `head_type`.

### Semantic types (`src/sema/types.cpp`)

- `describe_type`'s `SemKind::Vector` case ([src/sema/types.cpp:626](src/sema/types.cpp#L626)) returns `qualifiers_text(type->quals) + describe_type(type->base) + "<" + std::to_string(type->lanes) + ">"`.
- `vector_attribute` ([src/sema/types.cpp:724](src/sema/types.cpp#L724)) returns only `gnu::vector_size` and `gnu::__vector_size__`.
- `attribute_count` becomes `decimal_count(const std::string &text)` with the same body; its one caller passes `attr.args`.
- `vector_spelling(const std::string &lane, long long lanes)` is defined after `stored_lanes`, outside the anonymous namespace, with the body of today's `vector_spelling(const SemType *)`, which is deleted ([src/sema/types.cpp:830](src/sema/types.cpp#L830)). Its one caller in `spelled` passes `std::string(builtin_spelling(type->base->builtin))` and `type->lanes`.
- `vector_type` and `vector_attribute_type` replace today's `vector_attribute_type` ([src/sema/types.cpp:745](src/sema/types.cpp#L745)):

```cpp
const SemType *vector_type(TypeTable &types, const SemType *lane, long long lanes, std::string &problem) {
    const SemType *plain = types.without_quals(lane);

    if (lane->kind == SemKind::Unknown) {
        return lane;
    }

    if (plain->kind != SemKind::Builtin || lane_size(plain->builtin) == 0) {
        problem = "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not '" +
                  describe_type(lane) + "' (spec 7.11)";
    } else if (!valid_vector(plain, lanes)) {
        problem = "a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so '" + describe_type(plain) +
                  "<" + std::to_string(lanes) + ">' does not fit (spec 7.11)";
    }

    // A qualified lane type qualifies the vector, as in C.
    return problem.empty() ? types.with_quals(types.vector(plain, static_cast<uint8_t>(lanes)), lane->quals) : nullptr;
}

const SemType *vector_attribute_type(TypeTable &types, const Attribute &attr, const SemType *lane,
                                     std::string &problem) {
    long long count = decimal_count(attr.args);    // the tokens joined by single spaces
    const SemType *plain = types.without_quals(lane);
    long long size = plain->kind == SemKind::Builtin ? static_cast<long long>(lane_size(plain->builtin)) : 0;
    long long lanes = size != 0 && count % size == 0 ? count / size : 0;

    if (count < 0) {
        problem = "'vector_size' takes its size in bytes as a decimal integer literal (spec 7.11)";
    } else if (size != 0 && (lanes == 3 || !valid_vector(plain, lanes))) {    // C's sizes are powers of two
        problem = "a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'gnu::vector_size(" +
                  attr.args + ")' on '" + describe_type(lane) + "' does not fit (spec 7.11)" +
                  (lanes == 3 ? "; write '" + describe_type(plain) + "<3>' for 3 lanes" : "");
    }

    return problem.empty() ? vector_type(types, lane, lanes, problem) : nullptr;
}
```

`decl_type`'s attribute branch ([src/sema/check_type.cpp:332](src/sema/check_type.cpp#L332)) and `typedef_type` in `lookup.cpp` keep calling `vector_attribute` and `vector_attribute_type` unchanged; they now see only C's form.

### Backend (`src/backend/c_printer.cpp`)

`named_declarator_text` ([src/backend/c_printer.cpp:617](src/backend/c_printer.cpp#L617)) loses its `vector` lookup and the `if` that appended `[[gnu::vector_size(…)]]`; it returns `declarator_text(decl.type, decl_name(decl) + (attrs.empty() ? "" : " " + attrs))` as before.

`base_type_text` ([src/backend/c_printer.cpp:670](src/backend/c_printer.cpp#L670)) splits in two, so the qualifiers can go outside the vector spelling. A lane type printed with its qualifiers inside `typeof` would make a vector of `const float`, which clang treats as a different type from a `const` vector:

```cpp
/** A base type's specifiers without its qualifiers, including a struct/union/enum body if it has one. */
std::string unqualified_base_text(const Type *base, int indent) {
    switch (base->kind) {
    // today's cases, each without its leading `quals +`; Inferred joins the cases that break
    }

    return "";
}

/** A base type as declaration specifiers; `float<4>` as C's vector type, its qualifiers outside (spec 7.11). */
std::string base_type_text(const Type *base, int indent) {
    std::string quals = qualifiers_text(base->quals);
    std::string text = unqualified_base_text(base, indent);

    if (base->kind == TypeKind::Inferred) {
        return quals.empty() ? "" : quals.substr(0, quals.size() - 1);
    }

    return quals + (base->lanes.name.empty() ? text : vector_spelling(text, decimal_count(base->lanes.name)));
}
```

`collect_type_deps` in `src/backend/emit_c.cpp` needs no change: a typedef lane is the same `Named` node, which already records its dependency, so `cove_types.h` orders `typedef typeof(main__Real __attribute__(…)) main__Reals;` after `main__Real`.

---

## Ordered Implementation Steps

1. **AST.** Add `LANE_COUNT_RULE` and `Type::lanes` to `src/parse/ast.h`; drop `|| attr.name == "vector"` from `is_cove_attribute` in `src/parse/ast.cpp` and remove `vector` from its doc comment in `ast.h` ([src/parse/ast.h:116](src/parse/ast.h#L116)). Check: `grep -n '"vector"' src/parse/ast.cpp` prints nothing.
2. **Parser.** Add `at_lane_count` (`parser_internal.h`, `parser.cpp`), the lane-count block in `parse_decl_specifiers`, the `!at_lane_count()` test in `parse_explicit_type_specifier`, the `vector` test in `parse_impl_type`, and the `[[vector]]` error in `parse_attribute`; delete the placement error in `parse_init_declarator`. Check: `grep -n 'find_attribute(decl->attrs, "vector")' src/parse/` prints nothing.
3. **Semantic types.** In `src/sema/types.cpp` and `types.h`: `describe_type`, `vector_attribute`, `decimal_count`, the public `vector_spelling` with the anonymous one deleted, `vector_type` and the new `vector_attribute_type`. Check: `grep -rn 'attribute_count' src/` prints nothing.
4. **Checker and impl heads.** `lower_type`'s return and `lower_vector` in `check_type.cpp`, its declaration in `check_internal.h`, and `head_type`'s return in `lookup.cpp`.
5. **Backend.** `named_declarator_text` and the `base_type_text` split in `c_printer.cpp`. Check: `make` builds with clang-tidy clean, and `git diff --numstat main -- src` sums within the budget.
6. **std.** Rewrite the 32 typedefs of `lib/std/types/vector.cove` from `typedef T Name [[vector(N)]];` to `typedef T<N> Name;`, keeping each trailing doc comment (realign the comment column). Check: `grep -rn '\[\[vector' lib/` prints nothing.
7. **Existing tests.** Rewrite the same way the typedefs of `tests/run/vector_types/main.cove` (lines 7–15; leave `Vec8`'s `gnu::vector_size` alone), `tests/std/source/types_test.cove` (lines 26–36), `tests/std/source/vec_test.cove` (line 463) and `tests/diagnostics/builtin_impls/main.cove` (line 31). A `sed -E 's/^typedef (.*[^ ]) ([A-Za-z0-9_]+) \[\[vector\(([0-9]+)\)\]\];/typedef \1<\3> \2;/'` does all of them. In `tests/diagnostics/builtin_impls/expected.txt` line 19, `'float [[vector(4)]]'` becomes `'float<4>'`. In `tests/project/test_vector_types.sh` line 23, the expected typedef becomes `typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) main__Vec3;` (line 24, `main__Vec8`'s C form, stays).
8. **Diagnostics test.** Rewrite `tests/diagnostics/vector_types/` as in Expected Behaviour.
9. **Error tests.** Delete `tests/errors/vector_placement/`; add `tests/errors/vector_attribute/` and `tests/errors/vector_lane_count/` as in Expected Behaviour.
10. **Run test.** Add `tests/run/vector_type_syntax/` as in Expected Behaviour.
11. **Documents.** Update the spec, rationale, tour, from-c, README, `docs/std/types.md` and `CLAUDE.md` as in Documentation Impact. Check: `grep -rn '\[\[vector' README.md docs/ lib/ tests/` finds only `tests/errors/vector_attribute/`, spec 7.11's sentence on the old spelling and the rationale's "Not chosen" entry; in `CLAUDE.md` it remains only where the parser rejects it and in the decision's history.
12. `make test`, then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `lib/std/types/vector.cove` |
| Modify | `tests/run/vector_types/main.cove` |
| Modify | `tests/std/source/types_test.cove` |
| Modify | `tests/std/source/vec_test.cove` |
| Modify | `tests/diagnostics/builtin_impls/main.cove` |
| Modify | `tests/diagnostics/builtin_impls/expected.txt` |
| Modify | `tests/diagnostics/vector_types/main.cove` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `tests/project/test_vector_types.sh` |
| Delete | `tests/errors/vector_placement/main.cove` |
| Delete | `tests/errors/vector_placement/expect` |
| Create | `tests/errors/vector_attribute/main.cove` |
| Create | `tests/errors/vector_attribute/expect` |
| Create | `tests/errors/vector_lane_count/main.cove` |
| Create | `tests/errors/vector_lane_count/expect` |
| Create | `tests/run/vector_type_syntax/main.cove` |
| Create | `tests/run/vector_type_syntax/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `docs/std/types.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All cases below are automated by `make test`.

### Run test: `tests/run/vector_type_syntax/`

`main.cove`, which `tests/run.sh` builds with the strict C flags:

```cove
// The vector type syntax (spec 7.11): `float<4>` in each position a type takes, multi-keyword and typedef-name lane
// types, const vectors, impls and type arguments closed by `>>`.
import std::ops;
import c "stdio.h";
import c "stdint.h";

typedef float<4> Vec4;
typedef float Real;
typedef Real<2> Reals;
typedef unsigned char<16> Bytes;
typedef long long<2> Longs;

struct Particle {
    float<4> position;
    const float<3> *anchor;
}

struct Pair<T> {
    T first;
    T second;
}

impl float<4> {
    float sum() const {
        return self.x + self.y + self.z + self.w;
    }

    Self halved() const {
        return *self / 2;
    }
}

impl int32_t<2> {
    int product() const {
        return self.x * self.y;
    }
}

static const float<4> ORIGIN = { 0, 0, 0, 1 };

/** Twice `a`, through ops::Add, which a vector meets with C's operator (spec 8.8). */
T twice<T: ops::Add>(T a) {
    return a + a;
}

/** `v` scaled by `k`, and the lane count, to show a vector in a return type list. */
(float<4>, int) scaled(float<4> v, float k) {
    return v * k, 4;
}

int main(void) {
    float<4> a = { 1, 2, 3, 4 };
    Vec4 same = a;                               // typedefs are transparent
    const float<4> c = a + same;
    float const<4> d = c;                        // specifiers in any order
    char unsigned<16> bytes = (Bytes){ 7 };      // `unsigned char<16>`
    Bytes copy = bytes;
    long long<2> longs = { 5, 6 };
    Longs more = longs;
    int32_t<4> ints = (int<4>){ 1, 2, 3, 4 };    // `int32_t` is `int`
    int32_t<2> pair2 = { 3, 4 };
    Reals reals = (Real<2>){ 0.5f, 1.5f };
    float<4> bits = (float<4>)ints;              // a cast keeps C's meaning: the bits
    float<4> half = a.halved();
    struct Particle p = { ORIGIN, nullptr };
    Pair<float<2>> halves = { { 1, 2 }, { 3, 4 } };
    float<4> doubled = twice<float<4>>(a);
    float<4> s, int lanes = scaled(a, 3);
    int generic = _Generic(a, float<4>: 1, default: 0);
    size_t size = sizeof(float<4>) + sizeof(unsigned char<16>) + sizeof(float<3>);

    printf("%g %g %g\n", (double)d.sum(), (double)half.sum(), (double)doubled.sum());
    printf("%d %d %d %d\n", copy[0], (int)more[1], ints.w, pair2.product());
    printf("%g %g %d\n", (double)reals.y, (double)p.position.w, bits[0] == 0 ? 0 : 1);
    printf("%g %g\n", (double)halves.first.y, (double)halves.second.x);
    printf("%g %d %d %zu\n", (double)s.sum(), lanes, generic, size);

    return 0;
}
```

`expected.txt`. Each value follows from the lane arithmetic: `d` is `a + a`, summing to 20; `half` sums to 5; a 3-lane vector takes 16 bytes, so the sizes add to 48.

```text
20 5 20
7 6 4 12
1.5 1 1
2 3
30 4 1 48
```

### Diagnostics test: `tests/diagnostics/vector_types/`

In `main.cove`, the first comment line says "vector types whose lanes do not fit" in place of "typedefs whose lanes do not fit", and lines 5–13 become the following, so every later line keeps its number:

```cove
typedef float<2> Vec2;
typedef float<3> Vec3;
typedef float<4> Vec4;
typedef float<8> Vec8;
typedef float<5> Five;
typedef bool<4> Flags;
typedef float Twelve [[gnu::vector_size(12)]];
typedef float Sum [[gnu::vector_size(4 * 4)]];
typedef float<0> Zero;
```

These lines are appended after `main`, whose `}` is the file's last line, 53, after one blank line, so the first appended line is 55:

```cove
typedef float<4u> Suffixed;
typedef double<16> Wide;
typedef long double<2> Long;
typedef Vec4<2> Nested;
typedef int Count;

/** A vector type of a type parameter, which is no lane type. */
T lanes<T>(T a) {
    T<4> v = { a, a, a, a };

    return a;
}

/** A typedef's lanes are spelled by their built-in type in messages: 'int<2>'. */
void spelled(void) {
    Count<4> counts = (Count<2>){ 1, 2 };
}

/** Two comparisons, not a vector type, since `n` is a value. */
bool chained(int n, int m) {
    return n < 4 > m;
}
```

The whole `expected.txt`: lines 9–13 change, every `'float [[vector(n)]]'` becomes `'float<n>'`, and the appended cases add the last six lines. `chained` adds none.

```text
main.cove:9:15: error: a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'float<5>' does not fit (spec 7.11)
main.cove:10:14: error: a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'bool' (spec 7.11)
main.cove:11:24: error: a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'gnu::vector_size(12)' on 'float' does not fit (spec 7.11); write 'float<3>' for 3 lanes
main.cove:12:21: error: 'vector_size' takes its size in bytes as a decimal integer literal (spec 7.11)
main.cove:13:15: error: a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'float<0>' does not fit (spec 7.11)
main.cove:16:22: error: this vector operation stores a value in a temporary, so it is allowed only in a function body (spec 7.11)
main.cove:31:17: error: 'float<3>' has 3 lanes, so it has no lane 'w' (spec 7.11)
main.cove:32:17: error: swizzles read vectors of up to 4 lanes, and 'float<8>' has 8; use a subscript such as 'v[0]' (spec 7.11)
main.cove:33:19: error: a swizzle follows '.', which reaches through pointers, not '?.' (spec 4.1, 7.11)
main.cove:34:16: error: '.rgb' is neither a swizzle, written with 'x', 'y', 'z' and 'w', nor a method of 'float<4>' (spec 7.11)
main.cove:35:7: error: a swizzle that is written names each lane once, but '.xx' names 'x' twice (spec 7.11)
main.cove:36:7: error: '++' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11)
main.cove:37:16: error: '+' needs vectors of one lane count, but has 'float<3>' and 'float<4>' (spec 7.11)
main.cove:38:14: error: cannot convert 'float<3>' to 'float<4>': a vector converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle it (spec 7.11)
main.cove:39:17: error: lane 3 is past the last lane of 'float<3>', which has 3 (spec 7.11)
main.cove:40:20: error: this brace list gives 4 lanes, but 'float<3>' has 3 (spec 7.11)
main.cove:41:14: error: 'float<4>' does not satisfy the bound 'Eq' of type parameter 'T' of 'same' (spec 8.7)
main.cove:42:7: error: '=' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11)
main.cove:43:7: error: '=' needs an lvalue, but '.xyz' reads its lanes into a new vector (spec 7.11)
main.cove:44:7: error: '=' needs an lvalue, but '.zyx' reads its lanes into a new vector (spec 7.11)
main.cove:45:7: error: '+=' needs vectors of one lane count, but has 'float<4>' and 'float<3>' (spec 7.11)
main.cove:46:7: error: '=' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11)
main.cove:46:15: error: '=' needs an lvalue, but '.zw' reads its lanes into a new vector (spec 7.11)
main.cove:47:9: error: '++' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11)
main.cove:48:22: error: '&' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11)
main.cove:49:18: error: cannot convert 'float<3> *' to 'float<4> *': a vector converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle it (spec 7.11)
main.cove:50:23: error: a swizzle follows '.', which reaches through pointers, not '->' (spec 4.1, 7.11)
main.cove:55:15: error: a vector's lane count is a decimal integer literal, as in 'float<4>' (spec 7.11)
main.cove:56:16: error: a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'double<16>' does not fit (spec 7.11)
main.cove:57:21: error: a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'long double' (spec 7.11)
main.cove:58:14: error: a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'float<4>' (spec 7.11)
main.cove:63:7: error: a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T' (spec 7.11)
main.cove:70:23: error: cannot convert 'int<2>' to 'int<4>': a vector converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle it (spec 7.11)
```

Each error from `<n>` points at the count's own token (column of `5` in `float<5>`), since `lower_vector` reports at `type->lanes.loc`.

### Error tests

| Directory | `main.cove` | `expect` |
|---|---|---|
| `tests/errors/vector_attribute/` | `typedef float Vec4 [[vector(4)]];`, a blank line, `int main(void) { return 0; }` | `not with [[vector(n)]]` |
| `tests/errors/vector_lane_count/` | `enum { N = 4 };`, `typedef float<N> Vec4;`, a blank line, `int main(void) { return 0; }` | `lane count is a decimal integer literal` |

### Unchanged

- `tests/run/vector_types/expected.txt` and every other check of `tests/project/test_vector_types.sh` except line 23: the program's behaviour and its non-typedef C are the same.
- `tests/std` passes in all three modes with the rewritten typedefs: the types and their sizes are the same.
- `tests/project/test_vscode.sh` passes: each rewritten std typedef keeps its trailing doc comment.

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`, which covers everything in Expected Behaviour, the whole-file blocks of the documents and `mkdocs build --strict`.
- Budget: `git diff --numstat main -- src | awk '{a+=$1; d+=$2} END {print a-d}'` at most 70, and the code-line count at most 40.
- `grep -rn '\[\[vector' src/ lib/` finds only the error message in `parser.cpp`.
- Manual, with clang 18 installed: `cove run --cc clang tests/run/vector_type_syntax/main.cove` prints the same `expected.txt` (`tests/run.sh` uses the default `cc`; `test_vector_types.sh` runs clang only on the older program).

---

## Documentation Impact

### `docs/spec.md`, 7.11 Vector types

- The opening block becomes `typedef float<3> Vec3;`, `typedef float<4> Vec4;`, `float<4> mix(float<4> a, float<4> b, float t);    // no typedef needed` and the unchanged `V8f` line.
- **Declaring** is rewritten: a type followed by a lane count in angle brackets, `float<4>`, is a vector of that many lanes of that type, and works wherever a type does (declarations, parameters, return types and return type lists, members, casts, compound literals, `sizeof`, `typeof`, `_Generic`, impl heads such as `impl float<4>` and `impl int32_t<4>`, and type arguments such as `Pair<float<2>>`, whose `>>` closes both lists, 8.3). The count is a decimal integer literal and follows all the declaration specifiers, which may come in any order (`unsigned char<16>`, `char unsigned<16>`, `long long<2>`); `const float<4>` and `float const<4>` are a `const` vector; qualifiers and storage classes go before the type, so `float<4> const v` is an error. The type before `<` is a built-in type or a typedef name the file knows as a type (`int32_t<4>`, `Real<2>`). After a type, `<` followed by a number is a lane count and anything else type arguments; in an expression, `n < 4 > m` with a value `n` stays two comparisons. `[[gnu::vector_size(n)]]` after a typedef's name declares a vector of `n` bytes, as in C, also with a decimal integer literal. `[[vector(n)]]`, Cove's earlier spelling, is an error that shows the new one. The sentence on headers' vector types stays.
- **Lanes**: the table's rows become `float<4>` (4 lanes); `double<8>` (8 lanes, 64 bytes); `typedef int32_t I4 [[gnu::vector_size(16)]];` (4 lanes of `int`); `float<5>`, `double<16>`, `float<0>` (no such lane count); `typedef float V3 [[gnu::vector_size(12)]];` (an error; write `float<3>`); `float<4u>`, `float<N>`, `typedef float V [[gnu::vector_size(4 * 4)]];` (not a decimal integer literal); `bool<4>`, `long double<2>`, `CharPtr<2>` with `typedef char *CharPtr;` (no such lane type); `Vec4<2>` with `typedef float<4> Vec4;`, and `T<4>` for a type parameter `T` (a vector and a type parameter are no lane type).
- **Types**: "Messages write a vector type as its lane type's built-in name and its count: `float<4>`, and `int<4>` for `int32_t<4>`," replacing "`float [[vector(4)]]`". In **Operators**, the mask is "`int<4>`".
- **Impls, generics, bounds**: add that `impl float<3>` names the same type as `impl Vec3`.
- **Lowering**: the first sentence becomes: a vector type prints as `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`, 3 lanes as 4, its qualifiers before it and its lane type as written (`int32_t<4>` prints `typeof(int32_t __attribute__((vector_size(4 * sizeof(int32_t)))))`), and a typedef of one as `typedef typeof(…) main__Vec3;`; a typedef in C's form keeps its attribute.
- 8.3's table of accepted type arguments adds `float<4>`.

### `docs/rationale.md`, Vector types

- The intro sentence becomes "`float<4>` is a SIMD vector of 4 `float` lanes, with C's operators lane by lane, swizzles and a `bool` from `==`."
- The `// vectors.cove` block's typedefs become `typedef float<3> Vec3;` and `typedef float<4> Vec4;` (it must still compile), and the generated C's two typedef lines become `typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) vectors__Vec3;` and the same for `vectors__Vec4`.
- **Why** gains a sentence: the lane count follows the type, so a vector needs no typedef and reads like the generic types beside it (`Stack<int>`, `Pair<float<2>>`), and `<` followed by a number was free after a type, since no type argument starts with a number and no C expression puts a type before `<`.
- **Not chosen**: the first bullet is replaced by two: "`[[vector(n)]]` on a typedef, Cove's first spelling: every vector type needed a typedef, so a parameter, cast or type argument could not name one directly." and "`float[<3>]` or built-in names such as `float3`: `[<` is new punctuation, and names do not scale to SIMD widths."

### `docs/tour.md`

The **Vector types** bullet ([docs/tour.md:515](docs/tour.md#L515)) starts "a lane type with a lane count, `float<4>`, gives the C compiler's SIMD vectors, also without a typedef, …", and the block's three typedefs become `typedef float<2> Vec2;`, `typedef float<3> Vec3;`, `typedef float<4> Vec4;`.

### `docs/from-c.md`

- Line 125: the Cove column becomes "`typedef float v4 [[gnu::vector_size(16)]];`, or `float<4>` (`typedef float<4> Vec4;` for a name)".
- Line 185: "`float<3>` and `a + b`, or `types::Vec3f` from `import std::types;`".

### `README.md`

Line 72: "Vector types: `float<4>` is a SIMD vector with C's operators, `v.xyz` swizzles, `(float<4>){ v.xyz, 1 }` and one `bool` from `==`, lowered to the C compiler's vector extension ([why](docs/rationale.md#vector-types))."

### `docs/std/types.md`

Line 78: "a user's own `float<4>`" in place of "a user's own `typedef float V4 [[vector(4)]];`".

### `CLAUDE.md`

- Architecture item 2 (parser): replace "`[[vector(n)]]` on a declarator that is not a typedef's is a parse error (`Parser::parse_init_declarator`, spec 7.11)." with "`<n>` after the declaration specifiers, a number after `<` (`Parser::at_lane_count`), is a vector's lane count, `Type::lanes` (`Parser::parse_decl_specifiers`; `impl int32_t<4>` in `parse_impl_type`), and `Parser::parse_attribute` rejects `[[vector(n)]]` (spec 7.11)."
- Item 4 (checker): "made by `TypeTable::vector` from a type's `<n>` (`Checker::lower_vector`, `vector_type` in `src/sema/types.cpp`, in impl heads `head_type` in `src/sema/lookup.cpp`) or a typedef's `[[gnu::vector_size(n)]]` (`vector_attribute_type`, …)" in place of "from a typedef's `[[vector(n)]]` or `[[gnu::vector_size(n)]]` (…)".
- Item 5 (backend): "A vector type prints as `typeof(…)` …, 3 lanes as 4 (`spelled`, and for a written `float<4>` `base_type_text` through `vector_spelling`, its qualifiers outside), and a typedef's `[[gnu::vector_size(n)]]` as written" in place of the `[[vector(n)]]`/`named_declarator_text` clause.
- Known gaps, Vector types: delete "and `[[vector(n)]]` on a parameter is ignored, like a misplaced `[[inline]]`" and "both attributes on one typedef reach the C compiler"; add "a lane typedef the parser does not know as a type where it is used (a C typedef from a header reached only through `#include` or not visible to the module, such as `size_t` from `stdint.h` alone in a strict module) reads `name<4> v;` at block scope as comparisons; with clang, a lane typedef that carries a qualifier (`typedef const float CF;`, then `CF<4>`) makes a vector of qualified lanes, a different type from `const float<4>`, which clang reports where the two meet."
- Decisions, Vector types: "Cove's `[[vector(lanes)]]` prints as it" becomes "Cove's type syntax `float<4>`, the lane type then the lane count (user decision, 2026-11-28, replacing the 2026-11-26 attribute `[[vector(lanes)]]`, now an error), prints as `typeof(<lane> __attribute__((vector_size(…))))`", and "both attributes only on a typedef, `[[vector(n)]]` elsewhere a parse error" becomes "`[[gnu::vector_size(n)]]` only on a typedef". Append this plan's choices (`plans/implemented/vector-type-syntax.md`): `<n>` after the complete specifiers with qualifiers before it, a number after `<` deciding, the count checked as a decimal literal by the checker, `T<4>` and vectors of vectors rejected as lane types, messages with the built-in lane name, typedefs printed through `typeof`, `[[vector(n)]]` an error in every position.

---

## Potential Challenges

- **Name hiding in `types.cpp`.** The new public `vector_spelling(const std::string &, long long)` would be hidden by an anonymous-namespace overload of the same name; deleting the `SemType` overload, as Implementation says, avoids it.
- **The qualifier split in `base_type_text`.** Every case loses its `quals +` and the `Inferred` case moves out; a missed case prints a type without its qualifiers, which the strict C flags of `tests/run` catch through `-Wcast-qual` and `const` mismatches.
- **Column numbers in the diagnostics test.** They depend on the error landing at `type->lanes.loc`; reporting at `type->loc` puts keyword lanes at the declaration's first column instead.

---

## Critical Files

- [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): `parse_decl_specifiers` (line 704), `parse_explicit_type_specifier` (line 897), `parse_type_args` and `close_angle` (lines 475–500), `parse_impl_type` (line 569).
- [src/parse/parser.cpp](src/parse/parser.cpp): `at_type_name_start`, `at_generic_head`, `at_declaration_start`, `angle_list_end`, `at_call_type_args` (lines 332–452), `parse_attribute` (line 530).
- [src/sema/types.cpp](src/sema/types.cpp): `describe_type` (line 599), `valid_vector`, `vector_attribute`, `attribute_count`, `vector_attribute_type` (lines 717–773), `vector_spelling` and `spelled` (lines 830–870).
- [src/sema/check_type.cpp](src/sema/check_type.cpp): `lower_type`, `lower_base`, `decl_type` (line 310).
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `head_type` (line 105), `typedef_type` (line 129).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `named_declarator_text` (line 617), `base_type_text` (line 670).
- [plans/implemented/vector-types.md](plans/implemented/vector-types.md): the design this plan changes the spelling of.

---

## Non-Goals

- **Matrices** (`float<4, 4>`): a later plan; the second count is a parse error until then.
- **A lane count that is not a literal** (`float<N>` with an enum constant or macro): the attribute took only literals, and a constant evaluator is the deferred integer generic parameters' work (NOTES.md item 9).
- **`T<4>` for a type parameter**: rejected; it would need lane checks per copy or a new kind of bound.
- **Qualifiers after `<n>`** (`float<4> const v`): a parse error; one place for qualifiers keeps the parser change to one block.
- **Telling a lane typedef the parser does not know from a comparison at block scope**: `x < 4 > y;` with an unknown `x` is a valid C expression statement, so it stays one, as `Stack<int> s;` does for an unknown `Stack`; recorded as a known gap.
- **A migration tool for `[[vector(n)]]`**: the error message shows the rewrite, and the repository's own uses are rewritten here.

---

## Notes

[^prototype]: The prototype was built in the plan's worktree from `main` (8f1d9a1) with `make PROFILE=release`, and `tests/run.sh` gave 386 passed and 5 failed: `errors/vector_placement`, `diagnostics/builtin_impls`, `diagnostics/vector_types`, `project/test_vector_types` (its typedef line) and the `docs/rationale.md` whole-file block, which are exactly the files this plan updates. With `lib/std/types/vector.cove` and the test typedefs rewritten, `tests/std` passed in all modes and `test_vscode.sh` passed. The run test and diagnostics test above were checked against it, the run test with gcc and clang under the strict C flags.

[^no-new-kind]: A new `TypeKind::Vector` wrapping its lane type was considered. It would need a case in every switch over `TypeKind` (the checker, resolver, impl heads, the backend's specifier and dependency printers), about a dozen places, for a node that only ever wraps a base type. A field on the base node needs no new case anywhere: code that does not care about vectors keeps working on the lane type, and three readers (lowering, impl heads, printing) look at the field.

[^no-ambiguity]: The parser reads a type only where a type can start: declaration specifiers, casts and compound literals (`at_parenthesized_type`), `sizeof`, `typeof`, `_Generic`, type arguments and impl heads. In each, a built-in type keyword is never followed by `<` in C, and a typedef name followed by `<` was already the generics syntax, whose argument never starts with a number. An expression `n < 4 > m` reaches no type parser: `at_type_name_start` and `at_declaration_start` answer from the oracle and the block scopes, and a local value named like a typedef hides it there. `Stack<4>` for a generic struct is read as a vector and fails the lane-type check, which is also an error today. Inside type arguments, `angle_list_end` counts the inner `<` and the `>>`, so `at_call_type_args` sees `v.m<float<4>>(x)` as one list, and `close_angle` splits the `>>` on the way out. The prototype confirmed every row of the table, including `n < 4 > m` compiling as comparisons.

[^checker-not-parser]: The parser does not include `sema/` headers, so a decimal check there would repeat `attribute_count`'s logic. Checking in the checker also makes a bad count an ordinary error that lets checking go on, where a parser error stops the file. Only "no number at all" is the parser's, because it cannot store a count then; the shared `LANE_COUNT_RULE` keeps the two messages identical.

[^type-param]: Allowing `T<4>` would mean checking the lanes once per copy, an error found while printing copies, which Cove avoids everywhere else, or a new bound that says "a lane type", which no plan has asked for. A generic body could not do anything lane-specific with such a vector anyway, since a `T` is opaque. A `float<4>` type argument (`twice<float<4>>`) works, since the vector is complete before it becomes `T`.

[^editor]: `describe_type` feeds the index's `decl` details and the keys of its `member` lines, so both change together from `float [[vector(4)]]` to `float<4>`, and completion's lookup by key keeps matching. `completion.js` strips qualifiers, `*` and `[]` from a detail and never reads `[[vector`. Its generic-snippet test reads `name<…>` from a declaration's line only directly after the completed name, so `typedef float<4> Vec4;` does not make `Vec4` look generic. The TextMate grammar is generated from the lexer's keywords and knows no attribute.

[^typedef-output]: The brief proposed keeping the typedef's `[[gnu::vector_size(n * sizeof(lane))]]` output. With the count now in the type, keeping it would need `named_declarator_text` to detect a vector base and move its count onto the declarator, more code than today's branch. Printing every vector base through `vector_spelling` deletes that branch instead. gcc 13 and clang 18 accept `typedef typeof(T __attribute__((vector_size(n))))` for built-in and typedef lanes alike, and the typedef is the same type to both compilers and to debuggers.

[^attribute-error]: Removing the attribute without an error would pass `[[vector(4)]]` to the C compiler, which only warns about an unknown attribute, while Cove would treat the typedef as a plain `float`: the user would then meet swizzle errors far from the cause. One check in `parse_attribute` costs as many lines as the placement check it replaces, and names the fix.

## Implementation Notes

- `src/` measured +37 code lines and +64 in total (`git diff --numstat main -- src`), within the budget of 40 and 70.
- `is_cove_attribute`'s doc comment in `src/parse/ast.h` lost `vector` as step 1 says, and gained `bench`, which the function already consumed but the comment did not list.
- `spelled` in `src/sema/types.cpp` reads the lane's spelling into a local before calling the public `vector_spelling`, so the call fits the 120-column line; the plan passed the expression inline.
- Manual check (Verification): `cove run --cc clang-18` with the strict flags on `tests/run/vector_type_syntax/main.cove` prints its `expected.txt`.
- Audit round 1 fix: a vector written inside `sizeof`, `alignof` or a macro's type argument (`va_arg`, `offsetof`) was never lowered, so `sizeof(float<5>)` reached the C compiler and `sizeof(T<4>)` in a generic compiled per copy, against spec 7.11's lane table. The plan lowered a lane count only in `lower_type` and `head_type`. The rule restored: every base type node with a lane count is lowered, and its count and lane type checked, wherever the checker walks a type. `Checker::check_base_exprs` now calls `lower_vector` on such a node, beside its existing `lower_base` of a generic instance for the same reason; its readers are `check_type_exprs` (`sizeof`, `alignof`, type arguments of macros, casts, compound literals, `_Generic` associations) and `check_group`, whose declarations `decl_type` lowers again, which cannot report twice because an identical diagnostic is printed once (`g_reported`). `tests/diagnostics/vector_types` gained `sizeof(float<5>)`, `sizeof(T<4>)` and `alignof(bool<4>)`, written and failing before the fix.
- Advisory fixes after the audit (the user's request): `impl float<5>` and `impl float<4u>` now report the lane problem in `head_type` beside the impl error, as the plan says; a lane count follows only built-in type specifiers or a typedef name, so `typeof(x)<4>` and `_Atomic(float)<4>` are parse errors; a count too long to read is read by its first 18 digits, so it gets the "does not fit" message with the count as written; tests cover these and the rejections checked only by hand before (`float<4> const v`, `float<4, 4>`, `[[vector]]` on a parameter, a pointer typedef's lanes, both forms on one typedef, `offsetof` and `va_arg` with a bad vector, `impl float<4>` and `impl Vec4` adding to one type). The `src/` change is now +40 code lines and +70 in total, the budget exactly. No further audit round was run.
