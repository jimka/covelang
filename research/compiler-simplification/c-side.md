# The C side: headers, macros, questions

Measured on a copy of `tests/std` with `cove check --tests`, release build, private `XDG_CACHE_HOME`. The machine was shared, so seconds are rough. Profile: 1,540 SIGPROF samples over three warm runs (header cache and answers filled). Percentages below are shares of that warm check, which takes about 1.5 s; the savings have not been tried. Question counts come from a gdb trace of libclang's parse entry points on a cold run.

## 1. A macro call's value question leaves out the locals its expansion names: silent wrong method (bug, a few lines)

**Today.** Three functions describe a macro use to libclang.
- `expansion_type` (check_macros.cpp:280, object-like macros) and `initializer_answer` (:369) call `declare_expansion_locals`.
- `constant_answer` (check_constant.cpp:541) passes `question.locals`, which its writer fills.
- `macro_call_type` (check_macros.cpp:221, function-like calls) does neither: it calls `value_snippet(text, "", parameters)`, and its statement question has no locals either.

Resolution has already recorded the locals on the callee (`NamePath::expansion_locals`, resolve.cpp:1799), so the information is there and unused.

**Run.** `m.h` has `extern long n;` and `#define PICK(i) ((i) ? n : n)`. In a function with `int n = 3;`, and `show` implemented for `int` and `long`, `PICK(1).show();` compiles without a message and prints `long`. The generated C is `main__long__show((long[1]){ PICK(1) })`; in C the call is an `int`. With `#define FIELD(i) (cur[i])` and a local `Pair *cur`, `FIELD(0).sum()` warns that Cove cannot tell the type and prints `.sum` as written. The object-like `#define PLAIN cur` gave no warning for `PLAIN.sum()`.

**Shape.** Call `declare_expansion_locals(call->lhs->name, question)` in `macro_call_type` and put `question.locals` in both its value and statement text. Better, give `MacroQuestion` one function that writes the frame (head, parameter list, locals) around a list of probes, used by all of these. The frame is written by hand in `value_snippet`, `ask_statement`, `initializer_answer`, `constant_answer` and `macro_member`; `initializer_answer` writes `(void)` where `macro_call_type` writes `question_parameters()`.

**Size (estimate).** 3 to 5 lines for the fix; about -10 net with the shared frame.
**Speed.** None expected: the same number of questions, with longer text only where a local is named.
**Closes** macro-calls.md, "A value question about a function-like macro's call does not declare the locals its expansion names…". That entry says the type may be "a header's name's where a local hides it"; it does not say the result is wrong code.
**Risk.** A local with no stand-in (block-scope enumerator, type-parameter type) now blocks the question, with Cove's reason in place of libclang's.
**Confidence.** CONFIRMED (bug run, code read). The fix is not tried.

## 2. C names are deep-copied per module and macros are found by walking every header line (about a third of a warm check)

**Today.**
- `macro_at` (c_headers.cpp:4910) looks a name up in `names[i]` and `hidden[i]` of every header line, though its own comment says the macro is "the same in each". It takes **13.4%**; 10.5% is from `guarded` in the backend (emit_c.cpp:727), which asks per written name and per reader.
- `guarded` also calls `header_readers` for each header piece, and that walks the module graph again for every module (`includes_types_of`, module_graph.cpp:644): **4.6%**, for an answer that depends only on the module.
- `read_exports` (c_headers.cpp:3183) builds `CDeclarations file`, a full copy of the predefined macros and of every entry of the C file, for each module. `drop_unlisted` uses it only to find the few `__` names an import line lists, then erases the rest.
- `c_own`, `c_exported` and `c_visible` hold `CName` by value, a struct with three strings, three vectors and more. `merge` is **9.7%** (7.2% in `read_exports`, 2.5% for `c_visible`), plus frees and rehashing.
- `CReader::read` builds the program-wide string sets `c_macros` and `c_identifiers` each run: about **3.8%**. `c_identifiers` has one reader, a prefilter (check_c_names.cpp:80).
- Resident memory grows from 121 to 429 MB across `CReader::read`, of a 580 MB peak. That covers the contexts and the copies; I did not separate them.

**History.** The `file` copy dates from 2026-11-14, when `__` lists came; the per-line walk came with per-module C files and macro-definitions, each right at the size of its day.

**Shape.**
- `Context` gets one index, name to `const CName *`, of the macros in effect, built when the context is parsed or loaded. `macro_at` becomes that lookup, then the predefined macros.
- `drop_unlisted` looks up each listed name in the predefined macros and then the entries, in the order the merge has now. No `file` copy.
- `c_own`, `c_exported` and `c_visible` map names to `const CName *` into `Program::c_contexts`, a `std::map` whose contexts stay put.
- `header_readers` is computed once per module.
- Optional, SUSPECTED: with a "macros first" lookup in `CDeclarations`, `c_visible_hidden`, `c_exported_hidden` and `drop_macros` could go. `declaration_in` and collect.cpp:886 already look in both halves. `c_declared`, `c_typedef_name` and index.cpp:1386 read the typedef map alone and would need the rule.

**Size (estimate).** -60, +60. The gain is speed and memory, not lines.
**Speed.** Up to about 30% of a warm check, argued from the profile. Building the index costs at most one insert per macro entry (187,595 over the 98 sections).
**Risk.** Pointers need contexts that do not change after `parse`; `give_alone_names` writes only during it. Code that takes `c_own` entries by value needs a look.
**Case against.** One mechanical change touching about 12 files, with no gap closed.
**Confidence.** CONFIRMED for the costs and code; the saving is not measured.

## 3. `c_probe.cpp` is what is left of asking a separate compiler

It was written to launch the configured compiler, in batches, with its own cache. Since clang-only (6b16fb56, 2026-12-04) every question goes to libclang, and `CReader::ask` remembers and caches each answer. The batching, the callback and the second cache stayed.

### 3a. The `#if` question has a cache and a parse of its own, and gives a stale answer

**Today.** `decide_conditionals` (c_probe.cpp:233) builds the headers' text itself (`kept_probe`), parses it through `HeaderReader::kept_lines` without a preamble, and keeps answers in `cove-c-kept.cache` with its own format, key and validation (`command_key`, `read_cache`, `write_cache`, `c_digest`, `read_kept`, `write_kept`, c_probe.cpp:30-203). One missing answer asks every module again (:252).

**Run.**
- Changing one `#if` line in a copy of std parsed the headers again for all 19 modules that have conditionals: 2.2 s against 1.3 to 1.7 s warm.
- `#if __has_include("late.h")`, then creating `late.h` in a `-I` directory: `cove check` still skips the block. Deleting the cache file gives the right answer, an error in the block.

**Why it can change.** It runs before the headers are read "so that every later stage, the headers' reading included, sees the lines the build compiles". Since supported-c (2026-12-03) a module's own lines are no part of the C file libclang reads: `headers_source` and `context` use only import lines. The order has no reason left that I could find.

**Shape.** After `reader.read()`, ask an ordinary question whose text is the directives, each followed by a marker declaration `extern int __cove_kept_<i>;`. The markers that exist are the kept lines, so no skipped ranges and no line arithmetic. Errors map back by question line, so moving a line keeps the answer, as `c_digest` does now. A module whose own `#if` uses `__has_include` or `__has_embed` is asked with the existing `keep = false`.

**Closes** preprocessor.md, "Like the header cache, the conditionals cache does not notice a header that would now be found where none was before."
**Risk.** `MacroAnswer` holds one problem without a place; it needs the line, and a list to keep reporting several `#error`s. `check_unloaded_files` (main.cpp:1016) decides conditionals without reading headers and would have to read them, which costs more when cold. Three test scripts name the cache file.

### 3b. Unknown names: a batch passed through three `Program` fields

**Today.** main.cpp:781-786 collects names (`unknown_names`), asks them (`probe_c_names`) and stores `c_name_answers`, `c_names_problem` and `c_library_headers`. The checker finds an answer by searching the module's findings by pointer, then a map by string (check_expr.cpp:973); names.cpp and index.cpp:566 search again. `c_names_problem` can only ever be `UNPARSED_FLAGS`. `report_unknown` already asks `name_question` directly for the header note.

**Shape.** One function, `name_answer(program, module, name)`, over `CReader::name_question`, called where the answer is needed. `unknown_names`, `probe_c_names` and the three fields go.

**Speed.** On the cold run the batch is a phase of its own: 57 questions, 31 of which built libclang's unit and preamble again, of 116 such builds. Asked during resolution, next to the role questions of the same module, many could share a unit. Argued, not measured.

### 3c. The enum question goes through a callback

`EnumQuestion`, `EnumAnswer`, `EnumTypeAnswers`, `Checker::_answers` and the parameter of `check_types` carry a question from the checker through main.cpp:789 to `enum_underlying`, which calls `program.c_reader->ask`, as the checker does itself elsewhere. Move the text into `decide_enum`. It needs `attributes_text` (c_printer.cpp:1021), a pure function of `Attributes`, moved out of the backend.

### 3d. Checks for a missing reader

Eleven tests of `c_reader` against null in `src/sema` guard a case I found no way to reach: `generate_c` sets the reader before any stage and clears it at the end (main.cpp:724), and is the only caller of `resolve_names` and `check_types`. A reference would remove the fallbacks.

**All of 3 (estimate).** -400, +130 lines; `c_probe.{cpp,h}` goes, and with it `src/sema`'s include of it.
**Case against.** It moves working code, and 3a changes the order of a stage. 3b to 3d are independent of 3a and low risk.
**Confidence.** CONFIRMED for the code, the stale answer and the re-asking; the new order in 3a is SUSPECTED sound (read, not tried).

## 4. Cache files are read through a string stream

`read_file` (source.cpp:114) copies `ifstream` to `ostringstream` to `string`. It is 6.6% of the warm check, 5.6% from header cache sections (82 MB for these tests). Sizing the string and reading into it once removes most of that. About 5 lines. CONFIRMED cost, saving argued.

## How often one call is described to libclang

| Asker | Question | Text of the arguments | Asked |
|---|---|---|---|
| parser | type or statement (`macro_call`) | as written | where a type or statement may start; not for a parenthesized macro |
| parser | declares at file scope | as written | only for an error |
| parser | roles | one marker per argument | per macro and argument shape |
| checker | value or statement | a stand-in of each type | per call; up to two more if it has no value |
| checker | initializer, constant | stand-ins; constants by value | only in those contexts |
| printer | expansion (`macro_uses`) | as printed | only if an argument names a function-like macro |

A plain `assert(x)` is two questions. On the cold run: 87 role, 84 value, 57 name, 22 statement, 15 type or statement, 12 enum, 4 constant, none from the printer; 288 in all, 180 distinct texts, repeated because each C file has its own answers.

**One question cannot answer all without a loss.** The arguments differ because the askers know different things, and types are not known when the parser asks. Merging also costs sharing: roles are asked once per shape, and a value question once per argument types, while a constant question holds the values, so `F(1)` and `F(2)` would be two. The frame around the probes can be shared (finding 1); the argument writers should stay two.

## Looked at and fine

- **`settle_expansion` in the printer**, with its `const_cast` (c_printer.cpp:790). It is a stage doing another's work, but the question needs the call as C will read it, and asking the preprocessor rather than modelling it is the user's decision of 2026-12-23 (checked-names.md). The checker's stand-ins would hide the names asked about.
- **`MacroAnswer` as one struct for every kind of question.** Fields mean something only for some questions, but one encoder, decoder and cache serve all. Splitting it adds code.
- **Question text and its reader in different files**, joined by `__cove_…` names. Real coupling, no disagreement found.
- **`c_own`, `c_exported`, `c_visible`, `c_listed`** as concepts: four different spec rules (2.2, 2.4, 2.5, `warn_c_names`). Only their representation is a problem.
- **`c_macros`**: `undefined_macros` and the mock check need the program-wide set.
- **Storing each name once per C file** instead of per header line: 365,386 entries against 308,295 distinct, 16%. Not worth a new model.
- **One libclang unit per C file** to avoid rebuilding: rejected in c-headers.md for 170 MB; still holds.
- **Other gcc leftovers**: a search of `src` for gcc finds only comments, error texts about GNU forms and documentation links.

## Not covered

The include graph, reliance and alone reading (`read_reliance`, `read_alone`, `include_graph`) beyond their callers; `tag_of` and the tag model; the text of the role probes; `written_constant` past line 1110. I did not check the c-name-docs and c-standard-library gaps against code; they concern documentation text.
