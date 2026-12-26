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
