---
depends-on: [editor-accuracy-debugger]
budget: 35 net code lines in src/ by the Verification formula (about 60 with comments and blank lines)
---

# Line Mapping Backwards — Implementation Plan

## Overview

Inside a statement, the generated C maps back to Cove lines through line marks that `CWriter::write` turns into newlines, forwards only ([src/backend/c_statements.cpp:428](../src/backend/c_statements.cpp#L428)). Where C prints a later line's code first, everything after it maps late. Examples are a method chain over three lines, whose calls C prints outermost first, a destructuring's targets, printed after its call, and a struct body inside an expression, which C prints on more lines than written.

This plan lets a mark go backwards with a `#line` directive: `\n#line N "file"\n`. The one place C forbids a directive is inside a macro call's arguments (C23 6.10.5p11), so inside a call whose callee is a macro the marks stay forwards only, as now. It closes report group 16. The changes are in `src/backend/c_statements.cpp`, `src/backend/c_printer.cpp`, `src/backend/instances.h` and `src/backend/emit_c.cpp`.

**Budget:** 35 net code lines in `src/` by the Verification formula, about 60 with comments and blank lines. The estimate is about 28.[^budget]

---

## Architecture Decisions

### A mark that goes backwards writes a `#line`

`CWriter::write` keeps its forward padding. For a mark whose line is below the current one, it writes `\n#line <line> "<file>"\n` with the file `sync` last named (`_file`, `escape_path`), and sets `_line`. The precedent is `CWriter::sync` ([src/backend/c_statements.cpp:452](../src/backend/c_statements.cpp#L452)), which writes the same directive between statements. Marks need no file of their own: a statement is in one file.[^why-line]

### Inside a macro call, marks stay forwards only

A second mark kind, the forward mark (`FORWARD_MARK_START`, `"\n\x02"`), is padded forwards and never writes a directive. `forward_marks(text)` turns every mark of `text` into a forward mark.

`call_text` ([src/backend/c_printer.cpp:374](../src/backend/c_printer.cpp#L374)) applies `forward_marks` to the whole call, from the callee's first character to the `)`, when the call may be a macro's invocation (`expands_as_macro`):

- the emitted callee, without marks, ends in an identifier the program's C files define as a macro, `Program::c_macros`, which holds the headers' macros, the module's own `#define`s and the built-in and command-line macros; or
- the callee, after parentheses, is a name that resolution bound to nothing, which only the C compiler knows.

The rule reads the emitted spelling, which is what the preprocessor sees. A Cove function's call prints its mangled name, so a Cove `max` beside a header macro `max` keeps backward marks.[^region]

The span covers the callee too, so no directive comes between a macro's name and its `(`. `Instances` gains a reference to `Program::c_macros`, as it holds the program's mocks already ([src/backend/instances.h:41](../src/backend/instances.h#L41)).

---

## Internal Structure

```cpp
// c_statements.cpp
constexpr std::string_view FORWARD_MARK_START = "\n\x02";   // padded forwards only, inside a macro call

void CWriter::write(std::string_view text) {
    while (true) {
        size_t mark = std::min(text.find(MARK_START), text.find(FORWARD_MARK_START));
        // … plain text as now …
        bool forward_only = text.substr(mark).starts_with(FORWARD_MARK_START);
        // … read the line number as now …
        if (_file != nullptr && line > _line) {
            _out.append(line - _line, '\n');
            _line = line;
        } else if (_file != nullptr && line < _line && !forward_only) {
            _out += "\n#line " + std::to_string(line) + " \"" + escape_path(_file->path) + "\"\n";
            _line = line;
        }
    }
}
```

`without_marks` removes both kinds. Both kinds share `MARK_END`.

| Statement (lines 10-12) | C printed | Mapping |
|---|---|---|
| `h.note(__LINE__)` / `.note(__LINE__)` / `.note(__LINE__);` | `Holder__note(Holder__note(Holder__note(&h, …` | `#line 11` and `#line 10` before the inner calls, then newlines: the values print 10, 11, 12 |
| `SAME(h.note(__LINE__)` / `.note(__LINE__))` (lines 10-11) | inside `SAME(…)` | forward only: both values print 11, as today |
| `show("struct body", (int)sizeof(struct { int a; int b; }), __LINE__);` on line 10 | the body on three lines | `#line 10` after the body: `__LINE__` is 10 |

---

## Ordered Implementation Steps

1. **`src/backend/c_statements.cpp`.**
    - Add `FORWARD_MARK_START` beside `MARK_START` (line 19), with a doc comment.
    - Add `forward_marks(std::string text)`, which replaces each `MARK_START` with `FORWARD_MARK_START`.
    - Update `without_marks` (lines 417-425) and `CWriter::write` (lines 428-450) as Internal Structure shows. Replace the comment "Forwards only, and by newlines, …" with one that says the backward `#line` is written except inside a macro call, where C leaves a directive undefined.
    - Check: `grep -n 'FORWARD_MARK_START' src/backend/c_statements.cpp` shows the constant and its three uses.
2. **`src/backend/c_printer.h`.** Declare `forward_marks` beside `line_mark` (line 25), with its doc comment.
3. **`src/backend/instances.h`, `src/backend/emit_c.cpp`.** `Instances(TypeTable &, const ImplTable &, Mocks &, const std::unordered_set<std::string> &c_macros)` and a public `const std::unordered_set<std::string> &c_macros;` with a doc comment. `emit_c.cpp:1178` passes `program.c_macros`.
4. **`src/backend/c_printer.cpp`.**
    - Add `expands_as_macro(const Expr *call, const std::string &callee)`, by the decision's two conditions. The trailing identifier of `without_marks(callee)` is its last run of `[A-Za-z0-9_]` characters, when the text ends in one. An unbound name is a `Name` (`strip_parens(call->lhs)`) with a null `name.sym`, `name.local == LocalRef{}` and a null `name.c_decl`.
    - In `call_text`, apply `forward_marks` to `out + ")"` when it holds, before `check_site_text`.
    - Check: the generated C of `tests/run/multiline_mapping` holds `#line` lines inside `main`'s statements, and none between `SAME(` and its `)`.
5. **`tests/run/multiline_mapping/main.cove` and `expected.txt`.** Add the three rows of Internal Structure. Give `Holder` a `Holder *note(int line)` that prints `chain <line>` and returns `self`, and call it on a `Holder h`. A destructuring's targets hold no `__LINE__` to observe, so they get no row; the gdb check below covers them.
6. **Documents.** Spec 7.4 (line 695): inside a statement the C is padded with newlines and, where it goes back, a `#line`, except inside a macro call's arguments and between a macro's name and its `(`, where the mapping only moves forwards. `.agents/ssot/line-mapping.md`: the summary line, its first gap rewritten to cover only a macro call's arguments, and its fourth gap (bodies written on fewer lines) removed. `.agents/ssot/README.md`: its line. `ARCHITECTURE.md` item 5: "pad with newlines, forwards only" becomes the backward `#line` and the forward marks of `call_text`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `tests/run/multiline_mapping/main.cove` |
| Modify | `tests/run/multiline_mapping/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/line-mapping.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All rows are in `tests/run/multiline_mapping`, whose C must compile with the strict flags of `tests/run.sh`.

- A method chain over three lines prints each call's own line.
- A method chain inside `SAME(…)` over two lines prints the later line for both, and the C has no directive between `SAME(` and its `)`.
- A struct body inside `sizeof` on one line leaves the statement's later `__LINE__` on that line.
- Every existing row of `expected.txt` is unchanged.
- Manual: with `cove build` and gdb, `break main.cove:<line of the chain's second call>` stops in the chain, and `next` steps through the chain's lines in the order the calls run. A destructuring assignment over two lines, `a, b = pair(1,` / `2);`, steps to its targets' line after the call.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper (`guarded-test.sh` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, with `run_in_background`).
- With clang installed, `cove build --cc clang --cflag -pedantic-errors --cflag -Werror tests/run/multiline_mapping/main.cove` builds: clang's `-Wembedded-directive` would reject a directive inside `SAME`'s arguments.
- Budget: `git diff feature/editor-accuracy-debugger -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 35.

---

## Critical Files

- [src/backend/c_statements.cpp](../src/backend/c_statements.cpp): `line_mark`, `without_marks`, `CWriter::write`, `CWriter::sync` (the precedent).
- [src/backend/c_printer.cpp:374](../src/backend/c_printer.cpp#L374): `call_text`.
- [src/backend/instances.h](../src/backend/instances.h): what the printer reaches.
- [plans/implemented/multiline-mapping.md](implemented/multiline-mapping.md): the forward padding this extends.

---

## Non-Goals

- **Macro arguments.** Inside a macro call the mapping stays forwards only, as C leaves a directive there undefined. The gap stays in line-mapping.md.
- **Lines with no code, `#` stringizing, and generated code after the last mapped item.** These are separate gaps of line-mapping.md and stay.

---

## Notes

[^budget]: Estimated net code lines: `c_statements.cpp` 12 (the constant 1, `forward_marks` 6, `write` 4, `without_marks` 1), `c_printer.h` 1, `instances.h` 2, `emit_c.cpp` 0, `c_printer.cpp` 13 (`expands_as_macro` 11, `call_text` 2).

[^why-line]: A `#line` directive may stand between any two tokens outside a macro invocation, and gcc and clang then give the following tokens the named line in their errors and debug information. Padding with newlines cannot go back, which is why the forward-only mapping drifted wherever C reorders a statement's parts.

[^region]: The preprocessor decides whether a name is a macro invocation by its spelling in the generated C, so the emitted callee is the exact input. A name only the C compiler knows, such as one the names probe found known but libclang never read, may be a macro of the compiler's own; Cove cannot tell, so its call keeps the forward-only mapping that is safe for both. An object-like macro before `(` is in `c_macros` too, which covers `#define CALL f` with a function-like `f`.

---

## Implementation Notes

- **The trailing identifier.** `expands_as_macro` reads the callee's last run of identifier bytes as the lexer does, bytes from 0x80 up included, beside the plan's `[A-Za-z0-9_]`: a macro whose name ends in a UTF-8 character would otherwise be missed and receive a directive in its arguments. A round-2 fix compared the whole callee instead, on the belief that the checker rejects every member a macro names; the final audit round showed that a C struct's member keeps C's meaning (spec 2.4), and that a called member of a value whose type Cove cannot tell is not checked, so both reach the backend, so the plan's trailing identifier came back, with a test row (`picker.h`, a C struct whose function-pointer member `pick` a function-like macro replaces) that failed `-pedantic-errors` under the whole-callee rule. The unbound test reads `call->lhs` without `strip_parens`, as `(name)(…)` invokes no function-like macro.
- **`next_mark`.** `CWriter::write` and `without_marks` both find the next mark of either kind, so a small helper beside the constants does it once.
- **No blank line before a backward `#line`.** Where the output already ends a line, as before a struct member, the directive is written without the newline before it.
- **The test's label.** The chain rows print `method chain <line>`, as the test already has a `chain` row for `?.`.
- **A mark before the callee.** The plan keeps a call's one mark before its `(`. A callee printed by its C name, as a method's, an impl's copy or a va_list variant, carries no mark of its own, so in a chain over several lines each inner callee stood on the line of the call printed before it, and clang, whose debug information puts a call at its callee, gave each call the next call's line. `call_text` now also puts the mark of `expr->lhs->loc` before a callee it prints by C name (a method's, a bound's, a copy's, an `[[inline]]` generic's, a va_list variant's); one that `expr_text` prints has its own marks. The plan's manual check needs it: with the change, clang's line table gives the chain's calls lines 21, 22, 23 in the order they run, and `break main.cove:22` stops in the chain. gcc at `-O0` gives all three calls the outer call's line, 23, whatever the C's layout (before the change, the statement's first line), so `next` there follows the arguments' lines, 22, 23, 21, 23; that is gcc's own placement, which Cove's C cannot move, and line-mapping.md records it. A destructuring assignment over two lines steps from its call to its targets, which a backward `#line` now puts on the statement's line.
- **Test rows beyond the plan's three (audit round 1).** `multiline_mapping` also pins an object-like macro naming a function-like one (`CALL`, whose chain prints constants, since gcc and clang give a `__LINE__` inside it different lines, and whose C would fail `-pedantic-errors` with a directive in it), an unbound callee (`__builtin_expect`, forward only), an enum body on one line, and a call through a C struct's member that a function-like macro replaces (`picker.h`).
- **What counts as a macro call (my choice pending the user's review).** The audit found `expands_as_macro` wider than the preprocessor at each site: `Program::c_macros` holds every C file's macros, where a translation unit sees only its own, `guarded` undefines foreign ones, and a module's own macro exists only from its `#define` to its `#undef`; an object-like macro counts though its expansion may name no function-like macro; and an unbound name is mostly a compiler builtin, which the names probe tells from a macro (`#ifndef`, `__has_builtin`) but records as one `Known` answer. Each wider case keeps the forward-only mapping: the C stays valid, but its lines map late in the debugger and in compiler errors, as before this plan, with nothing to say so. line-mapping.md records it as provisional. I kept the plan's rule: making it exact needs the probe's macro answer recorded and the macros each call's translation unit sees at its line, a restructuring beyond this plan's files and budget (about 15 to 25 lines in `c_probe.cpp`, `names.h`, `program.h` and `c_printer.cpp`). The `__builtin_expect` row pins today's rule and changes with that restructuring.
