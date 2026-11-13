---
depends-on: [std-c-bindings]
---

# C Macro Arguments and String Macros — Implementation Plan

## Overview

Make the parser accept two common uses of C macros. The first is a call argument that is a type, as in `va_arg(args, int)`, `offsetof(struct Pair, b)`, `offsetof(Pair, b)` and spec 5.1's own `offsetof(Circle, base.x)` ([docs/spec.md:264](docs/spec.md#L264)). The second is an identifier written next to a string literal, a macro that expands to one, as in `printf("%" PRId64 "\n", x)`. Both lower to C unchanged, except that Cove type names in a type argument print as their C names (`Pair` becomes `main__Pair`).

The change lives in the parser ([src/parse/parse_expr.cpp](src/parse/parse_expr.cpp)), plus one new `ExprKind` handled by the type checker and the C printer. Name resolution and the backend's dependency walk already visit `Expr::type`, so they need no change. The plan also updates spec 2.4, `CLAUDE.md`, the tour, and the `lib/std/README.md` gap note that std-c-bindings added.

**Budget: 25 lines of code in `src/`, about 40 with doc comments and blank lines.** Tests and docs are extra: one run test of about 60 lines.

---

## Architecture Decisions

### A type argument is parsed as a type, `ExprKind::TypeArg`

When a call argument starts a type name, the parser reads a type name and wraps it in a new expression kind, `ExprKind::TypeArg`, with the type in `Expr::type`. Any other argument is an expression, as today. This follows how `sizeof ( type-name )` is parsed and printed: `ExprKind::SizeofType` keeps its operand in `Expr::type` ([src/parse/parse_expr.cpp:214](src/parse/parse_expr.cpp#L214)). Resolution ([src/sema/resolve.cpp:587](src/sema/resolve.cpp#L587)), the type definitions' dependency walk ([src/backend/emit_c.cpp:280](src/backend/emit_c.cpp#L280)) and the printer's `type_text` then treat the type like any other.[^not-raw-tokens]

"Starts a type name" is the existing test `Parser::at_type_name_start(0)`: a type keyword, `Self` used as a type, or a name the parser knows as a type. A local name shadows a type of the same spelling.

| Argument | Read as | Why |
|---|---|---|
| `int`, `char *`, `struct Pair`, `typeof(x)` | type | starts with a type keyword |
| `Pair`, `Circle`, `geo::Point` (Cove types) | type | the type oracle names it a type (pass 2) |
| `size_t`, `va_list` | type | in the stopgap list [src/parse/c_type_names.cpp](src/parse/c_type_names.cpp) |
| `my_t` (a C typedef not in the list) | expression; the name prints as written | unknown names are assumed to come from C |
| `my_t *` | error: `expected an expression, found ')'` | as above, then `*` needs an operand |
| `Point::new()`, `Self::new()` | expression | not a type path |
| `Pair` with a local variable `Pair` in scope | expression | local scopes are searched first |

### Any call may take a type argument; the C compiler rejects one passed to a function

The parser does not try to tell macros from functions. A type argument to a Cove function, `f(int)`, reaches the C compiler, which reports it.[^any-callee]

### A type argument has unknown type

The type checker gives `ExprKind::TypeArg` unknown type and checks the types inside it, exactly as for `sizeof ( type-name )` (`Checker::sizeof_type`, [src/sema/check_expr.cpp:107](src/sema/check_expr.cpp#L107)). A call of an unknown callee already has unknown type and is never must-use, so `va_arg(args, int)` needs nothing more.

### An identifier next to a string literal is a string macro

In `Parser::parse_string`, an identifier directly before or after a string literal is taken as one more piece of the concatenation. The pieces are joined with spaces, as adjacent literals already are (`Expr::text`), and print unchanged.[^string-rule]

| Tokens | Result |
|---|---|
| `"%" PRId64 "\n"` | one string literal, printed `"%" PRId64 "\n"` |
| `"%" PRId64` followed by `,` | one string literal, `"%" PRId64` |
| `GREETING ", world"` | one string literal; the identifier comes first |
| `"a" X Y "b"` | one string literal: `X` follows a literal, `Y` precedes one |
| `"a" X Y)` | error at `Y`: `expected ')' to close the argument list, found 'Y'` |

The literal's type stays as today: an array of `char` when its text starts with `"`, unknown otherwise.

### File scope gets the same rule with what pass 1 knows

There is no separate file-scope handling. At file scope, initializers and `static_assert` are parsed in pass 1, where only the module's earlier declarations and the stopgap list are known. So `static_assert(offsetof(Circle, base.x) == 0);` works after `struct Circle`, and a type declared later or named through a module is read as a value and rejected with `'Later' is a type, not a value`. `sizeof(Later)` at file scope fails the same way today.

### How libclang will fit

The libclang plan builds on this design without undoing it.

- libclang will tell the type oracle which header names are typedefs, replacing the stopgap list. `va_arg(ap, my_t *)` then parses, through the same `at_type_name_start` test.
- libclang knows which names are function-like macros. The type checker could then report a type argument to a function itself, instead of leaving it to the C compiler. `ExprKind::TypeArg` stays as it is.
- libclang knows which object-like macros expand to string literals. The string rule needs no change, because it is unambiguous without that knowledge; libclang could give such a literal its exact type (wide or narrow).
- libclang cannot tell which macro parameter is a member name (`offsetof`'s second), so that gap stays (see `## Non-Goals`).

---

## Internal Structure

`Parser::parse_call_argument`, new in [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp), just after `parse_postfix_tail`:

```cpp
/** A call argument: an expression, or a type name, which only a macro such as `va_arg` accepts (spec 2.4). */
Expr *Parser::parse_call_argument() {
    if (!at_type_name_start(0)) {
        return parse_assignment();
    }

    Expr *arg = _ast.make<Expr>(ExprKind::TypeArg, peek().loc);
    arg->type = parse_type_name(false);

    return arg;
}
```

`parse_type_name(false)` is right because `at_type_name_start` has already decided that the argument is a type.

`Parser::parse_string`, replacing the body at [src/parse/parse_expr.cpp:351](src/parse/parse_expr.cpp#L351):

```cpp
/**
 * Adjacent string literals concatenate; they are kept as separate pieces separated by spaces. An identifier directly
 * before or after a literal is a macro that expands to one, such as `PRId64` (spec 2.4), and is kept as a piece too.
 */
Expr *Parser::parse_string() {
    Expr *literal = _ast.make<Expr>(ExprKind::StringLiteral, peek().loc);
    bool after_literal = false;

    while (peek().kind == TokenKind::StringLiteral ||
           (at_identifier() && (after_literal || peek(1).kind == TokenKind::StringLiteral))) {
        after_literal = peek().kind == TokenKind::StringLiteral;
        literal->text += (literal->text.empty() ? "" : " ") + std::string(advance().text);
    }

    return literal;
}
```

---

## Ordered Implementation Steps

1. **Check the base.** std-c-bindings must be merged into `main` first. Check: `grep -c 'or that sits between string literals' CLAUDE.md` prints `1`, and `grep -c 'Not parsed yet' lib/std/README.md` prints `1`. Run `make`.

2. **[src/parse/ast.h](src/parse/ast.h): add the expression kind.** In `enum class ExprKind`, add `TypeArg` after `AlignofType` ([src/parse/ast.h:399](src/parse/ast.h#L399)), with the doc comment `/** A type name as a call argument, for a macro such as \`va_arg\` (spec 2.4); the type is in \`type\`. */`. Extend the `Expr::text` comment ([src/parse/ast.h:435](src/parse/ast.h#L435)) to: `Literal spelling. Adjacent string literals, and string macros next to them (\`"%" PRId64\`), are joined with spaces, which C concatenates.` Check: `make` now reports the two switches over `ExprKind` that lack the new case (`-Wswitch`), in `check_expr.cpp` and `c_printer.cpp`; steps 3 and 4 add it.

3. **[src/sema/check_expr.cpp](src/sema/check_expr.cpp): type the new kind.** In `Checker::compute_type`, add `case ExprKind::TypeArg:` to the group `SizeofExpr`, `SizeofType`, `AlignofType` ([src/sema/check_expr.cpp:83](src/sema/check_expr.cpp#L83)), which returns `sizeof_type(expr)`. Change the doc comment of `Checker::sizeof_type` ([src/sema/check_expr.cpp:107](src/sema/check_expr.cpp#L107)) to: `` `sizeof`, `alignof` and a type argument have unknown type (`size_t` is a C typedef); the operand is still checked. ``

4. **[src/backend/c_printer.cpp](src/backend/c_printer.cpp): print the new kind.** In `expr_text`, after the `AlignofType` case ([src/backend/c_printer.cpp:421](src/backend/c_printer.cpp#L421)), add `case ExprKind::TypeArg: return type_text(expr->type, "");`. Check: `make` succeeds, clang-tidy included.

5. **[src/parse/parser_internal.h](src/parse/parser_internal.h) and [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): parse type arguments.** Declare `Expr *parse_call_argument();` after `parse_postfix_tail` ([src/parse/parser_internal.h:199](src/parse/parser_internal.h#L199)). Define it as in `## Internal Structure`. In `parse_postfix_tail`, change `call->args.push_back(parse_assignment());` ([src/parse/parse_expr.cpp:266](src/parse/parse_expr.cpp#L266)) to `call->args.push_back(parse_call_argument());`. Check: `grep -n 'parse_call_argument' src/parse/*.cpp src/parse/*.h` shows the declaration, the definition and one call.

6. **[src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): parse string macros.** Replace `Parser::parse_string` as in `## Internal Structure`. In `Parser::parse_primary`, change the condition `tok.kind == TokenKind::StringLiteral` ([src/parse/parse_expr.cpp:308](src/parse/parse_expr.cpp#L308)) to `tok.kind == TokenKind::StringLiteral || (tok.kind == TokenKind::Identifier && peek(1).kind == TokenKind::StringLiteral)`. It must stay before the identifier branch that makes an `ExprKind::Name`. Check: `make`, then `build/debug_checked/cove run` on a file holding `printf("%" PRId64 "\n", x);` prints the value.

7. **Add the run test `tests/run/c_macros/`.** Create `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove run tests/run/c_macros/main.cove --cflag -pedantic-errors --cflag -Werror` prints the expected text, and `build/debug_checked/cove emit tests/run/c_macros/main.cove -d <scratch dir>` writes a `main.c` containing `va_arg(args, main__Pair)` and `offsetof(struct main__Circle, base.y)`.

8. **Update spec 2.4 ([docs/spec.md:59](docs/spec.md#L59)).** After the bullet "Macros are a C feature, not a Cove one. …", add:

   ```
   - A call's argument may be a type name, for function-like macros that take one: `va_arg(ap, int)`, `offsetof(struct Pair, b)`. A type argument is written and lowered like any other type, so a Cove type prints as its C name. Passing a type to a function is an error, which the C compiler reports.
   - An identifier directly before or after a string literal is a macro that expands to a string literal and joins the concatenation: `printf("%" PRId64 "\n", n)`.
   ```

   Leave spec 5.1's `offsetof(Circle, base.x)` line ([docs/spec.md:264](docs/spec.md#L264)) as it is; it is now true.

9. **Update `CLAUDE.md`.**
   - Architecture item 2 ([CLAUDE.md:18](CLAUDE.md#L18)): after the sentence ending "an ordinary member group marked `DeclGroup::is_compose`.", add: "A call argument that starts a type name is `ExprKind::TypeArg`, for macros such as `va_arg` (spec 2.4), and an identifier next to a string literal is a piece of that literal, a string macro such as `PRId64`."
   - Known gaps: replace the sentence "A macro whose argument is a type (`va_arg`, `offsetof`) or that sits between string literals (`"%" PRId64`) does not parse." with: "A call argument is read as a type only when it starts with a type keyword or a name known to be a type, so a C typedef missing from `src/parse/c_type_names.cpp` works alone (`va_arg(ap, my_t)`) but not with a declarator (`va_arg(ap, my_t *)`). At file scope, where pass 1 knows only the module's earlier declarations, a type declared later or named through a module is read as a value and rejected, in `sizeof(Later)` as in `offsetof(Later, x)`. A member name in a macro argument resolves like any other name, so `offsetof(Pair, b)` with a module-level `b` prints that variable's C name, and the C compiler reports the mistake."

   Check: `grep -c 'does not parse' CLAUDE.md` prints `0`.

10. **Update `lib/std/README.md`.** Delete the sub-bullet that starts "Not parsed yet: macros that take a type" and its two continuation lines. Check: `grep -c 'Not parsed yet' lib/std/README.md` prints `0`.

11. **Update `docs/tour.md`.** At the end of the "Calling C from Cove" bullet ([docs/tour.md:317](docs/tour.md#L317)), add: "Macros are used as in C, including those that take a type or expand to a string: `va_arg(args, int)`, `offsetof(Circle, base.x)`, `printf("%" PRId64 "\n", n)`."

12. **Run `make test`.** Every test passes, `run/c_macros` included. Run `git diff --stat main -- src` and check the total of added lines in `src/` is at most about 40.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/run/c_macros/main.cove` |
| Create | `tests/run/c_macros/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `lib/std/README.md` |

---

## Expected Behaviour

The lowering, for a module `main` (the test file):

| Cove | Generated C |
|---|---|
| `va_arg(args, int)` | `va_arg(args, int)` |
| `va_arg(args, Pair)`, with `typedef struct { … } Pair;` | `va_arg(args, main__Pair)` |
| `offsetof(struct Circle, r)` | `offsetof(struct main__Circle, r)` |
| `offsetof(Circle, base.y)` | `offsetof(struct main__Circle, base.y)` |
| `printf("%" PRId64 " %" PRIx64 "\n", big, big)` | unchanged |
| `puts(GREETING ", " WORLD)` | unchanged |

`tests/run/c_macros/main.cove` (unit-testable through `make test`). A hand-lowered copy was compiled with clang under `-std=c23 -pedantic-errors -Werror -Wall` and prints the expected output.

```
// C macros whose arguments the parser reads as C does: type arguments and string macros (spec 2.4).
import c "stdio.h";
import c "stdarg.h";
import c "stddef.h";
import c "inttypes.h";

#define GREETING "hello"
#define WORLD "world"

struct Shape { float x; float y; }
struct Circle { compose Shape base; float r; }
typedef struct { int a; int b; } Pair;

// At file scope a type declared earlier in the module is a type argument too; this is spec 5.1's example.
static_assert(offsetof(Circle, base.x) == 0);

// va_arg takes each argument's type: a builtin type here, a Cove typedef below.
int sum(int n, ...) {
    va_list args;
    va_start(args, n);
    int total = 0;

    for (int i = 0; i < n; i++) {
        total += va_arg(args, int);
    }

    va_end(args);

    return total;
}

int sum_pairs(int n, ...) {
    va_list args;
    va_start(args, n);
    int total = 0;

    for (int i = 0; i < n; i++) {
        Pair p = va_arg(args, Pair);
        total += p.a + p.b;
    }

    va_end(args);

    return total;
}

int main() {
    printf("%d\n", sum(3, 1, 2, 3));                                           // 6
    printf("%d\n", sum_pairs(2, (Pair){ 1, 2 }, (Pair){ 3, 4 }));               // 10

    // offsetof sees the C layout: a composed field's members are reached through its name (spec 5.1).
    printf("%zu %zu\n", offsetof(struct Circle, r), offsetof(Circle, base.y)); // 8 4
    printf("%zu\n", offsetof(Pair, b));                                        // 4

    // A macro next to a string literal joins the concatenation.
    int64_t big = 9000000000;
    printf("%" PRId64 " %" PRIx64 "\n", big, big);                             // 9000000000 218711a00
    puts(GREETING ", " WORLD);                                                 // hello, world

    return 0;
}
```

`tests/run/c_macros/expected.txt`:

```
6
10
8 4
4
9000000000 218711a00
hello, world
```

Cases checked by hand (manual; the first three depend on the C compiler's wording or are documented gaps):

| Program | Result |
|---|---|
| `int f(int x) { … }` and `f(int)` | the C compiler reports an error at the call's `#line` position |
| `va_arg(ap, my_t *)`, `my_t` a C typedef not in the stopgap list | `expected an expression, found ')'` |
| `int b = 3;` at file scope, then `offsetof(Pair, b)` | prints `offsetof(main__Pair, main__b)`; the C compiler reports no member `main__b` |
| `static_assert(offsetof(Later, v) == 0);` before `struct Later { int v; }` | `'Later' is a type, not a value` |
| `"a" X Y)` in an argument list | `expected ')' to close the argument list, found 'Y'` |
| every existing test | passes unchanged |

---

## Verification

- `make` builds with clang-tidy clean.
- `make test` passes, including `run/c_macros`.
- `grep -n 'TypeArg' src -r` shows the enum member, `parse_call_argument`, the checker case and the printer case only.
- `git diff --stat main -- src` stays within the budget (about 40 added lines).
- The hand checks in `## Expected Behaviour`, run with `build/debug_checked/cove emit` on scratch files.

---

## Documentation Impact

- Spec 2.4 gains two bullets (step 8). Spec 5.1's `offsetof(Circle, base.x)` becomes correct without an edit.
- `CLAUDE.md`: architecture item 2 and the known gaps (step 9).
- `lib/std/README.md`: the "Not parsed yet" note goes (step 10). Its workaround advice (`vprintf`, `%lld` casts) goes with it.
- `docs/tour.md`: one sentence in section 7 (step 11).

---

## Potential Challenges

- **`-Wswitch` on the new enum member**: the build fails until both switches over `ExprKind` have the case; steps 2 to 4 add them together before the next build is expected to pass.
- **`at_type_name_start` in pass 1** has no oracle, so a file-scope type argument works only for types already declared in the module; this is the documented gap, not a bug to fix.
- **A missing `;` after a string literal** now swallows a following identifier, so `char *s = "a"` followed by `x = 1;` on the next line reports the error at `=` instead of at `x`. The message still points at the right line.

---

## Critical Files

- [src/parse/parse_expr.cpp:214](src/parse/parse_expr.cpp#L214) — `parse_sizeof`, the precedent for an expression that holds a type name.
- [src/parse/parser.cpp:274](src/parse/parser.cpp#L274) — `at_type_name_start` and `path_names_type`, which decide what is a type.
- [src/sema/collect.cpp:450](src/sema/collect.cpp#L450) — `ModuleTypeOracle::names_type`, what pass 2 knows.
- [src/sema/check_expr.cpp:45](src/sema/check_expr.cpp#L45) — `compute_type` and `sizeof_type`.
- [src/backend/c_printer.cpp:383](src/backend/c_printer.cpp#L383) — `expr_text`.
- [src/sema/resolve.cpp:576](src/sema/resolve.cpp#L576) — `resolve_expr`, which already resolves `Expr::type`.
- [tests/run/unknown_types/main.cove](tests/run/unknown_types/main.cove) — the existing run test for names and macros from C.
- [docs/spec.md:54](docs/spec.md#L54) — spec 2.4.

---

## Non-Goals

- **Member names in macro arguments** (`offsetof`'s second argument) get no special treatment. They resolve like any name, so one that matches a module-level Cove name prints as its C name; a known gap, and libclang cannot tell either.
- **Promoted names in `offsetof`**: `offsetof(Circle, x)` stays a C compiler error; spec 5.1 already says to write `base.x`.
- **A Cove-side error for a type passed to a function**: left to the C compiler; libclang can sharpen it later.
- **Other macro argument shapes**: a bare operator, a statement, or a brace block after a macro call (`FOREACH(x, list) { … }`) still do not parse.
- **Later-declared or module-qualified types at file scope**: the same pass-1 gap `sizeof` has today.
- **The clash between an import binding and a C name** (`import …::time;` blocks `time()`): deferred by the user.

---

## Notes

[^not-raw-tokens]: Passing a macro call's argument tokens through to C unchanged was considered and rejected. Cove type names are mangled: `Pair` prints as `main__Pair` and `Circle` as `struct main__Circle`, so `va_arg(args, Pair)` copied as written fails in C. Expression arguments also need Cove's lowering: a mangled module-level name (`b` is `main__b`), auto-deref on `.`, method calls such as `MAX(v.len(), 1)`. Parsing the argument as a type keeps every one of these, at the cost of one expression kind.

[^any-callee]: In C an expression can never start with a type keyword or a type name, except inside parentheses (a cast or compound literal), which this rule does not touch. So reading a type in argument position never changes the meaning of a valid program, and the parser need not know the callee. The pass-2 oracle knows only which names are types; teaching it Cove's value names to reject `f(int)` earlier would add code for a mistake the C compiler already reports, at the right line through `#line`. The checker leaves other C-visible mistakes to the C compiler the same way, such as `->` on a non-pointer (`Checker::member_target`, [src/sema/check_expr.cpp:368](src/sema/check_expr.cpp#L368)).

[^string-rule]: In C an identifier can never directly precede or follow a string literal in an expression, because a primary expression is followed by an operator or punctuator. So the rule only accepts programs that were rejected before. After preprocessing, the macro is a literal and C concatenates it with its neighbours, so printing the pieces unchanged is the C meaning. Types: a macro that expands to a wide literal (`L"…"`) would make the whole concatenation wide while the checker still says `char` array; nothing in the lowering depends on a string literal's element type.

---

## Implementation Notes

- **Missing `;` after a string literal.** `## Potential Challenges` says that `char *s = "a"` followed by `x = 1;` reports the error at `=` and still at the right line. In fact Cove accepts it: `x` joins the literal as a string macro and the statement ends at the next `;`, so the C compiler reports the mistake, at the declaration's `#line` position (the literal's line) rather than the line holding `x`. A missing comma, `printf("%d\n" x)`, is likewise left to the C compiler. This follows from the accepted rule that any identifier next to a string literal is a string macro, so the code follows the plan, and the gap is recorded in `CLAUDE.md`'s known gaps instead. Later (2026-11-13) the user chose to narrow the rule: an identifier after a literal joins it only on the same line, so this case is Cove's own error again; the missing comma is still left to the C compiler.
- **Comment wrapping.** The `Expr::text` and `Checker::sizeof_type` doc comments in steps 2 and 3 are wrapped to fit the 120-column lines the sources use; the wording is the plan's.
