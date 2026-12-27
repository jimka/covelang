# Small fixes of the third review

## Overview

Fixes the findings B3 to B7, F2, F3 and F4 of [`research/compiler-review-3.md`](../../research/compiler-review-3.md), and removes the outdated figures of `.agents/ssot/supported-c.md`. The user decided it on 2026-12-27: "Yes, fix all of them and merge when the tests pass". Everything else here is a plan choice.

**Budget:** 80 added lines in `src/`, and fewer lines than before over the whole branch if F2 allows it.

## Architecture Decisions

Each fix goes where the fact is first known.

- **B3** (`src/format/format.cpp`): a token that joins the `}` that cove fmt adds records that brace's column, so a later line that aligned with the token follows the brace.
- **B4** (`src/sema/collect.cpp`): Cove makes `struct X` and `X` one type name with one symbol (spec 7.1, "Tags"). Impls, `Self`, type arguments and the generated C all read that symbol, so a qualifier that only the bare name has would need a second kind of name in each. The typedef is therefore an error when it has qualifiers or attributes. In a header, and in a block, the typedef is a name of its own and keeps its qualifier.
- **B5** (`src/sema/check_type.cpp`): errors in `decl_type`, where `auto` takes its type. One test, `is_bit_field`, serves `auto`, `typeof`, `&`, `sizeof` and extraction. clang rejects only a member itself, in parentheses or not: `+f.a`, a comma, a conditional and an assignment are values.
- **B6** (`src/sema/resolve.cpp`): a `'` directly after a digit or letter separates digits.
- **B7** (`src/parse/parser.cpp`): `at_type_name_start` has asked whether the path names a type, so it asks only for the `::` after the arguments.
- **F2**: `Symbol::decl` is the one declaration; `Symbol::definition` is that declaration when it has a body or an initializer.
- **F3** (`src/parse/ast.h`): `Expr::op` is a view of the source or of a literal, as `Token::text` is.
- **F4** (`src/sema/check_constant.cpp`): values kept by copy as well.

## Ordered Implementation Steps

One commit per finding: the failing test first, then the fix.

## Implementation Notes

- **B4** has a sibling, fixed in a commit of its own: a tag's `[[export]]` name was lost where `struct X;` or `typedef struct X X;` came before the definition.
- **B5**: the name in its own initializer is reported where it is read (`used_name_type`), not in `decl_type`, which the questions to libclang about a macro also ask about a local that only shares a member's name. A name in an argument of a macro's expansion is never judged (`Expr::in_expansion`): the expansion may declare it, as `({ int i = 0; … })` does.
- **B6** reads the tokens of `c_tokens`, which removes a scanner instead of adding a rule to it.
- **Budget:** the branch adds more than 80 lines, as F2 and F3 change lines in place; its net growth is far below 80.

## Verification

- Targeted tests per commit; generated C, diagnostics and index of `tests/run`, `tests/diagnostics` and `tests/errors` compared with c263577d's compiler.
- F3 also under the sanitized build, as a view must not outlive its text.
- The times of B7 and F4, and the peak heap and instructions of F3.
- `make lint` and one audit.
