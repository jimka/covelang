# User Documentation of the Second Review's Fixes — Implementation Plan

## Overview

The branches from `cove-sizes-in-enums` to `found-fixes` changed what Cove reports, how it builds and what the editor does. Each change updated the spec, `architecture/` and `.agents/ssot/`. The pages for users of Cove were left for the end. This plan brings those pages up to date and records two known gaps.

Nothing in `src/`, `lib/`, `research/` or `CLAUDE.md` changes.

## Architecture Decisions

- **A page changes only where its reader needs it.** The spec states a rule, the rationale gives its reason, and other pages link to them. A change that only makes a wrong answer right needs no text.
- **Behaviour is checked with the built compiler,** not taken from the plans.
- **No new absolute memory figures.** A later branch lowers the compiler's memory further, so a figure that no longer holds is removed. Times that are kept are measured again.

## Ordered Implementation Steps

1. Reproduce the two gaps, find the cause of each, and add an entry with a case for each.
2. `docs/rationale/`: the errors for operands, pointer comparisons and lane types; `[[inline]]` in copies; C structs that two modules read otherwise; figures of time and memory.
3. `docs/from-c.md`: the forms that ported C meets.
4. `docs/build/`, `docs/editors/`, the tour, `docs/std/`, `docs/conventions.md` and the README, where a statement is wrong or missing.

## Verification

- `make test ONLY='docs* site* style* gaps* api* tools*'`.
- Every new code block is compiled.
- `python3 tools/docs/prose_check.py --before` on each rewritten page.
- One audit by a reader who knows C but not Cove.

## Non-Goals

- Faults found in the compiler or the spec: they are reported, not mended here.

## Implementation Notes

Choices of the implementation, pending the user's review:

- **No text for changes that only make an answer right or an error earlier,** such as the nesting limit, the names that a deferred macro uses, exported names that a local hides and a parenthesised method name. The spec has their rules, and the errors explain themselves.
- **Huge pages have no text.** A user can neither choose them nor see them but in the speed.
- **The gain from sharing header parts is a ratio** in `docs/rationale/c-headers.md`, as the times and memory given there no longer held.
- **One gap had an entry without a case,** a call of what a macro expands to. The other, a `#` reached through a macro passed as an argument, had neither. It is wider than the size of a string: a Cove variable's text is its C name, and the length Cove gives an array sized by such a text can pass the array's end.
- **The audit's one round** found one wrong statement, that `nullptr` is valid under `<`, and seven unclear ones, all changed.
- **Times** are medians of 5 to 25 runs of a release build on WSL2 with 24 threads, some beside other work.
