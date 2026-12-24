---
depends-on: [spelling-suggestions, extract-function-kept-declarations]
---

# Missing Cases, Impls and Functions — Implementation Plan

## Overview

Three code actions write the declarations and cases a file lacks, from what the checker knows:

| Where | Title | What it writes |
|---|---|---|
| a `switch` over a Cove enum without all its values and without `default` | `Add the missing cases` | `case BLUE:` and `break;` per missing value |
| a struct that lacks an impl a bound or `Tr::m(p)` needs | `Implement 'Area' for 'P'` | the impl with every function of the trait |
| a call of a function or method nothing declares | `Create the function 'area'`, `Create the method 'scale'` | its definition, with the types of the arguments and of the place the result goes to |

The last two are fixes of errors that exist, through `offer` in [src/sema/fixes.cpp](../src/sema/fixes.cpp). The first has no diagnostic in `cove check`, and gets none: the index prints a new `rewrite` line, which the extension offers at the `switch`.

The branch starts from the tip of `feature/spelling-suggestions`. Line numbers are of commit 7aed81b2.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:[^budget]

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **430** | **640** |
| `editors/vscode/` | **40** | **60** |

If a count passes its limit, stop and report.

**Time budget** (release build): no measurable change for `cove check`, and at most 10 ms for `cove check --index` of a file with 300 incomplete switches.[^time]

---

## Architecture Decisions

### A `rewrite` line in the index carries an edit without a diagnostic

Only clang reports missing cases today: `-Wswitch`, on by default, warns when `cove build` or `cove run` compiles the C. `cove check` runs no C compiler and says nothing.

The information the action needs is already kept for the index: `Program::enumerator_values` ([src/program.h:429](../src/program.h#L429)) and each expression's type. `write_index` walks the `switch` statements and prints one line per incomplete one. A check without `--index` does no work.[^wswitch]

The precedents are the `skip` lines, which the index prints from facts of the check, and the `fix` lines, whose format the edits keep.

### Two enumerators with one value are one case

A value is covered if a case names any enumerator with that value, as clang counts and as C requires, since two cases with one value are an error. The first enumerator in the enum's order is written.

```cove
enum Kind {
    ROUND,
    FLAT = 4,
    OLD = 4,
    LAST,
}
```

| Cases in the switch | Written |
|---|---|
| none | `ROUND`, `FLAT`, `LAST` |
| `OLD` | `ROUND`, `LAST` |
| `ROUND`, `FLAT`, `LAST` | no line |
| `ROUND`, `default` | no line |
| `ROUND`, `(Kind)4` | no line: a value that is no enumerator's name is not evaluated here |

There is no line either if Cove cannot tell the value of an enumerator (`enumerator_values` starts with `-`).

### Each missing case gets `break;`

`break;` keeps what the program does now for that value: nothing. It also keeps the behaviour of a last case without `break`, which falls into the new one and leaves the switch. The labels stand at the `switch`'s indentation, one per value, without blank lines, as [docs/conventions.md](../docs/conventions.md) and std's switches have them.

### One writer for names and types

`DeclarationWriter` ([src/sema/fixes.cpp:123](../src/sema/fixes.cpp#L123)) already writes a trait's declaration as another file must spell it, adding imports. It gets the module and the trait instead of an `ImplInfo`, so that an impl that does not exist yet can use it, and a function `type_text` that writes a checked type. All three actions write their names through it: `color::BLUE`, `ops::Eq`, `color::Box<color::Q>`.

`type_text` gives none for a type that needs text on both sides of the name (a pointer to a function or array), a type parameter, a type declared in a function, `nullptr`'s type and any type Cove cannot tell. An action that needs such a type is not offered.

### A type is written as its declaration writes it, where there is one

`size_t` and `unsigned long` are one type to the checker. So for a variable or parameter, and for the function whose `return` holds the call, the text of the declaration is used. `parameter_text` of extract function does this already ([src/sema/extract.cpp:490](../src/sema/extract.cpp#L490)). Any other expression gets `type_text`.[^typedef]

| Argument | Declared | Parameter |
|---|---|---|
| `n` | `size_t n` | `size_t n` |
| `s.xs.len()` | returns `size_t` | `unsigned long len` |
| `p.x` | `int x;` in a struct | `int x` |
| `*p`, `1.5f`, `3` | | `P value`, `float value2`, `int value3` |
| `&s.w`, with `const Shape *s` | `int w;` | `const int *value` |
| `"abc"` | | `const char *value` |

A parameter is named after the variable, the member or the method called, else `value`. A name taken already gets `2`, `3` and so on.

### The result's type comes from the place of the call

| The call is | Return type |
|---|---|
| a whole statement | `void` |
| `T x = f();`, `x = f();` | `x`'s |
| `return f();` | the enclosing function's |
| an argument of a function whose type is known | the parameter's |
| `int n, Error e = f();` | `(int, Error)` |
| a condition of `if`, `while`, `do` or `for`, or an operand of `!`, `&&` or `\|\|` | `bool` |
| anything else: `f() + 1`, `auto x = f();`, `(void)f();`, `c ? f() : 2`, `n += f();`, `int n, _ = f();` | not told: no fix |

### The names given to an undeclared function are bound

**This changes a rule.** Today name resolution binds no name passed directly to a callee nothing declares, since the callee could be a macro only the C compiler knows (`MacroRole::Unknown`, [src/sema/resolve.cpp:1847](../src/sema/resolve.cpp#L1847)). So the type of `n` in `helper(n)` is unknown, and no function could be written for nearly any call.

Resolution now binds these arguments and drops what it would report about them. By the time types are checked, libclang has said whether the callee is declared at all (`Program::c_name_answers`). If nothing declares it, it is no macro, and its arguments are checked as values. The role has four readers:

| Reader | Change |
|---|---|
| [resolve.cpp:1847](../src/sema/resolve.cpp#L1847) | binds |
| `call_type`, [check_expr.cpp:1913](../src/sema/check_expr.cpp#L1913) | checks the argument if the callee's answer is `CAnswer::Unknown` |
| `macro_arguments` in `index.cpp` | none: treats the role as a value already |
| `unused_imports.cpp` | none: runs only after a check without errors |

Two results are visible, and both are exact: the index has `use` lines for such names, so hover and references work on them, and a wrong member in such an argument, `helper(p.nope)`, is reported beside the undeclared function.

### Where the text goes

- A function or a new impl goes above the declaration at file scope that holds the error, and above that declaration's doc comment. A helper so stands before its caller, as the conventions ask.
- A method goes to the end of the first inherent impl of its struct in the file, if there is one.
- The body is `__builtin_trap();`, as in `Add the missing functions of …`. It compiles for every return type and stops the program if called. The user writes the body and the doc comment.

---

## Public API

In [src/sema/fixes.h](../src/sema/fixes.h):

```cpp
/**
 * After the error that nothing declares `callee`, the name a call calls: offer its definition above the declaration
 * around the call, or, with `owner`, the struct a method was looked up in, in that struct's impl. Nothing where a type
 * of the call cannot be told or written.
 */
void offer_function(const Program &program, const Module &module, const Ident &callee, const SemType *owner);

/** After an error at `loc` that `type` has no impl of `trait` with `trait_args`: offer one, if a struct's (spec 3.5). */
void offer_impl(const Program &program, const Module &module, const Loc &loc, const SemType *type, const Symbol &trait,
                const std::vector<const SemType *> &trait_args);

/** Write `module`'s `rewrite` lines (docs/build/editor-index.md): edits an editor offers where nothing is reported. */
void write_rewrites(const Program &program, const Module &module, std::ostream &out);
```

In [src/sema/extract.h](../src/sema/extract.h):

```cpp
/** The function definition whose body holds bytes `begin` to `end`, and its impl (moved out of the unnamed namespace). */
std::pair<Decl *, const ImplDecl *> enclosing_function(const Module &module, uint32_t begin, uint32_t end);

/** The declared type of `ref`, a variable, parameter or function, its own qualifiers aside, around a tab for its name. */
std::optional<std::string> declared_around(const SourceFile &file, const LocalRef &ref);
```

In [src/sema/check.h](../src/sema/check.h): `uint8_t object_quals(const Expr *expr);`, moved out of the unnamed namespace of [check_impl.cpp:98](../src/sema/check_impl.cpp#L98).

In [src/support/diag.h](../src/support/diag.h): `std::string fix_fields(const std::string &title, const std::vector<Edit> &edits);`, the fields of a `fix` line after `fix`, taken out of `fix`.

The index line, five fields, with `|` for each tab:

```text
rewrite|source/main.cove|84|95|Add the missing cases\t129\t129\t    case GREEN:\\n        break;\\n
```

The fields are `rewrite`, the file, the bytes where the rewrite is offered (from the `switch` to its body's `{`), and a fix's title and edits, written as a `fix` line's fields are and then escaped once more as one field. So the line has a fixed number of fields, as every index line must.

---

## Internal Structure

`FunctionWriter`, in `fixes.cpp`, holds the module, a `DeclarationWriter`, the call and the enclosing `Decl`. It runs only for an error under `--index`, and reads the types the checker left on the AST. It walks `ast.all<Stmt>()` and `ast.all<Expr>()` for the node that holds the call, parentheses aside. The types are passed around as text with a tab at the name's place, as `parameter_text` gives them:

```cpp
std::optional<std::string> text_around(const LocalRef &ref, const SemType *type);  // "const P *\t"
std::optional<std::string> result();                                              // the table above
std::optional<std::string> parameters();                                          // "int n, const char *value"
```

`text_around` first asks `type_text`. Only if that can write the type may `declared_around` replace its text, as a declaration's text could name a type parameter or a local type.

`declared_around` gives none, and `type_text`'s text then stands, for an array, `auto`, a type the function declares and a parameter without a place (`self`).

`parameters` adds `const` for `&x` and for an array when `object_quals` of the object has it, and for a string literal. The checker's type for these leaves it out. If the pointee is itself a pointer, there is no fix.

In `resolve_macro_argument`, case `Unknown`, inside the `if`, after the existing finding:

```cpp
// Bound for the case that nothing declares the callee; its own error then stands for what is wrong here.
size_t findings = _module.name_findings.size();
std::vector<PostponedDiagnostic> dropped;
Loc end = loc_at(*_module.file, static_cast<uint32_t>(_module.file->text.size()));
Postponement outer = postpone_diagnostics({.into = &dropped, .from = callee->loc(), .to = end});
resolve_expr(arg);
postpone_diagnostics(outer);
// ... erase the name findings from `findings` on
```

The postponement is needed: an error counted here, such as an unknown module in `helper(m::x)`, would stop the check before it reports `helper`.

---

## Ordered Implementation Steps

Steps 1 to 4 are one commit, 5 and 6 the second, 7 the third. Documents and tests go with the commit they describe, as the commit skill says.

1. **`src/sema/fixes.cpp`, the writer.** Give `DeclarationWriter` the fields `program`, `module`, `trait`, `trait_args` (`std::vector<std::optional<std::string>>`) and `edits`. Move its `argument` out as a free function that `offer_missing_functions` calls to fill `trait_args`. Add `c_name` (the visibility test now inside `name_of`), `type_text` and `definitions` (the loop now in `offer_missing_functions`). Name the body `STUB`. Take `above_comment` out of `import_edit`, and add `declaration_edit` and `impl_edit`. Check: `make test ONLY='project/test_index'` passes with no test changed.
2. **`offer_impl`.** Refuse, in this order: fixes off, a type that is no struct, and a struct of another module when the trait is of another module too (spec 3.5). Write `impl Tr<args> for T {`, the functions and `}`, or `impl Tr for T {}` for a trait without functions.
3. **Its two calls.** In `check_bounds` ([check_type.cpp:277](../src/sema/check_type.cpp#L277)), after the error, if `functions_of(_impls, args[i]).implemented(*bound.sym)` is null, with the bound's `required` arguments. In `report_missing_trait_impl` ([check_impl.cpp:800](../src/sema/check_impl.cpp#L800)), if `impl` is null and the trait has no type parameters. Where an impl exists but is not imported, does not apply or has other arguments, nothing is offered here.
4. **Tests and documents** of the impl fix.
5. **What the types need.**
   - `resolve.cpp`: the snippet above.
   - `check_expr.cpp`, `call_type`: before the loop over the arguments, `bool undeclared` = the callee is a name with `c_answer(…) == CAnswer::Unknown`. In the loop, check an argument of role `Unknown` too if `undeclared`.
   - `check_impl.cpp`, `member_call_type` ([:480](../src/sema/check_impl.cpp#L480)): check the receiver with `check_unread`, then the arguments, then look up the member, so that the fix, which follows the member's error, knows the arguments' types.
   - `check_results.cpp`, `check_destructuring_declaration` ([:158](../src/sema/check_results.cpp#L158)): set each element's `sem` before the call is checked, not after.
   - `extract.cpp`: move `enclosing_function` out of the unnamed namespace. In `parameter_text` with `returned`: read a parameter's or a function's type too, drop every `[[…]]` before the type, and drop `inline`. Add `declared_around`.
6. **`offer_function` and its two calls.** At the end of the "is not declared" branch of `report_unknown` ([names.cpp:147](../src/sema/names.cpp#L147)), after the notes and the other fixes. In `report_member_lookup` ([check_expr.cpp:2826](../src/sema/check_expr.cpp#L2826)), after `suggest_member`, with `target`, whose `const` makes the method `const`. `offer_function` returns at once if fixes are off. It refuses a use that is no call, a call at file scope, named arguments, written type arguments, `...args`, a member written with `->`, which cannot call a method (spec 4.2), and an owner that is no struct of this module or is an instance of a generic.
7. **`write_rewrites`.** Call it in `write_index` ([index.cpp:2500](../src/sema/index.cpp#L2500)) for each module after the `skip` lines. It skips modules outside the source root. A nested `switch` is a line of its own, and its cases are not the outer one's. If the `}` stands alone on its line, insert whole lines at that line's start; else insert at the `}` with a line break first and the `switch`'s indentation last.
8. **`editors/vscode/`.**
   - `check.js`: export `parseFix`.
   - `index.js`: `rewrite: 5` in `FIELDS` ([:27](../editors/vscode/index.js#L27)). The line's entry is `{ from, to, ...parseFix(unescaped(f[4])) }`, kept per file as `rewrites`.
   - `fixes.js`: take `actionOf` out of `fixesFor`. Add `rewritesFor(document, range)`: the rewrites whose bytes the selection touches, of kind `RefactorRewrite`, and none if the document's text is not the one the index read. Register it as a second provider and export it.
   - The stub of `registerCodeActionsProvider` in `tests/project/test_vscode.sh` ([:169](../tests/project/test_vscode.sh#L169)) takes any `refactor.rewrite` provider for change signature's. Let it leave out the one whose function is named `rewritesFor`.
9. Tests as under Expected Behaviour, documents as under Documentation Impact, then count, measure and run Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/fixes.h`, `src/sema/fixes.cpp` |
| Modify | `src/sema/extract.h`, `src/sema/extract.cpp` |
| Modify | `src/sema/check.h`, `src/sema/check_impl.cpp`, `src/sema/check_type.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_results.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/names.cpp`, `src/sema/index.cpp` |
| Modify | `src/support/diag.h`, `src/support/diag.cpp` |
| Modify | `editors/vscode/check.js`, `editors/vscode/index.js`, `editors/vscode/fixes.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/refactoring.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/diagnostics.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are automatic. The first three groups are tables in `fixes.py` of [tests/project/test_index.sh](../tests/project/test_index.sh). Its `row` ([:2939](../tests/project/test_index.sh#L2939)) applies each fix and checks that the diagnostic is gone and no other one came. For rewrites, add a helper that reads the `rewrite` lines from stdout, applies one, and checks that the result has no diagnostic and no `rewrite` line at that switch. Each applied text must also be left unchanged by `cove fmt`.

`color.cove` for the tests holds `enum Color { RED, BLUE }`, `struct Box<T> { T item; }`, `struct Q { int n; }`, `trait Show { int show(Color c) const; }`, `trait Into<T> { T into(const Box<T> *b) const; }`, `int need<T: Show>(const T *t)` and `int need_into<T: Into<long>>(const T *t)`, written over lines.

**Missing cases**

| `switch` | Inserted |
|---|---|
| `Color` of this file, `case RED:` present, `}` on its own line, indented by 4 | `    case BLUE:\n        break;\n` before the line of the `}` |
| the same in another module, `import color;` | `case color::BLUE:` |
| the same with `import color { Color };` | `case color::BLUE:`, as `BLUE` is not listed |
| empty body over two lines; the enum `Kind` above | `ROUND`, `FLAT`, `LAST` |
| `switch (c) { case RED: n++; }` on one line | a line break, the case, and the indentation, before the `}` |
| an enum declared in the function | its constant's plain name |
| a `switch` over an `int` inside a case of the outer | one line, the outer's |
| complete; with `default`; over an `int`; over an enum of a C header; with a case `(Color)1` | no line |
| in a file of std | no line |

**Impls.** The error is `does not satisfy the bound 'Show'` unless given.

| Code | Inserted above the function that holds the error |
|---|---|
| `color::need(p)`, `P *p` | `impl color::Show for P {` … `int show(color::Color c) const {` |
| `color::need_into(p)` | `impl color::Into<long> for P {` … `long into(const color::Box<long> *b) const {` |
| `Map<P, int> m = {};` | two errors, each with its own fix: `Implement 'Hash' for 'P'`, with `import std::hash;`, and `Implement 'Eq' for 'P'`, with `import std::ops;` |
| `color::need(&when)`, `struct tm when` | `impl color::Show for struct tm {` |
| `Area::area(p)` with `trait Area` of this file: `'struct P' does not implement trait 'Area'` | both functions of `Area`, the static one too |
| a bound on a trait without functions | `impl Marker for P {}` |
| `color::need(&b)`, `color::Box<color::Q> b`: type and trait of another module | no fix |
| `color::need(&n)`, `int n`; a type parameter; an enum | no fix |
| the impl exists in a module not imported | only today's `Import` fix |

**Functions and methods.** With `struct P { int x; }`, `int f(P *p, const P *q, int *a)` and a doc comment above `f`:

| Call in `f` | Inserted |
|---|---|
| `int n = area(p, q, 1, "x", a);` | `static int area(P *p, const P *q, int value, const char *value2, int *a) {`, above the doc comment |
| `helper(*p, 1.5f, p.x);` | `static void helper(P value, float value2, int x) {` |
| `five();` | `static void five(void) {` |
| `g(ratio(n));` with `void g(double d)` | `static double ratio(int n) {` |
| `if (test(n))`, `while (!done(n))`, `for (…; more(i); …)` | `static bool …` |
| `return find_name(k);` in `static inline const char *kind_name(Kind k)` | `static const char *find_name(Kind k) {` |
| `size_t n = total(s.xs.len(), text);` | `static size_t total(unsigned long len, Str text) {` |
| `int n, Error e = read_all("x");` | `static (int, Error) read_all(const char *value) {` |
| `helper(&s.w)`, `const Shape *s` | `static void helper(const int *value) {` |
| `p.grow(2);`, no impl of `P` in the file | `impl P {` with `void grow(int value) {`, above `f` |
| the same with an `impl P { … }` in the file | the method at the end of that impl |
| `q.size();` | the method is `const` |
| `self.helper(self.x)` in a const method of `impl Area for P` | `int helper(int x) const {` in an inherent impl, which is made if there is none |
| `auto k = what(1);`, `last(n) + 1`, `(void)drop(1);`, `helper(nullptr)`, `helper(__func__)`, `helper(done)` with `void (*done)(int)` | no `Create` fix |
| `helper(.a = 1)`, `helper<int>(n)`, `int (*fp)(int) = cb;`, a call in a file-scope initializer | no `Create` fix |
| `helper(x)` with `T x` in a generic function | no `Create` fix |
| a method on a struct of another module, on a C struct, on `Box<Q>`, `p->grow(1)`, `p?.grow(1)` | no `Create` fix |

`Create` comes last. Two existing rows of `fixes.py` change: `spawn();` also gets `Create the function 'spawn'`, and `return totl(1);` gets `Change to 'total'`, then `Create the function 'totl'`.

**Arguments of an undeclared function**, as rows of `test_index.sh`:

| Call | Errors | Index |
|---|---|---|
| `helper(n)` | `'helper' is not declared` | a `use` line for `n`, access `read` |
| `helper(nomod::a)`, `helper(P)`, `helper(zz)` | only `'helper' is not declared`, as today | no line for the argument |
| `helper(p.nope)` | `'struct P' has no member named 'nope'` and `'helper' is not declared` | |

No `expected.txt` under `tests/errors` or `tests/diagnostics` changes.[^prototype]

**One build.** Apply `Create` to a call, `Implement` to a bound and `Add the missing cases` to a switch, then `cove build --cflag -Wall --cflag -Werror` succeeds, as `filled.cove` is built today.

**Editor**, in `tests/project/test_vscode.sh`: `parseIndex` reads a `rewrite` line with a newline and a tab in its text. `rewritesFor` gives one `refactor.rewrite` action, at UTF-16 places in a file with `é` before it, when the cursor touches the bytes. It gives none beside them and none once the text differs. `fixesFor` keeps its tests.

**By hand in VS Code:** the lightbulb on `switch` offers `Add the missing cases`; Ctrl+. on an undeclared call offers `Create the function …`.

---

## Verification

```sh
make PROFILE=release
make test ONLY='errors/* diagnostics/* run/* project/test_index project/test_vscode project/test_query project/test_c_names project/test_mocks project/test_c_headers'
# added lines: all, then code
git diff -U0 feature/spelling-suggestions -- src | grep '^+' | grep -v '^+++' | tee added | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' added
# the same two for editors/vscode
```

Time, 15 runs each against the branch's start: `cove check` and `cove check --index` of a file that imports `std::io`, `std::map` and `std::list`; `--index` of a file with 300 switches over an enum of 100; `--index` of one with 500 undeclared calls.

---

## Documentation Impact

- `docs/build/editor-index.md`: the `rewrite` line, after the paragraph on `skip` lines, and in the list of the order of lines. Under the access table, that the arguments of a function nothing declares have `use` lines.
- `docs/editors/checking-and-navigation.md`, Quick fixes: two table rows, and a paragraph on when no function is offered, with the table of places above shortened to one sentence.
- `docs/editors/refactoring.md`: a section `Adding missing cases`: where it is offered, `break;`, no `default`, C enums left out.
- `ARCHITECTURE.md`: stage 3, that such arguments are bound; stage 4, `offer_impl` and `offer_function`; stage 9, `rewritesFor`.
- `.agents/ssot/diagnostics.md` and `editor-index.md`: that the three actions are a feature (user decision, 2026-12-24); this plan's choices as plan choices, not the user's; the Non-Goals below as known gaps. Update the README line.
- The spec, the tour and `docs/std/` do not change.

---

## Potential Challenges

- **A fix follows the last diagnostic.** Never check an expression between an error and its `offer_…` call: a new error in it would take the fix.
- **`FunctionWriter` runs in the middle of checking for a method.** Later expressions have `sem == nullptr`; test for it.
- **`offer_function` finds the call by the address of the callee's `Ident`**, so pass the one in the AST, not a copy.
- **`isPreferred`**: the editor prefers a diagnostic's only fix. An undeclared call with one `Import` fix now has two, so none is preferred. This is intended.
- **`static` in `STORAGE_WORDS`**: adding `inline` there must not change what extract function writes; `test_vscode` checks it.

---

## Critical Files

- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `DeclarationWriter`, `offer_missing_functions`, `import_edit`, the precedents.
- [src/sema/extract.cpp](../src/sema/extract.cpp): `parameter_text`, `enclosing_function`.
- [src/sema/names.cpp](../src/sema/names.cpp): `report_unknown`.
- [src/sema/index.cpp](../src/sema/index.cpp): `write_index`.
- [editors/vscode/fixes.js](../editors/vscode/fixes.js) and `parseIndex` in [editors/vscode/index.js](../editors/vscode/index.js).
- [docs/conventions.md](../docs/conventions.md): Files and modules, Formatting.
- [plans/implemented/diagnostic-fixes.md](implemented/diagnostic-fixes.md).

---

## Non-Goals

Each leaves today's exact error, only without an action:

- **A new warning for missing cases** in `cove check`.
- **C enums.** Cove keeps no list of a C enum's constants.
- **`P::make(1)`** with no `make`. This error stops the check before types are known.
- **A method on a struct of another module.** A fix edits only the diagnostic's file.
- **`impl Tr for T` with functions missing.** `Add the missing functions of 'Tr'` exists and also fills an empty impl.
- **An impl for a built-in or pointer type**, or a generic one for all instances: the action cannot know which is meant.
- **A local that hides an enumerator or type of the same name.** The text written then names the local, and the next check says so.
- **A doc comment on what is written.** It belongs to the later plan for doc comments.

---

## Implementation Notes

- **The three open questions** are implemented as the plan recommends: `unsigned long` for a call's `size_t` that is passed on, no fix for `P::make(1)`, no missing cases for a C enum. They are plan choices, pending the user's review.
- **An empty parameter list is `()`**, not `(void)` as in the plan's table: `docs/conventions.md` and std write it so.
- **More is offered than the plan's tables say.** A function pointer whose variable, parameter or typedef declares it is passed on as declared (`void helper(void (*done)(int))`), where the plan had no fix. An enum's constant, whose type is `int`, is passed as the enum.
- **Less is offered**, as the inserted code would be wrong: a name of the C library (`strlen`), which needs an import; a name with `__`; a C tag that starts with `_`, as in `helper(stdout)`; an impl of `ops::Float` or for a bound whose check was cut off; a trait argument that is a pointer or qualified; an assignment to several targets, `a, b = f();`, of which the plan says nothing; a `switch` with a `defer` directly in its body or with lines the build skips, or in a file with a local or parameter named as a missing enumerator, which the plan had as a non-goal with a wrong insertion.
- **A created function is not `static`** where its caller is an exported generic or `inline` function, which other modules get a copy of and which may name no static (spec 7.5, 8.4). The plan always wrote `static`.
- **Words dropped from a declared type**: `parameter_text` with `returned` drops `inline`, `constexpr`, `atomic` and every `[[…]]`, as none belongs to a return type or a parameter. `atomic` also changes what Extract function writes for a result.
- **Resolution's findings about an argument are dropped with its diagnostics**, over the whole file rather than from the callee on, as clang's analyzer could not tell that the callee is never null.
- **`argument` stays a member** of `DeclarationWriter`, and `enclosing_function` and `object_quals` are declared in a header where they stand. Moving them would have cost lines of the budget.
- **`rewrite` lines follow the `skip` lines of their module**, not all modules' `skip` lines, as `write_index` prints both in one loop.
- **The time budget was first missed**: 65 ms more for 300 incomplete switches, as each missing enumerator searched the file's declarations for a local of its name. One reading of the file's names, and `escaped_field` without a string per character, bring it to 8 ms.
- **The tests were written after the code**, from the plan's tables. Run on the start point's cove, all 32 rows that expect an action fail.
- **`cove fmt`** leaves every inserted text of the tests as it is, except after a comment that stands before a `switch`'s `}`: it then indents that comment as the last case's body. This is a known gap.
- **The first audit round** found five kinds of wrong insertion. The rule each fix restores:
    - A declared type is copied only if every name in it means the same outside its function and impl (`means_same_outside`, which walks the whole type). It looked at the innermost name only, so `const Self *other` was copied to file scope or, silently as another type, into another struct's impl.
    - A created method is `const` if the object it is called on is, which `object_quals` tells for a member or element of a const object, as the check of the call itself does.
    - A parameter is not named after a member that a macro replaces (`replacing_macro`, the function that rejects such a name).
    - An impl is not offered for a trait with a function named as a field of the struct. The names come from the struct's definition, as its fields may not be read yet at the error.
    - The initializer of a `static`, `thread_local` or `constexpr` local gets no function, as a file-scope one gets none.
    - Lines skipped by an `#if`, an advisory finding, were fixed too. To stay within the budget, `a, b = f();` was taken out again and the search for a hiding local covers the whole file instead of the function.
- **The second audit round** found the const of a method or parameter missing for a `constexpr` or `const auto` object, whose type in the checker leaves it out. `object_quals`, the one place that tells an object's qualifiers, now reads it from the declaration. The check of a call's receiver asks the same function, so `cove check` now reports a method that is not const on such an object, as spec 3.1 says; before, only clang did, by a warning. This is a change beyond the plan, in a commit of its own, pending the user's review. A method on a `volatile` object, which no method can take, is no longer offered.
- **The third and last audit round** found a parameter that hides a type a later one needs: `walk(node, node.next)` with `struct node` wrote `node *node, node *next`. A parameter now takes no name that the file's scope has (`find_unqualified`). It came after the last round, so no auditor has read this one line; the round's own programs give no error with it.
- **Wrong insertions that remain**, each rare and known gaps in `.agents/ssot/diagnostics.md`: a missing `const` for `(&c.from).grow()`, for `auto o = &c.from;`, `auto w = c.ends;` or `auto p = PRIMES;` with a `constexpr` array, used later, and for a slice of a const object's array, as the checker's types leave it out there (an earlier gap in const-methods.md); and `case BLUE:` where an enum declared in the function has a `BLUE` too.
- **By hand in VS Code** was not done: no editor runs in this session. `test_vscode` runs the provider, and `test_index` applies every action.

---

## Notes

[^budget]: Measured on a prototype of all steps, built on 7aed81b2: 394 code lines and 553 in all in `src/`, 32 and 39 in `editors/vscode/`. About 20 of the code lines are `enclosing_function` and `object_quals`, moved. By file: `fixes.cpp` 317, `extract.*` 33, the checker 22, the rest 22. The missing cases take about 75, the impls about 90 with `type_text`, the functions and methods the rest. The margin is for lines over 120 characters, which the prototype did not wrap, and for fuller comments.

[^time]: The prototype against `feature/spelling-suggestions`, medians of 15 runs with other work on the machine: `check` of a file importing three std modules 167 ms against 166; `check --index` 237 against 236; 300 incomplete switches over an enum of 100, 61 against 52; 500 undeclared calls, each with a fix, 88 against 84. `check --tests --index` of `tests/std` took 4.14 s against 4.04 s for an earlier base, which is within the noise.

[^wswitch]: Two other sources were considered. Running clang's `-Wswitch` from the editor would cost a compilation per check and needs a check without errors. A query such as `--extract`, asked when the user picks the action, would have to be offered on every `switch` and refuse on the complete ones. The index line costs a walk over the statements and is offered only where it does something.

[^typedef]: The checker's types do not keep typedefs, so `unsigned long len` for a call that returns `size_t` is right but not what a person writes. Following the callee's declaration would need its type written for this file, imports included, for calls, members and operators alike. That is a further step if users miss it.

[^prototype]: The prototype ran on all of `tests/errors` and `tests/diagnostics` and on `test_index` and `test_vscode`; everything passed but the two rows of `fixes.py` named above. `tests/run` and the other project scripts ran only on an earlier base, and passed. The refusal of `->` came last and was tried by hand only. The first version did not hold back the errors of the arguments, and `helper(nomod::a)` then lost the error about `helper`.
