---
depends-on: [no-declaration-lists]
touches-shared: [src/parse/ast.h, src/parse/ast.cpp, src/parse/parser_internal.h, src/parse/parser.cpp, src/parse/parse_decl.cpp, src/parse/parse_stmt.cpp, src/parse/parse_expr.cpp, src/sema/resolve.cpp, src/sema/types.h, src/sema/types.cpp, src/sema/check_internal.h, src/sema/check.cpp, src/sema/check_expr.cpp, src/sema/check_type.cpp, src/backend/c_printer.h, src/backend/c_printer.cpp, src/backend/c_statements.cpp, src/backend/emit_c.cpp, docs/spec.md, docs/tour.md, CLAUDE.md, README.md]
---

# Multiple Return Values — Implementation Plan

## Overview

A Cove function may return several values. Its return type is a *return type list*, two or more types in parentheses: `(int, Error) parse(const char *s)`. Inside it, `return n, err;` returns one value per type and `return g();` forwards another such call. A caller takes the values apart with a *destructuring declaration*, `int n, Error err = parse(s);`, or a *destructuring assignment*, `n, err = parse(s);`, where `_` discards a value. A call that returns several values (a *multi-value call*) may appear only in those places, in `return g();`, or as a statement (`f();`, `(void)f();`).

Each such function returns a struct of its own, `struct <C name>__ret { T1 _0; T2 _1; }`, defined next to its prototype. There is no shared struct per list of types and no tuple type. Returns and destructuring lower to plain C statements with C23 `auto` temporaries, so values are evaluated left to right.

The change touches every stage, each in a small way. The parser reads the list as a new base type `TypeKind::Results` ([src/parse/parse_decl.cpp:611](src/parse/parse_decl.cpp#L611)) and the destructuring declaration as `StmtKind::Destructure`, at the `,` seam the no-declaration-lists work left in `Parser::parse_one_declarator` ([src/parse/parse_decl.cpp:373](src/parse/parse_decl.cpp#L373)). The resolver declares the destructured names after the call. The checker gives a multi-value call the new `SemKind::Results` type, enforces where it may appear, and checks returns, in a new `src/sema/check_results.cpp`. The emitter prints the results struct before each prototype ([src/backend/emit_c.cpp:410](src/backend/emit_c.cpp#L410)) and lowers the statements ([src/backend/c_statements.cpp:115](src/backend/c_statements.cpp#L115)). The spec gains sections 6.2–6.4, a 7.4 lowering bullet and two section 8 entries.

Target size: about 700 lines of `src`, most of them in the parser and the new checker file.

---

## Architecture Decisions

### One struct per function, named after its symbol

A function with a return type list returns `struct <C name>__ret`, where `<C name>` is the function's `Decl::c_name` (its mangled symbol, or its `[[export]]` name). The fields are `_0`, `_1`, … in list order, each declared with the element type as written. The tag is computed in the emitter from the function's `Decl`; nothing registers it.[^own-struct]

| Cove | C |
|---|---|
| `(int, Error) parse(const char *s)` in module `num` | `struct num__parse__ret { int _0; struct num__Error _1; };` then `struct num__parse__ret num__parse(const char *s);` |
| `(Range, bool) make(int lo, int hi)` in `impl Range`, module `main` | `struct main__Range__make__ret { struct main__Range _0; bool _1; };` |

### The struct goes right before the function's prototype

The emitter writes the results struct immediately before the prototype it already writes for every function symbol: in the module header for an exported function or any impl function (`emit_module_header`, [src/backend/emit_c.cpp:421](src/backend/emit_c.cpp#L421)), and in the module's `.c` before the forward declaration of a `static` function (`emit_static_forward_declarations`, [src/backend/emit_c.cpp:446](src/backend/emit_c.cpp#L446)). Both files see `cove_types.h` first, where every Cove type is complete, so any element type valid as a struct member is valid there. Trait functions have no C symbol and get no struct.[^header-placement]

### A return type list is a base type, `TypeKind::Results`

`parse_decl_specifiers` reads `(T1, T2, …)` where a type specifier would go, but only when no type has been seen yet and the context is `TopLevel`, `Impl` or `Trait`. The result is a `Type` of the new base kind `TypeKind::Results` whose `results` vector holds each element as a type name. The function declarator is then built around it as around any base type, so `decl->type` is `Function` with `base` the list. After the declarator, `check_return_list_declaration` rejects a typedef and any declarator that is not directly a function.[^base-type]

At block scope a statement starting `(int, …` reaches `parse_cast`, which now fails at the `,` with a targeted message. This is how a block-scope declaration of such a function is rejected without any lookahead.[^block-scope-ban]

### The destructuring declaration hangs off the one-declarator seam

`parse_one_declarator` keeps rejecting a `,` after a declarator in every context except `Block`. In `Block`, when the token after the `,` starts another *element* (`_` followed by `,` or `=`, or a declaration), it returns without consuming the `,`. `parse_block_item` sees the `,` and calls `parse_destructuring_declaration`, which collects the elements and the call into a `StmtKind::Destructure` statement. A statement that starts with `_ ,` and continues with a declaration (`_, Error e = f();`) goes to the same function directly.[^parser-seam]

| Block-scope source | Parses as |
|---|---|
| `int a, int b = f();` | `Destructure`, elements `a`, `b` |
| `int a, _ = f();` | `Destructure`, elements `a`, `_` |
| `_, Error e = f();` | `Destructure`, elements `_`, `e` |
| `_, b = f();` | expression statement (the assignment form) |
| `int a, b;` / `int a = 1, b = 2;` / `int a, *p = f();` | unchanged: one-declarator error (spec 7.3) |
| `for (int a, int b = f(); …)`, file-scope `int a, int b = f();` | unchanged: one-declarator error (spec 7.3) |

The last element's `= call` is parsed as that element's initializer by the existing `parse_init_declarator`, then moved into `Stmt::expr`. Elements are validated in the parser: no storage class (this includes `auto`), function specifier, alignment or attributes, and no initializer except on the last element.

### The destructuring assignment is recognised by the checker

`a, b = f();` parses as the C expression `a, (b = f())`, and it means destructuring only when `f()` returns several values, which only the checker knows. The checker matches the shape (a chain of commas whose last operand is `x = call`), checks the call, and if its type is `SemKind::Results` it sets `Stmt::destructures` and checks each target. Otherwise the statement is checked as ordinary C. The AST is not rewritten.[^assign-checker]

### A multi-value result is the semantic type `SemKind::Results`

A function's semantic type stays `SemKind::Function`; its `base` (the result) becomes a `SemKind::Results` type whose `results` vector holds the element types. A call's `Expr::sem` is that type, through every existing call path (`call_type`, `member_call_type`, `trait_call_type`). It mirrors `SemKind::Function`, which already holds a vector of types.[^results-kind]

With that type in place, existing code needs only small additions:

- Must-use: `warn_unused_result` ([src/sema/check.cpp:231](src/sema/check.cpp#L231)) treats any non-void result as a value, so a bare `f();` warns with the existing message. One added condition skips a call already reported as misplaced.
- Trait conformance: `trait_types_match` gains a `Results` case that compares element by element with the existing top-level rules (qualifiers ignored, `Self` placeholder, unknown matches anything).
- Forwarding `return g();` uses the same comparison through a new `results_match`.[^lenient-match]
- `describe_type` prints a list as `(int, struct Error)`.

### Positions are enforced at the call, with one allowed node per statement

`compute_type`'s `Call` case passes its result through `multi_value_result`. If the result is `Results` and the call is not `Checker::_multi_value_call`, it reports an error and returns unknown. `_multi_value_call` is set only by `check_expr_allowing(expr, call)`, which `check_results.cpp` calls with the one call a statement may hold:

| Statement | Allowed call (parentheses stripped) |
|---|---|
| `Destructure` | its `expr` |
| expression statement `a, b = call;` (destructuring assignment) | `call` |
| expression statement `call;` or `(void)call;` | `call` |
| `return call;` in a function with a return type list | `call` |
| anything else: initializers, operands, arguments, conditions, `?:` branches, `return` in other functions | none |

The first clause of a `for` is an expression statement too, so `check_stmt` checks it through `check_for_init`, which allows nothing. The third clause and conditions already go through plain `check_expr`.[^positions-marker]

### Returns are checked against the enclosing function

The checker has not checked `return` so far. `check_definitions` now records the function whose body it checks in `Checker::_function`. In a function with a return type list, `check_results_return` handles every `return`:

- `return g();` (parentheses stripped, a call returning `Results`): the lists must match through `results_match`.
- Otherwise the value is split at its top-level commas with `comma_operands`, each operand is checked on its own, and the count must equal the list's length. `return;` gives 0 values. `return (a, b);` gives 1, since a parenthesized comma is one operand.

The `Comma` node itself is never checked, because `comma_type` would warn that the left value is unused.[^no-comma-check] The checker records `Stmt::results_function = _function` so the emitter knows which struct to build. A `return` in any other function is unchanged.

### The checker annotates, the emitter lowers

The emitter lowers from three annotations: `Stmt::results_function` (a `return` in a multi-value function), `Stmt::destructures` (a destructuring assignment) and the `Destructure` statement kind. This is the pattern of `Expr::method` and `Expr::receiver`: the checker decides, the AST keeps the source shape, and `receiver_text` prints the synthesized C `(struct T[1]){ x }` ([src/backend/c_printer.cpp:154](src/backend/c_printer.cpp#L154), spec 7.4). Each lowered statement is printed on one line, so `#line` mapping is unchanged.[^annotation]

| Cove | C (one line) |
|---|---|
| `return n, err;` in `f` | `{ auto cove_v0__ = n; auto cove_v1__ = err; return (struct m__f__ret){ cove_v0__, cove_v1__ }; }` |
| `return g();` in `f` | `{ auto cove_r__ = m__g(); return (struct m__f__ret){ cove_r__._0, cove_r__._1 }; }` |
| `int n, Error e = g();` at line 12, column 5 | `auto cove_r12_5__ = m__g(); int n = cove_r12_5__._0; struct m__Error e = cove_r12_5__._1;` |
| `int n, _ = g();` | `auto cove_r12_5__ = m__g(); int n = cove_r12_5__._0;` |
| `n, _ = g();` | `{ auto cove_r__ = m__g(); n = cove_r__._0; }` |
| `_, _ = g();` | `(void)m__g();` |
| `g();`, `(void)g();` | as written |

The destructuring declaration is not wrapped in braces, because its names stay in scope; its temporary is named after its line and column so that two in one block differ. The other forms are blocks, so `if (x) a, b = g();` stays one statement. The temporaries use C23 `auto`, so the generated C needs a compiler with C23 type inference (gcc 13, clang 18).[^auto]

Generated names end in exactly two underscores after a letter or digit. No Cove identifier contains `__`, and no mangled symbol can end that way.[^names]

### Destructured names come into scope after the call

A destructuring declaration means exactly its lowering: the call runs first, then each element is declared in order. The resolver therefore resolves `Stmt::expr` before the elements, and declares each element in the enclosing block scope with the existing `resolve_group(element, true)`. A later element's type may use an earlier name (`int n, typeof(n) m = f();`). Names in the call refer to what was in scope before the statement.[^scope]

### `_` is syntactic

In a destructuring declaration, `_` before `,` or `=` is a discard and stores a null element. In a destructuring assignment, a target that is the unqualified name `_` is a discard (`is_discard`), even where a variable named `_` is in scope. Elsewhere `_` stays an ordinary identifier.

### Multi-value checking lives in `check_results.cpp`

The new checker code goes in `src/sema/check_results.cpp`, as composition went in `check_compose.cpp` and impls in `check_impl.cpp` (see the file list at [src/sema/check_internal.h:11](src/sema/check_internal.h#L11)). `check.cpp` only gains the calls into it.

---

## Public API

All additions are internal to the compiler.

`src/parse/ast.h`:

```cpp
enum class TypeKind : uint8_t {
    // … after Inferred, still among the base kinds:
    /** A return type list `(T1, T2, …)`, only as a function's return type (spec 6.2); see Type::results. */
    Results,
    // Pointer, Array, Function unchanged
};

struct Type {
    // … after `variadic`:
    // Results: the element types, in order (spec 6.2).
    std::vector<Type *> results;
};

enum class StmtKind : uint8_t {
    // … after Decl:
    /** A destructuring declaration, `int n, Error e = f();` (spec 6.3). */
    Destructure,
    // …
};

struct Stmt {
    // … after end_loc:
    /** Destructure: one declaration per value, in order, each with one declarator; null for `_`. `expr` is the call. */
    std::vector<DeclGroup *> elements;

    /** Type checking: an expression statement `a, b = f();` whose call returns several values (spec 6.3). */
    bool destructures = false;

    /** Type checking: for `return` in a function with a return type list (spec 6.2), that function. */
    const Decl *results_function = nullptr;
};

/**
 * The operands of a chain of commas, left to right: `a, b, c` gives a, b and c. A parenthesized comma is one operand,
 * and any other expression gives itself (spec 6.2, 6.3).
 */
std::vector<Expr *> comma_operands(Expr *expr);

/** True for the unqualified name `_` as a destructuring target, which discards its value (spec 6.3). */
bool is_discard(const Expr *expr);
```

`src/sema/types.h`:

```cpp
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results };

struct SemType {
    // … after `tag`:
    std::vector<const SemType *> results;   // Results: the element types (spec 6.2)
};

class TypeTable {
public:
    /** The result of a function with a return type list: one type per value (spec 6.2). */
    const SemType *results(std::vector<const SemType *> elements);
};

/**
 * Equality of two return type lists (spec 6.2): the same length, each element compared as trait signatures compare a
 * result, ignoring top-level qualifiers, with unknown equal to anything.
 */
bool results_match(const SemType *a, const SemType *b);
```

`src/backend/c_printer.h`:

```cpp
/** The C type a function with a return type list returns, `struct <C name>__ret` (spec 7.4). */
std::string results_struct_type(const Decl &function);

/**
 * The definition of a function's results struct, `struct f__ret { int _0; struct Error _1; };` (spec 7.4); empty for a
 * function without a return type list.
 */
std::string results_struct_definition(const Decl &function);

/** A function's return type as declaration specifiers: its results struct, or its group's base type. */
std::string function_base_text(const Decl &function);
```

---

## Internal Structure

Only the logic that is not obvious is spelled out. The parser's messages are fixed texts, given in the error-test table under _Expected Behaviour_; use them verbatim.

### Parser

`src/parse/parser_internal.h`: `at_declaration_start` takes an offset, `bool at_declaration_start(bool &force_type_name, size_t ahead = 0) const;`. Its first line becomes `size_t i = skip_attribute_tokens(ahead);`, since every helper it calls already takes an offset. New members:

```cpp
    // parse_decl.cpp: return type lists (spec 6.2)
    Type *parse_return_list();
    void check_return_list_declaration(const DeclGroup &group) const;

    // parse_stmt.cpp: destructuring declarations (spec 6.3)
    bool at_destructuring_element(size_t ahead) const;
    bool at_discard_before_declaration() const;
    Stmt *parse_destructuring_declaration(const Loc &loc, DeclGroup *first);
    void parse_destructuring_element(Stmt *stmt);
    void add_destructuring_element(Stmt *stmt, DeclGroup *element);
    void check_destructuring_element(const DeclGroup &element) const;
```

`src/parse/parse_decl.cpp`:

- A free function `allows_return_list(DeclContext ctx)` in the anonymous namespace: true for `TopLevel`, `Impl` and `Trait`.
- In `parse_decl_specifiers`, a branch directly before the `parse_explicit_type_specifier` branch (line 636): `else if (explicit_type == nullptr && builtins.empty() && at("(") && allows_return_list(ctx)) { explicit_type = parse_return_list(); }`.
- `parse_return_list`: consume `(` and make a `TypeKind::Results` type at its location; push `parse_type_name(true)` while `accept(",")`; `expect(")", "to close the return type list")`; fail at the `(` if there are fewer than two elements.
- `check_return_list_declaration`: with `decl = group.decls.front()`, fail at `decl->name.loc` if the group has `STORAGE_TYPEDEF`, then if `decl->type->kind != TypeKind::Function || decl->type->base != group.base`.
- In `parse_declaration`, after `parse_one_declarator(group, ctx);` (line 285): call `check_return_list_declaration(*group)` when `group->base->kind == TypeKind::Results`.
- `parse_one_declarator` keeps the `,` for its caller in one case:

  ```cpp
      if (at(",")) {
          // At block scope a `,` before another element starts a destructuring declaration, which
          // Parser::parse_block_item finishes (spec 6.3).
          if (ctx == DeclContext::Block && at_destructuring_element(1)) {
              return;
          }

          reject_declarator_list(ctx);
      }
  ```

  Update its doc comment to say so.

`src/parse/parse_expr.cpp`, `parse_cast`: between `parse_type_name(true)` and `expect(")", "after the type name")` (line 172), `fail_here(...)` if `at(",")`.

`src/parse/parse_stmt.cpp`. `parse_block_item`, after the directive case:

```cpp
    if (at_discard_before_declaration()) {
        return parse_destructuring_declaration(loc, nullptr);
    }

    bool force_type_name = false;

    if (at_declaration_start(force_type_name)) {
        DeclGroup *group = parse_declaration(DeclContext::Block, force_type_name);

        // parse_one_declarator leaves a `,` only before another destructuring element (spec 6.3).
        if (at(",")) {
            return parse_destructuring_declaration(loc, group);
        }

        Stmt *stmt = _ast.new_stmt(StmtKind::Decl, loc);
        stmt->decl = group;

        return stmt;
    }
```

- `at_destructuring_element(ahead)`: true for `_` followed by `,` or `=`, or when `at_declaration_start(force, ahead)`.
- `at_discard_before_declaration()`: skip `_ ,` pairs (`ahead += 2`); true if at least one was skipped and `at_declaration_start(force, ahead)`. `_, b = f();` is therefore an expression statement, and `_, Error e = f();` a declaration.
- `check_destructuring_element`: fail with the "expected a type and a name" message unless the group is `GroupKind::Declarations` with exactly one declarator; fail with the "type and a name only" message if it has storage, `is_inline`, `is_noreturn`, `align_type`, `align_expr`, group attributes or declarator attributes.

The rest of the destructuring parse:

```cpp
/**
 * Parse a destructuring declaration (spec 6.3) from its first element on.
 *
 * @param first - the first element, already parsed, with the cursor at the `,` after it; null when the statement
 * starts with `_`, with the cursor at that `_`.
 */
Stmt *Parser::parse_destructuring_declaration(const Loc &loc, DeclGroup *first) {
    Stmt *stmt = _ast.new_stmt(StmtKind::Destructure, loc);

    if (first != nullptr) {
        add_destructuring_element(stmt, first);
    } else {
        parse_destructuring_element(stmt);
    }

    while (stmt->expr == nullptr) {
        expect(",", "between the elements of a destructuring declaration");
        parse_destructuring_element(stmt);
    }

    return stmt;
}

/** Parse one element: `_`, possibly followed by `= call;`, or a type and a name. */
void Parser::parse_destructuring_element(Stmt *stmt) {
    if (at("_") && (at(",", 1) || at("=", 1))) {
        advance();
        stmt->elements.push_back(nullptr);

        if (accept("=")) {
            stmt->expr = parse_assignment();
            expect(";", "after the destructuring declaration");
        }

        return;
    }

    bool force_type_name = false;

    if (!at_declaration_start(force_type_name)) {
        fail_here(/* "expected a type and a name, or '_'" message */);
    }

    add_destructuring_element(stmt, parse_declaration(DeclContext::Block, force_type_name));
}

/**
 * Add a typed element. parse_one_declarator consumed the `;` unless a `,` follows, so without a `,` this is the last
 * element and its initializer is the call (spec 6.3).
 */
void Parser::add_destructuring_element(Stmt *stmt, DeclGroup *element) {
    check_destructuring_element(*element);
    stmt->elements.push_back(element);
    Decl *decl = element->decls.front();

    if (at(",")) {
        if (decl->init != nullptr) {
            fail(decl->init->loc, /* "only the last element" message */);
        }

        return;
    }

    if (decl->init == nullptr) {
        fail(decl->name.loc, /* "ends with '=' and a call" message */);
    }

    if (decl->init->is_list) {
        fail(decl->init->loc, /* "not a brace list" message */);
    }

    stmt->expr = decl->init->expr;
    decl->init = nullptr;
}
```

### Checker

`src/sema/check_internal.h`: add the new file to the header comment ("… and check_results.cpp (multiple return values)"), and to `Checker`:

```cpp
    // check_results.cpp: multiple return values (spec 6.2–6.4)
    void check_for_init(Stmt *init);
    void check_statement_expr(Stmt *stmt);
    const SemType *check_expr_allowing(Expr *expr, const Expr *call);
    Expr *discarded_call(Expr *expr);
    const SemType *function_results();
    void check_results_return(Stmt *stmt, const SemType *results);
    void check_destructuring_declaration(Stmt *stmt);
    bool check_destructuring_assignment(Stmt *stmt);
    static void check_destructured_count(const Expr *call, const SemType *results, size_t count);
    const SemType *multi_value_result(const Expr *call, const SemType *result);
    static Ident callee_ident(const Expr *call);

    // members, after _module:
    /** The function whose body is being checked; it decides what `return` means (spec 6.2). */
    const Decl *_function = nullptr;

    /** The one call the statement being checked may hold with several values (spec 6.4), or null. */
    const Expr *_multi_value_call = nullptr;
```

`src/sema/check_results.cpp` (new). The anonymous namespace holds `strip_parens(Expr *)`, which loops through `ExprKind::Paren`, and `call_description(const Ident &callee)`, which gives `'name()'`, or `the call` for an empty name. The simple members:

- `check_for_init(init)`: for an `Expr` statement, `check_expr(init->expr)` then `warn_if_discarded(init->expr)`, so no call is allowed; anything else goes to `check_stmt(init)`.
- `check_expr_allowing(expr, call)`: set `_multi_value_call = call`, `check_expr(expr)`, reset to null, return the type.
- `discarded_call(expr)`: strip parentheses; if the result is a `Cast` with `is_void(lower_type(expr->type))`, strip the cast and its operand's parentheses; return the expression if it is a `Call`, else null.
- `function_results()`: null if `_function` is null; else `decl_type(_function)`'s `base` if that type is a `Function` whose base is `Results`, else null.
- `check_destructuring_declaration(stmt)`: strip parentheses from `stmt->expr`; check `stmt->expr` with `check_expr_allowing`, allowing the stripped node if it is a `Call`; report the "needs a call to a function with a return type list" error at `stmt->expr->loc` unless it is a `Call` of type `Results`; then `check_destructured_count(call, type, stmt->elements.size())`.
- `check_destructured_count(call, results, count)`: if the counts differ, report at `callee_ident(call).loc`.
- `callee_ident(call)`: strip parentheses from `call->lhs`; return the member `Ident` for `Member`, `Ident{name.spelling(), loc}` for `Name`, else `Ident{"", call->loc}`.

The checker's messages are templates; `<call>` is `call_description(callee_ident(call))`, `<f>` is `_function->name.name`, and `N`, `M` are counts:

| Reported by | Message |
|---|---|
| `check_destructuring_declaration` | `a destructuring declaration needs a call to a function with a return type list (spec 6.3)` |
| `check_destructured_count` | `<call> returns N values, but M are destructured (spec 6.3)` |
| `check_results_return`, count | `'<f>' returns N values, but this return gives M (spec 6.2)` |
| `check_results_return`, forwarding | `'<f>' returns '<describe_type(results)>', but <call> returns '<describe_type(type)>' (spec 6.2)` |
| `multi_value_result` | `<call> returns N values, so it can only be destructured, returned by a function with the same return types, or called as a statement (spec 6.4)` |

The members with real logic:

```cpp
/** Check a statement's own expression, allowing the one multi-value call the statement may hold (spec 6.4). */
void Checker::check_statement_expr(Stmt *stmt) {
    const SemType *results = function_results();

    if (stmt->kind == StmtKind::Return && results != nullptr) {
        check_results_return(stmt, results);

        return;
    }

    if (stmt->kind == StmtKind::Destructure) {
        check_destructuring_declaration(stmt);

        return;
    }

    if (stmt->kind == StmtKind::Expr && check_destructuring_assignment(stmt)) {
        return;
    }

    check_expr_allowing(stmt->expr, stmt->kind == StmtKind::Expr ? discarded_call(stmt->expr) : nullptr);
}

/** Check `return a, b;` or `return g();` in a function with a return type list (spec 6.2). */
void Checker::check_results_return(Stmt *stmt, const SemType *results) {
    stmt->results_function = _function;
    Expr *call = stmt->expr != nullptr ? strip_parens(stmt->expr) : nullptr;

    if (call != nullptr && call->kind == ExprKind::Call) {
        const SemType *type = check_expr_allowing(stmt->expr, call);

        if (type->kind == SemKind::Results) {
            if (!results_match(results, type)) {
                // report the "returns '(…)', but 'g()' returns '(…)'" error at callee_ident(call).loc
            }

            return;
        }
    }

    std::vector<Expr *> values = stmt->expr != nullptr ? comma_operands(stmt->expr) : std::vector<Expr *>{};

    // Each value on its own: checking the Comma node would warn that its left operand is unused.
    for (Expr *value : values) {
        check_expr(value);
    }

    if (values.size() != results->results.size()) {
        // report the "returns N values, but this return gives M" error at stmt->loc
    }
}

/**
 * Check `a, b = f();` as a destructuring assignment if `f()` returns several values (spec 6.3), marking the statement.
 *
 * @returns false if the statement is not one; it is then checked as plain C.
 */
bool Checker::check_destructuring_assignment(Stmt *stmt) {
    std::vector<Expr *> targets = comma_operands(stmt->expr);
    Expr *assign = targets.back();

    if (targets.size() < 2 || assign->kind != ExprKind::Assign || assign->op != "=") {
        return false;
    }

    Expr *call = strip_parens(assign->rhs);

    if (call->kind != ExprKind::Call || check_expr_allowing(assign->rhs, call)->kind != SemKind::Results) {
        return false;
    }

    targets.back() = assign->lhs;

    for (Expr *target : targets) {
        if (!is_discard(target)) {
            check_expr(target);
        }
    }

    check_destructured_count(call, assign->rhs->sem, targets.size());
    stmt->destructures = true;

    return true;
}

/** `result`, or unknown after an error when `call` returns several values where that is not allowed (spec 6.4). */
const SemType *Checker::multi_value_result(const Expr *call, const SemType *result) {
    if (result->kind != SemKind::Results || call == _multi_value_call) {
        return result;
    }

    // report the "returns N values, so it can only be destructured, …" error at callee_ident(call).loc

    return _types.unknown();
}
```

`src/sema/check.cpp`:

- `check_definitions` sets `_function = decl;` before `check_stmt(decl->body);` and `_function = nullptr;` after.
- `check_stmt` replaces `check_stmt(stmt->init);` with `check_for_init(stmt->init);` and `check_expr(stmt->expr);` with `check_statement_expr(stmt);`. After the `warn_if_discarded` block it calls `check_group(element)` for each non-null entry of `stmt->elements`.
- `warn_unused_result` uses `callee_ident` in place of its inline callee loop, with the same output, and skips misplaced calls:

  ```cpp
      const SemType *type = decl_type(function->decl);
      bool returns_value = type->kind == SemKind::Function && !is_void(type->base);

      // A multi-value call outside the positions spec 6.4 allows was already reported as an error.
      bool misplaced = returns_value && type->base->kind == SemKind::Results && call->sem->kind != SemKind::Results;

      if (!returns_value || misplaced || is_discardable(*function)) {
          return;
      }

      Ident callee = callee_ident(call);
      warning(callee.loc, "result of '" + callee.name + "()' is unused; cast it to (void) to discard it (spec 6)");
  ```

`src/sema/check_expr.cpp`, `compute_type`: `case ExprKind::Call: return multi_value_result(expr, call_type(expr));`.

`src/sema/check_type.cpp`: `lower_type` sends `TypeKind::Results` to `lower_base`, which lowers each element with `lower_type` and returns `_types.results(elements)`.

`src/sema/types.cpp`:

- `TypeTable::results` builds a `Results` `SemType` and stores it with `make`, as `TypeTable::function` does ([src/sema/types.cpp:331](src/sema/types.cpp#L331)).
- `results_types_match(a, b, placeholder, target)` in the anonymous namespace, forward-declared next to `function_types_match`: false if the sizes differ, else each pair through `trait_types_match(…, true)`. `trait_types_match` gets `case SemKind::Results: return results_types_match(a, b, placeholder, target);`.
- `describe_results` next to `describe_function` gives `(` + the elements' `describe_type` joined by `, ` + `)`; `describe_type` gets `case SemKind::Results: return describe_results(type);`.
- `same_type`: add `case SemKind::Results:` to the `case SemKind::Unknown: return false;` group, with the comment `// Return type lists are compared with results_match.`
- `results_match(a, b)` returns `trait_types_match(a, b, nullptr, nullptr, true)`.

### Emitter

`src/backend/c_printer.cpp`:

- `results_struct_type(function)`: `"struct " + function.emitted_name() + "__ret"`.
- `results_struct_definition(function)`: empty unless `function.group->base` is `Results`; else `results_struct_type(function) + " {"`, then `" " + type_text(element, "_<i>") + ";"` per element, then `" };"`.
- `function_base_text(function)`: for a `Results` base, `qualifiers_text(base->quals) + results_struct_type(function)`; else `base_type_text(base, 0)`.
- `base_type_text` and `declarator_text` add `case TypeKind::Results:` to their `break` groups; `function_base_text` is the only printer of a list.

`src/backend/c_statements.cpp`, anonymous namespace: a constant `RESULTS_TEMPORARY = "cove_r__"` (doc comment: generated names end in exactly two underscores after a letter or digit, spec 7.4); `value_temporary(i)` giving `cove_v<i>__`; `declaration_temporary(stmt)` giving `cove_r<line>_<col>__` from `stmt->loc`. Then three text functions, each producing one line as in the lowering table under _Architecture Decisions_:

```cpp
/** `{ auto … ; return (struct f__ret){ … }; }` for a `return` in a function with a return type list (spec 7.4). */
std::string results_return_text(const Stmt *stmt) {
    std::string out = "{ ";
    std::string fields;

    if (stmt->expr->kind == ExprKind::Comma) {
        std::vector<Expr *> values = comma_operands(stmt->expr);

        for (size_t i = 0; i < values.size(); i++) {
            out += "auto " + value_temporary(i) + " = " + expr_text(values[i]) + "; ";
            fields += (i > 0 ? ", " : "") + value_temporary(i);
        }
    } else {
        out += std::string("auto ") + RESULTS_TEMPORARY + " = " + expr_text(stmt->expr) + "; ";
        size_t count = stmt->results_function->group->base->results.size();

        for (size_t i = 0; i < count; i++) {
            fields += (i > 0 ? ", " : "") + std::string(RESULTS_TEMPORARY) + "._" + std::to_string(i);
        }
    }

    return out + "return (" + results_struct_type(*stmt->results_function) + "){ " + fields + " }; }";
}
```

- `destructuring_declaration_text(stmt)`: `"auto " + temporary + " = " + expr_text(stmt->expr) + ";"`, then for each non-null element `i`, `" " + type_text(decl->type, decl->emitted_name()) + " = " + temporary + "._<i>;"` with `decl = element->decls.front()`.
- `destructuring_assignment_text(stmt)`: split `stmt->expr` with `comma_operands`, take the call from the last operand's `rhs` and replace that operand with its `lhs`; build `" " + expr_text(target) + " = cove_r__._<i>;"` for each target that is not `is_discard`. If none was built, return `"(void)" + expr_text(call) + ";"`; else `"{ auto cove_r__ = " + expr_text(call) + ";" + assignments + " }"`.

In `emit_simple`: the `Expr` case writes `destructuring_assignment_text(stmt)` when `stmt->destructures`, else as before; the `Return` case writes `results_return_text(stmt)` when `stmt->results_function != nullptr`, else as before; the `Destructure` case writes `destructuring_declaration_text(stmt)`. Each is followed by `"\n"`. In `emit_labeled` the condition becomes `body == nullptr || body->kind == StmtKind::Decl || body->kind == StmtKind::Destructure`, since the lowering starts with a declaration. `emit_function_definition` prints `function_base_text(decl)` in place of `base_type_text(group.base, 0)`.

`src/backend/emit_c.cpp`: a helper `results_struct_line(const Symbol &sym)` returns `results_struct_definition(*primary_decl(sym))` plus `"\n"`, or empty. `prototype_text` prints `function_base_text(*decl)` in place of `base_type_text(group.base, 0)`. `emit_module_header` writes `results_struct_line(*sym)` before `prototype_text(*sym)`, and `emit_static_forward_declarations` writes it before `"static " + prototype_text(*sym)`.

---

## Ordered Implementation Steps

1. **Add the tests** (they fail until the feature exists). Files are listed under _Expected Behaviour_; each `expect` file holds one line. Check: `make test` reports the new tests as `FAIL` and nothing else fails.

2. **AST** (`src/parse/ast.h`, `src/parse/ast.cpp`): add `TypeKind::Results`, `Type::results`, `StmtKind::Destructure`, `Stmt::elements`, `Stmt::destructures`, `Stmt::results_function`, and the free functions `comma_operands` and `is_discard`, as in _Public API_. Extend the `Stmt` doc comment: "`expr` is … the call of Destructure". `is_derived` stays unchanged (`Results` is a base kind). Implement:

   ```cpp
   std::vector<Expr *> comma_operands(Expr *expr) {
       if (expr->kind != ExprKind::Comma) {
           return {expr};
       }

       std::vector<Expr *> operands = comma_operands(expr->lhs);
       operands.push_back(expr->rhs);

       return operands;
   }

   bool is_discard(const Expr *expr) {
       return expr->kind == ExprKind::Name && !expr->name.is_qualified() && expr->name.spelling() == "_";
   }
   ```

   Check: `make` reports every switch that misses the new enumerators. Add `case TypeKind::Results:` to the base-kind groups that do nothing in `src/sema/resolve.cpp` (`resolve_base`, for now), `src/sema/check.cpp` (`check_base_exprs`, for now), `src/sema/check_type.cpp` (`lower_type`, `lower_base`, for now), `src/backend/c_printer.cpp` (`base_type_text`, `declarator_text`) and `src/backend/emit_c.cpp` (`collect_type_deps`: lists never appear in a type group, so `break`). Add `case StmtKind::Destructure:` to the no-op group of `emit_simple` and to the `emit_simple` group of `emit_statement` in `src/backend/c_statements.cpp`. Steps 5, 6 and 9 replace the placeholders.

3. **Return type lists in the parser** (`src/parse/parser_internal.h`, `src/parse/parse_decl.cpp`, `src/parse/parse_expr.cpp`): add `allows_return_list`, the `parse_decl_specifiers` branch, `parse_return_list`, `check_return_list_declaration` and its call in `parse_declaration`, and the `parse_cast` check, as in _Internal Structure_. Check: the `return_list_*` error tests pass.

4. **Destructuring in the parser** (`src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_decl.cpp`, `src/parse/parse_stmt.cpp`): give `at_declaration_start` the `ahead` parameter; change `parse_one_declarator` and `parse_block_item`; add the six destructuring functions in `parse_stmt.cpp`. Check: the `destructure_storage`, `destructure_attribute`, `destructure_initializer`, `destructure_no_call`, `destructure_brace_list` and `destructure_bad_element` tests pass; all `declaration_list_*` tests still pass.

5. **Resolver** (`src/sema/resolve.cpp`): in `resolve_base`, `case TypeKind::Results:` resolves each element with `resolve_type(element)`. In `resolve_stmt`, directly after `resolve_expr(stmt->inc);` (line 682):

   ```cpp
           // A destructuring declaration's call runs before its names exist (spec 6.3), so it is resolved first.
           for (DeclGroup *element : stmt->elements) {
               if (element != nullptr) {
                   resolve_group(element, true);
               }
           }
   ```

6. **Semantic types** (`src/sema/types.h`, `src/sema/types.cpp`, `src/sema/check_type.cpp`, `src/sema/check.cpp`): add `SemKind::Results`, `SemType::results`, `TypeTable::results`, `results_match`, the `trait_types_match`, `describe_type` and `same_type` cases, and the `lower_base` case. In `check_base_exprs`, `case TypeKind::Results:` checks each element with `check_type_exprs(element)`. Check: `errors/trait_return_list` passes.

7. **Checker** (`src/sema/check_internal.h`, new `src/sema/check_results.cpp`, `src/sema/check.cpp`, `src/sema/check_expr.cpp`): add the members and functions from _Internal Structure_, change `check_definitions`, `check_stmt`, `warn_unused_result` and `compute_type`. Check: every `errors/destructure_*` and `errors/return_values_*` test and both new diagnostics tests pass; `diagnostics/must_use` and `diagnostics/must_use_methods` still pass (the `callee_ident` refactor keeps their output).

8. **Emitter declarations** (`src/backend/c_printer.h`, `src/backend/c_printer.cpp`, `src/backend/emit_c.cpp`): add `results_struct_type`, `results_struct_definition`, `function_base_text` and `results_struct_line`; use them in `prototype_text`, `emit_module_header`, `emit_static_forward_declarations` and `emit_function_definition`.

9. **Emitter statements** (`src/backend/c_statements.cpp`): add the constants and text functions, and change `emit_simple`, `emit_labeled` and `emit_function_definition`. Check: the three new run tests pass and `make test` is fully green.

10. **Spec** (`docs/spec.md`): apply the edits in _Documentation Impact_. Check: `grep -n "spec 6\.[2-4]" src -r` lists only messages whose sections now exist (6.2, 6.3, 6.4).

11. **Tour** (`docs/tour.md`): apply the edits in _Documentation Impact_. Check: the tour example is byte-identical to `tests/run/multiple_returns/main.cove` apart from the leading comment line.

12. **CLAUDE.md and README.md**: apply the edits in _Documentation Impact_.

13. **Final check:** `make && make test` (clang-tidy is part of `make`), then `make PROFILE=release`. Run the manual checks under _Verification_.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `src/sema/check_results.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/multiple_returns/main.cove`, `expected.txt` |
| Create | `tests/run/multiple_returns_forms/main.cove`, `lib.cove`, `expected.txt` |
| Create | `tests/run/multiple_returns_methods/main.cove`, `expected.txt` |
| Create | `tests/errors/<name>/main.cove`, `expect` for the 17 error tests listed under _Expected Behaviour_ |
| Create | `tests/diagnostics/multiple_returns_positions/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/multiple_returns_must_use/main.cove`, `expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |

---

## Expected Behaviour

All cases below are automated tests except the generated-C checks under _Verification_.

### Run tests

`tests/run/multiple_returns/main.cove` (the tour example; every line of the tour block, plus this first line):

```
// Multiple return values, from the tour (spec 6.2, 6.3).
import c "stdio.h";

struct Error { int code; }

(int, Error) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, (Error){ 1 };
    }

    return c - '0', (Error){ 0 };
}

int main() {
    int n, Error err = parse_digit('7');     // declares n and err
    printf("%d %d\n", n, err.code);

    n, err = parse_digit('x');               // assigns both
    printf("%d %d\n", n, err.code);

    _, Error last = parse_digit('3');        // _ skips a value
    printf("%d\n", last.code);
    return 0;
}
```

`expected.txt`:

```
7 0
0 1
0
```

`tests/run/multiple_returns_forms/lib.cove`:

```
// An exported function with a return type list: its results struct goes in lib.h (spec 7.4).
(int, const char *) lookup(int key) {
    if (key == 1)
        return 10, "one";                    // a braceless if: the lowered return is one block

    return -1, "none";
}
```

`tests/run/multiple_returns_forms/main.cove`:

```
// Every form of multiple return values, with an imported and a static function (spec 6.2-6.4, 7.4).
import lib;
import c "stdio.h";

struct Point { int x; int y; }

static int counter = 0;

static int next(void) { return ++counter; }

// A static function: its results struct goes before its forward declaration in main.c.
static (int, int) ordered(void) { return next(), next(); }

(Point, int *) locate(int *slot) { return (Point){ 3, 4 }, slot; }

(int, const char *) forward(int key) { return lib::lookup(key); }

int main() {
    int a, int b = ordered();                // values are evaluated left to right
    printf("%d %d\n", a, b);

    int value = 7;
    Point p, int *q = locate(&value);
    printf("%d %d %d\n", p.x, p.y, *q);

    int n, const char *name = forward(1);
    printf("%d %s\n", n, name);

    n, name = lib::lookup(2);                // destructuring assignment
    printf("%d %s\n", n, name);

    _, name = lib::lookup(1);                // a discarded first target
    printf("%s\n", name);

    int m, _ = ordered();                    // a discarded element
    printf("%d\n", m);

    int arr[2];
    arr[0], arr[1] = ordered();              // any assignable targets
    printf("%d %d\n", arr[0], arr[1]);

    if (m > 0)
        a, b = ordered();                    // a braceless if body
    printf("%d %d\n", a, b);

    (void)ordered();                         // explicit discard
    int c, int d = ordered();                // a second destructuring declaration in this block
    printf("%d %d\n", c, d);

    int k, typeof(k) l = ordered();          // an earlier name is in scope for a later element's type
    printf("%d %d\n", k, l);
    return 0;
}
```

`expected.txt`:

```
1 2
3 4 7
10 one
-1 none
one
3
5 6
7 8
11 12
13 14
```

`tests/run/multiple_returns_methods/main.cove`:

```
// Return type lists on methods, static impl functions and traits (spec 3.3, 3.4, 6.2).
import c "stdio.h";

struct Range { int lo; int hi; }

trait Split {
    (Self, Self) halves();
    static (Self, int) unit(int at);
}

impl Range {
    static (Range, bool) make(int lo, int hi) { return (Range){ lo, hi }, lo <= hi; }
    (int, int) bounds() { return self.lo, self.hi; }
}

impl Split for Range {
    (Range, Range) halves() {
        int mid = (self.lo + self.hi) / 2;
        return (Range){ self.lo, mid }, (Range){ mid, self.hi };
    }

    static (Range, int) unit(int at) { return (Range){ at, at + 1 }, 1; }
}

Range make_range(void) { return (Range){ 10, 20 }; }

int main() {
    Range r, bool ok = Range::make(0, 8);                  // T::f
    printf("%d %d %d\n", r.lo, r.hi, ok);

    int lo, int hi = r.bounds();                           // x.m()
    printf("%d %d\n", lo, hi);

    Range left, Range right = r.halves();                  // a trait method through '.'
    printf("%d-%d %d-%d\n", left.lo, left.hi, right.lo, right.hi);

    left, right = Split::halves(&right);                   // Tr::m(p); the call runs before any assignment
    printf("%d-%d %d-%d\n", left.lo, left.hi, right.lo, right.hi);

    Range u, int width = Range::Split::unit(5);            // T::Tr::f
    printf("%d-%d %d\n", u.lo, u.hi, width);

    lo, hi = make_range().bounds();                        // a receiver that is not an lvalue
    printf("%d %d\n", lo, hi);
    return 0;
}
```

`expected.txt`:

```
0 8 1
0 8
0-4 4-8
4-6 6-8
5-6 1
10 20
```

### Error tests

Each is `tests/errors/<name>/main.cove` with an `expect` file holding the message.

| Name | `main.cove` | `expect` |
|---|---|---|
| `return_list_one_type` | `(int) one(void) { return 1; }` then `int main() { return 0; }` | `a return type list needs at least two types; write a single return type without parentheses (spec 6.2)` |
| `return_list_typedef` | `typedef (int, int) Pair(void);` then `int main() { return 0; }` | `a function with a return type list cannot be declared with typedef (spec 6.2)` |
| `return_list_pointer` | `(int, int) (*pick)(void);` then `int main() { return 0; }` | `a return type list can only be the return type of a function, as in '(int, Error) parse(const char *s)'; pointers to such functions are not supported (spec 6.2)` |
| `return_list_block_scope` | A, with body line `(int, int) pair(void);` | `a return type list is only allowed on a function declared at file scope or in an impl or trait (spec 6.2)` |
| `destructure_storage` | B, with body line `static int a, int b = pair();` | `an element of a destructuring declaration is a type and a name only, without storage class, attributes or alignment (spec 6.3)` |
| `destructure_attribute` | B, with body line `int a, int b [[maybe_unused]] = pair();` | same as `destructure_storage` |
| `destructure_initializer` | B, with body line `int a = 1, int b = pair();` | `only the last element of a destructuring declaration is followed by '=' and the call (spec 6.3)` |
| `destructure_no_call` | A, with body line `int a, int b;` | `a destructuring declaration ends with '=' and a call, as in 'int n, Error e = parse(s);' (spec 6.3)` |
| `destructure_brace_list` | A, with body line `int a, int b = { 1, 2 };` | `the value of a destructuring declaration is a call, not a brace list (spec 6.3)` |
| `destructure_bad_element` | B, with body line `int a, _, 5 = pair();` | `expected a type and a name, or '_', in a destructuring declaration (spec 6.3)` |
| `destructure_single_value` | `int one(void) { return 1; }` then A, with body line `int a, int b = one();` | `a destructuring declaration needs a call to a function with a return type list (spec 6.3)` |
| `destructure_count` | B, with body line `int a, int b, int c = pair();` | `'pair()' returns 2 values, but 3 are destructured (spec 6.3)` |
| `destructure_assign_count` | B, with body lines `int a = 0;`, `int b = 0;`, `int c = 0;`, `a, b, c = pair();` | same as `destructure_count` |
| `return_values_count` | `(int, int) pair(void) { return 1; }` then `int main() { return 0; }` | `'pair' returns 2 values, but this return gives 1 (spec 6.2)` |
| `return_values_bare` | `(int, int) pair(void) { return; }` then `int main() { return 0; }` | `'pair' returns 2 values, but this return gives 0 (spec 6.2)` |
| `return_values_mismatch` | `(int, long) wide(void) { return 1, 2; }`, `(int, int) narrow(void) { return wide(); }`, `int main() { return 0; }` | `'narrow' returns '(int, int)', but 'wide()' returns '(int, long)' (spec 6.2)` |
| `trait_return_list` | `struct P { int x; }`, `trait Pair { (int, int) both(); }`, `impl Pair for P { (int, long) both() { return self.x, self.x; } }`, `int main() { return 0; }` | `'both' does not match trait 'Pair': the trait declares '(int, int) (Self *)', this impl defines '(int, long) (struct P *)' (spec 3.3)` |

A is a `main` function whose body is the given line followed by `return 0;`:

```
int main() {
    <body line>
    return 0;
}
```

B is `(int, int) pair(void) { return 1, 2; }` on line 1, followed by A.

### Diagnostics: positions

`tests/diagnostics/multiple_returns_positions/main.cove` (no `flags` file):

```
// A call that returns several values may only be destructured, returned or called as a statement (spec 6.4).
(int, int) pair(void) { return 1, 2; }

int take(int n) { return n; }

int single(void) {
    return pair();
}

int main() {
    int n = pair();
    n = pair();
    n = 1 + pair();
    n = take(pair());
    (int)pair();
    if (pair()) {
    }
    while (pair()) {
    }
    for (pair(); pair(); pair()) {
    }
    n ? pair() : pair();
    return n;
}
```

`expected.txt` (13 lines; `M` stands for `'pair()' returns 2 values, so it can only be destructured, returned by a function with the same return types, or called as a statement (spec 6.4)` — write it out in full on every line):

```
main.cove:7:12: error: M
main.cove:11:13: error: M
main.cove:12:9: error: M
main.cove:13:13: error: M
main.cove:14:14: error: M
main.cove:15:10: error: M
main.cove:16:9: error: M
main.cove:18:12: error: M
main.cove:20:10: error: M
main.cove:20:18: error: M
main.cove:20:26: error: M
main.cove:22:9: error: M
main.cove:22:18: error: M
```

No must-use warning appears for any of these calls: `warn_unused_result` skips a misplaced multi-value call.

### Diagnostics: must-use

`tests/diagnostics/multiple_returns_must_use/main.cove` (no `flags` file):

```
// Must-use covers the whole result of a multi-value call (spec 6.1, 6.4).
struct Box { int v; }

impl Box {
    (int, int) twice() { return self.v, self.v * 2; }
}

(int, int) pair(void) { return 1, 2; }
[[discardable]] (int, int) optional_pair(void) { return 3, 4; }

int main() {
    Box b = { 5 };
    int x = 0;
    pair();                      // warns
    (pair());                    // warns
    b.twice();                   // warns, at 'twice'
    (void)pair();                // explicit discard
    optional_pair();             // [[discardable]]
    _, _ = pair();               // every value discarded explicitly
    int n, _ = pair();           // used
    x, _ = b.twice();            // used
    return n + x;
}
```

`expected.txt`:

```
main.cove:14:5: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
main.cove:15:6: warning: result of 'pair()' is unused; cast it to (void) to discard it (spec 6)
main.cove:16:7: warning: result of 'twice()' is unused; cast it to (void) to discard it (spec 6)
```

`return 1, 2;` and `return self.v, self.v * 2;` produce no warning, because a multi-value `return` checks each value on its own, not the comma.

### Unchanged behaviour

- Every existing test passes unchanged, including all `declaration_list_*` tests and `diagnostics/declaration_list_location`.
- In a function without a return type list, `return a, b;` is the C comma operator.
- `a, b = f();` with an `f` that returns one value is the C comma expression.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build) and `make test`: all tests pass.
- `make PROFILE=release` builds.
- `grep -rn "TypeKind::Results" src | wc -l` shows at least the seven switch cases plus the parser, `function_base_text` and `results_struct_definition` uses.
- Manual, generated C: run `build/debug_checked/cove emit tests/run/multiple_returns_forms/main.cove -d <scratch dir>` and check:
  - `lib.h` holds `struct lib__lookup__ret { int _0; const char * _1; };` on the line before `struct lib__lookup__ret lib__lookup(int key);`. The exact spacing of `const char * _1` follows `type_text` and may differ.
  - `main.c` holds `struct main__ordered__ret { int _0; int _1; };` before `static struct main__ordered__ret main__ordered(void);`.
  - `main__forward` contains `{ auto cove_r__ = lib__lookup(key); return (struct main__forward__ret){ cove_r__._0, cove_r__._1 }; }`.
  - The two declarations `int a, int b = ordered();` and `int c, int d = ordered();` use different temporaries, `cove_r19_5__` and `cove_r47_5__` (their line and column).
- Manual: `cove run tests/run/multiple_returns_forms/main.cove --cflag -Wall --cflag -Wextra` compiles without C compiler warnings.

---

## Documentation Impact

### `docs/spec.md`

1. Section 1, first sentence: "Cove is C23 plus six additions: file-level modules, impl blocks and traits that attach functions to struct types, automatic pointer dereferencing on member access, struct composition with member promotion, must-use return values by default, and multiple return values."

2. Section 6: rename `## 6. Must-use return values` to `## 6. Return values`, and insert `### 6.1 Must-use results` directly below it, before the existing text, which stays unchanged. In the 7.1 table, change `(section 6)` to `(6.1)`.

3. After the last bullet of 6.1, add:

   ````markdown
   ### 6.2 Multiple return values

   A function may return several values. Its return type is a list of two or more types in parentheses:

   ```
   struct Error { int code; }

   (int, Error) parse(const char *s) {
       if (s[0] < '0' || s[0] > '9') {
           return 0, (Error){ 1 };
       }

       return s[0] - '0', (Error){ 0 };
   }
   ```

   - A return type list is allowed on a function declared or defined at file scope, and on a function in an impl or trait, method or static. Specifiers such as `static` and `[[discardable]]` go before the list: `static (int, Error) parse(const char *s);`.
   - Inside such a function, `return a, b;` returns one value per type, in order: the comma separates values instead of being the comma operator. The values are evaluated left to right. To use the comma operator in a value, parenthesize it: `return (log(), n), err;`.
   - `return g();` returns the values of a call whose function has the same return types. Types match as trait signatures match their results (3.3): top-level qualifiers are ignored. Any other `return` in such a function is an error, `return;` included.
   - A block-scope declaration of such a function, a declarator for a pointer to one, and a typedef of one are errors (section 8).
   - The element types follow C's rules for struct members. Cove adds none, and the C compiler reports a type that cannot be a member.
   - Trait conformance compares return type lists element by element (3.3).
   - Each such function returns a struct of its own (7.4), so two functions with the same list of types return different C types. Cove has no tuple type, so the difference cannot be observed in Cove. C callers see the struct.

   ### 6.3 Destructuring

   A destructuring declaration or a destructuring assignment takes the values of a call apart. `_` discards a value.

   ```
   int n, Error err = parse("7");     // declares n and err
   n, err = parse("x");               // assigns both
   _, Error last = parse("3");        // declares only last
   int count, _ = parse("4");
   ```

   - A destructuring declaration is a statement at block scope. Each element is a type and a name, or `_`. Elements take no storage class, attributes, alignment or initializer. The one `=` follows the last element and is followed by the call.
   - The call is evaluated first. Then each element is declared in order and initialized from its value, as if by its own declaration. A name is in scope from its element on, so a later element's type may use it: `int n, typeof(n) m = f();`. Names in the call refer to what was in scope before the statement.
   - A destructuring assignment `a, b = f();` is an expression statement whose right operand is a call that returns several values. Each target is an expression C can assign to, or `_`. The call is evaluated first, then each target is assigned its value, left to right. When `f()` returns one value, `a, b = f();` keeps its C meaning.
   - The number of elements or targets must equal the number of values.
   - In both forms `_` always discards, even where a variable named `_` is in scope. Elsewhere `_` is an ordinary identifier.
   - Neither form is allowed at file scope or in a clause of a `for`.

   ### 6.4 Where a multi-value call may appear

   A call of a function with a return type list may only be:

   - the call of a destructuring declaration or assignment (6.3),
   - the value of `return` in a function with the same return types (6.2),
   - an expression statement, `f();`, which warns that the result is unused (6.1),
   - an expression statement cast to `void`, `(void)f();`.

   Parentheses around the call make no difference. Anywhere else it is an error: in an initializer, an operand, an argument, a condition, any clause of a `for`, or a branch of `?:`. The same holds for method calls `x.m()` and the qualified forms `T::f()`, `T::Tr::f()` and `Tr::m(p)`. A destructuring uses the values, even when some are `_`, so it never warns.
   ````

4. Section 7.3, after the bullet about the `for` loop, add: "At block scope, a `,` followed by another type and name, or by `_`, starts a destructuring declaration instead (6.3)."

5. Section 7.4, after the bullet about promoted members, add:

   ````markdown
   - A function with a return type list returns a struct of its own, named after its symbol: `(int, Error) parse(…)` in module `num` returns `struct num__parse__ret { int _0; struct num__Error _1; }`. The struct is defined just before the function's prototype, in the module's header, or in its `.c` file for a `static` function. Returns and destructuring lower to plain statements whose temporaries use C23 `auto`, so the values are evaluated left to right. In a function `f` of module `num`:

     ```
     return n, err;              { auto cove_v0__ = n; auto cove_v1__ = err; return (struct num__f__ret){ cove_v0__, cove_v1__ }; }
     return parse(s);            { auto cove_r__ = num__parse(s); return (struct num__f__ret){ cove_r__._0, cove_r__._1 }; }
     int n, Error e = parse(s);  auto cove_r12_5__ = num__parse(s); int n = cove_r12_5__._0; struct num__Error e = cove_r12_5__._1;
     n, _ = parse(s);            { auto cove_r__ = num__parse(s); n = cove_r__._0; }
     ```

     A generated name ends in exactly two underscores after a letter or digit, which neither a Cove identifier nor a mangled symbol can (3.6). A destructuring declaration's temporary carries its line and column, so two in one block differ. The generated C needs a compiler with C23 `auto`, such as gcc 13 or clang 18.
   ````

6. Section 8, append to the checklist:

   ```markdown
   - [ ] **Pointers to multi-value functions:** declarators and typedefs for pointers to functions with a return type list (6.2), such as `(int, Error) (*fp)(const char *)`. A pointer obtained without a declarator, `auto fp = parse;`, already works, and calls through it follow 6.4.
   - [ ] **Block-scope declarations of multi-value functions:** `(int, Error) parse(const char *s);` inside a function body. At block scope `(int, …` starts a cast, so telling the two apart needs more lookahead.
   ```

### `docs/tour.md`

1. Line 7: change "must-use warnings (section 6)" to "must-use warnings and multiple return values (section 6)".
2. Rename `## 6. Return values must be used` to `## 6. Return values`. At the end of the section, after the paragraph that ends "Build with `-Werror` to make the warning an error.", add:

   ````markdown
   ### Returning several values

   A function can return several values instead of filling in an out-parameter. List the types in parentheses, and separate the values with commas in `return`:

   ```
   import c "stdio.h";

   struct Error { int code; }

   (int, Error) parse_digit(char c) {
       if (c < '0' || c > '9') {
           return 0, (Error){ 1 };
       }

       return c - '0', (Error){ 0 };
   }

   int main() {
       int n, Error err = parse_digit('7');     // declares n and err
       printf("%d %d\n", n, err.code);

       n, err = parse_digit('x');               // assigns both
       printf("%d %d\n", n, err.code);

       _, Error last = parse_digit('3');        // _ skips a value
       printf("%d\n", last.code);
       return 0;
   }
   ```

   This prints `7 0`, `0 1` and `0`. Each element of the declaration is a type and a name, like a declaration of its own. Under the hood each such function returns a small struct, so there is no allocation. A call that returns several values must be taken apart like this, returned with `return parse_digit(c);` from a function with the same types, or called as a statement, where ignoring it warns as usual.
   ````

3. Cheat sheet: add the row `| int parse(const char *s, Error *err) | (int, Error) parse(const char *s) |` after the `__attribute__((warn_unused_result))` row, with each cell in backticks like its neighbours.

### `CLAUDE.md`

1. First paragraph: "…struct composition with member promotion, must-use return values, and multiple return values."
2. Architecture item 2: replace "A declaration has at most one declarator: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3)." with "A declaration has at most one declarator: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3), except at block scope before another element, where `Parser::parse_block_item` finishes a destructuring declaration, `StmtKind::Destructure` (`Stmt::elements`, null for `_`; `Stmt::expr` is the call; spec 6.3). A return type list `(T1, T2) f(…)` is the base type `TypeKind::Results` (`Type::results`), parsed only at file scope and in impls and traits (spec 6.2)."
3. Architecture item 4, append: "A call of a function with a return type list has type `SemKind::Results`. `src/sema/check_results.cpp` allows one only where spec 6.4 does (`Checker::_multi_value_call`), checks each `return` against the enclosing function (`Checker::_function`), and records `Stmt::results_function` on such a `return` and `Stmt::destructures` on `a, b = f();`."
4. Architecture item 5, append: "A function with a return type list returns `struct <C name>__ret` with fields `_0`, `_1`, …, defined just before its prototype in the module header, or before the forward declaration of a `static` function. Returns and destructuring lower to statements with C23 `auto` temporaries (spec 7.4)."
5. Known gaps paragraph, append: "The results struct tag `<C name>__ret` is not part of the whole-program collision check (spec 3.6), so a clash with a mangled struct tag is reported by the C compiler. The lowering of multiple return values needs a C compiler with C23 `auto` (gcc 13, clang 18)."
6. Decisions: in the one-declarator bullet, replace "The `,` after a declarator is kept free for destructuring multiple return values (`int n, Error e = f();`), planned separately." with "At block scope, a `,` before another type and name, or `_`, starts a destructuring declaration (`int n, Error e = f();`, spec 6.3)." Add a bullet after it: "Multiple return values (spec 6.2–6.4): each function with a return type list returns its own struct `<C name>__ret`; there is no shared struct per list of types and no first-class tuple. Return type lists only on functions at file scope and in impls and traits, with no pointer declarators, typedefs or block-scope declarations for them (spec 8). A destructuring element is a type and a name, or `_`, nothing more; the call runs first, then the names come into scope one by one. A multi-value call is allowed only as a destructuring source, in `return g();`, or as a statement (`f();`, `(void)f();`)."

### `README.md`

1. First line: "A C dialect: C23 with modules, methods and traits, auto-deref on `.`, struct composition, must-use return values and multiple return values."
2. Status line: "`cove` compiles modules, impl blocks, traits, struct composition, multiple return values and the C23 core to C, …".

`NOTES.md` is not edited.

---

## Potential Challenges

- **`comma_type` warns on its left operand.** A multi-value `return` must never call `check_expr` on its top-level `Comma` node, or `return next(), next();` warns about `next()`. `check_results_return` checks each operand instead.
- **A misplaced call must not leak `Results`.** `multi_value_result` returns unknown after reporting, so later code never sees `Results` outside an allowed node and no second error cascades from it.
- **`_multi_value_call` must not outlive its statement.** Only `check_expr_allowing` sets it, and it resets it before returning.
- **Parser scope and resolver scope differ slightly.** The parser declares each element's name as it parses it, before the call. The resolver resolves the call first. The two disagree only when an element's name shadows a type name the call uses, as in `int T, int U = f((T)1);` with a typedef `T`; this is not handled.
- **Exhaustive switches.** `-Wswitch` and clang-tidy fail the build on a missed enumerator. Step 2 lists every switch to extend.
- **`emit_labeled`.** A label before a `Destructure` statement needs the same `;` as before a declaration, because the lowering starts with one.

---

## Critical Files

- [src/parse/parse_decl.cpp:373](src/parse/parse_decl.cpp#L373) — `parse_one_declarator`, the seam this plan extends, and `reject_declarator_list` next to it.
- [plans/implemented/no-declaration-lists.md](plans/implemented/no-declaration-lists.md) — why the seam exists and the error tests that must keep passing.
- [src/parse/parse_stmt.cpp:6](src/parse/parse_stmt.cpp#L6) — `parse_block_item`.
- [src/parse/parser.cpp:318](src/parse/parser.cpp#L318) — `at_declaration_start`.
- [src/parse/ast.h:398](src/parse/ast.h#L398) — `ReceiverKind` and `Expr::method`/`Expr::receiver`: the annotate-then-print precedent.
- [src/backend/c_printer.cpp:154](src/backend/c_printer.cpp#L154) — `receiver_text`'s `Temporary` case, the existing synthesized-C lowering.
- [src/sema/check.cpp:157](src/sema/check.cpp#L157) — `check_stmt`, `warn_if_discarded` and `warn_unused_result`.
- [src/sema/check_expr.cpp:351](src/sema/check_expr.cpp#L351) — `comma_type` (warns on its left operand) and `call_type`.
- [src/sema/check_impl.cpp:166](src/sema/check_impl.cpp#L166) — trait conformance through `matches_trait_type`.
- [src/sema/types.cpp:186](src/sema/types.cpp#L186) — `trait_types_match` and `function_types_match`.
- [src/backend/emit_c.cpp:374](src/backend/emit_c.cpp#L374) — `prototype_text`, `emit_module_header` and `emit_static_forward_declarations`.
- [src/backend/c_statements.cpp:115](src/backend/c_statements.cpp#L115) — `emit_simple`, `emit_labeled` and `emit_function_definition`.
- [src/sema/resolve.cpp:665](src/sema/resolve.cpp#L665) — `resolve_stmt`.

---

## Non-Goals

- **First-class tuples.** No tuple type, no tuple values, no shared struct per list of types; each function has its own struct.
- **Pointers to multi-value functions** through a declarator or typedef, and **block-scope declarations** of such functions (spec 8).
- **`auto` elements** (`auto n, auto e = f();`). `auto` is a storage class here and is rejected with the other specifiers.
- **Full declaration specifiers on elements**: storage classes, attributes, alignment and initializers are errors.
- **Destructuring at file scope or in a `for` clause.**
- **Adding `<C name>__ret` to the mangled-name collision check.** The C compiler reports such a clash.
- **Support for C compilers without C23 `auto`** in programs that use multiple return values. The prelude stays as it is.

---

## Notes

[^own-struct]: A struct per function needs no registry and no encoding of element types into a tag name, which is what a shared struct per distinct list of types requires. Sharing only matters when tuple values can flow between functions, and that is out of scope. The tag reuses the function's C name, which is already unique, and `__ret` cannot clash with another function's tag because Cove identifiers cannot contain `__`. It can clash with a mangled struct tag in a module named after the function (module `a::f` with `struct ret`, and function `f` in module `a`); that rare case is left to the C compiler. Field names `_0`, `_1` are positional, so the emitter needs no names from the source.

[^header-placement]: `cove_types.h` holds type definitions sorted by by-value dependency, and adding results structs there would mean ordering them too. Next to the prototype, every type the struct uses is already complete, because each module header includes `cove_types.h` first and the `.c` includes the module header first. Callers in other modules include the callee's header, so they see the struct as well. Return types in a prototype may be incomplete in C, but members may not; this placement makes the struct valid exactly where the prototype is.

[^base-type]: Making the list a base type means the declarator machinery, `Decl::is_function`, collection, resolution and the function's `SemType` all work unchanged: the list sits where `int` would. Contexts are limited to `TopLevel`, `Impl` and `Trait` so that a `(` in specifiers can only mean a list. In C, a declaration never starts with `(`, so this takes no valid C away. Parameters and struct members keep the generic "expected a type" error.

[^block-scope-ban]: At block scope, `(int, …` already parses as a cast. Distinguishing a declaration from a cast would need lookahead past the closing parenthesis. The `,` after a cast's type name is never valid C, so failing there in `parse_cast` is free and gives a precise message.

[^parser-seam]: `parse_one_declarator` returns `void` into `parse_declaration`, which returns a `DeclGroup`, and a destructuring declaration is a statement, not a group. Leaving the `,` in place hands the decision to the one caller that builds statements, without changing return types up the chain. The element test (`_` before `,` or `=`, or a declaration start) keeps every existing declaration-list mistake on the existing error: `int a, b;`, `int a = 1, b = 2;` and `int a, *p;` all have something other than a type after the `,`. Parsing each later element with `parse_declaration` reuses the full specifier and declarator parser, and the last element's `= call` lands in its initializer, so the call needs no separate parsing path. `at_declaration_start` already passes offsets to every helper it uses, so giving it an `ahead` parameter avoids saving and restoring `_pos`.

[^assign-checker]: Recognising `a, b = f();` in the parser would change the meaning of valid C, since the statement is the comma operator when `f()` returns one value. A parser-made node would then need a fallback to the comma expression. The checker knows the call's type, so it can decide without any fallback node: if the call is not multi-value, the statement is simply checked as C. The shape test and the emitter's lowering share `comma_operands` and `is_discard`, so both read the statement the same way.

[^results-kind]: The alternative was to give a multi-value call an unknown type and look the callee's declaration up wherever a position check is needed. Then every consumer of an expression's type would have to know about multi-value calls, and an unchecked consumer would silently accept `x + f()`. With a real kind, the single check at the call covers every position, and must-use, trait matching and diagnostics fall out of the existing switches. `SemKind::Function` is the precedent for a semantic type that holds a list of semantic types. The call's type is the list itself, not a struct type, because the struct is a lowering detail that Cove code cannot name.

[^lenient-match]: Forwarding uses the trait rules because element types from C headers lower to unknown. A strict `same_type` treats unknown as equal to nothing, which would reject `(size_t, int)` forwarded to `(size_t, int)`. CLAUDE.md already records that trait signatures match leniently where an unseen type is involved, so `return g();` follows the same rule.

[^positions-marker]: The allowed positions are all statement-level, and only one call per statement can be allowed. Marking that node before checking the statement turns the rule into one test at the call, instead of a test in every operator, argument and initializer path. Parentheses are stripped when choosing the node, matching spec 6's "parentheses make no difference". Only `Call` nodes are tested, so a `Paren` around an allowed call may carry the `Results` type without an error. The `for` initializer is an expression statement in the AST, so `check_stmt` routes it through `check_for_init` rather than through the statement path that would allow a call.

[^no-comma-check]: `comma_type` calls `warn_if_discarded` on its left operand ([src/sema/check_expr.cpp:351](src/sema/check_expr.cpp#L351)). In a multi-value `return` the left operand is a value, not a discarded expression. The same applies to the destructuring assignment, whose `Comma` and `Assign` nodes are never checked either; their `Expr::sem` stays null, which nothing after the checker reads.

[^annotation]: Rewriting the AST in the checker (turning an expression statement into a `Destructure`) would break the rule that the AST mirrors the source ([src/parse/ast.h:12](src/parse/ast.h#L12)). The `return` annotation points at the function's `Decl` because the emitter has no function context while printing statements, and threading one through `emit_statement` would touch every call. A `Decl` already carries the C name the struct is named after.

[^auto]: `auto` lets the emitter print temporaries without printing types: the call sites never need the callee's struct name, and calls through pointers work too. Printing each element type for the temporaries would need the callee's identity at every call site and a separate rule for calls through pointers. The cost is a compiler requirement: the prelude in `cove_types.h` keeps other generated C building with gcc 11 and clang 16 ([src/backend/emit_c.cpp:25](src/backend/emit_c.cpp#L25)), while C23 `auto` needs gcc 13 or clang 18. The toolchain here is gcc 13.3 and clang 18.1, and the lowering was checked to compile and run with both under `-std=c2x -Wall -Wextra`. Generated C did not use `auto` before this feature; only a user's own `auto` passed through. Temporaries for `return a, b;` are needed because the order of evaluation inside a C initializer list is unspecified (C23 6.7.10).

[^names]: The lexer rejects any Cove identifier containing `__` ([src/lex/lexer.cpp:298](src/lex/lexer.cpp#L298)). A mangled symbol joins identifiers with `__`, and an identifier may end in `_` but not `__`. So a mangled symbol ends either in a non-underscore, in one underscore, or in three or more (when its last part is `_`). It never ends in exactly two underscores after a letter or digit. Names starting with `__` were avoided because C reserves them; clang's `-Wreserved-identifier` would flag them.

[^scope]: The design lowers a destructuring declaration as a direct transcription: temporary first, then one declaration per element. Matching the resolver to that order means no reordering and no alias machinery. Each name enters scope exactly where its lowered declaration does. The resolver does this by resolving `Stmt::expr` before the elements in `resolve_stmt`, which already resolves `expr` before anything that follows it.

---

## Implementation Notes

- **`_` is an identifier token.** The plan tests `_` with `at("_", …)`, but `Token::is` only matches punctuators and keywords, so that test is never true. A small `Parser::at_discard(ahead)` (an identifier spelled `_`) replaces it in `at_destructuring_element`, `at_discard_before_declaration` and `parse_destructuring_element`.
- **clang-analyzer path in `receiver_text`.** The new entry point `function_base_text` let clang-tidy's analyzer follow a path to `receiver_text` with `ReceiverKind::Temporary` and a null `Expr::method`, and the build treats that as an error. The checker never records a receiver without its method, so `receiver_text` now returns early when `call->method` is null as well; output is unchanged.
- **An assignment as a destructuring target.** In `a = b, c = f();` the first target is `a = b`, which spec 6.3 does not allow, since C cannot assign to it. Printed bare, its lowering `a = b = t._0;` would compile and assign both `a` and `b`. The lowering parenthesizes such a target, `(a = b) = t._0;`, so the C compiler rejects it, as it rejects any other target C cannot assign to. The test harness does not run the C compiler on error tests, so this is checked by hand: `cove run` on such a program fails with "lvalue required as left operand of assignment".
- **Two Unchanged-behaviour cases are tested.** `tests/run/multiple_returns_comma` covers `return a, b;` in an ordinary function and `a, b = f();` with a single-value `f`. Both keep their C meaning. The plan lists these cases but names no test for them.
- **Fixes after the implementation's own audit** (recorded here because they change the plan's contract):
  - `auto (x) = 1;` is a parenthesized declarator with an inferred type, so `parse_decl_specifiers` takes the return-list branch only without `auto`. `tests/diagnostics/return_list_auto_paren` pins that it parses; file-scope `auto` declarations were never supported by the emitter, so it cannot be a run test.
  - `int a, T;` with a typedef `T` gets the spec 7.3 error again: `parse_one_declarator` does not start a destructuring element when `;` follows the type (`tests/errors/destructure_typedef_list`).
  - New errors the plan did not list: a block-scope `extern (int, int) f(void);` gets spec 6.2's placement error instead of "expected a type"; an element declaring a function (`int f(void), int b = pair();`) is rejected; and an array type written in a return type list is rejected, because a value cannot be copied out of an array field. This last one departs from the plan's "Cove adds no member rules"; spec 6.2 says so, and an array hidden behind a typedef still reaches the C compiler.
  - The pointer-declarator message reads "a pointer to the list or to such a function is not supported" instead of the plan's text, because `(int, int) *m()` is a function returning a pointer to the list, not a pointer to a function.
  - A misplaced multi-value call inside a destructuring value is reported once: `check_destructuring_declaration` skips its own error when `multi_value_result` reported one (`Checker::_misplaced_calls`), so a must-use warning under `-Werror` does not hide it (`tests/diagnostics/destructure_werror`).
- **`return a, b;` uses typed temporaries, not `auto`** (fixes an independent review's BLOCKING finding). The plan's `auto cove_vN__ = value;` gave each temporary the value's own type, so `return 1, 0;` in a function returning `(int, int *)` initialized an `int *` field from an `int` variable, a constraint violation of C23 6.5.16.1, and a bit-field value cannot initialize an `auto` object at all. Spec 6.2 requires each value to be converted to its element type as if by assignment, as `return` converts (C23 6.8.6.4), and only a temporary declared with the element type does that (C23 6.7.10). The temporaries are now `T_i cove_vN__ = value;`, printed with `type_text`; the call temporaries of forwarding and destructuring keep `auto`, since a struct value needs no conversion. Spec 7.4 states this argument, and `tests/run/multiple_returns_conversions` has one case per conversion 6.5.16.1 allows. The plan's `[^auto]` footnote, lines 100 and 108, and the 7.4 addendum text are superseded.
- **The run tests compile the generated C with `-pedantic-errors -Werror`.** gcc diagnosed the constraint violation above only as a warning, which the standard allows, so a test that printed the right output passed. `tests/run.sh` now fails a run test on any diagnostic from the C compiler.
- **Spec 6.3 contracts with dedicated code are tested:** `tests/run/multiple_returns_scope` covers names in the call referring to what was in scope before the statement, a later element's type using an earlier name, and `_` discarding while a variable named `_` is in scope.
