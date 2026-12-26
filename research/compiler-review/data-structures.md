# Data structures of the compiler's internal state

## How it was measured
- Workloads, warm header cache: `cove check --index --tests` and `cove check --tests` in a copy of `tests/std` (118 modules, 423,060 tokens, 109,539 expressions), and a 10-line program. User-space instructions (`perf stat -e instructions:u`), stable to 0.01%; CPU time is the median of 5 runs. Allocations by a counting `malloc` with call stacks. Both sides of each comparison are built with `-O2 -g1 -fno-omit-frame-pointer`.
- Warm, the time is all Cove's own: 6,103 M instructions, 0.2% in libclang and LLVM, and no clang. Cold, `check --tests` spends 79% in libclang and LLVM, so nothing below matters much there. The small program costs 66 M (index) and does not change (65.4 M).
- Shares of the warm index run: writing the index 38%, reading the declarations 20% (cached C headers 10%, lexing 8%), printing C 17%, checking 12%, function bodies 8%, resolving 2%.
- 5.0 M allocations, 652 MB in all; at least 2.4 M are strings (another 1.5 M were inlined and could not be classed). `malloc`, `free` and `operator new` themselves take 15% of the instructions.

Six prototypes were built one on another, in `review2/data-structures/pr` (patches in `review2/data-structures/patches/`):

| State | index, M instr. | check, M instr. | src lines, prototype |
|---|---|---|---|
| today | 6,103 | 3,751 | |
| 1 types interned by hash, types as impl keys | 5,716 (-6.3%) | 3,406 (-9.2%) | +109 -58 |
| 2 index targets as values, lines in one buffer | 4,940 (-12.7%) | same | +172 -141 |
| 3 lexer tests the first character | 4,726 (-3.5%) | 3,193 (-5.7%) | +6 -2 |
| 4 line marks found in one scan | 4,494 (-3.8%) | 2,960 (-6.2%) | +7 -1 |
| 5 one table of C names for all C files | 4,454 (-0.7%) | 2,882 (-2.1%) | +51 -4 |
| **all five** | **-27.0%; CPU 850 to 619 ms** | **-23.2%; CPU 486 to 402 ms** | |
| 6 `cove query` splits the index by views | `query refs`: 7,997 to 5,594 with all six (-30%), 760 of it from this one; CPU 1,365 to 1,129 ms | | +30 -17 |

Percentages are of today's total. Peak resident memory of the index run fell from 295 to 280 MB, nearly all from 2.

What the prototypes passed: the index is byte for byte the same after 1 and 2 and the same set of lines after each of 3 to 5; two `cove query` answers are the same. The 588 `run`, `errors` and `diagnostics` checks pass after 1 and after 5; `project/test_index*`, `test_query`, `test_vscode`, `deps` and `format` pass with all six. Not run: std's own tests, `test-checked`, lint. The prototypes are not written to the code conventions.

---

## 1. Impl lookup identifies types by their C name, which binds a wrong method and mangles a string per lookup
**Places:** `sema/impls.h:140` (`type_symbols`, by `mangled_type`), `:143` (`type_symbols_nesting`), `sema/impls.cpp:32-57` (`own_symbol`), `sema/collect_impls.cpp:53-73`.

**Today.** Types are interned, so a pointer is a type's identity, but the impls on instances, built-in and pointer types are found by the string of the type's C name. Two costs:
- It is wrong where two types share that name: see Bug 1, a wrong method called with no error from Cove.
- A copy of the `SemType` and a string per lookup, and a guard, `type_symbols_nesting`, that exists only because the string can double with each level.

**Proposal.** Key `type_symbols` by `const SemType *`, the unqualified type (finding 2 gives it without a lookup). Keep a map from C name form to symbol for collection only, where it reports two types with one form (spec 8.5), as now. One real use of the string remains: `impl struct Q *` in a module whose C file only declares `Q`, used where another file defines it (C23 6.2.7). A pointer key alone loses that case (I tried). Give it the treatment bare C structs have in `declared_c_structs`: a map of only those types, asked only for a type that holds a C tag.

**Size:** about +35 -25 lines. Risk low, effort small. Speed: 0.8% of index, 0.9% of check. Memory: none. **Confidence: verified**, prototype and tests. I checked the declared-only case with one program of my own; add a test for it.

## 2. Interning a type copies it whole and walks a tree of 17-field tuples
**Places:** `sema/types.cpp:463` (`make`), `:501` (`unknown`), `:569-597` (`with_quals`, `without_quals`), `:757` (`substitute`); `sema/types.h:277`.

**Today.** `make` builds a tuple with copies of two vectors and two strings, then looks it up in a `std::map`, whose key holds every field a second time. `without_quals` and `with_quals` copy the 200-byte type to ask; `unknown()` does it for each expression checked, 1.6% of the run by itself; `substitute` rebuilds types that hold no parameter. `make` is 3.6% of index.

**Proposal.** An `unordered_set<const SemType *>` that hashes and compares the types in `_types`; the silent unknown type kept in a member; `SemType::bare`, a pointer to the unqualified type set by `make`, so `without_quals` is one load; `substitute` returns a leaf as it is.

**Size:** about +70 -35 lines. Risk low, effort small. Speed: 5.6% of index, 8.3% of check. Memory: slightly less. **Confidence: verified.**

## 3. The index is assembled from strings, 39% of them duplicates
**Places:** `sema/index.cpp:48-61` (`target_of`, `NO_TARGET`), `:2457-2510` (`c_target`, `c_place_target`), `:2603-2620` (`record`), `:2643-2668` (the members), and 44 calls of `_sorted.push_back`.

**Today.** A place is a formatted string, `file\tline\tcol`: it is compared as one (`to != NO_TARGET`), used as a map key (`_docs`, `_own_typedefs`) and copied into each line. Each use of a C name writes the lines of its declaration again (`cdecl`, `doc`, `span`, `type`, `number`): 271,599 lines are kept, sorted, and cut to 166,154. `cdecl` alone is 49,822 for 12,518. `record` builds its line before it looks whether the place has one.

**Proposal.** `struct Target { std::string_view file; uint32_t line, col; }`, compared and ordered by value; `keep(parts…)`, which appends a line's parts to blocks of text and keeps a view; the target of a `CName` remembered by its address, so its lines are written once; records in a vector sorted by offset, tested before they are built. The prototype makes 1.3 M fewer allocations with 1 to 5 together, most of them here.

**Size:** +172 -141 in the prototype; I expect it to end near even, as the `+ '\t' + std::to_string(…)` chains go. Risk low, as the output can be compared byte for byte. Effort small to medium. Speed: 12.7% of index, none elsewhere. Memory: -13 MB at the peak. **Confidence: verified.**

## 4. The search for line marks rescans the rest of the text at each mark
**Place:** `backend/c_statements.cpp:31` (`next_mark`), used by `CWriter::write` and `without_marks`.

**Today.** Each call runs two `find`s, for `\n\x01` and `\n\x02`. Where a text has no forward mark, the second one reads to its end for every line mark: quadratic in the length of a piece.

**Proposal.** One scan: find a newline, look at the byte after it. +7 -1 lines, very low risk, a trivial change. Speed: 3.8% of index, 6.2% of check, and it helps every command that prints C. **Confidence: verified.**

The deeper point is that the printer passes positions inside its strings and parses them out again. Printing into a `CWriter` that is told the position would remove `line_mark`, `forward_marks` and `without_marks`. That is a rewrite of the printer (about 2,100 lines in `c_printer.cpp` and `c_statements.cpp`), and it needs an answer for text printed away from its place. All of `expr_text` is 5.8% of index, which bounds that part of the gain. **For speed alone I judge it not worth it.**

## 5. The lexer compares each punctuator with up to 49 strings
**Place:** `lex/lexer.cpp:432-458` (`lex_punct`); `punct_length` at `:124` has the same loop.

**Proposal.** Skip a candidate whose first character differs, before the comparison. +6 -2 lines, very low risk, a trivial change. Speed: 3.5% of index, 5.7% of check. **Confidence: verified.**

## 6. `cove query` splits every index line into a vector of strings
**Place:** `sema/query.cpp`, `parse_index`, through `split` and `istringstream`.

**Today.** Every line is split before its head is looked up, though many kinds are skipped. A query costs 1.9 G instructions and 82 MB more than the index it reads.

**Proposal.** Look at the head first, split into views, one vector reused: +30 -17 lines, low risk, small; -760 M instructions per query (9.5%). As a next step, not built, `Place::file` as a view of the text instead of a string per place. Keep the text form between the two: it is what the editor reads, so one form serves all. **Confidence: verified** for the first part, likely for the second.

## 7. Each C file has its own sorted table of the names of all its parts
**Place:** `sema/c_headers.h:231` (`Context::by_key`), `sema/c_headers.cpp:5066-5095` (`index`, `holders`).

**Today.** The 452 parts (`CPart::names`) are shared by the 98 parses, but their names are hashed and sorted again for each: room for 464,696 entries for about 20,000 names. `holders` then looks a key up in five maps to see whether a part has it and in the same five for each line that reaches it.

**Proposal.** One table in `Program`, name to the `CDeclarations` that have it, filled as a part is first seen, and per parse only a short list from `CDeclarations` to its part. Speed: 0.7% of index, 2.1% of check. Memory: about 3.7 MB of table goes, less the new table. A parse still being made indexes drafts whose addresses change; the prototype keeps the old table for those, which is a second path. To do it properly, `HeaderReader::seal` must run before the reads that ask `holders`. Medium risk and effort. **Confidence:** gain verified; that `seal` can move is a guess. Do it only with other work on that file.

## 8. Every AST node pays for names, places and spellings it does not have
**Places:** `parse/ast.h`: `Expr` (384 bytes), `Type` (360), `NamePath` (168), `LocalRef` (48); `lex/lexer.h`: `Token` (48).

**Counted.**
- 63% of the 109,539 expressions are not names, yet each holds a `NamePath`; so do the 77% of the 24,579 types that are not named.
- `LocalRef` is six pointers of which "at most one pointer is set", an invariant only its comment states.
- `Expr::op` is a 32-byte string for one of a fixed set of spellings, compared with a literal on 61 lines.
- 423,060 tokens at 48 bytes are 20 MB, each with its file's pointer and its text's. They are still held when the index is written.

**Proposal**, in order of worth:
1. `LocalRef` as a kind and one pointer, with `decl()`, `param()` and so on returning null for another kind. The type then states the invariant; -32 bytes per `NamePath`; roughly 160 lines name it or its fields, mostly mechanical.
2. The `NamePath` of `Expr` and `Type` in the `Ast`'s arena, with a pointer to it.
3. `op` as an enum, `text` as a view.
4. `Token` as offset, length, line, column and kind, with the file known by its module.

**Estimate, not measured:** `Expr` to about 176 bytes, net -17 MB; `Type` -3 MB; `Token` -10 MB: about 30 MB of 295. Speed: a few percent at most. Large churn, low risk, medium effort. **Confidence:** the counts are verified, the savings estimated. Weigh it with the memory report; item 1 is worth it for clarity alone.

## 9. Two facts are kept in the form of their output
- **Enumerator values.** `Program::enumerator_values` (`program.h:466`) holds the last two fields of an index line, tab included. `sema/fixes.cpp:497` tells an unknown value by `starts_with("-\t")` and compares values as that text. Keep a value or a reason, and let the index format it. About +10 -10 lines, small, no effect on speed. **Verified.**
- **Why an impl question was answered no.** `ImplTable::cut_off` (`sema/impls.h`) is a mutable string that callers must clear before, and read right after, the right call; `check_infer.cpp:202` and `:299`, `impls.cpp:528` and `check_type.cpp:302` save, restore or clear it. `ImplTable::Answer` already has the reason: return it from `implemented_arguments`, `impl_applies` and `satisfies`. That leaves in the table only what is about questions in progress. Medium risk, as spec 8.6's cut-offs are subtle; small to medium effort. **Likely**; I read it and did not try it.

---

## Order I would take
4 and 5 first: 13 added lines for 7% of index and 12% of check. Then 1 and 2 together, which fix the bug and remove a workaround; then 3 and 6. Findings 7 to 9 only with other work on the same code.

## Decisions and known gaps
I found no user decision against any of these. The type symbol of impls on built-in and pointer types is a recorded design (`.agents/ssot/impls-on-built-in-and-pointer-types.md`); 1 changes its key, not the design. I found no recorded gap that these close, nor Bug 1 recorded; I searched the ssot files for the terms, I did not read them all.

## Bugs found
**1. A method of a header's struct pointer is called on a block's struct of the same name.** Run on today's compiler, in `review2/data-structures/bug/a.cove`, with `p.h` holding `struct P { int x; };`:

```cove
import c "p.h";
import c "stdio.h";

impl struct P * {
    int get() const { return (*self).x; }
}

int main(void) {
    struct P c = { .x = 7 };
    struct P *cp = &c;
    printf("%d\n", cp.get());

    {
        struct P { double y; int z; };
        struct P local = { .y = 1.5, .z = 3 };
        struct P *lp = &local;
        printf("%d\n", lp.get());
    }

    return 0;
}
```

`cove check` reports nothing; `cove run` prints 7 and 0, with only clang's warning on incompatible pointer types. Expected: an error that the block's `struct P` has no `get`, which finding 1 gives (`'struct P' has no member named 'get'`).

## Good as it is
- **Nodes, types and tags in `std::deque`s** with raw pointers: a pool in all but name, stable addresses, one owner. Deques make under 4% of the allocations, so a bump allocator would gain next to nothing.
- **`Rare<T>`**, for parts few nodes have: right, and easy to read.
- **One wide `Expr` and `SemType` with a kind.** I see no speed in a class tree or `std::variant`. Types are interned, so `SemType`'s 200 bytes do not add up.
- **Names as strings.** Interning them is the textbook step, but it gains little here: only 2,964 distinct names stand in expressions and named types, 98% of the names in expressions are short enough to need no allocation of their own, and hashing all strings is 1.7% of the run. Not worth touching every stage.
- **Token kinds compared by spelling** in the parser: `Parser::at` is 0.5%.
- **`std::set` and `std::map`** where the output's order depends on them, or where they are small. The profile shows only the type table's as hot.
- **Ownership** is clear: no `shared_ptr`, few `unique_ptr`s, and `Program` owns the modules, types and impls.
- **`FunctionCopy`s in a growing vector:** the loops that may append go by index and copy the element.
- **`same_type` ignores a function's parameters and inner qualifiers.** It looks like a bug, but spec 7.13 says the C compiler checks those.

## Not looked at
`cc.cpp`, the test runner, `watch.cpp`, `extract.cpp` and the formatter beyond their containers; the cold header reading inside libclang; the format of the header cache on disk (`read_entries` is 5% of index); memory by record and peak, which the memory analyst has; multi-threading.
