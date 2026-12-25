# From text to resolved names

Measurements: release build of main 973a9e41, warm `cove check --tests` on a copy of `tests/std` (about 1.5 s wall, 580 MB peak), sampled with a SIGPROF preload (3,009 samples over 6 runs) and a malloc counter. Shares are inclusive and overlap. All line counts are estimates.

## 1. `m::name` for a C name is captured by a local: wrong value, no message

**Today.** `bind_c_name` (src/sema/resolve.cpp:741-782) drops the `m::` segment and prints the bare C name. It never asks whether a local of that name is in scope. Run: `h.h` has `static const int limit = 5;`, module `m` imports and exports it, and `main` has `int limit = 3; return m::limit + limit;`. `cove check` accepts it and the program returns 6, not 8. With a function and a local of the same name, check accepts it and clang then reports "called object type 'int' is not a function".

**Shape.** The resolver has its locals at that point. When the name is qualified and a local of that name is in scope, report an error naming the local. (Renaming the local in the output would also work, but debuggers show locals by name.)

**Lines.** +6 to 10. **Speed.** None.
**Closes.** ssot `re-exports.md`: "`m::name` for a C name prints as `name`, which a local of that name captures in the generated C."
**Risk.** Rejects programs that now compile, all of which mean something else than they say. Macros need a decision: a function-like macro is not captured, but the names its expansion reaches may be.
**Confidence.** CONFIRMED (ran it).

## 2. Every module gets its own copy of every C name it can see

**Today.** `CDeclarations` (src/sema/c_headers.h:131-158) is four hash maps holding `CName` by value, 320 bytes each.
- `HeaderReader::read_exports` (src/sema/c_headers.cpp:3183) copies `predefined_macros` and merges every entry of the module's C file into a local table. It does so only so that `drop_unlisted` (:3065) can look up the names the import lists give.
- `CReader::read` (:5404) then merges `c_own` into `c_visible` (:5462), each import's `c_exported` into `c_visible` (:5466), the command line's macros (:5474), and moves macro-hidden names to `c_visible_hidden` (:5476).
- The originals stay in `Program::c_contexts`, which already owns them for the whole run.

**Cost.** `read_exports` without cache loading is 17.6 % of samples and `CReader::read`'s own part 6.5 %, together about 24 %. The run makes 808,154 allocations of 384 bytes, 310 MB in total. That size matches these maps' nodes; I inferred the match from the size and did not trace it. It includes the contexts' own entries.

**How it came.** One table per visibility was added per feature: exports, then lists, then the hidden sets (5ae57334, 2026-12-02).

**Shape.** Two steps, each useful alone:
1. `drop_unlisted` asks `find_in_c_file` and `predefined_macros` for the few names it needs. The local `file` table goes.
2. The per-module tables hold `const CName *` into `c_contexts`, whose map nodes are stable. Further on, one table per module, `name -> {macro, declarations, visible, own, exported}`, replaces `c_own`, `c_visible`, `c_exported` and the two `*_hidden` tables, and answers finding 4's question in one lookup.

**Lines.** Step 1 -5 to -10. Step 2 about neutral; the single table perhaps -60.
**Speed.** Step 1 removes most of the 17.6 %. Step 2 removes most of the rest and most of the 310 MB.
**Risk.** Step 2 needs every writer of a `CName` in these tables checked, since a pointer would write into the shared context.
**Confidence.** CONFIRMED for code and cost; SUSPECTED that nothing mutates the copies (not checked).

## 3. `guarded` recomputes the same macro lines for every printed text

**Today.** `guarded` (src/backend/emit_c.cpp:727) wraps each printed instance and copy. Each call:
- runs `header_readers` (:663), which walks the import graph once per module of the program (`Program::includes_types_of`, src/modules/module_graph.cpp:644, rebuilding `dependencies()` at each step);
- runs `module_macros` (:682), which for each name in the piece's `written_names` calls `macro_at` for the piece and each reader. `macro_at` and `find_in_c_file` (c_headers.cpp:4910, :4877) scan every header line's table in turn.

The answer depends only on (piece, reader), not on the text.

**Cost.** `guarded` 16.0 % of samples, `macro_at` 11.7 % (9.6 of it under `guarded`), `includes_types_of` 4.8 %.

**Shape.** Compute component reachability once, when the module graph is finished. Keep the save/restore lines per (piece, reader) during `emit_program`. Give each C context one merged macro index, so `macro_at` is one lookup; finding 2's single table would provide it.

**Lines.** +20 to 30. The duplicate graph walks `reaches` (src/sema/unused_imports.cpp) and `reached_modules` (src/sema/lookup.cpp) could use the same table.
**Speed.** Most of 16 % of a warm check.
**Risk.** `written_names` must be complete before the first `guarded` call of a piece; if printing still adds names, key the cache on its size. The backend report may cover this too.
**Confidence.** CONFIRMED (cost, repetition); SUSPECTED (that `written_names` is complete).

## 4. The parser and the resolver answer "what is this C name" differently

**Today.** With `typedef int T;` and `#define T(x) ((x)+1)` in a header, `T a = 1;` is accepted. `T *p = &v;` fails with "'T' is a type, not a value" and "'p' is not declared", and `m::T *q` fails the same way. C accepts all of them, since `T` without `(` does not expand. The cause: `ModuleTypeOracle::names_type` (src/sema/collect.cpp:863-898) returns `macro->names_type` for any macro, while the resolver asks `replacing_macro(..., expanded)` and then the hidden table.

The rule (macro first, unless function-like without `(`; then typedef or value; visible, or only in the C file) is written in:
- `names_type`, `declares`, `function_macro` (collect.cpp:863, :905, :925);
- `bind_c_name` (resolve.cpp:741) and `check_bound` (about :885-933), which runs right after it and looks the name up again;
- `c_typedef_name` and `can_stand` (lookup.cpp:700, :558);
- `c_name_use` (unused_imports.cpp:233).

Beside it, "what does `m::name` mean" is a pair of queries, `exported_declarations(...).empty()` then `c_exported.has(...)`, written out at about 18 places in collect, resolve, lookup, index and unused_imports. `lookup_module_level` also returns null both for "not found" and for "ambiguous, already reported", so about 11 callers ask `ambiguous_imports` again.

**Shape.** One query in lookup.cpp, `meaning(module, path, called)`, giving a variant: Cove symbol; ambiguous (the candidates); C name (macro, hidden declaration, declaration, whether visible, header line); none. It also gives the import it came through (finding 6). It reports nothing. The oracle, resolver, unused imports and index read it; `lookup_exported`'s errors move to one reporting function.

**Lines.** -120 to -180, +80.
**Speed.** Neutral; resolution is 4.7 % and the oracle's lookups 1.2 %.
**Closes.** No recorded gap; the `T *p` error is an unrecorded bug.
**Risk.** Touches many call sites, and error texts must stay. The bug alone is fixable by passing "`(` follows" to `names_type`.
**Confidence.** CONFIRMED (disagreement run, copies read).

## 5. Types are lowered twice, by two sets of rules

**Today.** Collection needs the types of impl heads and type-parameter defaults before names are resolved. So lookup.cpp has a second lowering, from unresolved syntax: `plain_base` (:24), `chain_end` (:71), `head_type` (:212), `named_head_type`, `struct_reference_type`, `typedef_type`, `read_default`, `typedef_head_type`, about 450 lines in :24-430 and :690-810. The checker's own is `lower_type`, `lower_named`, `lower_tag` and `decl_type` (check_type.cpp:20-215, :465, :537).

They disagree. With `typedef typeof(P) Q;`, `q.get()` works, but `Q::make()` gives "'Q' has no static function named 'make'". `typedef typeof(int) I; impl I` gives "'I' is not a struct". Spec 3.4 lets `T` be any typedef of a type an impl can be on. `typedef const P Q` works in both. The user-visible limit on impl heads and defaults (no `typeof`, function pointers or bit-precise integers; spec 8.2, 8.6) follows the same split.

**How it came.** `head_type` arrived with generic impls (e04818dc, 2026-11-21), `impl_head_type` with built-in impls (49ac0f54, the same day), and defaults extended it (54945e97, 2026-12-17).

**Shape.** Bind the type names of file-scope typedefs, defaults and impl heads as a step of its own, right after imports are bound; type names do not depend on impls. Then one lowering, over bound names, that both collection and the checker call.

**Lines.** -300 to -400, +100 to 150.
**Speed.** Neutral. `typedef_head_type`, now re-read for each `T::f` (resolve.cpp:1186), becomes a stored type.
**Closes.** The two errors above, which are not recorded.
**Risk.** The largest change here. `typeof(expression)` needs an expression's type, which only the checker has, so it must be answered on demand or still refused with an exact message. The messages for defaults and impl heads are user decisions (ssot `generics.md`, 2026-12-18) and must be kept.
**Confidence.** Disagreement CONFIRMED (ran it). Restructure SUSPECTED: the order of binding was not worked through for import cycles.

## 6. Resolution knows which import gave a name, then forgets it

**Today.** `find_unused_imports` runs after the checker and works the imports out again: it looks `module_bindings` up for each path segment (unused_imports.cpp:202-226), searches `scope.imported` again for each symbol (:131), reclassifies C names (:233), and repeats `impl_in_scope` (impls.cpp:149) as `brings` (:158). The index does the segment lookup again in `module_use` (index.cpp:2576). For C names the segment is dropped from the path and kept apart in `NamePath::c_module`, read only by unused_imports, fixes.cpp:164 and index.cpp:1546, :2421. Attribute arguments and pragmas are scanned again from tokens.

**Shape.** The path keeps its written segments, with the module binding (an `Import *`) that resolution found; printing takes the last segment when `c_decl` is set, so `c_module` goes. The unused-import pass stays one walk after checking, as planned, but reads the binding.

**Lines.** -80 to -120.
**Speed.** Not measured; unused imports did not show in the profile.
**Closes.** Probably some of ssot `unused-imports.md`'s gaps, those where a use is not tied to an import; I did not match them one by one.
**Risk.** Copies of generics share the AST, so the binding must be the declaring module's. Impl uses are known only to the checker and still need its record.
**Confidence.** CONFIRMED (recomputation); SUSPECTED (line count, gaps).

## 7. `Expr` and `NamePath` are several variants laid flat

**Today.** An `Expr` (src/parse/ast.h:842-1020) is 928 bytes, a `Type` 936, a `NamePath` 344. The check makes 109,743 `Expr` (102 MB) and 24,705 `Type` (23 MB). libstdc++'s `deque` holds one element per block at this size, so each is its own allocation: 5.7 % of samples.

| Fields | Valid only for | Set by | Read by |
|---|---|---|---|
| args, close, commas, arg_names, forwards_va, preprocessor_split | calls | parser | checker, printer, index |
| method, receiver, receiver_type, inline_callee, always_inline, va_callee, filled | calls, one group per kind of callee | check_impl.cpp:530-576, 670, 768; check_inline.cpp:161, 267; check_expr.cpp:810, 2033 | c_printer.cpp:690-735 decodes which |
| bound_trait, receiver_type, receiver, rhs_receiver | operators on a trait, sharing two call fields | check_impl.cpp:898-904 | printer |
| macro_arg_text, macro_role, macro_span | macro arguments | parse_expr.cpp:555-557, resolve.cpp:1862 | checker, printer |
| member, auto_derefs, null_safe, op_loc, composed_path, field, swizzle | `.` and `->` | parser, checker | checker, printer, index |
| converted_from, str_literal | conversions | check_expr.cpp | printer |
| NamePath: sym, local, c_decl, c_tag, left_to_c | at most one is set | resolver | all |
| NamePath: by_c_name, c_hidden, printing_settles, expansion_locals, stringizes | macros and C names | resolver | checker, names.cpp |
| LocalRef: six pointers | at most one is set | resolver | all |

Two consequences:
- `x[a:b]` is `ExprKind::Index` with `op == ":"` (written parse_expr.cpp:308). Seven other places must remember to test it: unused_imports.cpp:592, check_macros.cpp:555, check_constant.cpp:1077, :1119, :1257, extract.cpp:722, :1597, c_printer.cpp:93, check_expr.cpp:2338.
- `settle_expansion` (names.cpp, about :320-345) writes `path.c_decl` and `Expr::uses` after checking.

**Shape.** In order of value for effort: (a) `ExprKind::Slice`; (b) `Expr::callee`, a variant {plain, impl method, bound trait method, inline copy, va_list form} set once by the checker and switched on by the printer; (c) call, member and macro-argument data behind a pointer per kind; (d) `NamePath::binding` and `LocalRef` as `std::variant`.

**Lines.** (a), (b) -30 to -60; (c), (d) neutral.
**Speed.** (c) should bring `Expr` to roughly 300-400 bytes, saving 50 to 60 MB here and part of the 5.7 %.
**Risk.** (c) and (d) touch hundreds of lines for clarity and memory, not behaviour. (a) and (b) stand alone. research/lowered-c-tree.md rejected a second tree; this is not one.
**Confidence.** CONFIRMED (fields, sizes); sizes after are estimates.

## 8. `DeclGroup::decls` is a vector of at most one

**Today.** Declaration lists are not in the language (spec 7.3), ast.h:585 says "at most one declarator", and the only push is in `parse_one_declarator` (parse_decl.cpp:436-457). Still 83 places mention `decls`, 22 of them loops and 51 `front`, `size` or `empty`.

**Shape.** `Decl *decl`, null for a lone tag declaration. **Lines.** -30 to -50. **Speed.** One allocation fewer per declaration. **Risk.** Mechanical only. **Confidence.** CONFIRMED.

## 9. Small

- **Trial parses leave nodes behind.** `Parser::parses_as` (parse_expr.cpp:568-585) parses a macro argument to see whether it can, in the module's own `Ast`, and keeps the nodes. Passes that loop over all nodes (unused imports, index, fixes, extract) then see names never resolved. `node_counts` and `drop_nodes_after` exist for this (parser.cpp:63-70): 2 lines. Leftover CONFIRMED by reading; a visible effect SUSPECTED, not run.
- **`NameFinding`** (src/program.h:78-107) is one struct for seven problems, most fields valid for one or two. Only an unknown name and an untold macro argument need a later answer. The rest are known at once and wait only because an error in resolution stops the checker. A finding holding its finished message, plus a small struct for the two that wait, would do. `is_unknown_name` (resolve.cpp, about :1838) searches all findings on each call. -20 to -40 lines. CONFIRMED.
- **Macro arguments are split twice**: by the parser (`MacroPieces`) and again from text by `split_arguments` (resolve.cpp:36); `macro_call_text` exists in both. CONFIRMED as duplicate; no disagreement found.
- **Stale comment** in src/sema/resolve.h: "until libclang support lands".

## Suggested order

1 and 9's trial nodes, then 2 step 1 and 3 (speed, local), 7a and 8 (mechanical), 2 step 2 with 4 and 6 as one design, and 5 last, on its own.

## Looked at and fine

- **Resolution's own lookups**: 4.7 % of samples; one name being looked up several times costs clarity, not time.
- **Two parser passes**: needed, since bodies cannot be parsed before type names are known. Pass-one answers are checked against the final ones on purpose.
- **`reexports` and `exported_declarations`** look like one walk written twice but follow different rules: impls pass whole through a list line (user decision).
- **Two scope stacks** (parser `_scopes`, resolver `_locals`): the parser needs only "is this name hidden". I looked for a disagreement by reading and found none.
- **`spelling_module`** (check_type.cpp, about :613) searches modules linearly for each C type name; it does not show in the profile.
- **Findings reported after checking**: a recorded decision (ssot `checked-names.md`), kept above.
- **wildcard-imports, module-names, type-names, declarators, definitions**: no known gaps recorded.

## Not covered

- lexer.cpp and words.h, format.cpp and the import scanner (imports.cpp) were only skimmed; the formatter was checked only for what it reads from the parser (`token_marks`).
- module_names.cpp and most of module_graph.cpp were read in part.
- The parsing, scripts and target-files gaps were read; I found no common cause among them in this area.
- Cold runs (3.2 s) were not profiled, nor were `cove emit` and builds.
