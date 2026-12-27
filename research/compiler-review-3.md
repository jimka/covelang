# Analysis of the Cove compiler, 2026-12-27

## Summary

The compiler is in good shape. I found no layer to remove and no data structure to replace.

- **Bugs.** Seven are worth fixing. Two are serious. A line break in a header's `_Static_assert` text makes cove abort on every run after the first (B1). A failed write is reported as success, and `cove fmt` can then empty the source file (B2).
- **Largest gain.** The first check after a change of cove, flags or headers reads C headers one C file at a time. Reading them in four processes cut std's cold check from 12.9 s to between 4.4 and 7.0 s in a prototype, with the same index (F1).
- **Simplification.** `Symbol::definition` beside `Symbol::decl` is a choice that no longer exists. About 20 lines can go (F2).
- **Memory.** A warm check of std's tests peaks at 120 MB for 118 modules. No single item is wasteful. The one cheap change I tried saves 1.8 MB (F3).
- **Growth.** 22 generated program shapes were timed at three sizes. Growth is steep only in contrived programs; two of those cases have a small fix (F4, B7).
- **Known gaps.** I found no shared root that a cheap restructuring would close.

## How it was measured

All programs ran on `build/release/cove` of the worktree, on a machine with 24 threads. Three helper agents read the code under the same rules. I ran every bug program below myself. Changes marked "tried" were built in a private copy, never in the worktree. The project's test suite was not run on them.

| `cove check` in a copy of `tests/std` | Time | Peak memory | Instructions |
|---|---|---|---|
| `--tests`, first run (cold) | 14.2 s | 276 MB | |
| `--tests`, warm | 0.51 s | 120 MB | 2.10 billion |
| `--index --tests`, answers not cached yet | 0.72 s | 229 MB | |
| `--index --tests`, warm | 0.63 s | 152 MB | 3.79 billion |

## Findings, by value

### F1. Read cold C headers in several processes

**What.** `CReader::read` (`src/sema/c_headers.cpp:456`) calls `read_exports` for one module after another. On a cold cache, std's tests make 98 separate C files this way. Each is parsed on its own, and its result goes to the shared cache on disk.

**Evidence, measured.** The prototype forks children before that loop. Each reads a share of the uncached C files and saves them. The parent then runs the present loop and finds everything in the cache.

| Processes | std's tests, cold (three alternating runs) | A program with `std::io`, cold |
|---|---|---|
| none (today) | 12.96, 12.92, 12.94 s | 1.07, 1.05 s |
| 3 | 5.45, 7.92, 7.86 s | not measured |
| 4 | 6.95, 4.51, 4.42 s | 0.69, 0.69 s |

- The index output is byte for byte the same with none, 4 and 8 processes.
- Peak memory of all processes together (PSS, single runs) was 268 MB today, 363 MB with 3 and 441 MB with 4.
- Processor time rises from 10.4 s to 11.9 s with 4.

**Earlier choice.** `.agents/ssot/c-headers.md`, "Cold header reading", chose no threads: three threads cost about 170 MB for 1.5 s or less. That is a plan choice, open to change. The new fact is that processes gain 5 to 8 s for about the same memory.

**What to do.** Fork only when at least two C files are uncached. Four processes are enough. If a child fails, let the parent read as today, so that errors keep their order and text. Children must drop their diagnostics and must end with the parent. `ModuleNames::read` and `run_query` already do both, so one shared helper for the three is sensible then.

**Size.** The prototype is about 40 lines. A finished version is 60 to 90 lines (estimated), less 15 to 25 if the two existing forks share the helper (estimated).

**Risk.** Medium. Memory on small machines, `--unsaved` headers, and caches that are off need care. I am sure of the gain on this machine only.

**Side fact.** Some cache files differ between the two ways. The one part I compared differs in `CName::order` of `__INT64_C` and `__UINT64_C`. The effect I saw is a second copy of that part in the cache.

### F2. `Symbol::definition` is never different from `decl`

**What.** Collection reports a second declaration of a name and returns (`src/sema/collect.cpp:300-318`). `definition` is assigned in two places only, `collect.cpp:340` and `collect_impls.cpp:442`, each time to the same `Decl` as `decl`. So it is null or equal to `decl`.

**Evidence.** Several places still choose between the two:

- `primary_decl` in `definition_order.cpp`, with its uses in `emit_c.cpp`
- the same choice by hand in `check.cpp:185` and `:200`, `check_constant.cpp:690` and `:1430`, `check_expr.cpp:1056`, `check_c_names.cpp:145` and `:251`, `tests.cpp:28` and `:409`, and `mocks.cpp:41`

**What to do.** Use `decl` in these places and remove `primary_decl`. Let `definition` mean "has a body or initializer", and correct its comment in `symbols.h`.

**Size and risk.** About 20 lines fewer (estimated), no change in speed. Very low risk. Sure from reading; not built.

### F3. `Expr::op` need not own its text

**What.** `Expr::op` is a `std::string` of 32 bytes in each of 109,585 expressions. 23,444 have one, and the longest is 3 bytes. The text is always a literal or a token of the source, which outlives the tree.

**Evidence, tried.** As a view, `Expr` shrinks from 256 to 240 bytes. Peak heap falls by 1.8 MB (1.5%) and a warm check's instructions by 2%. The index is identical. The 2% includes the parser change of B7, which I built at the same time.

**What to do.** Change the type and some 20 places that join it to a string. A one-byte enum would save more, but touches about 130 comparisons.

**Size and risk.** No lines saved. Low risk. Optional.

### F4. A value repeated in a copy's `static_assert` is computed again

**What.** `Checker::object_value` (`src/sema/check_constant.cpp:704`) keeps no value while a generic's copy is checked. A chain of constants that each name the last one twice doubles the work per link.

**Evidence, measured.** `constexpr int A1 = A0 - A0 + 1;` and so on, with `static_assert(A22 == 1)` in a generic function: 16 links take 0.03 s, 20 take 0.42 s, 22 take 1.8 s.

**What to do.** Keep a second set of values for the copy being checked. The existing one must stay apart, since `sizeof` may be 0 in a copy.

**Size and risk.** About 5 lines (estimated), low risk. Real code rarely has such a chain.

## Bugs

### B1. A line break in a clang message makes cove abort (serious)

`lib3.h`:

```c
#define COUNT(a) ({ _Static_assert(__builtin_types_compatible_p(__typeof__(a), int), "COUNT needs an int;\ncast the argument first"); (a); })
```

`y.cove`:

```cove
import c "lib3.h";

int main() {
    int n = 0;
    return COUNT(n);
}
```

- **Observed.** The first `cove run y.cove` ends with 0. The second ends with `std::out_of_range` and status 134. So does `cove check --index`.
- **Expected.** The second run is like the first. The program is valid.
- **Cause.** `answer_fields` (`src/sema/c_cache.cpp:353`) writes clang's messages as one line each. A message with a line break shifts every later field. The file's digest is right, so the cache trusts it.
- **Fix, tried.** Escape `\` and line breaks in `FieldWriter::line` and undo it in `FieldReader::line`. Three runs then end with 0. About 10 lines, low risk, no measurable cost.

### B2. A failed write counts as success (serious)

```sh
printf 'int main(void) {\n  return 0;\n}\n' > w.cove
( trap '' XFSZ; ulimit -f 0; cove fmt w.cove; echo rc=$? ) | cat
wc -c w.cove
```

- **Observed.** `rc=0`, and `w.cove` has 0 bytes. The source is lost. `cove emit` also gives 0 and writes empty files.
- **Expected.** An error, exit status 1 and the old text. The size limit stands in for a full disk or a quota.
- **Cause.** `write_file` (`src/support/source.cpp:241`) empties the target, then tests the stream before its buffer is written. The error comes in the destructor, where nobody sees it.
- **Fix.** Write a temporary file beside the target, close it, test, then rename. Keep the file's mode and follow a symbolic link. 10 to 15 lines (estimated), low risk. Closing before the test gives the error with one line, but does not save the source.

### B3. `cove fmt` puts `else` in the wrong column

```cove
int main(void) {
    int x = 1;
    if (x == 2)
        x = 3;
    else if (x == 3) x = 4;
    else x = 5;
    return x;
}
```

- **Observed.**

```text
    } else if (x == 3) { x = 4; }
      else { x = 5; }
```

- **Expected.** The last `else` in the column of the `if`.
- **Cause.** `line_col` (`src/format/format.cpp:387`) aligns a continuation line with the token that had its old column. That is the earlier `else`, which moved right behind an added `}`.
- **Fix.** Record the column of the `}` for a token that joins it. About 4 lines (estimated), low risk, not tried.

### B4. A qualifier on `typedef const struct X X;` is dropped

```cove
typedef const struct X X;
struct X { int a; }
int main(void) { X x = {1}; x.a = 2; return x.a; }
```

- **Observed.** `cove check` accepts it, and it runs and returns 2. The generated C declares `struct q__X x`, without `const`. `volatile` goes through the same code.
- **Expected.** An error at the assignment. Cove gives it when the typedef has another name than the struct, or stands in a block.
- **Cause.** `collect_tag_alias` (`src/sema/collect.cpp:350`) makes the typedef another name of the tag and does not look at its qualifiers. Attributes are lost too: `[[export("lib_r")]]` on such a typedef has no effect and gives no message.
- **Fix.** Report qualifiers and attributes on such a typedef. About 6 lines (estimated), low risk.

### B5. Three `auto` errors are left to clang

`cove check` accepts each of these, and the C compiler then rejects it:

```cove
int main(void) { auto a = {1}; return a; }
```

```cove
int main(void) { auto a = a; return a; }
```

```cove
struct F { unsigned a : 3; } int main(void) { F f = {.a = 7}; auto q = f.a; return (int)q; }
```

- **Cause.** `Checker::decl_type` (`src/sema/check_type.cpp:541`) gives the unknown type silently for a brace list and for a declaration in progress, and does not test for a bit-field.
- **Known gap nearby.** Only `typeof` of a bit-field is recorded, `gap:typeof-bit-field`.
- **Fix.** Three errors beside the present one for `void`. About 12 lines (estimated), low risk.

### B6. `1'0` in a type macro's argument loses a warning (minor)

`tm.h`:

```c
#pragma once
#ifdef CFG
typedef long T_x;
#else
typedef int T_x;
#endif
#define ARR(n, a, b) __typeof__(a##b[n])
```

`cfg.h`:

```c
#define CFG 1
```

`y.cove`:

```cove
import c "tm.h";
export c "tm.h";
int yy(void) { return 0; }
```

`net.cove`:

```cove
import c "cfg.h";
import c "tm.h";
export c "tm.h";
int nn(void) { return 0; }
```

`main.cove`:

```cove
import net;
import y;
int main(void) { y::ARR(1'0, T_, x) v = {}; return (int)v[0] + net::nn() * 0 + y::yy() * 0; }
```

- **Observed.** No warning. With `10` in place of `1'0`, Cove warns that `y::ARR` reads `long`, not `int`.
- **Cause.** `split_arguments` (`src/sema/resolve.cpp:38`) takes the `'` for the start of a character constant.
- **Fix.** Skip a `'` inside a number. 1 to 3 lines (estimated).

### B7. An undeclared generic takes twice as long per level (minor)

```cove
int main(void) { A<A<A<A<int > > > > x; return 0; }
```

- **Observed.** `A` is undeclared. 18 levels take 0.14 s, 20 take 0.51 s and 22 take 1.96 s.
- **Cause.** `at_type_name_start` (`src/parse/parser.cpp:745`) asks `path_names_type`, and then `at_generic_head`, which asks it again. Each descends into the type arguments.
- **Fix, tried.** Split the test for "`<…>` and then `::`" out of `at_generic_head`, and use only that. 60 levels then take 0.02 s. About 6 lines, low risk.

### An outdated gap

`.agents/ssot/supported-c.md:60` says that 1,000 prefix operators take 0.6 s and 3,000 take 16 s. For `-`, both now take 5 ms or less. Remove the figures after one run on the sanitized build, which I did not make.

## What takes memory and time

**Memory** at the peak of a warm `check --tests`, 115 MB of heap:

- Expressions take 28 MB: 109,585 of 256 bytes. The other nodes and lists of the tree bring parsing to about 50 MB (estimated from samples).
- C header records take about 28 MB (sampled): 17,136 names of 336 bytes with their texts, and per C file a list of which header has which name.
- Tokens take 9.6 MB. Source text takes 3.4 MB.

I found nothing large that is kept without a later reader. `NamePath` takes 80 bytes in every expression, and only about 40% of the expressions are names. Moving it behind a pointer might save 4 to 5 MB (estimated). That is not worth the change.

**Time** of a warm check is spread out: about 24% parses bodies, 27% checks types, 19% loads the header cache and 9% resolves names (sampled). No function outside the allocator and the string routines stands out.

## Known gaps

- **Macro calls** (28 cases) have most in common. Cove asks libclang about a call with stand-ins for its arguments, before the real C text exists. A second question on the printed C might close some of them (guessed: 5 to 8). It would add another path to the same fact, so I do not recommend it.
- **Conversions, generated C and pass-1 parsing.** These gaps follow from leaving a judgement to clang, or from reading declarations before all type names are known. Both are decided.
- **Bit-fields** under `typeof`, `sizeof` of a macro, and `auto` (B5) belong together. One question, "is this expression a bit-field", could serve the first and the last (estimated).

## Looked at and found sound

- **Read closely by a helper each:** the parser, module graph, backend and formatter; collection, resolution, the type checker, impls and copies; the C header reader, index, query, extract, fixes and driver. I read `ast.h`, `program.h` and parts of the header reader, and the code around each finding.
- **Structures that fit:** the syntax tree with its rare parts, the interned types, the impl table, the copies of generics, the shared header parts, and the index with one representation for its readers.
- **Growth.** These stayed near linear, or far below a second at 8,000: functions, structs, generic copies, statements, locals, enumerators, constants, members, methods, labels, operators and chains of generics. So did nested blocks and parentheses at 2,000.
- **Robustness.** A helper ran about 5,700 mutated programs through `check --index` without a crash or a hang, and about 890 extract and inline edits. I did not repeat these.
- **Features tried in small programs:** `defer`, multiple return values, null-safe chains, composition, swizzles and matrices, named and default arguments, enums and generic functions.

## Not looked at

- `editors/vscode/*.js` and most of `tools/` were only listed, except `cove_mcp.py`. The brief asked for a short look, so this part is missing.
- `src/lex/words.h`, a table of texts, was not read in full. Neither were some small headers and parts of `lookup.cpp`, `collect.cpp` and `resolve.cpp`.
- The architecture pages were compared with the code only in places.
- No sanitized build was run, nor `make test`.

## Not worth doing

- **A chain of typedefs of typedefs** grows about with the cube: 2,000 take 0.55 s, 4,000 take 4.3 s and 8,000 take 34 s. No real program has one.
- **Designated initializer lists** compare each item with every other (`src/sema/check_compose.cpp:143`): 40,000 items take 1.3 s. An early return is about 3 lines, for when someone edits there.
- **The index of thousands of traits** grows with the square: 8,000 traits with their impls take 3.9 s.
- **Small duplicates**, such as two functions that escape a C string, save about 20 lines in all (estimated).
- **A smaller `Loc`** without its file pointer would save a few MB (guessed) and touch the whole compiler.

## Blindness

I opened no earlier report, plan, research file, history or memory file, and neither did the helpers, by their own word. Some of it was shown to me and to them at the start without asking: a memory index with lines about compiler reviews, a list of deleted plan names, and five commit titles. None of it was used.
