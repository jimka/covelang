# Diagnostic Fixes — Implementation Plan

## Overview

Quick fixes (Ctrl+.) in the VS Code extension for eight kinds of errors and warnings where cove already knows the correction: the seven the user chose (2026-12-24) and the one that exists today, the import of a C name that is not visible. cove computes each fix where it reports the diagnostic: a title and exact text edits. With `cove check --index`, it prints each fix as a `fix` line on stderr, after the diagnostic it belongs to. [`parseDiagnostics`](editors/vscode/check.js#L349) attaches the fix to the diagnostic, and one new provider, `editors/vscode/fixes.js`, offers it, with no code per message.

Because the fixes travel with the diagnostics, they arrive also when the check stops before it writes an index, as `unknown module 'io'` makes it. The index's `hidden` lines and their quick fix (`importFor` in [editors/vscode/imports.js:213](editors/vscode/imports.js#L213)) move onto the same mechanism and are deleted.

**Budget (hard), measured by the commands in Verification.** A changed line counts as one added and one removed.

| Part | Added code lines | Added lines with comments and blanks |
|---|---|---|
| `src/`, the mechanism and cases 1, 2, 3, 4, 6, 7 and the C name | 240 | 350 |
| `src/`, case 5 (step 6 alone) | 90 | 130 |
| `editors/vscode/` | 70 | 105 |

About 60 lines are removed. If a part passes its limit, stop and report. Do not trim by adding special cases. Case 5 is the last code step and nothing depends on it, so the rest can be finished without it.

---

## Architecture Decisions

### A fix follows its diagnostic on stderr

`fix(title, edits)` in `src/support/diag.h` works as `note` does: it belongs to the last error or warning. It is dropped with a repeated error, and postponed with a postponed one. The precedent is `note` ([src/support/diag.cpp:218](src/support/diag.cpp#L218)), whose two rules, `g_repeated` and `g_postponed_last`, it shares.[^stderr]

It prints only when `set_fixes(true)` was called, which `run_program` does for `cove check --index` on stdout. `cove check`, `build`, `test` and `query` print what they print today.

### The format of a `fix` line

`fix`, the title, then three fields per edit: the offsets in bytes where the replaced text begins and ends, and the new text. Fields are separated by tabs. Offsets count from 0 in the text of the diagnostic's file as the check read it. An insertion has two equal offsets. In every field, a backslash, a newline and a tab are written `\\`, `\n` and `\t`. Edits of one fix do not overlap, and insertions at one offset apply in the order given. All edits are in the diagnostic's own file.

With `|` for each tab, for `int main() { std::string::Str s; … }` alone in a file:

```text
main.cove:1:14: error: unknown module 'std' in 'std::string::Str'; is it imported?
    1 | int main() { std::string::Str s; return 0; }
      |              ^
fix|Import 'std::string'|0|0|import std::string;\n\n|13|24|string
```

### One place decides whether a fix is printed

`offer(module, title, edits)` in the new `src/sema/fixes.cpp` calls `fix` only when the module is in the source root (`Module::in_source_root`) and `edits` is not empty. Every fix goes through `offer`. A diagnostic in std or in a `COVE_PATH` module therefore never has a fix.

### What exact means here

A fix is offered only if applying it removes the diagnostic it belongs to. It may uncover another error: `Import 'std::libc::io'` for `io::File` removes `unknown module 'io'`, and the next check then says that module has no `File`. Where cove cannot write a correct edit, it prints no fix.

### An import goes above the file's last import

| The file | The place | The text |
|---|---|---|
| has imports, C headers included | the `import` keyword of the last one | `import std::io;\n` |
| has none; its first declaration has a doc comment or another comment directly above it | that comment's start | `import std::io;\n\n` |
| has none, otherwise | its first token, an `#if` line included | `import std::io;\n\n` |

These places are correct whatever stands around them: a comment or an export line after the last import's `;`, a `#!` line, a licence comment, a module doc comment.[^place] The first token is the earlier of the first of `Module::tokens` and the first of `Module::skipped_tokens`, since `drop_skipped_lines` moves decided `#if` lines to the second. The comment comes from `doc_comment(module.comments, first.loc.line, 0)`; signature line 0 matches no trailing comment.

### One function answers how a file names a module

`reach_module(module, target, edits)` returns the name by which `module` calls the module `target`:

| The file | Returns | Adds to `edits` |
|---|---|---|
| has `import std::io;` | `io` | nothing |
| has `import std::io as sio;` | `sio` | nothing |
| does not import `std::io` | `io` | the import, unless `edits` holds it already |
| imports `x::io` and not `std::io` | nothing: `io` is taken | nothing |
| is `std::io` itself | nothing | nothing |

An import a file already has is never added again, as importing a module twice is an error. Every case below that needs a module uses this function.

### The eight kinds

| Diagnostic | Fixes, by title | Edits |
|---|---|---|
| 1. `unknown module 'io' in 'io::printf'` | `Import 'std::io'`, one per module that matches; `Write 'sio::'` when that module is imported already | `reach_module`'s, and the written path replaced by the returned name where it differs |
| 2. `'Str' is not declared` with a note naming an import that declares it | `Add 'Str' to the import of 'std::io'` and `Write 'io::Str'`, for each such import | the list entry; the qualifier inserted |
| 3. `'[a:b]' needs 'import std::slice;'`, and the same for `'[]'` | `Import 'std::slice'` | `reach_module`'s |
| 4. `… needs braces of its own … write '{ 1, 2 }'` | `Add the braces` | an insertion per brace |
| 5. `impl of trait 'Area' for 'P' is missing 'area'` | `Add the missing functions of 'Area'` | one insertion before the impl's `}` |
| 6. `result of 'f()' is unused` | `Cast to (void)` | `(void)` inserted at the statement's start |
| 7. an error that ends `… is defined in an impl in module 'm', which this file does not import` | `Import 'm'` | `reach_module`'s |
| A C name or tag that is not visible or not in the C file, which module `m` exposes | `Import 'm'` | `reach_module`'s |

### Case 1: which modules match

For a path of n segments, take its first k segments, k from n − 1 down to 1. The modules that match are those of `importable_modules` whose path ends with these k segments. The first k with a match decides. The module itself is left out, and a test file is left out unless the file is one.

| Written | k | Matches | Use becomes |
|---|---|---|---|
| `io::printf` | 1 | `std::io`, `std::libc::io` | `io::printf` |
| `std::string::Str` | 2 | `std::string` | `string::Str` |
| `libc::io::puts` | 2 | `std::libc::io` | `io::puts` |
| `std::nope::x` | none | none | no fix |

### Case 2: every import that declares the name

`note_imported_declaration` stops at the first import today. It goes on to the others, so that each import that declares the name has its note and its two fixes. A fix is offered only when `exported_declarations` gives exactly one declaration, since two make the name ambiguous.

The list entry's edit is by the import statement's form:

| Import | After |
|---|---|
| `import std::io;` | `import std::io { Str };` |
| `import std::io as s;` | `import std::io as s { Str };` |
| `import std::io { File };` | `import std::io { File, Str };` |
| `import std::io { File, };` | `import std::io { File, Str, };` |
| `import std::io { };` | `import std::io { Str };`, blanks aside |
| `import std::io { * };` | no list fix: `*` brings all it can; only `Write 'io::…'` |

### Case 4: braces are inserted, not the items rewritten

`braced_fix` already walks the items and builds the message's text. It also records an insertion for each brace: `{ ` where an aggregate's first item starts, ` }` after its last item. Comments and line breaks between the items stay. Where `braced_fix` returns false, the message shows `…` and there is no fix.

### Case 5: the functions as the trait declares them, with a body that traps

One fix adds every missing function. It is offered after the last of the impl's errors, all of which stand at one place, so Ctrl+. shows it once.

Each function is the trait's own text, from the declaration's first token (`DeclGroup::loc`) to `Decl::signature_end`, with only the names replaced that the impl's file must write otherwise. Its body is `__builtin_trap();`. That body compiles for every return type, with no warning about a missing return, and a call of it stops the program.[^trap]

```cove
trait Key<L> {
    L key() const;
    int compare_key(const L *form) const;
}
```

In a file with `import std::ops;` and `import std::string;`, `impl ops::Key<string::Str> for P {\n}` becomes:

```cove
impl ops::Key<string::Str> for P {
    string::Str key() const {
        __builtin_trap();
    }

    int compare_key(const string::Str *form) const {
        __builtin_trap();
    }
}
```

A name in the declaration is written as follows:

| Name | Written |
|---|---|
| `Self`, the function's own type parameter | as it is |
| the trait's type parameter | its argument in the impl's head: a built-in, vector or matrix type or a type parameter as `describe_type` spells it, a struct, union or enum as the next row; any other argument gives no fix |
| a declaration of a Cove module | as it is, unqualified, where the impl's file finds that declaration by that name (`find_unqualified`); else `m::Name`, `m` from `reach_module` on its module, when that module exports it alone |
| a C name | unqualified; when the impl's file does not see it, `reach_module` on the module that exposes it |
| anything else, as `struct X` written with its keyword | no fix |

If one name of one missing function cannot be written, there is no fix. An import a name needs is added by the same fix.

### Case 6: only where a cast at the statement's start is right

The fix is offered when the discarded call is the whole expression of a statement, parentheses and `?.` chains aside. It is not offered in a branch of `?:` or `??`, in a comma, in a `for`'s third clause, or for an operator.[^cast] A call with several results takes the cast like any other.

### Case 7: one function reports an impl out of scope

Six errors append `out_of_scope_hint` by hand. They call the new `error_out_of_scope(module, loc, message, name, impl_module)` instead, which adds the hint and offers the import when `impl_module` is not null. A seventh cannot then forget the fix. Two notes in `convert_value`'s report ([src/sema/check_expr.cpp:522](src/sema/check_expr.cpp#L522) and 533) keep `out_of_scope_hint`: an import alone does not remove their error.

### The editor offers a fix only on the text the check read

`parseDiagnostics` keeps the file's text on a diagnostic that has fixes. The provider offers them only while the document's text is the same. After an edit, the fixes return with the next check, about 300 ms after typing stops. The edits therefore always land where cove computed them.

A fix is marked preferred when it is the diagnostic's only one.

---

## Public API

```cpp
// src/support/diag.h
/** One edit of a fix: `length` bytes at `at` replaced by `text`; an insertion for length 0. */
struct Edit {
    Loc at;
    uint32_t length = 0;
    std::string text;
};

/** Print the fixes of later diagnostics (cove check --index), which are otherwise dropped. */
void set_fixes(bool enabled);

/** Whether fixes are printed, for a caller whose edits cost work to compute. */
bool fixes_enabled();

/** Give the last error or warning a fix; dropped or postponed with it, as a note is. */
void fix(const std::string &title, const std::vector<Edit> &edits);

// src/sema/fixes.h
void offer(const Module &module, const std::string &title, const std::vector<Edit> &edits);
std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits);
void offer_import(const Module &module, const std::string &target);
void offer_matching_modules(const Program &program, const Module &module, const NamePath &path);
void offer_declared_name(const Module &module, const Import &import, const Ident &name);
void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const Module *impl_module);
void offer_missing_functions(const Program &program, const ImplInfo &impl, const std::vector<const Decl *> &missing);

// src/sema/names.h: replaces finding_exposer
const Module *exposing_module(const Program &program, const Module &module, const std::string &key);
```

```js
// editors/vscode/fixes.js
module.exports = { registerFixes, fixesFor };   // fixesFor(document, range, context) -> CodeAction[]
```

---

## Internal Structure

`fix` in `diag.cpp` encodes the line once, then goes the way a note goes, so `PostponedDiagnostic` keeps its shape:

```cpp
/** Print the encoded `line` of a fix; PostponedDiagnostic::report for one that was postponed. */
void print_fix(const Loc &loc, const std::string &line) {
    if (!postponed(&print_fix, loc, line) && !g_repeated) {
        emit(line);
    }
}
```

`postponed` treats `&print_fix` as it treats `&note`: `report == &note || report == &print_fix`. `print_fix` stands in the unnamed namespace, declared before `postponed`. `fix` returns at once when fixes are off or `edits` is empty, and passes `edits.front().at` as the place.

`reach_module`:

```cpp
std::string binding = target.substr(target.rfind(':') + 1);   // npos + 1 is 0

for (const Import &import : module.imports.imports) {
    if (import.kind == ImportKind::Module && import.module_name() == target) {
        return import.binding;
    }

    if (import.kind == ImportKind::Module && import.binding == binding) {
        taken = true;
    }
}
```

`offer_matching_modules` returns at once unless `fixes_enabled()`. It keeps the module list in a `static const` local, since every use of an unknown module asks for it and listing walks the search directories. This is safe because fixes print only for `cove check --index`, which checks one program per process; say so in its comment.

---

## Ordered Implementation Steps

1. **`src/support/diag.h`, `src/support/diag.cpp`, `src/main.cpp`: the mechanism.** Add `Edit`, `set_fixes`, `fixes_enabled`, `fix` and `print_fix` as above. In `run_program`, before `run_loaded`, call `cove::set_fixes(opts.index == &std::cout)`. Say in the `--index` line of the help text that fixes go to stderr. Check: `make PROFILE=release` builds, and `make test ONLY='project/test_index project/test_options'` passes unchanged.

2. **`src/sema/fixes.h`, `src/sema/fixes.cpp` (new, with the licence header): `offer`, `reach_module`, `offer_import`**, with one private helper that gives the import's `Edit` by the table in _An import goes above the file's last import_. `offer_import` calls `reach_module`, then `offer` with the title `Import '<target>'`. `offer` drops an empty edit list, so a module already imported gives no fix. The Makefile finds the new file by itself.

3. **The C name, replacing `hidden`.**
    - `src/sema/names.h`, `names.cpp`: move `exposing_module` out of the unnamed namespace and delete `finding_exposer`; `where_to_find` calls `exposing_module(program, module, key)`. In `report_finding`, after the NotVisible warning that names where to find the name, and after the NotInCFile error, call `offer_import` when `exposing_module` gives a module. The warning about an unreadable header has no fix.
    - `src/sema/index.cpp`: delete `Indexer::hidden` (line 794) and its call (line 240).
    - `editors/vscode/index.js`: delete `hidden` from `FIELDS`, the `parseIndex` maps, its reader and its doc comment.
    - Check: `grep -rnw 'finding_exposer' src` finds nothing, and `grep -nw 'hidden' src/sema/index.cpp editors/vscode/index.js` finds no index line.

4. **Cases 1, 2, 3 and 7.**
    - Case 1, `src/sema/resolve.cpp`: lines 671 and 1183 hold the same error. Add one member, `report_unknown_module(path)`, that reports it and calls `offer_matching_modules(_program, _module, path)`; both call it.
    - Case 2, `src/sema/names.cpp`: in `note_imported_declaration`, remove the `return`, and call `offer_declared_name` after each note when `exported_declarations` gives exactly one declaration. The note's text stays.
    - Case 3, `src/sema/check_expr.cpp`: after the error at line 2241, only when the import is what is missing (`element != nullptr && unusable.empty()`), and after the one at line 2333, call `offer_import(*_module, "std::slice")`.
    - Case 7: use `error_out_of_scope` in `report_missing_trait_impl` (`check_impl.cpp:792`), `report_no_static_function` and `resolve_trait_function_of_type` (`resolve.cpp:1279`, `1317`), and in `make_view`, the built-in type's method error and `report_missing_member` (`check_expr.cpp:2122`, `2475`, `2743`). `report_missing_member` takes the module as a new first parameter from its one caller, `report_member_lookup`. Every message keeps its text.
    - Check: `grep -rn 'out_of_scope_hint' src` finds the declaration, the definition, `error_out_of_scope` and the two notes, nothing else. `grep -rn 'is it imported' src` finds one line.

5. **Cases 4 and 6.**
    - Case 4, `src/sema/check_compose.cpp` and `check_internal.h`: `braced_fix` takes a `std::vector<Edit> &braces`. Where it appends `{ ` to the text, it adds an insertion at `item.loc`. Where it appends ` }`, it adds one at `loc_at(*item.loc.file, list.items[at - 1].value->end)`; `at` has passed the last item there. `place_value` calls `offer(*_module, "Add the braces", braces)` after the error when `braced_fix` returned true.
    - Case 6, `src/sema/check.cpp` and `check_internal.h`: `warn_if_discarded` and `warn_unused_result` take `const Loc *cast_at = nullptr`. `check_stmt` passes `&stmt->loc` for an expression statement only. `warn_if_discarded` passes it on through `Paren` and `Chain` and to `warn_unused_result`, and drops it elsewhere. `warn_unused_result` offers the cast after its warning when `cast_at` is set.

6. **Case 5, `src/sema/check_impl.cpp` and `src/sema/fixes.cpp`.** `check_trait_conformance` collects the missing declarations and calls `offer_missing_functions` after its first loop. That function returns at once when none is missing or `fixes_enabled()` is false.
    - Collect the names of a declaration's text: the `NamePath` of each `Type` of kind `Named` and each `Expr` of kind `Name` in the trait module's `ast.all<…>()` that lies in the range, and the bounds of the function's own type parameters. A `Type` of kind `Tag`, `Macro` or `Typeof` in the range gives no fix.
    - The span to replace runs from the first segment, or from `NamePath::c_module` when it is set (resolution drops `m::` from a C name's segments), to the end of the last segment. Type arguments after it are names of their own.
    - Insert at `impl.decl->end_loc`, the impl's `}`. The text starts with `\n` when the impl has items or its `}` is on the line of its head's end (`signature_end`). Functions are separated by a blank line, indented by four spaces.

7. **`editors/vscode/`.**
    - `check.js`: `DIAGNOSTIC` gets a first alternative, `fix\t(.*)`, first so that a fix's text is never read as a diagnostic. `parseDiagnostics` adds each fix to the last error or warning, not to a note, as `diagnostic.fixes`, `{ title, edits: [{ from, to, text }] }`, and sets `diagnostic.text` to the file's text as the check read it, `lines.get(file).join('\n')`. Undo the three escapes in one `replace` with a function, so that `\\n` stays a backslash and an `n`.
    - `fixes.js` (new): `fixesFor` as decided above. It converts a byte offset with `Buffer.from(text).subarray(0, offset).toString().length` and `document.positionAt`. Each action has the kind `QuickFix`, the diagnostic and `isPreferred`. `registerFixes(context)` registers it for `{ language: 'cove', scheme: 'file' }`.
    - `extension.js`: call `registerFixes(context)`.
    - `imports.js`: delete `importFor`, its use in `actionsFor`, the unused `placeKey` import and the text about it in the file's header and doc comments.
    - Check: `grep -rn 'importFor' editors` finds nothing.

8. **Tests**, as _Expected Behaviour_ says. In `tests/project/test_index.sh`, delete the `hidden|source/far.cove|4|12|low` line and add the fixes' grid. In `tests/project/test_vscode.sh`, replace the block on the `hidden` place's fix (from the comment at line 2734 to the assertion ending at line 2757) with the parse and provider checks.

9. **Documents**, as _Documentation Impact_ says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/fixes.h`, `src/sema/fixes.cpp`, `editors/vscode/fixes.js` |
| Modify | `src/support/diag.h`, `src/support/diag.cpp`, `src/main.cpp` |
| Modify | `src/sema/names.h`, `src/sema/names.cpp`, `src/sema/index.cpp`, `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_compose.cpp`, `src/sema/check_impl.cpp` |
| Modify | `editors/vscode/check.js`, `editors/vscode/extension.js`, `editors/vscode/imports.js`, `editors/vscode/index.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/build/commands.md`, `docs/editors.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/README.md`, `.agents/ssot/diagnostics.md`, `.agents/ssot/editor-support.md`, `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

### The grid (`test_index.sh`)

One table-driven test. Each row is a small file, the expected titles in order, and the diagnostic's text. For **each** fix of the row, a short `python3` helper applies its edits to a copy, and the check runs again: that diagnostic must be gone. The edited copy is compared with an expected text where the row says so.

| Row | Titles | Also |
|---|---|---|
| `io::printf` in `main`, no import | `Import 'std::io'`, `Import 'std::libc::io'` | there is no index; the last stderr line is still `cove: note: no index: …` |
| `std::string::Str s`, no import | `Import 'std::string'` | text: `string::Str s` |
| the same with `import std::string;` | `Write 'string::'` | |
| `io::printf` with `import std::io as sio;` | `Write 'sio::'`, `Import 'std::libc::io'` | |
| `std::io::printf` with a module `x::io` imported | none | `io` is taken |
| `std::nope::x` | none | |
| `Str` with `import std::io;` | `Add 'Str' to the import of 'std::io'`, `Write 'io::Str'` | |
| `Str` with `std::io { File, }` and `std::string` imported | both titles for each import | a trailing comma is kept |
| `a[0:2]` without the import | `Import 'std::slice'` | |
| `Q q = { 1, 2, /* c */ 3, 4, …` | `Add the braces` | the second item's error, checked after the first fix, gives nested braces and keeps the comment and the line break |
| an impl missing two functions, one `static`, one with two results; the trait in another module, naming that module's struct and `size_t` | `Add the missing functions of 'Area'` | text; both errors gone; `cove build` prints no warning |
| `impl ops::Key<Str> for P { }` | the same for `'Key'` | text |
| the trait's argument is `int *` | none | |
| `f();` with one result, with two, `p?.m();`, `(g());`, `[[inline]] g();` | `Cast to (void)` | |
| `c ? g() : g();`, `1, g();`, a `for`'s third clause, `a + b;` on a struct | none | |
| a method, a static function and `Tr::m(p)` whose impl's module only a hub imports | `Import 'area'` | |
| a C name another module exposes, a warning | `Import 'low'` | replaces the `hidden` line |

Places of an added import, on the first row's file: a `#!` line and a licence comment first; a module doc comment, then a function with a doc comment; `#if 1` as the first token; a last import with a comment after its `;`; imports then an export line. In each, the check after the fix finds no `unknown module` and no misplaced import.

Other cases:

- `cove check` without `--index` prints no `fix` line for any row.
- An error in a module found through `COVE_PATH` has no `fix` line.
- An error reported twice at one place has its fixes once.

### The extension (`test_vscode.sh`)

- `parseDiagnostics` on an error, its note and two `fix` lines: the fixes are on the error, not the note. A title or text with `\\n`, `\n` and `\t` is read back exactly.
- A fix's text that holds `:1:2: error: x` makes no diagnostic.
- `fixesFor` on a line with a two-byte character before the edit gives UTF-16 positions.
- With the document's text changed by one character, `fixesFor` gives nothing.
- One fix is preferred; of two, neither is.

Manual, in VS Code: Ctrl+. on `io::printf` in a new file offers both modules, and choosing `std::io` clears the error. The Problems view offers the same.

---

## Verification

- While working, after `make PROFILE=release`: `make test ONLY='project/test_index project/test_vscode project/test_c_visibility project/test_check project/test_slice_scope project/test_impl_grid errors/* diagnostics/*'`. `errors/*` and `diagnostics/*` show that no message changed.
- `make lint`, then **one** full `make test` at the very end.
- `make docs` for links and anchors.
- Code lines: `git diff main -- src | grep -E '^\+' | grep -vE '^\+\+\+|^\+\s*($|//|/\*|\*)' | wc -l`; all lines: `git diff main -- src | grep -E '^\+' | grep -v '^+++' | wc -l`. Run both on `editors/vscode` too, and on step 6's commit for case 5.
- Time: `cove check --index` on `tests/std` before and after differs by no more than the noise of ten runs. No module list is made without an unknown module.

---

## Documentation Impact

- `docs/build/editor-index.md`: a new section, `## Fixes`, before `## The extract query`, with the line's format, the escapes, the example above and that a check without an index prints fixes too. Remove `hidden` from the list of kinds (line 90), its description (line 227) and its example (line 231).
- `docs/build/commands.md`: the `--index` row says that fixes follow the diagnostics on stderr, with a link.
- `docs/editors/checking-and-navigation.md`: a new section, `## Quick fixes`, after the errors and warnings, with a table of the kinds, what each fix writes, and that fixes return after an edit once the check has run. `docs/editors.md` lists the section.
- `docs/editors/imports-and-completion.md`: the paragraph on a C name that is not visible links to that section and no longer says where the import goes.
- `ARCHITECTURE.md`: `report_names` and case 7's function in item 3 and 4, the `fix` lines in item 7, `fixes.js` in place of `importFor` and the `hidden` place in item 9.
- `.agents/ssot/diagnostics.md`: the user's decision of 2026-12-24 with its seven cases and "list every module, prefer none", and this plan's choices. `editor-support.md` and `editor-index.md`: `hidden` is gone; the gaps of _Non-Goals_. Update the index lines in `README.md` there.
- The spec does not change: no rule of the language does. Nothing under `lib/` changes, so the API reference stays.

---

## Potential Challenges

- **Fields on a `Diagnostic`.** VS Code hands the provider the extension's own objects in `context.diagnostics`, which is how `vscode-languageclient` carries `data`. The manual check covers it.
- **Other branches.** `feature/instance-depth-through-fields` changes `src/sema/index.cpp` and `test_index.sh` in other places. This plan depends on none of it; resolve conflicts by keeping both.
- **A note per import.** Step 4 changes the output where two imports declare one name. If an `expected.txt` changes for that reason alone, update it.

---

## Critical Files

- `src/support/diag.cpp`: `note`, `postponed`, `g_repeated` (the precedent).
- `src/sema/names.cpp`: `note_imported_declaration`, `where_to_find`, `report_finding`.
- `src/modules/imports.h` (`Import`, its places) and `src/modules/module_graph.h` (`importable_modules`).
- `src/program.h`: `Module::tokens`, `skipped_tokens`, `comments`, `in_source_root`.
- `src/sema/lookup.h`: `find_unqualified`, `exported_declarations`.
- `src/parse/ast.h`: `NamePath`, `Decl::signature_end`, `ImplDecl::end_loc`, `Initializer::end`.
- `editors/vscode/check.js`: `parseDiagnostics`, `showDiagnostics`.

---

## Non-Goals

- Names from modules that are not loaded, spelling suggestions, completion that adds an import, and rewrites that answer no diagnostic. Later plans can use `fix`, `reach_module` and `offer`.
- The other lines a C name's message can name (`import c "h";`, `export c "h";`), and the import for an undeclared name that a note calls a C name: not among the chosen cases. The message still says what to write.
- A cast for an unused operator result, or inside `?:`, `??`, a comma or a `for` clause: the warning still says what to write.
- Fixes in files outside the source root, and one fix over several files.
- A command that applies every fix at once.

---

## Notes

[^stderr]: The proposal was `fix` lines in the index on stdout, printed also when the check stops early. The extension takes an empty stdout as "no index" and keeps the earlier one (`update` in `index.js`), and `cove query` and other readers do the same, so an index that holds only fixes would need a new state everywhere. A line on stdout would also have to name its diagnostic again, by place and message. On stderr the order says it, and the rules for repeated and postponed diagnostics apply without more code.

[^place]: The old fix wrote the import on the line after the last import's `;`, or as the file's first line. The first is wrong when an export line or a comment that spans lines starts on that line. The second goes before a `#!` line, which must be first, and above a module doc comment, which then no longer documents the module.

[^trap]: Tried on 2026-12-24 with `build/release/cove`: `__builtin_trap();` as the whole body of a `void`, an `int`, a static, a two-result and a generic function compiles without a warning, while an empty body gives clang's `-Wreturn-type` for the ones that return a value and silently does nothing for `void`. `static_assert(false, …)` would keep the whole program from building until every function is written. An `abort()` needs an import.

[^cast]: Tried the same day: `c ? (void)g() : g()` is an error, since both branches must be `void`. Casting the whole `?:` or an operator's expression needs parentheses around it, and the AST does not hold where such an expression ends. `(void)q?.m()`, `(void)(g())`, `[[inline]] (void)g();` and `defer (void)g();` pass without a warning.

---

## Implementation Notes

- **Size.** Parts 1 and 3 fit in code lines: `src/` without case 5 adds 240 (limit 240), and `editors/vscode/` 54 (70). Case 5 adds 103 against 90, after a rewrite that halved the overrun and a fix from the audit that added 4. With comments and blank lines `src/` adds 518 against 480 (372 and 146), `editors/vscode/` 95 against 105. Pending the user's review.
- **A trait impl's missing functions are reported first (step 6).** The plan offered the fix after `check_trait_conformance`'s first loop, which also reports mismatched functions, so the fix could have followed one of those errors. The first loop now reports only missing functions, and the second checks those the impl defines. No expected output changed.
- **Instances as a trait's type argument give no fix.** `impl ops::Key<List<int>> for P` is among "any other argument" of the case 5 table; so is a qualified argument, `const int`.
- **A trait's type argument is written as the impl's head has it**, after the audit, instead of as `describe_type` spells its type: `types::int64_t` was written `long` and `io::FILE` `struct _IO_FILE`. `describe_type` still spells built-in types and `struct X`.
- **Traits in an impl's head or a bound give no import fix.** `'ops::Add' does not name a trait` and `unknown trait 'Tr'` are messages outside the plan's cases and do not mention the import; recorded as a known gap. Pending the user's review.
- **`offer_declared_name` checks that the name is not ambiguous**, instead of its caller, so the exact condition stands with the edits it guards.
- **Names the parser adds** (`Self` of `self`, `va_list` of `...args`) are told by the source text at their place, which is another, instead of by kind.
- **Of a diagnostic both builds of a project report, the extension shows the last check's** (`runCheck` in `check.js`, two lines). It showed the build's that was checked first in the session last, whose fixes may be for an older text, so that no fix was offered.
- **The checks of case 7 use a trait impl in its type's module**, as the orphan rule allows it in no other place than the type's or the trait's module.
- **Not verified:** the manual steps in a real VS Code. `test_vscode.sh` runs the provider against its stub.
