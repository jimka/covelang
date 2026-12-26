# Diagnostics as Records — Implementation Plan

## Overview

[src/support/diag.cpp](../../src/support/diag.cpp) decides with 15 globals whether a diagnostic is printed, held back,
postponed or dropped, and a note finds out from two of them what became of the diagnostic before it. `Program` keeps
diagnostics that wait for a later stage in two more shapes. After this plan a diagnostic is one value, `Diagnostic`,
and what happens to it is decided by whoever opened the list or the report it goes to. This is section 3.5 of
[research/compiler-review.md](../../research/compiler-review.md).

Budget: at most 260 added lines in `src/`, comments included, and fewer lines in `src/` at the end than at the start.

---

## Architecture Decisions

### Where it belongs

`src/support/diag.cpp` stays the one place that prints and counts. `error`, `warning`, `note`, `fix` and `fatal` keep
their signatures, so that their several hundred calls stay as they are; each makes a `Diagnostic` and gives it to
`report_diagnostic`.[^signatures]

### The parts

| Part | Is | Replaces |
|---|---|---|
| `Diagnostic` | severity, place, message, its notes and fixes | `PostponedDiagnostic`, which held a function pointer; the tuple of `placed_diagnostics` |
| `DiagnosticScope` | while it lives, a list of its owner's takes the diagnostics at the places it covers; scopes nest | `Postponement`, `postpone_diagnostics`, `g_postponed`, `g_postponed_last` |
| `DiagnosticReport` | while it lives, what no scope takes goes to it: it drops repeated ones, counts, prints or holds the text; reports nest | every other global; `set_diagnostics_quiet`, `take_held_diagnostics`, `forget_reported_errors` |

A report prints each diagnostic when it comes, so the order beside clang's output stays, and an error that ends cove
early follows what was found before it. A list keeps values, and their text is only put together when a report prints
them.

### Who opens what

| Owner | Opens | And then |
|---|---|---|
| `main` | a report on stderr | |
| a check of `cove query`, in its child process | a report that holds its text | sends the text to the query |
| `query_builds`, `ModuleNames` | a report whose text nobody reads | drops it, with its counts |
| a macro argument tried by a role (`Parser::parses_as`) | a scope | drops the list |
| an argument bound for a callee nothing declares | a scope | drops the list |
| `cove fmt`'s safety check | a scope | drops it; any error in it fails the check |
| a member that printing settles (`postponed_members`) | a scope | reports the list where C leaves it a member |

`placed_diagnostics` holds `Diagnostic` values that wait for where their constant is placed.

### The one global left

A `thread_local` pointer to the innermost report stays, since the reporting functions take no report. The objects
that set it put the outer one back when they end, so a nested use disturbs nothing.

### What stays a store of its own

`Module::name_findings` holds facts about names, not diagnostics: the index and the checker read and remove them, and
their messages need questions to libclang that are asked only when they are reported.

---

## Public API

```cpp
enum class Severity : uint8_t { Error, Warning, Note, Fix };
struct Diagnostic { Severity severity; Loc loc; std::string message; std::string path; std::vector<Diagnostic> notes; };
void report_diagnostic(Diagnostic diagnostic);
class DiagnosticScope { DiagnosticScope(std::vector<Diagnostic> &list, const Loc &from, const Loc &to); /* … */ };
class DiagnosticReport { explicit DiagnosticReport(std::string *held = nullptr); /* … */ };
std::string stopping_error();  // by value
```

---

## Ordered Implementation Steps

1. A test in `tests/project/test_query.sh` for the bug below, seen to fail.
2. Rewrite `src/support/diag.h` and `diag.cpp`, and move every user in the table over in the same commit.
3. Update `architecture/` and `.agents/ssot/` where they name what went away.
4. Compare with the start point's compiler, measure, lint, audit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/diag.h`, `src/support/diag.cpp`, `src/program.h`, `src/main.cpp` |
| Modify | `src/parse/parse_expr.cpp`, `src/format/format.cpp`, `src/backend/emit_c.cpp` |
| Modify | `src/sema/check.cpp`, `check_expr.cpp`, `check_inline.cpp`, `resolve.cpp`, `module_names.cpp`, `libclang.cpp` |
| Modify | `tests/project/test_query.sh`, `architecture/`, `.agents/ssot/` |

---

## Expected Behaviour

Every diagnostic, count and exit status stays the same, but for one bug that the shared state causes: `cove query` of
a project walks its test files first, and an error of that walk, as two links to one directory, is counted in each
check after it. The program's own check then takes itself for one with errors and does not settle its macro calls.

| Project | Query | Today | Wanted |
|---|---|---|---|
| two links to one directory, and `ID(foo)` for a C function `foo` that a macro `foo` hides | `refs foo` | no declaration named 'foo' | the use in `ID(foo)` |

---

## Non-Goals

- Signatures of the reporting functions, and any change of the order of diagnostics.

---

## Implementation Notes

- **A note without a place stands alone.** The plan had every note belong to the diagnostic before it. `cove fmt` also
  reports a file it does not format with a note that follows nothing, which the first version dropped
  (`tests/project/test_fmt.sh` failed, and the audit found it). A note with a place, and a fix, belong to what comes
  before them; a note without one is a diagnostic of its own.
- **Three rules differ from the start point where no program was found that shows it.** What an inner scope does not
  cover goes to the scope around it, where the inner one replaced the outer. An error that stops its stage is kept as
  the stopping error also inside a scope that does not cover it. One that repeats an earlier error takes that one's
  place in the order.
- **Repeated errors are known by their printed first line**, one set for places in Cove files and in C headers, in
  place of a set for each keyed by offset and by line.
- **Checked against the start point's compiler:** `emit`, `check` in four forms, `query`, `fmt --check`, `deps` and
  `--extract` over the 607 programs of tests/run, tests/errors and tests/diagnostics, and 6,200 damaged copies of
  them: no line differs. A check of std's tests takes 2.150 billion instructions before and after, its index 3.749,
  with 156 and 188 MB at the peak.
- **A query's held text is still lost when libclang cannot be loaded in its check**, as before: only that error is
  printed.

---

## Notes

[^signatures]: Two other branches change files with most of the calls at the same time. A report passed as a parameter
    would remove the last global, and touch about 500 calls.
