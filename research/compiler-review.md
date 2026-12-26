# A second review of the compiler: simplicity, integration, memory, data structures

Made on 2026-12-26 on `main` at `5020acce`, from the code alone: nine analysts, each with one area, worked without the first report ([compiler-simplification.md](compiler-simplification.md)) and its plans. Their reports, with every place in the code and every measurement, are in [compiler-review/](compiler-review/). This page combines them, settles where they disagree, and proposes an order. Nothing here is implemented.

"std" is a check of all of std's tests, 118 modules, with the header caches filled. *Verified* means that the combining session ran it itself, *measured* that an analyst did, and *estimated* that nobody has.

## The answer in short

- **The design is sound.** The order of the stages is right up to the checker, ownership is clear, types are shared, and nearly all features entered the parser and checker as part of the design. No rewrite is called for.
- **Type identity is the weakest point.** Cove decides "the same type" by several rules and finds some impls by a C name. That lets wrong programs through, and it is also one of the largest costs in time.
- **Speed is easy to gain.** Prototypes took 26 % of the CPU time off the check that the editor runs and 14 % off a plain check, with an identical index (verified).
- **Memory is not mainly Cove's records.** In a build, clang uses 70 to 75 % of the peak. In a small check, the loaded libclang and LLVM libraries are most of it. Only in a large check does Cove's own data dominate, and there the syntax tree is the largest part.
- **The backend does one job too many.** It finds the copies of generics while printing, so `cove check` prints the whole program as C and drops the text.

## 1. Bugs

These come first, whatever is decided about the rest.

| # | Problem | Status |
|---|---|---|
| 1 | An array of `int (*)(const char *)` converts to `Slice<int (*)(int)>`, and `char *[1]` to `Slice<const char *>`. Both programs crash. Spec 7.14 allows neither. | verified |
| 2 | An impl may change an array length in its trait's signature, `int (*)[2]` for `int (*)[4]`. The call returns 3, not 5. | verified |
| 3 | `Box<Arr *>::one()`, where `Arr` is `double[3]`, calls the function of `Box<int *>`. | verified |
| 4 | A block's own `struct P` gets the methods of an impl on a header's `struct P *`. The program prints 0. | verified |
| 5 | Two modules that each have `impl struct foo *` are rejected when one sees only a forward declaration. The program is correct. | verified |
| 6 | A local named like an `[[export("limit")]]` symbol hides it: `lib::limit` reads the local. The program exits with 5, not 0. | verified |
| 7 | A header saved while its program compiles leaves an old executable that later builds keep. | verified |
| 8 | Very deep nesting, 20,000 parentheses or a sum of 20,000 terms, crashes cove without a message. | verified |
| 9 | `(s.area)()` is rejected with "call it, as in 'x.area()'"; `(Tr::m)(p)` is accepted. | first half verified |
| 10 | Errors about copies' names and about types that contain themselves are left out while the program has any other error. | measured |
| 11 | A file-scope Cove enumerator that a macro names as an array length in a `defer` passes the check and fails the build. | measured |
| 12 | Two builds of one project at once can fail without a diagnostic, in 1 of 14 rounds with large modules. | measured, cause not traced |
| 13 | Change Signature refuses a parameter such as `const map::Map<int, int> *m`; completion of `pick<T: ops::Key<int>, V>` inserts `pick<T>`. | measured in node, not in VS Code |

For 1 to 4 `cove check` says nothing, and only clang warns, at the build, about 1, 2 and 4. Bugs 1 to 5 have one cause (section 2.1); 7 falls to section 2.3, 10 to section 3.1.

## 2. Best value: small changes with a measured gain

### 2.1 One identity for types

- **Today:** `same_type` ignores qualifiers at every level, function parameters and array lengths, and `trait_types_match` ignores array lengths. Impls on pointers, built-in types and instances are found by the type's C name. The type table copies each type into a 17-part key, 918,000 times for 8,400 types.
- **Proposal:** a type is the same when its pointer in the type table is. Each type holds a pointer to its unqualified form, the table is a hash set over the types themselves, impls are keyed by the type, and one function decides C's "compatible types". `[[exact]]` keeps leaving the deeper checks to the C compiler, as spec 7.13 says.
- **Gain:** fixes bugs 1 to 5. About 6 % of the index run and 9 % of a check in instructions (measured by three analysts, 6 to 9 %). Three areas found it independently.
- **Size:** about +150/-190 lines (estimated). Small to medium. Risk medium for the comparison rules, low for the table.

### 2.2 Two slow searches

- `next_mark` searches the rest of the text at every line mark. A table of 64,000 numbers takes 7.0 s to check; with all prototypes it takes 0.04 s (verified). Six lines.
- The lexer compares each punctuator with up to 49 strings. Six lines that look at the first character first.
- **Gain together:** 7 % of the index run and 12 % of a check in instructions (measured).

### 2.3 One digest per file and run

- **Today:** a build reads and digests headers again for each object, 14,465 reads of 568 files, and does it after the compile, which causes bug 7.
- **Proposal:** one table for the run, in which the first reading counts.
- **Gain:** fixes bug 7. With 2.2, a `cove test` with nothing to compile goes from 0.69 to 0.48 s (measured). About +25/-25 lines.

### 2.4 The index written from values

- **Today:** the index is assembled from strings. 39 % of its lines are duplicates, sorted and then dropped, since each use of a C name writes the lines of its declaration again.
- **Gain:** 13 % of the index run and 13 MB (measured, identical index). A 4-line set gives most of it, if the rest should wait.
- **Then the format:** file paths are 68 % of the index. A table of files takes it from 34.9 to 12.0 MB (measured), and sections with a digest per file let the extension keep what did not change: in one edit, 2.4 KB of 4.58 MB. The compiler and the extension change together, so this is a plan of its own.

### 2.5 Less memory in builds and queries

- **Free the program before clang runs.** Cove keeps 170 MB it no longer reads while clang, the linker and the tests run. Freeing it took a debug build of std's tests from 517 to 382 MB in all, and a release build from 728-828 to 633 MB (measured). About +50/-20 lines, and the type that replaces the program says what later steps may read.
- **Let `cove query` read the index as views.** It holds the 35 MB index in several copies; about 50 MB less in the child and 120 MB in the parent (estimated).

### 2.6 Huge pages

- A check spends a sixth of its time on the kernel handing out memory in 4 KB pages. Asking for huge pages at start gave 12 % on the index run here (verified with glibc's own setting) and 16 to 18 % in the prototype, for 5 to 35 MB more. About 15 lines.
- Both numbers are from WSL2. Native Linux probably gains less, so it must be measured there.

### 2.7 First checks

- Questions about compiler built-ins, which no header can influence, are asked again per module. Asking them once in a C file without headers takes about 0.2 of 1.2 s off the first check of a small program and 1.0 of 15.6 s off std's (simulated). Keeping file texts while a unit is read may save another 0.5 to 1 s on std (estimated).
- Every run loads libclang, 12 ms and up to 76 MB, though a check with filled caches needs it for three facts. Loading it at the first real question took hello from 54 to 41 ms and from 82 to 25 MB (measured with a stand-in library). About +120 lines, medium risk: the cache must still notice a new libclang.

## 3. Structure: where one rule has several homes

In order of value. None of these is urgent; each makes later features cheaper.

### 3.1 A stage that finds the copies of generics

- **Today:** the checker walks the copies in `check_copies.cpp`, and the backend finds them again while printing, with semantic errors of its own. Printing is about a quarter of a check (measured by two analysts).
- **Proposal:** a stage between checker and backend that lists every copy with its callees, claims the names, and reports the errors. The backend then only prints, and `cove check` need not.
- **Gain:** fixes bug 10 and closes generated-c 35 and bounds-and-operator-traits 37, with parts of generics 62 and 64. After 2.2 printing is cheaper, so expect about 15 % of a check, not the 20 % first estimated (estimated).
- **Size:** about +450/-600 lines in three plans. The largest item here. The risk is a use that the stage misses; the printer can assert that every copy it needs is listed. Macro calls are still settled by printing single expressions.

### 3.2 One record of what a call calls

- **Today:** five places in the checker decide it, and the backend, index and quick fixes work it out again. Checker and editor analysts found this independently.
- **Proposal:** one `Callee` record on the call, written once. `NamePath`, 168 bytes with room for five kinds of binding of which one is used, becomes one binding with a kind.
- **Gain:** fixes bug 9, about -200 lines, and most of the memory in 3.6.

### 3.3 One pipeline and one table of options in the driver

- Four functions build an executable and have drifted apart: some lock the build, others do not (bug 12). Each option is described in five places, and one left out of the fourth silently becomes a compiler flag.
- One `build_target` and one row per option. About -110 lines, low risk.

### 3.4 `c_headers.cpp`

- 6,000 lines with eight jobs in one class, whose state during a parse is partly right only by the order of calls. Questions have no type of their own: probes are named by strings in six files.
- First a record for the state of one parse, then a `CQuestion` type that is also the cache key, then the split into files. About -140 lines before the split, no change in speed.

### 3.5 Diagnostics as records

- About 15 globals and three stores decide what is printed, held or dropped. One `Diagnostic` record in lists would replace them. Two analysts found this. About -40 to -130 lines; best after 3.1, which removes one user.

### 3.6 Smaller syntax tree nodes

- Expressions take 384 bytes, statements 344 and declarations 488, with room for every kind's fields. About 24 to 30 MB of 293 could go (estimated), and perhaps 5 % of the time.
- Many places change, so do it with 3.2 and not for memory alone.

### 3.7 One model of an edit in the editor

- The compiler and the extension have four between them, and the step that checks and applies an edit is written three times. The compiler should answer extract and unused imports with complete edits, and read the parameter list for Change Signature, which fixes bug 13 for good. About -200 lines of JavaScript.

## 4. Are features integrated?

Mostly. Judged by whether a feature uses the stages' common paths:

| Well integrated | Patched on, in part |
|---|---|
| default and named arguments: placed once, read by all later stages | copies of generics: found twice (3.1) |
| `defer`, vectors, loop macros, export lines, doc statements in the parser | destructuring: handed over in the parser by the cursor's position |
| generic bodies: checked once | impls on pointers and instances: found by C name (2.1) |
| C names: one lookup, `c_meaning` | calls: several paths (3.2) |
| the constant evaluator: no overlap with libclang | types in impl heads: a second lowering (section 5) |

## 5. Known gaps by cause

The pipeline analyst grouped the recorded gaps by root cause and tried about 30 with programs. The causes that matter to a developer:

- **C's rules for operands are left to clang.** `q * 2` with a pointer passes `cove check` and fails the build. One table of operand rules in the checker would close conversions 43, matrix-types 50 and 54 and array-slices 54, at about +150 lines (a guess). The notes mark this as a question to the user.
- **Names inside a macro's expansion escape the name rules.** deferred-statements 15 gives a wrong array size without a word. Medium.
- **Types are lowered twice**, before names in impl heads are bound and in the checker. One lowering would close impls-and-traits 46, and 44 with more work. The user chose the present design on 2026-12-25, and nothing found here is strong enough to reopen it.
- **Copies are known only while printing:** section 3.1.

Six entries no longer hold as written and should be corrected: string-literals-as-str 23, macro-calls 85, macro-calls 93 (first half), supported-c 58, conversions 40 (its `__func__` example) and re-exports 27.

## 6. Not worth doing

- **A custom allocator for the syntax tree:** one analyst measured 1.3 % and 3 MB, another nothing beyond noise.
- **A number per token kind:** one prototype gained 8.7 % with it, but the six lines of 2.2 gain most of that. Decide again only if the parser is reworked.
- **Interned names, a class tree for expressions, replacing every `std::map`:** little gain by measurement.
- **Rewriting the printer for speed:** at most 6 % once 2.2 is done.
- **A scan of all names before parsing**, so that the first pass need not guess: it might remove 130 lines, but it is a guess with real risk.
- **Smaller header records and fewer libclang units:** libclang never holds more than two units, the largest 18 MB.

## 7. Proposed order

1. **Fixes:** 2.1 (bugs 1 to 5), bug 6, 2.3 (bug 7), bug 8, and the outdated gap entries.
2. **Cheap speed and memory:** 2.2, the first part of 2.4, 2.5, 2.7's built-in questions, and 2.6 if native Linux confirms it.
3. **Driver and calls:** 3.3 with the build lock, then 3.2 with bug 9 and `NamePath`.
4. **The copies stage:** 3.1, then 3.5.
5. **Editor:** the index format of 2.4, then 3.7. The two bugs of 13 can have their small fix at once.
6. **When the area is worked on anyway:** 3.4, 3.6, loading libclang late, and the gaps of section 5.

## 8. Questions

1. **Should project builds lock their directory,** so that a second `cove build` waits for the first? Recommended: yes. `cove check` stays without a lock.
2. **Should a check use 5 to 35 MB more memory to run about 12 % faster?** Recommended: yes, if native Linux shows at least 5 %.
3. **Should Cove check C's operand rules itself,** so that `cove check` reports what now fails only in the build? Recommended: yes, as a plan of its own after step 3.
4. **How far should the first round go?** Recommended: steps 1 and 2, then a pause to decide on step 4, the largest.

## Limits of this review

The prototypes are not finished code. The combining session measured six of them together but ran no tests on them; the analyst's own run passed the 588 compile tests with five of them, and the index and query checks with all six. Sizes in lines are estimates unless they come from a prototype. Large headers such as GTK, `--watch`, the debugger scripts and most of `tests/run.sh` were not looked at.
