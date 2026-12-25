# The readers of a checked program, and the driver

Measured with `build/release/cove` on a copy of std's tests. All line counts for changes are estimates. Paths are under `/home/jika/cpp/covelang/`.

| Run | Time |
|---|---|
| `check --tests` | 1.36–1.49 s |
| `check --tests --index` | 2.96–3.00 s |
| `query def/refs/callers printf`, `impls Ord` | 4.0–4.5 s |
| hello world with `std::io`: check / index | 0.11 / 0.17 s |

## 1. One loop is almost half of `check --index`

**Today.** The end of `write_index` (src/sema/index.cpp:2763–2781) writes the `cdoc` lines. For each documented C name it visits every entry of every C context and does up to three hash lookups there (`find_c_doc_entry`, src/sema/collect.cpp:677).

**Where the 1.5 s goes.** In a profile of 2,470 samples, `write_index` is 61% of the run:

| Part | Share of the run |
|---|---|
| `find_c_doc_entry` in this loop | 45.9% |
| the loop's set inserts and places | about 2.5% |
| `Indexer::module` | 5.6% |
| `Indexer::members` | 4.9% |
| freeing the indexer | 0.7% |

So the loop is about 1.4–1.5 s, and the rest of the index about 0.4 s.

**History.** 3956422a (2026-12-15) added the loop for a few documented names. std::libc's docs have since grown it to 3,127 keys.

**Shape.** Turn the loop round: visit each entry's own names once and look each up in `program.documented_c`. The output is the same set. Alternatively, write the line where a C declaration becomes a target: all 3,020 distinct `cdoc` places already have a `cdecl` line. That is tidier, but one place may hold two keys (`len` and `struct other.len`, tests/project/test_index.sh:2927–3028), so the inverted loop is safer.

**Lines.** About −10 / +20.

**Speed.** `check --index` on std from about 3.0 to about 1.5 s (argued from the profile, not built). `cove query` runs that check, so about 4.2 to 2.7 s. The editor's check after each pause gains the same.

**Gaps.** Reduces agent-queries.md "A query takes about its longer check's time plus the answer, 0.6 to 0.7 s at 37,000 lines". That number, and CLAUDE.md's "about 0.2 s" for a query of std, are out of date.

**Risk.** Low. The inverted loop must visit names, tags and members, with a tag's kind in the key.

**CONFIRMED** (cause and share measured; the gain is argued).

## 2. An expression has no recorded end, so extract rebuilds it

**Today.** `Expr` (src/parse/ast.h:842) stores one `Loc`, the operator's for a binary expression, and no extent. So extract.cpp rebuilds it: `operands` and `span` (88, 114) take the smallest and largest place among children, `find_selected` (145) searches by those, and `last_operand` (168) lexes the source again from the body's `{`, although `Module::tokens` has the tokens. Other places do without: the array-length error says "this operand" because it cannot quote.

**Shape.** The parser records `first` and `end` offsets for each `Expr`. There are 30 `make<Expr>` sites, 29 in parse_expr.cpp and one made by the checker (check_expr.cpp:2231). Setting them where each parse function returns covers most. "Is this selection a whole expression" becomes a comparison of offsets.

**Lines.** About −70 / +35.

**Speed.** Neutral: 8 bytes per expression, one store.

**Gaps closed.**
- editor-refactoring.md: "Extract variable: a whole expression `last_operand` cannot match to the selection is refused (`sizeof(T)`, `alignof(T)`, a string literal of several pieces, a name with type arguments and no call, …". The part on an expression in a type or designator is separate and stays.
- supported-c.md: "The error for an operand of an array length that is neither a name nor a call quotes no text".

**Case against.** "no end place recorded in the parser" is in editor-refactoring.md's *Plan choices*, so it is open, but it was deliberate. Parentheses need a rule: whether `(a + b)`'s extent includes them.

**CONFIRMED** for the code and gaps; the edit was not tried.

## 3. The driver passes a command as nine parameters, and its settings as loose fields

**Today.**
- `generate_c` (src/main.cpp:718) takes nine parameters. `check_only`, `index`, `extract`, `names` and `format` together say one thing: which command this is. It has four callers (about 862, 960, 985, 1093).
- Which flags exclude each other is checked separately, in `check_mode_options` (about 485–540), and `opts.command` is compared in 27 places.
- Results come back through `Program` fields (`indexed`, `formatted`), and `index_entry_only` goes in the same way (1202).
- Five settings are copied by hand into a second `Program` in two places: main.cpp:1030–1034 and src/sema/module_names.cpp:445–449. A sixth setting must be added to both, and nothing reports a miss.
- `keep_cpu_copies` is the same expression at 981 and 1084.

**Shape.**
- `struct BuildSettings { target_triple, target_arch, target_problem, strict_c_visibility, project_build }`, one member of `Program`, copied whole.
- One `Request` value: `Build`, `Check`, `Index{out, entry_only}`, `Extract{text}`, `Names{file}` or `Format{…}`. The command line is turned into it once; `generate_c` takes it and returns its outcome.

**Lines.** About −70 / +50.

**Speed.** None. **Gaps.** None.

**Case against.** Mostly clarity. `BuildSettings` alone is about 15 lines and removes the real hazard; do it first.

**CONFIRMED** (no missed setting found today).

## 4. Many hand-written walks each list an expression's children

**Today.** No walker is shared. research/lowered-c-tree.md already says so and names a bug from it: 80a16832, where `TypeOrder::collect_expr_deps` missed children.

| Walk | Where | Generics, macros, defer |
|---|---|---|
| Resolver | resolve.cpp:1650, 1941 | generic body once |
| Checker | check_expr.cpp, check.cpp:495 | body once, copies from recorded uses; records `Stmt::defers` |
| Printer | c_printer.cpp, c_statements.cpp | per copy, substituted; prints defers again |
| `collect_expr_deps` and its type/init/tag parts | emit_c.cpp:365–595 | per copy, substituted |
| Extract: `span`, `find_selected`, `for_addresses`, `evaluation`, `for_parts`, `find_use`, `OwnNames` | extract.cpp, over `operands` (88) | body once; `defer` special |
| Index: `effect_of`, `initializer_effect` | index.cpp:2228, 2309 | macros by libclang's answers |
| Predicates: `holds_undeclared`, `runtime_operand`, `length_operand`, `constant_value`, `written_constant` | check_expr.cpp:994, 1803; check_constant.cpp:370, 477, 1015 | — |
| Case collection | fixes.cpp:487 | — |

The rest of index.cpp, unused_imports.cpp and fixes.cpp scan the arenas (`ast.all<Expr>()`) and walk nothing.

One shared *traversal* would not serve: resolver, checker and printer need order and context per kind. A shared *list of children* would.

**Shape.** Move extract's `operands` beside `comma_operands` in ast.h, as `for_children(const Expr &, f)`, covering `args`, `init` items, `_Generic` arms and types. Use it for the default case in `collect_expr_deps`, `effect_of`, `holds_undeclared` and extract. A new child field is then added once.

Two rules are written twice and can go at the same time:
- What evaluating an expression may do: index.cpp:2228–2300 and extract.cpp:1095–1150, both over `macro_answer->effects`, `CName::effects` and `hides_effect`.
- `is_macro_call`: index.cpp (about 1760) means a function-like C macro; extract.cpp:75 means any macro, or an undeclared name. Same name, different answers.

**Lines.** About −90 / +45.

**Speed.** Neutral if `for_children` is a template; `operands` returns a vector today.

**Case against.** I found no input where today's copies disagree. `holds_undeclared` skips initializers; whether on purpose is unchecked.

**CONFIRMED** for the duplication, **SUSPECTED** for any present bug.

## 5. Go to Implementation misses impls on a vector typedef

**Today.** `cove query` and the extension answer the same question by different rules. The input:

```cove
typedef float<3> Vec3;

impl Vec3 {
    float total() const {
        return self.x + self.y + self.z;
    }
}
```

- `cove query impls Vec3` answers `source/main.cove:3:6: impl Vec3`; it uses the `alias` lines.
- navigation.js `implementation` (122) uses only the impl line's type. That is empty here, because `impl_type_place` (index.cpp, about 1400) gives `NO_TARGET` for anything but a tag. Driven through a stub of the vscode module, it returned the typedef itself, 1:18, not the impl. For a typedef of a struct it returned the impl.

**Shape.** Write the typedef the impl names as the impl line's type when the type has no tag. Both readers then use one field.

**Lines.** About +5 in src, and a few fewer in query.cpp.

**Gaps.** Narrows editor-index.md "Editor index: the type of an impl on a built-in type or a pointer to one has no target".

**Case against.** docs/editors/checking-and-navigation.md:120 promises only "a struct, union or enum, or a typedef of one", so this is a missing feature rather than a broken promise. Two typedefs of the same vector would still be separate places.

**CONFIRMED** by running both.

## 6. Attribute words are found by scanning tokens again, twice

**Today.** The parser reads each attribute (`parse_attribute`, src/parse/parser.cpp:1112) and marks token roles for the formatter (`Module::token_marks`). The index then finds attribute lists with its own state machine over the tokens (`words`, index.cpp:594), and unused imports scans again (`attribute_words`, unused_imports.cpp:462).

**Shape.** Add two roles to the marks, for an attribute's name (which `words` needs) and its arguments (which `attribute_words` needs). Both scanners become a filter on the role.

**Lines.** About −60 / +10. **Speed.** Not noticeable.

**Case against.** My probes of `[[…]]` against `x[i[1]]` found no wrong answer, so the gain is one rule instead of three.

**CONFIRMED** for the duplication.

## 7. Facts kept as text and parsed back inside the compiler

- `Program::enumerator_values` (src/program.h:454) holds pieces of index lines: the checker writes `"3\t"` or `"-\t<reason>"` (check_constant.cpp:918–925), index.cpp:1520 prints them, and fixes.cpp:496 and 536 test `starts_with("-\t")`. Use a struct with the value and the reason.
- fixes.cpp: `added_binding` (about 36) parses the import text the same file wrote, and `reach_module` (about 775) recognises an import it added by its text. Keep a small record of module and binding beside the edit.
- fixes.cpp: `offer_function` (about 935) searches all expressions for the call by name offset, and `FunctionWriter::result` (about 408–445) all statements and expressions for its parent, because callers pass only the name. The resolver had the call in hand.

Otherwise fixes come from the diagnostic's own knowledge. All of this runs only when there is an error.

**Lines.** About −50 / +30. **Speed.** None. **Risk.** Low.

**CONFIRMED.**

## 8. The index is mostly repeated paths and library facts

**Today.** For std's tests it is 29.7 MB in 304,553 lines. Paths are 18.6 MB (63%).

| Kind | MB | Lines | Note |
|---|---|---|---|
| use | 9.4 | 74,644 | 15,073 distinct targets |
| cprivate | 4.7 | 29,277 | 9,407 distinct; 99% from library modules; read only by completion.js |
| span | 1.8 | 25,264 | |
| type | 1.5 | 13,342 | |
| word | 1.3 | 21,793 | |
| decl, export, item | 1.1 each | 9,478 / 8,701 / 17,247 | |

The rest are under 0.8 MB each. The hello world's index is 3.7 MB, of which 2.1 KB is the user's file. The extension parses it synchronously in the extension host (Node with a stub): 0.62–0.72 s and 526 MB of heap for std's tests, 0.09–0.11 s and 92 MB for the hello world.

**Shape.** A `file <n> <path>` line and numbers elsewhere removes over half the bytes. `cprivate` written once per set of headers, with the modules that use it, removes about two thirds of its lines.

**Lines.** About +25 in src and +15 in each reader.

**Speed.** Less text to write and split; how much of the 0.7 s it saves was not measured.

**Case against.** Three readers (index.js, query.cpp, gen_api.py) and many tests match whole lines, so the churn is large, and a person can no longer read a line alone. `cprivate` alone is the cheaper step. Do this after finding 1, and only if the parse is felt.

**CONFIRMED** for sizes and parse time, **SUSPECTED** for the gain.

## 9. imports.js words the unused-import warnings again

imports.js:102–104 spells the messages of `unused_import_message` (unused_imports.cpp:664), and its `insertion` repeats fixes.cpp's `list_edit`. The compiler could put the message in the index line. The insertion must stay in JS, as it works on unsaved text between checks. A few lines; clarity only. **CONFIRMED.**

## Looked at and fine

- **`cove query` reading the index back as text.** 4.4% of a query. 94% is the check.
- **Two builds checked by a query.** They run in parallel, and one is checked when there is no `main.cove`. Uses in tests need the second.
- **Index lines nobody reads.** None. `cdocentry` is read by gen_api.py and `spelling` by query.cpp; the extension reads the rest.
- **The index walking the tree.** It scans arenas and uses what resolver and checker recorded.
- **Unused imports.** 0.4% of a check, from the resolver's records.
- **Navigation rules in both query.cpp and navigation.js.** They follow from the decision against a language server. Apart from finding 5 the rules I compared agree.
- **Diagnostics computed in the extension.** Only finding 9's rewording.
- **`guarded`/`macro_at` in a plain check** (about 7% of an index run). The text is discarded, but the printing settles macro names. The front-end, C-side and backend reports cover it.

## Not covered

- src/project/, src/support/ apart from diag.cpp, and src/format/ were not read closely; nor were most of completion, refactor, rename and signature in the extension.
- Whether watch mode repeats work between rounds.
- Memory use of the compiler's own index writing.
