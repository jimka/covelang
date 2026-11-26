---
depends-on: [line-mapping-fixes]
---

# Multi-Line Statement Mapping — Implementation Plan

## Overview

Today a statement is printed on one line after one `#line`, so everything in a statement written over several Cove lines maps to its first line. Breakpoints, perf's per-line samples and C compiler diagnostics inside the statement land on the wrong line. This plan makes the C of such a statement keep its line breaks: the expression printer puts a **line mark** before each operand and operator, and `CWriter::write` turns each mark into newlines. The C keeps the same tokens; only newlines are added.

The mechanism comes from `plans/line-mapping-fixes.md`, which this plan assumes is implemented: `line_mark(loc)` returns a short in-band code, and `CWriter::write` removes it and pads with newlines up to the mark's line, forwards only, when its mapping is known. That plan uses marks for struct, union and enum bodies. This plan adds marks in `expr_text` and its helpers in [src/backend/c_printer.cpp](src/backend/c_printer.cpp), one function to strip marks, and a `tests/run` program. A call over three lines, before and after:

```cove
    (void)show("call", __LINE__,
               first,
               __LINE__);
```

```c
#line 54 "main.cove"
    (void)main__show("call", __LINE__, first, __LINE__);      /* today: all of it is line 54 */
```

```c
#line 54 "main.cove"
    (void)main__show("call", __LINE__, 
first, 
__LINE__);                                                     /* now: lines 54, 55 and 56 */
```

**Budget: 40 lines of code in `src/`, counting changed lines**, about 50 with doc comments and blank lines. Tests and documents are extra. A prototype of this design came to 35 code lines.[^prototype]

---

## Architecture Decisions

### Marks in expression printing, resolved by `CWriter::write`

The precedent is line-mapping-fixes' `members_text`, which prefixes each member with `line_mark(member->loc)` and leaves the padding to `CWriter::write`. Expression printing does the same: each printing function puts `line_mark(<loc>)` in front of the text that comes from that location. `line_mark`, `CWriter::write` and the mark format stay as line-mapping-fixes defines them.[^not-chosen]

The padding is plain newlines, never a `#line`. The C standard leaves a directive inside a macro's arguments undefined, and an expression can be a macro argument; a newline may stand between any two tokens. A mark carries only a line, no column, so a padded line starts in column 1.[^line-only]

### Where the marks go

A **prefix form** is an expression whose printed text starts with its own first token: a leaf (a name or literal) or a form that starts with a keyword or punctuator. It gets its mark at the start of its text. An **infix or postfix form** starts with its first operand, which carries its own mark; it gets its mark just before its operator, which is the token gcc counts the operation to.[^placement]

| Expression kind | Mark placed | Location used |
|---|---|---|
| `Name`, the five literal kinds, `StringLiteral` | at the start | `expr->loc` |
| `Paren`, `Unary`, `Cast`, `CompoundLiteral`, `SizeofExpr`, `SizeofType`, `AlignofType`, `TypeArg`, `Generic` | at the start | `expr->loc` (the `(`, operator or keyword) |
| `Binary` (C's operator), `Assign` | before the operator | `expr->loc` (the operator) |
| `Conditional` | before the `?` | `expr->loc` (the `?`) |
| `Call` | before the `(` | `expr->loc` (the `(`) |
| `Index` | before the `[` | `expr->loc` (the `[`) |
| `Member` | before the `.` or `->` | `expr->loc` (the `.`, `->` or `?.`) |
| a field designator `.x`, an index designator `[i]` | at the start | `designator.field.loc`, `designator.index->loc` |
| `Comma`, `Coalesce`, `Chain`, `PostIncDec`, a `Binary` printed as an operator trait's call | none | their operands carry marks[^unmarked] |

Worked examples, the Cove on the left, the C with resolved marks on the right:

| Cove (lines 10, 11) | C, lines 10 and 11 |
|---|---|
| `int s = a +` / `b;` | `int s = a + ` / `b;` |
| `int s = a` / `+ b;` | `int s = a ` / `+ b;` |
| `int n = twice(` / `sum);` | `int n = main__twice(` / `sum);` |
| `x = obj` / `.field;` | `x = obj` / `.field;` |
| `Pair p = {` / `.first = 1 };` | `struct main__Pair p = {` / `.first = 1};` |

Every statement and declaration prints its expressions through `expr_text`, so the conditions of `if`, `while`, `for`, `switch` and do-while, `return` values, `case` labels, block-scope and file-scope initializers, array sizes and enumerator values are all covered with no change to statement printing.

### Text printed away from its place has its marks stripped

A new function `without_marks(text)` returns `text` with its marks removed. It is used in three places:

- `temporary_declaration`: a `??` or `?.` temporary is declared before the statement, `[[maybe_unused]] typeof_unqual(<value>) <name>; `, and `<value>` is printed again there. Its marks would pad before the statement's first line, and forwards-only padding would then push the whole statement late.
- `unary_text`'s check against fusing `- -x` into `--x`: it reads the operand's first character, which is now a mark's newline. It reads `without_marks(operand)` instead. A mark that resolves to nothing would otherwise print `--x`.
- `adapter` in `src/backend/mocks.cpp`: a mock adapter is generated code with no Cove line, written after the copy prototypes. Its fake's and parameter types' marks would pad in an unrelated place.

Every other text that holds marks reaches the output through `CWriter::write` at its own place.[^checked-uses]

### Forwards only, and what that leaves

Padding never moves back, as line-mapping-fixes decided. The next statement's `sync` still prints a `#line` back to its own line, so a wrong mapping never outlives its statement. Within a statement, three layouts map late:

| Cove | What maps late | Why |
|---|---|---|
| `b.add(1)` / `.add(2);` | the first call maps to line 2 | C prints the outer call first: `T__add(T__add(&b, 1), 2)`, with the outer `(` from line 2 |
| `a,` / `b = f();` | `a = t._0` maps to line 2 | the call `auto t = f();` prints before the targets |
| `int n = sizeof(struct { int a; int b; }) +` / `1;` | the rest of the statement | the struct body prints one member per line, so the C is longer than the source |

A Cove line still takes a breakpoint only if the C compiler counts some instruction to it. A line with none slides to the next line that has one, which can be after the statement: a constant argument, a designator with a constant value, and, with gcc, an argument that gcc counts to the call's `(`. clang counts argument loads to their own lines.[^breakpoints]

### Test with `__LINE__` in a new `tests/run` program

`tests/run/multiline_mapping/main.cove` prints pairs of `__LINE__` values from the first and a later line of statements written over several lines, as line-mapping-fixes' `tests/run/line_mapping` does for its cases. gcc and clang both give `__LINE__` inside a macro's arguments the line of the `__LINE__` token, so the macro case needs no compiler-specific expectation.[^macro-line] A new program keeps the two plans' expected line numbers independent.

---

## Internal Structure

`without_marks`, declared in `src/backend/c_printer.h` after `line_mark`:

```cpp
/** `text` without its line marks, for text printed away from its source: its marks would pad the wrong place. */
std::string without_marks(std::string_view text);
```

and defined in `src/backend/c_statements.cpp` after `line_mark`, where `MARK_START` and `MARK_END` are visible:

```cpp
std::string without_marks(std::string_view text) {
    std::string out;

    for (size_t mark = text.find(MARK_START); mark != std::string_view::npos; mark = text.find(MARK_START)) {
        out += text.substr(0, mark);
        text.remove_prefix(text.find(MARK_END, mark + MARK_START.size()) + 1);
    }

    return out + std::string(text);
}
```

The start of `expr_text`, and the cases that change shape (the other prefix cases put `mark +` in front of their text the same way):

```cpp
std::string expr_text(const Expr *expr) {
    std::string mark = line_mark(expr->loc);  // before a leaf or prefix form, else before the operator

    switch (expr->kind) {
    case ExprKind::Name:
        return mark + use_text(expr->name);
    // …
    case ExprKind::StringLiteral:
        return mark + (expr->str_literal != nullptr ? str_literal_text(expr, false) : expr->text);
    // …
    case ExprKind::Assign:
        return expr_text(expr->lhs) + " " + mark + expr->op + " " + expr_text(expr->rhs);
    case ExprKind::Conditional:
        return expr_text(expr->cond) + " " + mark + "? " + expr_text(expr->lhs) + " : " + expr_text(expr->rhs);
    // …
    case ExprKind::Index:
        return expr_text(expr->lhs) + mark + "[" + expr_text(expr->rhs) + "]";
```

The mark goes in `expr_text`, not in `use_text` or `name_text`: `use_text` looks the printed name up among the mocked C names, so its text must stay a bare name.

---

## Ordered Implementation Steps

Line numbers are main's (8cd0038). line-mapping-fixes moves those in `c_statements.cpp`; find the symbols by name.

1. **`src/backend/c_printer.h`**: declare `without_marks` directly after `line_mark`, with the doc comment of *Internal Structure*.

2. **`src/backend/c_statements.cpp`**: define `without_marks` directly after `line_mark`, as in *Internal Structure*.
   Check: `grep -n 'without_marks' src/backend/c_printer.h src/backend/c_statements.cpp` shows the declaration and the definition.

3. **`src/backend/c_printer.cpp`**:
    - `designator_text` ([:90](src/backend/c_printer.cpp#L90)): the field return becomes `return line_mark(designator.field.loc) + "." + …;` and the index return `return line_mark(designator.index->loc) + "[" + expr_text(designator.index) + "]";`.
    - `unary_text` ([:103](src/backend/c_printer.cpp#L103)): after `std::string operand = expr_text(expr->lhs);` add `std::string first = without_marks(operand);`, and in `would_fuse` read `first` where it reads `operand` (`!first.empty()`, `first[0]`). The returned text keeps `operand`.
    - `temporary_declaration` ([:131](src/backend/c_printer.cpp#L131)): print `without_marks(value)` inside `typeof_unqual(…)`.
    - `member_text` ([:148](src/backend/c_printer.cpp#L148)): `return object + line_mark(expr->loc) + expr->op + member;` and `return arrow_object(object, derefs) + line_mark(expr->loc) + "->" + member;`.
    - `call_text` ([:262](src/backend/c_printer.cpp#L262)): `std::string out = (copy.empty() ? callee : copy) + line_mark(expr->loc) + "(";`. The early return through `mock_text` stays unmarked.
    - `binary_text` ([:294](src/backend/c_printer.cpp#L294)): C's operator becomes `expr_text(expr->lhs) + " " + line_mark(expr->loc) + expr->op + " " + expr_text(expr->rhs)`. The operator-trait return stays as it is.
    - `expr_text` ([:687](src/backend/c_printer.cpp#L687)): add the `mark` local of *Internal Structure* with its comment, and a blank line before the `switch`. Put `mark +` at the start of the returned text of `Name`, the literal group, `StringLiteral` (parenthesize the `?:`), `Paren`, `Unary`, `Cast`, `CompoundLiteral`, `SizeofExpr`, `SizeofType`, `AlignofType`, `TypeArg` and `Generic`. Put `mark` before the operator in `Assign`, `Conditional` (`" " + mark + "? "` in place of `" ? "`) and `Index`. Leave `PostIncDec`, `Binary`, `Comma`, `Call`, `Member`, `Coalesce` and `Chain` as they are.

    Check: `grep -c 'line_mark' src/backend/c_printer.cpp` prints 10 (3 from line-mapping-fixes, 7 here); `grep -c 'mark + ' src/backend/c_printer.cpp` prints 15; `grep -c 'without_marks' src/backend/c_printer.cpp` prints 2.

4. **`src/backend/mocks.cpp`**, `adapter` ([:38](src/backend/mocks.cpp#L38)): build the adapter's text in a local `std::string text = "[[maybe_unused]] static " + head + " { " + forwarded_return_text(decl, fake) + " }\n";`, then `instances.adapters += without_marks(text);`.
   Check: `make` builds through the clang-tidy gate.

5. **Test** `tests/run/multiline_mapping/`: create `main.cove` and `expected.txt` exactly as *Expected Behaviour* gives them, since each expected number is a line of `main.cove`. Test programs carry no license header.
   Check: `build/debug_checked/cove run tests/run/multiline_mapping/main.cove` prints `expected.txt`, also with `CC=clang`.

6. **Documents**, per *Documentation Impact*.

7. Run `make` and `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/mocks.cpp` |
| Create | `tests/run/multiline_mapping/main.cove` |
| Create | `tests/run/multiline_mapping/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The contract: inside a statement or declaration written over several lines, each `__LINE__` is the line it is written on. All cases are in the one `tests/run` program, which `make test` runs with the strict C flags; none needs manual checking. Today every value from a later line prints its statement's first line instead (`call 54 54`, `if 0 64`).

| Output line | Case | What it exercises |
|---|---|---|
| `call 54 58` | a call with a comment and blank lines between its arguments | leaf marks, padding past lines with no code |
| `macro argument 59 60` | `__LINE__` on its own line inside a function-like macro's arguments | newlines, not `#line`, inside a macro invocation |
| `string pieces 62 62` | a string literal in two pieces, then arguments on the second line | the literal's text holds no newline; the next leaf pads |
| `if 64 0`, `if 0 65` | an `if` condition over two lines | conditions print through `expr_text` |
| `while 69 0`, `while 0 70` | a `while` condition over two lines | the same |
| `for 73 74` | a `for` header over three lines | the clauses |
| `designators 79 80` | a designated initializer over four lines | block-scope initializers and designators |
| `file-scope initializer 30 31` | a file-scope array initializer over four lines | `group_text` at file scope |
| `coalesce 86 87` | `??` on the second line of a call | its temporary's `typeof_unqual` operand is stripped |
| `negation 88 88` | `- -__LINE__` on one line | a mark between two `-` does not fuse them |
| `chain 91 92` | `?.` and `??` on the second line of a call | the same as `coalesce`, for a `?.` temporary |
| `method 94 95` | a method call's arguments over two lines | a call with a receiver |
| `generic copy 37 38` | a statement in a generic function, printed in its copy after the module's code | marks in a copy |
| `inline copy 43 44` | a `return` in an exported `inline` function, called through its header copy | marks in an inline copy |
| `named variadic 49 50` | a statement in a function with `...args`, printed in its va_list variant | marks in the variant |

Removing the strip from `temporary_declaration` turns the `coalesce` and `chain` rows into `87 87` and `92 92`; removing it from `unary_text` makes the C compiler reject line 88.

`tests/run/multiline_mapping/main.cove`:

```cove
// Each value printed is a __LINE__ that the C compiler read inside a statement written over several lines, so it must
// be the line that holds it here. Without newline padding, every value of a statement would be its first line.
import c "stdio.h";

#define SAME(x) (x)

/** Print `what` and two lines, and return false, so that a condition can report the lines it is on. */
bool show(const char *what, int first, int second) {
    printf("%s %d %d\n", what, first, second);

    return false;
}

struct Holder {
    int line;
}

struct Pair {
    int first;
    int second;
}

impl Holder {
    void report(int first, int second) const {
        (void)show("method", first, second);
    }
}

int table[] = {
    __LINE__,
    __LINE__,
};

/** A generic, so that the statement below prints in a copy after the module's own code. */
void in_copy<T>(T unused) {
    (void)unused;
    (void)show("generic copy", __LINE__,
               __LINE__);
}

/** Exported and inline, so that the statement below prints in the header's copy too. */
inline int in_inline_copy() {
    return show("inline copy", __LINE__,
                __LINE__);
}

void with_args(const char *what, ...args) {
    (void)args;
    (void)show(what, __LINE__,
               __LINE__);
}

int main() {
    (void)show("call", __LINE__,

               // a comment and blank lines

               __LINE__);
    (void)show("macro argument", __LINE__, SAME(
        __LINE__));
    printf("%s %d"
           " %d\n", "string pieces", __LINE__, __LINE__);

    if (show("if", __LINE__, 0) ||
        show("if", 0, __LINE__)) {
        return 1;
    }

    while (show("while", __LINE__, 0) ||
           show("while", 0, __LINE__)) {
    }

    for (int line = __LINE__;
         line != 0 && !show("for", line, __LINE__);
         line = 0) {
    }

    Pair designated = {
        .first = __LINE__,
        .second = __LINE__,
    };
    (void)show("designators", designated.first, designated.second);
    (void)show("file-scope initializer", table[0], table[1]);

    int *missing = nullptr;
    (void)show("coalesce", __LINE__,
               *(missing ?? &(int){__LINE__}));
    (void)show("negation", __LINE__, - -__LINE__);  // a mark between the two `-` must not fuse them into `--`
    Holder holder = {};
    Holder *held = &holder;
    (void)show("chain", __LINE__,
               __LINE__ + 0 * (held?.line ?? 0));

    holder.report(__LINE__,
                  __LINE__);
    in_copy<int>(0);
    (void)in_inline_copy();
    with_args("named variadic", 0);

    return 0;
}
```

`tests/run/multiline_mapping/expected.txt`:

```text
call 54 58
macro argument 59 60
string pieces 62 62
if 64 0
if 0 65
while 69 0
while 0 70
for 73 74
designators 79 80
file-scope initializer 30 31
coalesce 86 87
negation 88 88
chain 91 92
method 94 95
generic copy 37 38
inline copy 43 44
named variadic 49 50
```

---

## Verification

- `make` (clang-tidy gate, ASan and UBSan) builds without warnings, and `make PROFILE=release` builds.
- `make test` passes, `run/multiline_mapping` and line-mapping-fixes' `run/line_mapping` included. The prototype passed 349 of 349, and `cove test` in `tests/std` passed 89 of 89.[^prototype]
- Both C compilers: `CC=clang build/debug_checked/cove run tests/run/multiline_mapping/main.cove` prints `expected.txt`; so does gcc with `--cflag -O2`.
- **Same tokens.** Build the compiler before and after the change. Emit every `tests/run/*/main.cove` and every `tests/diagnostics/*/main.cove` that emits, with each compiler, into two directories. For each `.c` and `.h` file, drop the lines starting with `#line `, split the rest into C tokens, and compare. Every file must match, and no file may hold a `\x01` byte (`grep -rlP '\x01' <dir>` prints nothing). A tokenizer that keeps multi-character operators whole is enough:

    ```text
    [A-Za-z_]\w*|\.?\d(?:[\w.]|[eEpP][+-])*|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|->|\+\+|--|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||[-+*/%&|^]=|##|\.\.\.|::|\S
    ```

    The prototype matched on all 86 programs and on the 54 files `cove test` writes for `tests/std`.
- Manual check with gdb on a `-g -O0` build of the test with each compiler: `break main.cove:65` stops on line 65, where today it slides to 66; so do 70, 74, 87 and 92.

---

## Documentation Impact

No language feature changes, so the tour, rationale, `from-c.md`, README and `docs/std/` are untouched. line-mapping-fixes adds the text below that this plan replaces.

- **`docs/spec.md`**, section 7.4, the bullet "The generated C carries `#line` directives…" ([:646](docs/spec.md#L646)). Replace line-mapping-fixes' added sentence with: "Each statement, the `else` of an `if` and the `while` of a do-while, each member, enumerator and closing `}` of a struct, union or enum body, and each operand, operator and designator of a statement or declaration maps to the line it is written on. Inside a statement the C is padded with newlines, never a `#line`, which C leaves undefined inside a macro's arguments, so the mapping only moves forwards: where the C prints a later line's code before an earlier line's, as for the calls of a method chain, or takes more lines than the source, the rest of the statement maps to later lines."
- **`CLAUDE.md`**, architecture item 5 (Backend v0, line 25): after line-mapping-fixes' sentence about `line_mark`, add: "`expr_text` puts a `line_mark` before each leaf and prefix form and before the operator of a binary operator, assignment, `?:`, call (`(`), subscript and member access, and `designator_text` before each designator, so a statement over several lines keeps its line breaks; `without_marks` strips the marks where text prints away from its place (a temporary's `typeof_unqual` operand, a mock adapter) and for `unary_text`'s check against fusing `- -x`."
- **`CLAUDE.md`**, known gaps (line 31): replace line-mapping-fixes' "a statement over several lines maps to its first line" with: "a statement over several lines maps line by line, forwards only: where the C prints a later line's code first (a method chain over several lines, whose calls C prints outermost first, so all of them map to its last line; a destructuring assignment's targets, printed after its call) or takes more lines than written (a struct body inside an expression), the rest maps late until the next statement; a line with no code of its own (a constant argument, a designator with a constant value, and with gcc an argument whose load it counts to the call's `(`) takes no breakpoint, which slides to the next line with code, possibly after the statement; `#` in a macro sees a space at each line break of an argument written over several lines, as C does for the same layout, so a multi-line `assert`'s message changes".

---

## Potential Challenges

- **`feature/vector-types` overlaps.** `git diff --stat main...feature/vector-types` touches `src/backend/c_printer.cpp`, `CLAUDE.md` and `docs/spec.md` of this plan's files; not `c_printer.h`, `c_statements.cpp` or `mocks.cpp`. A trial three-way merge of `c_printer.cpp` (this plan on top of line-mapping-fixes, against vector-types) gives one conflict: the `ExprKind::Assign` case, which vector-types turns into `!expr->temporary_types.empty() ? swizzle_write_text(expr) : <C's assignment>`. Resolve it by putting `mark` before `expr->op` in the second branch. Its other hunks in `member_text`, `binary_text`, `initializer_text` and `temporary_declarations` merge cleanly. Its vector temporaries are declared with spelled types, which hold no marks, so they need no strip. A spread item's temporary is assigned before its brace list, so a spread written over several lines maps late, as the forwards-only table describes. `CLAUDE.md` conflicts textually in item 5 and the known gaps, as for line-mapping-fixes. Re-run both line tests after merging.
- **A mark must reach the output only through `CWriter::write`, or be stripped.** A new printer that copies expression text somewhere else (a key, a comparison, a check of its first character, a text printed before its statement) must use `without_marks`. Keep the `\x01` check of *Verification*.
- **Generated C has trailing spaces.** Padding comes after the space that follows a comma or operator, so a padded line ends in a space. That is cosmetic and leaves the tokens alone.

---

## Critical Files

- [plans/line-mapping-fixes.md](plans/line-mapping-fixes.md): `line_mark`, `CWriter::write` and the mark format this plan builds on, and its `members_text` marks, the precedent.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `expr_text`, `designator_text`, `unary_text`, `temporary_declaration`, `member_text`, `call_text`, `binary_text`, `receiver_text` (why a method chain maps late).
- [src/backend/c_statements.cpp](src/backend/c_statements.cpp): `CWriter`, `line_mark`, `emit_statement`, `statement_temporaries`.
- [src/backend/mocks.cpp](src/backend/mocks.cpp): `adapter`, `use_text` (why the mark is not inside a name's text).
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_generic_copies` and `emit_module_source`, which join the writers' resolved texts.
- [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): which token each expression's `loc` is (`parse_postfix_tail`, `parse_binary`, `parse_conditional`).

---

## Non-Goals

- **Moving backwards inside a statement.** A `#line` could, but C leaves it undefined inside a macro's arguments. The cases are in the forwards-only table and the known gaps.
- **Columns.** Marks carry no column, and the C compiler's columns stay those of the generated C. Turning column information off in debug info belongs to the debug-info work.
- **Breakpoints on lines with no code.** Whether a line takes a breakpoint is up to the C compiler's line table; the plan only puts each token on its line.
- **Debug flags and editor support.** Separate plans.

---

## Implementation Notes

- **Start point.** The branch starts at `feature/debug-info` (`35a3b51`), which holds line-mapping-fixes and debug-info, not `main` at `8cd0038`. Every symbol the steps name was where the plan expects it, so each edit applied as written, only at shifted line numbers. `MARK_END` is a `char`, not a `string_view`; `without_marks`'s `text.find(MARK_END, …)` works with it unchanged.
- **Step checks.** Step 3's counts hold: 10 `line_mark`, 15 `mark + ` and 2 `without_marks` in `c_printer.cpp`.
- **Spec wording.** The plan's replacement sentence for spec 7.4 ends "the rest of the statement maps to later lines", which drops line-mapping-fixes' case of a struct, union or enum body written on fewer lines than its members, which still drifts forwards (the known gaps keep it). The sentence now ends "the rest of the statement or body maps to later lines", so the spec still states that case.
- **CLAUDE.md punctuation.** The known gaps' new first entry holds semicolons, so the two entries after it (the body drift and the generated code after the last mapped item) are now separated by semicolons too; their text is unchanged.
- **Tests.** The new test failed on the unchanged compiler with every later-line value equal to its statement's first line, as *Expected Behaviour* predicts, and passes with gcc, clang and gcc at `-O2`. With the strip in `temporary_declaration` removed, the `coalesce` and `chain` rows read `87 87` and `92 92`, as predicted. `make test` passes 355 of 355; `cove test` in a copy of `tests/std` passes 89 of 89.
- **Verification.** Same tokens: 67 programs of `tests/run` and `tests/diagnostics` emitted, with gcc and with clang, by the compiler before and after the change (both using `build/lib/cove` as the system directory, so the banners' paths match): 433 files each, 27 changed in whitespace, 0 token mismatches, and no `\x01` byte; the 52 C files `cove test` writes for `tests/std`: 6 changed, 0 mismatches. gdb on `-g -O0` builds with gcc 13 and clang 18 places breakpoints at lines 65, 70, 74, 87 and 92 on those lines. `make PROFILE=release` builds.
- **Size.** Against the start point (`git diff 35a3b51 -- src`, changed lines counted, doc comments and blank lines not): 36 code lines added and 24 removed, within the budget of 40.

---

## Notes

[^prototype]: This design was built in a scratch copy of main (8cd0038) with line-mapping-fixes' design applied first, outside the repository. It came to 35 code lines, counting changed lines (the adapter line was not yet split). `make` and `make PROFILE=release` built through the clang-tidy gate. `tests/run.sh` passed 349 of 349 with the test of *Expected Behaviour* added, and `cove test` in a copy of `tests/std` passed 89 of 89. The token comparison of *Verification* matched on 86 programs and on the 54 files of the `tests/std` build, of which 41 changed in whitespace. The test printed `expected.txt` with gcc 13 and clang 18, and with gcc at `-O2`. Emitting a 16,400-line program took 0.07 to 0.09 s before and after.

[^not-chosen]: Two other designs were set aside. A printer that writes into the `CWriter` as it goes, instead of building strings, could sync each token directly, but would change several hundred lines for the same result (the research's estimate). Marking the start of every expression with its own `loc` would be simpler to state, but an infix form's `loc` is its operator, so `a` on line 10 in `a` / `+ b` would move to line 11, and a method chain would collapse onto its last line even more often.

[^line-only]: line-mapping-fixes defines marks with a line only, and this plan reuses them unchanged. The research prototype also padded each line with spaces up to the token's column. That only changes the look of the generated C: gcc and clang report the C's columns whatever the indentation, and the debug-info work plans to turn column information off.

[^placement]: gcc gives a call the location of its `(` and a binary operation the location of its operator, so a mark before the operator puts the operation's instructions on the operator's line. The leading-operator layout `a` / `+ b` then maps `a` to line 10 and the addition to line 11, as written. A mark at the start of an infix form would carry the operator's line, which is wrong for that layout.

[^unmarked]: A `Comma`'s `loc` is the `,`, which ends its line in the usual layout, so its mark would never pad. `a ?? b` prints as `((t = a) ? t : b)`, and `a` and `b` carry their own marks. A `Chain`'s `loc` is its first `?.`, whose `Member` already prints a mark. `x` / `++` across two lines is not written in practice. An operator trait's call prints its callee first, and its operands carry marks.

[^checked-uses]: Every use of printed expression text in `src/backend/` was checked. `generic_copy_head` finds `function_base_text` inside the head, and both texts hold the same marks. `mock_text` prints the fake twice in its `_Generic`, and the second copy's marks are behind the first, so they pad nothing. `use_text` and `hook_prologue` handle names, which hold no marks. `emit_declarations` writes prototypes into writers that never `sync`, so their marks are dropped. `emit_module_source` and `emit_module_header` join writers' texts after `CWriter::write` has resolved them. `Instances` spells types from semantic types, never from printed text.

[^breakpoints]: Measured with gdb on `-g -O0` builds of the test with gcc 13 and clang 18. Lines 65, 70, 74, 87 and 92, the later lines of `if`, `while`, `for` and the two temporaries' statements, now take a breakpoint; today each slides past its statement. Lines 58 and 95, which hold only a constant `__LINE__`, slide to the next statement with both compilers: the constant is moved into its register at the call. In a second program with variables as arguments, gcc counted the argument loads to the call's `(` line, so the argument lines slid, while clang stopped on each. A sum written `a` / `+ twice(b)` / `+ twice(a)` stopped on each of its three lines with both compilers.

[^macro-line]: Checked in plain C with gcc 13 and clang 18 after a `#line`: `__LINE__` as an argument of a function-like macro whose invocation spans lines expands to the line of the `__LINE__` token with both, as it does in a function call's arguments.
