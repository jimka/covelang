# Supported C — Implementation Plan

## Overview

The spec stops saying "C23 plus Cove's features". It says instead which C a `.cove` file holds, as a fixed list, in a new spec section 7.1 **Supported C**. Every construct not on the list is an error at its token or line. The error names the form to write, or says there is none. C headers read through `import c` stay full C, and so does a header macro's expansion.

The work has four parts:

1. **Reject the constructs the list leaves out:**
    - at the lexer, for any line, also one the build skips: rejected words, directives, digraphs, non-ASCII bytes, literals;
    - in the parser, for GNU and K&R forms and declaration shapes;
    - in the checker, for variable-length arrays and redundant file-scope redeclarations.
2. **Delete the support only the rejected forms needed:** `_Generic`, `register`, `_Noreturn`, the decimal floating types, parenthesized declarator names, `gnu::cleanup`'s mock check, `[*]`, and the merge of redeclarations.
3. **Delete a file's own `#include`.** This is the larger deletion:
    - the directive places and the misplaced-include check;
    - the TooEarly, OwnLineInHeader and UndefinedMacro findings;
    - `read_macros`' point markers and the per-line macro records;
    - `MacroScope` and its Code/Types split;
    - the move of preprocessor lines to the top of the `.c`;
    - the `csee` index lines;
    - the copy blocker's own-include case;
    - the five known gaps that go with them.

   A file's own preprocessor lines no longer enter libclang's reading at all. After this plan they are `#if` lines, which the C compiler decides first, and `#error`, `#warning` and `#pragma` lines, which change no name or macro.
4. **Update the spec, documents, tests and decisions.**

Every path and line number below is as on `main` at 173429f1.

**Size budget (hard), in `src/`, counted by `## Verification`'s size formula; tests, documents and `editors/` are not counted:**[^budget]

- **removed: at least 650 lines**, comments and blank lines included;
- **added: at most 330 lines**, comments and blank lines included, of which **at most 230 code lines**;
- **net: at most −320 lines.**

---

## Decisions Made by the User

All of 2026-12-03:

- **The list approach.** The spec states the supported C as a positive list. The list replaces "C23 plus" and the table of differences from C23.
- **`#include` is an error in a `.cove` file.** The message says to use `import c`, and to put a conditional include (`#ifdef _WIN32`, `__has_include`) in a C header that the module imports. The positional own-`#include` machinery is deleted, about 400 lines, with its five known gaps. The user agreed that a mid-file include is an edge case. A C header plus `import c` meets the conditional and private needs.
- **The other open rows follow the coordinator's recommendations:**
    - `#pragma` is kept **inside function bodies** and passed to C; at file scope, among declarations, it is an error (revised after planning, see below);
    - redundant file-scope redeclarations (repeated prototypes, tentative definitions, `extern` before a definition) are rejected;
    - `_Float16`, `__bf16`, `__float128` and `_FloatN` are kept, as names only the compiler knows;
    - `__int128` is kept, by the earlier user decision of 2026-11-26;
    - variable-length arrays and variably modified types, `[*]` included, are rejected;
    - non-ASCII bytes in identifiers are rejected, until a later Unicode identifiers plan;
    - `??=` is left off the list without deciding it, as spec section 9 keeps it open.
- **VLAs:** "Never guess a run-time length from a constant Cove does not evaluate."
- **Process:**
    - one review round, in which only silent, wrong or misleading output, or a regression, on code people actually write blocks;
    - every skipped item is a one-line known gap in `.agents/ssot/`;
    - deleting is preferred to adding.

**Revisions after planning (user, 2026-12-03, "Continue with recommendations"), which override this plan's text where they differ:**

1. **A `#pragma` at file scope is an error.** Among declarations it does not reach what Cove prints into the types header, the module's header or generic copies, so `#pragma pack` around a struct silently changes nothing. The message points to `[[gnu::packed]]` and `[[gnu::aligned(n)]]` for layout, and to `cflags` for diagnostics. A `#pragma` inside a function body (OpenMP, `GCC unroll`, a diagnostic pragma) stays and is passed to C. The implementer confirms that a body's pragma travels with the body into `inline` and generic copies. If it does not, the pragma is an error in such a function too, and never silently dropped. Every test migration and Expected Behaviour row above that uses a file-scope `#pragma` as "a kept preprocessor line" uses a file-scope `#if 1` … `#endif` pair, or a `#pragma` inside a body, instead. The ssot gap about file-scope placement becomes the decision.
2. **A header macro that folds a `const` variable** (`#define N (n + 0)` with `static const int n = 4;`) counts as a constant length, so a VLA made that way is not reported. It is recorded as a known gap, not fixed: it is rare, and the program still works.
3. **The `CLAUDE.md` edits this plan lists are approved.**

The keep and reject rows of `research/supported-c.md` are the coordinator's proposals, adopted with the changes in [Addendum: Rows changed from the report](#addendum-rows-changed-from-the-report). Everything else here is plan choices.

---

## Architecture Decisions

### Rejections by the earliest stage that can recognise the form

Each rejection goes where its form is first recognisable, as `u8` literals and `#define` lines already are.[^precedent]

| Stage | Sees | Rejects |
|---|---|---|
| Lexer, `Lexer` methods | characters, on every line | digraphs, non-ASCII bytes and universal character names outside literals and comments, a backslash-newline outside a preprocessor line, a `//` comment that ends in `\` |
| Lexer, `report_unsupported_tokens` | tokens, on every line | rejected words, preprocessor lines other than the kept ones, malformed numbers, multi-character constants, `u8` literals |
| Parser | grammar, on kept lines | GNU and K&R forms, declaration shapes, attributes that change a type |
| Checker | names and types | variable-length arrays, redundant redeclarations |

A rejection at the lexer applies to a line the build skips too. That is the rule `#define` already follows, since the file is the same in every build. The lexer's rejections are `error()`s, not `fatal()`s, so a file shows all of them at once. `lex_module` then returns false when it reported any of them, so the build stops after lexing every module, as for any lexical error.[^stop-after-lex]

### One table of rejected words

`report_unsupported_tokens` (new, [src/lex/lexer.cpp](../src/lex/lexer.cpp)) looks each identifier and keyword token up in one table, `UNSUPPORTED_WORDS`, of words and their messages.

- Words that are C keywords Cove no longer takes leave `KEYWORDS` ([src/lex/lexer.cpp:18](../src/lex/lexer.cpp#L18)): `register`, `_Alignas`, `_Alignof`, `_Bool`, `_Decimal32`, `_Decimal64`, `_Decimal128`, `_Generic`, `_Imaginary`, `_Noreturn`, `_Static_assert`, `_Thread_local`. Their parser support goes with them.
- A word directly before or after `::` is not looked up. So `[[__gnu__::__const__]]`, C23's `__name__` spelling of an attribute (spec 7.1), keeps working.

| Word | Message after `'<word>' ` | Form to write |
|---|---|---|
| `_Bool`, `_Alignas`, `_Alignof`, `_Static_assert`, `_Thread_local` | `is C11's spelling, which Cove does not take: write '<C23 keyword>' (spec 7.1)` | `bool`, `alignas`, `alignof`, `static_assert`, `thread_local` |
| `__typeof__`, `__typeof`, `__auto_type`, `__alignof__`, `__alignof`, `__inline__`, `__inline`, `__restrict__`, `__restrict`, `__const__`, `__const`, `__volatile__`, `__volatile`, `__signed__`, `__signed`, `__thread`, `__int128_t`, `__uint128_t`, `__FUNCTION__`, `__PRETTY_FUNCTION__` | `is GCC's spelling, which Cove does not take: write '<form>' (spec 7.1)` | `typeof`, `typeof`, `auto`, `alignof`, `alignof`, `inline`, `inline`, `restrict`, `restrict`, `const`, `const`, `volatile`, `volatile`, `signed`, `signed`, `thread_local`, `int128_t`, `uint128_t`, `__func__`, `__func__` |
| `_Noreturn` | `is not Cove: write the attribute '[[noreturn]]' (spec 7.1)` | |
| `register` | `is not Cove: it changes nothing a compiler does today, and Cove takes the address of an object for '.' and method calls; delete it (spec 7.1)` | |
| `_Generic` | `is not Cove: the type it selects on is known where it is written; call the function for that type, or a generic function, as 'max<T>(…)' (spec 7.1, 8)` | |
| `_Imaginary` | `is not Cove, and no C compiler implements it: use a '_Complex' type (spec 7.1)` | |
| `_Decimal32`, `_Decimal64`, `_Decimal128` | `is not Cove: Cove does not model the decimal floating types, which clang 18 lacks; a C header may still declare them (spec 7.1)` | none |
| `__attribute__`, `__attribute` | `is not Cove: write the attribute as C23 does, as '[[gnu::cold]]' for '__attribute__((cold))' (spec 7.1)` | |
| `__declspec` | `is not Cove, and has no Cove form (spec 7.1)` | none |
| `__extension__` | `is not Cove: it only quiets warnings about GNU forms, which Cove does not take; delete it (spec 7.1)` | |
| `__real__`, `__real`, `__imag__`, `__imag` | `is not Cove: write 'creal' or 'cimag' of complex.h (spec 7.1)` | |
| `__label__` | `is not Cove, and has no Cove form: a label's scope is its function (spec 7.1)` | none |
| `__asm__`, `__asm` | `is not Cove, and has no Cove form: put the assembly in an 'inline' function of a C header, brought in with 'import c' (spec 7.1)` | none |
| `_Pragma` | `is not Cove: write a '#pragma' line (spec 7.1)` | |

Several words share one message, so `UNSUPPORTED_WORDS` maps each word to an index into a short array of message templates. Each template has a `%s` for the form to write.

`asm` is not in the table. C23 has no `asm` keyword, and gcc 13 and clang 18 under `-std=c2x` read it as an ordinary name. So `asm("nop");` gets the usual `'asm' is not declared`.[^asm]

### Kept preprocessor lines, everything else an error

`report_unsupported_tokens` reads each directive's name with `word_at(…, true)`, which takes letters, digits and `_`. So `#include_next` is read as `include_next`, not `include`.[^include-next] The kept directives are:

- `if`, `ifdef`, `ifndef`, `elif`, `elifdef`, `elifndef`, `else`, `endif`;
- `error`, `warning`;
- `pragma`, except `pragma push_macro` and `pragma pop_macro`.

Every other line is an error. `macro_directive` and `report_macro_directive` ([src/parse/parser.cpp:87](../src/parse/parser.cpp#L87)) fold into this check. They keep their messages, but `#undef`'s ends `… brought in with 'import c' (spec 2.4)`, without `or '#include'`.

| Line | Error |
|---|---|
| `#include <stdio.h>`, `#include "geo.cove"`, `#include_next <x.h>` | `'#include' cannot be used in a Cove file: bring in a module with 'import name;' and a C header with 'import c "header.h";' at the top of the file; put an include that depends on a condition, as under '#ifdef _WIN32' or '__has_include', in a C header of your own and import that (spec 2.4)`, with the directive's own name in place of `include` |
| `#define`, `#undef`, `#pragma push_macro`, `#pragma pop_macro` | as today ([src/parse/parser.cpp:87](../src/parse/parser.cpp#L87)) |
| `#line 10` | `'#line' cannot be used in a Cove file: Cove writes the generated C's '#line' directives itself, which map it to the Cove lines (spec 7.4)` |
| `#embed "data.bin"` | `'#embed' cannot be used in a Cove file, and has no Cove form: put the array in a C header of your own and import it with 'import c' (spec 2.4)` |
| `#ident "x"`, `#assert x`, `#`, any other | `'#ident' is not a preprocessor line Cove reads: a Cove file holds '#if', '#ifdef', '#ifndef', '#elif', '#elifdef', '#elifndef', '#else', '#endif', '#error', '#warning' and '#pragma' lines only (spec 2.4)`, with `'#'` for the null directive |

### Own preprocessor lines stay where they stand and leave libclang's reading

`#error`, `#warning` and `#pragma` change no name and no macro. So:

- **The `.c` prints every kept own line in place.** `printed_at_top` and the hoisting in `emit_module_source` ([src/backend/emit_c.cpp:977](../src/backend/emit_c.cpp#L977), [:1053](../src/backend/emit_c.cpp#L1053)) go.
- **libclang reads a module's C file as its command-line lines and headers only.** `context_source`, `question_source` and `context` ([src/sema/c_headers.cpp:2187-2256](../src/sema/c_headers.cpp#L2187)) drop the own lines and the point markers. A module with no header and no command-line line has no C context. Two modules with the same headers share one.
- **The C compiler's name and enum probes stop placing queries among the own lines.** `c_query` ([src/sema/names.cpp:221](../src/sema/names.cpp#L221)) is the name alone. The probe files of `probe_c_names` and `enum_context` ([src/backend/c_probe.cpp:630](../src/backend/c_probe.cpp#L630), [:767](../src/backend/c_probe.cpp#L767)) are the C file's prefix, then the probes.
- **`decide_conditionals` also asks about a module whose kept lines hold an `#error`.** It checks today only modules with a conditional ([src/backend/c_probe.cpp:325](../src/backend/c_probe.cpp#L325)). A lone `#error` is then reported at its line by `cove check` too. Today libclang's reading reports it, and that reading no longer holds own lines.[^error-line]

### One place per macro: `MacroScope`, points and own records go

Without own `#include`s, a module's `.c` and the headers Cove prints read the same macros: those the headers leave, then the `-D` flags' and the predefined ones. So the macro data shrinks to one record per macro:

- `MacroScope` ([src/sema/c_headers.h:233](../src/sema/c_headers.h#L233)) goes, with every parameter that carries it:
    - the parser's `TypeOracle` methods and `c_scope`;
    - `ModuleTypeOracle`;
    - `CReader::ask`, `macro_call` and `macro_roles`, and `HeaderReader::question`'s `code` flag;
    - `macro_at` and `replacing_macro`;
    - `MacroPlace`, which becomes a `const Module *`;
    - the `for (MacroScope scope : …)` loop of [src/sema/check_c_names.cpp:105](../src/sema/check_c_names.cpp#L105), which runs once.
- `macro_at` returns `const CName *`. `MacroAt` and `removed_on` go.
- `read_macros` probes at one place, after the headers. `point_marker`, `POINT_PREFIX`, `probe_place` and `PointName` go. Probe names lose their point number, so `__cove_macro_0_EOF` becomes `__cove_macro_EOF`. `probed_macros` gives one batch: every macro, by its last definition, with `several`. `place_macros` records each macro in `entries_of(file, name)` and nowhere else. The gone probe stays: a macro that a later header removes is still not recorded.
- `Context::own_macros`, `own_removed`, the `OWN_INCLUDES` entry, `CName::directive`, `CTag::directive`, `HeaderReader::_own_directive_of`, `_starts` and `directive_at` go. So do the header cache's `cremoved` lines, the `context` line's own count, and the `directive` fields of the `c` and `ctag` lines. `Context::relies` loses its last element, which was the own `#include`s'.

The header cache key holds the cove executable ([src/sema/c_headers.cpp:2361](../src/sema/c_headers.cpp#L2361)), so a rebuilt cove reads every context again, and the cache needs no version bump.

### Names: TooEarly, OwnLineInHeader and UndefinedMacro go

`NameProblem::TooEarly`, `OwnLineInHeader` and `UndefinedMacro` ([src/program.h:30](../src/program.h#L30)) go, and with them:

- the `printed` and `line` fields of `NameFinding`;
- `own_line_message` and the three `report_finding` cases ([src/sema/names.cpp:105](../src/sema/names.cpp#L105), [:155](../src/sema/names.cpp#L155));
- in `Resolver` ([src/sema/resolve.cpp](../src/sema/resolve.cpp)):
    - `own_line_problem`, `note_own_c_name` and `macro_here`'s own branch, so `macro_here(name)` is `macro_at(_program, _module, name)`;
    - the `removed_on` findings at [:666](../src/sema/resolve.cpp#L666) and [:809](../src/sema/resolve.cpp#L809);
    - the `directive` handling in `check_bound` and `check_c_tag`;
    - `add_finding`'s `line` parameter;
- `Decl::own_c_name` ([src/parse/ast.h:451](../src/parse/ast.h#L451)) and the copy blocker's case at [src/sema/check_inline.cpp:46](../src/sema/check_inline.cpp#L46);
- in the parser, `c_scope`, `declares_static`, `_printed` and `PassOneAnswer::in_header`.

The resolver's `_printed` and `printed_in_header()` stay. The warnings about a header macro's `shape_unknown` in text other modules read ([src/sema/resolve.cpp:711](../src/sema/resolve.cpp#L711)) still need them. The `Printed` enum stays for them.

### Variable-length arrays: Cove's checker judges each length by C23 6.6

`Checker::check_derived_exprs` ([src/sema/check.cpp:154](../src/sema/check.cpp#L154)) checks each array layer of every type Cove reads: locals, parameters, members, casts, type names, `typeof` and type arguments. Two cases are errors:

- an array layer with `[*]`;
- an array layer whose length `constant_count` does not compute and that a new `length_operand` finds an operand that keeps it from being an integer constant expression.

When `length_operand` finds only an operand Cove cannot judge, a warning says that Cove cannot tell.[^vla-compiler]

`length_operand` walks the length expression by C23 6.6's operand rules, taking what each name is from resolution, as `named_constant` does ([src/sema/check_constant.cpp:363](../src/sema/check_constant.cpp#L363)):

| Operand | Verdict |
|---|---|
| integer, character or `bool` literal; `sizeof` or `alignof` of anything; an enumerator, Cove's or a header's; a `constexpr` object of integer type; a floating literal directly under a cast; a header object-like macro whose `CName::constant` has a value | constant |
| `+ - ~ !`, a binary operator, `?:`, a cast, parentheses | the first verdict of its operands that is not "constant" |
| a local or parameter that is not `constexpr`; a Cove variable that is not `constexpr`; a Cove or C function; a C variable; a header object-like macro that is `addressable` or has `effects`; a call that is no macro call; `=`, `++`, `--`, `,`, `&`, `*`, `[]`, `.`, `->`, a compound or string literal, any other floating literal | **not constant**: error at it |
| a function-like macro's call; a name only the C compiler knows (bound to nothing, as `__builtin_…`); a header macro of integer type with no value that is neither addressable nor has effects | **cannot tell**: warning at it |

`[*]` keeps its parse ([src/parse/parse_decl.cpp:1312](../src/parse/parse_decl.cpp#L1312)), which records the `*`'s place in a new `Type::star_loc` (a `Loc`, empty for none) in place of `Type::array_star`. Its print goes, and the checker reports it.

### Redundant redeclarations: one declaration per name

`collect_decl` ([src/sema/collect.cpp:279](../src/sema/collect.cpp#L279)) reports a second file-scope declaration of a function or variable in a module. `merge_redeclaration` ([:337](../src/sema/collect.cpp#L337)) goes.

- When both declarations define the name, the error is `report_redefinition`'s, as today.
- Otherwise it is new: `'f' is declared again here; it is declared on line 3, and a name may be used before its declaration (spec 2.3), so Cove takes one declaration of it: keep the definition (spec 7.1)`, with a note at the first.

`[[exact]]` and `[[discardable]]` then have one declaration to read. `ExactDeclarations` and `declarations_of` ([src/sema/check.cpp:427](../src/sema/check.cpp#L427)) become a single `const Decl *`, which is the symbol's `decl`. `is_discardable` ([:442](../src/sema/check.cpp#L442)) reads that `decl` alone. The other `definition ? definition : decl` sites stay correct, since `definition` is now null or `decl`, and are left alone.

### The spec's list replaces 7.1, and its rejections fold into it

Spec 7.1 "Differences from C23" becomes 7.1 "Supported C", and its number stays. Its table splits in two:

- The rows that reject C become rows of the section's **Not in Cove** table, beside the new rejections, each with the error's advice.
- The rows that change C's meaning become a short **Changed meanings** list: keywords, tags as type names, must-use, `::`, `??` and `?.`, `__` in names, LF, `#!`, `import` placement, vector `==`, `_BitInt` widths, `#if` decided first, and macro names.

A separate list of rejection messages would repeat the table. The text is in [Addendum: Spec 7.1](#addendum-spec-71).

`docs/from-c.md`'s "C that Cove rejects" table stays the porting guide. It gains rows for the rejections C code meets most and links to spec 7.1 for the rest.

---

## Internal Structure

### `report_unsupported_tokens` (lexer.cpp)

```cpp
/**
 * Report each token of `module` that the supported C (spec 7.1) leaves out, on every line, also one the build skips:
 * a rejected word (UNSUPPORTED_WORDS) not next to `::`, a preprocessor line other than the conditionals, `#error`,
 * `#warning` and `#pragma`, a number that C23 6.4.4's grammar does not take, a character constant of several
 * characters, and a `u8` literal.
 *
 * @returns false if it reported any.
 */
bool report_unsupported_tokens(const std::vector<Token> &tokens);
```

`lex_module` calls it in place of the `erase_if` at [src/parse/parser.cpp:173](../src/parse/parser.cpp#L173) and returns its result. It erases no token, since the build stops anyway.

`report_u8_literals` ([src/parse/parser.cpp:250](../src/parse/parser.cpp#L250)) moves into it, with its two messages unchanged. Its call in `decide_conditionals` ([src/backend/c_probe.cpp:885](../src/backend/c_probe.cpp#L885)) goes. So a `u8` literal on a skipped line is an error too.

**Numbers.** Two small grammar checks replace the trust in `lex_number`'s pp-numbers:

- `valid_integer(text)` takes:
    - the digits of its base, with `'` separators: decimal from 1 to 9 first, `0` then octal digits, `0x` hexadecimal, `0b` binary;
    - then a suffix, case-insensitively, from `u`, `l`, `ll`, `ul`, `lu`, `ull`, `llu`, `wb`, `uwb` and `wbu`, where `ll` has one case (`lL` is not one).
- `valid_floating(text)` takes:
    - a decimal fraction or digits, an optional `e` exponent;
    - or `0x` hexadecimal digits with a required `p` exponent;
    - then an optional `f`, `F`, `l` or `L`.

The parser's `is_float_literal` ([src/parse/parse_expr.cpp:77](../src/parse/parse_expr.cpp#L77)) decides which check applies.

| Text | Verdict |
|---|---|
| `1'000`, `0x1Fu`, `0b101`, `07`, `5uwb`, `10ULL`, `1.5e3f`, `0x1p-3L` | valid |
| `09`, `1lul`, `1uu`, `1Ll`, `0x`, `1f` | `'09' is not an integer constant Cove reads: the digits of its base, then a suffix 'u', 'l', 'll', 'wb' or 'uwb' in either case (spec 7.1)` |
| `1.0f16`, `2.0fi`, `1.0if`, `1.0df`, `1.0q`, `0x1.0`, `1...3` | `'1.0f16' is not a floating constant Cove reads: decimal digits with an optional 'e' exponent, or hexadecimal ones with a 'p' exponent, then 'f' or 'l' in either case; for '_Float16', '__float128' or a complex value write a cast, as '(_Float16)1.0' (spec 7.1)` |

**Character constants.** A constant's characters are counted between its quotes:

- a plain constant counts one per byte or escape sequence;
- a prefixed constant counts one per UTF-8 sequence or escape sequence;
- an escape sequence is simple, up to three octal digits, `\x` and its hexadecimal digits, `\u` and four, or `\U` and eight.

More than one character is an error: `''ab'' holds several characters, whose value C leaves to the implementation: write one character, a string, or 'U'é'' for a character beyond ASCII (spec 7.1)`. So `'é'`, two bytes, is an error, and `U'é'` is not.

### Lexer character checks

- **Digraphs.** In `Lexer::lex_punct` ([src/lex/lexer.cpp:326](../src/lex/lexer.cpp#L326)), before the loop: `<:`, `:>`, `<%`, `%>` and `%:` give `'<:' is a digraph, which Cove does not take: write '[' (spec 7.1)`, naming `[`, `]`, `{`, `}` or `#` in turn. The lexer then takes the plain token and goes on.
- **Non-ASCII bytes.** `is_ident_start` ([src/lex/lexer.cpp:46](../src/lex/lexer.cpp#L46)) drops `>= 0x80`. `Lexer::next` ([:107](../src/lex/lexer.cpp#L107)) gives, for a byte from 0x80 up outside a literal or comment, `a character beyond ASCII cannot stand outside a literal or a comment: a Cove name is ASCII letters, digits and '_' (spec 7.1)`, once per run of such bytes. The lexer skips the run and goes on.
- **Universal character names.** For `\u` or `\U` at a name's end or start: `a universal character name cannot be part of a Cove name: a Cove name is ASCII letters, digits and '_' (spec 7.1)`.
- **Backslash-newline.** This error goes in `skip_trivia` ([src/lex/lexer.cpp:149](../src/lex/lexer.cpp#L149)), before `skip_comment_or_continuation`, which `lex_directive` shares and keeps. The same error goes at `lex_quoted`'s escape step ([:301](../src/lex/lexer.cpp#L301)) for `\` followed by a newline: `a backslash-newline is only for a preprocessor line: join the lines (spec 7.1)`.
- **A `//` comment ending in `\`.** At the `\` of a `//` comment that ends in one ([:171](../src/lex/lexer.cpp#L171)): `this comment ends in '\', which C reads as going on to the next line and Cove does not: remove the '\' (spec 7.1)`.

### `length_operand` (check_constant.cpp)

```cpp
/** What makes an array length no integer constant expression (C23 6.6), as far as Cove can judge (spec 7.1). */
struct LengthOperand {
    const Expr *operand = nullptr;  // the first operand that decides it; null for a constant length
    bool cannot_tell = false;       // the operand is one only the C compiler can judge: a macro call, a name it knows
};

/** The operand of `length`, an array layer's length, that keeps it from being a constant (the table of the plan). */
LengthOperand Checker::length_operand(const Expr *length);
```

The error, at the operand: `'n' keeps this array's length from being a constant, so the array would have a variable length, which Cove does not support: give a constant length, allocate the array, or for a parameter write a pointer, as 'int *a' (spec 7.1)`. The quoted text is the operand's source text, as the existing messages spell an expression. For `[*]`, at the `*`: `'[*]' declares a variable-length array, which Cove does not support: write a pointer (spec 7.1)`.

The warning, at the operand: `Cove cannot tell whether this array's length is a constant, as it does not evaluate 'MAX(2, 3)', so whether the array has a variable length, which Cove does not support: name the length with an enum constant, as 'enum { N = MAX(2, 3) };', which the C compiler checks (spec 7.1)`. For a name only the compiler knows, `a macro call` reads `a name only the C compiler knows`.

### Parser checks

Each check is an `error()` where parsing goes on as if the form were the supported one, else `fail_here`.

| Form | Where | Kind | Message |
|---|---|---|---|
| `_Complex int`, any complex integer | `BUILTIN_COMBINATIONS` miss with `_Complex` and an integer specifier ([src/parse/parse_decl.cpp:771](../src/parse/parse_decl.cpp#L771)) | error | `a complex integer type is GCC's, not Cove's: use 'double _Complex', or a struct of two integers (spec 7.1)` |
| `auto int x;` | `parse_decl_specifiers`, `auto` with an explicit type ([:779](../src/parse/parse_decl.cpp#L779)) | error | `'auto' with a type is C's storage class, which means nothing beyond the default: delete 'auto', or the type for C23's inference (spec 7.1)` |
| `int (x);`, member `int (Later);` | `parse_declarator` at [:1225](../src/parse/parse_decl.cpp#L1225), `at_nested_declarator` with a name at 1 in Named mode | error | `parentheses around the name 'x' are not Cove: delete them (spec 7.1)` |
| `alignas(16) void f(void);` | `parse_init_declarator` once `decl->is_function()` ([:363](../src/parse/parse_decl.cpp#L363)), from a flag `parse_alignment_specifier` sets | error | `'alignas' cannot apply to a function (C23 6.7.5), and has no Cove form: align an object (spec 7.1)` |
| `sizeof(struct { int a; })`, `void f(struct { int a; } p)` | `parse_tag_specifier` at [:1038](../src/parse/parse_decl.cpp#L1038), `{` with ctx TypeName or Param | error | `a struct, union or enum defined in a type name or a parameter list is not Cove: define it before, and name it here (spec 7.1)` |
| `int f(a, b) int a; int b; { … }` | `parse_init_declarator` after the declarator, a function followed by a declaration start | fail | `a K&R definition, an identifier list with declarations after it, is not C23: write the types in the parameter list, as 'int f(int a, int b)' (spec 7.1)` |
| `({ … })` | `parse_primary`'s `(` at [src/parse/parse_expr.cpp:523](../src/parse/parse_expr.cpp#L523) | fail | `a statement expression '({ … })' is GCC's, not Cove's: use an 'inline' function or a generic (spec 7.1)` |
| `case 1 ... 3:` | `parse_case` after the value ([src/parse/parse_stmt.cpp:357](../src/parse/parse_stmt.cpp#L357)) | fail | `a case range is GCC's, not Cove's: write each 'case', or an 'if' (spec 7.1)` |
| `goto *p;` | `parse_jump` ([:381](../src/parse/parse_stmt.cpp#L381)) | fail | `a computed 'goto' is GCC's, not Cove's, and has no Cove form: use a 'switch', or a C header's 'inline' function (spec 7.1)` |
| `&&label` | `parse_unary` ([src/parse/parse_expr.cpp:217](../src/parse/parse_expr.cpp#L217)) | fail | `the address of a label is GCC's, not Cove's, and has no Cove form (spec 7.1)` |
| `a ?: b` | `parse_conditional` after `?` ([:129](../src/parse/parse_expr.cpp#L129)) | fail | `'?:' with its middle left out is GCC's, not Cove's: write 'a ? a : b', or 'a ?? b' for a pointer (spec 7.1)` |
| `[0 ... 9] = 1` | `parse_designators` ([src/parse/parse_decl.cpp:1457](../src/parse/parse_decl.cpp#L1457)) | fail | `a range designator is GCC's, not Cove's: write each index, or fill the array in a loop (spec 7.1)` |
| `{ x: 1 }` | `parse_initializer_list` ([:1426](../src/parse/parse_decl.cpp#L1426)), a name then `:` | fail | `'x: value' is GCC's old designator: write '.x = value' (spec 7.1)` |
| `alignof(x)`, `alignof(*p)` | `parse_alignof` ([src/parse/parse_expr.cpp:275](../src/parse/parse_expr.cpp#L275)), no type name start | fail | `'alignof' takes a type in C23: write 'alignof(typeof(x))' (spec 7.1)` |
| `[[gnu::mode(QI)]]` | `parse_attribute` ([src/parse/parser.cpp:1092](../src/parse/parser.cpp#L1092)), prefix `gnu` | error | `'[[gnu::mode]]' changes a type in a way Cove does not see: write the type it gives, as 'int8_t' (spec 7.1)` |
| `[[gnu::transparent_union]]` | same | error | `'[[gnu::transparent_union]]' changes how C passes a type in a way Cove does not see, and has no Cove form: declare the function in a C header (spec 7.1)` |
| `[[gnu::cleanup(f)]]` | same | error | `'[[gnu::cleanup]]' is not Cove: write 'defer f(&x);' after the declaration (spec 7.12)` |
| `[[gnu::vector_size(16)]]` anywhere but after a typedef's name | `parse_attribute`, unless its place is `AttributePlace::TypedefName` | error | `'[[gnu::vector_size]]' makes a vector type only after a typedef's name, as in 'typedef float v4 [[gnu::vector_size(16)]];'; write 'float<4>' elsewhere (spec 7.11)` |

`parse_attributes(bool on_parameter)` ([src/parse/parser.cpp:1066](../src/parse/parser.cpp#L1066)) takes an `AttributePlace { Other, Parameter, TypedefName }` in place of the bool. `DeclaratorName` gains an input `bool typedef_name`, which `parse_init_declarator` sets when the specifiers hold `typedef`. `parse_declarator` passes `TypedefName` for the attributes after the name ([src/parse/parse_decl.cpp:1236](../src/parse/parse_decl.cpp#L1236)) when that input is set.

`_Imaginary` and the decimal types are rejected words, so they need no parser branch. The existing errors for compound literals with a storage class and for unprefixed attributes stay as they are.

---

## Ordered Implementation Steps

Each step ends in a build (`make`); run the tests where the step says. Steps 1 to 6 are code, 7 tests, 8 to 10 documents and decisions.

1. **Lexer rejections.**
    - [src/lex/lexer.cpp](../src/lex/lexer.cpp), [src/lex/lexer.h](../src/lex/lexer.h):
        - remove the twelve keywords from `KEYWORDS` and fix its doc comment;
        - add `UNSUPPORTED_WORDS`, its message templates, `valid_integer`, `valid_floating`, the character count and `report_unsupported_tokens`;
        - fold `macro_directive` into it, and fix `directive_name` to `word_at(…, true)`;
        - delete `is_include_directive` and `includes_cove_file`;
        - add the character checks of [Lexer character checks](#lexer-character-checks), and drop the digraph comment above `PUNCTUATORS`.
    - [src/parse/parser.cpp](../src/parse/parser.cpp):
        - `lex_module` calls `report_unsupported_tokens` and returns false when it reported, or when the lexer's own `error()`s raised `error_count()`;
        - delete `report_macro_directive`, `report_u8_literals` and `report_misplaced_includes`, `misplaced_includes` and `directive_places` with `DirectivePlace`, and their declarations in [src/parse/parser.h](../src/parse/parser.h);
        - in [src/backend/c_probe.cpp:884-885](../src/backend/c_probe.cpp#L884), delete both calls and fix `decide_conditionals`' doc in [src/backend/c_probe.h:32](../src/backend/c_probe.h#L32);
        - delete `_Noreturn` from `C23_ATTRIBUTES` ([src/parse/parser.cpp:36](../src/parse/parser.cpp#L36)).
    - Check: `grep -n "is_include_directive\|includes_cove_file\|report_misplaced\|report_u8\|DirectivePlace" -r src` finds nothing.
2. **Parser deletions and checks.**
    - **Delete the parser support of the removed keywords:**
        - `TYPE_START_KEYWORDS`, `OPERAND_KEYWORDS`, `DECLARATION_START_KEYWORDS` entries ([src/parse/parser.cpp:15-32](../src/parse/parser.cpp#L15));
        - `_Bool`, `_Imaginary` and decimal weights and combinations ([src/parse/parse_decl.cpp:36-117](../src/parse/parse_decl.cpp#L36));
        - `_Thread_local` and `register` in `STORAGE_KEYWORDS` ([:139-141](../src/parse/parse_decl.cpp#L139));
        - `_Static_assert` ([:213](../src/parse/parse_decl.cpp#L213)) and `_Alignas` ([:740](../src/parse/parse_decl.cpp#L740));
        - `_Noreturn` ([:909-913](../src/parse/parse_decl.cpp#L909) and the `check_specifiers_allowed` uses at 862 and 866);
        - `register` on parameters ([:1364](../src/parse/parse_decl.cpp#L1364));
        - `_Alignof` ([src/parse/parse_expr.cpp:237](../src/parse/parse_expr.cpp#L237));
        - `parse_generic` and its call ([src/parse/parse_expr.cpp:550](../src/parse/parse_expr.cpp#L550), [:648](../src/parse/parse_expr.cpp#L648), [src/parse/parser_internal.h:287](../src/parse/parser_internal.h#L287));
        - `own_colon`'s TypeName half ([src/parse/parse_decl.cpp:1028](../src/parse/parse_decl.cpp#L1028));
        - the `auto (x)` condition and comments ([:749-751](../src/parse/parse_decl.cpp#L749), [:366](../src/parse/parse_decl.cpp#L366));
        - `array_star` at [:1312](../src/parse/parse_decl.cpp#L1312), where `parse_array_suffix` sets `Type::star_loc` instead (step 5 reads it).
    - **[src/parse/ast.h](../src/parse/ast.h), [src/parse/ast.cpp](../src/parse/ast.cpp):** delete
        - `STORAGE_REGISTER`, `Param::is_register` and `DeclGroup::is_noreturn`;
        - the three decimal `BuiltinKind`s and their `builtin_spelling` lines;
        - `ExprKind::Generic`, `GenericAssoc`, `Expr::assocs` and `Expr::selected`;
        - `Type::array_star`, replaced by `Type::star_loc`.
    - **Add the checks of [Parser checks](#parser-checks)**, and `AttributePlace`.
    - Check: `grep -rn "is_register\|is_noreturn\|array_star\|GenericAssoc\|Decimal" src` finds nothing.
3. **Deletions in sema and the backend for the removed forms.**
    - **[src/sema/resolve.cpp:1512](../src/sema/resolve.cpp#L1512):** delete the `_Generic` branch.
    - **[src/sema/check_expr.cpp](../src/sema/check_expr.cpp):**
        - delete `generic_type` (1637-1698) and its dispatch (190-191);
        - delete the `df`/`dd`/`dl` branch of `float_literal_type` (601-605);
        - `FUNCTION_NAMES` keeps `__func__` only (49-50).
    - **[src/sema/check_internal.h](../src/sema/check_internal.h):** delete `generic_type`'s declaration (386) and `ExactDeclarations` (56-63).
    - **[src/sema/check_constant.cpp:351-353](../src/sema/check_constant.cpp#L351):** delete the `L` several-characters branch, and fix the doc.
    - **[src/sema/check_exact.cpp:209-213](../src/sema/check_exact.cpp#L209):** drop "a character constant of several characters" from its message.
    - **[src/sema/check_impl.cpp:65-67](../src/sema/check_impl.cpp#L65):** delete the `_Generic` lines and fix the doc at 40.
    - **[src/sema/tests.cpp:239](../src/sema/tests.cpp#L239):** delete `decl->group->is_noreturn ||`.
    - **[src/sema/check_c_names.cpp:157](../src/sema/check_c_names.cpp#L157):** delete the `_Noreturn` use.
    - **[src/sema/index.cpp:1259-1263](../src/sema/index.cpp#L1259):** delete the `_Generic` lines, with the edit at 1252 and the doc at 1215.
    - **[src/sema/extract.cpp](../src/sema/extract.cpp):**
        - delete `register` in `STORAGE_WORDS` (355) and the refusal (687-698);
        - delete `_Thread_local` (356);
        - delete the `_Generic` lines (96-98) and their message edits at 77 and 290.
    - **[src/backend/c_printer.cpp](../src/backend/c_printer.cpp):**
        - delete `register` (43, 913), `_Noreturn` (845, 916), `generic_text` (577-585, 977-978) and `array_star` (781);
        - delete the `gnu::cleanup` mock check of `attributes_text` (674-686), and merge `attributes_text` and `c_attributes_text` if they are then the same ([src/backend/c_printer.h:64-68](../src/backend/c_printer.h#L64));
        - in [src/backend/emit_c.cpp](../src/backend/emit_c.cpp), delete the `_Generic` case (381-384) and `&& !type->array_star` (716).
    - **`compatible` ([src/sema/types.cpp:1015](../src/sema/types.cpp#L1015)) stays,** for `?:`. Only its doc in [src/sema/types.h:280](../src/sema/types.h#L280) stops naming `_Generic`.
    - Check: `grep -rn "Generic\b" src --include=*.cpp | grep -v "is_generic\|generic_"` finds only the generated C of `mocks.cpp` and `c_probe.cpp`.
4. **Own `#include` deletion.** Follow [One place per macro](#one-place-per-macro-macroscope-points-and-own-records-go), [Own preprocessor lines stay where they stand](#own-preprocessor-lines-stay-where-they-stand-and-leave-libclangs-reading) and [Names](#names-tooearly-ownlineinheader-and-undefinedmacro-go), file by file:
    - **[src/sema/c_headers.h](../src/sema/c_headers.h), [src/sema/c_headers.cpp](../src/sema/c_headers.cpp):**
        - points, own records, `MacroScope`, `MacroAt`, `directive_at`, `_own_directive_of`, `_starts` and `OWN_INCLUDES`;
        - `note_inclusion`'s own branch;
        - `entries_of`'s `directive` parameter and `record`'s;
        - the own part of `attribute_files_strictly` and `read_reliance`;
        - the `visible` merge of own-include names (2165-2167);
        - `find_in_c_file`'s `OWN_INCLUDES` branch (3411-3412);
        - the cache lines named above;
        - `context`, `context_source` and `question_source` without own lines;
        - `directive_chunks` stays, for `decide_conditionals` alone; drop its `includes_cove_file` test.
    - **[src/backend/c_probe.cpp](../src/backend/c_probe.cpp):**
        - `probe_text` without slots;
        - `probe_c_names` and `enum_context` without chunks;
        - `split_query` reads a bare name;
        - the conditional test at 325 also takes `#error`.
    - **[src/sema/names.cpp](../src/sema/names.cpp), [src/sema/names.h](../src/sema/names.h), [src/program.h](../src/program.h), [src/sema/resolve.cpp](../src/sema/resolve.cpp), [src/sema/check_inline.cpp](../src/sema/check_inline.cpp):** the findings, `c_query` and the own-name note.
    - **[src/parse/parser.cpp](../src/parse/parser.cpp), [src/parse/parser_internal.h](../src/parse/parser_internal.h), [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp) (192, 261, 400-410), [src/parse/parse_expr.cpp](../src/parse/parse_expr.cpp), [src/parse/parser.h](../src/parse/parser.h):**
        - `c_scope`, `declares_static` and `_printed`, also in the deferred capture at [parser.cpp:578](../src/parse/parser.cpp#L578);
        - `PassOneAnswer::in_header` ([ast.h:949](../src/parse/ast.h#L949), [parser.cpp:318](../src/parse/parser.cpp#L318), [:790](../src/parse/parser.cpp#L790));
        - `TypeOracle`'s scope parameters.
    - **[src/sema/collect.h](../src/sema/collect.h), [src/sema/collect.cpp](../src/sema/collect.cpp):** `ModuleTypeOracle`'s scope parameters.
    - **Every `MacroScope::` caller:** `check_expr.cpp`, `check_type.cpp`, `check_macros.cpp`, `check_c_names.cpp`, `unused_imports.cpp` and `emit_c.cpp`.
    - **[src/backend/emit_c.cpp](../src/backend/emit_c.cpp):**
        - delete `printed_at_top` and the hoisting;
        - impl and trait items print every directive in place;
        - fix `emit_module_source`'s doc;
        - `MacroPlace` becomes `const Module *`.
    - **[src/sema/index.cpp](../src/sema/index.cpp):** delete `own_c_names`, its call at 171 and `csee` in the kinds list at 117.
    - **[src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp):** the own-`#include` reliance (363-379) and the directive words at 389 and 441-447 shrink to what `#pragma` lines need.
    - Check: `grep -rn "MacroScope\|OWN_INCLUDES\|own_macros\|own_removed\|POINT_PREFIX\|TooEarly\|OwnLineInHeader\|UndefinedMacro\|own_c_name\|printed_at_top\|csee" src` finds nothing.
5. **Variable-length arrays.**
    - Add `LengthOperand` and `length_operand` to [src/sema/check_constant.cpp](../src/sema/check_constant.cpp) and [src/sema/check_internal.h](../src/sema/check_internal.h).
    - In [src/sema/check.cpp](../src/sema/check.cpp)'s `check_derived_exprs`, after `check_expr(type->array_size)`, add the `[*]` error when `type->star_loc` is set, then the error or warning when `constant_count(type->array_size)` has no value.
    - Check: the cases of `## Expected Behaviour`, VLAs.
6. **Redeclarations.**
    - [src/sema/collect.cpp](../src/sema/collect.cpp): the error in `collect_decl`, and delete `merge_redeclaration`.
    - [src/sema/check.cpp](../src/sema/check.cpp): `declarations_of` returns `function->decl`, `exact_parameter` takes one `const Decl *`, and `is_discardable` reads one decl.
    - Its callers: [src/sema/check_expr.cpp:1144](../src/sema/check_expr.cpp#L1144), [src/sema/check_impl.cpp:378](../src/sema/check_impl.cpp#L378), [:590](../src/sema/check_impl.cpp#L590).
    - Check: `make`, then the redeclaration cases.
7. **Tests.** Migrate and add as [Tests](#tests) lists, then run `make test` (through the guard).
8. **Editor and tools.**
    - [tools/vscode/gen_grammar.py](../tools/vscode/gen_grammar.py): drop the twelve words from `KEYWORD_CLASSES` (24-39), and regenerate [editors/vscode/syntaxes/cove.tmLanguage.json](../editors/vscode/syntaxes/cove.tmLanguage.json) with `make vscode`.
    - [editors/vscode/completion.js:236-243](../editors/vscode/completion.js#L236): delete the `csees` handling.
    - [editors/vscode/index.js](../editors/vscode/index.js): delete `csee` at 30, 464-465, 487, 552 and 588.
9. **Documents**, as [Documentation Impact](#documentation-impact) lists.
10. **ARCHITECTURE.md, CLAUDE.md and `.agents/ssot/`**, as [Documentation Impact](#documentation-impact) lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp`, `src/lex/lexer.h` |
| Modify | `src/parse/parser.cpp`, `src/parse/parser.h`, `src/parse/parser_internal.h`, `src/parse/parse_decl.cpp`, `src/parse/parse_expr.cpp`, `src/parse/parse_stmt.cpp`, `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/sema/names.h`, `src/sema/names.cpp`, `src/sema/resolve.cpp`, `src/sema/collect.h`, `src/sema/collect.cpp` |
| Modify | `src/sema/check.cpp`, `src/sema/check_internal.h`, `src/sema/check_constant.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_c_names.cpp`, `src/sema/check_inline.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_exact.cpp`, `src/sema/tests.cpp`, `src/sema/index.cpp`, `src/sema/extract.cpp`, `src/sema/unused_imports.cpp`, `src/sema/types.h` (doc only) |
| Modify | `src/backend/c_probe.h`, `src/backend/c_probe.cpp`, `src/backend/emit_c.cpp`, `src/backend/c_printer.h`, `src/backend/c_printer.cpp` |
| Modify | `tools/vscode/gen_grammar.py`, `editors/vscode/syntaxes/cove.tmLanguage.json` (regenerated), `editors/vscode/completion.js`, `editors/vscode/index.js` |
| Modify | `docs/spec.md`, `docs/from-c.md`, `docs/rationale.md`, `docs/tour.md`, `docs/build.md`, `docs/editors.md`, `README.md`, `ARCHITECTURE.md`, `CLAUDE.md` |
| Create | `.agents/ssot/supported-c.md` |
| Modify | `.agents/ssot/README.md`, `preprocessor.md`, `c-headers.md`, `checked-names.md`, `inlining.md`, `generated-c.md`, `parsing.md`, `declarators.md`, `null-safe-access.md`, `editor-index.md`, `editor-refactoring.md`, `editor-scope-completion.md`, `vector-types.md`, `impls-and-traits.md`, `128-bit-integers.md`, `string-literals-as-str.md`, `unused-imports.md`, `c-name-warnings.md`, `asserts.md`, `auto-deref.md` |
| Create | `tests/diagnostics/unsupported_lexical/{main.cove,expected.txt}`, `tests/diagnostics/unsupported_declarations/{main.cove,expected.txt}`, `tests/diagnostics/variable_length_arrays/{main.cove,expected.txt,vla.h}`, `tests/diagnostics/redeclarations/{main.cove,expected.txt}` |
| Create | `tests/errors/gnu_statement_expression`, `gnu_case_range`, `gnu_computed_goto`, `gnu_label_address`, `gnu_conditional`, `gnu_range_designator`, `gnu_old_designator`, `knr_definition`, `alignof_expression`, each `{main.cove,expect}` |
| Move | `tests/diagnostics/misplaced_include/` → `tests/diagnostics/unsupported_directives/`; `tests/errors/import_after_include/` → `tests/errors/import_after_directive/` |
| Delete | `tests/errors/include_missing/`, `tests/diagnostics/macro_collisions/above.cove`, `undone.cove` and `unhide.h`, `undo.h`; `tests/run/macro_guards/flip.cove` and `flip.h` |
| Modify | the tests of [Tests](#tests) |

---

## Expected Behaviour

All diagnostics tests unless marked. Lexer cases hold on a line the build skips too.

### Lexer

| Input | Result |
|---|---|
| `_Bool ok = 1;` | `'_Bool' is C11's spelling, which Cove does not take: write 'bool' (spec 7.1)` at `_Bool` |
| `register int r = 0;` inside `#ifdef NEVER` … `#endif` | the `register` error, although the line is skipped |
| `[[__gnu__::__const__]] int sq(int x);` | no error: a word after `::` |
| `int asm = 1;` | no error: `asm` is a name |
| `#include <stdio.h>` at line 1, in a body, under `#if 0` | the `#include` error at each |
| `#include_next <x.h>` | the error naming `'#include_next'` |
| `#line 10`, `#embed "d"`, `#ident "x"`, `#` | their errors |
| `#pragma GCC diagnostic warning "-Wformat"`, `#warning "w"`, `#error "e"` under `#ifdef NEVER` | nothing |
| `int a<:3:>;` | errors at `<:` (write `[`) and `:>` (write `]`) |
| `printf(“hi”);` | `a character beyond ASCII cannot stand outside a literal or a comment …` at `“` and again at `”` |
| `int café = 1;` | the universal character name error |
| `int x = 1 + \` then `2;` on the next line | the backslash-newline error |
| `// note \` | the comment error at the `\` |
| `1.0f16`, `2.0fi`, `1.0df`, `09`, `1lul` | the number errors of the table above |
| `'ab'`, `L'ab'`, `'é'` | the several-characters error |
| `u'é'`, `'\x41'`, `'\377'`, `U'\U0001F600'` | no error |
| `u8"é"` under `#if 0` | the `u8` error, now on a skipped line too |
| a file with both `_Generic` and a parser-level form | only the lexer's errors: the build stops after lexing |

### Parser

| Input | Result |
|---|---|
| `_Complex int z;` | the complex integer error |
| `auto int n = 1;` / `auto n = 1;` | error / no error |
| `int (x);`, `struct S { int (y); }` | the parenthesized name error at `x` and `y` |
| `void take(int (T));` with a type `T` | no error: a function-type parameter |
| `alignas(16) void f(void);` | the function `alignas` error |
| `size_t n = sizeof(struct { int a; });` | the type-name definition error |
| `({ 1; })`, `case 1 ... 3:`, `goto *p;`, `&&done`, `a ?: b`, `[0 ... 9] = 1`, `{ x: 1 }`, `alignof(x)`, `int f(a) int a; { }` | each its error, one `tests/errors` test each |
| `[[gnu::mode(QI)]]`, `[[gnu::transparent_union]]`, `[[gnu::cleanup(f)]]` | each its error |
| `typedef float v4 [[gnu::vector_size(16)]];` | no error: a vector typedef |
| `float v [[gnu::vector_size(16)]];`, `[[gnu::vector_size(16)]] typedef float w;` | the `vector_size` error |

### Variable-length arrays

With `vla.h`:

```c
#define LEN 4
#define PICK(a, b) ((a) > (b) ? (a) : (b))
extern int count;
#define COUNT count
```

| Declaration | Result |
|---|---|
| `int a[4];`, `int b[LEN];`, `int c[sizeof(int) * 2];`, `int d[E]` for an enumerator `E`, `int e[K]` for `constexpr int K = 3;`, `int f[(int)2.5];` | no diagnostic |
| `int g[n];` with a parameter `n` | error at `n` |
| `void take(int n, int a[n]);`, `void rows(int n, int (*m)[n]);` | error at the `n` in the brackets |
| `void star(int a[*]);` | the `[*]` error |
| `int h[strlen(s)];`, `int i[count];`, `int j[COUNT];` | error at `strlen(s)`, `count`, `COUNT` |
| `int k[PICK(2, 3)];` | the cannot-tell warning at `PICK(2, 3)` |
| `enum { N = PICK(2, 3) }; int m[N];` | no diagnostic |
| `size_t z = sizeof(int[n]);` | error at `n` |

### Redeclarations

| Input | Result |
|---|---|
| `int f(int);` then `int f(int x) { return x; }` | the redeclaration error at the second `f`, note at the first |
| `int g;` then `int g;`, and `extern int h;` then `int h = 1;` | the same error |
| two definitions of `k` | `report_redefinition`'s error, as today |
| `void c_helper(int);` alone, defined in C | no error |
| block-scope `extern int n;` of a file-scope `int n;` | no error |

### Own lines and macros

| Case | Result |
|---|---|
| a file whose only preprocessor line is `#error "stop"` | `cove check` reports `stop` at its line (decide_conditionals) |
| `#pragma GCC diagnostic ignored "-Wunused"` between two functions | printed in place in the `.c`, between them |
| `#warning "x"` at file scope | printed in place, not at the top |
| a header's `#undef limit` read through a later `import c` | `limit` is undefined in the whole module and its header |
| a module with no header and only a `#pragma` | no C context; the name probe's prefix alone |

Manual check: in VS Code, with a file holding `#include <stdio.h>`, the error shows at the line, and Ctrl+Space no longer offers own-include names.

---

## Verification

- `make` (clang-tidy gate) and `make test` through the guard; `make docs` (MkDocs `--strict`, which catches the renamed anchor `#71-supported-c`); `make vscode`.
- Greps: those of steps 1 to 4, and `grep -rn "71-differences-from-c23\|C23 plus" README.md docs ARCHITECTURE.md CLAUDE.md` finds nothing.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/supported-c -- src | awk '{a+=$1; d+=$2} END {print "added", a, "removed", d, "net", a-d}'
    git diff -U0 main...feature/supported-c -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'   # added code lines
    ```

- `tests/project/test_vscode.sh` passes with the regenerated grammar (its staleness check).

---

## Tests

### New

- **`tests/diagnostics/unsupported_lexical`:** one line per row of the lexer table. Include a skipped `#ifdef NEVER` region with `register` and `u8"x"` in it, and a line `[[__gnu__::__const__]] int sq(int x);` that gives nothing.
- **`tests/diagnostics/unsupported_directives`:** `git mv` of `misplaced_include`. Its 13 `#include` lines each give the `#include` error, the skipped one at 63 included. Add `#include_next`, `#line`, `#embed`, `#ident`, `#` and a kept `#pragma` and `#warning`, which give nothing.
- **`tests/diagnostics/unsupported_declarations`:** the parser's `error()` rows.
- **The nine `tests/errors` tests:** one per `fail` row.
- **`tests/diagnostics/variable_length_arrays`:** the VLA table, with `vla.h`.
- **`tests/diagnostics/redeclarations`:** the redeclaration table.

### Migrated: rejected forms in existing tests

| Test | Change |
|---|---|
| `_Generic` in `tests/diagnostics/declaration_shapes`, `generics_bodies`, `unknown_reasons`, `tests/run/c_core`, `c_expression_types`, `generics`, `local_types`, `vector_type_syntax`, `tests/project/test_index.sh:1170` | Delete each `_Generic` use with the expected lines and the output it gives. Where a case existed to type a `_Generic`, delete the case. |
| `tests/project/test_extract.sh:100` | Its expected message loses `_Generic`. |
| `register` in `tests/project/test_extract.sh:279, 341, 407-409` | Delete those cases. |
| `__FUNCTION__`, `__PRETTY_FUNCTION__` in `tests/run/function_names` | Delete those lines and their output. |
| `L'ab'` in `tests/diagnostics/exact_parameters/main.cove:236` | Delete the case and expected line 60. |
| `1.0df` in `tests/diagnostics/unknown_reasons/main.cove:83` | Delete the case and its expected line. |
| `int (x)` in `tests/diagnostics/declaration_shapes` (4, 9) and `return_list_auto_paren` (3, 6) | Drop the parentheses, or keep one line as the new error's case, with the expected lines updated. `tests/errors/declarator_name`'s `int (3);` keeps its message. |
| `sizeof(struct { int a; int b; })` in `tests/run/multiline_mapping/main.cove:118` | Name the struct before the use. Keep the line count with the declaration on the line above, so the test's mapping stays. |
| `gnu::cleanup` in `tests/project/test_mocks.sh:861-863`, `tests/project/test_index.sh:645` | Delete those cases. |
| prototypes before definitions in `tests/diagnostics/inlining/main.cove` (`pong` 34/40, `spread` 56/62) and `tests/project/test_query.sh:205` | Delete the prototypes, keeping the line numbers with blank or comment lines, or update the expected lines. |

### Migrated: own `#include`

Each moves to `import c "…";` at the top unless the row says otherwise. Keep line numbers by sharing an import line (`import c "a.h"; import c "b.h";`) or by leaving a blank line where the include was.

| Test | Change |
|---|---|
| `tests/errors/include_cove` | `expect` becomes `'#include' cannot be used in a Cove file`. |
| `tests/errors/include_missing` | Delete: `tests/errors/c_header_missing` covers it. |
| `tests/errors/import_after_include` → `import_after_directive` | Line 1 becomes `#pragma GCC diagnostic warning "-Wformat"`, and `expect` stays `main.cove:2:1: …`. |
| `tests/diagnostics/checked_names` | Lines 6, 29 and 108 become imports on line 6. Expected line 12 (TooEarly) goes. |
| `tests/diagnostics/c_name_clashes/main.cove:6` | `import c "twice.h";` on line 4, before `import lib; import reader;`. |
| `tests/diagnostics/macro_collisions` | Delete `above.cove`, `undone.cove` and their headers, their imports, and expected lines 4, 5, 11, 13, 14, 15 and 16. |
| `tests/diagnostics/macro_definitions` | Line 10 goes, and `limits.h` joins line 3. Expected lines 3-5 end `… brought in with 'import c' (spec 2.4)`, and the line numbers shift by none. |
| `tests/diagnostics/macro_places/main.cove:7` | Becomes an import beside `places.h`, and its comment changes. |
| `tests/diagnostics/module_c_visibility/own.cove` and `accept.cove` | Lines 3, 59 and 5 become imports. Expected lines 3, 6, 23, 24, 25 and 27 go, and the collision lines stay. |
| `tests/diagnostics/unused_imports/incl.cove:3` | Becomes an import; the test still expects no warning for `import std::libc::io;`. |
| `tests/run/preprocessor_names`, `module_c_files/a.cove`, `macro_guards/main.cove` (`recap.h`), `macro_guards/lib.cove`, `macro_guards/pts.cove` | Become imports; fix their comments. |
| `tests/run/macro_guards/flip.cove` | Delete it with `flip.h`, its import and its output value. |
| `tests/project/fixture/source/net/greet.cove` | Becomes `import c "stdio.h";`, `import c "net/greeting.h";`, a blank line, `#ifndef QUIET_GREET`, `#pragma GCC diagnostic warning "-Wformat"`, `#endif`, so `void hello()` stays on line 7. `greeting.h` becomes `#ifndef GREETING` / `#define GREETING "hello"` / `#endif`. |
| `tests/project/test_unseen_c.sh:10-25` | Its comment changes. Line 13 greps the kept `#pragma` line. The `-DGREETING` build adds `--cflag -DQUIET_GREET` and checks that the `#pragma` line is gone. |
| `tests/project/test_settings.sh`, `test_project_file.sh:68`, `test_debug_info.sh`, `test_build.sh:37` | Unchanged, as greet.cove's lines and GREETING keep their meaning; run them. |
| `tests/project/test_c_probe.sh` | 28 and 34 become imports at the top. Lines 48 and 66 (TooEarly) go. Re-derive the run counts at 55, 61, 70, 73 and 77 from the probe's new rule, the name alone after the C file. |
| `tests/project/test_cove_test.sh:600` | Becomes an import after `import std::test;`, and its comment at 595-596 goes. |
| `tests/project/test_scripts.sh:83` | Becomes `import c "stdlib.h";`, and the point "a `#` line that is not `#!`" moves to a `#pragma GCC diagnostic warning "-Wformat"` line. |
| `tests/project/test_module_c_files.sh:38-42` | Delete the block. Keep the `sed` that `s/^import own;/…/` at 59 relies on. |
| `tests/project/test_incremental.sh:138` | `sed -i '1i import c "gone.h";'` in place of `echo >>`. |
| `tests/project/test_generics.sh:12, 24` | Line 12 becomes a `#pragma GCC diagnostic warning "-Wformat"` line, and 24 greps it after the `#line 4` mapping. |
| `tests/project/test_index.sh:903, 1128` | Become imports, with a blank line in place. The `csee` expectations at 1243-1244 go, and an `importstmt` line is added for each. |
| `tests/project/test_vscode.sh:870-884` | Delete: own-include completion. |
| `tests/project/test_vscode.sh:1306, 2137` | Become imports; at 2137 the import goes on line 1 and `sigxChange(1, 5, …)` at 2149 becomes line 2. |
| `tests/project/test_vscode.sh:1351` | Becomes an import on line 1; every `box.cove` position at 1374-1378 shifts by one line. |
| `tests/project/test_vscode.sh:1529, 1960` | The include line becomes a `#pragma weak area` (or `mix`) line, keeping the case "a preprocessor line, which cove does not read". Update the expected column at 1563, 1619 and 2015 to that word's, and add the `import c` on the blank line 3. |

---

## Documentation Impact

### `docs/spec.md`

- **1 Overview ([line 7](../docs/spec.md#L7)):** "Cove is C23 plus seven additions: …" becomes "Cove is the C of section 7.1 plus seven additions: …". "Everything not specified here follows ISO C23" becomes "What this document does not specify means what ISO C23 says". The goal "Most valid C remains valid Cove" becomes "The C that section 7.1 lists stays valid, with C23's meaning".
- **2.4:**
    - The bullet at [line 106](../docs/spec.md#L106) loses every sentence about a file's own `#include`: from "A file's own preprocessor lines are read with its C file, …" up to the end of "… A list such a body would include is a macro in a header instead, …". In their place: "A file's `#error`, `#warning` and `#pragma` lines stay where they stand in the module's `.c`; any other preprocessor line is an error (7.1)." The `#error` sentence stays.
    - Rule 1 at [line 115](../docs/spec.md#L115) goes, and the rules renumber.
    - Rule 3 at [117](../docs/spec.md#L117) loses "or a function the file's `#include "local.h"` declares".
    - Rule 5 at [119](../docs/spec.md#L119) reads "… asked of the C compiler … after the module's C file", in place of "at its place among the file's preprocessor lines, so that the compiler's own preprocessor decides what the name sees".
    - In [131](../docs/spec.md#L131) and [133](../docs/spec.md#L133), "after the file's own preprocessor lines", "where the header of an own `#include` removes the macro …" and "those of the headers its own `#include`s bring" go.
    - "a decimal floating literal" at [112](../docs/spec.md#L112) goes.
    - [Line 135](../docs/spec.md#L135) becomes "`#include` is an error in a Cove file (7.1): a module comes in with `import`, a C header with `import c`."
- **7:** "Cove is close to a superset of C23; …" ([line 638](../docs/spec.md#L638)) becomes "Section 7.1 lists the C a Cove file holds; the rest of this section gives the rules Cove adds to it and how it lowers."
- **7.1:** replace the section with [Addendum: Spec 7.1](#addendum-spec-71).
- **7.10:** `__int128_t` is now an error naming `int128_t`.
- **7.11:** `[[gnu::vector_size]]` elsewhere is an error.
- **8.5:** "after the module's preprocessor lines" ([line 1215](../docs/spec.md#L1215)) becomes "after the module's code".

### Other documents

- **`README.md`:**
    - line 3, "Cove is C23 with modules, …", becomes "Cove is a fixed list of C23 with modules, …";
    - a new feature line before "Syntax changes" (line 76): "Supported C: a fixed list of C23, and an error naming the form to write for everything else, so every construct a file holds is one Cove's checks read ([why](docs/rationale.md#supported-c))";
    - the 128-bit line keeps "C's `__int128` works".
- **`docs/tour.md`:** line 32 becomes "**`import c` instead of `#include`.** It reads the header's declarations through Clang; `#include` is an error in a Cove file." Line 5's "C23 with a handful of additions" names "a fixed list of C23".
- **`docs/from-c.md`:**
    - **"C that Cove rejects" rows:**
        - `#include "geo.cove"` and the X-macro row merge into one: `#include` anywhere, with `import name;`, `import c "h";`, and a C header for a conditional include;
        - add `_Generic` (generic or typed function), a VLA (constant length or allocation; a pointer parameter), `register` (delete), `__attribute__((x))` (`[[gnu::x]]`), a prototype before its definition (delete it), `_Noreturn` (`[[noreturn]]`), `_Bool` and the C11 spellings, `__typeof__` (`typeof`), statement expressions and the other GNU forms (spec 7.1), `#line`;
        - the rule links point to `spec.md#71-supported-c`;
        - line 146 links "[Spec 7.1] lists the C a Cove file holds".
    - **C-patterns table:**
        - the X-macro row's last clause becomes "an `#include` is an error";
        - add "`#ifdef _WIN32` around `#include <windows.h>`" → "the condition and the include in a C header of your own, `import c "platform.h";`" ([Supported C](rationale.md#supported-c));
        - add "`_Generic` over a value's type" → "a generic function".
- **`docs/rationale.md`:**
    - Line 10's link becomes `#71-supported-c`.
    - "Checked names and calls" (462-474) loses the misplaced-include paragraph.
    - **"Macros by place" (628-665):**
        - The example's `#include "recap.h"` becomes `import c "recap.h";`, and its generated C shows the header in the `.c`'s includes.
        - The first paragraph says: a macro means the definition its module's C file leaves, the same in the `.c` and the headers, and the code other modules read gets its module's definitions back around it.
        - The Cost paragraph loses the per-`#include` batch and the two-scope question.
    - The `register` entry of "What Cove leaves out" (around 1365), if any, goes.
    - **New section "Supported C", before "Syntax changes":**
        - **What:** a fixed list, each rejection naming the form to write.
        - **Example:** a `cove` fragment with `_Bool`, `__attribute__((cold))` and `register` beside the Cove form, `bool`, `[[gnu::cold]]` and nothing.
        - **Why:**
            - every construct a file holds is one Cove's checks, lowering and editor read, so no construct reaches the C compiler unread;
            - without macros, `_Generic`, statement expressions and `__extension__` lose their reason;
            - a positional `#include` needed per-line macro records and three findings that an `import c` header does not;
            - a VLA's length is judged where Cove has the names.
        - **Cost:** porting renames and deletions; a conditional include moves into a C header; a function-like macro's call as an array length warns.
        - **Not chosen:**
            - "C23 plus" with a table of exceptions, which left every unlisted extension to the compiler;
            - `-Werror=vla` on the generated C, which fires on project headers' VLA parameters and reports only at the build, in the compiler's words;
            - keeping `#include` with positional visibility.
- **`docs/build.md`:**
    - 104 drops "and of the headers its own `#include`s bring";
    - 114's own-include reliance goes;
    - 244's "at its place among the file's preprocessor lines" becomes "after the module's C file", and adds that a file with an `#error` is decided by the C compiler too;
    - delete the `csee` paragraph (408) and `csee` from the kinds list.
- **`docs/editors.md`:** 179 (the `register` refusal of Extract function) goes, and 282's own-include completion goes.
- **`docs/std/`:** no change; std uses none of the rejected forms.

### Decisions and architecture

- **`.agents/ssot/supported-c.md` (new):**
    - **Decisions:** the user's decisions of 2026-12-03 above, and the coordinator's rows as plan choices with the changes of the addendum.
    - **Plan choices:** the stage per rejection; the lexer rules on skipped lines; the build stopping after lexing; the word table, and the `::` exemption; `asm` as a name; VLAs judged by C23 6.6 in the checker.
    - **Known gaps, one line each:**
        - a function-like macro's call or a name only the compiler knows in an array length warns that Cove cannot tell, and the C compiler decides;
        - a header macro whose expansion reads a `const` object, which libclang folds (`#define N (n + 0)` with `static const int n = 4;`), counts as a constant length, so a VLA through it is not reported;
        - a `#pragma` among declarations does not reach what Cove prints elsewhere (type definitions into the types header, exported declarations and `inline` copies into the module's header, generic copies), so `#pragma pack` around a struct changes nothing;
        - `#warning` is shown by the C compiler at the build only.
    - Add its line to `.agents/ssot/README.md`: "[Supported C](supported-c.md): a fixed list; everything else an error naming the form; `#include` rejected; VLAs judged by C23 6.6; `#pragma` kept, placement unchecked." In the same index, the Preprocessor line's "a file's file-scope lines move to the top of its `.c`, up to the first in a body" becomes "own lines stay in place; only `#if` lines, `#error`, `#warning` and `#pragma`", the Checked names line's "an `#include` inside a body is an error" goes, and the Auto-deref line drops "and `_Generic`".
- **`preprocessor.md`:**
    - record the `#include` decision;
    - the plan choice that lines move to the top becomes "every kept own line stays in place; own lines are not part of libclang's C file";
    - the no-cove-macros choice "the stages after go on" becomes "the build stops after lexing every module";
    - delete the first known gap.
- **`c-headers.md`:**
    - delete the `MacroScope` and own-`#include` clauses of "Macro collisions" and "Macros by place" (one place per macro now);
    - delete the gaps "A `static` that a test file reaches …" and "A file-scope `#include` … relies on Cove declarations";
    - "editing any preprocessor line's text included" goes from the cache gap.
- **`checked-names.md`:** the 2026-12-01 ruling on `#include` in a body is superseded by the 2026-12-03 decision, so say so. Delete the plan choices at lines 24 and 28 and the gap "an unguarded header that a `.cove` file `#include`s is included twice".
- **Other area files:**
    - `inlining.md`: delete the first clause of the gap at line 11;
    - `generated-c.md` (19): delete "and the module's own `.c` when an own `#include` declares it";
    - `null-safe-access.md`, `editor-index.md`, `editor-refactoring.md` (66): delete the VM-type and VLA clauses, and the `register` refusal;
    - `vector-types.md` (11, 15): `vector_size` elsewhere is an error, so delete the gap clause;
    - `impls-and-traits.md` (32): delete the `alignas` gap, now an error;
    - `parsing.md`: the non-ASCII gap becomes "rejected (supported-c.md)" with the Unicode plan still open, and delete the tag-in-expression sentence;
    - `128-bit-integers.md` (15): `__int128_t` is an error naming `int128_t`;
    - `string-literals-as-str.md`: the `u8` check is the lexer's, on every line;
    - `unused-imports.md`, `c-name-warnings.md`, `editor-scope-completion.md` (13): delete the own-`#include` clauses and `csee`;
    - `asserts.md` (20): `__FUNCTION__` is an error;
    - `auto-deref.md` (3, 9): `_Generic` is gone;
    - `declarators.md`: add that a declarator name in parentheses and a second file-scope declaration are errors.
- **`ARCHITECTURE.md`:**
    - **item 2:**
        - "C23 plus Cove syntax" becomes "the C of spec 7.1 plus Cove syntax";
        - `report_unsupported_tokens` and the character checks;
        - delete `directive_places`, `report_misplaced_includes` and `report_u8_literals`;
        - the parser's checks;
        - no `MacroScope` or `c_scope`;
    - **item 4:** `length_operand`, the redeclaration error, no `generic_type`;
    - **item 5:** own lines print in place, and `MacroPlace` is a module;
    - **item 6:** one place per macro, no points, own records or own lines in the C file, the `#error` selection of `decide_conditionals`;
    - **item 9:** no `csee`.
- **`CLAUDE.md`:** line 3, "Cove is a C dialect: C23 plus modules, …", becomes "Cove is a C dialect: the fixed list of C23 that spec 7.1 gives, plus modules, …". Line 32 says "for the C of spec 7.1 plus Cove", and the C headers item drops "each module's own preprocessor lines". The user should see this edit in the review, as it is project instructions.

---

## Potential Challenges

- **Lexer errors that cascade.** The lexer goes on after each character-level error, taking the plain token or skipping the run. Mitigation: `lex_module` stops the build after lexing, so no parse sees them.
- **`error_count()` in `lex_module`.** Other modules' errors raise it too. Compare its value before and after the module's own lexing.
- **The header cache's format change.** The executable is in the key, so stale caches are never read. `tests/project/test_c_header_cache.sh` may grep cache lines (`cremoved`, `context <n> <m>`), so update its expectations.
- **Probe names lose their point.** Every `__cove_macro_`, `__cove_addr_`, `__cove_type_` and `__cove_gone_` reader parses the name with `probe_place`. Replace it with `name.substr(prefix.size())`, and grep for the prefixes.
- **`test_c_probe.sh`'s run counts.** These come from cache hits per digest, which change with the probe text. Derive them from the new rule rather than from a run.
- **Type names inside expressions.** `sizeof(int[n])`, casts and compound literals must reach `check_derived_exprs` for the VLA check. If one of them does not go through `check_type_exprs` today, call it there rather than adding a second walk.
- **Removing keywords changes `index.cpp`'s keyword completion** ([src/sema/index.cpp:1643](../src/sema/index.cpp#L1643)). Any test listing keywords drops the twelve.

---

## Critical Files

- [src/parse/parser.cpp:84-191](../src/parse/parser.cpp#L84) and [src/lex/lexer.cpp:393-412](../src/lex/lexer.cpp#L393): `report_macro_directive`, `macro_directive`, `lex_module`. These are the precedent for lexer rejections.
- [src/sema/c_headers.cpp:1418-1745](../src/sema/c_headers.cpp#L1418): the point probes, `probed_macros`, `probe_text`, `place_macros`, `read_macros`.
- [src/sema/c_headers.cpp:2187-2340](../src/sema/c_headers.cpp#L2187): `context`, `context_source`, `question_source`, `parse`.
- [src/sema/c_headers.cpp:3400-3475](../src/sema/c_headers.cpp#L3400): `find_in_c_file`, `macro_at`, `replacing_macro`.
- [src/sema/resolve.cpp:640-920](../src/sema/resolve.cpp#L640): `bind_c_name`, `macro_here`, `check_bound`, `own_line_problem`, `check_c_tag`.
- [src/backend/c_probe.cpp:180-215, 630-660, 760-890](../src/backend/c_probe.cpp#L180): the probes and `decide_conditionals`.
- [src/sema/check_constant.cpp:283-420](../src/sema/check_constant.cpp#L283): `constant_count`, `constant_value` and `named_constant`. These are the model for `length_operand`.
- [src/sema/collect.cpp:279-359](../src/sema/collect.cpp#L279): `collect_decl` and `merge_redeclaration`.
- [research/supported-c.md](../research/supported-c.md) (in the main tree, untracked): the inventory.

---

## Non-Goals

- **Unicode identifiers.** They are rejected until their own plan (`parsing.md`).
- **`??=`.** Spec 9's open question, not decided here.
- **C headers and header macros.** They stay full C.
- **Checking `#pragma`'s meaning or placement.** It is documented as a known gap.
- **Telling a function-like macro's call apart as a constant array length.** It warns that Cove cannot tell. A probe per call would answer it, but the warning is honest and the case is rare.[^macro-length]
- **Collapsing the other `definition ? definition : decl` sites.** They stay correct.
- **Clearer messages for the compound literal storage class and other existing rejections.** They keep theirs.

---

## Addendum: Spec 7.1

The new section, in the spec's style; the implementer writes it as given, adjusting only wording the tests show to be wrong.

> ### 7.1 Supported C
>
> A `.cove` file holds the C this section lists, beside Cove's additions, and each construct means what ISO C23 says unless this document says otherwise. Any other C is an error at its token or line that names the form to write, or says there is none. A rule of the lexical elements and preprocessor lines applies on a line the build skips too, as the file is the same in every build. C headers read with `import c` are full C, and so is what a header's macro expands to: `tgmath.h`'s `sqrt(x)` keeps its `_Generic`.
>
> **Lexical elements**
>
> - Comments, `//` and `/* */`. A `//` comment does not end in `\`.
> - Identifiers of ASCII letters, digits and `_`. A character beyond ASCII and a universal character name stand only in literals and comments (a Unicode design is open).
> - C23's keywords (6.4.1) but `register`, `_Generic`, `_Imaginary`, `_Noreturn`, `_Decimal32`, `_Decimal64`, `_Decimal128` and the C11 spellings `_Alignas`, `_Alignof`, `_Bool`, `_Static_assert` and `_Thread_local`; `__int128` (7.10); Cove's keywords (below).
> - Integer constants: decimal, octal, `0x` hexadecimal and `0b` binary, with `'` digit separators and the suffixes `u`, `l`, `ll`, `wb` and `uwb` in C23's combinations, in either case. Floating constants: decimal ones, and hexadecimal ones with a `p` exponent, with the suffixes `f` and `l` in either case.
> - Character constants of one character, plain or with `u`, `U` or `L`, with C23's escape sequences; a plain constant's characters are its bytes. String literals, plain or with `u`, `U` or `L`, joined when adjacent, and a header macro's name as a piece of one (2.4).
> - C23's punctuators but the digraphs `<:`, `:>`, `<%`, `%>` and `%:`, and Cove's `::`, `??` and `?.` (4.4).
> - A backslash-newline only inside a preprocessor line.
>
> **Preprocessor lines:** `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else` and `#endif`, which the C compiler decides first (2.4); `#error` and `#warning`; and `#pragma`, but `push_macro` and `pop_macro`. They stay where they stand in the module's `.c`. A `#pragma` is not checked, and it reaches only what the `.c` prints after it: a type definition, an exported declaration and a copy of a generic or `inline` function are printed into headers (5, 7.5, 8.5), so a `#pragma pack` before a struct does not change it.
>
> **Declarations:**
>
> - `typedef`, `extern`, `static`, `thread_local`, `constexpr` objects (7.13), `inline` (7.5), `auto` without a type (C23's inference), `const`, `volatile`, `restrict` and `_Atomic`;
> - `alignas` of a type or a constant on an object or a member;
> - `static_assert` with or without a message;
> - declarators of pointers, arrays and functions, nested ones included, as in `int (*f)(int)`, and abstract ones in type names;
> - array parameters with `static` and qualifiers, as `int a[static 4]`;
> - struct, union and enum definitions, unnamed ones in a typedef or a member, `struct X;`, flexible array members, bit-fields, anonymous members, and enums with a fixed underlying type;
> - `f()` as a prototype of no parameters;
> - block-scope `extern` declarations;
> - a typedef of a function type, and a function declared through it.
>
> A file-scope name is declared once in its module: a prototype before the definition, a tentative definition again or an `extern` before the definition is an error, since a name may be used before its declaration (2.3).
>
> **Types:**
>
> - `void`, `bool`, `char`, the integer and real floating types in C23's combinations;
> - `_BitInt(N)` (7.10);
> - `float _Complex`, `double _Complex` and `long double _Complex`;
> - `int128_t`, `uint128_t` and `__int128` (7.10);
> - vector types (7.11);
> - `typeof` and `typeof_unqual`.
>
> `_Float16`, `__bf16`, `__float128` and the `_FloatN` names are names only the C compiler knows (2.4). An array's length is an integer constant expression (C23 6.6). An operand that makes it none, as a local, a parameter, a variable that is not `constexpr`, a call or a header macro that expands to one, is an error: a variable-length array, and any variably modified type, `[*]` included, is not Cove. Where the length holds a function-like macro's call or a name only the C compiler knows, Cove cannot tell whether it is a constant, and a warning says so; an enum constant, `enum { N = MAX(2, 3) };`, names such a length, and the C compiler checks it.
>
> **Statements:** blocks, `if`, `else`, `while`, `do`, `for` with a declaration, `switch`, `case`, `default`, `break`, `continue`, `return`, `goto` and labels, C23's labels before declarations and at a block's end included, expression and null statements, and Cove's `defer` (7.12).
>
> **Expressions and initializers:**
>
> - C23's operators, the comma operator included;
> - casts and compound literals;
> - `sizeof` of a value or a type, and `alignof` of a type;
> - `nullptr`, `true` and `false`;
> - `__func__` (7.4);
> - names only the C compiler knows, as `__builtin_expect` and `__LINE__` (2.4);
> - brace lists with `.f =` and `[i] =` designators, nested ones, `{}` and `{0}`, each nested aggregate with its own braces (5.5).
>
> **Attributes:** C23's standard attributes in C23's places, with C23's `__name__` spellings of attribute names and prefixes; Cove's (`export`, `discardable`, `inline`, `test`, `bench`, `exact`); and a compiler's, with its prefix, as `[[gnu::cold]]`, but `gnu::mode`, `gnu::transparent_union` and `gnu::cleanup`, and `gnu::vector_size` other than after a typedef's name (7.11).
>
> **Not in Cove.** Each of these is an error that says what to write:
>
> | C | Write instead |
> | --- | --- |
> | `#include`, `#include_next` | `import c "header.h";`, or `import name;` for a Cove module, at the top; a conditional include in a C header of your own, imported (2.4) |
> | `#define`, `#undef`, `#pragma push_macro`, `#pragma pop_macro` | `constexpr`, an `enum`, an `inline` function, a generic, a `typedef`, a `-D` flag, or a C header (2.4) |
> | `#line`, `#embed`, `#ident`, `#assert`, a null `#`, `_Pragma` | nothing for `#line`, which Cove writes itself; a C header for `#embed`; `#pragma` for `_Pragma`; none for the rest |
> | `_Bool`, `_Alignas`, `_Alignof`, `_Static_assert`, `_Thread_local` | `bool`, `alignas`, `alignof`, `static_assert`, `thread_local` |
> | `__typeof__`, `__auto_type`, `__alignof__`, `__inline__`, `__restrict__`, `__const__`, `__volatile__`, `__signed__`, `__thread`, `__int128_t`, `__uint128_t`, `__FUNCTION__`, `__PRETTY_FUNCTION__`, and their forms without the trailing `__` | `typeof`, `auto`, `alignof`, `inline`, `restrict`, `const`, `volatile`, `signed`, `thread_local`, `int128_t`, `uint128_t`, `__func__` |
> | `_Noreturn` | `[[noreturn]]` |
> | `register` | nothing: delete it |
> | `_Generic` | a function for the type, or a generic function (8) |
> | `_Imaginary`, a complex integer type | a `_Complex` floating type |
> | `_Decimal32`, `_Decimal64`, `_Decimal128` and their `df`, `dd`, `dl` literals | none in Cove; a C header may declare them |
> | `__attribute__((…))`, `__declspec(…)` | `[[gnu::…]]`; none for `__declspec` |
> | `[[gnu::mode]]`, `[[gnu::transparent_union]]` | the type it would give, as `int8_t`; a C header for a transparent union |
> | `[[gnu::cleanup(f)]]` | `defer f(&x);` (7.12) |
> | `[[gnu::vector_size(n)]]` but after a typedef's name | `float<4>` (7.11) |
> | `__extension__`, `__label__`, `__real__`, `__imag__`, `__asm__` | nothing for `__extension__`; `creal`, `cimag`; none for `__label__`; a C header's `inline` function for `__asm__` |
> | statement expressions `({ … })`, case ranges `case 1 ... 3:`, computed `goto *p` and `&&label`, `a ?: b`, range designators `[0 ... 9] =`, designators `x: 1` | an `inline` function or a generic; one `case` each; a `switch`; `a ? a : b`, or `a ?? b` for a pointer (4.4); each index; `.x = 1` |
> | a K&R definition `int f(a) int a; { … }` | `int f(int a) { … }` |
> | `auto int x;` | `int x;`, or `auto x = …;` |
> | `int (x);`, a declarator name in parentheses | `int x;` |
> | `alignas` on a function | none |
> | a struct, union or enum defined in a type name or a parameter list, `sizeof(struct { int a; })` | a definition before it, named there |
> | `alignof(x)` of a value | `alignof(typeof(x))` |
> | a variable-length array, `[*]`, a variably modified type | a constant length, an allocation, or a pointer parameter (above) |
> | a second file-scope declaration of a name, as a prototype before its definition | one declaration (above) |
> | `int a, b;` and other declaration lists | one declarator per declaration (7.3) |
> | `struct A { … } a;` | `struct A { … }` and `A a;` (7.2) |
> | a brace list that leaves out a nested aggregate's braces | its braces, `{ { "one", 1 }, 2 }` (5.5) |
> | `(alignas(16) int[4]){ … }` | a declared object, `alignas(16) int a[4] = { … };` |
> | `u8"é"`, `u8'a'` | `"é"`, `(unsigned char)'a'` (2.4) |
> | `'ab'`, `L'ab'`, a plain `'é'` | one character, a string, or `U'é'` |
> | a number with another suffix or form, as `1.0f16`, `2.0i`, `1q`, `09`, `0x1.0` | a cast, as `(_Float16)1.0`, or the number in C23's form |
> | a digraph | the plain token |
> | a character beyond ASCII or a universal character name in a name | an ASCII name |
> | a backslash-newline outside a preprocessor line, a `//` comment ending in `\` | one line; no `\` |
> | an attribute without a prefix that is neither C23's nor Cove's, as `[[noinline]]` | the prefix, `[[gnu::noinline]]` |
>
> **Changed meanings:**
>
> - **New keywords.** `import`, `impl`, `trait`, `compose`, `defer` (7.12), `self`, `Self`, `int128_t` and `uint128_t` (7.10) are keywords.
> - **Tags.** A struct, union or enum tag declared in Cove, by a definition or by `struct Node;`, is a type name (`Node n;` means `struct Node n;`), but naming a tag, as in `struct stat st;`, does not make it one.
> - **Must-use results.** A non-void result is must-use (6.1).
> - **Operators.** `::` qualifies a name (2.5), and `??` and `?.` are null-safe access (4.4), where `?.` before a digit keeps its C meaning.
> - **Names.** A name declared in Cove has no `__`, while a C name may.
> - **Files.** A source file uses LF line endings, and a first line starting with `#!` is ignored (2.1).
> - **Imports.** `import` comes only at the top.
> - **Vectors.** `==` and `!=` on two vectors give one `bool` (7.11).
> - **`_BitInt`.** `_BitInt(N)` takes a decimal width.
> - **Conditionals.** A file's `#if` lines are decided before Cove reads it, so code on a line the build skips is not checked (2.4).
> - **Macros.** A function-like macro's call where only a type may come names one (2.4). A local, parameter, label or field does not have a macro's name (2.4). A member call that a function-like macro replaces is an error (2.4).

Rows of the old table that move unchanged into "Changed meanings" keep their wording from [docs/spec.md:644-664](../docs/spec.md#L644).

---

## Addendum: Rows changed from the report

| Row | Report | This plan | Why |
|---|---|---|---|
| S8 | reject `asm` statements | `asm` stays a name; only `__asm__` and `__asm` are rejected words | C23 has no `asm` keyword; gcc 13 and clang 18 under `-std=c2x` give `asm("nop")` an undeclared-function diagnostic (checked) |
| L2 | reject backslash-newline between tokens | also inside a literal and at a `//` comment's end | the lexer also splices it inside literals (`lex_quoted:301`), and a `//` comment ending in `\` reads otherwise than C |
| P11 | keep `#error`, `#warning`, moved to the top | kept, printed in place; `decide_conditionals` also asks about a file with `#error` | the move existed for `#include`; own lines leave libclang's reading, so `cove check` needs the compiler's run to see a lone `#error` |
| L13 | reject (as today, kept lines) | the lexer checks it, on every line | one place for literal rules; deletes `report_u8_literals` |
| P12 | reject (as today); later stages go on | the build stops after lexing | one rule for every lexer rejection; going on after an erased `#include` or word would flood unrelated errors |
| D3, D4, D7, E6, T5, T6 | reject | the words also leave `KEYWORDS` and the grammar | the table rejects them before the parser, so their parser support and keyword status can go |
| T16, A8 | `__typeof__`, `__auto_type`, `__attribute__` | adds GCC's other alternate keywords, `__inline__`, `__restrict__`, `__const__`, `__volatile__`, `__signed__`, `__thread`, and the forms without trailing `__` | the inventory missed them; each has a C23 spelling |
| A2 | keep `__name__` spellings | kept, by not checking a word next to `::` | `[[__gnu__::__const__]]` would otherwise meet the `__const__` row |
| T10 | user's call, `-Werror=vla` proposed | Cove's checker by C23 6.6 | [^vla-compiler] |
| P6 | "passed through in place" | rejected; it was in fact treated as `#include` | `directive_name` reads letters only (`lexer.cpp:389`) |
| L22 | "Digraphs are not supported yet" is the message | that text is a code comment; digraphs lex as two tokens today | the message is new |
| D25 | uses "not counted" | three prototype pairs, in `tests/diagnostics/inlining` and `test_query.sh` | counted for the migration |
| E8 | not parsed (not verified) | already rejected with generic messages; a specific one added | `parse_alignof` always reads a type name |

---

## Notes

[^budget]: Estimate of the removals, by the spans of what goes:
    - `c_headers.cpp`/`.h`: about 180 (points, own records, `MacroScope`, own-line context, cache lines);
    - parser files: about 200 (directive places, misplaced and `u8` reports, `c_scope`, `declares_static`, `_Generic`'s parse, the keywords' tables and branches);
    - `check*.cpp`: about 100 (`generic_type`, `ExactDeclarations`, decimal and several-character branches, copy blocker);
    - `resolve.cpp`: about 65;
    - `index.cpp`: about 50 (`own_c_names`);
    - `emit_c.cpp` and `c_printer.cpp`: about 60;
    - `names.cpp` and `program.h`: about 35;
    - `c_probe.cpp`: about 25;
    - `ast.h`/`.cpp`: about 27;
    - `extract.cpp`: about 17;
    - `collect.cpp`: about 23;
    - the rest: about 20.

    That is about 800 in all; the budget asks for 650 to leave room for spans that are smaller than measured.

    The additions:
    - the lexer's table and token checks, about 125;
    - the character checks, about 30;
    - the parser's checks and `AttributePlace`, about 90;
    - `length_operand` and its call, about 50;
    - the redeclaration error, about 10.

    That is about 305, most of it message text. The brief's estimate of 100 to 150 lines of messages left out the number grammar, the character count and the VLA judgement, which the exact errors need.

[^precedent]: The precedent is the rejection of `u8` literals (commit 228ee53c) and of `#define` lines (the no-cove-macros merge, 67aa3d67). Each is a check at the first stage that sees the form, with a message naming the form to write, and the deletion of the support only the form needed (`string_literal_type`'s `u8` rule). The redeclaration error follows `report_redefinition` ([src/sema/collect.cpp:341](../src/sema/collect.cpp#L341)), with its note at the earlier declaration. The VLA judgement follows `named_constant` and spec 7.13's cannot-tell errors.

[^stop-after-lex]: No-cove-macros erased a `#define` line and went on. That suits a line whose removal leaves valid code. An erased `#include` would leave every name of its header undeclared. An erased `register` would be harmless, but an erased `__attribute__` or `_Generic` leaves a parenthesized group that fails to parse. One rule for all of them, stopping once every module is lexed, reports each rejection exactly once, and adds no unrelated error. It is the behaviour of any other lexical error ([src/main.cpp:684-690](../src/main.cpp#L684)).

[^asm]: Checked on 2026-12-03 with `void f(void) { asm("nop"); }` under `-std=c2x`. gcc 13 warns "implicit declaration of function 'asm'", and clang 18 errors with "use of undeclared identifier 'asm'". Cove's name probe asks the configured compiler, so `asm` gets the ordinary answer with no rule of its own.

[^include-next]: `directive_name` reads `word_at(…, false)`, letters only ([src/lex/lexer.cpp:389](../src/lex/lexer.cpp#L389)). So `#include_next` was `include`, hoisted and read as an `#include`, against the report's reading. The rejection covers it either way, and reading the whole name gives the message the right directive.

[^error-line]: An `#error` that applies stops the build where it stands. `decide_conditionals` already reports the compiler's errors at their lines ("an error it reports at a line, as an active `#error`, is reported there", spec 2.4). Selecting the files with an `#error` costs nothing for the others.

[^vla-compiler]: The coordinator proposed `-Werror=vla` on Cove modules' C. Checked on 2026-12-03, with gcc 13.3 and clang 18.1:
    - On the command line, the flag fires on a project header's `static inline int sum(int n, int a[n])`, on a prototype with `[*]` and on one with `int (*a)[n]`, all included with `-I`. It does not fire on them with `-isystem`. So it cannot judge Cove-written code only.
    - `#pragma GCC diagnostic error "-Wvla"` after the includes limits it to the code after it, in both compilers, macro expansions at Cove lines included. But Cove's generated C mixes header includes with its own text: a types header holds the module's headers, then its type definitions, and copies live in headers. So it would need a push and pop around each include.
    - Either way the compiler reports only at `cove build`, never in `cove check` or the editor. Its words, gcc's "ISO C90 forbids variable length array", name neither Cove's rule nor a form to write.

    Cove's checker has the information instead. Resolution says what each name of a length is, and `CName` already records a header macro's value, address and effects. C23 6.6 decides constness by its operands, not by values, so the judgement needs no evaluation Cove lacks. Where only the compiler knows the expansion, Cove says it cannot tell rather than guessing.

[^macro-length]: Exactness for a function-like macro's call would mean asking libclang, per call, whether its expansion is an integer constant expression with its arguments' own constness. That is a new question kind in `check_macros.cpp`, about 40 lines. Spec 7.13's exact parameters do not evaluate macro calls either. The warning tells the user the truth, and an enum constant answers it.

---

## Implementation Notes

- **Size.** `src/` adds 1030 lines and removes 1544 (net −514), 712 of the added lines code, against a budget of at most 330 added (230 code) and net −320. The net and the removals fit; the additions do not. About 450 of them are new code (the lexer's word table, messages, directive and literal checks, the parser's checks, `length_operand`), and the rest are lines changed in place, as each signature that lost its `MacroScope` and each rewritten probe function counts as added too, which the plan's estimate left out. The number grammar and the character count are regular expressions (`INTEGER_CONSTANT`, `FLOATING_CONSTANT`, `ONE_CHARACTER`) rather than the planned `valid_integer`, `valid_floating` and character counter, to save about 100 lines.
- **`alignas` on a function** is reported by the checker (`check_group`), not by `parse_init_declarator`: `parse_alignment_specifier` defers its operand, so the parser does not know it yet, and the checker's group has it without a new flag.
- **A complex integer type** is an `error()` and parses on as `double _Complex`, so the other declaration errors of a file still show.
- **`length_operand` alone** decides an array length; `constant_count` is not asked first, as every length it computes is one whose operands `length_operand` finds constant.
- **`auto`**: after `auto`, `parse_decl_specifiers` no longer forces an unknown name to be a type, so a file-scope `auto x = 1;`, which failed to parse before, is the inferred declaration, and `auto T x;` with a type `T` is the `auto` error. The return-list condition for `auto (x)` stays, so that `(x)` after `auto` is a declarator, whose parentheses `parse_declarator` reports (`tests/diagnostics/return_list_auto_paren`).
- **K&R**: the check does not fire at a `const` after a file-scope function's parameter list, which keeps its own error (`tests/errors/const_function_at_file_scope`).
- **`-include` flags**: a file a `-include` flag brings was recorded in the deleted `OWN_INCLUDES` entry, as its `#include` is no header line; it now goes to the `COMMAND_LINE` entry, with the `-D` flags' macros (`note_inclusion`, `entries_of`; `tests/project/test_incremental.sh`).
- **A body's `#pragma` in copies** was checked: an `inline` function's copy in the module's header and a generic's copy both print it (manual run, recorded in `supported-c.md`'s decision).
- **Test migrations beyond the plan's table**, for the revision that makes a file-scope `#pragma` an error and for forms the table missed: the fixture's `net/greet.cove` keeps a declaration under `#ifndef QUIET_GREET` instead of a `#pragma`; `test_vscode.sh`'s rename and change-signature cases use `#ifdef area`/`#ifdef mix` lines as the preprocessor line Cove does not read, its non-ASCII identifiers moved into a string literal or became ASCII (`Flaeche`), and its change-signature project lost `twice`'s prototype, its parenthesized `wrapped` and the case that tested it; `test_index.sh`'s facts test lost its VLA lines and its `_Generic`; `test_empty_modules.sh` takes either compiler's `#error` text, as the C compiler now reports it; `test_inlining.sh`'s `alignas` case is Cove's error; `test_scripts.sh`'s stray `#` lines are Cove's errors; the orphaned modules and headers of `macro_collisions` (`hid.cove`, `hidden.h`, `chars.cove`) and of `unsupported_directives` were deleted with them.
- **Review round (one, read-only reviewers), fixes and their invariants:**
    - The K&R error fires only when the parameter list has K&R's shape, every parameter a bare name pass 1 reads as an unnamed type, then a declaration starts; a missing `;` after a prototype keeps `expected ';'` (`tests/errors/prototype_missing_semicolon`). Only `parse_init_declarator` reads it.
    - `alignof` of a lone name no scope declares is parsed as a type again, so `alignof(_Float16)` stays valid and a misspelt type gets resolution's error; a local, which a scope declares, keeps the `alignof` error.
    - A plain `_Complex x;` keeps C's "invalid combination" error instead of the complex-integer one; an array length that calls a name only the compiler knows says so rather than "macro call"; `#embed`'s message no longer says it has no form.
    - Where a `#pragma` stands is judged on the kept lines; the spec says so and `supported-c.md` records the gap (the reviewer's option (a), a decision for the user).
    - Stale text the reviewers found in the spec, the guides, `ARCHITECTURE.md` and code comments was corrected.
- **Rebase:** onto local main at cf9f3ce2 (editor import completion, import list reasons, project-only test files). Conflicts in `src/backend/c_probe.cpp` (main's `stop_since` around the kept probe, kept with `first_decided`), `src/parse/parser.cpp` (main's `error_stopping` in the deleted `report_misplaced_includes`; `lex_module` now calls `stop_since` too), `editors/vscode/index.js` (main's `importable` beside the deleted `csee`), `docs/build.md` and `ARCHITECTURE.md`, merged by sentence. `test_index.sh`'s case that a `u8` literal stops nothing became one that it stops the check, as every lexer rejection does.
