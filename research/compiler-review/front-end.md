# Front end: src/lex, src/parse, src/modules, src/format, src/support

13,369 lines (2,267 of them the word table `words.h`), all read, with the consumers of the tree in sema where cited.

Workload W: `cove check --tests` on a copy of tests/std, warm: 118 modules, 3.45 MB, 300,342 tokens, release build. 3.67 G instructions, peak RSS about 240 MB. Percentages and prototype figures use the same optimized code with frame pointers (3.74 G). The lexer takes 12.9 %, the parser about 16 % (bodies 13.3, pass 1 1.8, file-scope expressions 0.7), import scan and module search little. Prototypes were built in a copy; `front-end/prototypes.patch` holds them, together with a debugging dump in main.cpp that is not part of any proposal.

## 1. Tokens are identified by their text, and the lexer finds that text by linear search

**Places**: `lex_punct` (src/lex/lexer.cpp:432-461) tries 49 punctuators and 5 digraphs in turn; `is_keyword` (:134) walks 58 keywords for each identifier; `unsupported_word_error` (:775) walks about 52 words for each identifier and keyword; `Token::is` compares strings, at 312 `at/accept/expect("…")` calls in src/parse and 142 `.is("…")`.

**Cost today**: memcmp alone is 211 M of the lexer's 482 M instructions and 65 M in the parser.

**Proposal**: the lexer gives each token a one-byte `id` (its index among punctuators and keywords), found by a `switch` on the first character. `at("(")` keeps its source form: the parameter becomes a `consteval` type that turns the literal into the id. A misspelled literal is then a compile error, which today is a comparison that is silently never true. The id fits in `Token`'s padding. Only one place outside src/lex and src/parse needed a change (src/modules/imports.cpp:416).

**Effect, measured on prototypes**: the search alone 3,740 -> 3,482 M (-6.9 %); with ids and an early exit for unsupported words 3,413 M (-8.7 % in all). No memory change.

Lines: about +120/-45. Risk low. Effort small. Confidence: verified. Closes no gap, touches no decision.

## 2. The node "arena" is one malloc per node

**Places**: `Ast::Nodes`, `std::deque` per node type (src/parse/ast.h:1288).

**Cost today**: libstdc++'s deque block is 512 bytes, so each Expr (384), Stmt (344), Type (360), Decl (488) and TagDecl (384) gets its own allocation: about 165,000 in W, plus the deque's map.

**Proposal**: one small `NodeList<T>` with chunks growing from 8 to 128 nodes, stable addresses and `drop_after(count)` for the trial parse. It replaces the deques; nothing else changes.

**Effect, measured**: a further -43 M instructions (-1.3 %), RSS 240 -> 237 MB. The gain in memory is small because the nodes themselves are fat (finding 3).

Findings 1 and 2 together: check -9.9 % (3,740 -> 3,370 M); `check --tests --index` 6,079 -> 5,712 M (-6 %); `cove fmt --check --libraries` 3,464 -> 2,546 M (-27 %). `--index` output was byte-identical on the std tests and on one tests/run program; I did not run the test suite on the prototypes.

Lines: +45/-10. Risk low. Effort small. Confidence: verified.

## 3. Every node carries the fields of all its kinds, and strings for closed sets

**Places**: src/parse/ast.h: `Loc` 24 bytes, holding a file pointer, offset, line and column, though line and column follow from the offset (`loc_at`); `Expr::op` a `std::string` (:1085) for a closed set of operators, `Expr::text` (:1091), `Expr::name` a whole 168-byte `NamePath` in every Expr (:1094); `LocalRef` (:87-97) six pointers, of which at most one is set; the size limit at :1120.

**Cost today** (counts from W times sizeof):

| Node | Count | Bytes each | MB |
|---|---|---|---|
| Expr | 108,792 | 384 | 41.8 |
| Token | 300,342 | 48 | 14.4 |
| Type | 24,579 | 360 | 8.8 |
| Stmt | 22,178 | 344 | 7.6 |
| Decl | 9,490 | 488 | 4.6 |
| Group, Initializer | 29,432 | 192, 80 | 3.5 |

With heap strings and rare details the tree is about 70-75 MB (estimate) of the 240 MB peak. Only 40,018 of the 108,792 Exprs are names, 23,045 have an operator and 22,794 a text.

**Proposal**, in this order, each step on its own:

1. `op` becomes the token id of finding 1. About 124 uses compare with a literal and keep their form.
2. `text` becomes a `string_view` into the source, which outlives the tree. The few synthesized texts need storage in the `Ast`.
3. `LocalRef` becomes one kind and one pointer, 16 bytes.
4. `name` moves behind a pointer that only names and members fill, through the existing `Rare<>`.
5. `Loc` becomes file id and offset, 8 bytes; `line()` and `col()` search the file's line starts. About 203 uses of `.line` and 74 of `.col`. `Token` gets a "first on its line" bit, so the parser's line tests stay cheap.

**Effect** (estimate): Expr 384 -> about 176, Type -> about 150, Stmt -> about 160, Token -> 32 or less; 25-30 MB less of 240. Speed should gain slightly from fewer cache misses and string constructions. The risk is step 5: `#line` output and the index ask for many lines, so measure them before keeping it.

Lines: about neutral (+150/-150). Risk medium in step 5, low otherwise. Effort medium. Confidence: counts verified, savings likely.

## 4. Pass 1 guesses where an expression ends, because the names are not known yet

**Places**: src/parse/parser.cpp: `parse_or_defer` (:504-541), `expression_end` (:553-595), `starts_after_operand` (:604), `at_declaration_shape` (:623), `note_answer` (:735) with `PassOneAnswer` (ast.h:1250), `parse_module_expressions` (:213-242), and the `_types_known` branches.

**Cost today**: time is negligible (pass 1 is 1.8 %; W defers 528 expressions). The cost is a second notion of syntax: token heuristics decide where an initializer or width ends, two known gaps follow from it, and a "the answer changed" error (spec 2.3) exists only because pass 1 may answer a type-name question too early.

**Proposal**: before pass 1, scan each module's tokens, brackets matched, for the names it declares at file scope and whether each is a type, a generic or a value. `possible_names` (src/sema/module_names.cpp:55-115) already does a coarser version. With every module's names known, file-scope expressions are parsed where they stand and the machinery above goes. Bodies could then be parsed in the same pass, but keep that as a separate decision: `cove check --names` and the cut-off use declarations without bodies.

**Difficulties**: the scan must be exact, not a superset: `typedef int (*F)(int)` needs its declarator read from tokens, conditional lines must already be dropped, and compose or import-list names enter from other modules. If the scan needs heuristics of its own, the change only moves the guess. **Try it as a prototype that compares the scan with collection's result over lib/ and tests/ before deciding.**

Lines: about -230/+100. Speed neutral, memory neutral. Risk medium to high. Effort large. Confidence: the costs are verified, the proposal is a guess. Closes parsing.md gaps 1 (missing `;` after an initializer) and 2 (generic call with two type arguments in an enumerator or width), and probably removes the changed-answer rule. Touches the plan choice against a pre-scan of type names, which is marked open to change, not a user decision.

## 5. "Is this a type?" is asked again at the same token by a cluster of functions

**Places**: src/parse/parser.cpp: `path_names_type` :704, `at_type_name_start` :743, `macro_answer` :776, `at_macro_type` :830, `at_generic_head` :841, `at_declaration_start` :870, `starts_statement` :917, `at_generic_name` :956, `angle_list_end` :985, `is_undeclared` :1009, `unknown_generic_end` :1028.

**Cost today**: `path_names_type` runs 87,210 times at 53,526 places; the oracle is asked 40,115 times at 19,769 places. `macro_answer` builds the call's text 8,777 times where 163 calls are of macros. Together about 1.1 % of instructions, so this is about simplicity. In the worst case the mutual recursion is exponential: `Aa<Aa<…>>` with an undeclared `Aa` costs 100, 408 and 1,615 M instructions above the base at 13, 15 and 17 levels, twice as much per level. No real code nests that deep.

**Proposal**: one function `NameAnswer classify(size_t at)` that reads the path at a token once and returns its kind (type, generic, value, function macro with its answer, undeclared) and the token after it, remembered per token position for the current scope state. The functions above become tests on it. `at_declaration_start` returns that answer instead of a bool and the out-parameter `force_type_name`, which is now threaded through three functions. Ask `function_macro` before building any text.

The memo must be dropped when a scope gains a name; keeping only the last position answers most repeats without that problem.

Lines: about -60/+40 (estimate). Speed up to -0.5 %. Risk medium. Effort medium. Confidence: counts verified, line saving likely. Do it after deciding on finding 4, which changes the same code.

## 6. Diagnostics have five modes in fifteen globals

**Places**: src/support/diag.cpp:20-67 (`g_quiet`, `g_held`, `g_postponed`, `g_postponed_last`, `g_unfinished`, `g_repeated`, `g_stopping`, `g_stopping_at`, `g_counted` and others); `postponed` (:123) takes the function `error` or `warning` as the severity, and `PostponedDiagnostic` compares function pointers to know which it holds. A note finds out from `g_postponed_last` or `g_repeated` whether the diagnostic before it was shown.

**Cost today**: no time. Each new mode has added a global and a test in each of `error`, `warning`, `note` and `fix`. `g_counted` stores the text of every counted error to serve one later question.

**Proposal**: `struct Diagnostic { Severity severity; Loc loc; std::string message; notes; fixes; }` and one `emit(Diagnostic)`, which decides once: postpone, drop as repeated or unfinished, hold, or print. Notes and fixes belong to their diagnostic, so `g_postponed_last` and `g_repeated` go. The calls `error(loc, text)` and `note(...)` keep their form by appending to the current diagnostic, which is flushed by the next one and at each stage's end.

Lines: about -40 net (estimate). Speed and memory neutral. Risk medium: output order against the C compiler's messages needs the flush points right. Effort medium. Confidence: likely.

## 7. Small ones

- **Attribute arguments are kept twice.** `Attribute` holds them as strings (ast.h:271) and `Module::attribute_arguments` holds their token indexes for later consumers. Give `Attribute` its token range and drop the list. About -15 lines. Likely.
- **`[[cpu]]`'s feature table and validation are in the parser** (parse_decl.cpp:169-239, 560-603, about 120 lines), while other attributes are judged in sema. Move them; the parser then only records. Lines neutral. Verified.
- **Destructuring is handed over through the cursor.** `parse_one_declarator` (parse_decl.cpp:436-457) stops at the `,`, and `parse_block_item` (parse_stmt.cpp:12-181) understands from that what it met, then moves the call from the last Decl's initializer to `Stmt::expr`. Returning a small result that says "destructuring" states it. This is the one feature I would call patched on. Lines neutral. Likely.
- **`drop_skipped_lines` copies every module's token vector** (parser.cpp:121-162), though W skips only 541 tokens in all. Return early when the module has no directive. +3 lines, saves up to 14 MB of copying (not peak). Likely.

## Bugs found

1. **Deep nesting crashes the compiler, with no diagnostic.** `check` ends with SIGSEGV (exit 139) on 20,000 nested parentheses, on 20,000 nested `{`, and on `1 + 1 + …` with 20,000 operands. 3,000 parentheses and 2,000 operands work. gdb shows stack exhaustion in `Parser::parse_primary` for the parentheses and in `Resolver::resolve_expr` for the sum; `cove fmt` crashes on the parentheses too. The programs are `front-end/t/p20000.cove`, `b20000.cove` and `a20000.cove`. Clang refuses bracket nesting beyond 256 by default. Fix: a depth count in the parser with an error, where parentheses, blocks and types recurse, and one for the depth of the left-leaning tree `parse_binary` builds. About +15 lines. Only generated code is likely to meet it.
2. **Unproven**: `parses_as` (parse_expr.cpp:583-604) drops a failed trial's nodes and type words but not its token marks or attribute arguments. A mark the second reading does not overwrite would remain for `cove fmt`. I built no program that shows it. Restoring them, or not recording when `_trial` is set, is a few lines.

## Leave alone

- Token marks set by the real parser, and the formatter that uses them. It lexes the file again and then its own output; that check is what makes `cove fmt` safe, and finding 1 makes it cheap.
- Trial parsing with its depth guard, and macro argument roles from libclang: they answer what the tokens cannot.
- The import scanner, which reads only the import section, and the Tarjan ordering.
- The `WORDS` table with its compile-time checks.
- `Rare<>` for seldom-used node details. Finding 3 uses more of it.
- The parser's hand-written recursive descent and its declarator technique.
- How features entered the parser: `defer`, vectors, generics, default and named arguments, loop macros, export lines and doc statements each have their own node or field, set where the syntax is read.
- `doc_comment`'s linear scan: 12 M of 6 G instructions under `--index`.

## Not looked at

- The prototypes under `make test`, under sanitizers, or on Arm.
- Timing of `cove build` with the C compiler; the front end's share there is smaller.
- Memory while editing with `--watch`, and module search on slow file systems.
- Whether sema recomputes facts the tree could hold, beyond the uses of names, types, macros and attributes I followed from the parser.

## Order

1 and 2 first: small, measured, independent. Then 3, steps 1-4. Prototype 4 before touching 5. Bug 1 can go at any time.
