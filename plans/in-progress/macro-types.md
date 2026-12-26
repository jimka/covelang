# Macro Types over Cove's Names — Implementation Plan

## Overview

A C macro call can name a type, as `BUFFER(8) b;` does. Today Cove takes such a type from the parser's question, which is asked before Cove's own names have types, and it takes the unnamed structs of two questions for one. After this plan each call has the type C gives it, also where its arguments or its expansion name Cove's types and constants. Where C rejects the call, Cove says that it cannot tell the type, and why.

This is steps 1 and 2 of the first `typed-macro-declarations` plan, split off on 2026-12-26 because they can be merged alone. The names that a macro call declares are what is left in that plan, which depends on this one. The first attempt at both is commit 3695793e. Start from `feature/run-cache-pruning`.

**Size budget (hard), `src/`:** at most **130** added lines, and at most **105** more added than removed, measured after each step with `git diff --stat feature/run-cache-pruning -- src`.

---

## Wrong Results Today

| Program | Today | Right |
|---|---|---|
| `struct S1 { BUFFER(8) b; }` and `struct S2 { BUFFER(16) b; }`, slices of `b.bytes` | lengths 8 and 8, silent | 8 and 16 |
| `PAIR(int, long) a; BUFFER(8) b;` as fields, `b.bytes` | false error `'__cove_type__' has no member named 'bytes'` | the member |
| `EMB(struct Node) w; w.d[:].len`, where `EMB(T)` holds an array of `sizeof(struct { T x; int y; })` | 1, silent | the size C has |
| `BUFFER(L)` with a `constexpr` local `L`; `PAIR(num, int)` with a local typedef `num` | false error `'struct <anonymous>' has no member named …` | the members |
| `BUF(foo) b;`, where `BUF` pastes `foo##_x` and a block's typedef `foo_x` hides the header's | the header's type, silent | the block's |

---

## Architecture Decisions

### A tag of a question belongs to that question

libclang gives the unnamed structs of two questions the same identity, since both questions have the same file name and line. The digest of the question, which `ask` already computes, becomes part of the key of such a tag. The same holds for a named tag that a question defines inside a function, where C gives each function its own.

### A type call is asked again when it names something of Cove's

The parser asks about `VEC(int)` without knowing Cove's names. Its answer stands when the call names nothing of Cove's and libclang reports no error. Otherwise the checker asks `typedef <call> __cove_type__` again through `MacroQuestion`, with stand-ins for the names. The parser's answer then says only that the call is a type.

The names are found by `note_expansion_locals`, which already finds them for a macro's value, so that the rule for names formed by `##` (`note_hiding_locals`) holds for types too.

The question stands in a function, whose locals may hide a header's names. A call that defines a named tag, `NAMED(inner, long)`, is asked at file scope instead, where its tag is the one that other code names. The plan `typed-macro-declarations` gives such a tag its scope.

### Changed rules and their readers

| Rule | Readers | Now |
|---|---|---|
| "`Type::macro_answer->type` is the type of a macro type" | `lower_type` in `check_type.cpp`, `late_type` in `lookup.cpp` | `Checker::macro_type` answers; `late_type` reports a problem where the parser's answer is not C's |

---

## Ordered Implementation Steps

1. **Tags of a question.** `src/sema/c_headers.cpp`: keep the digest in `_question_digest` while the answer is read, and add it to `tag_key`. Check: rows 1 and 2.
2. **Macro types over Cove's names.** `src/sema/resolve.cpp`, `check_macros.cpp`, `check_type.cpp`, `lookup.cpp`, `src/parse/ast.h`. Check: rows 3 to 5.
3. **Tests and documents.** `tests/run/macro_type_shapes/`; `docs/spec/2-modules.md`, the rule for a macro type; `architecture/`, stages 3, 4 and 6; `.agents/ssot/macro-calls.md`.

---

## Verification

- `make test ONLY='run/macro* diagnostics/macro* diagnostics/c_name_hidden_by_local diagnostics/unknown_reasons errors/macro* project/test_query project/test_extract project/test_vscode'`
- Compare the generated C, the diagnostics and the index of every program in `tests/run`, `tests/diagnostics` and `tests/errors` with the base's release build. Prove each new error with the C compiler.

---

## Non-Goals

- Names that a macro call declares, and the scope of a tag that a macro type declares: plan `typed-macro-declarations`.
- Two uses of one macro type with the same text, `VEC(int) a; VEC(int) b;`, stay one type to Cove. This is a listed gap.
- A macro that names a Cove function or variable in its own body, where no stand-in can be written, stays a type Cove cannot tell.
