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

---

## Implementation Notes

Each choice below was made during implementation and is pending the user's review.

- **The question asks for a value's type.** `Checker::macro_type` asks `__typeof__(<call>) *__cove_result__;` in a `__cove_value__` function rather than a typedef, so the reader of answers needed no change.
- **An answer belongs to the Cove tags it was asked with.** Two blocks may each define `struct Own { int a; }`, whose questions have one text. The second got the first block's type, also for `SAME(own)` before this plan: a false error `cannot convert 'struct Own' to 'struct Own'`. The key in `_answers` now holds the tags.
- **An unnamed struct of a question has a C spelling**, `__cove_<digest>`, by which a later question defines it from its fields. Without it, `ITEM(held.numbers, 1)`, where `numbers` is a `VECTOR(int)`, warned `unknown type name '__cove_type__'`: libclang spells such a struct by the typedef of the parser's question.
- **Array lengths are the C compiler's where the question holds a Cove tag.** A question leaves out `alignas` and bit-field widths, so `char d[sizeof(T)]` had a silently wrong length. `[:]` then takes the length from C.
- **A named tag that such a call defines has a type Cove cannot tell**, not its members, since `struct own` elsewhere would be another type and `w = v` a false error. The plan `typed-macro-declarations` replaces this.
- **One function says when the parser's answer stands**, `parsed_macro_type`: the call names nothing of Cove's, and the line of the type itself has no error. The first version read an error of the statement in the same question, `int *;`, as one of the type `PTR(int)`, and crashed on the next use (audit round 1). A macro type before `::` that is not known then is an error; it took the header's type where a block's name hides it.
- **An unnamed struct of a macro is no type argument**, `Box<PAIR(int, long)>`, for the reason Cove's own is not. It printed C that clang rejects.
- **Two warnings of `diagnostics/macro_calls` became errors**, as a block's tag is now declared in questions about values too. clang reports both, `member reference base type 'char' is not a structure or union`.
- **A block-scope enumerator** in a macro type, `BUFFER(COUNT)`, stays a type Cove cannot tell, as in a macro's value.
- **Left open:** `PTR(num) p;`, `#define PTR(T) T *`, over a Cove typedef is still no type to the parser, whose question lacks Cove's names. It is an error, as before this plan, and the spec says so. The names question of `typed-macro-declarations` declares such names.
