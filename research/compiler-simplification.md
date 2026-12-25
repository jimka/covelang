# Simplifying the compiler

Date: 2026-12-25. Scope: where features were bolted onto the compiler rather than built into it, what simpler shape
the code could have, what that does to speed, and which known gaps it closes. It covers `src/` at 973a9e41, about
58,000 lines. It does not cover `lib/`, the tools or the tests. No source file was changed.

Five readers each followed one kind of information from where it is first known to where it is used. Their notes, with
file and line for each claim, are in [compiler-simplification/](compiler-simplification/). This report ranks their
findings and records which ones were run again.

## Summary

- **Most features are integrated.** The findings would remove about 2,000 lines and add about 900, a net 2 % of
  `src/` (estimates). The gain is in correctness, speed and having one rule in one place, not in size.
- **Four small changes make checks much faster.** In a prototype, `cove check --index` on std's tests went from 2.51
  to 1.36 s of CPU time, and `cove query` from 3.0 to 1.7 s. The output was byte-identical.
- **Facts answered in two places give wrong results today.** Ten were found and run. In three of them the program
  compiles without a message and does the wrong thing.
- **Five causes explain most of the findings** (section 3):
    1. The checker types a declaration in the context of whoever asks first.
    2. The function that an operator or a bound call reaches is worked out again by each reader.
    3. "What does this C name mean" has no single table and no single lookup.
    4. `c_probe.cpp` still has the shape it needed when the C compiler was a separate program.
    5. Types are lowered twice, once before names are resolved and once after.
- **Some suspicions were wrong.** Printing during `cove check`, the settling of names while printing, and the lack of
  a pass that finds all copies are justified (section 6).

## 1. Speed: four changes, measured

The prototype was a copy of the repository outside it, built with `PROFILE=release`. Each figure is the median of 5 or
7 warm runs.

| Run | Today | Prototype |
| --- | --- | --- |
| `cove check --tests`, std's tests, CPU time | 1.23 s | 0.93 s |
| `cove check --tests --index`, std's tests, CPU time | 2.51 s | 1.36 s |
| `cove query callers printf`, std's tests, wall time | 3.02 s | 1.74 s |
| `cove check`, a hello world, CPU time | 0.086 s | 0.077 s |
| `cove check --index`, a hello world, CPU time | 0.126 s | 0.105 s |

The 27.7 MB index and the query's answer were byte-identical. So were the 1,257 C files that `cove emit` wrote for the
117 programs of `tests/run`, apart from the directory in their paths. The test suite was not run on the prototype.

1. **The index's documentation loop** (`write_index`, `src/sema/index.cpp:2763`). For each of 3,127 documented C names
   it searches each of 2,200 lists of declarations. It took 41 % of the samples. Visiting each list's names once, and
   looking each up among the documented names, gives the same lines.
2. **The macro guards** (`guarded`, `src/backend/emit_c.cpp:727`). They are computed again for every printed piece:
   4,777 times for 198 different answers. The answer depends only on the module and the reader, and `written_names` is
   complete before printing (`close_written_names`, `src/sema/check.cpp:727`). Keep one per pair.
3. **The import graph** (`Program::includes_types_of`, `src/modules/module_graph.cpp:644`). Every call walks the graph
   again. Compute what each component reaches once, when the graph is finished.
4. **The table of a whole C file** (`read_exports`, `src/sema/c_headers.cpp:3183`). Each module copies every
   declaration of its C file, to look up the few names its import lists give. Look those names up directly.

Together they are about 60 lines. The prototype kept 2 and 3 in function-local statics; a real change gives them an
owner, `emit_program` and the module graph.

**What did not help.** Reading cache files without a string stream looked like 9 % in the profile. It saved nothing
beyond the noise, 0.95 to 0.93 s. Peak memory stayed at 566 MB.

## 2. Wrong results today

Each was run with the release compiler. The first three are silent.

| # | What goes wrong | Cause | Fix |
| --- | --- | --- | --- |
| 1 | `#if __has_include("extra.h")` keeps its old answer after the header is added. `cove run` runs the old program until `cove clean`. | The `#if` cache does not record headers that were looked for and missing | Section 3.4; alone, do not keep such an answer |
| 2 | `PICK(1).show()` calls the method for `long` where C has an `int`, with `extern long n;`, `#define PICK(i) ((i) ? n : n)` and a local `int n` | `macro_call_type` (`src/sema/check_macros.cpp:221`) does not declare the locals that the expansion names | 3 to 5 lines |
| 3 | `m::limit + limit` gives 6, not 8, where the header's `limit` is 5 and a local `limit` is 3 | `bind_c_name` (`src/sema/resolve.cpp:741`) prints the bare name, which the local hides | An error, 6 to 10 lines |
| 4 | A file is told it needs `import std::slice;` though it has the line, because another file uses its variable first. The reverse hides the error. Two more programs pass `cove check` and fail in clang. | A declaration is typed in its first user's context | Section 3.1 |
| 5 | `x, n = gen<T>(v)` with a `const` type argument passes `cove check` and fails in clang | `check_destructuring_assignment` misses the rule that `=` applies | One shared helper, about 8 lines |
| 6 | `T *p = &v;` is rejected where a header has both `typedef int T;` and `#define T(x) …` | The parser and the resolver decide what `T` is by different rules | Section 3.3; alone, tell `names_type` whether `(` follows |
| 7 | `Q::make()` is not found after `typedef typeof(P) Q;`, though `q.get()` works | Two lowerings of types | Section 3.5 |
| 8 | In a `[[cpu]]` copy, `a + b` calls the chooser. `ops::Add::add(&a, &b)` goes to the copy directly, as spec 7.18 says a call does. The result is right, but the call cannot be inlined. | Two ways to print a call | Section 3.2 |
| 9 | `[[inline]] V c = a + a;` is an error, while the same call by name is accepted | As 8 | Section 3.2 |
| 10 | A chain of 15 constants that each name the one before three times takes 1.0 s to check, and each further constant takes three times as long | `named_constant` evaluates a `constexpr` object again at each use | Keep the value, about 10 lines |

The readers also ran two that were not run again:

- A bound method on a `volatile` type argument gets clang's warning, where the operator does not (section 3.2).
- Go to Implementation misses an impl on a vector typedef, which `cove query impls` finds. About 5 lines.

## 3. Structural changes

Line counts are estimates. "Bolted on" says how the code came to be so.

### 3.1 Give the checker one context

**Today.** The checker keeps where it is in about ten separate members (`_module`, `_function`, `_statement`,
`_in_header` and more, `src/sema/check_internal.h:745`). `decl_type` and `fields_of` type a declaration when it is
first needed, but do not switch these members to the declaration's own place. The first user's answer is then kept.

**Bolted on.** Each feature added its own member. At least six places save and restore some of them.

**Shape.** One `Context` struct holds them. `enter(context)` replaces it whole, and one function builds the context of
a file-scope declaration. A block-scope declaration keeps the current one.

- Lines: −50, +60. Speed: neutral.
- Closes: wrong result 4. It is also what section 3.6 needs.
- Risk: some errors may move, and constant placement decides one of the members.
- Against: only `typeof` or an inferred type at file scope shows the bug.

### 3.2 Resolve what a call reaches once

**Today.** The checker finds the function that an operator on a struct calls, then drops it. The unused-result
warning, the index, unused imports and the printer each find it again by name. For a generic copy, `copied_by`
(`src/sema/check_copies.cpp:244`) and `bound_callee` (`src/backend/instances.cpp:418`) take the same steps. A call and
an operator choose between a function's printed forms in different places.

**Bolted on.** `[[cpu]]`, `[[inline]]` and hiding impls were added to calls, and not to operators.

**Shape.** `Expr::method` is set for operators too. One function resolves a use in a copy, for checker and printer.
One printer function picks the form to call.

- Lines: −110, +65. Speed: neutral.
- Closes: wrong results 8 and 9, the `volatile` warning for const methods, and three gap entries (section 4).
- Risk: code that reads `method` as "this is a call" must be found first, such as `src/backend/emit_c.cpp:512`.
- Against: the two resolvers for copies agree today.

### 3.3 One table and one lookup for C names

**Today.** Each module copies the C names it sees into up to five tables of 320-byte records. `macro_at` instead
searches the lists of every header line in turn. The rule for what a C name means is written in about eight functions,
and the question "what is `m::name`" is a pair of lookups in about 18 places. Resolution knows which import gave a
name and forgets it, so unused imports and the index work it out again.

**Bolted on.** Exports, import lists, hidden names and strict visibility each added a table.

**Shape.** In two steps:

1. The tables hold pointers to the records, which the C file's parse already owns. Each C file gets one index of its
   macros.
2. One lookup returns a variant: a Cove symbol, several candidates, a C name with its macro and visibility, or
   nothing. It also returns the import the name came through, which the path keeps.

- Lines: step 1 about neutral, step 2 −250, +80.
- Speed: step 1 might save up to a tenth of a warm check after section 1, and much of the memory for C names. This is
  argued from the profile, not measured.
- Closes: wrong result 6.
- Risk: step 1 needs proof that nothing changes a copied record. Step 2 touches many call sites whose messages must
  stay.
- Against: section 1 already takes most of the speed.

### 3.4 Remove `c_probe.cpp`

**Today.** Cove's other questions about C go through `CReader::ask`, with one cache. Three do not follow that
path:

- `#if` lines have their own parse, cache file and validation. Changing one asks about every module again.
- Unknown names are asked in a batch, whose answers pass through three `Program` fields.
- A Cove enum's type is asked through a callback in `src/main.cpp`.

**Bolted on.** All three were written to launch a separate C compiler, and launches were worth batching. Since
2026-12-04 the compiler is always libclang's own clang.

**Shape.** Each becomes an ordinary question, asked where its answer is needed. The `#if` question can come after the
headers are read, since a module's own lines are no longer part of the C file that libclang reads.

- Lines: −400, +130, the largest removal here.
- Speed: fewer repeated parses after an edit to an `#if`. Not measured.
- Closes: wrong result 1 and one gap entry.
- Risk: the new order for `#if` was read, not tried. `check_unloaded_files` decides `#if` lines without reading
  headers, and would have to read them.
- The other two questions do not depend on it and carry little risk.

### 3.5 Lower types once

**Today.** Impl heads and the defaults of type parameters need types before names are resolved. `src/sema/lookup.cpp`
therefore has about 450 lines that lower a type from its syntax, beside the checker's own lowering. The two disagree.

**Bolted on.** It began as `head_type` for generic impls, and built-in impls and defaults extended it.

**Shape.** Bind the type names of typedefs, defaults and impl heads in a step of their own, after imports are bound.
One lowering then serves both stages.

- Lines: −350, +125. Speed: neutral.
- Closes: wrong result 7, and it may lift the limits on `typeof` in impl heads.
- Risk: the highest here. The order was not worked out for import cycles, and `typeof(expression)` needs the checker.
- **It needs a design study before a plan.**

### 3.6 Type enumerator values before asking about them

**Today.** An enum's values are written as C before the checker has seen them. `indexed_type` and `cove_operator`
(`src/sema/check_constant.cpp`) are a second, partial typer for that one case.

**Shape.** Enter the enum's context (3.1), check the value, then read what the checker recorded.

- Lines: −130, +35. Closes: the first gap entry of enum types.
- Risk: enum types are decided before impls are checked, and that order would have to change. Not tried.

### 3.7 Record where an expression ends

**Today.** An expression has one place. The editor's extract action rebuilds its extent from its children and lexes
the source again (`last_operand`, `src/sema/extract.cpp:168`).

**Shape.** The parser records the first and last offset.

- Lines: −70, +35. Speed: neutral, 8 bytes an expression.
- Closes: two gap entries. More errors could then quote the expression they mean.

### 3.8 Smaller changes

| Change | Lines | Why |
| --- | --- | --- |
| `BuildSettings`, one struct copied whole | −10, +15 | Five settings are copied by hand into a second `Program` in two places; a sixth is easy to miss |
| One `Request` value for `generate_c` | −60, +35 | Nine parameters, five of which say which command this is |
| One list of an expression's children | −90, +45 | About ten walks each list them; an earlier bug came from one that missed some |
| Facts kept as values, not as text to parse back (`enumerator_values`, import fixes) | −50, +30 | The compiler parses strings it wrote |
| Attribute words marked by the parser | −60, +10 | Two later scans find them again from the tokens |
| `x[a:b]` as its own kind of expression | −20, +10 | Eight places must remember to test for it |
| `DeclGroup::decls` as one pointer | −40 | It never holds more than one |
| One list of `?:` waiting for a target | −30, +10 | Two lists and two functions for one state |
| `judge_conversion` returns its reason | −50, +30 | The verdict is assembled from the same pieces in two places |
| One list of a function's printed forms | −160, +110 | Five places describe them; no disagreement found, so wait for the next form |

## 4. Known gaps

**Closed by the work above:**

| Gap entry | Closed by |
| --- | --- |
| `preprocessor.md`: the conditionals cache does not notice a new header | 3.4 |
| `re-exports.md`: a local captures `m::name` | Wrong result 3 |
| `macro-calls.md`: a value question does not declare the locals its expansion names | Wrong result 2 |
| `enum-types.md`: an operand Cove types only when it checks the value | 3.6 |
| `editor-refactoring.md`: `last_operand` cannot match a whole expression (most of it) | 3.7 |
| `supported-c.md`: the error for an array length's operand quotes no text | 3.7 |
| `bounds-and-operator-traits.md`: `bound_callee` gives an empty answer for two cases | 3.2 |
| `bounds-and-operator-traits.md`: `[[inline]]` does not count a struct operator (that half) | 3.2 |
| `generics.md`: a bound method on a `volatile` type argument (const methods) | 3.2 |

**Narrowed:** `agent-queries.md`, the time of a query (section 1), and `editor-index.md`, the type of an impl on a
built-in type.

**Out of date, to correct in any case:**

- `string-literals-as-str.md` says that a literal beside a `Str` in `?:` is reported when the module's check ends. It
  is reported at the end of its statement.
- `generated-c.md` says that `cove check` reports no clash between two instances. It does.
- `macro-calls.md` and `preprocessor.md` do not say that wrong results 1 and 2 are silent.
- `CLAUDE.md` says that a query of std takes about 0.2 s, and `agent-queries.md` says 0.6 to 0.7 s. It took 3.0 s.

**Not closed.** Most other gaps are not caused by structure. They are cases left to the C compiler, limits of what
libclang tells about a macro, or choices of the editor features. The header cache has the same gap as the `#if` cache
for headers in the compiler's own system directories. Section 3.4 does not change that.

## 5. Order of work

1. **Speed**: the four changes of section 1. Low risk, and every later check gains.
2. **Wrong results that need no restructuring**: 2, 3, 5 and 10, and the corrections to the gap entries.
3. **`c_probe.cpp`** (3.4), which also ends the stale `#if`.
4. **The checker's context** (3.1), then **enumerator values** (3.6).
5. **What a call reaches** (3.2).
6. **C names** (3.3), step 1 and then step 2.
7. **An expression's extent** (3.7), and the smaller changes, each beside work in the same files.
8. **One lowering of types** (3.5), after a design study.

Each is a plan of its own. For changes that should not alter behaviour, compare the emitted C, the index and the
diagnostics of all tests before and after, as section 1 did for the first two.

**Decided by the user, 2026-12-25:**

- Wrong result 3 becomes an error that names the local. The generated C does not rename locals.
- One lowering of types (3.5) gets a design study first. Whether to build it is decided after that.
- Everything else that can be fixed is to be fixed.

## 6. Looked at and left alone

- **Printing C in `cove check`.** The check needs it: only the printed call tells how C uses some names. With the
  guards kept, printing is a small part of a check.
- **`settle_expansion` changing the tree while printing.** It is a stage doing another's work, but the question needs
  the call as C will read it. Asking there follows a user decision of 2026-12-23.
- **A pass that finds every copy before printing.** The printer needs copies per file and per form, which such a pass
  would not know. It would add more code than it removes.
- **A tree of lowered C, and stages per module.** Rejected in [lowered-c-tree.md](lowered-c-tree.md) and
  [per-module-phases.md](per-module-phases.md). No reason that would reverse them has changed.
- **One question to libclang per macro call.** The parser and the checker know different things when they ask, and
  merging their questions would lose answers that calls now share.
- **`cove query` reading the index back as text.** 4 % of a query.
- **Vectors, matrices, `bitint` and 128-bit integers.** Their special cases mostly follow from rules that differ.
- **Splitting `Expr` (928 bytes) by kind.** It would save perhaps 50 MB of 566 on std's tests. It would touch hundreds
  of lines, and nothing shows that it costs time.

## 7. Beside the point, but worth knowing

- **`~/.cache/cove/run` is never pruned.** On the development machine it held 8.9 GB in about 18,000 directories. The
  header cache beside it has a limit of 1 GiB.
- **`ARCHITECTURE.md` cannot be read as it is.** It has 42,000 words in 16 lines, and the type checker's entry is one
  paragraph of 9,000. The work above changes many of its paragraphs, so it is the time to split it, with a page per
  stage.

## 8. Method and limits

- CPU profiles came from a sampler preloaded into the unmodified release binary, as `perf` was not permitted. Shares
  are inclusive and overlap.
- Wrong results 1 to 10 were run again for this report, apart from the readers' own runs. For 4, that was the false
  import error, its reverse, and the two that fail in clang.
- The structural changes were not tried. Their line counts come from reading.
- Little or nothing was read of the lexer, the formatter's layout, `src/project/`, the include graph in
  `c_headers.cpp`, `collect_impls.cpp`, mangling, and most of the extension's JavaScript.
- Builds and runs with an empty header cache were not profiled. [check-speed.md](check-speed.md) covers them.
