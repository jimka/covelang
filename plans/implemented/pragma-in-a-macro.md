---
depends-on: [macro-type-question]
---

# A Macro's Pragma Does Not Reach the Questions about Other Macros — Implementation Plan

## Overview

A C header with `#define A_PACK _Pragma("pack(push, 1)")` makes Cove read `#define PAIR_SIZE sizeof(struct { char a; int b; })` as 5 instead of 8. Correct programs are rejected and wrong ones pass `cove check` without a message. It is the known gap `gap:macro-with-a-pragma-for-later-macros`.

Cove asks libclang about all object-like macros of a C file in one parse. For each macro it writes a few declarations after the headers, called probes here. `_Pragma` in a macro's text takes effect where a probe expands the macro, and stays in effect for the probes after it.

The user decided only that Cove no longer gets the size of a struct wrong because of another macro in the same header. The rest of this plan is plan choices. The change is in [c_macros.cpp:71](../src/sema/c_macros.cpp#L71) (`probed_macros`) and [c_macros.cpp:103](../src/sema/c_macros.cpp#L103) (`probe_text`).

**Size budget (hard): `src/` grows by at most 15 lines net,** comments and blank lines included. If the change does not fit, stop and report.

---

## Architecture Decisions

### Ask about the macros that may hold a pragma last

`probed_macros` already decides which macros are asked about and in which order. It puts those whose expansion may hold a pragma after all others. No pragma of a macro's text then stands before a question about a macro without one. This holds for every pragma: `pack`, `push_macro` and `pop_macro`, `clang attribute push`, `clang diagnostic`, `GCC poison`.[^other-ways]

A macro may hold a pragma when its text

- uses `_Pragma`, or `__pragma`, its form under `-fms-extensions`;
- uses a macro that may hold one;
- pastes tokens with `##`, as the pasted name may be such a macro's.

The names come from `MacroShape::uses` and `MacroShape::pastes`, of every definition of the macro.

| Macro | May hold a pragma |
|---|---|
| `_Pragma("pack(1)")` | yes |
| `DO(pack(1))` with `#define DO(x) _Pragma(#x)` | yes |
| `DIAG(push)` with `#define DIAG(x) DIAG_##x` | yes |
| `sizeof(struct { char a; int b; })` | no |

Being asked last changes no answer, so a macro wrongly taken for one with a pragma costs nothing.

### Restore the packing after each of them

Between the macros that may hold a pragma, the packing is saved and restored:

```c
#pragma pack(push, __cove)
#pragma pack(push)
#pragma pack(push)
#ifdef A_PACK
…
#endif
#pragma pack(pop, __cove)
```

`pack(pop, __cove)` removes every slot above the one named `__cove`, and that one, and gives back its packing. This covers a text that pushes, one that sets, `pack(1)`, and one that resets, `pack()`. The two slots without a name are for a text that pops, `pack(pop)`: each macro is expanded at most three times, and each pop takes one of Cove's three slots instead of one that the header left.

The packing that a header leaves in effect at its end stays in effect for all probes, as it does for the program's own code.

### Questions about calls need no change

A question about a macro's call ([c_questions.cpp](../src/sema/c_questions.cpp)) has a parse of its own. The text of several calls stands together only in the questions that ask for the expansion as text, which no pragma changes.

---

## Internal Structure

In `probed_macros`, before the batch is returned:

```cpp
std::set<std::string> pragmas{"_Pragma", "__pragma"};  // and each macro that may expand to one

for (size_t met = 0; met != pragmas.size();) {
    met = pragmas.size();

    for (const auto &[_, name, shape] : definitions) {
        if (!shape.pastes.empty() || std::ranges::any_of(shape.uses, [&](auto &use) { return pragmas.contains(use); })) {
            pragmas.insert(name);
        }
    }
}
```

`ProbedMacro` gets a field `pragma`, and `std::ranges::stable_partition` puts the macros with it last.

---

## Ordered Implementation Steps

1. Write the failing tests of _Expected Behaviour_ and see each fail for its reason.
2. Order the batch in `probed_macros`, and add `ProbedMacro::pragma` in [c_reader.h:112](../src/sema/c_reader.h#L112).
3. Write the packing pragmas in `probe_text`, and say in both doc comments what is written and why.
4. Narrow the gap: the entry in `.agents/ssot/macro-calls.md` and the case in `tests/gaps/macro-calls.txt`. Add the plan choices there.
5. Update `architecture/6-c-headers.md`, _How the macros of headers are read_.
6. Run the checks of _Verification_.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/run/macro_pragmas/main.cove`, `expected.txt`, its modules and headers |
| Create | `tests/diagnostics/macro_pragma_sizes/main.cove`, `expected.txt`, `pack.h` |
| Modify | `src/sema/c_macros.cpp` |
| Modify | `src/sema/c_reader.h` |
| Modify | `tests/gaps/macro-calls.txt` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `architecture/6-c-headers.md` |

---

## Expected Behaviour

`int *p = SIZE - 8;` compiles only where Cove knows that `SIZE` is 8: C takes an integer constant 0 as a null pointer. The run test uses this form, so it fails wherever Cove has another size.

| Header | Another macro | Size asked | Right | Today |
|---|---|---|---|---|
| packing 8 | `_Pragma("pack(push, 1)")`, or `pack(1)`, or through `DO(…)` or `DIAG(…)` | `struct { char a; int b; }` | 8 | 5 |
| ends with `#pragma pack(push, 2)` | `_Pragma("pack()")` | same | 6 | 8 |
| ends with `#pragma pack(push, 2)` | `_Pragma("pack(pop)")` | same | 6 | 8 |
| `LEVEL` is an exported array, was `1` when pushed | `_Pragma("pop_macro(\"LEVEL\")")` | `LEVEL[0]` | the array | `1` |

Each is also asked where the asked macro may itself hold a pragma, but for `pop_macro`, which stays a gap there. `tests/diagnostics/macro_pragma_sizes` checks the other side: `int *wrong = PAIR_SIZE - 5;` is an error.

---

## Verification

- `make test ONLY='run/* errors/* diagnostics/* gaps/* project/test_c_* project/*cache* project/*index* project/test_vscode*'`; once at the end, `make test-checked ONLY='run/macro_* run/c_* diagnostics/macro_* gaps/* project/test_c_* project/*cache*'` and `make lint`.
- Time and memory of `cove check` with an empty cache, in turns, against 5717838bf and 6b1ed149f: a file that imports `std::text::simdutf`, and one that imports seven C headers. Report if the time against 6b1ed149f grows by more than 5 %.
- `git diff --numstat 5717838bf -- src` shows at most 15 lines more added than removed.

---

## Documentation Impact

`architecture/6-c-headers.md`, _How the macros of headers are read_, and `.agents/ssot/macro-calls.md`. The spec already says that a macro has the value C gives it.

---

## Non-Goals

- **Pragmas other than `pack` between two macros that both may hold one,** such as `pop_macro` in one and a macro it restores in the other. They stay in the gap, narrowed.
- **A pragma that a macro's call leaves in effect in the program,** as `PACK_BEGIN` on a line of a function. Each question is asked after the headers, not at the call's place.

---

## Implementation Notes

- **The macros keep their order; only the packing is guarded** (found by the review). Asking about the macros that may hold a pragma last takes the tags and enumerators that they define from the macros now asked before them. With `#define A_OWN struct own { …_Pragma(…)… }` and `#define B_SIZE sizeof(struct own)`, `cove check` no longer knew `B_SIZE`, so it accepted a wrong `int *p = B_SIZE - 5;`. With the packing guarded around every macro that may hold a pragma, the order is not needed for the sizes that the user asked for. The pragmas that the order would also have kept back, such as `pop_macro`, stay in the gap.
- **A header's macro `push` or `pop` is undefined around the guard's lines** (found by the review): clang expands macros in `#pragma pack(push)`, so `#define push 1` made it `pack(1)`. `macro_pragma_sizes` has such a header, `named.h`.
- **Two slots without a name, not three,** are pushed after the one named `__cove`. With the named one they are three, one for each expansion.
- **One new false error is accepted, as a gap with a case,** `macro-that-pops-the-packing-of-its-header`: a header that leaves a `pack(push, …)` open, with a macro that pops it and pushes it again.
- **One new false warning is accepted, as a gap with a case,** `macro-named-pop-with-several-definitions`: the guard's `#undef` and `pop_macro` keep Cove from telling which definition of a header's own `push` or `pop` is in effect.
- **Two kinds of pop still reach the later sizes,** each a gap with a case: several `pack(pop)` in one macro, and `pack(pop, <label>)` of a label that the header leaves pushed. They take more than Cove's slots.
- **Only a macro that the questions expand is guarded:** an object-like one with balanced brackets.
- **The second Non-Goal is a known gap** with a case, `macro-whose-use-leaves-a-pragma`: `cove check` says nothing about it. It is older than this plan.
- **All tests are in `tests/diagnostics/macro_pragma_sizes`,** none in `tests/run`: the run tests compile with `-Werror`, and clang warns about `SIZE - 8` as a null pointer and about a header that leaves a packing. Each module there has errors at its wrong sizes only. With the compiler before the change, the errors stood at the right sizes instead.
- **The example of a macro that needs its own pragma** was wrong in the plan's footnote: clang takes the packing of a struct from where the struct starts, so only a struct inside another gets it. `narrow.h` has `PACKED_SIZE` for it.

---

## Notes

[^other-ways]: Guarding every macro with `#pragma pack` closes only `pack` and costs two lines for each of a header's macros. `#define _Pragma(x)` after the headers would drop every pragma, but also those that a macro's own struct needs, `struct { _Pragma("pack(push, 1)") struct { char a; int b; } in; }`, and so give that one a wrong size.
