# Per-module phases: reading a module's C file after its Cove declarations

Date: 2026-12-03. Scope: research on whether Cove's compiler, written again today, should run its stages per module (or
per import cycle) rather than in one global order, so that libclang reads each module's C file with the C of its Cove
declarations in front of it. Section 1 maps the current order with file and line, and what each stage takes from the
stages before it. Section 2 sets out what the parser needs from libclang, where the hypothesised circularity lies.
Section 3 lists every recorded known gap that the stage order causes, and one that is not recorded, and says for each
whether the proposed order closes it. Section 4 works out whether the circularity resolves, for import cycles, generics,
types headers, the header cache, `#line` mapping and the rule that the C compiler decides the kept lines. Section 5
gives the incremental path, its cost and what it breaks. Section 6 tries to refute the idea. Section 7 names the
overlaps with the three other ideas. Section 8 lists the questions the user would need to decide. The probes ran in the
session's scratchpad against `build/debug_checked/cove`, which was built on 2026-11-30, about 300 commits behind `main`
(there is no newer binary, and `make` was not run); where its behaviour differs from today's source, the report says so
and relies on the source and the area files.

## Summary

- **Verdict: not worth it as a pipeline restructuring.** Running collect, print and read per module or cycle touches
  every stage driver, breaks the batching of the C compiler probes and several whole-program steps that look upwards
  in the module graph, and closes one recorded gap that has a workaround. A much smaller change, a second libclang
  read for only those modules whose own `#include` files spell a Cove C name, closes the same gap. Even that falls
  below the 2026-12-03 stopping rule unless the user wants C generator macros over Cove types (section 6).
- **The premise is only half true.** libclang reads every module's C file once, before the parser
  (`src/main.cpp:689`), but it is asked again at every later stage through `CReader::ask`
  (`src/sema/c_headers.cpp:3606`). Those questions already carry Cove stand-ins: the macro questions define and declare
  Cove tags, `check_c_names` writes a declaration that stands for each clashing Cove symbol
  (`Checker::standing_declaration`, `src/sema/check_c_names.cpp:167`), and the enum probe prints Cove enums for the C
  compiler. So libclang does see Cove declarations. What it never sees is a Cove declaration *in front of a module's own
  preprocessor lines*.
- **Of the recorded gaps, one needs the order changed.** The c-headers.md gap ("a file-scope `#include` … that relies
  on Cove declarations before it fails libclang's reading") is the only one that the order alone causes, and the
  generated C already places the module's types and exported prototypes before its own `#include` lines
  (`emit_module_source`, `src/backend/emit_c.cpp:1101`). So today the C compiler would accept such a header while Cove
  stops at libclang's error. The macro-calls.md gap about expansions that name a Cove function by its C name needs no
  new order: it is the deferred "about 15 lines" that would add Cove functions to the questions' stand-ins. The gap
  about declaring macro calls outside a body needs the second read *and* the call printed as an own line.
- **The circularity resolves for types and exports, and nothing else is needed.** preprocessor.md already makes a name
  of a file's own `#include` an error wherever Cove prints C that importers read (type definitions, exported
  declarations). So the declarations an own header could rely on (types and exported functions and variables) never
  depend on that header, and they can be written in front of it. Statics come after the own lines in the generated C
  as well, so there is nothing to change for them.
- **A gap that is not recorded.** A C header that a Cove module imports and that includes a generated Cove header
  (`#include "geo.cove.h"`, the form docs/from-c.md shows for C code) fails on a clean build with
  `'geo.cove.h' file not found`. It works only when an earlier run left the header in the C directory, and then
  libclang reads the earlier run's text. Only a true per-cycle order, where each cycle is printed before its importers
  are read, closes it. Defining the shared struct in C works around it.
- **Cost.** The full per-cycle pipeline would take an estimated 800 to 1500 changed lines across about 15 files, and it
  would change the order of diagnostics in many `tests/diagnostics` and `tests/errors` expectations. The targeted
  second read is an estimated 200 to 350 lines in `c_headers.cpp`, `main.cpp`, `resolve.cpp` and `check_c_names.cpp`,
  plus tests and spec 2.4. It costs about 37 ms per affected context when the cache misses, and nothing for a module
  whose own headers spell no Cove name.

## 1. The current order

`generate_c` (`src/main.cpp:662`) runs every stage for every module before the next stage starts, and stops after any
stage that reported an error, except that `cove check` goes on past a body's syntax error:

| Step | Where | Needs from earlier steps |
|---|---|---|
| Import pre-pass, module graph, SCCs, `Program::c_headers(k)` | `load_program`, `src/modules/` (before `generate_c`) | the files |
| Lex every module, `directive_lines`, comments, macro lines rejected | `lex_module`, `src/parse/parser.cpp:159`; `main.cpp:685` | the import section's end |
| Decide `#if` lines with the configured compiler (`-E`) | `decide_conditionals`, `src/backend/c_probe.cpp:848`; `main.cpp:689` | headers of `c_headers(k)`, own preprocessor lines |
| libclang reads each distinct module C file: headers, then own lines, macro probes per point | `CReader::read`, `src/sema/c_headers.cpp:3636` | kept lines only |
| Merge `c_exported`, re-exports (fixpoint over all modules), `c_visible` | same function | every module's context |
| Bind import qualifiers, parse pass 1 (declarations; bodies and file-scope expressions kept as token ranges) | `bind_import_modules`, `parse_module_declarations` (`parser.cpp:281`); `main.cpp:694-696` | `c_visible`, `find_in_c_file`, macro questions |
| Collect every module's declarations, bind imports, impls, claim C names | `collect_declarations`, `src/sema/collect.cpp:605`; `main.cpp:699` | all ASTs |
| Test marks | `collect_tests`; `main.cpp:704` | symbols |
| Re-ask pass 1's answers, parse file-scope expressions | `parse_module_expressions`, `parser.cpp:314`; `main.cpp:709` | Cove type names of every module |
| Parse pass 2 (bodies) | `parse_module_bodies`, `parser.cpp:292`; `main.cpp:718` | same |
| Resolve names to Cove symbols, locals or `CName`s of the context | `resolve_names`, `src/sema/resolve.cpp:1874`; `main.cpp:725` | contexts, symbols |
| Ask the C compiler about names nothing declares (one run over all modules) | `unknown_names`, `probe_c_names` (`c_probe.cpp:767`); `main.cpp:730-734` | resolution's unknowns |
| Type check: enum underlying types (probe rounds), impls, each module's groups and bodies, inline calls, C names | `check_types`, `src/sema/check.cpp:467`; `main.cpp:742` | everything above; questions on demand |
| Unused imports, then index or extract | `find_unused_imports`, `write_index`; `main.cpp:755-769` | a clean check |
| Print every module, then `TypeOrder` over all, then each cycle's types header | `emit_program`, `src/backend/emit_c.cpp:1165`; `main.cpp:773` | checked program, every module's macros |

Two kinds of C reading exist, and the distinction matters for the rest of this report:

- **The context read.** It happens once, before parsing. The in-memory file is the command line's macros, then a
  `#include` per header line of `c_headers(k)`, then the module's own preprocessor lines, with point markers between
  them. Everything bound to C later (`NamePath::c_decl`, `CName` types, `c_visible`) points into these contexts. An
  error with a location stops the build at the `.cove` line.
- **Questions.** They come at any later stage: the parser's macro calls (`macro_call`, `macro_roles`,
  `macro_declares_at_file_scope`, `collect.cpp:690-710`), the checker's value questions with Cove tags defined and
  declared, `returns`, and `check_c_names` with `standing_declaration`. A question reparses the context's text in a
  scope, with a precompiled preamble, and adds a snippet after it. The snippet always comes after the own lines.

## 2. What the parser needs from libclang

Pass 1 and pass 2 consult `ModuleTypeOracle` (`collect.cpp:623` onwards):

- `names_type`: a name with no Cove declaration is a type when the C name the module sees names one, a typedef or a
  macro naming a type, else when the module's C file declares it as one (`find_in_c_file`). The own `#include` files'
  names are among them (`OWN_INCLUDES` entries), and the module's code may use them anywhere (spec 2.4).
- `function_macro` and `macro_at`: whether `NAME(` is a call of a function-like macro, with the macro in effect in
  `MacroScope::Code` (after the own lines) or `MacroScope::Types` (after the headers only).
- `macro_call` and `macro_roles`: questions on whether a call names a type, what it declares, and how each argument is
  used. These are already late reads with a snippet.

So the hypothesised circularity is real in one direction. The parser needs the own headers' type names and macros to
parse the module's code, and the own headers (in the gap) need the module's Cove declarations. Two facts cut it down.

First, a Cove module allows use before declaration, so its code can use an own header's names anywhere. But
preprocessor.md (plan choice of module-c-visibility) makes such a name an error wherever Cove prints C that importers
read: a type definition, an exported declaration, an impl's signature, an exported `inline` or generic body. The
declarations that the generated C prints *before* the own lines are exactly those: the cycle's types header and the
module header. They therefore never depend on an own header, and the circularity has no cycle at the level of
declarations.

Second, the parser itself already lives with knowledge that comes in two steps. Pass 1 runs before any module's
declarations are collected, so `names_type` cannot yet see a Cove type of another module; `parse_module_expressions`
asks each recorded answer again (`Ast::pass_one_answers`, `parser.cpp:317`) and reports one that changed as an error
(spec 2.3). A second C read can use the same discipline.

## 3. Gaps caused by stage order

All `## Known gaps` sections of `.agents/ssot/` were read. The gaps below are caused by when a stage runs rather than
by C itself. The others (visibility conventions, libclang versus gcc, cache invalidation, macro-role heuristics, vector
lanes, line mapping inside macro arguments, test-build headers) come from C, from libclang's API or from the layout of
the generated C, and would not change with another stage order.

| Gap (area file) | Cause | Closed by per-module phases? |
|---|---|---|
| A file-scope `#include` that relies on Cove declarations before it fails libclang's reading (c-headers.md) | The context read has no Cove C in front of the own lines. The generated `.c` already has it: `#include "<m>.cove.h"` (types and exported prototypes), then the instances, the `#undef`s and the own lines (`emit_c.cpp:1101-1110`) | Yes, for types and exported declarations. Statics stay after the own lines in C too. A second read suffices; no per-module pipeline is needed |
| Declarations a macro call expands to outside a body are an error that says to put the call in a header (macro-calls.md) | The call is not in the context. The suggested header fails when its arguments name Cove types or functions, by the gap above | Partly. It needs the second read *and* the call printed as an own line, with its arguments as C, after resolution. File-scope declarations that use a type the call declares would still be read in pass 1 before the call is read (section 4) |
| A macro whose expansion names a Cove function or variable by its C name has a type Cove cannot tell (macro-calls.md) | Questions declare Cove tags but no Cove functions or variables | Not an order problem. Questions run after collection already; adding `standing_declaration` for the named C names is the deferred "about 15 lines" |
| Copies and instances claim their C names while the backend prints them, so `cove check` and the editor report no clash between two (generated-c.md) | Printing runs after checking, and check-only runs no claims | No. Checker versus backend, idea 4's territory |
| An error a round of `decide_enum_types` reports inside a `typeof` uses that round's types (enum-types.md) | Inside the checker | No |
| A string literal beside a `Str` in `?:` is reported at the module's end (string-literals-as-str.md) | Inside the checker | No |
| Pass 1 skips a declaration after a missing `;` behind some values (parsing.md) | Pass 1 has no type names | Barely. With imported cycles finished first, pass 1 would know their type names, but the module's own names still need two passes |
| **Not recorded:** a C header that a Cove module imports and that includes a generated Cove header fails on a clean build | The context read precedes the printing of every module, also of the modules below | Only by a true per-cycle pipeline that prints each cycle before its importers' contexts are read |

The last row was probed. `geo.cove` declares `struct Vec2`, `c/legacy.h` holds `#include "geo.cove.h"` and a
`static inline` function over `struct geo__Vec2 *`, and `main.cove` imports `geo` and `legacy.h`:

```console
$ cove emit main.cove -d out --cflag -Ic
c/legacy.h:1:10: error: 'geo.cove.h' file not found
$ cove emit geo.cove -d out --cflag -Ic && cove emit main.cove -d out --cflag -Ic
$
```

The first run fails on every attempt, since it writes nothing. After another run has left `geo.cove.h` in the C
directory, the build passes, and libclang reads that earlier run's text. If `geo` has changed since, Cove judges this
run against the old header while the C compiler reads the new one. The header cache notices the change only on the
next run. A project build behaves the same way, since the C directory is on libclang's `-I` path.

The first row was probed as well, but the 2026-11-30 binary still printed every header into `cove_types.h` ahead of
all types, and did not stop on libclang's error in a header body. So that probe shows the older layout, not today's.
Today's layout comes from `emit_module_source`, and the stop on a libclang error with a location from
ARCHITECTURE.md item 6. The shape of the gap:

```cove
// main.cove
struct [[export("geo_point")]] Point { int x; int y; }

#include "point_size.h"   // enum { POINT_BYTES = sizeof(struct geo_point) };
```

```c
/* main.c as Cove prints it today */
#include "main.cove.h"       /* its types header defines struct geo_point */
#include "point_size.h"      /* C accepts this */
```

libclang reads `point_size.h` with no `struct geo_point` in front of it and reports an incomplete type, so Cove stops
on a program that its generated C would compile.

The same probe session showed that the old binary silently printed `DECLARE_COUNTER main__hits;` for a file-scope
declaring macro call. Today's source rejects it (`parse_decl.cpp:980-990`), so that silent wrong output is gone. It
shows why this gap was closed with an error rather than left alone.

## 4. Does the circularity resolve?

Three shapes were considered.

**A. Per-cycle pipeline** (the hypothesis). For each SCC in build order: lex, conditionals, read, parse, collect,
resolve, check, print, then the next SCC. This closes every row of section 3 marked yes, the unrecorded one included,
but it runs into the steps that look upwards in the module graph or that batch across modules:

- `check_c_names` checks a lower module's `[[export]]` name against *every* module's C file ("once for each module
  whose C file has `stdlib.h`, whether it imports `lib` or not", spec 3.6). It has to stay a final whole-program pass.
- The header guards. A header piece gets the macros of its module "where a module that reads its module's headers
  defines otherwise after them" (`header_readers`: the modules whose components reach its component). Printing a lower
  cycle's header needs the C contexts of the cycles above it, which this pipeline would not have read yet. Reading every
  context first breaks the unrecorded case again, unless contexts are read twice.
- Mocks. A test file's mock adds a hook to `cove_types.h`, which every module includes, so a lower module's C depends
  on a higher test file.
- `TypeOrder` and `InstanceDefinitions` order every type definition and instance of the program at once
  (`emit_c.cpp:1180-1186`). Instances a lower cycle's types spell are its own, so a per-cycle order is possible, but it
  is a rewrite of that code.
- `probe_c_names` runs the configured compiler once over every module, and the enum probe runs in rounds over the
  program. Per cycle, a project of 30 cycles would start about 30 compiler processes per probe kind on a cold check,
  each about 10 to 20 ms, unless a scheduler batches the cycles of one depth together.
- Diagnostics. Today a syntax error anywhere stops all modules before collection. Per cycle, lower cycles would be
  checked fully and report their errors first, so many `tests/errors` and `tests/diagnostics` expectations change.
- The re-export fixpoint and `c_visible` are computed over all modules (`c_headers.cpp:3680-3710`). Per cycle they
  would be computed per depth. That is possible, since re-exports flow upwards only.

Shape A is sound, but most of its cost is spent on keeping these whole-program steps correct.

**B. A second context read, targeted.** Keep the global order. Read every context as today (read 1), but hold an
error located in an own `#include`'s files instead of stopping. After collection and claim_symbol_names, a module
needs read 2 exactly when the files its own lines bring spell an identifier that is the C name of a Cove symbol or tag
the generated `.c` declares before the own lines. `comments_of` already tokenizes those files with `clang_tokenize`
(ARCHITECTURE.md item 6), so the identifiers are at hand. This trigger is exact: a declaration that C reads in front of
a file can change that file's meaning only through a name the file spells. That includes C's one silent case, a
`struct geo_point *` in a prototype, which without the earlier declaration is a new tag of prototype scope (a warning,
not an error). Without such a name, read 1 is exact and is kept. With one, read 2 parses:

```text
command line, headers of c_headers(k), C_PRELUDE      <- precompiled preamble, unchanged
stand-ins for the spelled Cove names and the tags they need
own preprocessor lines, with their point markers and macro probes
```

The stand-ins come from `standing_declaration` and the questions' tag definitions (`add_cove_tags`), which already
spell Cove types for libclang. They are not the backend's text, but for C's meaning they are equivalent, since only
spelled names count. Read 2 replaces the module's context, its own entries merged into `c_visible` again, and the held
errors of read 1 are dropped or, for a module that needs no read 2, reported. The order constraint is one step: the
stand-ins need each spelled symbol's lowered type, which needs resolution, while resolution binds names into the
context. Two ways out:

1. Resolve the signatures of types and exported declarations before read 2. They cannot use own-include names (the
   rule of section 2), so read 1's bindings for them are already final. Then read 2, then resolve the rest.
2. Resolve the whole module, run read 2, and resolve that module again with diagnostics held for the first run.
   Repeated errors are already reported once (diagnostics.md), but stale `c_decl` pointers into the replaced context
   must not survive.

Way 1 is cleaner. Way 2 is fewer lines. Either way, pass 1 and pass 2 answers taken from read 1 are asked again after
read 2, as `pass_one_answers` are today, and an answer that changed is the error of spec 2.3, not a silent misparse.

**C. Questions only.** Leave the contexts as they are and extend the questions (the deferred 15 lines for Cove
functions and variables in expansions). This closes the third row of section 3 and nothing else, because a question's
snippet always follows the own lines.

The other constraints the brief raises:

- **Import cycles.** Shape B is per module. The stand-ins come from symbols of the whole cycle and its dependencies,
  all collected already, so cycles need nothing special. Shape A handles a cycle as one unit, as the build order
  already does.
- **Generics.** A copy's or instance's C name is claimed only at printing (generated-c.md). An own header that spells
  `main__Box__int` would get no stand-in in shape B. That is rare enough for a cannot-tell error that names the
  instance. Shape A has the same issue within a cycle.
- **Types headers per cycle.** These are exactly what the `.c` includes before its own lines, through the module
  header. Shape B writes only the spelled subset; shape A would write the real files first.
- **Header cache.** A read-2 context's key adds the stand-in text, so editing a spelled Cove declaration, or a type it
  holds by value, invalidates that context. That costs about 37 ms cold for a context the size of `std::libc`'s, more
  with its macro probes, per affected module and per build. `cove check --unsaved` runs both builds, so a declaration
  edit in the editor costs that twice. Modules whose own headers spell no Cove name keep their shared, cached contexts.
  Today `lib/std` has no own `#include` at all, and 20 of the 644 `.cove` files under `tests/` have one.
- **`#line` mapping.** Unaffected. The stand-ins are libclang input only, an error in an own file is reported at its
  `#include` line as today, and the generated C does not change.
- **The C compiler decides the kept lines.** Unaffected, since a Cove declaration defines no macro that an own line's
  `#if` could test. The exception is the guard macros the generated headers define (`main__h__`,
  `<name>__instance__`), which no realistic header tests. `decide_conditionals` keeps running first.

## 5. Reaching it from today's code

Shape B can be reached incrementally, and in this order:

1. The questions' stand-ins for Cove functions and variables named in a macro expansion: about 15 lines
   (macro-calls.md's estimate), closing the third row on its own.
2. Hold the errors of read 1 located in own-include files, and collect the identifiers those files spell, in
   `HeaderReader::read_exports` (`c_headers.cpp:2143`) and `comments_of`: about 40 to 60 lines.
3. The trigger and the stand-in text, reusing `standing_declaration` and `add_cove_tags` (`check_c_names.cpp`,
   `check_macros.cpp`) from outside the checker: about 40 to 70 lines. Today `standing_declaration` is a `Checker`
   member, so it needs a free function or a checker instance before checking.
4. Read 2 and the context swap: `context_source` with a stand-in chunk after `C_PRELUDE`, a cache key that includes
   it, `read_exports` again for the module, and the `c_visible` merge for that module: about 60 to 100 lines in
   `c_headers.cpp`.
5. The driver step and the second resolution (way 1 or 2 of section 4), plus asking parse answers again: about 40 to
   80 lines in `main.cpp`, `resolve.cpp` and `parser.cpp`.

That totals about 200 to 350 lines, plus spec 2.4, c-headers.md, ARCHITECTURE.md item 6 and tests. With the
file-scope declaring macro call printed as an own line, its arguments as C and its declared names as own entries, add
about 100 to 200 lines, mostly in the parser and the backend's `printed_at_top`.

What shape B would break: nothing in the generated C. Diagnostics move only for modules whose own headers had an error.
Those errors are now reported after collection rather than before parsing, so a pass-1 syntax error in the same run
would come first. One `tests/errors` case per behaviour would change or be added.

Shape A means rewriting `generate_c` into a per-cycle loop, splitting `CReader::read`, `check_types`
(`decide_enum_types`, `check_impls`, `check_inline_calls` and `check_c_names` are global) and `emit_program` (global
`Instances`, `TypeOrder`, the claims table, mocks), and moving the header guards' reader analysis. Each piece is a
rewrite of its stage driver, and together they come to an estimated 800 to 1500 changed lines across about 15 files,
with the diagnostics-order churn of section 4.

## 6. Trying to refute it

The user's review rule (2026-12-03) fixes only silent or wrong results and regressions on real code, and gives rare C
a "cannot tell" or an error with a gap line. Against that rule:

- **No recorded order gap is silent today.** The own-header case stops with libclang's error at the `#include` line,
  and the file-scope declaring call stops with an error that says what to do. The generated-header case stops with
  `file not found`. Only its leftover-file variant is quietly stale, for one run, and the C compiler still judges the
  real header.
- **The common case does not occur.** `lib/std` has no own `#include`, std has no C code by decision (target-files.md),
  and an own header that spells a mangled name such as `struct main__Point` is something nobody writes. Only
  `[[export]]` names make the case plausible.
- **The workaround is the natural interop design.** Define a struct that both C and Cove code use in a C header, import
  it with `import c`, and attach Cove methods with an `impl` on the C struct (impls-and-traits.md). Generator macros
  then work in that header too.
- **Where the idea has real weight.** C's file-scope generator macros, such as klib's `KHASH_MAP_INIT_INT(name, T)`,
  BSD `<sys/tree.h>`'s `RB_GENERATE(name, type, field, cmp)` and GObject's `G_DEFINE_TYPE`, take the user's struct and
  functions as arguments. When those are Cove declarations, Cove offers no form today: the call is rejected at file
  scope, and the header it suggests fails by the c-headers.md gap. Porting such C code means keeping its structs in C.
  That is a missing feature, not a wrong result, and it is the case to weigh in question 1.
- **The minimal-design preference** favours shape B over A by a factor of three to five in lines, and shape C over
  both.

The refutation holds against shape A. Shape B is sound and cheap enough, but it is justified only by the
generator-macro use.

## 7. Overlaps with the other ideas

- **Idea 1 (one C oracle).** Shape B is one more question to the oracle ("read this context with these stand-ins").
  With a unified oracle, read 2 and the questions would share the stand-in writer, which today is split between
  `standing_declaration` and the questions' tag definitions.
- **Idea 3 (session state and per-module caches).** Shape A's per-cycle order is the natural unit for per-module
  caching. That is the only strong argument for A that is not about the gaps, and it belongs to idea 3's analysis.
- **Idea 4 (a lowered C tree).** With a lowered tree, read 2's prefix would be the tree's declarations up to the own
  lines, as the C compiler sees them, rather than stand-ins. The generated-c.md gap about copies and instances claiming
  names only at printing is idea 4's, not this one's.

## 8. Questions for the user

1. Should Cove support C file-scope generator macros (khash, `RB_GENERATE`, `G_DEFINE_TYPE`) whose arguments are Cove
   structs and functions? If yes, shape B plus the own-line printing of the call (about 300 to 550 lines in all) is the
   way. If no, the gaps stay and the error messages could say why (question 3).
2. Independently of question 1: should the deferred step 1 of section 5, Cove functions and variables in the questions'
   stand-ins (about 15 lines), be done? It closes a "cannot tell" without any reordering.
3. Should the unrecorded gap (a C header that includes a generated Cove header) get a gap line in c-headers.md and a
   specific error, saying that a generated header cannot be read before Cove prints it and to define the shared type in
   C, instead of libclang's `file not found`? And should a leftover generated header in the C directory be refused
   rather than read stale?
4. Should the libclang error for an own header that spells a Cove C name say that Cove's declarations are not in front
   of the header when libclang reads it, rather than only quoting libclang? This is a few lines and is exact with the
   trigger of section 4.
5. Is shape A (a per-cycle pipeline) wanted for reasons beyond these gaps, such as idea 3's caching? If not, this
   report recommends against it.
