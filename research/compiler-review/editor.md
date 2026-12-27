# Area `editor`: index, queries, extract, fixes, extension

Measured with `build/release/cove`, a warm C header cache, CPU time (`/usr/bin/time`, node's `cpuUsage`), under the exclusive lock. `perf` does not run on this kernel through the plain command, so there are no instruction counts and no function-level profile of the C++ side. Line counts of proposals are estimates.

| Measurement | Program of std's tests (`tests/std` copy, `--tests`) | `hello` importing `std::io` |
|---|---|---|
| `cove check` | 0.50 s, 240 MB peak | 0.05 s, 99 MB |
| `cove check --index` | 0.88 s, 293 MB peak | 0.08 s, 107 MB |
| Index text | 34.9 MB, 304,564 lines | 4.58 MB |
| `parseIndex` in node | 1.02-1.06 s, 71 MB of heap kept | 0.18 s, 9.3 MB |
| `cove query def Slice` | 1.3 s, 351 MB peak | not measured |

Of the 34.9 MB, 23.8 MB (68 %) is file paths: 452,527 occurrences of 466 distinct paths. Largest kinds: `use` 11.4 MB, `cprivate` 5.5, `span` 2.0, `type` 1.7, `word` 1.7, `decl` 1.3, `export` 1.3, `item` 1.1.

## Findings, by value

### 1. The whole program's index is sent and parsed again after every pause in typing, though only the edited file's part changes

- Places: `write_index` (`src/sema/index.cpp:2746`), the global sort in `Indexer::members` (`:201-206`), `parseIndex` (`editors/vscode/index.js:552-736`), the check after a change (`editors/vscode/check.js:87-105`).
- Cost, measured: I edited `hello.cove` (a comment, a variable, a call) and compared the two indexes, grouped by the file each line is about. Of 191 groups **one** changed, `hello.cove`'s own: 2.4 KB of 4.58 MB. The extension spends 0.18 s parsing it, against 0.08 s for the check itself. For std's tests it spends about 1 s, on the extension host's one thread, so other extension requests wait.
- Proposal: write the index as sections, one per file, `file<TAB>path<TAB>hash`, followed by the lines about that file without its path; program-wide lines (`limits`, `keyword`, `worddoc`, `member`) form sections of their own. The extension keeps its parsed section while the hash is unchanged. It must first hold its maps per file instead of about 45 global maps keyed by `file\nline\ncolumn` strings. A second step, only if the pipe matters: the extension passes the hashes it holds, and cove prints only the header of an unchanged section.
- Caveat: a parsed section would hold UTF-16 columns of another file's lines. Convert a target's column when it is used, not when it is parsed; that is also less work.
- Size and risk: `src/` about +60/-40, `index.js` about +120/-150. Medium risk (every reader of the maps), medium effort.
- Effect: parsing after an edit becomes proportional to what changed (estimate: a few ms for `hello`).
- Decisions: the format and line kinds are plan choices (`editor-index.md`). The user's "no language server, features from `cove check --index`" stays. Confidence: verified for the cost and the share that changes, which is one kind of edit in one program; likely for the gain.

### 2. The index spells a path in every place

- Places: `target_of` and every `_sorted.push_back` in `index.cpp`; the parsers in `index.js`, `src/sema/query.cpp:46` and `tools/docs/gen_api.py`.
- Cost, measured by rewriting the real index: with a file table and a number per path it is **12.0 MB instead of 34.9 MB**; also without `cprivate`, 10.6 MB.
- In cove, each fact becomes a heap `std::string`; about 208,000 of them are sorted and made unique in `_sorted`. The sort itself is small (23 ms in a separate test on data already grouped, so a lower bound). Writing the index costs 0.38 s and 53 MB in all; I could not divide that further.
- Proposal: a `file` line gives each path a number, and a place is number, line and column. Inside cove, keep records as small structs (kind, file number, line, column, target, and a string only where there is text), sort those, and format once while writing. `_docs` (`:2656`) and `_own_typedefs` (`:2646`) then use an integer place as key instead of a string.
- Done together with finding 1, the three parsers change once.
- Size and risk: `src/` about +90/-120; low risk, medium effort. Effect: a third to a half of the 0.38 s and most of the 53 MB (guess). Confidence: verified for size, guess for time and memory.

### 3. About 50 line kinds, where many are one field of a declaration or a use

- Places: `FIELDS` in `index.js:27` and `query.cpp:46`; the writers in `index.cpp`.
- Facts of a declaration, each on a line of its own that repeats its place: `span`, `type`, `doc`, `number`, `cdecl`, `callable`, `exported`, `untyped`. Together about 5.4 MB, 16 %. Facts of a use: `qualifier`, `macrocall`, `designates`.
- The C ones are built again at every use of the C name (`c_target`) and removed only by the final `unique`.
- Proposal: one record per declaration with optional fields for these, written once, for a C declaration when it is first named; the use's three as fields of the `use` record. That removes about ten kinds and as many maps, and the reader's joins by place. Leave separate what is a relation or a list: `impl`, `alias`, `implements`, `list`/`item`, `call`, `member`, `scope`, `export`, `import`.
- `cdocentry` is read by `gen_api.py` alone and `spelling` by `cove query` alone; each has its reader.
- Size and risk: `src/` about +40/-110, JS about -80; medium risk (tests compare lines), medium effort. Do it in the same format change as 1 and 2. Confidence: verified for kinds and bytes, likely for lines.

### 4. `parseIndex` converts every column through a new Buffer

- Place: `index.js:556`, `unitsOf`.
- Cost, measured: with a test for an ASCII line in front (that one line changed in a copy), std's tests parse in 0.84 s instead of 1.06 s (-21 %) and `hello` in 0.13 s instead of 0.18 s (-28 %).
- Proposal: that one line, before the larger change. No `src/` lines, very low risk, small. Confidence: verified (one run of each pair).

### 5. Four models of an edit

- The compiler's `Edit` (`src/support/diag.h:73`: place, length and text), complete: quick fixes and `rewrite` lines (2026-12-24), applied by `fixes.js`.
- Extract and inline (2026-11-29, 2026-12-25): cove answers with offsets in ad-hoc line forms, and `extract.js` writes the code itself: the declaration, the helper's head, `return`, indentation, `(*x)`. Cove code is thus composed in two languages.
- `refactor.js`: `{file, line, start, endLine, end, text}` in UTF-16, for rename, Change Signature and module moves (2026-11-29).
- `imports.js` and `qualify.js`: `{from, to, text}` places. `insertion` says it does "as cove's fixes do", so the rule of `list_edit` in `fixes.cpp` exists twice; `findingsIn` repeats all three messages of `unused_import_message` (`unused_imports.cpp:602`).
- The apply step exists three times: `extract.js` `apply`, `signature.js` `problemOf` with `refuseTyped`, `qualify.js` `requalify`, each "check the text, find the first new error, compare versions, apply".
- Proposal, in three independent parts:
  1. `--extract` answers with complete `Edit`s in the form fixes use, plus the offset where the rename box opens; the extension sends the tab size.
  2. An unused import is a finding with a fix, so `removal`, `wholeRemoval` and the messages leave the unused-import path in JS (`qualify.js` also uses `removal` and `insertion`, and needs its own answer from cove or keeps them). "Remove all" is the union of the edits.
  3. One JS function `applyChecked(targets, edits, options)` used by every action, on one edit type.
- Size and risk: `src/` about +90/-30, JS about +50/-230. Medium risk for extract, low for the rest; medium effort. No speed effect.
- Decisions: none of the user's; the query's answer form is a plan choice. Confidence: verified for the duplication, likely for the lines.

### 6. Change Signature and completion read parameter lists from text (causes bugs 1 and 2)

- Places: `signature.js` `listAt`, `paramName`, `blanked`, `hasDefault`, `NAMES`, `SKIPPED`; `completion.js` `item` (`<([^>]*)>`, `\(([^)]*)\)`).
- The plan chose the text scan; the `list` and `item` lines have since replaced it for the source, but not for the input box. Such a text cannot be split at commas without knowing which `<` opens type arguments.
- Proposal: let cove read the box. A new query kind parses the list with the parser's own parameter rule and answers with the edits of finding 5; the box then does a light bracket check while typing and the full one on Enter. For completion, write the type parameters' names and whether a function takes arguments in the `export` and `member` lines, as the compiler knows both.
- Cheap alternative: `listAt` also counts `<…>` in the declaration part of an item, and completion matches nested `<>`. That should fix both bugs in about 15 lines, but keeps the second parser.
- Size and risk: `src/` about +120, JS about -250; medium risk, medium to large effort. It could also lift the known gap that a function with default arguments is refused. Confidence: verified for the bugs, guess for the size.

### 7. What an expression does is worked out in two places by two rules

- `index.cpp:2215-2282` (`effect_of`, `macro_effect`) and `extract.cpp:1022-1078` (`name_evaluation`, `evaluation`); `is_macro_call` also exists twice with different conditions (`index.cpp:1756`, `extract.cpp:49`).
- By the comment at `extract.cpp:1056`, libclang's answer (`has_effects`, `c_headers.cpp:1983`) misses `va_arg` and the atomics. Instead of being put right where it is recorded, both readers correct it with `hides_effect` (`c_headers.cpp:5555`, added 2026-12-25), and `evaluation` counts every macro call as acting.
- Proposal: apply `hides_effect` once, where `CName::effects` and `MacroAnswer::effects` are set, so that the recorded fact is right; one `is_macro_call`; one function for "acts", which `evaluation` calls and refines with what may change in between.
- Size and risk: `src/` about +25/-60; low to medium risk, small. It could narrow the refusal to inline an initializer that calls a macro without effects. Confidence: verified for the duplication; the lines are an estimate.

### 8. The called function and the parameter of an argument are derived again

- `index.cpp:2080-2151` (`called_function`, `receives_first`, `passed_parameter`) and `fixes.cpp:342` (`parameter_type`), beside the checker, which matched the arguments, and `Expr::argument_position`.
- Proposal: the checker records the called `Decl` and whether the first argument is the receiver in `Expr::called`; both readers use them. `src/` about +15/-40, a pointer per recorded call, low risk, small. Confidence: likely (I did not follow every path of the checker).

### 9. A query's children send lines no query reads

- `cove query` must pass its answer between processes, as its checks run side by side (plan check-speed-ups), so the text is not a detour. But the child sends every kind, and `query.cpp` reads 19.
- Measured: those 19 are 18.7 of 34.9 MB. The query costs 1.3 s against 0.88 s for the check, so about 0.43 s goes to passing, parsing and answering.
- Proposal: `write_index` takes the set of kinds, which the child restricts to `query.cpp`'s table. About +15 `src/` lines, low risk, small. Effect: 0.1-0.2 s per query (guess). It narrows the known gap on a query's time. Confidence: verified for the bytes, guess for the time.
- The rules `query.cpp:27-30` says it shares with the extension (`related`, `incoming`, `outgoing`, `implementation`) are written in both languages, as are `cdocOf` and `declarationOf`. Without a server a hover cannot ask cove cheaply, so I would keep the two and have one test feed both the same index.

### 10. Small ones

- `words()` (`index.cpp:573`) finds attribute names by its own state machine over the tokens, which must end a list "as the parser stops". The parser could mark them, as it does `type_words`. `src/` about +8/-35, small, likely.
- `list()` (`:2184`) scans all comments of the module for each call and parameter list. If they are in source order, a binary search does it, about +3 lines. Found by reading; the gain is not measured.
- `cprivate`: 29,277 lines from 13 modules, of which 9,407 differ apart from the module, used only by completion. After finding 2 it is about 1.4 MB, so I would not do more until then.
- `SPACED_KEYWORDS` (`completion.js:38`) is a keyword list by hand; `WORDS` (`src/lex/words.h`) could carry it in the `keyword` line. Small.

## What the extension repeats from the compiler

| Rule | Where in JS | Verdict |
|---|---|---|
| Parameter lists, names, defaults | `signature.js` | move to cove (6) |
| Code of an extraction, import edits, unused messages | `extract.js`, `imports.js` | move to cove (5) |
| What `m::name` reaches (spec 2.5) | `index.js` `exportsOf`, `reachedFrom` | keep: the index gives the facts, and expanding them per file would grow it |
| The import statement being typed | `completion.js` `listAt`, `IMPORT_*` | keep: no index holds an unfinished statement |
| Module path from file path | `module.js` | keep: needed before the file exists |
| Project and target discovery | `check.js` | keep: needed before cove runs |
| Doc comment layout | `index.js` `docItems` | keep: presentation |
| Query rules | `index.js`, `navigation.js` | keep, one shared test (9) |

## Bugs

1. **Change Signature refuses a function with a parameter whose type has two type arguments.** `listAt` splits at the comma in `Map<int, int>`. Reproduced by calling the extension's `parseParameters` in node with the unchanged box text `const map::Map<int, int> *m, int extra`: the error is `'const map::Map<int' has no name.`, so the box accepts no value that keeps the parameter. The tests' parser cases have no such type, and I found no known gap that says so. I did not run it in VS Code.
2. **Completion drops type parameters after a bound with type arguments.** For `T *pick<T: ops::Key<int>, V>(T *t, V *v)` in a module `kit`, `itemsFrom` inserts `pick<T>(…)` instead of `pick<T, V>(…)`, because the pattern stops at the first `>`. Reproduced in node from the index of a program that cove checks without errors, with the extension's own functions.

## Leave alone

- `Edit`, `offer` and `fix_fields` in the compiler: the model to extend, not replace.
- `unused_imports.cpp`'s findings, `names.cpp`, `reach()`: they read what resolution recorded, or ask the checker's own lookup.
- `cove_mcp.py` (a thin wrapper) and `gen_grammar.py`.
- `lineMapping`, checking proposed text with cove before an edit, and `newErrors`: one simple rule instead of one per clash.
- `examples.js`' use of `--entry`, and the separate processes of a query.
- The index's effect of an argument: I tested `va_arg`, `atomic_fetch_add`, `atomic_load`, `++` on an atomic and `getc`, and all give `effect`.

## Not looked at

- The debugger scripts, `debug.js`, `format.js`, `package_vsix.py` and the grammar's rules; `extension.js` and the second half of `examples.js`.
- How cove's 0.38 s for the index divides, as no profiler ran.
- The extension in a running VS Code; everything in JS ran in node with a stub.
