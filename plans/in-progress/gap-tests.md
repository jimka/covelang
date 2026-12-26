# Gap Tests — Implementation Plan

## Overview

The known gaps of `.agents/ssot/` are statements about what the compiler, std and the editor do today. Nothing checks them, so an entry can become wrong unseen. This plan gives each entry that can be shown by a program a case that shows it, in `tests/gaps/`, and corrects the entries that no longer hold. No gap is fixed. Budget: no line in `src/`; at most 200 lines for the runner, `tests/gaps.py`, and 25 in `tests/run.sh`.

---

## Architecture Decisions

### One file of cases per area

`tests/gaps/<area>.txt` holds the cases of `.agents/ssot/<area>.md`, so a case's file name tells its entry's file. A case is a name, the files it needs, and commands with what each prints and its exit status when that is not 0:

```text
== volatile-receiver
-- main.cove
<the program>
$ cove check main.cove
$ cove build main.cove
main.cove:13:18: warning: passing 'volatile ...
```

Every kind of gap fits: a check that prints nothing beside a build that fails, a false error, a "cannot tell" warning, a poor message, generated C that a `grep` shows, a program's wrong output, an index line or a query's answer. Output is compared whole, so that a new diagnostic shows, but for the source lines under a diagnostic; `...` stands for any text.

`tests/run`, `tests/diagnostics` and `tests/errors` stay as they are: their tests say what is right, and a directory per case is too much for some hundred cases that each hold a few lines.

### The entry names its cases

An entry names a case as `` (`gap:volatile-receiver`) `` after the words it shows. The check `gaps/names` compares the names of both sides in both directions. A case that fails prints the entry's line and says to remove it, with the case, when the gap is closed.

### One check per area

`tests/run.sh` starts `gaps/<area>`, class `light`, for each file, one case after another in it, so `make test` runs the areas at the same time and the result cache keeps each.

## Ordered Implementation Steps

1. Count and group the entries.
2. `tests/gaps.py`, its checks in `tests/run.sh`, the description in `tests/CLAUDE.md` and `.agents/ssot/README.md`, with the first two areas, `const-methods` and `conversions`.
3. The other compiler areas, then std, then the editor.
4. Measure the time and memory that the checks add.

## Expected Behaviour

| Change | Result |
|---|---|
| a gap is closed | `FAIL gaps/<area>`, with the entry, what to remove, and the difference |
| an entry with a case is removed, the case stays | `FAIL gaps/names`, naming the case |
| a case is removed, its entry stays | `FAIL gaps/names`, naming the entry's file |
| a message's words change | `FAIL gaps/<area>`; `python3 tests/gaps.py <cove> <file> --write` writes the new output |

## Files to Create / Modify / Delete

| File | Action |
|---|---|
| `tests/gaps.py`, `tests/gaps/*.txt` | create |
| `tests/run.sh`, `tests/CLAUDE.md`, `.agents/ssot/*.md` | modify |
| `Dockerfile`, `.dockerignore` | modify: the test stage reads `.agents/ssot/` |

## Non-Goals

- Fixing a gap.
- A case for what a program cannot show: other hardware, a race, another program's fault, a measurement, a missing feature, a choice of taste.
- The entries of the six faults that `feature/found-fixes` fixes.

---

## Implementation Notes

The choices below are this plan's, pending the user's review, not decisions of the user.

- **Count.** 309 cases in 61 files. 204 of the 340 entries that are left name at least one; the others state a measurement, a missing feature, a race, another machine or an editor's behaviour, or were not tried, which the entries do not say.
- **Class.** The plan gave `gaps/<area>` the class `light`. A sanitized cove takes up to 1,190 MB of private memory there (`unused-imports`; `checked-names` 790, `preprocessor` 730), so the class is `wide`, whose peak on a release cove is the same 300 MB; the most there is 200 MB. `gaps/names` stays `light`.
- **Time.** `make test ONLY='gaps/*' FRESH=1` takes 8 s, 66 s of CPU time, on the release cove with other work on the machine; one after another the areas take 32 s, and 110 s on the sanitized cove. The result cache answers later runs while cove, `lib/` and the area stay the same. Every area's inputs hold `lib/`, so a change there runs all of them.
- **Outputs.** The places in the C compiler's messages lose their columns, and a build whose several C files fail uses `-j 1`, since the files' messages come in the order they end. The cases hold for x86-64 and, cross-built and run under QEMU, AArch64; two that did not were rewritten.
- **Budget.** `tests/gaps.py` has 200 lines, the budget; `tests/run.sh` adds 26 and drops 3, one line of it past the 25 for the comment on the memory classes.
- **The faults of `feature/found-fixes`.** The entries of `conversions.md` on a macro taken apart and on `?:`, and the words of `vector-types.md` on a vector as a condition, have no case, as that branch closes them.
- **Audit.** Three rounds, the last one full. It found cases that hold on one architecture only, cases that did not show their words, a wrong entry on matrix operators in enum values, and cases of faults another branch fixes. All are fixed; the last two, `column-after-latin-1` and `impl-on-an-instance-a-copy-cannot-hold`, after the third round, so no reviewer has read their new form.
