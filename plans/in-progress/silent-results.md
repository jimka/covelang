# Silent wrong results — Implementation Plan

## Overview

Plan `gap-tests` gave the older known gaps test cases. Several of them give a wrong result without a word. This plan fixes these, or makes Cove say at the place that it cannot tell. Each closed gap loses its entry in `.agents/ssot/` and its case in `tests/gaps/`, and gets a normal test of the right behaviour that was seen to fail first.

Budget: 400 added lines in `src/` for all parts, comments and blank lines included. A part whose exact fix costs far more than the fault is worth gets a "cannot tell" warning. Where even that is not cheap, the gap stays and its words say that the result is silently wrong.

---

## Architecture Decisions

### An exported method's C name behind a local

Only resolution knows the scopes of locals, and only the checker and the stage that lists copies know what a method call calls. Resolution records on the module the few locals named like an `[[export]]`ed impl function (almost always none), each with the end of its scope and the deferred statements before it. After the copies are listed, the checker compares the calls and operators it met in such a module with that list. It gives the error spec 2.5 gives for `m::name`, or spec 7.12's for a deferred call.

### A deferred macro call that libclang cannot read

`Checker::check_captures` uses libclang's references, and drops them where the call has an error of its own. There the names the macro reaches (`names_through`) decide instead, as a warning that says Cove cannot tell.

### Two C tags of one name in one generic

The generated C has one struct for both. The names the generated C defines are claimed in one place (`PrintedNames::claim`), which reports the second.

### Constants of one value whose text differs

`difference` in `src/sema/c_meaning.cpp` already compares clang's expansions. Two of equal value are the same only where each stands as one operand: a single token or a parenthesized text.

### The remaining parts

- `#pragma pack` from a macro: the place that asks whether a body holds a `#pragma pack` line also asks about the macros the body names.
- A `const` anonymous member's `const` goes to the fields it gives, where the fields are collected.
- A pasted file test: a conditional line that calls a macro whose `##` can form a test's word turns the kept answer off, for headers and for a module's own lines alike.
- Unused imports read a directive's name with the lexer's `directive_name`; their own reading goes away. A file entered more than once relies on the lines before it.
- The added `case` names the enumerator by a path that means it, or is not offered.
- A dropped argument's names are resolved and get their place in the index.
- `io::temp_file` opens its file with `O_CLOEXEC`.
- A negative length from a macro, `atomic(int)` and bit-field results in extract, and `[?]` for an untold length.

---

## Ordered Implementation Steps

One commit per root, in the order above. Each step: write the test, see it fail on the start point's compiler, fix, see it pass, remove the entry and the case.

---

## Expected Behaviour

The cases of `tests/gaps/` named here show today's behaviour. What should happen:

| Case | Expected |
|---|---|
| `exported-method-hidden-by-a-callable-local`, `-by-a-local`, `exported-trait-function-hidden-by-a-local` | an error at the call that names the local |
| `later-name-of-a-macro-over-a-type-parameter` | a warning at the later declaration |
| `distinct-tags-of-one-name` | an error |
| `macro-of-two-readings` | a warning at `y::TWO` |
| `pack-pragma-from-a-macro` | the size is untold, so the `[[exact]]` argument is reported |
| `const-anonymous-member` | an error at the write |
| `header-test-that-a-paste-forms`, `file-test-that-a-paste-forms` | the new file is noticed |
| `comment-before-directive-name`, `later-entry-under-another-macro` | no warning |
| `added-case-after-local-enumerator` | the added case names `Color`'s `BLUE`, or no action |
| `argument-the-expansion-drops` | references and rename see the name |
| `temp-file-reaches-a-child` | close-on-exec |
| `negative-macro-length` | an error from `cove check` |

Correct code beside each keeps compiling without a new message.

---

## Verification

Targeted: `gaps*`, `style*`, `site*`, `project/*`, `run/*`, `errors/*`, `diagnostics/*`, `docs*`, `api*`, `std*`, `make lint`. Generated C, diagnostics and index of all test programs and of std are compared with the start point's compiler.

## Non-Goals

- Vectors of two lane types, a language rule for the user.
- What `feature/found-fixes` changes.
