# Checked names and calls

Every unqualified name is placed by one rule list (spec 2.4), a name nothing the frontend reads declares is asked of the configured C compiler, and every call's argument count is checked (spec 3.4, 7.6).

## Decisions

The user's rulings of 2026-11-30, for the first plan of the accuracy series ("If we can't give the developer accurate information, we might as well stop building Cove"):

- Where information is missing for a decision, find what is needed and restructure so that it is available, rather than patching; no heuristics that guess.
- The C compiler is the authority: a name the frontend would report as undeclared, a reserved one included, is first confirmed by one `-fsyntax-only` run of the configured compiler with the build's flags, one run per check and only when there is a name to ask about.
- No false "not declared" error on valid code. A declaration whose type comes from a function-like macro (`VEC(int) *p = …;`) keeps its earlier behaviour, compiling and unchecked, until unseen-c-types.
- A C name some header of the program declares but the module cannot see is left to module-c-visibility, as before.
- Checking macro arguments, and function-like macro argument counts, are checked-macro-calls'.
- This plan takes from unseen-c-types typed `.cove` macros, macros naming types through a typedef probe, the names of `#include`d headers, and program-wide type names for the parser.

The user's ruling of 2026-12-01: an `#include` inside a function, struct, union or enum body, or inside an initializer, is an error, unless an `#if` skips it; one at file scope, or among an impl's or trait's items, which the generated C puts at file scope, stays allowed. The message names the form that needs no include in a body: the header defines the list as a macro (`#define OPS(X) X(1) X(2)`), and the body expands it (`OPS(CASE)`). Reasons: Cove cannot read such an include at its place, so accepting it forced a silent gap, the names after it unchecked, and two decisions of what is inside a body that disagreed; allowing it later stays backward-compatible; C files that use it stay C (docs/from-c.md). It replaces the plan choice and the gap that left the names after such an include unchecked.

## Plan choices

Not the user's; open to change.

- A module's C file is its imports' and its own `import c` headers, then its own preprocessor lines, read by libclang as one in-memory file; its own `#define`s and the files its `#include`s bring first are visible in the module only, from their line on, with C's meaning also under strict visibility, and never exported.
- Lexing moves before the headers are read (`lex_module`), rather than scanning a file's text for its preprocessor lines.
- A module's preprocessor lines are named by index in the header cache, never by line, so moving them keeps the cache.
- An object-like macro whose `typedef NAME __cove_type_NAME;` probe is valid names a type.
- Whether an `#include` stands inside a declaration or a body is decided once, from the tokens (`lex_module`, `Module::misplaced_includes`), counting any declaration begun at file scope too, not only bodies and initializers; libclang reads it as written, at file scope, and it is reported from libclang's skipped runs, so one in a group an `#if` skips is not, before libclang's errors, which reading it at file scope may cause.
- The `[[export]]` name of a function or variable of an imported module is left to C, as the generated C declares it. A name some C file of the program declares (`Program::c_names`) was left to C too, until module-c-visibility replaced that row: a name the module's own C file declares but does not make visible is bound, typed, with a warning, or left to C when it starts with `__`.
- Findings are reported after type checking, so a check with an unknown name still type-checks and writes the index, and a `_` a destructuring assignment discards drops its finding.
- A name is asked of the compiler at its place among the module's own preprocessor lines, so the compiler's preprocessor, not libclang's, decides which `#if` branch holds it (`#ifdef __clang__` with gcc); a name on a line libclang skips is asked too, rather than left unchecked.
- The `[[export]]` names of the module itself count as declared too, and mark the import whose module declares one for unused imports.
- The probe: per query `#ifndef`, `#if !__has_builtin`, then a function that uses the name in `__typeof__(N) *` and declares it on the next line, so a keyword such as gcc's `__builtin_va_arg`, whose declaration is an error too, counts as known; at most 9 queries per file, below clang's error limit of 20 at two errors a name; any other error, a compiler that does not start or one that fails without an error makes the run unable to tell, a warning with the reason; the files take the process id, as checks take no lock.
- The probe's answers are cached in `cove-c-probe.cache` by the header cache's first line, the command words and the digest of each word's file on `PATH`, and the flags; an answer that cannot tell is never kept.
- A type passed to a function is an error, no longer left to the C compiler; a C function without a prototype takes any number of arguments.

## Known gaps

- Checked names: argument counts and the rule for skipped lines in `check_call_arguments`, and whether an `#include` inside a body is in a skipped group, still follow libclang's `#if` decisions, which differ from the compiler's where an `#if` tests the compiler; a file-scope `#include` inside `#if` is read in the probe at its place, so a header of definitions there that the hoisting already included unguarded makes it unable to tell; a whole argument of a call of a function-like macro, or of a name nothing binds, and the head of its `.`/`[]` chain, is not checked (until checked-macro-calls); a name an earlier `X * name …` statement with an untyped `X` may declare is not checked in the rest of its block (until unseen-c-types); libclang is not gcc, so a declaration libclang sees and the compiler does not binds or is left to C, and only the build reports it; an unguarded header that a `.cove` file `#include`s is included twice in the probe, which then cannot tell; names inside a macro's replacement text are C's, resolved where it expands; a `.cove` file's own macro has no place for go to definition; Cove declarations on lines an `#if` skips still count (preprocessor.md).
