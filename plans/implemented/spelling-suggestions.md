---
depends-on: [unimported-names, extract-function-kept-declarations]
---

# Spelling Suggestions — Implementation Plan

## Overview

When a name is misspelled, cove asks whether the name one letter away was meant, and gives a fix that writes it, which the VS Code extension already shows as a quick fix. With `|` for each tab of the `fix` line:

```text
main.cove:3:9: error: module 'std::io' has no declaration named 'prinft'
main.cove:3:9: note: did you mean 'printf'?
fix|Change to 'printf'|37|43|printf
```

One new function, `suggest_spelling` in [src/sema/fixes.cpp](../src/sema/fixes.cpp), does this for every kind of name. Each place that reports an unknown name calls it with the lookup that has just failed, and a name is suggested only if that same lookup finds it. No list of candidates is built per kind of error.

The plan also closes a gap in the warning `'printf' is not visible here`: with `import std::io;` in the file, `io::printf` is offered first.

The branch starts from the tip of `feature/extract-function-kept-declarations`. Line numbers here are of commit 5aece599, whose files this plan changes that other branch does not touch.

**Size budget (hard), added lines in `src/`:** **170 code lines**, **240 with comments and blank lines**, counted by the commands in Verification. A changed line counts as one added.[^budget] If the count passes a limit, stop and report. `editors/vscode/` does not change.

**Time budget** (release build): no measurable change for a check without errors; at most 1 ms per unknown name.[^time]

---

## Architecture Decisions

### A suggestion is a name that the failed lookup finds

`suggest_spelling` takes the names that exist, keeps those one letter away from the written one, and asks the caller's `fits` about each. `fits` is the lookup that failed, asked for the other name. So a suggestion obeys the same rules of scope, visibility, kind and `static` as the code itself, and the fix always removes its error.[^lookup]

The precedent is `offer_declared_name` and `note_imported_declaration` ([src/sema/fixes.cpp:102](../src/sema/fixes.cpp#L102)): a note after the error, then the fixes through `offer`.

### Names come from the text of the modules in reach

Every name a Cove module declares is an identifier in its text. `suggest_spelling` therefore walks `Module::tokens` of the module and of all modules its imports reach. It adds what those tokens lack:

- the names `module`'s imports bind (`ModuleScope::module_bindings` and `ModuleScope::imported`), as `tokens` starts after the import section;
- the C names the module sees (`Module::c_visible`);
- what the caller passes as `more`: the locals in scope, the keywords, a C struct's fields.

### One edit, no digits, at least three letters

A name is a misspelling of another if exactly one letter is added, left out or replaced, or two neighbours are swapped. The written name has at least three letters. An added, missing or replaced digit does not count.[^one-edit] If more than three names qualify, none is suggested.

| Written | In scope | Suggested | Why |
|---|---|---|---|
| `cuont` | `count` | `count` | two neighbours swapped |
| `psh` | `push` | `push` | one letter left out |
| `Lisst` | `List` | `List` | one letter too many |
| `PRId46` | `PRId16`, `PRId64` | `PRId64` | a swap counts; `4` for `1` is a digit |
| `row2` | `row1` | none | another digit means another name |
| `j` | `i` | none | under three letters |
| `uint32` | `uint32_t` | none | two letters |
| `abc` | `abcx`, `abcy`, `abcz`, `abcw` | none | more than three |

### A note, not part of the error

The text is a note, `did you mean 'x'?`, or `did you mean 'x' or 'y'?`, at the misspelled name itself. In `Point::mkae(1)` the error stands at `Point` and the note at `mkae`. Each name has the fix `Change to 'x'`, one replacement. The errors' own texts do not change.

### The suggestion stands beside a module that declares the name

Where another module declares exactly the written name, that note and its import fixes stay as they are and come first; the suggestion follows if a name in scope is one letter away. Both are true, and cove cannot tell which was meant.

### Names of modules that are not imported are not suggested

`prinft` in a file without `import std::io;` gets no suggestion.[^unimported]

### The warning about a C name offers the imported module's function

`std::io` declares its own `printf`. For a C name that is not visible (`NotVisible`, `NotInCFile`), `report_finding` calls `note_imported_declaration` before it offers the import of the module that exposes the C name. `fprintf`, which `std::io` does not declare, keeps its one fix.

---

## Public API

In [src/sema/fixes.h](../src/sema/fixes.h), which gains `#include <functional>` and `#include <string_view>`:

```cpp
/**
 * After a diagnostic that `name` names nothing this file can use: a note for each import whose module declares it as
 * something that fits `use`, with its fixes (spec 2.5); true if there is one.
 */
bool note_imported_declaration(const Module &module, const Ident &name, NameUse use);

/**
 * Whether `written` may be a misspelling of `meant`: one letter, not a digit, added, left out or replaced, or two
 * neighbours swapped, in a name of three letters or more.
 */
bool is_misspelling(std::string_view written, std::string_view meant);

/**
 * After an error that `name` names nothing: a note asking whether a name it may be a misspelling of was meant, with
 * the fix that writes it; for two or three names, all of them, and nothing for more.
 *
 * The names tried are `more`, those `module`'s imports bind, the C names it sees, and every identifier in the text of
 * the modules it reaches, which holds each name they declare.
 *
 * @param fits - whether a name would be right in `name`'s place: the lookup that did not find `name`.
 */
void suggest_spelling(const Module &module, const Ident &name, const std::vector<std::string> &more,
                      const std::function<bool(const std::string &)> &fits);
```

In [src/sema/lookup.h](../src/sema/lookup.h):

```cpp
/** `module` and every module its imports reach, at any depth, each once, the nearest first. */
std::vector<const Module *> reached_modules(const Module &module);
```

In [src/program.h:57](../src/program.h#L57), a field of `NameFinding`:

```cpp
/** Unknown: the locals in scope that the name may be a misspelling of, of the kind `as_type` asks for. */
std::vector<std::string> near_locals{};
```

In [src/sema/check_internal.h:511](../src/sema/check_internal.h#L511), a private function of `Checker`:

```cpp
void suggest_member(const Ident &member, const SemType *target, bool methods);
```

---

## Internal Structure

`is_misspelling` needs no table of distances. Skip the letters both names start with, then those both end with, and look at what is left:

| Written, meant | Left | Result |
|---|---|---|
| `cuont`, `count` | `uo`, `ou` | swapped: true |
| `psh`, `push` | nothing, `u` | one letter: true |
| `row2`, `row1` | `2`, `1` | a digit: false |
| `lenn`, `len` | `n`, nothing | one letter: true |
| `count`, `count` | nothing, nothing | the same name: false |

`suggest_spelling` collects into a `std::set<std::string>`, so that the order of suggestions does not depend on hash tables. It calls `is_misspelling` before `fits`, so a lookup runs only for the few near names.

What each place passes, in the order of the steps:

| Place | `name` | `more` | `fits(meant)` |
|---|---|---|---|
| `report_unknown`, [names.cpp:131](../src/sema/names.cpp#L131) | `path.segments[0]` | `finding.near_locals` and the keywords below | `meant` is in `more`; or `find_unqualified` gives a symbol, not a trait, whose `is_type()` equals `as_type`; or, with no such symbol, a C name of `c_visible` of that kind (`names_type`; for a value `values` or `macros`, and not `names_type`) |
| `error_unknown_module`, [fixes.cpp:319](../src/sema/fixes.cpp#L319) | `path.segments[0]` | none | a module bound as `meant` that has `path.segments[1]` (`exported_declarations` or `c_exported`); else a symbol that `fits(NameUse::Head, …)` |
| `lookup_exported`, [lookup.cpp:535](../src/sema/lookup.cpp#L535) | `{name, loc}` | none | `exported_declarations(target, meant)` has one symbol, not static unless `from.is_test_file`; with no symbol, `target.c_exported.has(meant)` |
| `lookup_trait`, [lookup.cpp:592](../src/sema/lookup.cpp#L592) | `reference[0]` | none | `find_unqualified` gives a trait |
| unknown struct of an impl, [collect_impls.cpp:315](../src/sema/collect_impls.cpp#L315) | `path.segments[0]` | none | `find_unqualified` gives a symbol with `struct_behind` |
| `report_no_static_function`, [resolve.cpp:1265](../src/sema/resolve.cpp#L1265), only if `hidden` is null | `path.segments.back()` | none | `lookup_impl_function(functions, meant, _module, ImplFunctionKind::Static).function` |
| `resolve_trait_method_path`, [resolve.cpp:1381](../src/sema/resolve.cpp#L1381) | `rest[0]` | none | `find_trait_function` gives a function with `self` |
| a function that is not the trait's, [check_impl.cpp:354](../src/sema/check_impl.cpp#L354) | `defined->name` | none | `find_trait_function` gives one that `impl.defined` lacks |
| `bound_member`, [check_type.cpp:369](../src/sema/check_type.cpp#L369) | `member` | none | `bound_function(bound, meant)` of any bound, with `self` |
| `name_arguments`, [check_expr.cpp:827](../src/sema/check_expr.cpp#L827), after its note | `named.name` | none | a parameter from `skipped` on has that name |
| `report_member_lookup`, [check_expr.cpp:2820](../src/sema/check_expr.cpp#L2820), only if `found.function` is null; and `find_member`, [check_expr.cpp:2496](../src/sema/check_expr.cpp#L2496) | the member | the target record's own fields (`fields_of`), as a C struct's are in no module's text | through `suggest_member`: `lookup_member` for a record, `lookup_impl_member` for another type, gives a field, or, if `methods`, a method whose declaration has `self` |

`methods` is `access != nullptr` in `report_member_lookup`, since a designator (`.widht = 1`) has no access and names only fields, and `true` in `find_member`. Where a function of that name exists in an impl the file does not import, the error already offers the import, so the two conditions above leave the suggestion out.

The keywords, in `names.cpp`: for a type `void`, `char`, `short`, `int`, `long`, `float`, `double`, `unsigned`, `bool`; for a value `nullptr`, `true`, `false`.

---

## Ordered Implementation Steps

1. **`src/sema/lookup.{h,cpp}`**: move the loop over reached modules out of `printed_c_tag` ([lookup.cpp:490](../src/sema/lookup.cpp#L490)) into `reached_modules`, and let `printed_c_tag` iterate over its result. Check: `make PROFILE=release` succeeds and `grep -c 'reached.push_back' src/sema/lookup.cpp` prints 1.
2. **`src/sema/fixes.{h,cpp}`**: declare `note_imported_declaration` in the header and take it out of the unnamed namespace. Leave the function where it is, closing the namespace before it and opening it again after it, as `names.cpp` does around `exposing_module`. Add `is_misspelling` and `suggest_spelling` after the unnamed namespace, with the two constants `MIN_MISSPELLED = 3` and `MAX_SUGGESTIONS = 3`, each with its reason in a comment.
3. **`src/program.h`, `src/sema/resolve.cpp`**: add `NameFinding::near_locals`. Where `check_bound` records an `Unknown` finding ([resolve.cpp:928](../src/sema/resolve.cpp#L928)), fill it from a new function `near_locals(name, as_type)`: each name of each scope in `_locals` with `is_misspelling(name, local)` and `is_local_type(*find_local(local)) == as_type`. `find_local` gives the innermost declaration, so a hidden one is not suggested. The names must be taken here, since `report_names` runs after the scopes are gone.
4. **The calls**: add one call of `suggest_spelling` at each place of the table above, directly after the error and its existing notes. In `report_unknown` it goes after `note_declaring_modules` and before the C library's header note. `resolve_trait_method_path` is `static` and becomes a `const` member function to reach `_module`. `check_type.cpp` and `collect_impls.cpp` include `sema/fixes.h`. Check: `grep -rn 'suggest_spelling(' src --include=*.cpp | wc -l` prints 12: the definition, `suggest_member`'s call and ten others.
5. **`src/sema/names.cpp`, `report_finding`** ([names.cpp:212](../src/sema/names.cpp#L212)): if `unseen` and not `finding.is_tag`, call `note_imported_declaration` for `path.segments[0]`, with `NameUse::Type` or `NameUse::Value` by `as_type`, before `offer_import`.
6. **Tests**: as under Expected Behaviour. Update the four `expected.txt` files listed there.
7. **Documents**: as under Documentation Impact.
8. Count the lines, measure the times, run Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/sema/fixes.h`, `src/sema/fixes.cpp` |
| Modify | `src/sema/lookup.h`, `src/sema/lookup.cpp` |
| Modify | `src/sema/names.cpp`, `src/sema/resolve.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_impl.cpp` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/diagnostics/{checked_names,dropped_arguments_debug,macro_arguments,string_pieces}/expected.txt` |
| Modify | `docs/editors/checking-and-navigation.md`, `ARCHITECTURE.md`, `.agents/ssot/diagnostics.md` |

---

## Expected Behaviour

All cases are automatic tests: rows of `fixes.py` in [tests/project/test_index.sh](../tests/project/test_index.sh). The existing `row` helper checks the titles in order and that each fixed file has neither the diagnostic nor another. Add one helper beside it that also checks the note's text, and make the cases one table. The files `own.cove`, `area.cove` and `shape.cove` are that script's.

**With a suggestion.** Each has the note `did you mean 'X'?` and the fix `Change to 'X'`:

| File content (the rest of the file is correct) | Error | X |
|---|---|---|
| `import std::io;` … `io::prinft("a")` | `module 'std::io' has no declaration named 'prinft'` | `printf` |
| `import std::io { prinft };` | the same | `printf` |
| `import std::io;` … `ioo::printf("a")` | `unknown module 'ioo' in 'ioo::printf'; is it imported?` | `io` |
| `struct Pint { … }` with a static `make` … `Pnit::make()` | `unknown module 'Pnit' in 'Pnit::make'; is it imported?` | `Pint` |
| `int count = 1;` … `return cuont;` | `'cuont' is not declared (spec 2.4)` | `count` |
| `int total(int count)` … `totl(1)` | `'totl' is not declared (spec 2.4)` | `total` |
| `enum Color { RED_COLOR }` … `RED_COLR` | `'RED_COLR' is not declared (spec 2.4)` | `RED_COLOR` |
| `T twice<T>(T xvalue) { return xvlaue; }` | `'xvlaue' is not declared (spec 2.4)` | `xvalue` |
| `return nulptr;` | `'nulptr' is not declared (spec 2.4)` | `nullptr` |
| `import std::list { List };` … `Lisst<int> xs = {};` | `'Lisst' is not a declared type (spec 2.4)` | `List` |
| `flaot f = 1;` | `'flaot' is not a declared type (spec 2.4)` | `float` |
| `import c "time.h";` … `clokc()` | `'clokc' is not declared (spec 2.4)` | `clock` |
| the same, `struct tm t` … `t.tm_yera` | `'struct tm' has no member named 'tm_yera'` | `tm_year` |
| `List<int> xs` … `xs.psh(1)`; also `p.psh(1)` and `p?.psh(1)` on a pointer | `'struct List<int>' has no member named 'psh'` | `push` |
| `struct P { int width; }` … `p.widht` | `'struct P' has no member named 'widht'` | `width` |
| the same through `compose P base` | `'struct Q' has no member named 'widht'` | `width` |
| `P p = { .widht = 1 };` | `'struct P' has no member named 'widht'` | `width` |
| `import own;` … `int x` … `x.twcie()` | `'int' has no method named 'twcie' (spec 3.8)` | `twice` |
| `Point::mkae(1)`, `make` static; the note stands at `mkae` | `'Point' has no static function named 'mkae'` | `make` |
| `f(.facotr = 3)`; the note follows `'f' is declared here` | `'f' has no parameter 'facotr' (spec 7.16)` | `factor` |
| `impl Shpe for P` | `unknown trait 'Shpe'` | `Shape` |
| `impl Pont { … }` | `unknown struct 'Pont' in impl; …` | `Point` |
| `Shape::aera(&p)` | `trait 'Shape' has no function named 'aera'` | `area` |
| `x.aera()` on `T: Shape` | `'T' has no method 'aera': no bound of type parameter 'T' declares it (spec 8.7)` | `area` |
| `impl Shape for P` that defines `aera` and lacks `area` | `'aera' is not a function of trait 'Shape' (spec 3.3)` | `area` |

**Several.** With `int rowa` and `int rowb`, `rowc` gives `did you mean 'rowa' or 'rowb'?` and the fixes `Change to 'rowa'`, `Change to 'rowb'`.

**Beside another note.** With a local `state`, `stat` first has the note that `std::posix::stat` declares it, then `did you mean 'state'?`. The fixes are `Import 'stat' from 'std::posix::stat'`, then `Change to 'state'`.

**No suggestion.** The error is printed as before, without the note or a `Change to` fix:

| Content | Why |
|---|---|
| `i = j;`; `row2` beside `row1`; `abc` beside `abcx`, `abcy`, `abcz`, `abcw` | the rule for a misspelling |
| `xs.lenght` on a `List<int>`, whose length is `len` | no name is near |
| `inenr` after the block that declares `inner` | not in scope |
| `Shap` as a value beside `struct Shape` | a type cannot stand there |
| `m::hiden()`, `hidden` static in `m` | the correction would be an error |
| `import std::string;` … `String::from("a")` | `std::string` declares `String`, which its own note says; `string::from` does not exist |
| `prinft("a")` in a file without imports | not imported |
| `p.area()`, whose impl is in a module that is not imported | the import is offered already |

**Not visible.** `import std::io;` and `printf("hi\n")`:

```text
main.cove:4:5: warning: 'printf' is not visible here; module 'std::libc::io' exposes it: import it (spec 2.2)
main.cove:4:5: note: 'printf' is declared in module 'std::io': write 'io::printf', or list it, as in 'import std::io { printf };' (spec 2.5)
```

The fixes, in order: `Add 'printf' to the import of 'std::io'`, `Write 'io::printf'`, `Import 'std::libc::io'`. After each, the file has no diagnostics. `fprintf(nullptr, "hi\n")` has no note, and only `Import 'std::libc::io'`.

**In a macro call.** `TWICE(cuont)` and `TWICE(p.widht)`, with `TWICE(x)` using `x` twice, give each note and fix once.

**Existing tests that gain a note**, and only these four in `tests/diagnostics`:[^prototype]

| Test | New lines, each directly after the error at its place |
|---|---|
| `checked_names` | `main.cove:69:31: note: did you mean 'length'?`, `main.cove:73:12: note: did you mean 'length'?` |
| `dropped_arguments_debug` | `main.cove:13:18: note: did you mean '_last'?` |
| `macro_arguments` | `main.cove:50:28: note: did you mean 'ok'?` |
| `string_pieces` | `main.cove:14:16: note: did you mean 'PRId64'?` |

---

## Verification

- `make PROFILE=release`, then `make test ONLY='project/test_index project/test_vscode project/test_check project/test_c_visibility project/test_c_names project/test_impl_grid errors/* diagnostics/* docs/*'`. `test_vscode` parses the `fix` lines.
- `make lint` and `make docs`.
- Code lines: `git diff feature/extract-function-kept-declarations -- src | grep -E '^\+' | grep -vE '^\+\+\+|^\+\s*($|//|/\*|\*)' | wc -l`, at most 170. All lines: `git diff feature/extract-function-kept-declarations -- src | grep -E '^\+' | grep -v '^+++' | wc -l`, at most 240.
- Time, the median of 15 runs each, this branch and its start in turn: `cove check` of a file with nine `std` imports and no error; of the same file with one `cuont`; and with 500 of them. The first two within the noise; the last at most 0.5 s more. Then `cove check --tests` in `tests/std`, the same as before.
- By hand in VS Code: Ctrl+. on `io::prinft` shows `Change to 'printf'` and applies it.

---

## Documentation Impact

- `docs/editors/checking-and-navigation.md`, Quick fixes: a row for `did you mean 'count'?`, with `Change to 'count'`, one for each name, and what it writes. A short section `Misspelled names` after the table says which names are tried and the rule: one letter, no digit, three letters or more, at most three names. Add to the row of a C name that is not visible that an imported module's own function comes first.
- `ARCHITECTURE.md`: the paragraphs that describe `note_declaring_modules` and `report_names` gain `suggest_spelling`, `NameFinding::near_locals` and `note_imported_declaration` for the warning.
- `.agents/ssot/diagnostics.md`: under Decisions, that spelling suggestions are a feature (user decision, 2026-12-24); under Plan choices, those of this plan (`plans/implemented/spelling-suggestions.md`), marked as not the user's; under Known gaps, the Non-Goals below that leave a misspelling without a suggestion.
- The spec does not change: it states no wording of these errors.

---

## Potential Challenges

- **`lookup_exported` and `lookup_module_level` report errors.** `fits` must use `exported_declarations` and `find_unqualified`, which do not.
- **`lookup_member` returns `Method` for a static function.** `suggest_member` checks `decl->has_self`, or it would suggest a call that is an error.
- **An error may be dropped as a repetition.** Its note and fixes are dropped with it by `diag.cpp`, so nothing is needed here.
- **The rule may look too strict in review.** Widening it brings wrong suggestions back.[^one-edit]

---

## Critical Files

- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `note_imported_declaration` and `offer_declared_name`, the precedent; `offer`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `check_bound`, `find_local`, `report_no_static_function`.
- [src/sema/names.cpp](../src/sema/names.cpp): `report_unknown`, `report_finding`.
- [src/sema/lookup.h](../src/sema/lookup.h) and [src/sema/check_type.cpp](../src/sema/check_type.cpp): the lookups `fits` uses.
- [plans/implemented/diagnostic-fixes.md](implemented/diagnostic-fixes.md) and [plans/implemented/unimported-names.md](implemented/unimported-names.md).

---

## Non-Goals

Each leaves an exact error, only without a suggestion:

- Names of modules that are not imported.[^unimported]
- A misspelled module in an import statement, `import std::iox;`. The check stops there before any module is read, and the candidates are files, not names.
- Two or more mistakes in a name, a missing suffix such as `uint32` for `uint32_t`, and another case of all letters.
- Keywords that start or end statements: `retrun x;` is read as a declaration of `x`.
- Struct tags after `struct`, labels, attributes, swizzles, trait functions named as `T::Tr::f`, and a C struct's fields reached through `compose`.

---

## Implementation Notes

- **The three open questions** (names of modules that are not imported, a misspelled import path, one mistake only) are implemented as the plan recommends. They are plan choices, pending the user's review.
- **`exports_name`** in `src/sema/lookup.h` is not in the plan. The plan gives nearly the same condition at two places, `lookup_exported` and `error_unknown_module`; one function now answers both, so `m::name` is suggested only if the file may use it, a static left out.
- **A local is not suggested in its own initializer.** The plan's rule suggests `count` for `int count = cuont;`, which would read a variable without a value. `add_near` marks as unfit a local whose initializer ends after the name. The same holds for a file-scope variable.
- **The first audit round** found three kinds of wrong suggestion that the plan's rule, "a name the failed lookup finds", allows. Each fix narrows that rule at one place, which every caller reads:
    - `xs.cap` suggested `_cap`, a name internal to std (spec 2.2). A leading `_` now has to be on both names, in `is_misspelling`, as a digit has to be the same. This also stops `_exit` for `exit`.
    - `lines(3)` suggested the variable `line`, and `p.widht()` the field `width`. Whether the name is called now reaches the lookup (see the root fix below).
    - `min` suggested `main`, which is now never suggested (`suggest_name`).
    - A parameter that already has an argument was suggested, `f(1, .facotr = 2)`, so its fix gave another error. `name_arguments` now suggests only a parameter that no other argument is for. The plan expected such a note in `named_arguments`, `indent(2, .depht = 1)`; that line is gone from the table above and from the test, by the coordinator's decision, pending the user's review.
- **The second audit round** found the same cause at `m::name`: `error::error("a")` suggested the type `Error`. `lookup_file_scope` told `lookup_exported` whether a type or a value is wanted, but not whether the name is called, so `m::lines(3)` still suggested a variable `line`.
- **The third audit round** found the rest of that cause: `hash::hash(1)` suggested the trait `Hash`, which is no longer suggested where a type or a value is wanted. In `m::T::f`, `impl m::T`, `impl m::Tr for T` and a bound `T: m::Tr`, a function of `m` was still suggested.
- **The root fix.** All three rounds found places where the suggestion does not know how the name is used. The coordinator listed the remaining cases to the user: a variable suggested for a called `m::lines(3)`, a function for a misspelled type or trait of a module, and a file-scope variable in its own initializer. The user's decision (2026-12-24): "Implement a fix for those, even if it is above budget." `NameUse`, moved to `src/program.h` and extended, now goes to every lookup that reports a missing name, in place of three separate flags. `can_stand` in `src/sema/lookup.cpp` judges a Cove or C name by it.
- **The fourth audit round**, before the root fix was applied, found that a file-scope name hidden by a local was suggested: with a global `count`, `int count = cuont + 1;` became `int count = count + 1;`, without an error. `NameFinding::near` therefore keeps every similar local, also one that cannot stand in the place, and one that cannot hides the file-scope name. The variable whose declaration holds the name is such an entry too, which is the fix of the third case. The round also found a function-like macro suggested where it is not called, now refused, and that a method is suggested for a member that is read, which stays as a choice, since the name is right and the next error says to call it.
- **The budget** of 170 code lines and 240 in all was lifted by the user for the root fix alone; the diff has 271 and 380. Without it, it had 174 and 243. `fixes.h` does not include `<string_view>` itself, and `reached_modules` stands after `printed_c_tag`, whose loop it takes over.
- **A fix does not always remove its error**, as the plan's first architecture decision claims. The name it writes is one the failed lookup finds, so that error goes, but another may take its place where more than the kind of the name decides: a name the import list already holds, a variable where a constant is needed, a generic without its type arguments. `.agents/ssot/diagnostics.md` lists these cases under Known gaps.
- **The audit of the root fix** found two places it missed. The note that an imported module declares a C name that is not visible ignored that the name is called, so a variable `abs` of a module was offered for `abs(-1)`; every name finding now has its `use`. And a function pointer was told by its written type alone, so `auto handler` got no suggestion; the checked type now tells, but for `m::name`, whose error comes first. A variable is also suggested in a `sizeof` in its own initializer, as in `malloc(sizeof(*node))`. The second round found that this made types suggested inside the operand, `sizeof(*nod)`; a type is now suggested only as the whole operand. The third and last round found that `Ndoe *node = nodes;` in a function body, which reads as a multiplication, gets `nodes` suggested for `node`. It is not fixed: it is none of the cases the user listed, and needs 8 to 20 more lines by the auditor's estimate. It is a known gap, for the user to decide.
- **Three names** read `did you mean 'a' or 'b' or 'c'?`; the plan gives the text for one and two only.
- **The token text is not filtered by kind**: a keyword or number that is near is refused by `fits`, so the filter would only add lines.
- **The tests were written after the code**, from the plan's tables. Run on the start point's cove, all 31 that expect a suggestion fail.
- **Two of the plan's expectations** needed another file content: `xs.psh(1)` is `(void)xs.psh(1)`, as `push`'s result must be used, and the four names near `abc` are enum constants, as Cove has one name per declaration.
- **By hand in VS Code** was not done: no editor runs in this session. `test_vscode` parses the `fix` lines, and `test_index` applies every fix.

---

## Notes

[^budget]: Measured, not guessed. A prototype of every step was compiled, linked with the other objects of the release build at 5aece599, and run. Its diff added 176 code lines and 242 in all. Of these, 19 code lines were `note_imported_declaration` moved, which step 2 avoids, which leaves about 160 code lines and 225 in all. About 50 are the two new functions; the rest are the calls, at 3 to 13 lines each. The coordinator's first guess of 120 would cover about half of the places.

[^time]: The prototype, medians of 15 runs with other work on the machine: no error 424 ms, against 426 ms before; one misspelled name 564 ms, against 551; 500 of them 722 ms, against 592, so 0.3 ms each. The file imported nine modules of std. `cove check --tests` of `tests/std` took 2.70 s, against 2.95 s.

[^lookup]: The alternative is a list of candidates for each kind of error: exports with re-exports, members with composed fields and impls in scope, and so on. Cove looks these up by name and has no code that lists them, but for the editor index, which lists more than a file can use. Each such list would be a second copy of a lookup rule. The index's own lists run only after a check without a stopping error.

[^one-edit]: The prototype first allowed two edits in names of six letters or more, as other compilers do. On cove's own tests that suggested `FD_CLOEXEC` for `O_CLOEXEC` and `pipe` for `pipe2`, both real C names that a feature macro hides, and `PRId16` beside `PRId64` for `PRId46`. With one edit and no digits, all six suggestions in those tests are the right name. One edit also needs no table of distances, no ranking and 30 lines less. The price is a name with two mistakes, which gets no suggestion.

[^unimported]: Measured on the 3957 names `cove check --names` lists for std, most of them the C library's. Of 57 common names for variables and functions that the list does not hold, 21 are one letter from a listed one: `item` from `stem`, `head` from `heap` and `read`, `parse` from `pause`, `args` from `Args`. An undeclared `head` is far more often a missing declaration than a misspelled `read`, so the note would mostly be wrong. It would also have to correct the name and add an import in one fix. Once the module is imported, `io::prinft` gets its suggestion.

[^prototype]: The prototype ran on all of `tests/diagnostics` and `tests/errors`, and on the project scripts `check`, `c_names`, `mocks`, `c_probe`, `c_visibility`, `impl_grid`, `scripts`, `unseen_c`, `c_headers`, `index` and `vscode`. Only the five files listed differ. In `tests/errors`, no expected text changes. An earlier version suggested `string` for `String::from`, which `test_index` caught; `error_unknown_module` therefore also looks for the segment after `::`.
