# Smaller syntax tree nodes — Implementation Plan

## Overview

A place in a source file stores what cannot be worked out from the rest, and a node's rarely used fields move to a part
that only the nodes which use them have. This is section 3.6 of
[research/compiler-review.md](../../research/compiler-review.md), with the largest other shares of the memory of a check
that a few lines shrink. It touches [src/support/source.h](../../src/support/source.h),
[src/lex/lexer.h](../../src/lex/lexer.h), [src/parse/ast.h](../../src/parse/ast.h) and their readers.

Budget: at most 150 lines net in `src/`, and the aim is fewer lines than before. Most of the changed lines read a field
another way.

---

## Where the memory goes

`cove check --tests` in a copy of `tests/std`, warm caches, release build of `bfb89076`: 157 MB peak, 144 MB of it the
heap (2,149 million instructions, 248 ms). Heap by who allocated it, at the peak:

| What | Count | Bytes each | MB |
|---|---|---|---|
| `Expr` | 109,544 | 328 | 36.8 |
| C headers read from the cache | 98 C files | | 25.8 |
| tokens | 300,367 | 48 | 19.4, of which 5.7 are room the vectors grew and never used |
| `Type` | 24,584 | 304 | 7.9 |
| `Stmt` | 22,183 | 344 | 7.8 |
| meanings of C names, and their index | | | 7.6 |
| source text | 3.4 MB | | 5.6 with its line starts, of which 1.4 are unused room |
| names and marks made by the parser | | | 7.0 |
| `Decl` | 9,495 | 488 | 4.6 |
| `CallDetails`, `MemberDetails` and arguments | | 136, 120 | 4.0 |
| `DeclGroup` | 9,930 | 192 | 2.0 |
| types | | 216 | 2.6 |
| `Initializer` | 19,512 | 80 | 1.6 |

Of the C headers' 25.8 MB, 4.4 are the members of each struct once more per C file that reads it, which only writing the
cache reads, and only for a C file this run parsed.

What nodes use: a name 36.5 % of the expressions, its type arguments 1.6 %; an operator 21 %, a literal's text 21 %. Of
the statements, 5 % use any of a label, a macro's declarations, a destructuring's elements, `defer`s or temporaries. Of the
declarations, 10 % use any of the four facts kept for copies and `[[cpu]]`.

---

## Architecture Decisions

### A place is a file and an offset

`Loc` keeps `file` and `offset`; `line()` and `col()` are worked out from the file's `line_starts`, as `loc_at` does
today.[^loc] The lexer then counts neither, and the parser asks whether a line ends between two tokens (`on_later_line`)
instead of comparing two line numbers.

A `Loc` ends in four unused bytes. A node or token declares it `[[no_unique_address]]`, so that the fields after it use
them; a `Token` then takes 32 bytes, not 48, with its `text` and `loc` as they are.

### Text that stands in the source is a view of it

`Expr::op` and `Expr::text` become `std::string_view`. The few texts that do not stand in the source (a number without
its digit separators, a constant the checker computed) are kept by the module's `Ast`.

### Rare fields go to the node's rare part

This is the existing pattern, `Rare<T>`. `NamePath::type_args` and `type_arg_types` go to `NameDetails`; new are
`StmtDetails` and `DeclDetails`. No field moves that a common kind of node uses.

### Vectors that no longer grow give their unused room back

The tokens of a module, a source text and `Context::by_key`.

### Members are kept once

A C file read from the cache gives its members to the program's tag, and keeps no second copy in its `ContextRecord`.

---

## Ordered Implementation Steps

1. `Loc`, `Token`, the lexer and the readers of lines. Check: `grep -rnE '_line\b|_col\b' src/lex` finds nothing but
   `_at_line_start`.
2. Unused room, and the members.
3. `Expr` and `NamePath`.
4. `StmtDetails`, `DeclDetails`, and `Type` where it pays.
5. Measure each step; drop one that saves too little for its lines.
6. The `static_assert` on sizes, `architecture/` where it names a moved field.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/source.h`, `source.cpp`, `diag.cpp`; `src/lex/lexer.h`, `lexer.cpp`; `src/parse/ast.h`, `ast.cpp`, the parser |
| Modify | the files of `src/sema/`, `src/backend/` and `src/format/` that read a moved field or a line |
| Modify | `src/sema/c_cache.cpp`, `src/sema/c_meaning.cpp` |
| Modify | `architecture/` where it names a moved field |

## Expected Behaviour

Generated C, diagnostics, index, extract and format output are the same byte for byte.

## Verification

The comparison with the start point's compiler over `tests/run`, `tests/diagnostics`, `tests/errors` and std's tests;
`make test` for `style*`, `site*`, `project/*`, `gaps*`, `run/*`, `errors/*`, `diagnostics/*`, `docs*` and `std*`;
`make lint` of the changed sources; peak memory, instructions and CPU time of the check, with and without `--index`.

## Non-Goals

- One field for an operator's and a literal's spelling, and `Expr::name` behind a pointer: many changed lines for little,
  as measured in step 5.
- The records of C names (`CName`, `CMeaning`): other branches change them now.

## Notes

[^loc]: Eight bytes, an index into a table of files with the offset, would save about 5 MB more. It needs a table of
    all files of the process, which every place would read, and a program has files that come and go.

## Implementation Notes

Pending review:

- `NamePath::type_args` and `type_arg_types` did not go to `NameDetails`. An empty list became one pointer instead
  (`RareList`), and the same type serves the lists of types, statements, declarations, groups and initializers. A read is
  written as before, and a change says `edit()`.
- `Expr::op` stays a `std::string`. Every operator fits its inline buffer, and as a view it would save bytes that no
  block of the arena gains: an expression takes 256 bytes either way, two to a block of 512.
- `StmtDetails` holds `label`, `macro_answer`, `declared`, `results_function` and `function`; `DeclDetails` holds
  `cpu_sets`, `static_local`, `static_name`, `unseen_paste` and `unseen_paste_via`.
- `Resolver::resolve_function_body` loops over `params.edit()`, not `params`: the static analyzer takes the empty list
  for one with items and reports a null reference there.

Measured on std's tests with warm caches, release builds, medians of seven runs:

| | `bfb89076` | this branch |
|---|---|---|
| peak memory of `cove check --tests` | 156.6 MB | 119.1 MB |
| the same with `--index` | 189.3 MB | 154.1 MB |
| heap in use when `cove check --tests` ends | 138.5 MB | 105.0 MB |
| instructions of `cove check --tests` | 2,148.6 M | 2,065.1 M |
| the same with `--index` | 3,757.8 M | 3,752.5 M |

| Step | peak memory after it | instructions after it |
|---|---|---|
| places and tokens | 148.2 MB | 2,085.5 M |
| unused room and members | 138.0 MB | 2,081.2 M |
| nodes | 119.1 MB | 2,065.1 M |

Again after the rebase onto `feature/found-fixes` `2b05f647`, whose own check takes more:

| | `2b05f647` | this branch |
|---|---|---|
| peak memory of `cove check --tests` | 157.7 MB | 121.8 MB |
| the same with `--index` | 189.9 MB | 153.9 MB |
| instructions of `cove check --tests` | 2,182.6 M | 2,100.3 M |
| the same with `--index` | 3,791.9 M | 3,787.8 M |

Bytes of a node before and after: `Expr` 328 and 256, `Type` 304 and 192, `Stmt` 344 and 128, `Decl` 488 and 168,
`DeclGroup` 192 and 160, `Param` 168 and 128, `Initializer` 80 and 56, `NamePath` 112 and 80, `Token` 48 and 32. The
arena's blocks hold 512 bytes, so a size counts where one more node fits: at 256, 170 and 128 bytes.

Left out, as each saves little for its lines (estimates):

- `Expr::name` behind a pointer, with `cond`, `type` and `init`: 4.6 MB for 250 to 300 changed lines.
- One field for `Expr::op` and `Expr::text`: 1.7 MB for 126 lines.
- A place in eight bytes: 5 MB, with a table of files for the whole process.
- Tokens of 24 bytes: 2.3 MB, with a special case for the `;` that a line's end makes.
- `Module::token_marks` only for `cove fmt`: 1.2 MB.
- The file names in `CName` and `CPlace` kept once: 2 to 3 MB, in files other branches change now.
