# Inline Variable — Implementation Plan

## Overview

A new VS Code action, **Inline variable**, replaces every use of a local variable by its initializer and removes the declaration. It is the reverse of Extract variable. With the cursor on any `w`:

```cove
int w = p.x;          // before
return w * 2;
```

```cove
return p.x * 2;       // after
```

The compiler decides whether the program keeps its meaning, in a new kind of the extract query, `cove check --extract inline:…` ([src/sema/extract.cpp:1109](../src/sema/extract.cpp#L1109)). The extension ([editors/vscode/extract.js](../editors/vscode/extract.js)) makes the edits from the answer, and its existing check of the edited text runs before anything changes. A variable that cannot be inlined gets a message with the reason.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:[^budget]

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **450** | **590** |
| `editors/vscode/` | **35** | **50** |

If a count passes its limit, stop and report.

---

## Architecture Decisions

### One more kind of the extract query

Extract variable is the precedent: the extension offers the action cheaply, `cove check --extract` answers with offsets or a `refuse` line, `apply` checks the edited text in both builds and then edits ([editors/vscode/extract.js:195](../editors/vscode/extract.js#L195)). Inline variable uses `query` and `apply` as they are, apart from the two small changes in step 7. The compiler part goes in `src/sema/extract.cpp`, because it reuses `operands`, `walk`, `for_roots`, `whole_object`, `for_addresses` and `parameter_text`, which are private to that file.

### Every use at once, from the declaration or any use

The action is offered with the cursor on the variable's name, at its declaration or at a use. It always replaces all uses. There is no "inline this use only".[^one-use]

### One rule for when an expression may move

Evaluating an expression is one of three things, in this order:

| Level | Number | Meaning | Examples |
|---|---|---|---|
| `FIXED` | 0 | gives the same value anywhere, and does nothing | literals, constants, `sizeof`, addresses, a local or parameter that nothing changes, and arithmetic on these |
| `READS` | 1 | reads memory that something may change | `p.x`, `a[i]`, `*q`, a file-scope variable, a local that something changes |
| `ACTS` | 2 | does something | any call, a trait's operator, a macro call, a store, `++`, a read of a `volatile` or `atomic` object |

**Two evaluations may change places when their numbers add up to at most 2.** So reads pass reads, a call passes only what is fixed, and what is fixed passes everything.

For each use, `between` is the highest number of all that may be evaluated after the declaration and before the use, or in no fixed order with it. The use is allowed when `number of the initializer + between <= 2`. An initializer that `ACTS` must also have exactly one use, which runs exactly once whenever the declaration runs.

| Code (`x` is inlined) | Initializer | Between | Outcome |
|---|---|---|---|
| `int x = p.x; return x * 2;` | 1 | 0 | allowed |
| `int x = n * 2; p.x = 9; f(x, x);`, `n` never changed | 0 | 2 | allowed |
| `int x = next(); q[n] = x;` | 2 | 0 | allowed |
| `int x = q[0]; q[0] = q[1]; q[1] = x;` | 1 | 2 | refused |
| `int x = p.x; f(x, next());` | 1 | 2, no fixed order | refused |
| `bool x = p.x > 3; r = x && next() > 1;` | 1 | 0, `next()` runs after | allowed |
| `int x = next(); r = g + x;`, `g` at file scope | 2 | 1 | refused |
| `int x = next(); if (n) { r = x; }` | 2 | 0 | refused, may not run |
| `int x = p.x; while (c) { r += x; p.x++; }` | 1 | 2, the whole loop | refused |
| `int x = p.x; for (int i = 0; i < 3; i++) { r += x; }` | 1 | 0, nobody has the address of `r` or `i` | allowed |

### What is evaluated between

`between` follows the text and errs only toward a refusal:

- every statement after the declaration, in its block, up to the one that holds the use, and the same in each block inside that one;
- the condition of an `if` or `switch` around the use, but not a `for`'s condition when the use is in its first clause;
- the whole loop, when the use is in a loop that the declaration is not in;
- in the use's own expression, the other operands at each level, but not those that run after the use or not with it: the right of `&&`, `||` and `??`, and the branches of `?:`. For a comma, both sides count, as a `return a, b;` list uses it too;
- the left side of `=` counts by its place only, as `total = x;` does not read `total`;
- `return`, `break`, `continue` and `goto` count as `READS`, so a call does not move past one;
- a `defer` around the use counts as `ACTS`;
- a label counts as `LABELED`, 3, which always refuses: a `goto` to it may skip the declaration.

"Runs exactly once" means: only plain blocks between the declaration and the use's statement, that statement is no loop, and the use is in no operand that runs later or not at all.

### What the function changes

A local or parameter is `FIXED` only when nothing in the function changes it after its declaration. One walk of the function's body, `changed_in`, records each local that is assigned or incremented, whose address is taken, that is an argument of a C macro, or that a macro's expansion names, with the line. The inlined variable itself must not be among them, which is where its first refusals come from. A `const` object is `FIXED` even when its address is taken.

**A local is out of the initializer's reach** when it is automatic, only ever assigned or incremented by its own name, and not named in the initializer. Reading or storing such a local counts as `FIXED`, because neither the initializer's reads nor a function it calls can meet it. `inline_refusal` removes these locals from the record before it works out any number. Without this, the `i++` of every loop would refuse.

### The type stays the declared one

When the initializer's type is not the variable's, or it reads a bit-field, each use gets a cast to the declared type, as the source spells it. A `bool` that is only tested (`if`, a loop's condition, `!`, `&&`, `||`, the condition of `?:`) needs none.

| Declaration | Use | Becomes |
|---|---|---|
| `long l = i;` | `f(l)` | `f((long)i)` |
| `double d = 1 / 2;` | `d + 1` | `(double)(1 / 2) + 1` |
| `const char *s = "abc";` | `sizeof s` | `sizeof ((const char *)"abc")` |
| `bool big = n > 4;` | `if (big)` | `if (n > 4)` |
| `unsigned b = p.f;`, `f : 3` | `b - 5` | `(unsigned)p.f - 5` |

Only numbers and pointers can be cast. Another type that differs, or that Cove does not know, is refused. So is a string literal that becomes a `Str` and an array that becomes a slice, as these convert only where they are written.

Bit-fields need one new fact: C computes `p.f - 5` in `int` for a 3-bit `unsigned f`, while Cove records `unsigned`. `Field` gets `bool bit_field`, filled in from a Cove struct and from a C header.

### Parentheses

An initializer that is a name, literal, call, member, subscript or already in parentheses is written as it is. So is any initializer that takes a place of its own: a whole expression, an argument, a subscript, the right of an assignment, inside parentheses. Everything else gets parentheses, without comparing precedences: `sum + (a * b)`. A name of a macro and a macro's call count as "everything else". After a cast, no outer parentheses are needed in a binary operator.

### Names must mean the same at each use

- A variable, function or typedef declared between the declaration and the last use with a name the declaration's text holds is refused, and so is a type definition there.
- The variable's name on any line where Cove finds no use of it, and any name of the declaration on a line this build skips (`#if`), are refused.
- A macro used in the function whose replacement names the variable is refused, and so is an initializer that names `__LINE__` or `__COUNTER__`.

### A multiplication is not moved into an addition

`float m = a * b; r = m + c;` is refused, since the C compiler may join the two in one expression (a fused multiply-add) and round once instead of twice. The same holds for `-`, `+=`, `-=`, and for every matrix product ([spec 7.17](../docs/spec/7-17-matrix-types.md)).

### A builtin of clang's is no macro

`operands` takes a call of any name that no header declares for a macro's call, `__builtin_clz` among them. It must not for a name that starts with `__builtin_`. Extract variable then accepts the arguments of these calls too, which is right.

### Comments stay

Only the declaration is removed, with its line when nothing else is on it. A comment beside or above it stays where it is.[^comments]

### The refusals

In this order; the first that holds is shown. `'x'` is the variable, `N` a line.

| Case | Message |
|---|---|
| not a local variable, a typedef, a parameter | `Put the cursor on the name of a local variable.` |
| `T a, U x = f();` | `'x' is declared by a call that returns several values.` |
| in a `for` head, after a label or `case`, in an unbraced body | `'x' is declared in the head of a statement or after a label.` |
| `int x;` | `'x' has no initializer.` |
| `P x = { 1 };` | `'x' is initialized with a brace list.` |
| lasting storage | `'x' is static, extern or thread_local.` |
| any attribute, `[[inline]]` included, or `alignas` | `'x' has an attribute or alignment.` |
| `struct { int a; } x = s;` | `The declaration of 'x' defines its type.` |
| | `'x' is volatile or atomic.` |
| changed | `'x' is assigned again on line N.` |
| `&x`, `x.method()`, an array of it that decays | `'x' has its address taken, as by a method call, on line N.` |
| `M(x)` | `'x' is an argument of a C macro on line N.` |
| a macro's expansion names it | `'x' is named by a macro on line N.` |
| no use | `Nothing uses 'x'.` |
| `typeof(x)`, `T *x = malloc(sizeof *x);` | `'x' is used in a type or in its own initializer.` |
| | `The macro 'M' names 'x'.` |
| | `The declaration holds a preprocessor line.` |
| | `'x' on line N is no use that can be replaced.` |
| `y` is any such name | `Line N, which this build skips, names 'y'.` |
| | `The initializer names '__LINE__' or '__COUNTER__', which differ by place.` |
| | `A type is defined between the declaration and a use.` |
| `y` is a name of the declaration | `'y' is declared again between the declaration and a use.` |
| | `The initializer becomes a Str or a slice only where it is written.` |
| another type, not a number or pointer | `Cove cannot tell that the initializer has the type of 'x', and only a number or a pointer can be cast.` |
| `assert(x > 0)` | `The use on line N is in an argument of a C macro, which may use its text or evaluate it any number of times.` |
| the address of a compound literal | `The initializer creates an object, whose lifetime would change.` |
| `ACTS`, several uses | `The initializer calls a function or has another effect, and 'x' is used 3 times.` |
| `ACTS`, not exactly once | `The initializer calls a function or has another effect, and the use on line N may run more than once or not at all.` |
| `ACTS`, an `[[inline]]` statement | `The use on line N is in a statement marked '[[inline]]'.` |
| a label | `A goto to the label before the use on line N may skip the declaration.` |
| `ACTS`, sum above 2 | `The initializer calls a function or has another effect, and what is evaluated before the use on line N may depend on it.` |
| `READS`, sum above 2 | `What the initializer reads may change before the use on line N.` |
| a floating product added | `The C compiler may round the product and the sum on line N once instead of twice.` |

---

## Public API

The request is `cove check --extract inline:<at>:<at>:<file>`; `<at>` is a byte offset in the variable's name or just after it, and the second offset is not read. The answer is a `refuse` line, or, tab-separated:

| Line | Fields |
|---|---|
| `inline` | the byte offsets of the declaration's first token; after its `;`; of the initializer; after the initializer |
| `use` | the byte offset of a use; its length in bytes; the text to put before the initializer there; the text to put after it. One line per use, in the order of the text |

For `long l = n + 1;` used in `f(l)`, with `|` for each tab and made-up offsets:

```text
inline|201|216|210|215
use|379|1|(long)(|)
```

In JavaScript, `extract.js` exports `inlineVariable(document, position)`. The command is `cove.inlineVariable`, the action's title `Inline variable` and its kind `vscode.CodeActionKind.RefactorInline`.

---

## Internal Structure

All in `src/sema/extract.cpp`, before `read_offset`:

```cpp
constexpr int FIXED = 0;
constexpr int READS = 1;
constexpr int ACTS = 2;
constexpr int LABELED = 3;  // a label, from which a goto may run what follows without what comes before

/** The variables and parameters a function changes after their declaration, by declaration, each with how. */
struct Change {
    std::string how;     // "is assigned again on line 12"
    bool only_assigned;  // an automatic one, by its own name alone
};
using Changed = std::map<const void *, Change>;

/** How the expression around one uses it: its value, only its place, as `&` does, or a part of the object it names. */
enum class Access : uint8_t { Value, Place, Part };

/** A use of the variable to inline, and what is evaluated between its declaration and the use. */
struct Use {
    const Expr *name;
    std::vector<const Expr *> around{};  // the expressions around it, innermost first
    int between = FIXED;
    bool once = true;
    bool macro = false;                  // in an argument of a C macro
    bool inlined = false;                // in a statement marked `[[inline]]`
    const Stmt *holder = nullptr;
};
```

`evaluation(e, changed, access)` gives an expression's number. `Access::Part` exists for one trap: the *value* of an array is its address, which is fixed, but `v[2]` reads the array `v`.

```cpp
const SemType *type = e->converted_from != nullptr ? e->converted_from : e->sem;
// An array's or function's value is its address.
bool place = access == Access::Place || (access == Access::Value && type != nullptr &&
                                         (type->kind == SemKind::Array || type->kind == SemKind::Function));
bool pointer = e->kind == ExprKind::Member  ? e->op != "." || e->auto_derefs > 0
               : e->kind == ExprKind::Index ? e->lhs->sem == nullptr || e->lhs->sem->kind == SemKind::Pointer
                                            : e->kind == ExprKind::Unary && e->op == "*";
bool part = (e->kind == ExprKind::Member || e->kind == ExprKind::Index) && !pointer;
int most = pointer && !place ? READS : FIXED;
```

- `sizeof` and `alignof` are `FIXED`.
- `ACTS`: every `Call`, a macro's included; a store (`written_operand`), unless the `whole_object` it stores into is a local not in `changed`; `e->bound_trait != nullptr`; a `volatile` or `atomic` type when `!place`.
- A `Name` is `FIXED` for an enumerator, a symbol that is no variable, a C name that is no variable or macro, a macro with a `constant`, a `const` type, a local not in `changed`, and with `place`. Another macro `ACTS` unless `macro_answer->effects`, else `CName::effects` with a known type, says it has none. Any other name `READS`.
- Else the highest number of `operands(e)`. The left operand's access is `place ? Place : Part` for a `part`, `access` for `Paren`, `Place` for unary `&`, and `Value` otherwise. Every other operand's is `Value`.

A second `evaluation(stmt, changed)` takes the highest number over a statement's `for_roots`, its jumps and its labels.

`follow_use` walks from the declaration's block down to the use's statement, `path` being the statements around the use with the use's own last:

```cpp
bool loop = stmt->kind == StmtKind::While || stmt->kind == StmtKind::DoWhile || stmt->kind == StmtKind::For;
bool repeats = (loop && (next == nullptr || next != stmt->init)) || stmt->kind == StmtKind::Defer;
use.once = use.once && !repeats && (next == nullptr || stmt->kind == StmtKind::Compound);
// Label: LABELED. Defer: ACTS. repeats: evaluation of the whole statement.
// Compound: each item after the declaration, or from its start, up to `next`.
// Else, unless `next` is null or `stmt->init`: the statement's own expressions.
```

---

## Ordered Implementation Steps

Write the tests of a step before its code. A full prototype is in `/tmp/claude-1000/s/411979911403/scratchpad/inline-variable-prototype.diff`, if that file still exists; this plan is complete without it.

1. **`Field::bit_field`.** Add `bool bit_field = false;` as the last member of `Field` ([src/sema/types.h:78](../src/sema/types.h#L78)). Set it in `src/sema/check_type.cpp` where a struct's fields are pushed (`decl->bit_width != nullptr`) and in `HeaderReader::collect_fields` (`clang_Cursor_isBitField(field) != 0`). Copy it in `src/sema/types.cpp` where an instance's fields are made, which also has to pass `is_macro`, the member before it. Write and read it in the header cache, `read_tag_fields` and the `fields` lines of `src/sema/c_headers.cpp`, in the same place of the line. The cache's key holds cove's build, so old files are not read. Check: `grep -n bit_field src/sema/*.cpp` shows the five places.
2. **`is_macro_call`.** In `src/sema/extract.cpp`, move the test of `macro` out of `operands` ([:85](../src/sema/extract.cpp#L85)) into `bool is_macro_call(const Expr &e)`, false for a name no header declares that starts with `__builtin_`. Add a row to `test_extract.sh`: `variable` on an argument of `__builtin_clz(…)` now gives a `variable` line.
3. **The numbers.** Add the constants, `Changed`, `evaluation` for expressions and statements, and `changed_in`. `changed_in` uses `written_operand` with `whole_object`, `for_addresses`, the `Macro` edges of `operands`, `NamePath::expansion_locals`, and the targets of a destructuring as `mark_pointers` finds them.
4. **The uses.** Add `Use`, `find_use` (what is around the use in its expression) and `follow_use` (what is around its statement).
5. **The refusals and the text.** Add `inline_refusal`, which gives the messages in the table's order. Once the variable itself has passed, it removes from `changed` the locals that are `only_assigned` and that the initializer does not name. Add `name_refusal` for the rows from `The macro 'M' names 'x'.` to `'y' is declared again …`, and `wrapping` for the text before and after the initializer. The cast's type is `parameter_text(file, local, true)` without its tab. Count the uses among `ast.all<Expr>()` and compare with those found by `for_roots`: a difference is the refusal "used in a type or in its own initializer".
6. **The request.** Add `write_inline`, and accept the kind `inline` in `write_extract`. Update the usage line of `--extract` in `src/main.cpp`, the comments of `src/sema/extract.h` and the message of a malformed request.
7. **The extension.** In `editors/vscode/extract.js`:
    - A second code action provider with `providedCodeActionKinds: [RefactorInline]`. It offers the action when `recordAt(document, start)` has a target in this file and the file has a record there with role `decl` and kind `variable`. A file-scope variable has role `top`, so it is not offered. No cove runs.
    - `inlineVariable`: one edit per `use` line and one that removes the declaration, from its line's start through its newline when only blanks are beside it, else with the blanks after it.
    - `apply`: with no `at`, no rename box opens.
    - `query`'s two messages that start with `Extract` name every refactoring: `This refactoring runs cove, which waits until the workspace is trusted.` and `This refactoring edits only files of this project.`
    - `editors/vscode/package.json`: the description says `extract variable and function, inline variable`.
8. Documents, as under Documentation Impact.
9. Count the lines and run Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `src/sema/types.cpp`, `src/sema/check_type.cpp`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/extract.h`, `src/sema/extract.cpp`, `src/main.cpp` |
| Modify | `editors/vscode/extract.js`, `editors/vscode/package.json` |
| Modify | `tests/project/test_extract.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/editors/refactoring.md`, `docs/editors/limits.md`, `docs/editors.md`, `docs/build/editor-index.md`, `docs/build/commands.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-refactoring.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are automatic.

**The query**, a table in `test_extract.sh`: one function whose variables are each asked about, with the answer as the outcome.

- Every row of the tables under "One rule for when an expression may move", "The type stays the declared one" and "The refusals".
- `int x = next(); i += 1; r = x;` is allowed for a plain local `i`, and refused when `i` is `static` or `&i` stands anywhere in the function.
- Element reads: `int x = v.a[1]; v.a[1] = 5; r = x;` with a local `v` is refused; the same without the store is allowed.
- `int x = c ? va_arg(ap, int) : 0; f(va_arg(ap, int), x);` is refused.
- `int x = -n; r = 3 -x;` gives `3 -(-n)`, never `3 --n`.
- `for (int i = x; i < 3; i++)` with `int x = p.x;` is allowed; `i < x` with `p.x += 1;` in the body is refused.
- `x` in `[[inline]] r = twice(x);` is allowed for `int x = p.x;`, refused for `int x = next();`.
- A bit-field of a Cove struct and one of a C header both get the cast, the second also when the header comes from the cache.
- In a method of an impl and in a generic function, `int w = self.x; return w * h;` is allowed.
- The offset at the start, in the middle and at the end of the name, at the declaration and at a use, gives the same answer.

**Each way a variable is used, for each kind of initializer.** One table-driven test. "ok" is allowed.

| Use of `x` | `n * 2` (`FIXED`) | `p.x` (`READS`) | `next()` (`ACTS`) |
|---|---|---|---|
| next statement, alone | ok | ok | ok |
| twice | ok | ok | refused |
| after a store | ok | refused | refused |
| argument beside a call | ok | refused | refused |
| right of `&&`, nothing before | ok | ok | refused |
| branch of `if` | ok | ok | refused |
| in a loop that stores | ok | refused | refused |
| in a loop that only reads | ok | ok | refused |
| in a `defer` | ok | refused | refused |
| after a label | refused | refused | refused |
| `sizeof x` | ok | ok | refused |
| `assert(x > 0)` | refused | refused | refused |

**The extension**, in `test_vscode.sh`, on the project `ext`:

- The action is offered on `w` at its declaration and at its use in `area`, and not on a parameter, a function, a file-scope variable or a blank.
- Inlining `w` leaves no empty line, opens no rename box, and leaves `return self.x * h;`.
- A trailing comment stays on its line; a second statement on the declaration's line stays.
- A refusal is shown and nothing is edited, in a workspace not trusted too, where no cove runs.
- `long l = 7;` used in `box::max(l, 2)` passes the query and is refused by the check of the edited text, whose error is shown.
- Three programs with allowed variables are written to files after inlining, built with the strict flags the extract tests use, and print what they printed before.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_extract project/test_vscode project/test_index* project/test_c_headers project/test_c_header_cache'
make docs
# added lines: all, then code; the same two for editors/vscode
git diff -U0 feature/std-module-names -- src | grep '^+' | grep -v '^+++' | tee added | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' added
make lint
```

Then repeat the prototype's trial once, with a script outside the repo: in a copy of `lib/std`, inline every variable the query allows until none is left, and run `cove test` of `tests/std` on the copy in debug and `--release --cflag -UNDEBUG --cflag -march=native`. Every test must pass.[^trial]

---

## Documentation Impact

- `docs/editors/refactoring.md`: a section `Inlining a variable` after `Extracting a variable`: the example, the rule in plain words with a short table, casts and parentheses, what stays (comments), and the refusals grouped as the Extract sections do.
- `docs/editors.md`: its line in the list. `docs/editors/limits.md`: the known gaps below that a user can meet.
- `docs/build/editor-index.md`, The extract query: the kind `inline`, its two lines and the example. `docs/build/commands.md`: the `--extract` row.
- `ARCHITECTURE.md`: stage 9, the kind `inline` and the three numbers; stage 6, `Field::bit_field`.
- `.agents/ssot/editor-refactoring.md`: that the action exists (user decision, 2026-12-25); every other choice as a plan choice pending the user's review; the Non-Goals as known gaps. `.agents/ssot/README.md`: its line.
- The spec, the tour, the rationale and `docs/std/` do not change: the language does not.

---

## Potential Challenges

- **An array's element counted as fixed.** The prototype first took `v[2]` of a local array for an address and broke `normalize_all`. `Access::Part` is the fix; keep its test.
- **`va_arg` and atomic builtins behind macros.** libclang's answer about effects misses them, so every macro call `ACTS` here, whatever `MacroAnswer::effects` says.
- **A macro used before the declaration.** A deferred statement's macro can name the variable where its copy runs, so `The macro 'M' names 'x'.` looks at the whole function, not only at what follows the declaration.
- **`static` locals.** A function that the initializer calls can come back into this one and change them, so they are never out of reach.
- **Two tokens becoming one.** `3 -x` with `-n` would become `3 --n`. A unary initializer therefore always gets parentheses in an operator.

---

## Critical Files

- [src/sema/extract.cpp](../src/sema/extract.cpp): `operands` (:77), `whole_object` (:689), `for_addresses` (:708), `mark_pointers`, `variable_refusal`, `write_extract` (:1109).
- [src/parse/ast.h](../src/parse/ast.h): `Expr`, `Stmt`, `NamePath::expansion_locals`, `written_operand`.
- [editors/vscode/extract.js](../editors/vscode/extract.js): `extractVariable`, `query`, `apply`.
- [.agents/ssot/editor-refactoring.md](../.agents/ssot/editor-refactoring.md), [docs/editors/refactoring.md](../docs/editors/refactoring.md).

---

## Non-Goals

- **Inlining one use, or keeping the declaration.**
- **Looking into called functions.** `size_t n = xs.len();` used twice is refused, although `len` changes nothing. Cove has no record of functions without effects.
- **Method calls on the variable.** `Str s = name(); s.slice(0, 3);` is refused: the method gets the address of `s`, and Cove cannot tell whether it keeps it.
- **Whether two pointers can point to the same object.** Any store between counts as changing whatever the initializer reads.
- **Brace lists, destructured variables and variables declared in a statement's head.**
- **Known gaps, for `.agents/ssot/`:**
    - a macro that reaches `__LINE__`, `__COUNTER__` or the variable's name only through another macro;
    - an object-like macro that hides a `va_arg` or an atomic builtin;
    - `__builtin_constant_p(x)`, whose answer depends on the optimizer anyway;
    - a pointer into the temporary of a method call in the initializer, moved into the condition of an `if` or `switch`, where the temporary ends sooner;
    - the query reads one build, while the check of the edited text reads both.
- **The `effect` field of the index's `item` lines.** `effect_of` in `src/sema/index.cpp` does not count a trait's operator or a `va_arg`, so Change Signature's note about removed arguments misses these. It is an existing error in another feature and a change of its own.

## Implementation Notes

Every choice below was made while implementing; the user accepted them on 2026-12-25.

- **Base.** `feature/std-module-names` may be merged and deleted, so the line counts are taken against its tip, `58b17e0e`.
- **Block-scope `extern`.** Such a variable is never `FIXED`, since other functions store to it. The prototype allowed `extern int g; int x = g; bump(); use(x);`.
- **A local that the initializer names.** It counts as fixed when no store to it stands after the declaration within the variable's block, so `n = abs(n); int x = n * 2; f(); use(x);` is allowed. The plan refused every such local that is assigned anywhere. A local whose type Cove does not know stays changed by `q[0] = …`, as it may be a pointer.
- **`defer` between.** A `defer` statement between the declaration and a use, as an item of a block, counts as `FIXED`: it runs only when the block is left.
- **Preprocessor lines.** The plan's "The declaration holds a preprocessor line." became "Cove does not read the preprocessor line on line N, which may name 'x' or change what runs, here or in another build." It also holds up to the block's end when the initializer is not `FIXED`. In `int r = close(fd);` followed by `#ifndef NDEBUG`, `log(r);` and `#endif`, inlining would drop the call from the other build.
- **A statement with several expressions of its own**, a declaration with a brace list, evaluates them in an order Cove does not rely on: `P p = { next(), x };` counts `next()` as evaluated between, like the arguments of a call. `follow_use` is the one place that counts a statement's own expressions, all but the one that holds the use (audit round 1).
- **`#pragma`** counts as any other preprocessor line, since Cove passes it to C unread: `#pragma omp parallel` changes how often a call runs. A line that names the variable, as `#pragma clang loop unroll_count(x)`, refuses a fixed initializer too (audit round 2).
- **The same type** is C's, `same_c_type`: a pointer to a `volatile` or `const` type and an array's length count, only the variable's own qualifiers do not. `volatile int *p = &ready;` gets the cast `(volatile int *)`, without which a loop on `*p` may never end, and a `char[8]` from `"abc"` is refused. A type Cove does not know stays refused, since C may compute `_Float16` with more precision until it is stored (audit round 3).
- **Later values of `return a, b;`** and the right of a comma run exactly once, so a call moves there when nothing before it matters (audit round 3).
- **A name after `::`** is not the variable's: `lib::len` beside a local `len` (audit round 3).
- **Fixes after the last audit round**, found by one more review, take `src/` above its budget, to 493 lines of code and 643 in all, since the user wants wrong suggestions fixed even then:
    - a number literal in a variable of a type parameter bounded by `ops::Float`, whose type Cove gives the literal only there, gets the cast `(T)`;
    - what a macro reaches through other macros counts as its own (`close_names`): `__LINE__`, `__COUNTER__`, the variable's name, and an atomic operation or `va_arg`, which make a macro without parameters an effect;
    - a use inside `__builtin_constant_p(…)` is refused.
- **Rounding.** A product after a comma counts too. The message is "The C compiler may round the product otherwise where it is used on line N.". The rule leaves out integer products and always holds for a product with a matrix operand.
- **String literals** are `FIXED`, those with macros such as `PRId64` included.
- **Bit-fields** get a cast only when the variable is a number or a pointer.
- **Bounds of a range** `a[x:b]` keep parentheses around an initializer that is not primary.
- **`instance_fields`** copies the whole `Field` and replaces its type, instead of listing every member, so that a new member is not lost.
- **Invariant of `Changed`:** a local absent from it is fixed. Whoever adds a way to change a local must add it to `changed_in`.

---

## Notes

[^budget]: The prototype holds everything above and works in the extension. It adds 433 code lines, 560 in all, under `src/`; about ten of them are too long and must be wrapped. It adds 28 code lines, 39 in all, under `editors/vscode/`. About 140 of the `src/` lines are the refusals and their messages. The user asked for messages that name the exact reason, and each message is one or two lines. Leaving out the casts would save about 25 lines and refuse about 40 of the 385 variables of std that are allowed now.

[^one-use]: Other editors offer it for constants. It needs a second action and a second answer from the query, and a variable that is only partly inlined has its value computed twice.

[^comments]: The alternative is to delete a comment on the declaration's own line with it. A kept comment is seen and deleted by hand, while a deleted one is lost without notice. In std, where many declarations have a trailing comment, kept ones are left on lines of their own.

[^trial]: The prototype was tried on every local variable with an initializer in `lib/std`, `tests/std` and `tests/run`, by inlining all that were allowed, again and again until none was left, and running the programs.

    | | Variables | Allowed | Inlined in the trial | Checks after |
    |---|---|---|---|---|
    | `lib/std` | 1527 | 385 | 399, target files for x86-64 included | std's tests pass: 741 in debug, 716 in release, 736 with asserts and `-march=native` |
    | `tests/std/source` | 3660 | 169 | 167 | 741 tests pass |
    | `tests/run` | 1142 | 204 | 196 | all 116 programs print what they should |

    Of the 1402 functions in the release test program of std, 1239 are the same machine code before and after. Of the other 163, 65 use the same instructions in another order; the rest are covered by the tests only. The check of the edited text refused three more variables, all literals whose type decided a type argument.

    Early versions of the prototype changed the meaning of real code in five ways: array elements taken for fixed, `va_arg` in a macro, an `assert`'s text, `__LINE__` in a macro, and a macro naming the variable. Each is now a rule and a test above.

    The most common refusals in `lib/std`: assigned again (217), a call with several uses (196), a value that may change before the use (146), several values from one call (135), declared in a `for` head (101), a type Cove does not know, nearly all vector builtins (93), an address taken (87), a brace list (84).
