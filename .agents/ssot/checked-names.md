# Checked names and calls

Every unqualified name is placed by one rule list (spec 2.4), a name nothing the frontend reads declares is asked of libclang after the module's C file, and every call's argument count is checked (spec 3.4, 7.6).

## Decisions

The user's rulings of 2026-11-30, for the first plan of the accuracy series ("If we can't give the developer accurate information, we might as well stop building Cove"):

- Where information is missing for a decision, find what is needed and restructure so that it is available, rather than patching; no heuristics that guess.
- The C compiler is the authority: a name the frontend would report as undeclared, a reserved one included, is first confirmed by one `-fsyntax-only` run of the configured compiler with the build's flags, one run per check and only when there is a name to ask about. Since clang-only (2026-12-04): libclang, the C compiler's own front end, is asked (c-compiler.md).
- No false "not declared" error on valid code. A declaration whose type comes from a function-like macro (`VEC(int) *p = …;`) keeps its earlier behaviour, compiling and unchecked, until unseen-c-types, which made it a declaration (macro-calls.md).
- A C name some header of the program declares but the module cannot see is left to module-c-visibility, as before.
- Checking macro arguments, and function-like macro argument counts, are checked-macro-calls' (macro-calls.md), which replaced the rule that left a macro's whole arguments unchecked.
- This plan takes from unseen-c-types typed `.cove` macros, macros naming types through a typedef probe, the names of `#include`d headers, and program-wide type names for the parser.

The user's ruling of 2026-12-01: an `#include` inside a function, struct, union or enum body, or inside an initializer, is an error, unless an `#if` skips it; one at file scope, or among an impl's or trait's items, which the generated C puts at file scope, stays allowed. The message names the form that needs no include in a body: the header defines the list as a macro (`#define OPS(X) X(1) X(2)`), and the body expands it (`OPS(CASE)`). Reasons: Cove cannot read such an include at its place, so accepting it forced a silent gap, the names after it unchecked, and two decisions of what is inside a body that disagreed; allowing it later stays backward-compatible; C files that use it stay C (docs/from-c.md). It replaces the plan choice and the gap that left the names after such an include unchecked. Superseded by the user's decision of 2026-12-03 that `#include` is an error anywhere in a Cove file (supported-c.md).

The user's ruling of 2026-12-01 (spec 2.4 rule 4): an `[[export]]` C name used in Cove is bound to its Cove symbol, so its calls are checked like the Cove name's: `plus(1)` for `[[export("plus")]] int add(int a, int b)` is an error, and `plus` is no type. It replaces the plan choice that left such a name to C.

The user's request of 2026-12-21 (builtin-hover's audit, advisory 6): the error for a C library function used without its header names the header to import, as clang knows it.

The user's decision of 2026-12-21 (`plans/implemented/header-note-recheck.md`): "Sure, let's do the recheck, if it's only done when there's already an error." Before the header note, libclang is asked the C-name question again with the header included after the module's C file, and the note is given only when the name is then known; the question is asked only for a name already reported as not declared. It replaces the plan choice that compared header lines by spelling, and that choice's known gap.

## Plan choices

Not the user's; open to change.

- A module's C file is its imports' and its own `import c` headers, read by libclang as one in-memory file; its own preprocessor lines are no part of it (supported-c).
- Lexing moves before the headers are read (`lex_module`), rather than scanning a file's text for its preprocessor lines.
- An object-like macro whose `typedef NAME __cove_type_NAME;` probe is valid names a type.
- A name some C file of the program declares (`Program::c_names`) was left to C, until module-c-visibility replaced that row: a name the module's own C file declares but does not make visible is bound, typed, with a warning, or left to C when it starts with `__`.
- Findings are reported after type checking, so a check with an unknown name still type-checks and writes the index, and a `_` a destructuring assignment discards drops its finding; the compiler is asked before type checking, which gives a name it knows its reason where a type is needed, so such a `_` is asked too, at the cost of a question, and never reported (`plans/implemented/unknown-reasons.md`).
- A name is asked after the module's C file, the name alone (supported-c, which replaced a place among the module's own lines); since unseen-c-types the lines the build skips are not read at all, by libclang either (preprocessor.md).
- The C symbol of a function or variable that the generated C declares for the module, its own or an import's, also a mangled name such as `geo__area` written in Cove, binds that function or variable (exact-bindings): one rule, the C symbol the generated C declares; a generic's export name binds nothing, as the generated C declares only its copies, so rule 5 asks libclang. A header's C declaration of such a name is a C declaration, bound to it by rule 3; mock still names the Cove function for it, by C's linkage (`exported_function`).
- The question (`plans/implemented/clang-only.md`, which replaced the `-fsyntax-only` probe of the configured compiler; reshaped by `plans/implemented/builtin-hover.md`): `probe_c_names` asks each name through `CReader::ask` after the module's C file, a function that uses it in `__typeof__(N) *` under `#if !defined(N) && __is_identifier(N)`, else, for a keyword `__has_builtin(N)` is true for, an `#error` repeating libclang's text for a builtin used without a call, so a macro and another keyword count as known, a builtin answers `CAnswer::Builtin` by libclang's text, which a keyword builtin's `#error` repeats, and a library function with no declaration, as `memcpy`, which clang counts among its builtins, is not known; the answers are cached in the header cache's answers files with the other questions; a C file libclang cannot read makes every name one Cove cannot tell, with that reason.
- A clang builtin named but not called is an error (`plans/implemented/builtin-without-call.md`): `Checker::c_name_type` reports it from the `CAnswer::Builtin` answer, anywhere but as the callee of `_called_by`, found through parentheses as clang allows, and nothing in a function-like macro's argument (`_macro_argument`) but an argument of a function's call there, as clang 20 rejects every other use with `builtin functions must be directly called`.
- The header to import (`plans/implemented/library-function-header-note.md`): `read_answer` keeps the first note libclang attaches to a question's problem (`MacroAnswer::note`, cached as a `note` line); `probe_c_names` takes the header from clang 20's note `include the header <…>` (`INCLUDE_HEADER`) into one map for the program, `Program::c_library_headers`, as clang's record does not depend on the module; `report_unknown` adds the note after the module notes, for a value use, when `CReader::name_question` with the header (`plans/implemented/header-note-recheck.md`) finds the name known; that answer is kept for the run only, as it reads files the C file need not read, and a fatal error in any file is a question's problem, as clang reads no more after it. No table of Cove's own; std's modules are named only by the exposing note.
- A type passed to a function is an error, no longer left to the C compiler; a C function without a prototype takes any number of arguments.

## Known gaps

- Checked names: names inside a macro's replacement text are C's, resolved where it expands.
- A builtin in a function-like macro's argument, outside a function's call there, is left to the C compiler, as only the expansion tells whether the macro calls it: `ID(__builtin_trap);` with `#define ID(x) (x)` passes `cove check`, while `CALL(__builtin_trap);` with `#define CALL(f) f()` is valid. A keyword builtin called in parentheses, as `(__builtin_offsetof)(struct P, b)`, passes too, which clang rejects; the C-name question answers keyword and identifier builtins alike.
