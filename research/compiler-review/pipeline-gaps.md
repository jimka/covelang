# Pipeline and known gaps

Read: all of architecture/, the stage headers and entry points, every core "Known gaps" list. Measured on a release build
with stage timers added to a copy of the tree. Gap lists hold 448 bullet lines, 234 of them in compiler and language areas.

## The pipeline as it is

load modules -> lex -> read C headers (libclang) -> `#if` lines + parse declarations -> collect -> tests -> parse file-scope
expressions -> parse bodies -> resolve -> check -> name findings -> **emit (also for `cove check`)** -> unused imports -> index.

`cove check --tests` on tests/std, headers cached, CPU ms (heap in use after the stage, MB):

| Stage | ms | heap |
|---|---|---|
| load modules | 23.6 | |
| lex | 37.9 | 27 |
| C headers, cached | 86.0 | 62 |
| parse declarations + collect | 19.8 | 76 |
| parse expressions + bodies | 84.6 | 147 |
| resolve | 34.1 | |
| check | 91.5 | 155 |
| emit, text thrown away | about 125 | |
| total | about 505, 3.67e9 instructions | peak RSS 240 (318 cold) |

A cold run (no header cache) takes 17.1 s of CPU, nearly all of it libclang.

The order is right up to the checker: libclang must come before parsing, and declarations before bodies. It is wrong at one
place: the backend decides which copies and instances exist, and reports errors about them (finding 2).

Five features, end to end:

| Feature | Where it needs its own path | Worked out twice |
|---|---|---|
| Generics with bounds | collection lowers heads; checker walks copies (`check_copies.cpp`); backend walks them again (`Instances`) | type lowering; the set of copies; the endless check; the callee a bound chooses |
| `defer` | resolver rejects captures; `check_defer.cpp` jump scopes; backend prints the text again at each exit | nothing, but a copied text can bind differently (gaps deferred-statements 15, 16) |
| Default and named arguments | parsed late, resolved as `_in_default`, placed by `place_arguments`, printed without marks | nothing; placement is one function whose result the backend and index read. A good model |
| Vectors | lane count read by both lowerings; temporaries by the backend | type lowering |
| `import c` macros | asked by parser (type or value), resolver (roles), checker (type), backend (`settle_expansion`) | the same call, with more known each time; the last answer comes only by printing |

## Findings, by value

### 1. A local captures the printed C name of an exported Cove symbol: a silently wrong program (bug)

- Places: `src/sema/resolve.cpp:818` (`reject_hidden_by_local`), called only at `:777`, for a path bound to a C declaration
  through `m::`. A Cove symbol whose C name comes from `[[export]]` is never tested.
- Today: programs in "Bugs" below; exit 5 instead of 0 with no diagnostic. re-exports.md:17 fixed the same thing for C names only.
- Proposal: one test for every bound module-level name, on the name the generated C prints (`Symbol::c_name` or the C
  declaration's). Mangled names hold `__`, which no local can, so only exported and C names cost a `find_local`.
- Size: about +15/-5 lines, small, low risk, no measurable cost expected. It does not cover names inside a macro's expansion
  (deferred-statements 15, 16). Confidence: bug verified, size estimated.

### 2. Copies and instances are found while printing, so `cove check` prints the whole program and holds back errors

- Places: `src/main.cpp:793` emits only when there is no other error. Semantic errors live in the backend:
  `src/backend/emit_c.cpp:225,329,550,558,1178`, `src/backend/instances.cpp:130,223,384`, `src/backend/mocks.cpp:73`, and
  the C-name claims of copies and instances.
- Cost, measured: emit is about 24 % of a warm check, more than type checking, and its text is dropped.
- Cost, verified: `struct A { int x; struct A inner; };` beside an undeclared name reports only the name; "contains itself by
  value" shows after that is fixed. The same for a clash of `Box<int *>` with `Box<struct int_ptr>`.
- Cost in code: `src/sema/check_copies.cpp` (385 lines) and `Instances` (`src/backend/instances.cpp`, 483) each walk the
  copies, with their own endless-instantiation walk.
- Proposal: a stage `instantiate(Program &)` between check and emit. A worklist starts at the concrete bodies; each entry is
  a (generic, arguments) pair with its callees resolved once; the stage claims names, checks needs, endless chains and type
  order (`TypeOrder` moves here), and gives each module its lists of copies and instances. Printing then only reads the result.
- What remains in `cove check`: `settle_expansion` for macro calls prints single expressions, and unused imports and the
  index read its answers. The stage must also supply `Expr::uses` and `Program::instances`, now filled by printing. This is
  the main risk: a use the printer finds and the worklist misses would leave C without a definition. An assertion in the
  printer that every copy is listed makes such a miss loud in the tests.
- Size: estimate +450/-600 lines, large (three plans: list the copies; move the errors; stop printing in check).
- Speed: up to about 100 ms of 505 (20 %) off warm check, editor and query; an estimate, since the new walk costs something.
  Memory: neutral or slightly lower.
- Gaps closed: generated-c 35; parts of generics 62 and 64; and bounds-and-operator-traits 37 (bounded callees in `[[inline]]`). For scale: the printed set for
  tests/std is 1,520 distinct copies, about 1,880 printed.
- Confidence: problem verified, saving likely.

### 3. Types are lowered twice, by collection and by the checker

- Places: `src/sema/lookup.cpp:20-428` (`head_type`, `named_head_type`, `late_type`, `struct_reference_type`,
  `typedef_type`, `read_default`, cycle state `HeadRead`) and `Checker::lower_type`, `lower_base`, `lower_named`,
  `lower_tag` (`src/sema/check_type.cpp`, 927 lines).
- Cost: about 400 lines, and each new type form has to be added in both. impls-and-traits.md:44 itself says that only one
  lowering would close its gap.
- Proposal: a `TypeLowering` class used by both, given a name lookup and a callback for what needs an expression typed
  (`typeof(e)`, an array length). Collection passes a callback that types on demand, with the visiting mark constants use.
- Size: estimate +150/-400 lines, medium to large, medium risk: collection runs before file-scope expressions are parsed, so
  `typeof(e)` in a head first needs that parse moved ahead of impl registration. Speed neutral.
- Gaps: impls-and-traits 46 by the shared class alone; 44 and 45 only with the reorder. Spec 3.7 and 8.2 state 45 as a rule,
  so allowing it is the user's decision. Confidence: duplication verified, plan likely.

### 4. Which diagnostics appear, and in what order, is decided by many separate mechanisms

- Places: `src/support/diag.cpp` prints at once, with global state for quiet, held, postponed, unfinished, repeated and
  stopping errors. Users: `resolve.cpp:889,2046-2053`, `check_inline.cpp:177`, `check_expr.cpp:168-181`,
  `check.cpp:672`, `emit_c.cpp:1593`, `parse_expr.cpp:587`, `module_names.cpp:396-491`, `main.cpp:1512-1604`.
  `Program::placed_diagnostics`, `Program::postponed_members` and `Module::name_findings` are three stores of "report later".
- `resolve.cpp:2046-2053` runs a resolution, then cuts `name_findings` back to its old length to undo it.
- Proposal: `struct Diagnostic { Severity; Loc; std::string text; notes; fixes; }` collected in a `Diagnostics` list, passed
  as the sink. A trial takes its own list and drops or appends it; a condition is a list kept by its owner; printing sorts by
  file and line once. `placed_diagnostics` and `postponed_members` become such lists.
- Size: estimate +120/-250 lines, medium, medium risk (expected outputs may change order). No speed effect.
- Closes no recorded gap. Confidence: verified places, sizes guessed. Do it after finding 2, which removes one user.

### 5. Printing depends on a global with many modes

- `active_instances()` is used 53 times, 39 of them in `src/backend/c_printer.cpp`; `Instances` (`src/backend/instances.h`)
  holds the copies and also the printer's state: static initializer, macro argument, expansion, callee, CPU function.
- Proposal: with finding 2 done, keep the copies read-only and pass a `PrintContext &` that holds the modes. On its own this
  only moves state. Size: about neutral, medium, low risk; do it as the last part of finding 2. Confidence: verified/likely.

### 6. The pipeline has no single owner (small)

- `generate_c` (`src/main.cpp:719`) runs half the stages; `read_declarations` (`src/sema/module_names.cpp:163`), in a file
  about import names, runs lexing, headers, parsing and collection.
- Proposal: `src/compile.cpp` with the whole sequence. Moves about 200 lines, adds none. Small, low risk.

## Known gaps by root cause

| Root cause | Gaps (`.agents/ssot/`, line) | Change that removes them | Size |
|---|---|---|---|
| A. Two type lowerings, before expressions are typed | impls-and-traits 44, 45, 46 | finding 3 | medium-large |
| B. libclang answers about stand-ins, not the generated C | macro-calls 66-70, 75, 80, 82, 86, 88, 90, 92, 94; enum-types 32 | write the real definitions and prototypes into the question, from the backend's printer | large; likely closes 68, 69, 82, enum-types 32; the others are separate limits |
| C. C's rules for scalar operands left to clang | conversions 39-43; matrix-types 50, 54, 56; array-slices 54; c-headers 72; brace-lists 24; supported-c 51, 53, 54 | one operand rule table in the checker for conversions 43, matrix 50, 54 and slices 54, which today pass `cove check` and fail the build. The rest stay | medium, about +150 lines (guess) |
| D. Copies known only at printing | generated-c 35; bounds-and-operator-traits 37; parts of generics 62, 64 | finding 2 | large |
| E. Names inside a macro's expansion are not seen by name rules | deferred-statements 15, 16 | apply the capture rule to the names an expansion uses, which the resolver already asks for | medium |
| F. Temporaries only in function bodies | matrix-types 53; null-safe-access 11; array-slices 55 | none worth it for file scope; unevaluated operands could print a typed null instead | small, partial |
| G. Header facts kept by file, not by entry | c-headers 60, 61, 63, 64; unused-imports 21-23 | key records by entry of the include graph. Rare C; not worth it now | large |
| H. Pass 1 skips tokens; specifier macros and late attributes unread | parsing 21-24; multiple-return-values 16 | separate fixes: attributes after a declarator (23) and declaring destructured names after the call (16) are small. No common change | small each |

C and E matter most to a developer. C is where check and build disagree; conversions 43 is marked "a question to the user", which makes
it their decision. E's case 15 runs with a wrong array size and no word (reproduced).

### Checked by programs

About 30 gaps were tried with check and build. These no longer hold as written:

1. string-literals-as-str 23: `static Str s = ("abc");`, `(("abc"))` and the member form build and run.
2. macro-calls 85: a statement macro in a `for`'s first clause gets Cove's own error.
3. macro-calls 93, first half: `OUTER(k, OUTER(j, use(j)))` checks and builds in three shapes tried.
4. supported-c 58: both words are Cove errors now, though poorly worded.
5. conversions 40, only its `__func__` example: nothing warns.
6. re-exports 27: `m::limit` after such a macro is accepted. For an exported Cove symbol the reason is finding 1's hole, so
   fixing that must keep the `extern` case apart.

array-slices 55 holds at file scope only. The others tried hold, among them impls-and-traits 44-46, parsing 23 and 24,
multiple-return-values 16, conversions 43, matrix-types 50 and 54, array-slices 54, macro-calls 82 and 86, enum-types 32,
generated-c 35 and deferred-statements 15. matrix-types 55 was inconclusive.

## Other things worth a look

- **Documentation drift is very small.** Of the identifiers in architecture/, one is gone from the code: `local_at` at
  `architecture/3-declaration-collection.md:19` (now `find_local`). In ssot, names no longer in the sources include
  `convert_literal_to_str` (conversions 29), `MacroScope` (c-headers 32), `c_answer` (default-arguments 24), `make_slice`
  (array-slices 20), `code_of` (agent-queries 23); some may be history. A test listing such names would keep both exact.
- **The architecture pages are long**: about 48,000 words, 7,200 for C headers alone.
- **Compiler build time is fine**: 38 s, 142 s of CPU, clean release at -j6.

## Bugs found

1. Finding 1, two modules: `lib.cove` `[[export("limit")]] int limit = 0;`, `main.cove`
   `import lib; int main() { int limit = 5; (void)limit; return lib::limit; }` exits 5, not 0.
2. The same in one module: `[[export("c_total")]] int total = 3; int main() { int c_total = 1; return total - 3 + (c_total - 1); }`
   exits 254, not 0. With an exported function, check is silent and clang fails: "called object type 'int' is not a function".
3. File scope `enum { kd = 7 };` with a macro `KDO` expanding to `kd`, used as an array length in a deferred statement: check is
   silent, the build fails with "use of undeclared identifier 'kd'". Related to macro-calls 82.
4. Type-cycle and instance-clash errors hidden by any other error (finding 2).

## Leave alone

- Parsing in two passes over kept token ranges, and headers read before parsing.
- `place_arguments` and `CallDetails::filled`: decided once, read by all later stages.
- Interned semantic types; `c_meaning` as the only C name lookup; the header and answer caches.
- `for_children` (`src/parse/ast.h:1400`) and `operands` over it: the shared expression walk exists. The checker's walk that
  mirrors the resolver's (`src/sema/check_internal.h:530-545`) does different work at each node; merging them would not be simpler.
- C written only after the last error check.

## Not looked at

The std areas' gaps, the VS Code extension's code, the inside of `c_headers.cpp`, the test suite's structure, `tools/`.
About 6 KB of the gap lists, from the end of tests.md to the start of unused-imports.md, was not read in full. No proposal
was prototyped, so every line count and saving is an estimate.
