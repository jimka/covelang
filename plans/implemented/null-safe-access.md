# Null-Safe Access — Implementation Plan

## Overview

Add two operators that test pointers for null without repeating them. `a ?? b` gives the pointer `a` when it is not null, else `b`, and evaluates `a` once. `p?.m` is `.` (spec 4.1) that first tests, for null, every pointer level auto-deref goes through. A **chain** is the postfix expression from its first `?.` on: when a test fails, the rest of the chain is skipped. Chains compose with `??`: `cfg?.limits?.max ?? 64`.

The change touches the lexer ([src/lex/lexer.cpp](src/lex/lexer.cpp)), the AST ([src/parse/ast.h](src/parse/ast.h)), the expression and statement parsers ([src/parse/parse_expr.cpp](src/parse/parse_expr.cpp), [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp), [src/parse/parser.cpp](src/parse/parser.cpp)), the type checker ([src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check.cpp](src/sema/check.cpp)) and the C backend ([src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/c_statements.cpp](src/backend/c_statements.cpp)). Each tested value goes into a **temporary**, a local declared just before the enclosing statement. That is the only new machinery. The spec gets section 4.4, a 7.4 lowering bullet, a 6.1 must-use sentence and section 8 entries. The tour, rationale, from-c table, README, `CLAUDE.md` and `NOTES.md` follow.

**Budget: `src/` grows by at most 210 lines of code and 360 lines in total** (insertions minus deletions from `git diff --numstat main -- src`; code lines are lines that are neither blank nor comments, braces included). The estimate is about 200 code lines: lexer 5, AST 6, parser 44, checker 60, printer 70, statement emitter 15. Tests and docs are outside the budget.

**Start the branch from `main`.**

---

## Decisions Made by the User

These were decided on 2026-11-21 and are not open:

- `a ?? b` takes pointers only: `a` must be a pointer, tested against null, and is evaluated exactly once.
- `??` also supplies the value for a `?.` chain written directly before it whose value is not a pointer: `p?.count ?? 0`.
- `?.` works only on pointers. `?.` on a struct value is an error.
- `?.` tests every pointer level auto-deref goes through: `pp?.x` with `T **pp` tests `pp` and `*pp`. `.` never tests, so in `p?.a.b` a null member pointer `a` is not tested.
- What a chain gives: a pointer value, or null when the chain breaks; a `void` value only as a statement (`p?.close();`); any other value only with `?? default` or as `&chain` (`&p?.count` is `&t->count`, or null). `int n = p?.count;` is an error. Taking the address implicitly was rejected in favour of `&`. `&` on a bit-field or a call result is an error, as in C.
- Method calls through `?.` follow the same rules, and must-use applies as for `p.m()`.
- Chain extent follows C#: a failed test skips the rest of the chain, call arguments included; parentheses end the chain.
- Lexing follows C#: `?.` directly before a digit stays `?` then `.5`, so `c?.5:1` keeps its C meaning.
- `?.` may follow `->` (`a->b?.c`). `->` itself stays plain C.
- `??=` is deferred to spec section 8.
- The full documentation set is updated.
- Simplest design within a stated `src/` budget.

---

## Architecture Decisions

### Temporaries go before the enclosing statement, typed by `typeof_unqual`

Each tested value is stored in a temporary declared before the statement that holds the expression: `[[maybe_unused]] typeof_unqual(<value>) <name>;`. The expression then assigns and tests it in place, `((t = a) ? t : b)`, so evaluation stays where the user wrote it: `x && (f() ?? y)` still calls `f` only when `x` is true.[^c23-meaning] The precedent is the multiple-return lowering in [src/backend/c_statements.cpp:27](src/backend/c_statements.cpp#L27) (`RESULTS_TEMPORARY`, `value_temporary`, `declaration_temporary`): generated names ending in two underscores, and a destructuring declaration's temporary named after its line and column so two in one block differ. It diverges in one way: those temporaries belong to one statement kind, while these come from any expression, so the checker records them on the statement (next decision).[^why-not-expression]

### The checker records each statement's temporaries in `Stmt::temporaries`

`Checker::check_stmt` keeps the statement being checked in a new member `Checker::_statement`. When the checker types a `?.` member or a `??` that needs a temporary, it appends that `Expr` to `_statement->temporaries`. Operands are checked first, so inner expressions come first, and a temporary's `typeof` only names temporaries declared before it. The precedent for "the checker records, the backend prints" is `Stmt::results_function` and `Stmt::destructures` ([src/parse/ast.h:563](src/parse/ast.h#L563)).

A `for`'s first-clause declaration is checked as a statement of its own ([src/sema/check_results.cpp:19](src/sema/check_results.cpp#L19)), so its temporaries land on `stmt->init`. An expression first clause, the condition and the increment record on the `for` itself.

### Placement: braces around a statement, none before a declaration

The backend writes the temporaries on the statement's first line:

| Statement | Generated C |
| --- | --- |
| a declaration or destructuring declaration | `T t; int n = …;` — unbraced, so `n` stays in scope |
| any other statement | `{ T t; if (…) …\n}` |
| `for` with a declaration whose condition or increment needs temporaries | `{ <init temps> Node *n = head; T t; for (; …; …) …\n}` |

The `for` row exists because `typeof_unqual(n)` in a temporary of the condition must see `n`, which the first clause declares. Moving that declaration into the enclosing braces keeps the loop's meaning.[^c23-meaning] `emit_if`'s `else if` shortcut is skipped for an `else` branch with temporaries, so it goes through `emit_statement` and gets its braces.

### Both operators are rejected outside function bodies, by the parser

At file scope, in parameter lists and anywhere else outside a body there is no statement to hold a temporary. The parser rejects `??` and `?.` there: the pass-2 parser instance parses only bodies, so a member `Parser::_in_body`, set in `Parser::parse_function_body`, says where the cursor is.[^parser-not-checker] A `static` local's initializer and a `case` label are inside a body; the operators are not constant expressions there, and the C compiler reports it.

### The AST: `?.` is a flagged `Member`, a chain is a `Chain` node, `??` is `Coalesce`

- `?.` parses as `ExprKind::Member` with `op == "."` and a new `Expr::null_safe = true`. Every rule of `.` (auto-deref, promotion, method lookup, receivers) then applies unchanged, and only the new code reads the flag.
- The parser wraps the postfix expression that holds a `?.` in `ExprKind::Chain` (`lhs` is that expression, `loc` the first `?.`). A chain covers `.`, `?.`, `->`, calls and subscripts after the first `?.`.[^arrow-in-chain] Parentheses end it, since `parse_postfix_tail` runs once per primary, and `++` and `--` end it too.
- `a ?? b` is `ExprKind::Coalesce` with `lhs` and `rhs`.
- `Expr::any_chain_value`, set by the parser, marks an expression that stands where a chain may give a value that is not a pointer: the left operand of `??`, the operand of `&`, the operand of a cast written `(void)`, and a whole expression statement (including a `for`'s expression first clause). Only `Chain` reads it.[^discard-any]
- `Expr::tests_value`, set by the checker on `Coalesce`, says that `??` stores and tests its left value. It is false when the left operand is a chain whose value is not a pointer, since only the chain's tests decide then.

### Precedence of `??`: below `||`, above `?:`, right-associative

`Parser::parse_coalesce` sits between `parse_conditional` and `parse_binary`, as in C#.

| Source | Parses as |
| --- | --- |
| `a ?? b ?? c` | `a ?? (b ?? c)` |
| `a \|\| b ?? c` | `(a \|\| b) ?? c` — an error, `int` on the left |
| `p ?? q \|\| r` | `p ?? (q \|\| r)` |
| `c ? a ?? b : d` | `c ? (a ?? b) : d` |
| `a ?? b ? x : y` | `(a ?? b) ? x : y` |

### Types: `??` has `a ? a : b`'s type, through the existing `?:` rules

`Checker::conditional_type`'s body after checking the operands moves into `Checker::branches_type(a, b)`, which `coalesce_type` reuses. A chain's type is its value's type. The left operand of `??` must be a pointer (an array, function or `nullptr` is not), or a chain whose value is not `void`.

### Operands whose type Cove cannot see are accepted

Where the frontend cannot see an operand's type (spec 2.4, a function-like macro's result, say), `??` accepts it, and `?.` counts it as one pointer level. The C compiler checks the rest, as it does for `.` on such an operand. Under `??`, a chain whose value has an unknown type counts as not a pointer, so `??` does not test it.

### Must-use: `??`'s right operand and a chain's last call

`Checker::warn_if_discarded` looks through `Coalesce` to its right operand, like a branch of `?:`, and through `Chain` to its value, so `p?.size();` warns as `p.size();` does and `(void)p?.size();` does not.

---

## Public API

No exported C++ API changes outside the compiler's own modules. New AST members ([src/parse/ast.h](src/parse/ast.h)):

```cpp
enum class ExprKind : uint8_t {
    // … existing kinds …
    /** `a ?? b` (spec 4.4): `lhs` and `rhs`. */
    Coalesce,
    /** A chain, `p?.a.b` (spec 4.4): `lhs` is the postfix expression from the first `?.` on; `loc` is that `?.`. */
    Chain,
};

struct Expr {
    // … existing members …
    bool null_safe = false;        // Parser: for Member, written `?.`
    bool any_chain_value = false;  // Parser: a place where a chain's value need not be a pointer
    bool tests_value = false;      // Type checking: for Coalesce, the left value is stored and tested
};

struct Stmt {
    // … existing members …
    std::vector<const Expr *> temporaries;  // Type checking: the `?.` and `??` whose temporaries precede it
};
```

New backend export ([src/backend/c_printer.h](src/backend/c_printer.h)):

```cpp
/** The declarations of the temporaries `exprs` need (spec 7.4), each `[[maybe_unused]] typeof_unqual(<value>) <name>; `. */
std::string temporary_declarations(const std::vector<const Expr *> &exprs);
```

---

## Internal Structure

### Lexer

`"??"` and `"?."` join the two-character group of `PUNCTUATORS` ([src/lex/lexer.cpp:29](src/lex/lexer.cpp#L29)), before the one-character `"?"`. `Lexer::lex_punct` ([src/lex/lexer.cpp:284](src/lex/lexer.cpp#L284)) first handles the digit case:

```cpp
// `?.` before a digit is `?` and a number, so `c?.5:1` keeps its C meaning (spec 4.4).
if (rest.starts_with("?.") && is_digit(peek(2))) {
    advance();

    return make(TokenKind::Punct, begin, loc);
}
```

| Source | Tokens |
| --- | --- |
| `p?.next` | `p` `?.` `next` |
| `c?.5:1` | `c` `?` `.5` `:` `1` |
| `a??b` | `a` `??` `b` |
| `a ??= b` | `a` `??` `=` `b` — a parse error at `=`, since `??=` is not part of this plan |

### Parser

`parser_internal.h` gets, next to `RETURN_LIST_PLACEMENT`:

```cpp
/** The error for `??` or `?.` outside a function body, which has no statement to hold their temporaries (spec 4.4). */
inline constexpr std::string_view NULL_SAFE_PLACEMENT =
    "'??' and '?.' can only be used inside a function body, where their temporaries go (spec 4.4)";
```

and the member `bool _in_body = false;` ("True in the pass-2 parser, which parses only function bodies, where `??` and `?.` are allowed (spec 4.4)."), set to `true` at the top of `Parser::parse_function_body` ([src/parse/parser.cpp:100](src/parse/parser.cpp#L100)).

```cpp
/** coalesce := binary (?? coalesce)?, right-associative, between `||` and `?:` (spec 4.4). */
Expr *Parser::parse_coalesce() {
    Expr *lhs = parse_binary(LOWEST_BINARY_PRECEDENCE);

    if (!at("??")) {
        return lhs;
    }

    if (!_in_body) {
        fail_here(std::string(NULL_SAFE_PLACEMENT));
    }

    Expr *coalesce = _ast.make<Expr>(ExprKind::Coalesce, advance().loc);
    coalesce->lhs = lhs;
    lhs->any_chain_value = true;
    coalesce->rhs = parse_coalesce();

    return coalesce;
}
```

`parse_conditional` calls `parse_coalesce()` where it called `parse_binary(LOWEST_BINARY_PRECEDENCE)`.

`parse_postfix_tail` ([src/parse/parse_expr.cpp:251](src/parse/parse_expr.cpp#L251)) tracks the chain's first `?.` and moves its member branch into `parse_member`:

```cpp
Expr *first_test = nullptr;  // the chain's first `?.` member, while a chain is open
// …
} else if (at(".") || at("->") || at("?.")) {
    expr = parse_member(expr);

    if (first_test == nullptr && expr->null_safe) {
        first_test = expr;
    }
} else if (at("++") || at("--")) {
    expr = end_chain(expr, first_test);  // `++` and `--` apply to the chain's value
    // … existing PostIncDec code …
} else {
    return end_chain(expr, first_test);
}
```

```cpp
/** `object.m`, `object->m` or `object?.m`; `?.` is a `.` member marked null_safe (spec 4.4). */
Expr *Parser::parse_member(Expr *object) {
    bool tests = at("?.");

    if (tests && !_in_body) {
        fail_here(std::string(NULL_SAFE_PLACEMENT));
    }

    Expr *member = _ast.make<Expr>(ExprKind::Member, peek().loc);
    member->null_safe = tests;
    member->op = tests ? "." : std::string(peek().text);
    advance();
    member->lhs = object;
    member->member = expect_identifier("a member name");

    return member;
}

/**
 * End an open chain: wrap `expr` in a Chain node at the chain's first `?.` and forget that `?.`, so what follows
 * applies to the chain's value (spec 4.4). With no chain open, `expr` is returned as it is.
 */
Expr *Parser::end_chain(Expr *expr, Expr *&first_test) {
    if (first_test == nullptr) {
        return expr;
    }

    Expr *chain = _ast.make<Expr>(ExprKind::Chain, first_test->loc);
    chain->lhs = expr;
    first_test = nullptr;

    return chain;
}
```

The member's `loc` is the operator token, as today; temporary names are built from it, so it must stay the `?.` token.

Three one-line marks of `any_chain_value`:
- `Parser::parse_unary`, after the operand is parsed: `expr->lhs->any_chain_value = expr->op == "&";`
- `Parser::parse_cast`, after `cast->lhs = parse_cast();`: `cast->lhs->any_chain_value = type->kind == TypeKind::Builtin && type->builtin == BuiltinKind::Void;` (a cast to a typedef of `void` is not recognized, which only means its chain must be a pointer).
- `Parser::parse_expression_statement` ([src/parse/parse_stmt.cpp:382](src/parse/parse_stmt.cpp#L382)), after the expression is parsed: `stmt->expr->any_chain_value = true;`

### Checker

New members of `Checker` ([src/sema/check_internal.h:120](src/sema/check_internal.h#L120)): the declarations below, and

```cpp
/** The statement being checked; `?.` and `??` record their temporaries on it (spec 7.4). Null outside bodies. */
Stmt *_statement = nullptr;
```

`Checker::check_stmt` ([src/sema/check.cpp:173](src/sema/check.cpp#L173)) saves `_statement`, sets it to `stmt` after the null check, and restores the saved value as its last line. Its recursive calls for `items`, `body` and `else_body` each set and restore their own.

`compute_type` gets `case ExprKind::Coalesce: return coalesce_type(expr);` and `case ExprKind::Chain: return chain_type(expr);`.

```cpp
/** The type of `?:` with branches of types `a` and `b`, after decay; `??` uses it too (spec 4.4). */
const SemType *Checker::branches_type(const SemType *a, const SemType *b);  // the old tail of conditional_type

/** Note that `expr`, a `?.` member or a `??`, needs temporaries before the statement being checked (spec 7.4). */
void Checker::note_temporary(const Expr *expr) {
    if (_statement != nullptr) {  // null only outside bodies, where the parser rejects both operators
        _statement->temporaries.push_back(expr);
    }
}

/**
 * For `?.`, check that the operand is a pointer and note the temporaries of the levels it tests (spec 4.4, 7.4). An
 * operand whose type Cove cannot see counts as one level, which the C compiler checks. False after an error.
 */
bool Checker::note_null_tests(Expr *member, const SemType *object) {
    if (!member->null_safe) {
        return true;
    }

    if (member->auto_derefs == 0 && !is_unknown(object)) {
        error(member->loc, "'?.' needs a pointer, but the operand has type '" + describe_type(object) +
                               "'; use '.' (spec 4.4)");

        return false;
    }

    member->auto_derefs = std::max(member->auto_derefs, 1);
    note_temporary(member);

    return true;
}
```

`Checker::find_member` ([src/sema/check_expr.cpp:419](src/sema/check_expr.cpp#L419)) calls it right after `MemberLookup incomplete{…}` is declared and before the `is_unknown(target)` return: `if (!note_null_tests(member, object)) { return incomplete; }`. `member_target` has already counted `auto_derefs` by then.

```cpp
/**
 * The type of a chain, `p?.a.b` (spec 4.4): its value's. A value that is not a pointer is allowed only where the
 * parser marked any_chain_value: the left of `??`, the operand of `&` or `(void)`, or a whole expression statement.
 */
const SemType *Checker::chain_type(Expr *chain) {
    const SemType *value = check_expr(chain->lhs);
    const SemType *decayed = _types.decayed(value);

    if (!chain->any_chain_value && !is_pointer(decayed) && !is_unknown(decayed)) {
        error(chain->loc, "this '?.' chain gives '" + describe_type(value) + "', which is not a pointer; add '?? value' "
                          "after it for a default, or '&' before it for its address (spec 4.4)");
    }

    return value;
}

/**
 * The type of `a ?? b` (spec 4.4): `a ? a : b`'s. `a` must be a pointer, or a chain with a value; a pointer is stored
 * in a temporary and tested, while a chain's other values are left to the chain's tests.
 */
const SemType *Checker::coalesce_type(Expr *expr) {
    const SemType *left = check_expr(expr->lhs);
    const SemType *right = check_expr(expr->rhs);
    bool chain = expr->lhs->kind == ExprKind::Chain;

    if (chain ? is_void(left) : !is_pointer(left) && !is_unknown(left)) {
        error(expr->loc, "'??' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand "
                         "has type '" + describe_type(left) + "' (spec 4.4)");
    }

    expr->tests_value = !chain || is_pointer(left);

    if (expr->tests_value) {
        note_temporary(expr);
    }

    return branches_type(_types.decayed(left), _types.decayed(right));
}
```

`is_pointer` is the anonymous-namespace helper of `check_expr.cpp`, so all new checker functions go in that file, after `conditional_type`. `warn_if_discarded` ([src/sema/check.cpp:220](src/sema/check.cpp#L220)) gains two branches: `Chain` recurses into `lhs`, `Coalesce` into `rhs`.

### Printer

All in [src/backend/c_printer.cpp](src/backend/c_printer.cpp), anonymous namespace, before `member_text`:

```cpp
/**
 * The temporary holding level `level` of a null-safe access (spec 7.4): `cove_n<line>_<col>_<level>__`, at the
 * operator's line and column. Level 0 is `??`'s; levels 1 to n are the pointer levels a `?.` tests. Generated names end
 * in exactly two underscores after a digit, which no Cove identifier or mangled symbol can (spec 3.6).
 */
std::string temporary_name(const Expr *expr, int level);

/** What level `level` of a `?.` stores: its operand for level 1, else the previous level dereferenced (spec 7.4). */
std::string level_value(const Expr *member, int level) {
    return level == 1 ? expr_text(member->lhs) : "*" + temporary_name(member, level - 1);
}

/** The object `.m` applies to and the levels auto-deref removes; for `?.`, its last temporary and one level. */
std::pair<std::string, int> member_object(const Expr *member) {
    if (member->null_safe) {
        return {temporary_name(member, member->auto_derefs), 1};
    }

    return {expr_text(member->lhs), member->auto_derefs};
}
```

`member_text` and `receiver_text` take `auto [object, derefs] = member_object(…)` in place of `expr_text(…->lhs)` and `…->auto_derefs`. A `?.` member always has at least one level, so it never reaches the `Address` or `Temporary` receiver cases.

After `call_text`:

```cpp
/**
 * The tests of a chain (spec 7.4): each level every `?.` of the chain passes, stored in its temporary, innermost
 * first, joined by `&&`. The chain's `?.` members lie on the path of objects and callees from its value down, through
 * Member, Call and Index; arguments and subscripts are not on that path.
 */
std::string chain_tests(const Expr *chain) {
    std::vector<const Expr *> tested;

    for (const Expr *e = chain->lhs; e->kind == ExprKind::Member || e->kind == ExprKind::Call ||
                                     e->kind == ExprKind::Index; e = e->lhs) {
        if (e->null_safe) {
            tested.insert(tested.begin(), e);
        }
    }

    std::string out;

    for (const Expr *member : tested) {
        for (int level = 1; level <= member->auto_derefs; level++) {
            out += (out.empty() ? "(" : " && (") + temporary_name(member, level) + " = " + level_value(member, level) + ")";
        }
    }

    return out;
}

/** A chain as an expression: `(<tests> ? <prefix><value> : <otherwise>)` (spec 7.4). */
std::string chain_text(const Expr *chain, const std::string &prefix, const std::string &otherwise);

/** The value `??` tests: its left operand, or the value of a chain written there (spec 7.4). */
std::string coalesce_value(const Expr *coalesce);

/**
 * `a ?? b` (spec 7.4): `((t = a) ? t : b)`. After a chain the chain's tests come first, and a chain value that is not a
 * pointer is neither stored nor tested: `(<tests> ? <value> : b)`.
 */
std::string coalesce_text(const Expr *expr);
```

| Expression | `expr_text` |
| --- | --- |
| `a ?? b` | `((t0 = a) ? t0 : b)` |
| `p?.next ?? q` (pointer value) | `((t1 = p) && (t0 = t1->next) ? t0 : q)` |
| `p?.count ?? 0` (`int` value, `tests_value` false) | `((t1 = p) ? t1->count : 0)` |
| `p?.next` (bare) | `((t1 = p) ? t1->next : nullptr)` |
| `p?.close()` as a statement or after `(void)` | `((t1 = p) ? (void)Node__close(t1) : (void)0)` |
| `&p?.count` | `((t1 = p) ? &t1->count : nullptr)` |
| `pp?.value` with `Node **pp` | `((t1 = pp) && (t2 = *t1) ? t2->value : nullptr)` |

(`tN` abbreviates `cove_n<line>_<col>_<N>__`.) In `expr_text`, `Coalesce` prints `coalesce_text(expr)`. `Chain` prints `chain_text(expr, "(void)", "(void)0")` when `any_chain_value` is set and `chain_text(expr, "", "nullptr")` otherwise: a chain under `??` or `&` never reaches that case, because its parent prints it. `unary_text` starts with `if (expr->op == "&" && expr->lhs->kind == ExprKind::Chain) { return chain_text(expr->lhs, "&", "nullptr"); }`.

`temporary_declarations` writes, per entry, one `[[maybe_unused]] typeof_unqual(<value>) <name>; ` through a small `temporary_declaration(value, name)` helper: for a `Coalesce`, `coalesce_value(expr)` and level 0; for a `?.` member, `level_value(expr, level)` and `level` for each level 1 to `auto_derefs`.

### Statement emitter

In [src/backend/c_statements.cpp](src/backend/c_statements.cpp):

```cpp
/**
 * True for a `for` whose first clause is a declaration while its condition or increment needs temporaries: the
 * declaration moves before them, so their `typeof` sees its name (spec 7.4).
 */
bool moves_for_declaration(const Stmt *stmt) {
    return stmt->kind == StmtKind::For && stmt->init != nullptr && stmt->init->kind == StmtKind::Decl &&
           !stmt->temporaries.empty();
}

/**
 * The declarations a statement needs before it (spec 7.4): a `for` declaration's temporaries, the declaration when it
 * moves, then the statement's own temporaries.
 */
std::string statement_temporaries(const Stmt *stmt) {
    std::string out = stmt->init != nullptr ? temporary_declarations(stmt->init->temporaries) : "";
    out += moves_for_declaration(stmt) ? group_text(*stmt->init->decl, 0) + " " : "";

    return out + temporary_declarations(stmt->temporaries);
}
```

`emit_statement` ([src/backend/c_statements.cpp:203](src/backend/c_statements.cpp#L203)), after the directive early return:

```cpp
std::string temporaries = statement_temporaries(stmt);
// A declaration's names stay in scope, so only other statements are wrapped in braces with their temporaries.
bool braced = !temporaries.empty() && stmt->kind != StmtKind::Decl && stmt->kind != StmtKind::Destructure;
out.sync(stmt->loc);
out.write(pad(indent) + (braced ? "{ " : "") + temporaries + (attrs.empty() ? "" : attrs + " "));
// … the existing switch …
if (braced) {
    out.write(pad(indent) + "}\n");
}
```

`emit_loop` writes `";"` in place of `for_init_text(stmt->init)` when `moves_for_declaration(stmt)`. `emit_if` adds `&& stmt->else_body->temporaries.empty()` to its `else if` condition.

---

## Ordered Implementation Steps

Steps 2 to 6 must land together: the new `ExprKind` values break the `switch`es of `compute_type` and `expr_text` (`-Wswitch` is an error) until steps 4 and 5 add their cases. Run `make` after step 6.

1. **Lexer** — [src/lex/lexer.cpp](src/lex/lexer.cpp): add `"??"` and `"?."` to `PUNCTUATORS` among the two-character entries, and the digit case at the top of `Lexer::lex_punct` (Internal Structure). Check: `grep -n '"??"' src/lex/lexer.cpp` prints one line.

2. **AST** — [src/parse/ast.h](src/parse/ast.h): add `ExprKind::Coalesce` and `ExprKind::Chain` after `Generic`, with the doc comments of Public API. Add `Expr::null_safe`, `Expr::any_chain_value` and `Expr::tests_value` after `composed_path`, each with a doc comment (`any_chain_value`: "Parser: the expression is the left operand of `??`, the operand of `&` or of a `(void)` cast, or a whole expression statement, where a chain may give a value that is not a pointer (spec 4.4). Only a Chain reads it."). Add `Stmt::temporaries` after `results_function` ("Type checking: the `?.` members and `??` whose temporaries are declared before this statement, inner ones first (spec 7.4)."). Extend the operand paragraph of `Expr`'s comment: "`lhs` and `rhs` are the operands of Coalesce, and `lhs` the postfix expression of Chain." Check: `grep -n 'Coalesce,\|Chain,' src/parse/ast.h` prints two lines.

3. **Parser** — [src/parse/parser_internal.h](src/parse/parser_internal.h): `NULL_SAFE_PLACEMENT`, the declarations `Expr *parse_coalesce();`, `Expr *parse_member(Expr *object);`, `Expr *end_chain(Expr *expr, Expr *&first_test);` in the `parse_expr.cpp` group, and `bool _in_body = false;` after `_self_scope`. [src/parse/parser.cpp](src/parse/parser.cpp): `_in_body = true;` first in `Parser::parse_function_body`. [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): `parse_coalesce` after `parse_conditional`, the call in `parse_conditional`, the `parse_postfix_tail` changes, `parse_member` and `end_chain` after it, and the marks in `parse_unary` and `parse_cast`. [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp): the mark in `parse_expression_statement`. Check: `grep -n 'parse_binary(LOWEST' src/parse/parse_expr.cpp` shows it only in `parse_coalesce`.

4. **Checker** — [src/sema/check_internal.h](src/sema/check_internal.h): declare `coalesce_type`, `chain_type`, `branches_type`, `note_null_tests` and `note_temporary` in the `check_expr.cpp` group, and add `_statement` after `_multi_value_call`. [src/sema/check_expr.cpp](src/sema/check_expr.cpp): the two `compute_type` cases; split `conditional_type` into `check_expr(cond)`, two operand checks and `return branches_type(a, b);`; add the new functions after it; call `note_null_tests` in `find_member`. [src/sema/check.cpp](src/sema/check.cpp): `_statement` save, set and restore in `check_stmt`; the `Chain` and `Coalesce` branches in `warn_if_discarded`, whose doc comment becomes "looking through parentheses, commas, `?:`, `??` and chains". Check: `grep -nw '_statement' src/sema/*.cpp` shows `check_stmt` and `note_temporary` only.

5. **Printer** — [src/backend/c_printer.h](src/backend/c_printer.h): declare `temporary_declarations` after `expr_text`. [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `temporary_name`, `level_value` and `member_object` before `member_text`; `member_text` and `receiver_text` through `member_object`; `chain_tests`, `chain_text`, `coalesce_value` and `coalesce_text` after `call_text`; the `&` case of `unary_text`; the two `expr_text` cases; `temporary_declaration` and `temporary_declarations` after `expr_text`. Check: `grep -n 'member->auto_derefs\|expr->auto_derefs' src/backend/c_printer.cpp` shows only `member_object` and the level loops.

6. **Statement emitter** — [src/backend/c_statements.cpp](src/backend/c_statements.cpp): `moves_for_declaration` and `statement_temporaries` before `emit_compound`; the `emit_statement`, `emit_loop` and `emit_if` changes. Check: `make` builds clean with clang-tidy, and `make test` passes unchanged.

7. **Tests** — create the run, diagnostics and error tests of `## Expected Behaviour`. Check: `make test` passes; `build/debug_checked/cove emit tests/run/null_safe/main.cove -d "$tmp"` shows the forms of the lowering table in `"$tmp/main.c"`.

8. **Documentation** — every edit of `## Documentation Impact`. Check: `make test` (it compiles the rationale's new `// config.cove` block and checks fence languages); `grep -n '44-null-safe-access' docs/*.md README.md` finds the links.

9. **Budget** — `git diff --numstat main -- src` within the numbers of `## Overview`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/null_safe/main.cove` |
| Create | `tests/run/null_safe/expected.txt` |
| Create | `tests/diagnostics/null_safe/main.cove` |
| Create | `tests/diagnostics/null_safe/expected.txt` |
| Create | `tests/errors/null_safe_coalesce_file_scope/main.cove` |
| Create | `tests/errors/null_safe_coalesce_file_scope/expect` |
| Create | `tests/errors/null_safe_chain_file_scope/main.cove` |
| Create | `tests/errors/null_safe_chain_file_scope/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

### Lowering

For `    int n = cfg?.limits?.max ?? 64;` on line 12, whose first `?.` is at column 16 and second at column 24:

```c
[[maybe_unused]] typeof_unqual(cfg) cove_n12_16_1__; [[maybe_unused]] typeof_unqual(cove_n12_16_1__->limits) cove_n12_24_1__; int n = ((cove_n12_16_1__ = cfg) && (cove_n12_24_1__ = cove_n12_16_1__->limits) ? cove_n12_24_1__->max : 64);
```

The other forms are in the printer table of Internal Structure. A statement that is not a declaration gets `{ ` before its temporaries and a closing `}` line after it.

### Run test: `tests/run/null_safe/`

`main.cove`:

```cove
// Null-safe access (spec 4.4): `??`, `?.` chains, the levels they test, and where their temporaries go (spec 7.4).
import c "stdio.h";

#define SAME(n) (n)

struct Limits { int max; }
struct Config { Limits *limits; char name[8]; }
struct Base { int id; }
struct Node { int value; struct Node *next; compose Base base; }

impl Node {
    Node *following() { return self.next; }
    int doubled() { return self.value * 2; }
    void show() { printf("node %d\n", self.value); }
    void add(int k) { self.value += k; }
}

static int calls = 0;

/** Counts its calls, to show an operand runs once. */
static Node *counted(Node *n) {
    calls++;
    return n;
}

/** Prints when it runs, to show a broken chain skips its arguments. */
static int noisy(int k) {
    printf("noisy %d\n", k);
    return k;
}

static int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;
}

int main() {
    Limits lim = { 10 };
    Config full = { &lim, "full" };
    Config empty = { nullptr, "empty" };
    printf("%d %d %d\n", max_of(&full), max_of(&empty), max_of(nullptr));

    Node c = { 3, nullptr, { 30 } };
    Node b = { 2, &c, { 20 } };
    Node a = { 1, &b, { 10 } };
    Node *pa = &a;
    Node *pc = &c;
    Node *none = nullptr;

    // `??`: the left operand once, the right one only when needed, grouped to the right.
    Node *got = counted(pa) ?? counted(pc);
    printf("%d %d\n", got.value, calls);
    got = counted(none) ?? none ?? pc;
    printf("%d %d\n", got.value, calls);

    // Chains: `.` after `?.` does not test; promoted members work.
    printf("%d %d\n", pa?.next?.next?.value ?? -1, pc?.next?.value ?? -1);
    printf("%d\n", none?.base.id ?? -1);
    printf("%d %d\n", pa?.id ?? -1, pa?.base.id ?? -1);

    // Every level auto-deref passes is tested.
    Node **pp = &none;
    printf("%d\n", pp?.value ?? -1);
    pp = &pa;
    printf("%d\n", pp?.value ?? -1);

    // Methods: a pointer result, a value with `??`, void as a statement; arguments run only when the chain holds.
    printf("%d\n", pa?.following()?.doubled() ?? 0);
    pa?.show();
    none?.show();
    pa?.add(noisy(5));
    none?.add(noisy(6));
    printf("%d\n", pa.value);

    // An operand whose type Cove cannot see counts as one pointer level.
    printf("%d\n", SAME(pa)?.value ?? -1);

    // `&` gives the address of the value, or null.
    int *pv = &pa?.value;
    int *nv = &none?.value;
    printf("%d %d\n", *pv, nv == nullptr);

    // An array member decays to a pointer and is never null, so `??` covers only the chain's tests.
    Config *pf = &full;
    Config *pn = nullptr;
    const char *s = pf?.name;
    printf("%s %s %s\n", s, pf?.name ?? "none", pn?.name ?? "none");

    // Conditions and loops; parentheses end a chain.
    if (none?.next) {
        printf("unreachable\n");
    } else if (pa?.next) {
        printf("else if\n");
    }
    int steps = 0;
    for (Node *n = pa; n?.next; n = n.next) {
        steps++;
    }
    printf("%d\n", steps);
    for (Node *n = none ?? pc; n; n = n.next) {
        printf("from %d\n", n.value);
    }
    int hops = 0;
    Node *walk = pa;
    while (walk?.next) {
        walk = walk.next;
        hops++;
    }
    printf("%d\n", hops);
    printf("%d\n", (none ?? pc)?.value ?? -1);

    // `->` stays C; `?.` may follow it.
    printf("%d\n", pf->limits?.max ?? 0);

    // A declaration after a case label gets its temporaries there.
    switch (steps) {
    case 2:
        int v = pc?.value ?? 0;
        printf("case %d\n", v);
        break;
    default:
        break;
    }

    // `?.` before a digit is `?` and a number: C's conditional.
    int one = 1;
    double half = one?.5:2.0;
    printf("%.1f\n", half);
    return 0;
}
```

`expected.txt`:

```text
10 64 64
1 1
3 2
3 -1
-1
10 10
-1
1
4
node 1
noisy 5
6
6
6 1
full full none
else if
2
from 3
2
3
10
case 3
0.5
```

What each line pins: `max_of` covers a full chain, a null middle pointer and a null root. `1 1`: `counted(pa)` ran once and `counted(pc)` not at all. `3 2`: the right operand of `??` is `none ?? pc`, grouped to the right. `-1` after `pp = &none`: `*pp` is tested, not only `pp`. `noisy 5` and no `noisy 6`: a broken chain skips its arguments. `6` from `SAME(pa)`: an operand of unknown type. The `for` with `n?.next` exercises the moved declaration, the `else if` the skipped shortcut, the `case 2` the unbraced declaration after a label.

### Diagnostics test: `tests/diagnostics/null_safe/`

`main.cove` (line numbers matter):

```cove
// Null-safe access (spec 4.4): where a chain's value may go, must-use, and operand errors.
struct Node { int count; struct Node *next; }

impl Node {
    int size() { return self.count; }
    [[discardable]] int touch() { return 0; }
    void close() {}
}

static Node *make() { return nullptr; }

int main() {
    Node node = { 1, nullptr };
    Node *p = &node;
    int n = 0;
    p?.size();                  // warns: the result of size() is unused
    (void)p?.size();            // discarded on purpose
    p?.touch();                 // [[discardable]]
    p?.close();                 // void, as a statement
    p ?? make();                // warns: the right operand of ?? is thrown away
    p = p ?? make();            // used
    n = p?.count;               // error: not a pointer
    n = (p?.count) ?? 0;        // errors: parentheses end the chain
    n = n ?? 1;                 // error: ?? needs a pointer
    n = node?.count ?? 0;       // error: ?. on a struct
    n = p?.close() ?? 0;        // error: no value
    int *c = &p?.count;         // the address, or null
    return n + *c;
}
```

`expected.txt`:

```text
main.cove:16:8: warning: result of 'size()' is unused; cast it to (void) to discard it (spec 6)
main.cove:20:10: warning: result of 'make()' is unused; cast it to (void) to discard it (spec 6)
main.cove:22:10: error: this '?.' chain gives 'int', which is not a pointer; add '?? value' after it for a default, or '&' before it for its address (spec 4.4)
main.cove:23:11: error: this '?.' chain gives 'int', which is not a pointer; add '?? value' after it for a default, or '&' before it for its address (spec 4.4)
main.cove:23:20: error: '??' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand has type 'int' (spec 4.4)
main.cove:24:11: error: '??' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand has type 'int' (spec 4.4)
main.cove:25:13: error: '?.' needs a pointer, but the operand has type 'struct Node'; use '.' (spec 4.4)
main.cove:26:20: error: '??' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand has type 'void' (spec 4.4)
```

Line 25 gives one error: after it the chain's value has unknown type, which `??` accepts.

### Error tests

| Test | `main.cove` | `expect` |
| --- | --- | --- |
| `null_safe_coalesce_file_scope` | `int x;` / `int *p = &x;` / `int *q = p ?? &x;` / `int main() { return *q; }` (one per line) | `'??' and '?.' can only be used inside a function body, where their temporaries go (spec 4.4)` |
| `null_safe_chain_file_scope` | `struct S { int x; }` / `S s;` / `S *p = &s;` / `int *q = &p?.x;` / `int main() { return *q; }` | the same text |

### Unchanged

- `make test` passes before the new tests are added, after step 6: no existing program contains `??` or `?.`, and `c ? .5 : 1` in any spacing lexes as before.
- A statement without `??` or `?.` is emitted exactly as today: `statement_temporaries` is empty, so no braces are added.

---

## Verification

- `make` with clang-tidy clean, `make test`, `make PROFILE=release`.
- The tests of `## Expected Behaviour`.
- Manual, with clang: `build/debug_checked/cove run tests/run/null_safe/main.cove --cc clang --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.
- Manual: `build/debug_checked/cove emit tests/run/null_safe/main.cove -d "$tmp"`; in `"$tmp/main.c"`, the first `for` reads `{ struct … *n = pa; [[maybe_unused]] typeof_unqual(n) cove_n…; for (; …`, and the `case 2:` line is followed by the temporary and `int v` with no `{`.
- Budget: `git diff --numstat main -- src` within the numbers of `## Overview`.

---

## Documentation Impact

### `docs/spec.md`

**4.3 Null pointers**, append: "`?.` and `??` (4.4) test for null where the code asks for it."

**New section 4.4, after 4.3:**

````markdown
### 4.4 Null-safe access

`p?.m` is `.` that first tests each pointer it goes through, and `a ?? b` supplies a value for a null pointer. Neither token is valid C23, which has no trigraphs.

```cove
struct Limits { int max; }
struct Config { Limits *limits; const char *name; }

const char *label(Config *cfg) {
    return cfg?.name ?? "unnamed";     // "unnamed" if cfg or cfg->name is null
}

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;     // 64 if cfg or cfg->limits is null
}
```

**The `??` operator**

1. `a ?? b` is `a` when `a` is not a null pointer, else `b`. `a` must have pointer type and is evaluated exactly once; `b` is evaluated only when `a` is null.
2. The result has the type `a ? a : b` would have.
3. `??` binds less tightly than `||` and more tightly than `?:`, and groups to the right: `a ?? b ?? c` is `a ?? (b ?? c)`, and `c ? a ?? b : d` is `c ? (a ?? b) : d`.
4. When `a` is a chain written directly before `??`, `b` is the result if a test of the chain fails, or if the chain's value is a null pointer. The chain's value may then have any type but `void`: `p?.count ?? 0`. An array value is never null, so only the chain's tests decide.

**The `?.` operator**

1. `p?.m` is `p.m` (4.1), except that each pointer level auto-deref passes is tested for null first. With `Node **pp`, `pp?.m` tests `pp` and `*pp`. The operand must be a pointer: `?.` on a struct or union is an error.
2. A chain is the postfix expression from the first `?.` on: the member accesses (`.`, `?.`, `->`), calls and subscripts that follow it. When a test fails, the rest of the chain is not evaluated, its call arguments included. Parentheses end a chain, and so do `++` and `--`. `.` never tests: in `p?.a.b`, a null pointer `a` is dereferenced as `p->a->b` would.
3. A chain whose value is a pointer gives that value, or a null pointer when a test fails; an array value decays to a pointer first. Any other value, `void` included, has nothing to give when a test fails, so such a chain may only be the left operand of `??`, the operand of `&` (`&p?.count` is `&p->count`, or a null pointer), the operand of a `(void)` cast, or a whole expression statement (`p?.close();`), where its value is thrown away. `int n = p?.count;` is an error. `&` follows C: a bit-field or a call's result has no address.
4. Methods are called through `?.` as through `.` (3.4), and the rules above apply to their results. Must-use (6.1) applies as for `p.m()`.
5. `?.` directly before a digit is `?` followed by a number, so `c?.5:1` keeps its C meaning. `?.` may follow `->`, as in `a->b?.c`, which tests `a->b`; `->` itself never tests.
6. When Cove cannot see the type of an operand (2.4), `??` accepts it and `?.` counts it as one pointer level; the C compiler checks the result.

**Placement.** Both operators need temporaries (7.4), so they may appear only inside a function body. In a `case` label or a `static` local's initializer they are not constant expressions, which the C compiler reports.
````

**6.1**, the bullet "A result is ignored when…" becomes: "A result is ignored when the call's value is thrown away: the call is an expression statement or the first or third clause of a `for`, the left operand of a comma, or the right operand of a comma, a branch of `?:` or the right operand of `??` whose own value is thrown away, or the call that ends a `?.` chain whose value is thrown away (4.4). Parentheses make no difference."

**7.4 Lowering**, a new bullet after the multiple-return bullet:

````markdown
- `??` and `?.` (4.4) store each value they test in a temporary, declared just before the statement that holds them as `[[maybe_unused]] typeof_unqual(<value>) cove_n<line>_<col>_<level>__;`, at the operator's line and column, level 0 for `??` and 1 to n for the pointer levels a `?.` tests. A declaration keeps its names in scope, so its temporaries come before it unbraced; any other statement is wrapped in braces with them, and a `for` whose condition or increment needs temporaries moves its first-clause declaration into those braces before them. With `T t;` standing for each declaration:

  ```text
  int n = cfg?.limits?.max ?? 64;   T t1; T t2; int n = ((t1 = cfg) && (t2 = t1->limits) ? t2->max : 64);
  name = p ?? "anon";               { T t0; name = ((t0 = p) ? t0 : "anon"); }
  q = p?.next ?? q;                 { T t1; T t0; q = ((t1 = p) && (t0 = t1->next) ? t0 : q); }
  q = p?.next;                      { T t1; q = ((t1 = p) ? t1->next : nullptr); }
  p?.close();                       { T t1; ((t1 = p) ? (void)Node__close(t1) : (void)0); }
  int *c = &p?.count;               T t1; int *c = ((t1 = p) ? &t1->count : nullptr);
  x = pp?.value ?? 0;               { T t1; T t2; x = ((t1 = pp) && (t2 = *t1) ? t2->value : 0); }
  ```

  Why each form is C23-equivalent to its Cove meaning: `typeof_unqual` does not evaluate an operand whose type is not variably modified, and a declaration without an initializer runs no code, so nothing moves before the statement. Each operand is evaluated once, where it was written, by the assignment to its temporary, whose type is the operand's own without qualifiers, as its value has after lvalue conversion, so no conversion happens. `&&` and `?:` evaluate their first operand first, with a sequence point after it, and their second only when needed, which is the rule that a failed test skips the rest. `t ? t : b` has the type of `a ? a : b` (4.4); `nullptr` beside a pointer gives that pointer's type, and two `void` branches are allowed. Braces add a scope and nothing else, and jumping past a declaration of a type that is not variably modified is allowed. `[[maybe_unused]]` covers an operand of `sizeof`, `typeof` or `_Generic`, which is not evaluated. The generated C needs a compiler with C23 `typeof_unqual`, such as gcc 13 or clang 16.
````

**Section 8**, a new open question after "Inlining forwarding calls": "- [ ] **Null-coalescing assignment:** `p ??= q;`, assigning `q` only when `p` is null, as C# has." And a decided entry after "Decided: auto-deref depth.": "**Decided: a chain of a value that is not a pointer.** `int n = p?.count;` is an error rather than giving `&p->count` implicitly; `&p?.count` asks for the address and `p?.count ?? 0` for a default (4.4)."

### `docs/tour.md`

A subsection after "### Dot works on pointers" (section 3), whose last sentence stays:

````markdown
### Null-safe access

`?.` is `.` with a null test at every pointer it goes through, and `??` gives a fallback for a null pointer:

```cove
const char *title(Doc *doc) {
    return doc?.meta?.title ?? "untitled";   // "untitled" if doc, doc->meta or the title is null
}

int pages(Doc *doc) {
    return doc?.meta?.pages ?? 0;            // an int needs a default
}

doc?.close();                                // calls close only when doc is not null
int *count = &doc?.meta?.pages;              // the address, or null
```

- When a test fails, the rest of the chain is skipped, call arguments included. Parentheses end a chain.
- `.` still never tests: `doc?.meta.title` tests `doc` but not `meta`.
- A chain that gives an `int` needs `??` or `&`: `int n = doc?.meta?.pages;` is an error, because there is no `int` to give when a test fails.

Each tested value is stored once in a temporary, so a call in the chain runs once, and the C is the `if` you would have written. The rules are in [spec 4.4](spec.md#44-null-safe-access).
````

### `docs/rationale.md`

A section after "## Dot through pointers":

````markdown
## Null-safe access

`p?.m` is `.` that tests each pointer it goes through, and `a ?? b` gives `b` when the pointer `a` is null. Rules: [spec 4.4](spec.md#44-null-safe-access).

```cove
// config.cove
struct Limits { int max; }
struct Config { Limits *limits; }

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;
}
```
```c
// generated C, abridged
int config__max_of(struct config__Config *cfg) {
    { [[maybe_unused]] typeof_unqual(cfg) cove_n6_15_1__; [[maybe_unused]] typeof_unqual(cove_n6_15_1__->limits) cove_n6_23_1__; return ((cove_n6_15_1__ = cfg) && (cove_n6_23_1__ = cove_n6_15_1__->limits) ? cove_n6_23_1__->max : 64);
    }
}
```

**Why.** Following pointers that may be null is everyday C: a configuration with optional parts, a list whose next node may be missing, a lookup that may fail. The C repeats each step, `cfg && cfg->limits ? cfg->limits->max : 64`, and a step that is a call either runs twice or needs a variable declared before the statement. `?.` says once where a null pointer is expected, and `??` gives the default. Both are explicit: `.` still never tests, so code that knows its pointers are valid pays nothing. A chain that ends at an `int` has no `int` to give when a test fails, so it takes `?? default`, or `&` for an address, which can be null.

**Cost.** The tests you would write by hand, and one temporary per tested value, which the C compiler keeps in a register. Each operand runs once. The generated C needs C23 `typeof_unqual`: gcc 13 or clang 16.

**Not chosen.**
- Giving the address of a value that is not a pointer without `&`, so that `int *n = p?.count;` works: the chain's type would change from `int` to `int *` without the code saying so, while `&p?.count` says it.
- `?.` on a struct value: a value is never null, so there is nothing to test.
- Testing at `.` too, or only the first level: `.` keeps C's meaning of no checks, and `?.` tests every level auto-deref passes, so `pp?.x` on a `Node **` is safe at both levels.
- GNU C's `a ?: b` or statement expressions `({ … })` in the generated C: they are not standard C23. A temporary declared before the statement and the standard `?:` give the same evaluation.
- `??=`: left open ([spec 8](spec.md#8-open-questions)).
````

Before committing, replace the abridged C with the real `cove emit` output of the block if its spacing differs; the names and the expression must match.

In "## Dot through pointers", the "Not chosen" bullet about null checks gains, at its end: "; `?.` adds the checks where you ask for them ([Null-safe access](#null-safe-access))."

### `docs/from-c.md`

Two rows in "C patterns and their Cove form", after the `p->next->value` row:

```markdown
| `p ? p : fallback`, or a variable when `p` is a call | `p ?? fallback` | [Null-safe access](rationale.md#null-safe-access) |
| `p && p->next ? p->next->count : 0` | `p?.next?.count ?? 0` | [Null-safe access](rationale.md#null-safe-access) |
```

### `README.md`

In "## Features", after the "Dot through pointers" bullet: "- Null-safe access: `p?.next?.count ?? 0` tests each pointer once, with no runtime ([why](docs/rationale.md#null-safe-access))."

### `CLAUDE.md`

- Architecture item 2 (Parser), at its end: "`a ?? b` is `ExprKind::Coalesce`, parsed between `||` and `?:` (`Parser::parse_coalesce`); `?.` is a `.` member with `Expr::null_safe`, and the postfix expression from the first `?.` on is wrapped in `ExprKind::Chain` (`Parser::end_chain`); `Expr::any_chain_value` marks the left of `??`, the operand of `&` or `(void)` and a whole expression statement. Both are rejected outside function bodies (`Parser::_in_body`), and the lexer reads `?.` before a digit as `?` (spec 4.4)."
- Architecture item 4 (Type checker), at its end: "`Checker::chain_type` and `Checker::coalesce_type` (spec 4.4) check where a chain's value may go and `??`'s left operand, and `Checker::note_null_tests` a `?.` operand; each `?.` member, and each `??` that tests its value (`Expr::tests_value`), is recorded in `Stmt::temporaries` of the statement being checked (`Checker::_statement`), inner ones first."
- Architecture item 5 (Backend), at its end: "`??` and `?.` (spec 7.4) store each tested value in a temporary `cove_n<line>_<col>_<level>__`, declared `[[maybe_unused]] typeof_unqual(<value>)` before the statement (`temporary_declarations`, `statement_temporaries`); a statement other than a declaration is wrapped in braces with them, and a `for` whose condition or increment needs one moves its declaration before them (`moves_for_declaration`). A chain lowers to `(<tests> ? <value> : nullptr)`, after `&` to `&<value>`, thrown away to `(void)` branches, and `a ?? b` to `((t = a) ? t : b)`."
- Known gaps, after the sentence about multiple return values needing C23 `auto`: "The lowering of `??` and `?.` needs C23 `typeof_unqual` (gcc 13, clang 16); inside `sizeof`, `typeof` or `_Generic` it assigns temporaries in an operand that is not evaluated, which clang reports under `-Wunevaluated-expression`; a function-like C macro that expands an argument holding one twice assigns its temporaries twice, unsequenced if the expansion is, as with `i++`; `typeof` evaluates an operand of variably modified type a second time; a pointer chain on the left of `=` or before `++`, and `&` on a bit-field or a call at the end of a chain, are reported by the C compiler as not lvalues; a cast to a typedef of `void` does not discard a chain's value."
- Decisions already made, a new bullet after "Named variadic parameters": "- Null-safe access (spec 4.4, 7.4, user decisions 2026-11-21): `a ?? b` takes a pointer `a`, evaluated once, or a `?.` chain written directly before it; `?.` works only on pointers and tests every level auto-deref passes, while `.` never tests; a chain is the postfix sequence after its first `?.`, as in C#, ended by parentheses; it gives a pointer value or null, and any other value only before `??`, after `&`, or thrown away by a statement or `(void)`; giving an address implicitly was rejected; `?.` before a digit lexes as `?`; `??=` is an open question."

### `NOTES.md`

- A feature-table row after the last one:

  ```markdown
  | Null-safe access: `??` and `?.` | [null-safe-access.md](plans/implemented/null-safe-access.md) | `feature/null-safe-access` |
  ```
- "What is left", item 3, a new bullet at its end: "- `??=`, null-coalescing assignment, which is a parse error today."

---

## Potential Challenges

- **Order of temporaries.** A temporary's `typeof` may name earlier temporaries (`typeof_unqual(cove_n6_15_1__->limits)`); `note_temporary` must run after the operands are checked, which the placement in `note_null_tests` (after `check_expr(member->lhs)` in `find_member`) and at the end of `coalesce_type` gives.
- **Diagnostic order.** `coalesce_type` checks the left operand, then the right, then reports its own error; the diagnostics test's line 23 relies on that order.
- **`check_expr` memoization.** `compute_type` runs once per expression, so each temporary is recorded once; do not call `note_temporary` from anywhere that may run twice.
- **`#line` mapping.** Temporaries are written on the statement's own line after `out.sync(stmt->loc)`, so a C error in a `typeof` points at the Cove statement; the closing `}` line needs no sync.
- **`emit_labeled` and declarations.** A declaration right after a label already gets `label ;` ([src/backend/c_statements.cpp:142](src/backend/c_statements.cpp#L142)), so its unbraced temporaries are valid C.
- **clang and `sizeof`.** `sizeof(p ?? q)` makes clang warn about side effects in an unevaluated operand; the run test avoids `sizeof`, and the gap is recorded in `CLAUDE.md`.
- **Interaction with `plans/str-literals.md`** (not yet implemented): it re-runs `conditional_type` after converting `?:` branches. With this plan, `conditional_type` delegates to `branches_type`, which that re-run still reaches. It converts literals in `?:` branches only, not in `??`'s right operand, and adds spec 7.7 while this plan adds 4.4, so the two do not collide.

---

## Critical Files

- [src/backend/c_statements.cpp](src/backend/c_statements.cpp) — the precedent: `RESULTS_TEMPORARY`, `declaration_temporary`, `results_return_text`, and `emit_statement`, `emit_if`, `emit_loop`, `emit_labeled`.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `member_text`, `receiver_text`, `arrow_object`, `unary_text`, `call_text`, `expr_text`.
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp) — `compute_type`, `conditional_type`, `pointer_branch_type`, `member_target`, `find_member`.
- [src/sema/check.cpp](src/sema/check.cpp) — `check_stmt`, `warn_if_discarded`.
- [src/sema/check_results.cpp](src/sema/check_results.cpp) — `check_for_init`, `check_statement_expr`: how statement expressions reach the checker.
- [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp) — `parse_conditional`, `parse_postfix_tail`, `parse_unary`, `parse_cast`.
- [src/lex/lexer.cpp](src/lex/lexer.cpp) — `PUNCTUATORS`, `Lexer::lex_punct`, `Lexer::next`.
- `docs/spec.md` sections 4, 6.1, 7.4 and 8.

---

## Non-Goals

- **`??=`**: deferred by the user to spec section 8.
- **`?[` and `?->`**: C# has `?[`; neither was asked for. `p?.items[i]` already subscripts within a chain.
- **Skipping the temporary for a plain name**, so that `p ?? q` prints `(p ? p : q)`: it would add a case to the printer and the checker for output the C compiler already optimizes to the same code.
- **`??` and `?.` at file scope**, in parameter lists or in other declarations outside bodies: they have no statement to hold a temporary.
- **Checking `&` on a bit-field or a call result in the frontend**: C reports both, as the user's decision asks.
- **Checking in the frontend that an operand of unknown type is a pointer**: Cove leaves such operands to the C compiler everywhere else.
- **Changing the spec's overview list of additions** or the README's opening sentence: earlier features (inlining, named variadic parameters) were not added there either.

---

## Notes

[^c23-meaning]: Spec 7.4 requires a lowering to have the C23 meaning of its construct. Here: `typeof_unqual` does not evaluate an operand that is not variably modified, and a declaration without an initializer runs nothing, so no evaluation moves before the statement. The assignment `t = a` stores `a`'s value in an object of `a`'s own type minus qualifiers, which is the type of `a`'s value after lvalue conversion, so nothing is converted. `&&` and `?:` evaluate their first operand first, with a sequence point, and the rest only when needed (C23 6.5.13, 6.5.15), which is exactly "a failed test skips the rest of the chain". `t ? t : b` has the type spec 4.4 gives `a ?? b`. The braces add only a scope; a jump past a declaration is a constraint violation only for a variably modified type. Moving a `for`'s declaration into the enclosing braces changes only how far its name's scope reaches, which nothing inside those braces can observe. Checked with gcc 13.3 and clang 18.1 under `-std=c2x -pedantic-errors -Werror -Wall -Wextra` on hand-written C of every form in the printer table, including a declaration after a `case` label: both compile and run correctly; only clang reports a temporary assigned inside `sizeof`.

[^why-not-expression]: The options without a declaration all fail one requirement. GNU statement expressions and `a ?: b` are not C23, and the generated C is compiled with `-pedantic-errors`. A compound literal cannot be named twice in one expression, so it cannot hold a value that is then read. Evaluating the operand twice, `(f() ? f() : b)`, breaks the user's "evaluated exactly once". Hoisting the evaluation before the statement breaks short-circuiting: `x && (f() ?? y)` would call `f` when `x` is false.

[^parser-not-checker]: The checker cannot tell reliably: it types a file-scope `auto x = p ?? q;` the first time a body uses `x`, possibly before it reaches the declaration itself, and would then record the temporary on that body's statement. The parser knows syntactically, and pass 2 parses nothing but bodies ([src/parse/parser.cpp:63](src/parse/parser.cpp#L63)).

[^arrow-in-chain]: The user's decision lists `.`, `?.`, calls and subscripts as a chain's parts and says `->` stays plain C. Keeping a `->` after the first `?.` inside the chain, untested, follows both: `p?.a->b` evaluates `t->a->b` only when `p` is not null. Ending the chain at `->` would turn `p?.a->b` into `(p?.a)->b`, a dereference of the null pointer the chain gives when `p` is null. It also costs no code, since `parse_postfix_tail` handles `.` and `->` in one branch.

[^discard-any]: The user's decision allows a `void` chain as a statement and other non-pointer values only with `??` or `&`. This plan also lets a whole expression statement or a `(void)` cast throw away a non-pointer value, such as `p?.size();`, with must-use warning for it as for `p.size();`. Must-use applying "as for `p.m()`" only makes sense where the value can be thrown away, and without this rule a `[[discardable]]` method such as `std::io`'s `write` could not be called through `?.` as a statement. It is also less code: the checker's test is one flag, with no separate `void` case.

---

## Implementation Notes

- **Trigraph in message strings.** The plan's error messages contain `'??'`, whose `??'` is a trigraph that clang reports under `-Wtrigraphs`. The C++ string literals in `NULL_SAFE_PLACEMENT` and the checker's messages write it as `'\?\?'`, which prints the same text.
- **Lexer digit test.** `Lexer::lex_punct` tests `rest.size() > 2 && is_digit(rest[2])` on the remaining text rather than the plan's `peek(2)`, which the lexer does not have; the behaviour is the same.
- **`<vector>`.** `c_printer.h` includes `<vector>` for `temporary_declarations`.
- **Forward declaration.** `chain_text` is declared before `unary_text` in `c_printer.cpp`, which the plan's order (definition after `call_text`) needs.
- **Budget.** `src/` adds 210 code lines (the limit is 210) and 358 lines in all (the limit is 360), after the follow-up and the rebase below.
- **Audit round 1, expression statements are not braced.** The plan wrapped every statement other than a declaration in braces with its temporaries (`[^c23-meaning]`: "braces add only a scope"). A compound literal lives until the end of its enclosing block (C23 6.5.2.5), so the braces ended the life of one in an expression statement, such as `p = q ?? &(T){ 1 };`, and the pointer dangled. Invariant: a temporary's declaration may not introduce a block around a statement whose objects must outlive it. Readers of the rule: `emit_statement` (decides `braced`), `emit_labeled` (a label before a statement with temporaries gets `label ;`, as before a declaration, so the unbraced temporaries are not a label's statement), `emit_statement_body` (a control statement's body is not a block item and keeps its braces), and spec 7.4, CLAUDE.md. `emit_compound` and `emit_labeled` pass `block_item`; every other statement, return and control statements included, is braced as before, which is harmless for them. The destructuring assignment's `{ auto cove_r__ … }` has the same flaw and is outside this plan.
- **Audit round 1, unknown chain values.** `??` after a chain whose value has a type Cove cannot see tests only the chain, as the plan's "Operands whose type Cove cannot see" decided; spec 4.4 rule 6 and CLAUDE.md now say so, since rule 4 read as if the value were tested too. The run test gained the precedence and compound-literal cases.
- **Audit round 2, labels outside blocks.** The round-1 fix made `emit_labeled` write `label ;` before any statement with temporaries, which cut a label that is the body of an `if`, loop or `switch` from its statement. Invariant: the `label ;` form is for a block item only, where the statement after it may be preceded by declarations; a label that is a control statement's body keeps `label` followed by the braced statement. `emit_statement` passes its `block_item` to `emit_labeled`, the only reader. The run test gained a `case` label in a block and as the body of a loop's `switch`.
- **Audit round 2, variably modified types.** An expression statement's unbraced temporary stays in scope to the end of the block, so a `goto` or `case` jumping past one whose operand points to a VLA type is rejected by the C compiler (declarations already behaved so). Recorded as a known gap in spec 7.4 and CLAUDE.md rather than braced, which would bring the compound-literal bug back. The diagnostics test gained a `||` precedence line.
- **Audit round 3, nested labels.** `emit_labeled` gave the statement after a label the `block_item` flag only through the `label ;` branch, so in `case 1: case 2: stmt` the inner label lost it and its statement was braced. The other branch now passes the caller's `block_item` on, so the inner label decides for itself (the same invariant as round 2). The run test has a `case 1: case 2:` pair whose pointer is read afterwards.
- **Follow-up, values thrown away.** The audit's advisories were applied at the user's request. A chain's value was accepted as thrown away only as a whole expression statement or right after `(void)`, so `(p?.close());`, `(void)(p?.close())`, a comma's left operand and a `for`'s third clause rejected it while a `for`'s first clause accepted it. `Parser::throw_away` now marks every place spec 6.1 counts as throwing a value away, through parentheses and commas; a branch of `?:` stays out, since C needs both branches `void` when one is. `warn_if_discarded` visits both operands of `??`, so `p?.size() ?? 0;` warns. To stay in budget, `parse_member` went back into `parse_postfix_tail`, and the lexer's `?.` digit test moved into the punctuator loop. The diagnostics test covers `??` with an array, a function and `nullptr` on its left; the tour's file-scope fragment moved into a function; spec 7.1 gained a row. The extra `#line` after a braced statement stays: the `}` line shifts the C compiler's line count, so the next statement needs it.
- **Rebase onto generics.** Main gained generics (spec 8, open questions moved to section 9) before this branch merged. `conditional_type` there checks its branches with `check_type_parameter_conversion`; that check moved into `branches_type`, which now takes the location, so `??` follows the same rule that a type parameter converts only to itself (spec 8.4). The null tests of `?.` run before the bound-member lookup in `find_member`. The new printer entry `temporary_declarations` let clang-tidy's analyzer reach two paths in main's printer it reported as null dereferences, which cannot happen: `receiver_text` now tests the impl's type for null before spelling it, and `binary_text` tests the operator entry with the callee. The rationale's link to the open questions points at section 9.
