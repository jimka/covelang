# A fixed list of the C that `.cove` files support

Research report, 2026-12-03. Question: should Cove replace "C23 plus Cove's features" with a fixed, positive list of the C syntax a `.cove` file may hold, anything else being an error that names the supported form? Scope: C written in `.cove` files only. Headers read through `import c` stay full C, read by libclang and compiled by the C compiler. The preprocessor decisions of 2026-12-03 (`.agents/ssot/preprocessor.md`, `brace-lists.md`, `string-literals-as-str.md`) are taken as given.

## Summary

The inventory below has 118 rows. The recommendations are:

- **keep: 56**;
- **reject: 54**. Of these, 15 are already errors today, 17 are not parsed today (they fail with a syntax error or an unrelated message), and 22 are accepted today and would change;
- **user's call: 8**.

**Code the rejections would delete:** about 190 to 200 lines, from the 22 rejections of forms accepted today. About 130 of them are `_Generic`. The rest are small: the decimal floating types (~12), `_Noreturn` (~10), parenthesized declarator names (~10), `register` (~8), `gnu::cleanup`'s mock check (~8), the C11 keyword spellings (~6) and a few lines each elsewhere. Exact error messages for the rejected forms would add an estimated 100 to 150 lines: one check per form, most of them 3 to 5 lines in the lexer or parser. The not-parsed forms need no support today, only a clearer message. If the user's-call items were all rejected, about 430 more lines would go, nearly all of them the support for a file's own `#include` (~400).

**User's-call items**, each with its trade-off:

1. **`#include` of a C header in a `.cove` file** (P3). Rejecting it deletes about 400 lines (own-line places, TooEarly, OwnLineInHeader, UndefinedMacro, point markers, the two macro scopes) and five known gaps. But it removes the only way to include a header conditionally (`#ifdef X` around `#include`), since imports come before every preprocessor line. It also removes the only way to use a header's names privately, since `import c` passes them on to the module's importers.
2. **`#pragma`** (P9). Keeping it lets OpenMP, `GCC unroll` and `GCC diagnostic` pragmas work as in C, but leaves what they do unchecked, and leaves to the C compiler where they fall against Cove's lowering (temporaries and `defer` copies before a loop). Rejecting it closes the source side but leaves statement pragmas with no form at all.
3. **Redundant file-scope redeclarations** (D25: prototypes, tentative definitions, `extern` before a definition). By reading `merge_redeclaration`, Cove merges them without comparing types, so a mismatch is the C compiler's to report. Rejecting them is exact and deletes the merge (~25 lines), since Cove needs no forward declarations. Keeping them lets pasted C keep its prototypes, and to be exact Cove would then have to compare the types.
4. **`_Float16`, `__bf16`, `__float128` and the `_FloatN` names written in Cove** (T7). Rejecting them removes a source of types Cove cannot tell. But until Cove models these types, half-precision or quad storage could not be declared in Cove at all, only passed through `float` or `double` to a header's functions.
5. **`__int128` spelled as in GCC** (T8). Rejecting it leaves one spelling, `int128_t`, which is exact either way. It would reverse the user's decision of 2026-11-26 that the frontend accepts C's `__int128` for pasted C.
6. **Variable-length arrays and variably modified types, `[*]` included** (T10). Rejecting them removes the VM-type gaps of `??` and `?.` (`typeof` evaluates a VM operand again, a `goto` past one fails), of the editor index and of extract function. The catch is that Cove would have to tell a run-time length from a constant one it does not evaluate, such as a header macro's value, which only the C compiler can answer today.
7. **Non-ASCII bytes in identifiers** (L19). Rejecting every byte ≥ 0x80 outside literals and comments takes about 5 lines and turns the typographic-quote case (`printf(“hi”)`) into an exact error. It decides that question before the separate Unicode-identifiers plan the user asked for (`parsing.md`).
8. **`??=`** (L20). C23 has no trigraphs, so the spelling is free. Whether it becomes null-coalescing assignment is spec 9's open question, so the list should leave it out without deciding it.

## How this was checked

- **Code.** I read `src/lex/lexer.cpp` in full. I read the parser's declaration, statement and expression files, and the relevant parts of `parser.cpp`, `check_expr.cpp`, `check_constant.cpp`, `check_type.cpp`, `resolve.cpp`, `c_headers.cpp`, `c_printer.cpp`, `emit_c.cpp` and `c_probe.cpp`. I also read the parser and checker paragraphs of `ARCHITECTURE.md`, spec 1, 2.4, 7.1 to 7.4 and 9, and the known gaps of every file in `.agents/ssot/`.
- **Nothing was run.** `build/debug_checked/cove` (mtime 1796067062) and `build/release/cove` are older than the last commit (1796291298), and about 30 commits, the four 2026-12-03 rejections among them, came after them. Every "accepted today" claim therefore comes from reading the code. Claims marked *not verified* are inferences from the code that a run would have to confirm.
- **Line counts.** These are spans of the functions involved, doc comments included, measured with a script. "~" marks an estimate where the code is spread across shared functions. The counts cover code that exists only for the construct, so the shared core (declarators, operators) is given as "core".
- **Use counts.** These come from a token-level scan in the scratchpad. It skips comments, splits literals and identifiers as Cove's lexer does, and drops import statements. It covered the 34 `.cove` files of `lib/std`, the 642 of `tests/` (`tests/std/source` included) and the 132 `cove` blocks of `README.md`, `docs/*.md` and `docs/std/*.md`. Counts are occurrences in a number of files, with one example path. Test counts include the tests that exist to check the construct itself. Docs blocks include fragments. Counts for compound literals, labels and bit-fields are approximate, as they come from token shapes rather than a parse.

## A pattern worth stating

With no macros of its own, a `.cove` file loses the main reason C has several constructs: `_Generic`, `##` and `#`, GNU statement expressions, `__extension__`, `_Pragma` and most uses of the comma operator outside `for`. A header macro that expands to them is still C, typed by libclang (`tgmath.h`'s `_Generic` keeps working). Written directly in Cove, `_Generic` selects on a type the writer already knows, and inside a generic body Cove already rejects it when it depends on a type parameter.

## Inventory

The **Accepted today?** column uses four values: *yes*; *passed through*, meaning accepted and printed for the C compiler unchecked; *rejected*, meaning already an error; and *not parsed*, meaning a syntax error or an unrelated message today. The **Uses** column gives occurrences in files, for std / tests / docs.

### Lexical

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| L1 | Comments `//` and `/* */` | yes; the editor records them | `Lexer::skip_comment_or_continuation`, `skip_block_comment` (~50, shared with the editor's records) | 581 in 34 / ~1,340 in ~350 / ~220 in ~110; e.g. `lib/std/bench.cove` | **keep**: core, exact |
| L2 | Backslash-newline outside preprocessor lines | yes, but differently from C: it is skipped only between tokens, so it splits an identifier or number, and a `//` comment ending in `\` ends at the newline, where C23 5.1.1.2 continues it onto the next line | 3 lines in `skip_comment_or_continuation` | 0 / 0 / 0 | **reject**: unused, and Cove's reading differs from C's; keep it in preprocessor lines (L3) |
| L3 | Backslash-newline inside preprocessor lines | passed through | `lex_directive`, `after_gap` (~10) | not counted separately | **keep**: needed for long `#if` lines; the C compiler reads them |
| L4 | Integer constants: decimal, `0x`, octal, `0b` (C23), suffixes `u`, `l`, `ll` | yes; Cove computes the value and the C23 6.4.4.1 type | `integer_literal_value` (41), `integer_literal_type` (50) | hex 49 in 1 / 27 in 7 / 2 in 2; binary and octal 0; e.g. `lib/std/text/utf8.cove` | **keep**: core, exact |
| L5 | Digit separators `1'000` (C23) | yes; stripped for older compilers | `strip_digit_separators` (12), 1 lexer line | 0 / 2 in 2 / 0; e.g. `tests/run/c_core/main.cove` | **keep**: C23, exact, cheap |
| L6 | `wb` and `uwb` suffixes | yes; least width; beyond 64 bits a type Cove cannot tell | ~10 in `integer_literal_type` | 0 / 4 in 1 / 0; `tests/diagnostics/unknown_reasons/main.cove` | **keep**: goes with `_BitInt` (T2, the user's decision) |
| L7 | Floating constants, decimal and hex, suffixes `f` and `l` | yes | `float_literal_type` (15), `is_float_literal` (9) | `f` 0 / 22 in 14 / 11 in 6; hex float 0 / 3 in 2 / 0 | **keep**: core, exact |
| L8 | Decimal floating suffixes `df`, `dd`, `dl` | yes, with a type Cove cannot tell | 4 in `float_literal_type` | 0 / 1 in 1 / 0; `tests/diagnostics/unknown_reasons/main.cove` | **reject**: with `_Decimal*` (T6); clang 18 has neither |
| L9 | Any other suffix or malformed number: GNU `i`/`j` imaginary, `f16`, `f32`, `f64`, `f128`, `bf16`, `q`, `w`, and `09`, `1.2.3`, `0x` | yes, but mistyped. By reading, `float_literal_type` gives `1.0f16` and `2.0fi` `double` and `1.0if` `float`, and an integer literal `integer_literal_value` cannot parse gets the untold reason "the implementation chooses the type"; the C compiler then types or rejects it otherwise (*not verified*) | none | 0 / 0 / 0 | **reject**: checking C23 6.4.4's grammar (~20 lines to add) gives an exact error where today Cove gives a wrong type |
| L10 | Plain character constants | yes, `int` | core | many | **keep** |
| L11 | `u`, `U`, `L` character constants | yes, typed by libclang in the module's C file | `prefixed_character_type` (18), `prefixed_character` (7) | 0 / 5 in 4 / 0; e.g. `tests/diagnostics/unknown_reasons/main.cove` | **keep**: exact through libclang; needed for `wchar_t` and `char32_t` APIs |
| L12 | Multi-character constants `'ab'` | yes, `int`, but the value is implementation-defined, so the constant evaluator gives none and `[[exact]]` cannot tell | none (`single_character` returns no value) | 0 / 1 in 1 / 0; `tests/diagnostics/exact_parameters/main.cove` | **reject**: implementation-defined (C23 6.4.4.5), a cannot-tell source, and gcc warns about it anyway |
| L13 | `u8` string literals and character constants | rejected (decided 2026-12-03) | `report_u8_literals` (14) | 0 / 4 in 1 / 0 | **reject** (as today) |
| L14 | Plain string literals, and `u`, `U`, `L` ones | yes; a prefixed literal is typed by libclang | `string_literal_type` (52, shared with L16 and L17) | `L` 0 / 4 in 2 / 0, `u` 0 / 2 in 2 / 0; e.g. `tests/diagnostics/string_pieces/main.cove` | **keep**: exact |
| L15 | Escapes: simple, octal, `\x`, `\u` and `\U` inside literals | yes; evaluated in character constants | `next_character` (58), `character_body` (10) | octal in characters 7 in 2 / 7 in 3 / 2 in 2; `\x` in strings 0 / 26 in 2 / 0; e.g. `lib/std/string.cove` | **keep**: core, exact |
| L16 | Adjacent string literals concatenated | yes | `parse_string` (36), `literal_text` (9), shared with L17 | 4 in 2 / 7 in 6 / 0; e.g. `lib/std/bench.cove` | **keep**: core, exact |
| L17 | A header macro's name as a piece of a literal, `"%" PRId64` | yes (spec 2.4) | in `parse_string`, `string_literal_type` | 1 in 1 / 13 in 5 / 0; `lib/std/error.cove` | **keep**: header macro use (appendix); needed for `inttypes.h` |
| L18 | Universal character names in identifiers, `café` | not parsed: the lexer stops at `\` ("unexpected character") | none | 0 / 0 / 0 | **reject**: with a message; Unicode identifiers have no design yet (`parsing.md`) |
| L19 | Non-ASCII bytes in identifiers | yes: every byte ≥ 0x80 is an identifier byte, so `printf(“hi”)` says Cove cannot tell whether `“hi”` is declared (a known gap) | 1 line in `is_ident_start` | 0 / 0 / 0 (the docs hits are the `…` of fragments) | **user's call**: see the summary |
| L20 | `??=` | not parsed: lexed as `??` `=` | none | 0 / 0 / 0 | **user's call**: spec 9's open question on null-coalescing assignment |
| L21 | Other trigraphs (`??(`, `??/`, …) | not parsed; C23 removed them, and `??(` lexes as `??` `(` | none | 0 / 0 / 0 | **reject**: not C23; nothing to support |
| L22 | Digraphs `<:`, `:>`, `<%`, `%>`, `%:` | not parsed ("Digraphs are not supported yet"); `a<:3:>` reads `<` as type parameters, and `%:include` is no directive | none | 0 / 0 / 0 | **reject**: legacy; a message naming the plain token (~10 lines) |
| L23 | `$`, `@`, backtick, `#` in the middle of a line | rejected ("unexpected character", "stray '#'") | 2 `fatal` calls | 0 / 2 in 2 / 0; `tests/errors/lex_unexpected_character/main.cove` | **reject** (as today) |

### Preprocessor lines

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| P1 | `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else`, `#endif` | yes; the build's C compiler decides them (`decide_conditionals`) | ~260: `decide_conditionals` (42), `run_kept_probe` (75), `read_kept` (38), `write_kept` (23), `drop_skipped_lines` (44), `kept_probe`, `first_conditional`, `report_located_error` | `#endif` 4 in 2 / 22 in 15 / 1 in 1; e.g. `lib/std/mem/arena.cove` (`NDEBUG`) | **keep**: exact (the C compiler decides), and std needs it |
| P2 | `defined`, `__has_include`, `__has_c_attribute`, `__has_builtin` in `#if` | yes; the C compiler decides | none of its own | not counted | **keep**: part of P1 |
| P3 | `#include` of a C header | yes, at file scope, between declarations; its names are visible from its line on; moved to the top of the `.c` | ~400, of which ~350 measured: `directive_places` (33), `misplaced_includes` (20), `report_misplaced_includes` (11), `own_line_problem` (16), the TooEarly, OwnLineInHeader and UndefinedMacro findings and messages (~40), `read_macros`' point markers (48), `entries_of`'s own part, `directive_at`, `_own_directive_of` (~20), `macro_at`'s own lines (~12), `printed_at_top` and the move (~30), `c_scope` and `declares_static` (32), `Decl::own_c_name` in `copy_blocker`; the `MacroScope::Code` and `Types` split, threaded through many signatures, is not counted | 0 / 35 in 20 / 1 in 1; e.g. `tests/diagnostics/c_name_clashes/main.cove`, `docs/rationale.md` | **user's call**: see the summary. Known gaps that go with it: c-headers.md (a static reached by tests, a file-scope `#include` relying on Cove declarations), inlining.md (copies), generated-c.md (`-Wredundant-decls`), checked-names.md (an unguarded header included twice) |
| P4 | `#include` of a `.cove` file | rejected | `includes_cove_file` (4) | 0 / 1 / 0 | **reject** (as today) |
| P5 | `#include` inside a body, initializer or declaration | rejected | `misplaced_includes` (counted under P3) | 0 / 1 / 0 | **reject** (as today) |
| P6 | `#include_next` | passed through in place. By reading, `is_include_directive` matches only `include`, so the header's names never reach Cove code and are looked up as unknown names | none | 0 / 0 / 0 | **reject**: non-standard; its names would be wrong |
| P7 | `#embed` (C23) | passed through. Its only use is inside a brace list, where the parser meets a preprocessor token in place of an expression, so it does not parse there (*not verified*); gcc 13 and clang 18 lack it | 2 lines in `unused_imports.cpp` | 0 / 0 / 0 | **reject**: unusable today, and needs compilers Cove does not require |
| P8 | `#line` | passed through in place; Cove prints its own `#line` before each statement, so the written one holds only up to the next, and Cove's own diagnostics ignore it | 1 line in `unused_imports.cpp` | 0 / 0 / 0 | **reject**: conflicts with Cove's line mapping |
| P9 | `#pragma` (`push_macro` and `pop_macro` are already rejected) | passed through in place, unchecked | 1 line in `unused_imports.cpp` | 0 / 0 / 0 (the only two are the rejected `push_macro` and `pop_macro` test) | **user's call**: see the summary |
| P10 | `_Pragma("…")` | *not verified*: a name `_Pragma` with a call, which in a body probably passes as a name only the compiler knows, and at file scope fails to parse | none | 0 / 0 / 0 | **reject**: its use is inside macros, which Cove files have none of; P9 decides `#pragma` |
| P11 | `#error`, `#warning` | yes; an active `#error` is reported at its line; moved to the top of the `.c` | in `printed_at_top` (8) | 0 / 3 in 3 / 0; `tests/errors/error_directive/main.cove` | **keep**: exact, since the C compiler decides it with P1, and cheap |
| P12 | `#define`, `#undef`, `#pragma push_macro`, `pop_macro` | rejected (decided 2026-12-03) | `macro_directive` (8), `report_macro_directive` (14) | 0 / 7 in 1 / 0 | **reject** (as today) |
| P13 | The null directive `#`, `#ident`, `#sccs`, `#assert`, `#unassert`, any other directive | passed through in place, unchecked | none | 0 / 0 / 0 | **reject**: the list names the directives Cove reads; one check by `directive_name` (~5 lines) |
| P14 | Predefined macros in code: `__LINE__`, `__FILE__`, `__DATE__`, `__STDC_VERSION__` | yes: names only the compiler knows (spec 2.4 rule 5), with a type Cove cannot tell | none of their own | 0 / 57 in 5 / 0; `tests/diagnostics/checked_names/main.cove` | **keep**: needed, and handled by the general rule (appendix) |

### Declarations

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| D1 | `typedef`, `extern`, `static` | yes | core | `typedef` 33 in 2 / 108 in 58 / 9 in 4; `static` 32 in 9 / 242 in 105 / 24 in 18 | **keep** |
| D2 | `thread_local` | yes | ~5 (printer, defer check, `check_c_names`) | 4 in 2 / 0 / 0; `lib/std/error.cove` | **keep**: needed by std, exact |
| D3 | C11 spellings C23 keeps as alternatives: `_Thread_local`, `_Alignas`, `_Alignof`, `_Bool`, `_Static_assert` | yes | ~6 table entries | 0 / 0 / 0 | **reject**: one spelling each; a port renames them; the message names the C23 keyword |
| D4 | `_Noreturn` (obsolescent in C23) | yes | ~10: `DeclGroup::is_noreturn`, parser, printer, specifier checks, destructuring | 0 / 0 / 0 | **reject**: `[[noreturn]]` is the form |
| D5 | `auto` with an explicit type, as a storage class (`auto int x;`) | yes, printed as written; at file scope the C compiler rejects it | 1 printer line | 0 / 0 / 0 | **reject**: no meaning beyond the default; keep `auto` inference (D6) |
| D6 | `auto` type inference (C23) | yes, `TypeKind::Inferred` | ~10 | 0 / 3 in 2 / 1 in 1; `docs/editors.md` | **keep**: C23, exact (the lowering relies on it too) |
| D7 | `register` | yes, but by reading nothing in sema checks it, and a method call or auto-deref on a `register` object lowers to `&x`, which the C compiler rejects: a left-to-C case of Cove's own lowering | ~8: `Param::is_register`, two printer lines, two in extract | 0 / 0 / 0 | **reject**: legacy, unused, and in conflict with Cove's lowering |
| D8 | `constexpr` objects | yes; Cove evaluates them (spec 7.13); clang 18 rejects C23 `constexpr` objects (generated-c.md) | in `check_constant.cpp` (`_constants_in_progress`) | 0 / 11 in 6 / 1 in 1; `tests/diagnostics/enum_types/main.cove` | **keep**: the form the no-macros error recommends |
| D9 | `inline` | yes, with Cove's meaning (spec 7.5) | Cove's | 73 in 11 / 65 in 19 / 9 in 6 | **keep** |
| D10 | `const`, `volatile`, `restrict` | yes | core | `const` 124 in 11 / 284 in 92 / 65 in 42; `volatile` 2 in 2 / 5 in 4 / 0; `restrict` 0 / 0 / 0 | **keep**: core; `restrict` is needed for zero-cost code and for prototypes that match a header's |
| D11 | `_Atomic` as a qualifier and as `_Atomic(T)` | yes; a method on an atomic receiver is left to C (const-methods.md) | `parse_atomic_specifier` (8), `TypeKind::AtomicSpecifier` lowering (~5) | 1 in 1 / 2 in 2 / 0; `lib/std/test.cove` | **keep**: needed for concurrency, with no Cove alternative |
| D12 | `alignas(type)` and `alignas(expr)` on objects and members | yes | `parse_alignment_specifier` (21), printer (4), resolve and check (4) | 0 / 8 in 8 / 0; e.g. `tests/std/source/vec_test.cove` | **keep**: C23, exact (the C compiler applies it) |
| D13 | `alignas` on a parameter, in a type name or a compound literal; on a function | rejected on a parameter and in a type name (spec 7.1); on a function it is printed and the C compiler reports it, and on a trait's function it is dropped silently (impls-and-traits.md) | `check_specifiers_allowed` (~10) | 0 / 2 in 2 / 0 | **reject**: extend the error to functions (~3 lines) |
| D14 | `static_assert`, with and without a message | yes; the C compiler evaluates it | `parse_static_assert` (20) | 3 in 2 / 12 in 10 / 0; `lib/std/error.cove` | **keep**: core, cheap |
| D15 | Declarators: `*`, arrays, functions, nested pointer declarators (function pointers, pointers to arrays, a function returning a function pointer) | yes | core: `parse_declarator`, `parse_nested_declarator`, suffixes (~130) | function pointers 4 in 2 / 31 in 22 / 6 in 5; pointers to arrays 0 / 11 in 5 / 0; e.g. `lib/std/mem.cove` | **keep**: core C, needed to match headers (`research/function-pointer-syntax.md` proposes `fn R(P)`; nothing decided) |
| D16 | Abstract declarators in type names, `(int (*)(int))`, `sizeof(int[4])` | yes | core | 0 / 7 in 4 / 0 | **keep** |
| D17 | A declarator name in parentheses without `*`: `int (x);`, member `int (Later);`, parameter `int f(int (T))` | yes; in a parameter, C23 6.7.7.3 makes `(T)` a function parameter when `T` is a type, which pass 1 asks and pass 2 asks again (`pass_one_answers`) | ~10: the name branch of `at_nested_declarator` and its pass-one answer; `pass_one_answers` stays for macro types | 0 / about 3 in 2 / 0; `tests/diagnostics/declaration_shapes/main.cove` | **reject**: redundant parentheses that carry a known ambiguity; C's macro-suppressing `int (f)(…)` has no use for a Cove declaration, whose C name is mangled |
| D18 | Array parameters `[static n]`, `[const n]` | yes, printed | 2 `Type` fields, printer (~3) | 0 / 0 / 0 | **keep**: C99 core, exact (the parameter adjusts to a pointer), cheap |
| D19 | Declaration lists `int a, b;` | rejected (spec 7.3) | `reject_declarator_list` (8) | tests only | **reject** (as today) |
| D20 | Declarators after a named tag body, and `typedef struct A {…} A;` in place | rejected (spec 7.2) | `finish_named_tag_definition` (20) | tests only | **reject** (as today) |
| D21 | K&R definitions and identifier lists | not parsed (C23 removed them) | none | 0 / 0 / 0 | **reject**: a message (~10 lines) in place of a syntax error |
| D22 | Implicit `int` (`static x;`) | rejected ("expected a type"; C23 removed it) | none | 0 / 0 / 0 | **reject** (as today) |
| D23 | `f()` as a prototype, meaning `(void)` in C23 | yes; the generated C is `-std=c2x` | core | many | **keep** |
| D24 | Block-scope `extern` declarations | yes | core | 0 / 5 in 4 / 0; `tests/diagnostics/redeclared_local/main.cove` | **keep** |
| D25 | Redundant file-scope redeclarations: a prototype before a definition, tentative definitions, `extern` before a definition | yes; by reading `merge_redeclaration` (collect.cpp), merged without comparing types, so a mismatch is the C compiler's to report (*not verified* by running) | `merge_redeclaration` (~25) | not counted | **user's call**: see the summary |
| D26 | A typedef of a function type, and a function declared through it | yes; indexed as a variable (editor-index.md) | none | tests only | **keep**: the user kept it on 2026-12-03 |
| D27 | A struct, union or enum defined inside an expression's type name or a parameter list, `sizeof(struct { int a; })` | yes; the tag is a type name only inside that expression (parsing.md) | none | 0 / 1 in 1 / 0; `tests/run/multiline_mapping/main.cove` | **reject**: rare, and a scope rule only C has; define the type first (~10 lines to add) |
| D28 | Struct, union and enum definitions, unnamed tags in a typedef or a member, `struct X;` | yes | core | 23 in 9 / 612 in 252 / 56 in 42 | **keep** |
| D29 | Function definitions inside a body (GNU nested functions) | rejected ("function definitions are only allowed at file scope") | 3 | 0 / 0 / 0 | **reject** (as today) |

### Types

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| T1 | `void`, `bool`, `char`, `short`, `int`, `long`, `long long`, `float`, `double`, `long double`, `signed`, `unsigned` in any C23 combination | yes | `BUILTIN_COMBINATIONS` | many | **keep** |
| T2 | `_BitInt(N)`, `unsigned _BitInt(N)` | yes; the width is a decimal literal (spec 7.1); gcc 13 lacks it | `parse_bitint_width` (7), `lower_bit_int` (19), conversions (~30) | 0 / 13 in 4 / 0; `tests/diagnostics/bit_precise_complex/main.cove` | **keep**: the user's decision of 2026-11-30 made it a type Cove sees |
| T3 | `float _Complex`, `double _Complex`, `long double _Complex` | yes | ~20 (kinds, `is_complex`, conversions, mangling) | 0 / 4 in 3 / 0 | **keep**: the same decision |
| T4 | `_Complex int` (GNU) | rejected ("invalid combination of type specifiers") | none | 0 / 0 / 0 | **reject** (as today); a clearer message |
| T5 | `_Imaginary` | rejected (an invalid combination; no compiler implements it) | 1 table entry | 0 / 0 / 0 | **reject** (as today); a clearer message |
| T6 | `_Decimal32`, `_Decimal64`, `_Decimal128` | yes, with a type Cove cannot tell; clang 18 lacks them | ~12: three kinds, combinations, untold reasons (with L8) | 0 / 0 / 0 | **reject**: unmodelled, no clang support |
| T7 | `_Float16`, `_FloatN`, `__bf16`, `__float128` written in Cove | passed through: a name only the compiler knows, with a type Cove cannot tell | none | 0 / 0 / 0 | **user's call**: see the summary |
| T8 | `__int128`, `signed __int128`, `unsigned __int128` | yes (the user's decision of 2026-11-26) | 3 table entries | 0 / 6 in 3 / 0; `tests/errors/int128_spelling/main.cove` | **user's call**: see the summary |
| T9 | `__int128_t`, `__uint128_t` | not parsed as types ("a cast to one does not parse", 128-bit-integers.md) | none | 0 / 0 / 0 | **reject**: a message naming `int128_t` and `uint128_t` |
| T10 | Variable-length arrays and variably modified types, `[*]` included | yes; Cove cannot tell a VLA from an array whose length it does not compute; gaps in null-safe-access.md, editor-index.md, editor-refactoring.md | none: no code tells them apart | 0 found by a text search for block-scope arrays sized by a variable (approximate) | **user's call**: see the summary |
| T11 | Flexible array members `char data[];` | yes | none | 0 / 1 in 1 / 0; `tests/diagnostics/inner_braces/main.cove` | **keep**: core C, needed to match headers' structs |
| T12 | Bit-fields, unnamed ones and `: 0` included | yes | `Decl::bit_width` (~10) | 0 / 8 in 5 / 0; `tests/run/c_core/main.cove` | **keep**: needed for layouts that must match C |
| T13 | Anonymous struct and union members | yes; one member for positional items (brace-lists.md) | none | 5 in 3 / 24 in 16 / 0; `lib/std/pool.cove` | **keep**: std uses them |
| T14 | Enums with a fixed underlying type (C23), `enum : T { … }`, `enum E : T;` | yes | `enum_base`, `at_enum_body_after_base` (13) | 5 in 4 / 12 in 6 / 1 in 1; `lib/std/error.cove` | **keep**: C23, exact, std uses it |
| T15 | `typeof`, `typeof_unqual` | yes | `parse_typeof_specifier` (16), lowering (~10) | 1 in 1 / 17 in 11 / 0; `lib/std/test.cove` | **keep**: C23, exact (a VM operand is T10's question) |
| T16 | `__typeof__`, `__typeof`, `__auto_type` | not parsed: identifiers, read as a type name or a call (*not verified*) | none | 0 / 0 / 0 | **reject**: a message naming `typeof` and `auto` |

### Statements

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| S1 | Blocks, `if`/`else`, `while`, `do`-`while`, `for` with a declaration, `break`, `continue`, `return`, expression and null statements | yes | core | many | **keep** |
| S2 | Labels and `goto`, labels before declarations and at the end of a block (C23) | yes; `check_gotos` checks jumps against `defer` | `check_gotos` (13; it exists for `defer`) | 0 / 11 `goto` in 4, 14 labels / 0; `tests/diagnostics/defer_jumps/main.cove` | **keep**: core; C's cleanup idiom, which `defer` replaces but which ports need |
| S3 | `switch`, `case`, `default`, cases inside inner statements (Duff's device) | yes | core | 0 / 10 in 7 / 0 | **keep** |
| S4 | Case ranges `case 1 ... 3:` (GNU) | not parsed | none | 0 / 0 / 0 | **reject**: an extension; a message |
| S5 | Computed `goto *p;` and `&&label` (GNU) | not parsed | none | 0 / 0 / 0 | **reject**: an extension; a function in a C header can hold such a loop |
| S6 | `__label__` local labels (GNU) | not parsed (*not verified*: an identifier) | none | 0 / 0 / 0 | **reject**: exists for macros |
| S7 | Statement expressions `({ … })` (GNU) | not parsed | none | 0 / 0 / 0 | **reject**: exists for macros; an `inline` function or a generic is the form |
| S8 | `asm` and `__asm__` statements, asm labels on declarations | not parsed (simd-in-std.md); a basic `__asm__("…");` may pass as a call of a name only the compiler knows (*not verified*) | none | 0 / 0 / 0 | **reject**: a message; an `inline` function of a C header is the detour, at no cost |

### Expressions and initializers

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| E1 | C's operators: arithmetic, bitwise, logical, relational, assignment and compound assignment, `++`, `--`, unary `&` and `*`, `[]`, calls, `.`, `->`, `?:` | yes | core | many | **keep** |
| E2 | Comma operator | yes; `return a, b;` is Cove's multiple return (6.2) | `comma_type` (7) | 0 / 7 in `for` clauses / 0; `tests/run/c_core/main.cove` | **keep**: idiomatic in `for` |
| E3 | Compound literals | yes | `parse_compound_literal` (7), `cast_type` (16) | ~78 in 10 / ~350 in 100 / ~29 in 22 (approximate); `lib/std/bench.cove` | **keep**: core, used throughout |
| E4 | Compound literals with a storage class (C23 `(static int){1}`, `constexpr`, `register`) | rejected ("storage-class or function specifier not allowed here") | in `check_specifiers_allowed` | 0 / 0 / 0 | **reject** (as today); a clearer message |
| E5 | `alignas` in a compound literal | rejected (spec 7.1) | as D13 | tests only | **reject** (as today) |
| E6 | `_Generic` | yes, selected by Cove (`generic_type`); cannot-tell cases (compatibility unknown), an error on a type parameter, a method call on a struct-typed selection is an error (impls-and-traits.md) | ~130: `parse_generic` (22), `generic_type` (62), `GenericAssoc`, `Expr::selected`, resolve, print, index, check_impl (~45); `compatible` stays, shared with `?:` | 0 / 16 in 8 / 0; `tests/diagnostics/declaration_shapes/main.cove` | **reject**: without macros it selects on a type the writer knows; generics are the form; a header macro's `_Generic` stays C |
| E7 | `sizeof` of an expression, a type or a compound literal; `alignof(type)` | yes; Cove does not evaluate them | `parse_sizeof` (26), `parse_alignof` (8), `sizeof_type` (18) | `sizeof` 30 in 6 / 219 in 53 / 13 in 7; `alignof` 11 in 4 / 17 in 6 / 1 in 1 | **keep** |
| E8 | `alignof` of an expression, `__alignof__` (GNU) | by reading, `alignof(x)` takes a type name, so a value is reported as no type (*not verified*); `__alignof__` is an identifier | none | 0 / 0 / 0 | **reject**: C23 takes a type |
| E9 | Casts | yes | core | many | **keep** |
| E10 | `a ?: b` with the middle omitted (GNU) | not parsed | none | 0 / 0 / 0 | **reject**: `??` is the form for pointers |
| E11 | `nullptr`, `true`, `false` | yes | core | `nullptr` 28 in 6 / 124 in 53 / 10 in 6 | **keep** |
| E12 | `__func__` | yes; gives the Cove function's name (spec 7.4) | ~5 | 0 / 6 in 4 / 0 | **keep** |
| E13 | `__FUNCTION__`, `__PRETTY_FUNCTION__` (GNU) | yes, handled like `__func__` | ~3 | 0 / 2 in 1 / 0; `tests/run/function_names/main.cove` | **reject**: `__func__` is C's spelling |
| E14 | `__builtin_*` names | yes: names only the compiler knows (rule 5), with a type Cove cannot tell; libclang answers for the member argument of `__builtin_offsetof` | none of their own beyond `__has_builtin` in the probe | 11 in 1 / 13 in 9 / 0; `lib/std/string.cove` (`__builtin_expect`) | **keep**: std needs `__builtin_expect`, and there is no Cove form |
| E15 | `__extension__`, `__real__`, `__imag__` (GNU) | not parsed, or a call of a keyword the compiler knows (*not verified*) | none | 0 / 0 / 0 | **reject**: extensions; `creal` and `cimag` for complex values |
| E16 | Initializers: brace lists, `.f =` and `[i] =` designators, nested designators, `{}`, `{0}`, a string literal for a `char` array | yes | `parse_initializer_list`, `parse_designators` (~45), brace-list checks | `{}` 46 in 8 / 279 in 61 / 16 in 13; `.f =` 19 in 6 / 126 in 27 / 19 in 6 | **keep** |
| E17 | GNU range designators `[0 ... 9] =`, old `field: value` designators | not parsed | none | 0 / 0 / 0 | **reject**: extensions |
| E18 | Brace elision | rejected (decided 2026-12-03) | brace-list checks | tests only | **reject** (as today) |

### Attributes and other extensions

| # | Construct | Accepted today? | Support code (lines only for it) | Uses: std / tests / docs | Recommendation |
|---|---|---|---|---|---|
| A1 | C23's standard attributes in C23's places (declarations, declarators, pointers, tags, enumerators, statements) | yes, checked by name | `parse_attributes` (~30), `C23_ATTRIBUTES` | `maybe_unused` 6 in 2, `noreturn` 2 in 1 / a few / 5 in 3 | **keep** |
| A2 | `__name__` spellings of C attribute names and prefixes (C23 6.7.13.1) | yes (spec 7.1) | `unwrapped` (~6) | 0 / 2 in 1 / 0; `tests/run/attribute_spellings/main.cove` | **keep**: C23, cheap |
| A3 | Vendor-prefixed attributes, `[[gnu::cold]]`, `[[clang::…]]` | passed through; Cove reads only `vector_size`, `format` (for the va_list variant) and `cleanup` (the mock check); Cove computes no layout, so `packed` and `aligned` change nothing Cove decides | `va_variant_attributes` (~12) | 6 in 3 / 11 in 6 / 4 in 3; `lib/std/bench.cove` | **keep**: std needs `always_inline`, `noinline`, `cold`, `format`, `malloc` |
| A4 | `[[gnu::vector_size(n)]]` after a typedef's name | yes, a Cove vector type (spec 7.11) | `vector_attribute` (~10) | 0 / 4 in 2 / several | **keep** (decided) |
| A5 | `[[gnu::vector_size(n)]]` anywhere else | passed through; the frontend sees the lane type (vector-types.md) | none | 0 / 0 / 0 | **reject**: a known gap with a Cove form, `float<4>` |
| A6 | Vendor attributes that change a type: `gnu::mode`, `gnu::transparent_union` | passed through; by reading no code reads them, so Cove types `typedef int q [[gnu::mode(QI)]];` as `int` | none | 0 / 0 / 0 | **reject**: Cove's type would differ from C's |
| A7 | `[[gnu::cleanup(f)]]` | passed through, with a mock check | 8 in `attributes_text` | 0 / 0 / 0 (`.cove` files) | **reject**: `defer` is the form, as from-c.md already says |
| A8 | `__attribute__((…))` | not parsed: an identifier, so the declaration fails to parse (spec 7.1, vector-types.md) | none | 0 / 0 / 0 | **reject**: a message naming `[[gnu::…]]` (~10 lines) |
| A9 | `__declspec(…)` | not parsed | none | 0 / 0 / 0 | **reject**: Windows only; Cove targets 64-bit Linux in practice |
| A10 | An unprefixed attribute that is neither C23's nor Cove's | rejected (spec 7.1) | 5 | tests only | **reject** (as today) |

## Tally

| Group | keep | reject | user's call |
|---|---|---|---|
| Lexical (23) | 12 | 9 | 2 |
| Preprocessor (14) | 4 | 8 | 2 |
| Declarations (29) | 16 | 12 | 1 |
| Types (16) | 8 | 5 | 3 |
| Statements (8) | 3 | 5 | 0 |
| Expressions (18) | 9 | 9 | 0 |
| Attributes (10) | 4 | 6 | 0 |
| **Total (118)** | **56** | **54** | **8** |

The 54 rejections fall into three groups:

- **Already errors today (15):** L13, L23, P4, P5, P12, D19, D20, D22, D29, T4, T5, E4, E5, E18, A10.
- **Not parsed today (17):** L18, L21, L22, D21, T9, T16, S4, S5, S6, S7, S8, E8, E10, E15, E17, A8, A9. For E8, E15 and part of S8 this is *not verified*.
- **Accepted today, so they would change (22):** L2, L8, L9, L12, P6, P7, P8, P10, P13, D3, D4, D5, D7, D13 (for its function case), D17, D27, T6, E6, E13, A5, A6, A7.

## What the list would look like

The supported C would be the kept rows: C23's declarations, statements, expressions and literals, without the C11 alternative spellings, `_Noreturn`, `register`, `auto` as a storage class, K&R forms, `_Generic`, `_Decimal*`, multi-character constants or redundant declarator parentheses. Add the `#if` family, `#error` and `#warning` among preprocessor lines, C23's attributes and vendor-prefixed ones other than the type-changing ones, and the `__builtin_*` and predefined names that rule 5 of spec 2.4 already treats. Every GNU or Microsoft keyword form (`__attribute__`, `asm`, `__typeof__`, `__extension__`, statement expressions, case ranges, computed `goto`, `?:` with the middle omitted, range designators) would have a message naming the form to write. Most of them fail with a syntax error today. As before, a construct a header macro expands to stays the header's C.

## Appendix: header macro use in Cove code

This is a later lever, not part of this decision. It lists the kinds of use of a header's macros in `.cove` code and what each costs Cove's exactness machinery today. The sizes are spans of the functions named, doc comments included, and are rough.

| Kind | Example | Where the machinery lives | Rough size | Known gaps it carries |
|---|---|---|---|---|
| Object-like values | `INT_MAX`, `stdout`, `errno`, `st_mtime` | Batch value and address probes in `c_headers.cpp`: `probe_text` (73), `read_probes` (72), `probe_value` (21), `place_macros` (48), `read_macros` (42), part of `macro_shape` (94). The per-use `macro_value` question in `check_macros.cpp`. `Checker::macro_member` in `check_type.cpp` (18) for a member a macro defines | ~400 | A macro printed bare, so `CUR->x` may misparse (c-headers.md); the address probe costs ~35 ms of a 0.9 s check; values a header's macro overflows take clang's wrapped value (exact-parameters.md) |
| Expression-like function macros | `MAX(a, b)`, `isdigit(c)`, `offsetof(S, f)`, `va_arg(ap, T)`, `assert` | The parser's `comma_pieces`, `macro_pieces`, `parse_macro_arguments` and `parse_macro_argument` (~90). Argument roles through markers in `c_headers.cpp` (`role_probes`, `read_roles`, `role_word`, `argument_marker`, `marker_structs`, ~130). Stand-ins (`stand_in_cast`, `stand_in_access`, ~80). `resolve_macro_argument` and `assign_untold_roles` (~50). `check_macros.cpp`'s `question_argument`, `macro_call_type`, `check_macro_call`, `check_designator` and `check_written_member` (~280). The `assert` lowering, and `expands_as_macro` for forward-only line mapping (13) | ~650 | macro-calls.md (roles found with markers, a spanned argument checked as one, member bases with pointer levels removed); line-mapping.md (forward-only inside a call's arguments) |
| Statement or declaration macros | `DECLARE_COUNTER(hits);`, `FD_ZERO(&set);` | `Stmt::macro_answer`, `MacroAnswer::declares`, `declared_uses` (`c_headers.cpp` 36, `resolve.cpp` 30), `Module::c_locals`, `standing_declaration` (27), the file-scope error in `parse_explicit_type_specifier` and `macro_declares_at_file_scope` | ~150 | Declarations outside a body are an error, to go in a header (macro-calls.md) |
| Type macros | `VEC(int) *p`, a header's `#define u8 unsigned char` | `TypeKind::Macro`, `at_macro_type`, the macro branch of `parse_explicit_type_specifier` (~40), pass 1's answers asked again after collection (~25), `names_type` | ~100 | A struct without a tag is one type per call text (macro-calls.md); a macro that expands to specifiers (`#define CONST const`) is a parse error (parsing.md) |
| Macros naming locals | `#define HERE here` with a local `here` | `note_expansion_locals` (26), `Checker::expansion_type` (26), `expansion_local_type` (29), `HeaderReader::expansion_type` (9), `CName::uses` | ~100 | Block-scope tags and enumerators, and locals typed by a type parameter, give a type Cove cannot tell; unused imports count a stand-in's types (unused-imports.md) |
| `##`-built names | `CAT(a, b)`, `struct vec_##T` | `pasted_names` (25), `pastes_arguments` (5), `pastes_word` and `read_pastes_word` (~28), `note_unseen_paste` and `record_unseen_paste` (34), `note_pasted_names` (7), `warn_unseen_paste` (19) | ~120 | A call that pastes has a type Cove cannot tell, and a `##` whose operands another macro gives warns at each copy (generics.md) |
| Shared by all kinds | Macros by place, guards, clashes | Copy and header guards (`module_macros`, `undefined_macros`, `guarded` in `emit_c.cpp`, ~50); `macro_at` (33); the `MacroReplacesName` clash (`replacing_macro`, ~34, `macro_collision_message`, 12); the member-call rejection; the `pop_macro` shape-unknown path | ~200 | c-headers.md (a guard writes libclang's reading of a definition; a `pop_macro` restore leaves no expansion record) |

For scale: `check_macros.cpp` is 518 lines and `c_headers.cpp` 3,717. The functions above that are named for macros, probes, roles, shapes and guards sum to about 1,200 lines across stages, besides `check_macros.cpp`.
