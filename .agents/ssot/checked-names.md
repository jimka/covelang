# Checked names and calls

Every unqualified name is placed by one rule list (spec 2.4), a name nothing the frontend reads declares is asked of the configured C compiler, and every call's argument count is checked (spec 3.4, 7.6).

## Decisions

The user's rulings of 2026-11-30, for the first plan of the accuracy series ("If we can't give the developer accurate information, we might as well stop building Cove"):

- Where information is missing for a decision, find what is needed and restructure so that it is available, rather than patching; no heuristics that guess.
- The C compiler is the authority: a name the frontend would report as undeclared, a reserved one included, is first confirmed by one `-fsyntax-only` run of the configured compiler with the build's flags, one run per check and only when there is a name to ask about.
- No false "not declared" error on valid code. A declaration whose type comes from a function-like macro (`VEC(int) *p = …;`) keeps its earlier behaviour, compiling and unchecked, until unseen-c-types, which made it a declaration (macro-calls.md).
- A C name some header of the program declares but the module cannot see is left to module-c-visibility, as before.
- Checking macro arguments, and function-like macro argument counts, are checked-macro-calls' (macro-calls.md), which replaced the rule that left a macro's whole arguments unchecked.
- This plan takes from unseen-c-types typed `.cove` macros, macros naming types through a typedef probe, the names of `#include`d headers, and program-wide type names for the parser.

The user's ruling of 2026-12-01: an `#include` inside a function, struct, union or enum body, or inside an initializer, is an error, unless an `#if` skips it; one at file scope, or among an impl's or trait's items, which the generated C puts at file scope, stays allowed. The message names the form that needs no include in a body: the header defines the list as a macro (`#define OPS(X) X(1) X(2)`), and the body expands it (`OPS(CASE)`). Reasons: Cove cannot read such an include at its place, so accepting it forced a silent gap, the names after it unchecked, and two decisions of what is inside a body that disagreed; allowing it later stays backward-compatible; C files that use it stay C (docs/from-c.md). It replaces the plan choice and the gap that left the names after such an include unchecked.

The user's ruling of 2026-12-01 (spec 2.4 rule 4): an `[[export]]` C name used in Cove is bound to its Cove symbol, so its calls are checked like the Cove name's: `plus(1)` for `[[export("plus")]] int add(int a, int b)` is an error, and `plus` is no type. It replaces the plan choice that left such a name to C.

## Plan choices

Not the user's; open to change.

- A module's C file is its imports' and its own `import c` headers, then its own preprocessor lines, read by libclang as one in-memory file; its own `#define`s and the files its `#include`s bring first are visible in the module only, from their line on, with C's meaning also under strict visibility, and never exported.
- Lexing moves before the headers are read (`lex_module`), rather than scanning a file's text for its preprocessor lines.
- A module's preprocessor lines are named by index in the header cache, never by line, so moving them keeps the cache.
- An object-like macro whose `typedef NAME __cove_type_NAME;` probe is valid names a type.
- Whether an `#include` stands inside a declaration or a body is decided once, from the tokens of the lines the build keeps (`report_misplaced_includes`, at the end of `decide_conditionals`, preprocessor.md), counting any declaration begun at file scope too, not only bodies and initializers; it is reported before libclang reads the headers, as libclang would read it at file scope, so a skipped branch's braces do not count and an `#if` that tests the compiler is decided by the build's compiler.
- A name some C file of the program declares (`Program::c_names`) was left to C, until module-c-visibility replaced that row: a name the module's own C file declares but does not make visible is bound, typed, with a warning, or left to C when it starts with `__`.
- Findings are reported after type checking, so a check with an unknown name still type-checks and writes the index, and a `_` a destructuring assignment discards drops its finding; the compiler is asked before type checking, which gives a name it knows its reason where a type is needed, so such a `_` is asked too, at the cost of a probe slot, and never reported (`plans/implemented/unknown-reasons.md`).
- A name is asked of the compiler at its place among the module's own preprocessor lines, so the compiler's preprocessor, not libclang's, decides what it sees; since unseen-c-types the lines the build skips are not read at all, by libclang either (preprocessor.md).
- The C symbol of a function or variable that the generated C declares for the module, its own or an import's, also a mangled name such as `geo__area` written in Cove, binds that function or variable (exact-bindings): one rule, the C symbol the generated C declares; a generic's export name binds nothing, as the generated C declares only its copies, so rule 5 asks the C compiler. A header's C declaration of such a name is a C declaration, bound to it by rule 3; mock still names the Cove function for it, by C's linkage (`exported_function`).
- The probe: per query `#ifndef`, `#if !__has_builtin`, then a function that uses the name in `__typeof__(N) *` and declares it on the next line, so a keyword such as gcc's `__builtin_va_arg`, whose declaration is an error too, counts as known; at most 9 queries per file, below clang's error limit of 20 at two errors a name; any other error, a compiler that does not start or one that fails without an error makes the run unable to tell, a warning with the reason; the files take the process id, as checks take no lock.
- The probe's answers are cached in `cove-c-probe.cache` by the header cache's first line, the command words and the digest of each word's file on `PATH`, and the flags; an answer that cannot tell is never kept.
- A type passed to a function is an error, no longer left to the C compiler; a C function without a prototype takes any number of arguments.

## Known gaps

- Checked names: libclang is not gcc, so a declaration libclang sees and the compiler does not binds or is left to C, and only the build reports it; an unguarded header that a `.cove` file `#include`s is included twice in the probe, which then cannot tell; names inside a macro's replacement text are C's, resolved where it expands; a `.cove` file's own macro has no place for go to definition.
