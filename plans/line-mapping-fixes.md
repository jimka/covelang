# Line Mapping Fixes — Implementation Plan

## Overview

Cove's backend prints C with `#line` directives, so the C compiler, debuggers, sanitizers and perf report `.cove` lines. `CWriter` ([src/backend/c_printer.h:30](src/backend/c_printer.h#L30)) counts the lines it writes and prints a `#line` only when the next line would otherwise map to the wrong Cove line. This plan fixes every place where that mapping is wrong today. All the fixes live in `src/backend/` plus one line of the parser.

| # | Bug | Cove line → reported | Where | Source |
|---|---|---|---|---|
| 1 | `} else if (…)` maps one line late | 62 → 63 | `emit_if`, [c_statements.cpp:230](src/backend/c_statements.cpp#L230) | research |
| 2 | `} while (…);` of a do-while maps one line late | 68 → 69 | `emit_loop`, [c_statements.cpp:247](src/backend/c_statements.cpp#L247) | research |
| 3 | Code after a skipped `#if` group drifts, in a body, at file scope and in an impl | 76 → 75, 56 → 59, 46 → 49 | [c_statements.cpp:263](src/backend/c_statements.cpp#L263), [emit_c.cpp:821](src/backend/emit_c.cpp#L821), [emit_c.cpp:834](src/backend/emit_c.cpp#L834) | research |
| 4 | A generic copy after a skipped `#ifndef <copy>__copy__` guard drifts | 11 → 35 | `emit_generic_copies`, [emit_c.cpp:722](src/backend/emit_c.cpp#L722) | research |
| 5 | Struct and union members drift past blank and comment lines | 19 → 16 | `members_text`, [c_printer.cpp:478](src/backend/c_printer.cpp#L478) | research |
| 6 | Members of a generic struct's instance drift the same way | 25 → 24 | `emit_instance_definition` through `members_text` | found here |
| 7 | Enumerators drift the same way | 32 → 30 | `enumerators_text`, [c_printer.cpp:54](src/backend/c_printer.cpp#L54) | found here |
| 8 | The closing `}` of a struct body, and a declarator after it, drift with the members | 83 → 82 | `tag_text`, [c_printer.cpp:77](src/backend/c_printer.cpp#L77) | found here |

The "Cove line → reported" values are what main (8cd0038) gives for the test program of step 8. Bug 4 is worse than a wrong line there: the copy's definition and prototype get different `__LINE__` values, and the C compiler rejects the program.

**Budget: 35 lines of code in `src/`**, about 60 with the doc comments and blank lines the conventions ask for. Tests and documents are extra. A prototype of this design came to 32 code lines.[^prototype]

---

## Architecture Decisions

### Keep one `#line` per statement, and fix the seams

The mapping stays as it is: `CWriter::sync` before each statement, function and file-scope group. Each fix adds a `sync` where a line of printed C starts without one, or makes the writer stop trusting its count where the preprocessor may not see a `#line`. The precedent is `emit_compound`, which already syncs its closing `}` to `Stmt::end_loc` ([c_statements.cpp:171](src/backend/c_statements.cpp#L171)), and `emit_top_level_group`, which already syncs a directive to its own line ([emit_c.cpp:833](src/backend/emit_c.cpp#L833)).

### `else` and a do-while's `while` sync to their own lines

`emit_if` syncs to `stmt->else_body->loc` before it writes `else `.[^else-loc] `emit_loop` syncs to `stmt->end_loc` before it writes a do-while's `while (…);`, and `Parser::parse_do_while` sets `end_loc` to the `while` token, as `parse_compound` sets it to the `}` ([parse_stmt.cpp:250](src/parse/parse_stmt.cpp#L250)).

Before and after, for `} else if (b) {` on Cove line 8:

```c
#line 8 "main.cove"
    }
    else if (b) {          /* today: line 9 */
```

```c
#line 8 "main.cove"
    }
#line 8 "main.cove"
    else if (b) {          /* fixed: line 8 */
```

### After a preprocessor line, the writer forgets its line

A **skipped group** is the code between `#if`, `#ifdef`, `#ifndef`, `#elif`, `#else` and the matching `#endif` that the condition turns off. The preprocessor ignores a `#line` inside one, but still counts its physical lines.[^skipped-groups] `CWriter` cannot tell which groups are skipped, so after any such group it may believe a line is mapped when it is not, and then leave out the next `#line`.

The fix is a new `CWriter::forget()`, which sets `_file` to null, so the next `sync` always prints a `#line`. It is called:

- after every preprocessor line from Cove source: in a body ([c_statements.cpp:263](src/backend/c_statements.cpp#L263)), in an impl or trait ([emit_c.cpp:821](src/backend/emit_c.cpp#L821)) and at file scope ([emit_c.cpp:834](src/backend/emit_c.cpp#L834));
- after each `#endif` that closes a generic copy's guard, in both writers of `emit_generic_copies` ([emit_c.cpp:724](src/backend/emit_c.cpp#L724) and [:727](src/backend/emit_c.cpp#L727)).

A directive in a body also gets a `sync` to its own line first, as the other two places already do, so `#error` and `#warning` report their Cove line.

`forget()` applies to every directive, not only conditional ones. The only cost is one extra `#line` after a `#define` or `#pragma`, and a directive's kind never has to be parsed.

Today, after a skipped group in a body (Cove lines 70 to 76):

```c
#ifdef UNDEFINED
#line 71 "main.cove"       /* ignored: inside a skipped group */
    (void)at("never", 0);
#line 74 "main.cove"       /* ignored */
    (void)at("never", 0);
#endif
    (void)at("after #endif", __LINE__);   /* the writer thinks this is 76, so prints no #line; it is 75 */
```

Fixed, the writer prints `#line 76 "main.cove"` before the last statement, because `forget()` ran after `#endif`.

### Line marks pad struct, union and enum bodies with newlines

Members are printed as one string, so the writer cannot sync each member. Instead the printer puts a **line mark** before each member, each enumerator and the closing `}` of a body: a short in-band code that says "what follows comes from Cove line N". `CWriter::write` removes every mark. When the writer's mapping is known (`_file` not null) and N is past the current line, it first writes blank lines up to N. It never moves backwards and never prints a `#line` for a mark.[^why-marks]

| Writer's next line | Mark | What `write` does |
|---|---|---|
| 16 | 19 | writes 3 newlines; the member is printed on the line mapped to 19 |
| 16 | 16 | nothing |
| 16 | 15 | nothing: forwards only, so a one-line body still drifts |
| unknown (`_file` null) | any | nothing |

The struct of the test program, as `cove_types.h` gets it:

```c
#line 14 "main.cove"
struct main__Members {
    char first[__LINE__];



    char second[__LINE__];
};
```

Blank lines count in a skipped group too, so marks stay right across a `#if` inside a struct body (std's arena has one).

A mark is `"\n\x01"`, the line number in decimal, then `'\x01'`. It starts with a raw newline, which no C token holds, so no printed literal can look like one.[^mark-bytes] A mark carries no file: it is resolved against the file of the writer's last `sync`, and members, enumerators and a body's `}` are always in the file of the declaration around them.

The later plan for statements over several lines (newline padding inside statements, from the research) adds marks in expression printing. It reuses `line_mark` and `CWriter::write` unchanged.

### Test with `__LINE__` in a `tests/run` program

The test program prints `__LINE__` at each place a bug moved the mapping. `__LINE__` is the line the C preprocessor assigns, which is exactly what `#line` sets and what debuggers and diagnostics report. `tests/run` compiles and runs it with gcc or clang under the strict flags, so `make test` and the Docker `test` stage both run it, with no debugger.[^test-choice]

---

## Internal Structure

`CWriter`'s new member function and the free function, declared in `src/backend/c_printer.h`:

```cpp
/**
 * A line mark: printed before text that comes from `loc`, so that the CWriter writing the text pads it with newlines
 * to `loc`'s line, forwards only. Empty for a location with no file.
 */
std::string line_mark(const Loc &loc);

class CWriter {
public:
    // … write, sync as today …

    /** Forget the mapped line, so the next sync writes a `#line`: the preprocessor ignores those in a skipped group. */
    void forget();
    // …
};
```

`CWriter::write` in `src/backend/c_statements.cpp`, replacing the per-character loop:

```cpp
void CWriter::write(std::string_view text) {
    while (true) {
        size_t mark = text.find(MARK_START);
        std::string_view plain = text.substr(0, mark);
        _line += static_cast<uint32_t>(std::ranges::count(plain, '\n'));
        _out += plain;

        if (mark == std::string_view::npos) {
            return;
        }

        text.remove_prefix(mark + MARK_START.size());
        uint32_t line = 0;
        const char *digits_end = std::from_chars(text.data(), text.data() + text.size(), line).ptr;
        text.remove_prefix(static_cast<size_t>(digits_end - text.data()) + 1);  // the line number and MARK_END

        // Forwards only, and by newlines, which may stand between any two tokens, even in a macro's arguments.
        if (_file != nullptr && line > _line) {
            _out.append(line - _line, '\n');
            _line = line;
        }
    }
}
```

`line_mark` is one line: empty when `loc.file` is null, else `std::string(MARK_START) + std::to_string(loc.line) + MARK_END`.

---

## Ordered Implementation Steps

1. **`src/parse/parse_stmt.cpp`**, `Parser::parse_do_while` ([:288](src/parse/parse_stmt.cpp#L288)): replace `expect("while", "after the do-while body");` with `stmt->end_loc = expect("while", "after the do-while body").loc;`.
   **`src/parse/ast.h`**: add to the doc comment of `struct Stmt` ([:630](src/parse/ast.h#L630)) a line `` `end_loc` is the `}` of Compound and the `while` of DoWhile. ``
   Check: `grep -n 'end_loc' src/parse/parse_stmt.cpp` shows two assignments.

2. **`src/backend/c_printer.h`**: declare `line_mark` before `pad` ([:21](src/backend/c_printer.h#L21)), and `CWriter::forget()` after `sync` ([:36](src/backend/c_printer.h#L36)), with the doc comments of *Internal Structure*.

3. **`src/backend/c_statements.cpp`**:
    - Add `#include <algorithm>` and `#include <charconv>` above `#include "backend/c_printer.h"`, with a blank line between the groups.
    - At the top of the anonymous namespace, add `constexpr std::string_view MARK_START = "\n\x01";` and `constexpr char MARK_END = '\x01';`, each with a doc comment (the start: "a raw newline, which no C token holds, then a byte no C source holds"; the end: "after the mark's line number").
    - Define `line_mark` beside the `CWriter` functions, after the anonymous namespace closes ([:340](src/backend/c_statements.cpp#L340)).
    - Replace `CWriter::write` ([:342](src/backend/c_statements.cpp#L342)) with the loop of *Internal Structure*.
    - Add `void CWriter::forget() { _file = nullptr; }`, formatted on three lines, after `CWriter::sync`.
    - `emit_if`: add `out.sync(stmt->else_body->loc);` before `out.write(pad(indent) + "else ");` ([:230](src/backend/c_statements.cpp#L230)).
    - `emit_loop`: add `out.sync(stmt->end_loc);` before the do-while's `out.write(pad(indent) + "while (" …` ([:247](src/backend/c_statements.cpp#L247)).
    - `emit_statement`, directive branch ([:263](src/backend/c_statements.cpp#L263)): `out.sync(stmt->loc);` before the write, `out.forget();` after it.

    Check: `make` builds; the `else if` and `while` rows of step 8's test now print 62 and 68.

4. **`src/backend/emit_c.cpp`**:
    - `emit_generic_copies`: `prototypes.forget();` after the write that ends in `"#endif\n"` ([:724](src/backend/emit_c.cpp#L724)), and `definitions.forget();` after `definitions.write("#endif\n");` ([:727](src/backend/emit_c.cpp#L727)).
    - `emit_top_level_group`: `out.forget();` after `out.write(item->directive + "\n");` ([:821](src/backend/emit_c.cpp#L821)) and after `out.write(group.directive + "\n");` ([:834](src/backend/emit_c.cpp#L834)).

    Check: `grep -c 'forget()' src/backend/emit_c.cpp` prints 4.

5. **`src/backend/c_printer.cpp`**, `members_text` ([:478](src/backend/c_printer.cpp#L478)): prefix each member with its mark, `out += line_mark(member->loc) + (directive ? "" : pad(indent)) + group_text(*member, indent) + "\n";`. `emit_instance_definition` calls `members_text`, so instances need no change of their own.

6. **`src/backend/c_printer.cpp`**, `enumerators_text` ([:54](src/backend/c_printer.cpp#L54)): put the enumerator's printed name in a local `std::string name` (its symbol's C name, else the name as written), then `out += line_mark(enumerator.name.loc) + pad(indent) + name;`. The name comes first in a C enumerator, before its attributes, so its location is the enumerator's.

7. **`src/backend/c_printer.cpp`**, `tag_text` ([:77](src/backend/c_printer.cpp#L77)): `return out + line_mark(tag->body_end) + pad(indent) + "}";`. `TagDecl::body_end` is the `}` token for struct, union and enum bodies ([parse_decl.cpp:985](src/parse/parse_decl.cpp#L985), [:1059](src/parse/parse_decl.cpp#L1059)).

    Check for steps 5 to 7: `grep -n 'line_mark' src/backend/*.cpp` lists exactly three uses in `c_printer.cpp` plus the definition in `c_statements.cpp`.

8. **Test** `tests/run/line_mapping/`: create the three files of *Expected Behaviour* exactly as written there, since each expected number is a line of `main.cove` or `lib.cove`. Test programs carry no license header.
   Check: `build/debug_checked/cove run tests/run/line_mapping/main.cove` prints `expected.txt`, also with `CC=clang`. On main, the same command fails to compile (bug 4) and, without `lib`, prints the wrong lines of the overview's table.

9. **Documents**, per *Documentation Impact*.

10. Run `make` and `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/run/line_mapping/main.cove` |
| Create | `tests/run/line_mapping/lib.cove` |
| Create | `tests/run/line_mapping/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

Each printed value is the `__LINE__` the C compiler saw at that spot, so the contract is simply: every value equals the line of the file it is written on. All cases are covered by the one `tests/run` program; none needs manual checking.

| Output line | Case | Bug |
|---|---|---|
| `if 60` | the `if` itself, a control | — |
| `else if 62` | condition of `} else if (…)` | 1 |
| `do 67` | statement in a do-while body, a control | — |
| `while 68` | condition of `} while (…);` | 2 |
| `after #endif 76` | statement after a skipped group in a body, which held a `#line` | 3 |
| `members 15 19` | two members with a comment and blank lines between | 5 |
| `instance 25` | a member of `Spaced<int>`'s instance after a blank line | 6 |
| `closing brace 83` | an initializer on the line of an anonymous struct's `}` | 8 |
| `enumerators 29 32` | two enumerators with blank lines between | 7 |
| `after a skipped impl item 46` | a method after a skipped group in an impl | 3 |
| `after a skipped function 56` | a function after a skipped group at file scope | 3 |
| `generic copies 3 11` | `first<int>` copied into the header, and `second<int>` after its skipped guard in `lib.c` | 4 |

`tests/run/line_mapping/main.cove`:

```cove
// Each value printed is a __LINE__ that the C compiler read through cove's #line directives, so it must be the line
// that holds it here. A blank line or comment between two items makes the generated C drift from this file.
import c "stdio.h";

import lib;

/** Print `line` after `what`, and return false, so that a condition can report the line it is on. */
bool at(const char *what, int line) {
    printf("%s %d\n", what, line);

    return false;
}

struct Members {
    char first[__LINE__];

    // a comment and a blank line

    char second[__LINE__];
}

struct Spaced<T> {
    T value;

    char line[__LINE__];
}

enum Enumerators {
    FIRST = __LINE__,


    SECOND = __LINE__,
}

struct Counter {
    int n;
}

impl Counter {
#ifdef COVE_LINE_MAPPING_UNDEFINED


    int skipped() { return 0; }
#endif
    int method() {
        return __LINE__;
    }
}

#ifdef COVE_LINE_MAPPING_UNDEFINED


int skipped() { return 0; }
#endif
int function() {
    return __LINE__;
}

int main() {
    if (at("if", __LINE__)) {
        (void)at("never", 0);
    } else if (at("else if", __LINE__)) {
        (void)at("never", 0);
    }

    do {
        (void)at("do", __LINE__);
    } while (at("while", __LINE__));

#ifdef COVE_LINE_MAPPING_UNDEFINED
    (void)at("never", 0);


    (void)at("never", 0);
#endif
    (void)at("after #endif", __LINE__);

    Members members = {};
    Spaced<int> spaced = {};
    struct {
        int line;

    } closed = { __LINE__ };
    Counter counter = {};
    printf("members %zu %zu\n", sizeof(members.first), sizeof(members.second));
    printf("instance %zu\n", sizeof(spaced.line));
    printf("closing brace %d\n", closed.line);
    printf("enumerators %d %d\n", FIRST, SECOND);
    printf("after a skipped impl item %d\n", counter.method());
    printf("after a skipped function %d\n", function());
    printf("generic copies %d %d\n", lib::first_line(), lib::second_line());

    return 0;
}
```

`tests/run/line_mapping/lib.cove`:

```cove
// The copy of first<int> is in lib.cove.h too, for the inline first_line, so lib.c skips its own guarded copy, and
// the copy of second<int> that follows must still map to line 11, or its definition conflicts with its prototype.
int first<T>(T unused, char (*line)[__LINE__]) {
    (void)unused;

    return (int)sizeof(*line);
}
// Three lines here put second on the line where the generated lib.c,
// counting from the skipped copy's own #line,
// would have continued without one.
int second<T>(T unused, char (*line)[__LINE__]) {
    (void)unused;

    return (int)sizeof(*line);
}

inline int first_line() {
    return first<int>(0, nullptr);
}

int second_line() {
    return 0 * first<int>(0, nullptr) + second<int>(0, nullptr);
}
```

`tests/run/line_mapping/expected.txt`:

```text
if 60
else if 62
do 67
while 68
after #endif 76
members 15 19
instance 25
closing brace 83
enumerators 29 32
after a skipped impl item 46
after a skipped function 56
generic copies 3 11
```

---

## Verification

- `make` (clang-tidy gate, ASan and UBSan) builds without warnings.
- `make test` passes, `run/line_mapping` included. The prototype passed all 348 cases.[^prototype]
- `tests/project/test_generics.sh` keeps passing: it checks that the line before `#define SEVEN 7` in `main.c` is `#line 4`, which the directive's `sync` keeps.
- Both C compilers: `CC=clang build/debug_checked/cove run tests/run/line_mapping/main.cove` prints `expected.txt`.
- No mark escapes: `build/debug_checked/cove emit tests/run/line_mapping/main.cove -d <dir>` and `grep -rlP '\x01' <dir>` prints nothing.
- Optional manual check with gdb on a `-g` build of the test: `break main.cove:62` stops at the `else if` condition, and `break main.cove:68` at the do-while condition.

---

## Documentation Impact

- **`docs/spec.md`**, section 7.4, the bullet "The generated C carries `#line` directives…" ([:646](docs/spec.md#L646)): add one sentence stating what maps. Each statement, the `else` of an `if` and the `while` of a do-while, and each member, enumerator and closing `}` of a struct, union or enum body maps to the line it starts on; a statement or a body written on fewer lines than the C takes maps its later parts to later lines.
- **`CLAUDE.md`**, architecture item 5 (Backend v0, line 25): after "with `#line` directives", one sentence: `CWriter` prints a `#line` before each statement, `else`, do-while `while` and file-scope group whose line it does not already hold; `CWriter::forget()` after each preprocessor line and each copy guard's `#endif` makes the next one print, as a skipped group hides its `#line`s; `line_mark` before each member, enumerator and body `}` makes `CWriter::write` pad with newlines, forwards only.
- **`CLAUDE.md`**, known gaps (line 31): add that a statement over several lines maps to its first line, a struct, union or enum body on fewer lines than its members drifts forwards, and generated code after the last mapped item (mock adapters after the copy prototypes, the hook declarations at the end of `cove_types.h`) maps to the Cove line before it.

No user-facing feature changes, so the tour, rationale, `from-c.md`, README and `docs/std/` are untouched.

---

## Potential Challenges

- **The guard case depends on the generated layout.** `second` sits on line 11 because the generated `lib.c` puts the skipped `first<int>` guard's lines just so; if the guards' layout changes, the case stops detecting a regression without failing. The comment in `lib.cove` says so, and the case keeps passing either way.
- **A mark must reach the output only through `CWriter::write`.** Every printed text does today (the `.text()` of some writer, or text written into one). Keep the `grep -rlP '\x01'` check in *Verification*.
- **`feature/vector-types` overlaps.** `git diff --stat main...feature/vector-types` touches `CLAUDE.md`, `src/backend/c_printer.cpp`, `src/parse/ast.h` and `docs/spec.md` of this plan's files. Expect a textual conflict in `CLAUDE.md`: both edit architecture item 5 and the known-gaps paragraph, each one long line. The others should merge cleanly: vector-types' hunks in `c_printer.cpp` are at its lines 141 to 459 and 705 to 790, away from lines 54, 77 and 478; in `ast.h` they are in `Expr`, `Initializer` and after `Stmt`, not in `Stmt`'s doc comment; in `spec.md` its nearest hunk starts at line 672, after line 646. Re-run step 8's test after merging, since vector-types adds `[[gnu::vector_size]]` members, which print through `members_text`.

---

## Critical Files

- [src/backend/c_statements.cpp](src/backend/c_statements.cpp): `CWriter::write`, `CWriter::sync`, `emit_compound` (the `end_loc` sync precedent), `emit_if`, `emit_loop`, `emit_statement`.
- [src/backend/c_printer.h](src/backend/c_printer.h): `CWriter`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_generic_copies`, `emit_top_level_group` (the directive sync precedent), `emit_instance_definition`, `emit_module_source` (how writers' texts are joined).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `enumerators_text`, `tag_text`, `members_text`.
- [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp): `parse_compound` (sets `end_loc`), `parse_do_while`.
- [tests/project/test_generics.sh](tests/project/test_generics.sh): the existing `#line` checks.

---

## Non-Goals

- **Statements, heads and initializers over several lines.** They map to their first line. A later plan pads them with newlines from marks in expression printing, on top of `line_mark` and `CWriter::write`.
- **Bodies written on fewer lines than C prints them.** `struct P { int x; int y; }` on one line prints `y` one line late, since marks never move backwards; a `#line` inside a body could, but would be undefined inside a macro's arguments once marks reach expressions.
- **Generated code after the last mapped item.** Mock adapters (`Instances::adapters`, written after the copy prototypes) and the hook declarations at the end of `cove_types.h` map to the Cove line before them. They have no Cove line, and pointing them back at the C file needs that file's final line number, which no single writer knows. A C diagnostic there is a compiler bug anyway.
- **Columns.** gcc and clang report the generated C's columns; the research recommends turning column info off in debug info, which is a separate plan.
- **The `else` keyword on its own line.** It maps to the line of the statement after it; it holds no code.

---

## Notes

[^prototype]: The research prototype (`linefix.patch`, for commit 030b979) fixed bugs 1 to 4 in 13 lines and passed the suite. This plan's design, including marks, was built in a scratch copy of 8cd0038 outside the repository: 32 code lines, `make` and `make PROFILE=release` built through the clang-tidy gate, `tests/run.sh build/debug_checked/cove` passed 348 of 348 with step 8's test added, and the test printed `expected.txt` with gcc 13 and clang 18, at `-O0` and `-O2`. The combined research prototype that failed clang-tidy failed on a missing field initializer in its debug-flag part, not in the line fixes.

[^else-loc]: The `else` keyword's own location is not recorded, and recording it would need a new `Stmt` field. The statement after `else` starts on the same line in every usual layout (`} else if`, `} else {`), and the `else` keyword holds no code a debugger or diagnostic could point at.

[^skipped-groups]: In a skipped group the preprocessor reads only the names of directives, to track nesting; a `#line` there has no effect. Every physical line, a skipped one included, still advances the line number. So a `#line` the writer prints inside a skipped group takes one physical line in place of the blank lines it stood for, and the writer's count then disagrees with the preprocessor's. Today that matters only when the next `sync` finds its line equal to the writer's count and prints nothing, which the test arranges in each case.

[^why-marks]: `members_text`, `enumerators_text` and `tag_text` build strings deep inside `group_text` and `type_text`, so they cannot call `sync`, and they do not know which output line the body starts on; the writer does. Computing padding inside `members_text` from the tag's own line was rejected: it is wrong whenever the head is printed on another line than the tag keyword's, and the later multi-line plan would replace it. Marks are the research's mechanism for that plan (its `linemap` prototype), cut down to a line number with no column. A `#line` per member was rejected because a `#line` inside a macro's arguments is undefined, and the later plan puts marks in expressions, which can be macro arguments; newlines are allowed anywhere between tokens.

[^mark-bytes]: A raw newline cannot occur inside a C string or character literal, and printed text never includes comments. A directive's text can hold a newline after a backslash continuation, but it would need a raw `\x01` byte right after it to look like a mark.

[^test-choice]: gdb in batch mode was rejected because the Docker `test` stage may not have gdb. `addr2line` was rejected because binutils 2.42 gives the wrong file for most addresses of a debug build under `#line` (the research measured 70 %). A `tests/diagnostics` case cannot see C compiler diagnostics, since it runs `cove emit`, and an error test checks one message per program, where `__LINE__` checks twelve places in one run and needs no deliberate C error.
