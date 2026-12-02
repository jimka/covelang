---
depends-on: [editor-accuracy-debugger]
budget: "src/: at most 85 code lines of net growth, about 135 in all with comments and blank lines"
---

# AST Structure — Implementation Plan

## Overview

Three places keep text where a later stage needs structure, and each later stage guesses from that text. This plan gives the parser's output the structure once, and the guesses go away:

- **String literals.** `parse_string` joins adjacent literals and string macros into one `Expr::text` ([src/parse/parse_expr.cpp:585](../src/parse/parse_expr.cpp#L585)). So `PRId46` in `printf("%" PRId46 "\n", n)` is never resolved and passes `cove check`, and the checker types a literal by its first character ([src/sema/check_expr.cpp:134](../src/sema/check_expr.cpp#L134)), so `L"ab"` and `PRId64 "x"` have no type. After this plan a concatenation keeps its pieces as child expressions. Each name piece is resolved and checked like any name, and the literal gets the type C gives it.
- **Attributes.** `Attribute` keeps the name as written and its arguments as one string ([src/parse/ast.h:113](../src/parse/ast.h#L113)). So the va_list variant compares raw spellings and keeps `[[gnu::__format__(printf, 1, 2)]]` and `[[__deprecated__]]` ([src/backend/c_printer.cpp:588](../src/backend/c_printer.cpp#L588)), which gcc rejects or warns about. After this plan an attribute has a canonical prefix and name, its spelling for printing, and its arguments one by one.
- **Printed C.** `generic_copy_head` searches its own printed head for the result type and replaces the first match ([src/backend/c_printer.cpp:831](../src/backend/c_printer.cpp#L831)), which can be inside an attribute's string. After this plan `function_base_text` prints the unqualified result itself.

The change touches the parser (`parse_expr.cpp`, `parser.cpp`, `parse_decl.cpp`, `parse_stmt.cpp`, `ast.h`, `ast.cpp`), the resolver and checker (`resolve.cpp`, `check.cpp`, `check_expr.cpp`, `check_macros.cpp`, `collect.cpp`, `types.cpp`, `tests.cpp`, `program.h`) and the backend (`c_printer.cpp`). Spec 2.4, 7.1, 7.6 and 7.7, ARCHITECTURE.md items 2, 4 and 5, and four `.agents/ssot` files change with it.

**Size budget (hard).** `src/`: at most **85 code lines** of net growth, about 135 in all with doc comments and blank lines. Code lines are counted by `## Verification`'s formula; tests and documents are not counted. The estimate is 72.[^budget]

---

## Architecture Decisions

### A concatenation's pieces are child expressions

A string literal of one token stays as it is: `ExprKind::StringLiteral`, its token in `text`, no `args`. A concatenation is an `ExprKind::StringLiteral` whose `args` hold its pieces in order, with an empty `text`. Each piece is a one-token `StringLiteral` or an `ExprKind::Name` with one segment. This follows how a call keeps its arguments as `Expr`s in `args` ([src/parse/ast.h:625](../src/parse/ast.h#L625)), so the walkers that already visit `args` reach the names: dependency collection (`collect_expr_deps`), extract's `operands`, and the index and unused-import passes, which read every `Expr` of the module.[^walkers]

| Source | AST |
|---|---|
| `"abc"` | `StringLiteral`, `text` `"abc"` |
| `"%" PRId64 "\n"` | `StringLiteral`, `args`: `StringLiteral "%"`, `Name PRId64`, `StringLiteral "\n"` |
| `PRId64 "x"` | `StringLiteral`, `args`: `Name PRId64`, `StringLiteral "x"` |

The parser keeps today's rule for what joins: an identifier directly before a literal, or after one on the same line (spec 2.4). It decides nothing about names, which it cannot know.[^line-rule] `literal_text` (`ast.cpp`) gives the C text of a literal for the checker and the printer: the token, or the pieces joined by single spaces, a name as written.

### A name piece must be an object-like macro; the checker says so

After resolution, `Checker::string_literal_type` reads each name piece's binding:

| Piece | Outcome |
|---|---|
| bound to a local, a Cove declaration, a predefined function name (`__func__`, `in_function`), or a C name that is not a macro or is a function-like macro | error at the piece: `'count' cannot join the string literal next to it: only a macro that expands to a string literal can (spec 2.4)` |
| a macro that names a type (`#define u8 unsigned char`) | no Cove type and no error of its own: resolution already reports a type used as a value |
| an object-like macro, or a name nothing binds | joins; the literal's type is asked of libclang (next decision) |

A misspelt `PRId46` binds nothing. Resolution records it like any unknown name, and the C compiler probe reports `'PRId46' is not declared` (spec 2.4 rule 5).

### The literal's type is the one libclang gives its C text

A literal whose pieces are all unprefixed literals is `char[]`, as C23 6.4.5 says, with no question. Any other string literal, a prefixed one or one with a name piece, is asked of libclang the way `Checker::macro_call_type` asks for a macro call's value ([src/sema/check_macros.cpp:96](../src/sema/check_macros.cpp#L96)): `__typeof__((<literal_text>))` in a `__cove_value__` function after the module's C file, through `CReader::ask`. That precedent's snippet moves into a shared `value_snippet(text)`.[^question]

| Literal | Question | Answer |
|---|---|---|
| `"ab" "c"` | none | `char[]` |
| `"%" PRId64` | `__typeof__(("%" PRId64))` | `char[]` |
| `L"ab"` | `__typeof__((L"ab"))` | the target's `wchar_t` array, `int[]` on x86-64 Linux |
| `"x" NAME`, `#define NAME name_buffer` | `__typeof__(("x" name_buffer))` | a problem: error |
| `"at " __FILE__` | `__typeof__(("at " __FILE__))` | `char[]` |

When libclang reports a problem, the literal has no Cove type. Cove reports it as an error at the literal, `C does not read these pieces as one string literal: libclang reports "<problem>" (spec 2.4)`, unless a name piece is uncertain. A piece is uncertain when it binds nothing, so only the C compiler may know it, or when it names a macro that an `#undef` of the file removes on some line, since libclang reads the file to its end. An uncertain literal gets no Cove type and no error.[^uncertain]

### `Str` conversion reads the type

`convert_literal_to_str` converts a string literal whose type is an array of plain `char`, in place of one whose text starts with `"` ([src/sema/check_expr.cpp:862](../src/sema/check_expr.cpp#L862)). So `PRId64 "|"` converts, and `"a" L"b"` and `"a" u8"b"` keep their C meaning (spec 7.7 changes).[^convert]

### An attribute has a canonical name, its spelling and its arguments

`Attribute` gets `spelling`, the name as written with its prefix (`gnu::__format__`), which the printer writes. `prefix` and `name` become canonical: C's `__x__` form is unwrapped in both (`__gnu__::__format__` gives `gnu` and `format`). `args` becomes one string per argument, split at each `,` outside parentheses, as `Parser::macro_pieces` splits a macro call ([src/parse/parse_expr.cpp:408](../src/parse/parse_expr.cpp#L408)), each piece's tokens spelled by `tokens_text`. The splitting moves into `Parser::comma_pieces`, which `macro_pieces` and `parse_attribute` share. `standard_name` is deleted: every comparison reads `name`.[^spelling]

| Written | `prefix` | `name` | `spelling` | `args` |
|---|---|---|---|---|
| `[[gnu::__format__(printf, 1, 2)]]` | `gnu` | `format` | `gnu::__format__` | `printf`, `1`, `2` |
| `[[__deprecated__]]` | empty | `deprecated` | `__deprecated__` | none |
| `[[export("c_name")]]` | empty | `export` | `export` | `"c_name"` |
| `[[x()]]` | empty | `x` | `x` | one empty argument |

Cove's own attributes (`export`, `discardable`, `inline`, `test`, `bench`, `exact`, and the rejected `vector`) are recognised by `spelling` alone, so `[[__export__]]` stays an unknown attribute, as spec 7.1 says today. The va_list variant drops `deprecated` and `sentinel` and rewrites `format`'s last argument to `0` by `name`, whatever the spelling.

### `function_base_text` prints a copy's unqualified result

The rule now in `generic_copy_head` moves into `function_base_text` ([src/backend/c_printer.cpp:871](../src/backend/c_printer.cpp#L871)): when the declarator's result is the group's base itself, a type parameter `T` whose argument in the current copy is qualified, the base prints as `typeof_unqual(<base>)`. `generic_copy_head` then only adds the copy's specifiers and attributes to `function_head`. Every other text that names a copy's result, its return temporaries and a mock adapter's head, gets the same unqualified type.[^base-text]

### The include offset in `guarded` is gone already

The finding about `guarded` searching its printed text for `#include` no longer holds: checked-macro-calls' fix-ups (2026-12-01) removed the split when an `#include` in a body became an error, and `guarded` ([src/backend/emit_c.cpp:444](../src/backend/emit_c.cpp#L444)) now wraps its text whole. This plan does nothing there.

---

## Public API

```cpp
// src/parse/ast.h
struct Attribute {
    std::string prefix;              // canonical: `gnu` for `gnu::` and `__gnu__::`; empty without one
    std::string name;                // canonical: `format` for `format` and `__format__` (C23 6.7.13.1)
    std::string spelling;            // as written, `gnu::__format__`, which the generated C keeps
    std::vector<std::string> args;   // each argument, split at a `,` outside parentheses, as tokens_text spells it
    bool has_args = false;
    Loc loc;
};

/** The C text of a string literal: its token, or its pieces' joined by single spaces, a name as written (spec 2.4). */
std::string literal_text(const Expr &literal);

// removed: std::string_view standard_name(const Attribute &attr);

// src/parse/parser_internal.h (Parser)
/** The token ranges from `_pos`, just after a `(`, to its matching `)`, split at each `,` outside parentheses. */
std::optional<std::vector<MacroPiece>> comma_pieces() const;

// src/program.h (Module)
/** True if an `#undef` of the module removes `macro` on some line of its `.c` (macro_lines). */
bool undefines(const std::string &macro) const;

// src/sema/check_internal.h (Checker)
/** The type of a string literal (spec 2.4): `char[]` for unprefixed literals alone, else libclang's. */
const SemType *string_literal_type(Expr *literal);
```

`value_snippet(const std::string &text)` is a file-local function of `check_macros.cpp`, returning `"void __cove_value__(void) {\n    __typeof__((" + text + ")) *__cove_result__;\n}\n"`.

---

## Internal Structure

`parse_string`, with the rule unchanged:

```cpp
Expr *Parser::parse_string() {
    std::vector<Expr *> pieces;
    uint32_t literal_line = 0;  // the line of the previous piece if it is a literal, else 0

    while (peek().kind == TokenKind::StringLiteral ||
           (at_identifier() && (peek().loc.line == literal_line || peek(1).kind == TokenKind::StringLiteral))) {
        bool literal = peek().kind == TokenKind::StringLiteral;
        literal_line = literal ? peek().loc.line : 0;
        Expr *piece = _ast.make<Expr>(literal ? ExprKind::StringLiteral : ExprKind::Name, peek().loc);
        // a literal piece takes the token's text; a name piece one segment, Ident{text, loc}; then advance()
        pieces.push_back(piece);
    }

    // one literal token is the literal itself; else a StringLiteral at the first piece (or at peek() when there is
    // none, which parse_static_assert reports) whose args are the pieces
}
```

`string_literal_type`, in order:

1. `plain` starts true for a concatenation, and for one token is `text.starts_with('"')`; `uncertain` starts false.
2. For each piece: `check_expr(piece)`. A literal piece keeps `plain` only if its text starts with `"`. A name piece applies the table of the second decision: return unknown for a type macro, report and return unknown for a piece that cannot join, else set `plain = false` and `uncertain |= c_decl == nullptr || _module->undefines(name)`.
3. `plain`: return `_types.array_of(_types.builtin(BuiltinKind::Char))`.
4. No `_program.c_reader`: return unknown.
5. Ask `value_snippet(literal_text(*literal))` with no Cove tags. With no `value` and not `uncertain`, report the libclang error at `literal->loc`. Return `value`, or unknown when there is none.

`parse_attribute`'s arguments:

```cpp
if (accept("(")) {
    attr.has_args = true;
    std::optional<std::vector<MacroPiece>> pieces = comma_pieces();
    // no matching `)`: fail_here("expected ')' to close the attribute's arguments")
    // each piece: attr.args.push_back(tokens_text(piece.begin, piece.end))
    _pos = pieces->back().end;
    expect(")", "to close the attribute's arguments");
}
```

---

## Ordered Implementation Steps

Work in `.worktrees/ast-structure` on `feature/ast-structure`, from the tip of `feature/editor-accuracy-debugger`. Steps 1 to 3 must land together before `make` builds again; build with `make` after step 3 and after each later step. Bracketed numbers are each step's estimated share of the budget, in net code lines.

1. **The AST** ([src/parse/ast.h](../src/parse/ast.h), [src/parse/ast.cpp](../src/parse/ast.cpp)) [+4]:
    - `Attribute` as in `## Public API`. Delete `standard_name` (ast.h:133, ast.cpp:42).
    - `find_attribute` and `is_cove_attribute` (ast.cpp:27, 37) compare `attr.spelling` with the bare name and drop the `prefix.empty()` test. Update their doc comments: Cove's attributes have one spelling.
    - `Expr::text`'s comment (ast.h:632): the token of a literal, empty for a concatenation, whose pieces `args` holds (`## Architecture Decisions`). Add an `args` comment: a call's arguments, or a string literal's pieces.
    - Add `literal_text`.
    - Check: `grep -rn 'standard_name' src/ --include=*.h` gives nothing.

2. **The parser** ([src/parse/parse_expr.cpp](../src/parse/parse_expr.cpp), [src/parse/parser.cpp](../src/parse/parser.cpp), [src/parse/parser_internal.h](../src/parse/parser_internal.h)) [+25]:
    - Add `Parser::comma_pieces` from the loop of `macro_pieces` (parse_expr.cpp:408) without the `none` rule. `macro_pieces` calls it and applies `none` to its result: no pieces for `F()` of a macro without parameters.
    - Rewrite `parse_string` (parse_expr.cpp:580-597) as `## Internal Structure` shows; its doc comment says the literal is one token or a concatenation of pieces in `args`, with the rule unchanged.
    - `parse_attribute` (parser.cpp:839): a local `unwrapped(std::string_view)` strips `__x__` as `standard_name` did. Take the first name into `spelling` and `name = unwrapped(spelling)`. After `::`, the first name becomes `prefix = unwrapped(...)`, `spelling` gains `"::" + second`, and `name = unwrapped(second)`. The checks at lines 857 and 862 compare `attr.spelling` with `"vector"` and `"exact"`. Line 868 tests `!contains(C23_ATTRIBUTES, attr.name)`, and its message names `attr.spelling`. Replace the `skip_balanced` argument loop (lines 874-882) with `## Internal Structure`'s.
    - Check: `grep -n 'skip_balanced' src/parse/parser.cpp` still finds its other uses, and `grep -rn 'attr.args +=' src/` gives nothing.

3. **Attribute readers** [−4]:
    - [src/parse/parse_stmt.cpp:35](../src/parse/parse_stmt.cpp#L35): erase by `attr.spelling == "inline"`.
    - [src/parse/parse_decl.cpp:697](../src/parse/parse_decl.cpp#L697) and [src/backend/c_printer.cpp:862](../src/backend/c_printer.cpp#L862): push `{.name = "maybe_unused", .spelling = "maybe_unused"}`.
    - [src/sema/tests.cpp:156](../src/sema/tests.cpp#L156): `!attr.has_args && (attr.spelling == "test" || attr.spelling == "bench")`. Line 238: `BLOCKING_ATTRIBUTES` against `attr.name`.
    - [src/sema/types.cpp:918](../src/sema/types.cpp#L918) `vector_attribute`: `attr.prefix == "gnu" && attr.name == "vector_size"`. `vector_attribute_type` (line 955) counts `attr.args.size() == 1 ? attr.args[0] : ""`, and its second message prints `attr.args[0]`, which a valid count guarantees.
    - [src/sema/collect.cpp:96](../src/sema/collect.cpp#L96) `export_name`: `std::string args = attr->args.size() == 1 ? attr->args[0] : "";`.
    - [src/backend/c_printer.cpp](../src/backend/c_printer.cpp) `va_variant_attributes` (line 588): erase by `attr.name`, which is canonical, and `if (attr.name == "format" && attr.args.size() == 3) { attr.args.back() = "0"; }`. Its doc comment says "however spelled". `attributes_text` (line 647): the cleanup test is `attr.name == "cleanup" && attr.args.size() == 1 && mocks.c_functions.contains(attr.args[0])`, with `attr.args[0]` in the message. The text is `attr.spelling`, then the arguments joined by `", "` in parentheses when `has_args`.
    - Check: `grep -rnE 'attr(ibute)?\.args\b[^.[]' src/` shows only vector and string uses; `make` builds.

4. **Module** ([src/program.h:156](../src/program.h#L156), [src/sema/collect.cpp:614](../src/sema/collect.cpp#L614)) [+4]: add `Module::undefines` beside `undefining_line`, true if any of `macro_lines[macro]` is an `#undef`. `ModuleTypeOracle::macro_roles` uses it in place of its `undoes` lambda (lines 617-622).

5. **The resolver** ([src/sema/resolve.cpp](../src/sema/resolve.cpp)) [+4]:
    - `resolve_expr` (line 1370): after `if (expr->kind == ExprKind::Call) { resolve_call_arguments(expr); }` add an `else` that resolves each of `expr->args`, a string literal's pieces. A `Name` piece then goes through `resolve_value_name`, so it binds a C macro, a local or a Cove name, or becomes an Unknown finding for the C compiler probe.
    - `resolve_group`'s `StaticAssert` branch (line 167): also `resolve_expr(group->assert_message)`, inside the same `Printed::InPlace` exchange.

6. **The checker** ([src/sema/check_macros.cpp](../src/sema/check_macros.cpp), [src/sema/check_expr.cpp](../src/sema/check_expr.cpp), [src/sema/check.cpp](../src/sema/check.cpp), [src/sema/check_internal.h](../src/sema/check_internal.h)) [+34]:
    - `check_macros.cpp`: add `value_snippet` in the anonymous namespace. `macro_call_type` (line 110) builds its snippet as `question.declarations + question.definitions + value_snippet(text)`.
    - Add `Checker::string_literal_type` after `macro_call_type`, as `## Internal Structure` lists, with the two messages of `## Architecture Decisions` word for word. Its doc comment states the outcomes table.
    - `compute_type` (check_expr.cpp:134): `case ExprKind::StringLiteral: return string_literal_type(expr);`. Leave `CharLiteral` as it is (`## Non-Goals`).
    - `convert_literal_to_str` (check_expr.cpp:874): the condition is `expr->kind == ExprKind::StringLiteral && expr->sem->kind == SemKind::Array && expr->sem->base->kind == SemKind::Builtin && expr->sem->base->builtin == BuiltinKind::Char`. Its callers check the literal first, so `sem` is set.
    - `check_group`'s `StaticAssert` branch (check.cpp:70): also `check_expr(group->assert_message)`.
    - [src/parse/parse_decl.cpp:268](../src/parse/parse_decl.cpp#L268): `parse_static_assert` reports a missing message when `text.empty() && args.empty()`, so a concatenated message stays valid.
    - Check: `grep -n "text.starts_with('\"')" src/sema/check_expr.cpp` gives nothing.

7. **The printer** ([src/backend/c_printer.cpp](../src/backend/c_printer.cpp)) [−7]:
    - `str_literal_text` (line 27) uses `std::string text = literal_text(*literal);` in both places. `expr_text`'s `StringLiteral` case (line 920) prints `literal_text(*expr)` when not converted. The pieces print no line marks of their own.
    - `function_base_text` (line 871) takes the `typeof_unqual` rule from `generic_copy_head` (lines 836-845): for a base that is `TypeKind::Named` with a type parameter whose `active_instances().type_argument` has qualifiers, and `function.type->base == base`, return `"typeof_unqual(" + base_type_text(base, 0) + ")"`. Move the comment with it. Outside a copy `type_argument` is null, so nothing else changes.
    - `generic_copy_head` returns `copy_attributes(always) + function_head(function, specifiers, name)`.
    - Check: `grep -n 'head.replace\|head.find' src/backend/c_printer.cpp` gives nothing.

8. **Tests** (`## Expected Behaviour` gives each row):
    - `tests/diagnostics/string_pieces/`: `main.cove`, `pieces.h` and `expected.txt`.
    - `tests/run/string_pieces/` and `tests/run/attribute_spellings/`: `main.cove` and `expected.txt` each.
    - A row in `tests/project/test_index.sh`.
    - Before the code changes, run each new test at the base to see it fail as `## Expected Behaviour` says. Write each `expected.txt` from the fixed compiler's output only after checking every line against `## Expected Behaviour`. A libclang reason is kept in libclang's words.

9. **Documents** (`## Documentation Impact`). Then `make test` through the guarded wrapper, once.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/diagnostics/string_pieces/main.cove` |
| Create | `tests/diagnostics/string_pieces/pieces.h` |
| Create | `tests/diagnostics/string_pieces/expected.txt` |
| Create | `tests/run/string_pieces/main.cove` |
| Create | `tests/run/string_pieces/expected.txt` |
| Create | `tests/run/attribute_spellings/main.cove` |
| Create | `tests/run/attribute_spellings/expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/parsing.md` |
| Modify | `.agents/ssot/named-variadic-parameters.md` |
| Modify | `.agents/ssot/string-literals-as-str.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

**Diagnostics**, `tests/diagnostics/string_pieces/`, through `cove emit`. `pieces.h` holds `extern char name_buffer[8];` and `#define NAME name_buffer`. `main.cove` imports `stdio.h`, `inttypes.h` and `pieces.h`, defines `#define FMT() "x"`, and in `main` with locals `long n` and `int count`:

| Line | Expected | Today |
|---|---|---|
| `printf("%" PRId46 "\n", n);` | error at `PRId46`: `'PRId46' is not declared` (the C compiler probe's message) | nothing |
| `printf("%d\n" count);` | error at `count`: `'count' cannot join the string literal next to it: only a macro that expands to a string literal can (spec 2.4)` | nothing |
| `printf("a" FMT);` | the same error, at `FMT` | nothing |
| `printf("x" NAME);` | error at `"x"`: `C does not read these pieces as one string literal: libclang reports "…" (spec 2.4)`, with libclang's text | nothing |
| `printf("%ls", u"a" L"b");` | the same error, with libclang's text about the two prefixes | nothing |
| `printf("%" PRId64 "\n", n);` | nothing | nothing |

**Run**, `tests/run/string_pieces/main.cove`, compiled with the strict C flags. It imports `std::io`, `std::string { Str }`, `inttypes.h` and `string.h`, and prints `1 1 1` then `3`:

- `Str after = PRId64 "|";` converts, `after.len == strlen(PRId64) + 1`. Today it is C's array, and the C compiler rejects the initializer.
- `Str before = "%" PRId64;` converts, `before.len == strlen(PRId64) + 1`.
- `Str place = "at " __FILE__;` converts, `place.len > 3`: libclang types `__FILE__`.
- `sizeof(L"ab") / sizeof(L"ab"[0])` is 3, and Cove types `L"ab"` (hover, below).
- A file-scope `static_assert(sizeof("a" "b") == 3, "a" "b");` compiles.

**Run**, `tests/run/attribute_spellings/main.cove`, compiled with the strict C flags, prints `4`. Each line below fails the strict C compile today:

- `[[gnu::__format__(printf, 1, 2)]] int say(const char *fmt, ...args) { return vprintf(fmt, args); }`, called as `(void)say("%d\n", r);`. Its variant gets `gnu::__format__(printf, 1, 0)`.
- `[[__deprecated__]] void old(const char *fmt, ...args) { (void)vprintf(fmt, args); }`, never called. Its variant has no deprecation, so the wrapper raises no warning.
- `[[__nodiscard__("static typeof(const int) is slow")]] T pass<T>(T v) { return v; }`, called as `int r = pass<const int>(4);`. The copy's head keeps the string as written and returns `typeof_unqual(typeof(const int))`.

**Index**, `tests/project/test_index.sh`, a new block at its end: `source/tag.h` holds `#define TAG "t"`, and `source/main.cove` imports it and declares `const char *s = "x" TAG;` in `main`. `cove check --index` has a `use` line for `TAG` of kind `macro` at `source/tag.h` line 1, column 9: a hover and a go-to-definition target that does not exist today. Match the type column with `[^|]*`.

**Unchanged** (the suite shows it): `"abc"` and `"a" "b"` are `char[]` with no libclang question; `printf("%" PRId64 "\n", n)` prints as written; `[[gnu::format(printf, 2, 3)]]` on a named variadic function still becomes `format(printf, 2, 0)` on the variant; `[[export("c_name")]]`, `[[gnu::cleanup(f)]]`, `[[gnu::vector_size(16)]]`, `[[test]]` and `[[inline]]` behave as before; `[[__export__]]` is still an unknown attribute.

**Manual**: in VS Code, hovering `PRId64` in `"%" PRId64` shows `inttypes.h`'s macro.

---

## Verification

- `make` builds with clang-tidy as the gate.
- `make test` through the guarded wrapper passes, with the three new tests and the index row.
- `grep -rn 'standard_name\|head\.replace' src/` gives nothing.
- Budget: `git diff feature/editor-accuracy-debugger -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l`, minus the same count for `^-` lines, is at most 85. The same count with comments and blank lines is about 135.

---

## Documentation Impact

- **docs/spec.md 2.4** (line 130): replace the bullet with: an identifier directly before a string literal, or directly after one on the same line, is a piece of that literal, which C concatenates once its macros expand: `printf("%" PRId64 "\n", n)`. The piece is resolved like any other name (below), so a misspelt `PRId46` is not declared. One that names a local, a Cove declaration, a predefined function name such as `__func__`, a C function, variable or constant, or a function-like macro is an error, `'count' cannot join the string literal next to it: only a macro that expands to a string literal can`. A literal of unprefixed literals alone is a `char` array. Any other has the type libclang gives it after the module's C file, since a prefix's type depends on the target: `L"ab"` is an array of the target's `wchar_t`. Pieces that C does not read as one literal, as a macro that expands to a variable or literals with two different encoding prefixes, are an error that gives libclang's reason. A literal with a piece libclang does not know, which the C compiler is asked about (rule 5 below), or with a macro that an `#undef` of the file removes on some line, has no Cove type.
- **docs/spec.md 7.1** (line 640): the row reads "An attribute without a prefix is one of C23's or one of Cove's (…); a C attribute's name and prefix may also be spelled `__name__`, as `[[__gnu__::__format__(…)]]`, and Cove's only as written".
- **docs/spec.md 7.6** (line 826): "except `deprecated` and `gnu::sentinel`, however spelled, which stay on the function", and "`gnu::format(printf, 2, 3)`, also spelled `__format__`, which becomes `gnu::format(printf, 2, 0)`".
- **docs/spec.md 7.7** (line 857): "A literal converts when it is a `char` array (2.4): its pieces have no encoding prefix and its string macros expand to none, so `"%" PRId64` and `PRId64 "\n"` convert. The `u8`, `u`, `U` and `L` forms, a literal with such a piece, and one with no Cove type (2.4) keep their C meaning."
- **ARCHITECTURE.md item 2**: the sentence on string pieces becomes "…is a `Name` piece of that literal, which keeps its pieces in `Expr::args` (`parse_string`; `literal_text` gives its C text)". The attribute clause "by `standard_name`, which unwraps `__name__`" becomes "by `Attribute::name`, canonical with `__name__` unwrapped in name and prefix, while `Attribute::spelling` keeps what the generated C prints and `Attribute::args` each argument, split by `comma_pieces`, which `macro_pieces` shares". **Item 4**: after the `macro_call_type` sentence, add that a string literal with a prefix or a name piece has the type libclang gives its C text (`Checker::string_literal_type`, `value_snippet`), each name piece an object-like macro or a name nothing binds (spec 2.4). `convert_literal_to_str` applies to a `char` array. **Item 5**: the variant's attributes are dropped and rewritten by canonical name; a copy's result `T` with a qualified argument prints as `typeof_unqual(…)` (`function_base_text`).
- **.agents/ssot/parsing.md**: delete the string-macro gap (line 12); a missing `,` before a name is now reported.
- **.agents/ssot/named-variadic-parameters.md**: delete "the variant's attributes are matched by name, so `[[gnu::__format__(…)]]` reaches the variant unchanged and the C compiler reports it;".
- **.agents/ssot/string-literals-as-str.md**: delete the gap clause on `"a" L"b"`. Add `## Plan choices`: "Not the user's; open to change (`plans/ast-structure.md`, 2026-12-02): a literal converts when its type is a `char` array, so `PRId64 "\n"` converts and a literal with a prefixed piece does not". Add a gap: a literal with a piece libclang does not know has no Cove type, so it does not convert and gives no reason, until plan G's reasons.
- **.agents/ssot/c-headers.md**: add a gap: a string literal with a piece naming a macro that an own `#undef` removes on some line has no Cove type, as libclang reads the file to its end, until plan D's macros per place.
- No change to the tour, `docs/from-c.md` (its `printf("%" PRId64 "\n", n)` stays true), `docs/rationale.md` or the README feature list: no feature is added.

---

## Potential Challenges

- **Expressions with a null type.** A piece's `sem` is set because `string_literal_type` checks every piece, literal pieces included, so readers of every `Expr`, as the index, see a type.
- **Extract variable on a piece.** `operands` offers a piece as an extract target. The check of the proposed text then finds `value` bound to a local and refuses the edit, so nothing breaks.
- **libclang's text in `expected.txt`.** It may change with the libclang version; the suite pins libclang 18, as `test_index.sh` already does for its `untyped` lines.
- **Designated initializers for `Attribute`.** `{.name = …, .spelling = …}` must follow the field order: `prefix`, `name`, `spelling`, `args`, `has_args`, `loc`.

---

## Critical Files

- [src/sema/check_macros.cpp:96](../src/sema/check_macros.cpp#L96) `macro_call_type`: the precedent for asking libclang a value's type.
- [src/parse/parse_expr.cpp:408](../src/parse/parse_expr.cpp#L408) `macro_pieces`: the splitting that `comma_pieces` takes over.
- [src/sema/resolve.cpp:696](../src/sema/resolve.cpp#L696) `bind_c_name`, `check_bound` and `resolve_value_name` (line 915): how a piece name binds.
- [src/sema/collect.cpp:614](../src/sema/collect.cpp#L614) `ModuleTypeOracle::macro_roles`: the own-`#undef` rule `Module::undefines` shares.
- [src/backend/c_printer.cpp:817](../src/backend/c_printer.cpp#L817) `function_head` and its callers.
- `docs/spec.md` 2.4, 7.6, 7.7.

---

## Non-Goals

- **Prefixed character constants** (`u'x'`, `L'x'`) stay untyped. Typing them without their value would turn [[exact]]'s honest "cannot tell" into a false error for `u'x'` passed to an `int`, since the constant evaluator reads only unprefixed constants (`single_character`). Their type and value belong together, with plan C's integer model.
- **A string macro piece that ends a line** and is not followed by a literal, `"a: %"` then `PRId64)` on the next line, is still a syntax error, as spec 2.4's line rule says. The parser has no binding to decide it on.
- **`m::NAME` as a piece.** A C macro is visible unqualified, so the parser does not read a qualified piece.
- **A reason for an untyped literal.** A literal with an uncertain piece has no Cove type and no warning where a `Str` is expected. Plan G gives unknown types their reasons.
- **The include offset in `guarded`**: already gone (`## Architecture Decisions`).

---

## Notes

[^budget]: Estimated net code lines: `parse_expr.cpp` 17 (`parse_string` 12, `comma_pieces` 5); `parser.cpp` 8 (spelling and `unwrapped` 6, arguments 2); `ast.h` 1 and `ast.cpp` 3 (`literal_text` 9, less `standard_name` 6); `program.h` 6 and `collect.cpp` −2 (`undefines`); `resolve.cpp` 4; `check_macros.cpp` 31 (`string_literal_type` 28, `value_snippet` 4, less 1 in `macro_call_type`); `check_expr.cpp` 1; `check.cpp` 1; `check_internal.h` 1; `c_printer.cpp` −7 (`generic_copy_head` −9, `va_variant_attributes` −2, `function_base_text` +4, the argument join +1, `str_literal_text` +1, less 2 elsewhere); `types.cpp`, `tests.cpp`, `parse_stmt.cpp`, `parse_decl.cpp` about 0. About 72; the hard budget leaves 13 for the unexpected.

[^walkers]: A separate `std::vector<StringPiece>` of texts and names was considered. Every walker would need a second loop for it, and the index and unused-import passes, which read `ast.all<Expr>()`, would see the names only if each piece were still an `Expr`. Keeping the pieces in `args` reuses the shape calls already have.

[^line-rule]: The parser could ask its `TypeOracle` whether an identifier is a string macro. But names that only the C compiler or libclang know, `__FILE__` among them, are in no table the parser has. Deciding there would also split one rule between two stages. The parser records what is adjacent; resolution binds the names; the checker decides from the bindings.

[^question]: The coordinator's brief proposed typing a macro piece from its typed-macro record (`CName::type`, `char[3]` for `PRId64`) and the literal from its pieces. That is replaced by one libclang question for the whole literal, a simpler design that is exact in more cases. Piece types cannot say whether a macro typed `char[8]` expands to a string literal or to an array variable, which C cannot concatenate. Nor can they give the element type of `u`, `U` and `L`, which is the target's (`wchar_t` is `int` on x86-64 Linux and `unsigned int` on AArch64 Linux), or tell two prefixes of the same element type apart. libclang concatenates as C does, after expanding the macros. Its answers are cached per C file and snippet in `cove-c-macros.cache`, and std holds only a few such literals. Each name piece's own type is still its typed macro's, through `name_type`, which the index shows on hover.

[^uncertain]: A name nothing binds goes to the C compiler probe after type checking. gcc may know a builtin that clang does not, so libclang's problem is no proof of an error; and a name gcc does not know gets the probe's own "not declared" error. libclang reads a module's C file to its end, so past an own `#undef` of a macro it does not see the macro a piece above the `#undef` names. `ModuleTypeOracle::macro_roles` treats such a macro the same way, and plan D's macros per place can make both exact.

[^convert]: Spec 7.7 converts a literal when its first piece has no prefix, which the text model could see. That converted `"a" L"b"` and `"a" WIDE`, wide in C, which the C compiler then rejected (a gap in string-literals-as-str.md). It also refused `PRId64 "x"`, a `char` string. Reading the type converts exactly the `char` strings. In C23 a `u8` literal is a `char8_t`, that is `unsigned char`, array (C23 6.4.5), whose pointer does not initialize `Str`'s `const char *data` without a warning, so it keeps its C meaning.

[^spelling]: gcc and clang read `__gnu__::` as `gnu::` and `__x__` as `x` for every attribute, which is C23 6.7.13.1's rule for standard attributes extended to the vendors'. The generated C keeps the written spelling, since the `__x__` form exists so that a macro named `x` cannot replace the attribute. Cove's attributes are compared by spelling, so spec 7.1's rule that only C23's attributes take the `__name__` form stays as it is. `comma_pieces` splits at commas outside parentheses only, the C preprocessor's rule. An argument such as `{1, 2}`, which an attribute rarely takes, then splits in two and prints rejoined by `, `, the same C.

[^base-text]: The search in `generic_copy_head` started after the first `"static "` and replaced the first match of the result's text. With `[[deprecated("static typeof(const int) is slow")]]` on the generic, it matched inside the attribute's string, and the return type kept its `const`, which `-Wextra` reports. `function_base_text` is where every head, prototype, return temporary and mock adapter of a copy gets its result type, so the rule placed there needs no search. A return temporary of type `typeof_unqual(…)` is still initialized from the value, as `return` converts it (C23 6.8.6.4).

## Implementation Notes

- **Start point and budget base.** The branch starts at `feature/c-declaration-records` (e593b16), not at `feature/editor-accuracy-debugger`, so the budget is counted against e593b16 with `## Verification`'s formula.
- **`value_snippet` keeps the address line.** c-declaration-records added `__typeof__(&(…)) *__cove_address__;` to `macro_call_type`'s snippet, so the shared `value_snippet` holds both lines, not only `__cove_result__` as `## Public API` wrote. A string literal is an lvalue, so its address line errs only where its value line does, and `string_literal_type` reads only `value` and `problem`.
- **Restructuring: a probe libclang recovered is no answer.** `"x" NAME` with `#define NAME name_buffer` gave no error: for `__typeof__(("x" name_buffer))` libclang reports `expected ')'` but recovers with a valid declaration of type `typeof ("x")`, so `MacroAnswer::value` was `char[2]` and the literal looked typed. `HeaderReader::read_answer` now reads its diagnostics first and takes a probe of `__cove_value__` only when it is valid and no error stands on its line, the rule `declares_at_file_scope` already followed. A declaration of `__cove_stmt__` keeps its type with an error on its line, since that type is written in the macro, not computed from the expression libclang recovered from: `DECLARE_INIT(started, strat() + hits)` still declares an `int` (`tests/diagnostics/macro_calls`). This also makes a macro call whose value line has an error untyped, with libclang's reason, where it had a recovered type. My choice pending the user's review.
- **`maybe_unused`.** `{.name = …, .spelling = …}` fails clang-tidy's `missing-field-initializers`, so the two generated attributes are `emplace_back()` with `name = spelling = "maybe_unused"`.
- **Rebase onto macro-definitions (976dc1d8).** That phase replaced `Module::macro_lines` with per-definition records looked up by `macro_at`, binds a name to the definition in effect where it prints, and asks libclang each question with the module's C file as it stands on a line (`CReader::ask`'s `line`); it also dropped `ModuleTypeOracle::macro_roles`' own-`#undef` rule. So `Module::undefines` is gone, with its commit, which the rebase skipped: `string_literal_type` asks at `literal->loc.line`, as `macro_call_type` asks at its call's line, and a macro piece's binding is the definition in effect there, so a macro that an `#undef` of the file removes on another line is no longer uncertain. The only uncertain piece left is one that binds nothing (`unbound`). `tests/diagnostics/string_pieces` now types `("x" LATE)` above `#undef LATE` as `char[]`, the plan's own-`#undef` gap in `.agents/ssot/c-headers.md` is not added, and spec 2.4 says the literal is asked about as the file stands on its line. Conflicts: `read_answer` keeps macro-definitions' `declared_uses` for `__cove_stmt__` declarations with this branch's diagnostics-first order and no-error-on-the-line rule for value probes; `macro_call_type` keeps the `line` argument with the shared `value_snippet`; spec 2.4's macro bullets and ARCHITECTURE.md's items take macro-definitions' text with this branch's sentences applied to it.
- **Order of `tests/diagnostics/string_pieces`.** `PRId46`'s error is the C compiler probe's, which runs after type checking, so it is the last line of `expected.txt`.
- **`u8` literals (audit round 2).** libclang 18, in C23 mode, types `u8"ab"` as `char[3]`, where C23 6.4.5 and gcc 13 give `unsigned char[3]`, so asking libclang, as the plan said for every prefixed literal, made `u8"ab"` a `char` array that converted to `Str`, against spec 7.7, and gcc then warned about the pointer's signedness. The plan's rule for unprefixed literals alone, which asks nothing, now covers `u8` pieces as well: a literal of unprefixed and `u8` literals alone has C23's type, `char[]`, or `unsigned char[]` with a `u8` piece, neither of which depends on the target; `u`, `U`, `L` and name pieces still go to libclang. What libclang 18 still decides is a literal with a name piece and a `u8` piece, or a macro expanding to a `u8` literal, recorded as a gap in `.agents/ssot/string-literals-as-str.md`. My choice pending the user's review; the alternatives were documenting libclang's type in the spec or requiring a libclang that implements C23's `char8_t`. Invariant: `string_literal_type` asks libclang only for a literal whose type C23 leaves to the target or to a macro; its readers, `convert_literal_to_str` and the index, read `Expr::sem` as before; `tests/diagnostics/string_pieces` pins `u8"ab"` and `"a" u8"b"` as `unsigned char[]`.
- **Audit round 1.** B1, the budget: `attributes_text` joins the arguments with `join_path` (`modules/imports.h`), the backend's existing helper, in place of its own loop; the rule (each argument printed in order, joined by `, `) and its only reader, the printed C, are unchanged. B2, the coverage: `tests/diagnostics/string_pieces` also pins a type macro piece (only resolution's error), `__func__` and a Cove declaration as pieces, `L"ab"`'s Cove type (`int[]` in a `.x` error) and a macro piece above an own `#undef` (no type and no error before the rebase, its definition on its line after it), and `tests/errors/cove_attribute_spelling` pins `[[__export__]]` as an unknown attribute. B3: the decision file cites `plans/implemented/ast-structure.md`.
- **Audit round 3, open at the round cap.** The follow-up review ruled the `u8` finding PARTIAL. (a) A literal with a name piece and a `u8` piece, `PRId64 u8"x"`, is still asked of libclang, which gives `char[]`, so it converts to `Str` although spec 7.7 says a literal with a `u8` piece keeps its C meaning; the reviewer's fix is two lines, `unsigned char[]` after a valid answer whenever a piece is `u8`, which C23 6.4.5 makes the whole literal's prefix. (b) C23's type is gcc 13's but not clang 18's, a C compiler the `-clang` image ships, so for a project built with clang 18 the index shows `unsigned char[]` where the compiled C has `char[3]`. The structural fix is to ask the configured C compiler once per build whether it has C23's `char8_t` (the C compiler probe of `src/backend/c_probe.h`) and type every `u8` literal by its answer, about 10 to 20 lines outside this plan. Neither is made here: the audit stopped at its cap of three rounds, and the choice of whose type a `u8` literal has is the user's.
- **Size.** By `## Verification`'s formula, this branch's own diff against its new base `feature/macro-definitions` (976dc1d8) grows `src/` by 163 − 77 = 86 counted lines, 1 over the budget of 85, and 254 − 112 = 142 lines in all, against the plan's 135. The `u8` rule of audit round 2 is 6 counted lines; the rebase removed `Module::undefines` and its call (about 6); about 20 of the counted lines on each side are `read_answer`'s diagnostics loop moved above its probes. Before the rebase, against e593b16, it was 169 − 80 = 89.
