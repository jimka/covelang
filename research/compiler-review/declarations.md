# Area `declarations`: collection, resolution, lookup, impls, types

Read in full: `src/program.h`, `src/sema/{symbols,types,lookup,impls,names,collect,collect_internal,resolve}.h`, `lookup.cpp`, `impls.cpp`, `collect.cpp`, `collect_impls.cpp`, `types.cpp`, `resolve.cpp`, `names.cpp`, `check_type.cpp`, and the parts of the checker and `parse/ast.h` that use them.

Workload for all numbers: a copy of `tests/std`, `cove check --tests`, 118 modules, warm cache, release build: 3,682 M user instructions, 237-240 MB peak RSS. With `--index`: 6,001 M, 292-296 MB. "Verified" means I ran or measured it; line counts of proposals are estimates.

## Answers to the area's questions

| Question | Ways today | Judgement |
| --- | --- | --- |
| Look up a module-level name | One, `NameMeaning` / `meaning_in` | Good |
| Look up a C name | One, `c_meaning`; but placing a C **tag** is written out in seven places | Finding 5 |
| Lower a written type | Two: `head_type` family (`lookup.cpp:25-425`) and `Checker::lower_type` (`check_type.cpp`) | Finding 4 |
| Find an impl or method | One table, `TypeFunctions` by owner; its owner for a non-struct type is found by a mangled string | Finding 2 |
| Decide that two types are the same | Interned pointer, `same_type`, `trait_types_match`, `compatible_as`, `same_arguments`, equal `mangled_type` | Findings 1, 2 |
| Spell a type | `describe_type` (messages), `c_type_spelling` (C), `mangled_type` (names) | One purpose each; good |
| Generics and bounds | One model (`SemKind::Param`, `substitute`, `ImplTable` answers) | Good |

## 1. "The same type" has several rules, and two of them accept wrong code
**Places:** `same_type` `types.cpp:1278`; `adds_qualifiers` `types.cpp:1272`; `trait_types_match`, `function_types_match`, `results_types_match` `types.cpp:160-226`; `compatible_as` `types.cpp:1307`; `same_arguments` `impls.cpp:597`.

Types are interned, so pointer equality already is exact identity. Yet:

- `same_type` says "structural type equality ignoring top-level qualifiers". It recurses into itself, so it ignores qualifiers at **every** level, and it never looks at a function's parameters or variadic-ness, or at an array's length.
- `trait_types_match` compares qualifiers and parameters but not array lengths.

**Cost today:** bugs 3, 4 and 5 below: three programs that `cove check` accepts, of which two crash and one reads the wrong element. About 110 lines in the walkers. `same_type`'s callers: `check_compose.cpp:207,215`, `check_exact.cpp:155,157,177,221,297`, `check_expr.cpp:421,1693,2055`, `check_results.cpp:245`, `c_statements.cpp:123`.

**Proposal:** store on each interned `SemType` a pointer to its unqualified form (itself when unqualified). `same_type(a, b)` becomes `a->unqualified == b->unqualified`, plus its present "unknown equals nothing" and "result lists differ" rules. Trait signatures go through `compatible_as`, which already compares lengths, qualifiers and parameters, with an option for the trait rule that an unknown type matches; the three trait walkers go away.

**Estimate:** +25 / -80 lines; 8 bytes per type (about 8,300 types, 70 KB); speed neutral or slightly better. Effort small. Risk medium: stricter answers at the twelve `same_type` callers, each of which needs a look and a test. An array of unknown length must still match one of known length where C says so, as `compatible_as` does.
**Decisions, gaps:** none touched. Spec 3.3 ("matching signatures") and 7.14 ("qualifiers added, as C converts `T *`") already demand the strict answer.
**Confidence:** bugs verified; proposal likely.

## 2. Impls on pointer, built-in and instance types are found by a mangled string
**Places:** `ImplTable::type_symbols` and `type_symbols_nesting` `impls.h:140-143`; `own_symbol` `impls.cpp:32-57`; `type_symbol` `collect_impls.cpp:53-72`; the twin map `declared_c_structs` with `shared_symbol` `impls.cpp:70`; the twin loop in `implements_already` `collect_impls.cpp:368-394`.

`own_symbol` builds `mangled_type(type)` for a lookup. A mangled form is not an identity, so the function carries two guards: one for kinds that would be "spelled as `int`", one for nesting depth, "whose mangled form may double with each level". `type_symbol` then reports a clash when two types share a form.

**Cost today:** bugs 1 and 2 below. 23,637 lookups, 11 of 2,118 Mticks (0.5%), so this is about correctness and simplicity, not speed.

**Proposal:** key the map by the canonical `const SemType *`: the unqualified form of finding 1, where a C tag stands for its kind and name across modules. That canonical form is what `declared_c_structs` expresses for plain C structs, so one map serves both. The two guards, `type_symbols_nesting`, the clash error and the twin loop go away. A real clash of C names is still caught where all names are claimed (`claim_symbol_names`, `PrintedNames::claim`).

**Estimate:** +30 / -70 lines, effort small to medium, risk low to medium: `tests/diagnostics/builtin_impls` expects the clash message, which would then come from the claim, with other words. Do it after finding 1.
**Confidence:** bugs and their cause verified; proposal likely.

## 3. Interning a type copies it into a 17-part key and walks a tree; every type is mapped per module
**Places:** `TypeTable::make` `types.cpp:463-486` and its `std::map` `types.h:277-281`; `array_of` `types.cpp:614`; `Checker::view_in` `check_type.cpp:586` with the memo `_views` `check_internal.h:956`.

`make` runs 275,425 times for 8,326 new types (97% hits). Each call copies two strings and two vectors into a tuple and compares tuples down a red-black tree. `array_of` also interns an intermediate type nobody uses. `view_in` runs 121,803 times through a second `std::map`, though only a type that names a C tag can change.

**Proposal, prototyped** (`declarations/interning.patch`, three files, +49 / -23 lines): a hash set of `SemType *` hashed and compared by structure, no copied key; `array_of` builds its type directly; a `c_tag` bit set in `make`, so `view_in` returns at once for the rest.

| | Base | Hash set | Hash set and bit |
| --- | --- | --- | --- |
| `check --tests`, M instructions | 3,682 | 3,468 (-5.8%) | 3,419 (-7.1%) |
| `--index --tests`, M instructions | 6,001 | 5,759 (-4.0%) | 5,710 (-4.8%) |
| Peak RSS, `check` / `--index` | 240 / 296 MB | -1.8 / -2.2 MB | not measured apart |

Output of `check` and `--index` with both changes was byte-identical to the base's on this workload. No other tests were run on it.

**Effort** small, **risk** low. **Confidence:** verified by measurement.

## 4. `T::f` is bound in name resolution, which needs a second lowering of types
**Places:** `bound_type` `lookup.cpp:793` and the `HeadRead::bound` branches and `late_type` in `lookup.cpp:25-425`; its one caller `Resolver::qualifier_type` `resolve.cpp:1160`, used at `resolve.cpp:713, 1118, 1196`; the typedefs-first pass `resolve.cpp:2245`; the second lowering `Checker::generic_function_type` `check_expr.cpp:1104-1156`.

The checker lowers every written type. The resolver also needs types, only because it binds the function in `T::f`. So `lookup.cpp` holds a second lowering with modes, the resolver runs twice (typedefs first, so that types before `::` can be read), and the arguments of `T<args>::f` are lowered in both stages. The checker already finds impl functions for `x.m()` and `Tr::m`, and `Checker::note_impl_call` (`check.cpp:49`) already records declaration uses for functions only it finds.

**Cost today:** complexity, a known gap and bug 2 (the resolver takes the argument, so the checker never judges it). Not time: `bound_type` runs 478 times, 0.94 of 2,118 Mticks.

**Proposal:** resolution binds what precedes `::` as a type and leaves the function to the checker, which finds it with `lower_type` and `functions_of`. `bound_type`, `late_type`, the bound-mode branches, `qualifier_type` and the typedefs-first pass go away. The small reader for impl heads at collection stays: it runs before any body exists. `resolve_type_path` mostly moves rather than disappears.

**Estimate:** +120 / -260 lines, effort medium to large, risk medium. To watch: the order of declaration uses, `object_use`, the mocks' `_names_target`, the index's qualifier records, and which error comes first. Speed and memory neutral.
**Known gap closed:** `typeof` of an expression before `::` (`.agents/ssot/impls-and-traits.md:44`). I confirmed the error with `t3/o.cove`.
**Decision touched, the user's:** 2026-12-25, `.agents/ssot/impls-on-built-in-and-pointer-types.md:14`: "with `bound_type` ..., not with one lowering of types for all stages (user decision, design B ...)". What I propose is narrower than one lowering for all stages, but it does replace `bound_type`. The evidence: one caller, the known gap, bug 2, and the double pass. I have not read the report the decision cites, so its reasons may already answer this. Bug 2 can be fixed without it, by findings 1 and 2.
**Confidence:** facts verified; proposal likely, not prototyped.

## 5. Which struct a C tag means is decided in seven places
**Places:** `struct_reference_type` `lookup.cpp:25-69`; `resolve_impl_struct` `collect_impls.cpp:297-319`; `resolve_tag_reference` and `check_c_tag` `resolve.cpp:495-550, 927-946`; `lower_tag` `check_type.cpp:469-493`; `view_in` `check_type.cpp:595-599`; `other_kind_tag` `check_expr.cpp:2742`; `note_exported_name` `resolve.cpp:1953`.

Each writes a version of: a Cove tag, else a printed C tag unless a C file defines it, else `c_tag_in`, else a declared one. Module-level names have one answer for this, `NameMeaning`; tags do not.

**Proposal:** `TagMeaning tag_meaning(module, kind, name)` beside `meaning_in`, returning the symbol, the `TagInfo` and which rule gave it. Callers keep only their own message.
**Estimate:** +45 / -90 lines, effort small, risk low to medium (the versions differ slightly; each difference must be shown intended or a bug). Speed and memory neutral. No gap closed, no decision touched.
**Confidence:** repetition verified; line count a guess.

## 6. A name in the tree has room for every kind of binding at once
**Places:** `LocalRef`, `NamePath` `parse/ast.h:87-97, 196-257`.

`LocalRef` is six pointers of which at most one is set (48 bytes). `NamePath` (168 bytes) holds it beside `sym`, `c_decl` and `c_tag`, mostly exclusive of each other. It is embedded in every `Expr` (384 bytes) and `Type` (360). This program has 109,539 expressions, of which 40,018 are named, and 24,579 types.

**Proposal:** one tagged `Binding` (16 bytes) for the four fields (72 bytes), and the type arguments (48 bytes) moved to the existing rare part. The one case that sets both `sym` and `c_tag` can derive one from the other.
**Estimate:** about 104 bytes less per node, **about 14 MB, 6% of peak RSS (computed from sizes, not measured)**; somewhat faster from fewer cache misses. About 32 uses of `.local` in `.cpp` files change. Effort medium, risk low to medium. This overlaps the AST's area; a design that embeds no `NamePath` in unnamed expressions would save more and replaces this one.
**Confidence:** sizes and counts verified; saving is an estimate.

## Smaller points
- `check_written_name` asks `c_meaning` twice for one name (`resolve.cpp:1539, 1548`).
- `spelling_module` scans all modules per call (`check_type.cpp:626`): 26,788 calls, 8 of 2,118 Mticks (0.4%). A map or a field on the module removes it.
- Standard types are recognised by comparing two strings in several places: `is_std_str` `check_expr.cpp:100`, `slice_element` `types.cpp:1265`, `check_results.cpp:308`, `tests.cpp:336`. Pointers to the few well-known symbols, set once at collection, would serve all.
- `Resolver` passes context through about ten mutable flags (`_callee`, `_in_default`, `_macro_argument`, ...). Finding 4 would remove some; I found no bug from them.

## Bugs found
All were run with the tree's release build. Programs are in `review2/declarations/`.

1. **A valid program is rejected** (`t1/`). `a.cove` imports a header with only `struct foo;` and has `impl struct foo * { int one() }`; `b.cove` imports the header that defines `struct foo` and has `impl struct foo * { int two() }`. Importing both gives "'struct foo *' has the C name form 'foo_ptr' of 'struct foo *', so their impls' functions would share C names". Finding 2.
2. **A static call finds another type's impl** (`t3/g.cove`). With only `impl Box<int *>`, `typedef double Arr[3]; Box<Arr *>::one()` is accepted and calls `Box<int *>`'s function. `Box<double *>::one()` is rightly an error (`h.cove`), as is `Box<Arr *> b` (`i.cove`). An array is mangled as `int`. Finding 2.
3. **An array converts to a slice of another function type** (`t3/k.cove`). `int (*)(const char *)` elements convert to `Slice<int (*)(int)>`; `cove check` reports nothing, the build shows only clang's warning, the program crashes. Finding 1.
4. **`char *table[1]` converts to `Slice<const char *>`** (`t3/l.cove`), C's unsafe `char **` to `const char **`. `cove check` reports nothing, the build shows only clang's warning, the program crashes writing read-only memory. Finding 1.
5. **An impl may change an array length in its trait's signature** (`t3/n.cove`). Trait `int sum(int (*rows)[4])`, impl `int sum(int (*rows)[2])`: `cove check` reports nothing, clang warns at the build, and the call returns 3 instead of the 5 the trait's type gives. Finding 1.

## Leave alone
- `NameMeaning` / `meaning_in`: one lookup for module-level names, with visibility and cause in the answer.
- `TypeFunctions`: one table for own, trait and generic functions of a type.
- `PrintedNames` as the one place that claims C names.
- `HeadProblem`: causes as data, worded in one place.
- The linear scans by C name (`exported_c_symbol`, `printed_c_tag`, `generated_c_name`, `reached_modules`): they look bad, but together cost well under 1% here.
- Memory of the tables in this area. By size and count: types with their interning keys about 3.6 MB, C meanings 1.6 MB or more, symbols 0.8 MB, tags and fields 0.5 MB (estimates), of 240 MB. The syntax tree's 51 MB of `Expr` and `Type` nodes is where memory is.

## Not looked at
- The body of `module_names.cpp`, `src/modules/`, `c_headers.cpp` beyond the functions named here, the index, query, unused imports, fixes and extract.
- Projects other than `tests/std`; a cold header cache; the debug build. The prototype was not run against the test suite.
