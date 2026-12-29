# Name the Import That a Method Needs — Implementation Plan

## Overview

A type's methods may be defined in another module than the type. When a file calls such a method without importing its module, the error names the module, but only if some other file of the program loads it. This plan makes the error name the module in the other case too, and the editor offers its import as a quick fix:

```text
today: main.cove:5:7: error: 'char *' has no method named 'to_str' (spec 3.8)
after: main.cove:5:7: error: 'char *' has no method named 'to_str'; 'to_str' is defined in an impl in module 'std::string', which this file does not import (spec 3.5)
```

This closes `gap:no-note-for-method-not-loaded` ([.agents/ssot/diagnostics.md:82](../.agents/ssot/diagnostics.md#L82)). Cove already keeps a list of what every importable module declares, for errors such as `'open_file' is not declared`. The list gets the impl functions too, and the errors about a missing member ask it. The change is in `src/sema/`, mostly [module_names.cpp](../src/sema/module_names.cpp), [impls.cpp](../src/sema/impls.cpp), [fixes.cpp](../src/sema/fixes.cpp) and [check_expr.cpp](../src/sema/check_expr.cpp).

**Size budget (hard):** `src/` grows by at most 80 lines of code, and by at most 120 lines with comments and blanks.[^size]

**Time:** a check without a missing member costs nothing more. A check with one reads the kept list, as one with an undeclared name does today:

| Check with a missing member | Measured, release build |
|---|---|
| the list is kept | 0.01 to 0.02 s more |
| a listed file changed since | 0.2 to 0.3 s more |
| the first time after an update of cove or other C flags | 3 to 5 s, once |

---

## Architecture Decisions

### The existing list answers, not a second one

`ModuleNames` ([src/sema/module_names.h:46](../src/sema/module_names.h#L46)) reads every module that an import could name, in a child process, and keeps the result in the header cache with the stamps of the files it read. It already collects each module's impls; `write_names` ([src/sema/index.cpp:3340](../src/sema/index.cpp#L3340)) just writes no line about them. `write_names` gets a line kind `extends`, one per impl function, and `ModuleNames::declaring` finds it by its key as it finds an `export` line by its name.

The precedent is `note_declaring_modules` ([src/sema/fixes.cpp:819](../src/sema/fixes.cpp#L819)), which asks the same list about undeclared names. The file rules follow from the list: it holds the target file that this build would use, a project's test files answer only in a test file, and beside a single file only modules in its own directory are listed.

### A function is found by its type, not only by its name

An `extends` line holds one key: the type the impl is on, then `.m` for a method or `::f` for a static function. A module is named only if it has an impl on the receiver's own type, or on the generic or family that the type belongs to.

The type is written in its mangled form (spec 3.6), which includes the type's module. The mangled form leaves out two things, so the key adds them: where a C header declares a C struct, and the length of an array. Without the first, two headers' different `struct node` would count as one type.

| Impl | Key |
|---|---|
| `impl Point { int doubled() const … }` in any module, `Point` of module `p` | `p__Point.doubled` |
| `impl Point { static Point origin() … }` | `p__Point::origin` |
| `impl<T> Box<T>` | `p__Box.got` |
| `impl Box<int>` | `p__Box__int.only_int` |
| `impl<T: ops::Float> Vector<T> for T<3>` | `T_x3.length` |
| `impl char *` | `char_ptr.to_str` |
| `impl struct node`, `one.h` line 1 | `node@./one.h:1.count` |

For a receiver, several keys are asked:

| Receiver | Keys for `m` |
|---|---|
| `Box<long>` | `p__Box__long.m`, `p__Box.m` |
| `float<3>` | `float_x3.m`, `T_x3.m` |
| `int<3>` | `int_x3.m` only, since a family covers `float` and `double` |

### The question covers what the lookup covers

| Where the lookup searches | Methods | Static functions |
|---|---|---|
| the type itself, or its generic or family | yes | yes |
| a struct it composes, at any depth | yes | no, they are not promoted (spec 5.3) |
| a pointer level that a call through `.` or `?.` passes | yes | no |

Asking about more than the lookup searches would give a false message: that a file does not import a module that it does import, or even itself.[^too-wide]

### A function that the lookup found out of scope still answers first

If a loaded module defines the function, the lookup already returns it, and its module is named without reading the list, as today.

### Several modules are all named

If more than one module has the function, the message names each, by path, and there is a fix for each:

```text
'struct Box<long>' has no member named 'got'; 'got' is defined in impls in modules 'ext', 'other', which this file does not import (spec 3.5)
```

### Functions that start with `_` are not listed

`_` marks a name as internal to its library (spec 2.2), and the list leaves out other `_` names for the same reason. The error for `s._grow()` then only says that there is no such member.

### No spelling suggestion beside a named module

When a module is named, neither `did you mean …?` nor the fix `Create the method …` is given. That is already so for a loaded module.

---

## Public API

```cpp
// src/sema/impls.h
/**
 * Add to `keys` a key for `function`, `.m` for a method and `::f` for a static function, of each owner whose impls give
 * `type` its functions (functions_of), the same in every program, as a kept list needs (ModuleNames): of the type itself
 * first, then of an instance's generic or a `float` or `double` vector or matrix type's family, also where no loaded
 * impl is on it; none for a type Cove cannot tell. Two types never share one: a key holds the mangled form and what
 * that leaves out (unmangled_parts).
 */
void add_function_keys(const SemType *type, const std::string &function, std::vector<std::string> &keys);

std::string out_of_scope_hint(const std::string &name, const std::vector<std::string> &impl_modules);

// src/sema/fixes.h
void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const std::vector<std::string> &impl_modules);

/**
 * The modules to import for a function that a lookup in `module` did not find in scope: that of `hidden`, the impl it
 * found out of scope, else, with `hidden` null, those, loaded or not, whose impls define a function of `keys`
 * (add_function_keys).
 */
std::vector<std::string> missing_impl_modules(const Program &program, const Module &module, const ImplInfo *hidden,
                                              const std::vector<std::string> &keys);
```

`cove check --names` prints the new line in a module's section: `extends`, then the key.

---

## Internal Structure

`src/sema/impls.cpp`, with `unmangled_parts` in the unnamed namespace:

```cpp
/** What mangled_type leaves out of `type`: where a header declares each C tag, `@./node.h:1`, and arrays, `[3]`. */
std::string unmangled_parts(const SemType *type);  // itself, then each of type_parts(type)

void add_function_keys(const SemType *type, const std::string &function, std::vector<std::string> &keys) {
    if (is_unknown(type)) {
        return;
    }

    const SemType *lane = lane_type(type);
    keys.push_back(mangled_type(type->unqualified) + unmangled_parts(type) + function);

    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        keys.push_back(type->tag->sym->c_name + function);
    } else if (lane != nullptr && is_float_or_double(lane)) {
        keys.push_back("T_" + family_key(type) + function);  // as mangled_type gives a family's own type
    }
}
```

`src/sema/check_expr.cpp`, a private member of `Checker`:

```cpp
std::vector<std::string> Checker::method_modules(const Ident &member, const SemType *target, const Expr *access,
                                                 const Symbol *hidden, NameUse use) {
    std::string method = "." + member.name;
    std::vector<std::string> keys;
    std::vector<ComposedStruct> depth{ComposedStruct{.path = {}, .tag = target->tag}};
    const SemType *object = use == NameUse::Callee && access->op == "." ? access->lhs->sem : target;
    add_function_keys(target, method, keys);
    add_function_keys(target, "::" + member.name, keys);

    for (; object->kind == SemKind::Pointer; object = object->base) {
        add_function_keys(object, method, keys);
    }

    while (is_record(target) && !(depth = next_depth(depth, *target->tag)).empty()) {
        for (const ComposedStruct &composed : depth) {
            add_function_keys(_types.tag_type(*composed.tag), method, keys);
        }
    }

    return missing_impl_modules(_program, *_at.module, hidden != nullptr ? hidden->impl : nullptr, keys);
}
```

---

## Ordered Implementation Steps

Start from `main`. The plan `exists-and-string-numbers`, once merged, changes line 82 of `.agents/ssot/diagnostics.md` too, so step 8 applies to the line as it then reads.

1. **The failing test first.** Create `tests/diagnostics/method_not_loaded/` from the rows of _Expected Behaviour_ marked D, with `main.cove` importing only `p` and `c "two.h"`. Take `expected.txt` from the table, not from cove's output. Run `make test ONLY='diagnostics/method_not_loaded'`: it fails, with the hints missing.
2. **`src/sema/impls.h`, `impls.cpp`:** add `unmangled_parts` and `add_function_keys` (_Internal Structure_), and give `out_of_scope_hint` ([impls.cpp:770](../src/sema/impls.cpp#L770)) a list: `an impl in module 'a'` for one, `impls in modules 'a', 'b'` for more, joined by `join_path`.
3. **`src/sema/index.cpp`, `Indexer::names`** ([line 656](../src/sema/index.cpp#L656)), before its `docs()`: for each impl of `_program.impls.all` whose `module` is this one, and each of its `defined` functions whose name does not start with `_`, `keep("extends", module.file->path, key)`. The key is the first that `add_function_keys` gives for `owner_type(_program.types, *impl.type)`, with `.` before the name if the function's `decl->has_self`, else `::`. Update the comments of `names` and of `write_names` in `index.h`.
4. **`src/sema/module_names.cpp`, `lines()`** ([line 226](../src/sema/module_names.cpp#L226)): put an `extends` line into `_exports`, under its key and with the kind `method`. Say in the comments of `declaring` and `_exports` that a key with `NameUse::Any` gives the modules that define the function.
5. **`src/sema/fixes.h`, `fixes.cpp`:** `error_out_of_scope` ([line 921](../src/sema/fixes.cpp#L921)) takes the list and offers each import. Add `missing_impl_modules`: `hidden`'s module alone, else the modules of `declaring(key, NameUse::Any, module.is_test_module)` for all keys, each once, by path.
6. **The callers:**
    - `check_expr.cpp`, `find_member` ([line 2849](../src/sema/check_expr.cpp#L2849)): the branch for built-in types reports only what the lookup found and otherwise keeps `found.function` in a local `hidden`; the `called && missing` branch goes. The first case under `if (!is_record(target))` becomes: if `method_modules(…, hidden, use)` is not empty, `error_out_of_scope` with `'T' has no method named 'm'`, `T` being the object's type. The cases for `->`, a call, a vector and the rest follow as they are.
    - `check_expr.cpp`, `report_member_lookup` ([line 3225](../src/sema/check_expr.cpp#L3225)): remove `report_missing_member`. Ask `method_modules`, except for `NameUse::Field`, a designator or a macro's member, which gives an empty list. Suggest a spelling and offer a function only if the list is empty.
    - `check_expr.cpp`, `check_conversion` and `make_view`: pass the impl's module as a list of one.
    - `resolve.cpp`, `resolve_type_function` and `report_no_static_function` ([lines 1266 and 1287](../src/sema/resolve.cpp#L1266)): take the type, which `resolve_type_path` has. Ask with the keys of `::name` and `.name`. Suggest a spelling only if no module is found.
    - `resolve.cpp:1354` and `check_impl.cpp:801`, where a trait is named: `missing_impl_modules` with the impl they have and no keys, which keeps today's message (_Non-Goals_).
    - Check: `grep -rn 'report_missing_member' src/` gives nothing.
7. **Tools and tests:** add `"extends": "t"` to `KINDS` in `tools/docs/cove_index.py`, which stops at a kind it does not know. Add the rows marked F to `tests/project/test_index_imports.sh` and those marked L to `tests/project/test_index_lists.sh`.
8. **The gap:** remove `no-note-for-method-not-loaded` from `tests/gaps/diagnostics.txt` ([line 291](../tests/gaps/diagnostics.txt#L291)) and its clause from the ssot entry. Add the gap `no-note-for-trait-impl-not-loaded` with its case (_Expected Behaviour_, G). Write the documents of _Documentation Impact_.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/diagnostics/method_not_loaded/` (`main.cove`, `p.cove`, `ext.cove`, `other.cove`, `one.h`, `two.h`, `expected.txt`) |
| Modify | `src/sema/impls.h`, `src/sema/impls.cpp` |
| Modify | `src/sema/index.h`, `src/sema/index.cpp` |
| Modify | `src/sema/module_names.h`, `src/sema/module_names.cpp` |
| Modify | `src/sema/fixes.h`, `src/sema/fixes.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp`, `src/sema/resolve.cpp` |
| Modify | `tools/docs/cove_index.py` |
| Modify | `tests/project/test_index_imports.sh`, `tests/project/test_index_lists.sh`, `tests/gaps/diagnostics.txt` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md`, `docs/editors/checking-and-navigation.md`, `docs/build/editor-index.md` |
| Modify | `architecture/3-declaration-collection.md`, `architecture/4-type-checker.md`, `.agents/ssot/diagnostics.md` |

---

## Expected Behaviour

**The bug.** `Point` is in module `point`, `impl Point { int doubled() const … }` in module `sums`, and `main.cove` imports only `point`. Today `p.doubled()` gives `'struct Point' has no member named 'doubled'`. It should end in `; 'doubled' is defined in an impl in module 'sums', which this file does not import (spec 3.5)`.

For the grid, `p.cove` declares `Point`, `Holder` with `compose Point base;`, `Box<T>` and `trait Show`. `ext.cove` has impls on `Point` (`doubled`, static `origin`, `_hidden`), `Box<T>` (`got`), `Box<int>` (`only_int`), `int` (`show`, of `Show`), `int *` (`deref`) and the `struct node` of `one.h` (`count`). `other.cove` has an impl on `Box<long>` (`got`, `only_int`). `main.cove` imports neither. "Named" means that the message ends as above, with that module.

| Test | Written in `main.cove` | Result |
|---|---|---|
| D | `pt.doubled()`, `pp?.doubled()`, `pp->doubled()`, and `pt.doubled` without a call | `ext` named |
| D | `pt.origin()` | `ext` named |
| D | `h.doubled()`, through the composed `Point` | `ext` named |
| D | `h.origin()`, a static function, which is not promoted | no module |
| D | `pt._hidden()`, `pt.nope()` | no module |
| D | `bi.got()` and `bi.only_int()` on `Box<int>` | `ext` named |
| D | `bl.only_int()` on `Box<long>` | `other` named |
| D | `bl.got()` on `Box<long>` | `ext` and `other` named |
| D | `bc.only_int()` on `Box<char>` | no module |
| D | `n.show()`, `np.show()` and `np->show()` with `int n`, `int *np` | `'int'` or `'int *' has no method named 'show'`, `ext` named |
| D | `np.deref()` | `ext` named |
| D | `np->deref()`, which does not find a method of a pointer | today's message |
| D | `c.to_str()` with `char *c` | `std::string` named |
| D | `v.length()` on `float<3>` and `double<3>` | `std::math` named |
| D | `v.length()` on `int<3>` | today's message |
| D | `.count()` on the `struct node` of `two.h` | no module |
| D | `Point q = { .doubled = 1 };` | no module |
| F | `P::unit()` and `p.area()` with `import shape { P };` alone | the fix `Import 'area'`, which removes the error |
| F | `p.x.twice()` with the same import | the fix `Import 'own'` |
| L | `--names` of a file beside a module with `impl P { int m() const … static int f() … int _g() … }` | `extends` lines for `.m` and `::f`, none for `_g` |
| L | the module of that impl is changed so that `m` is gone | no module, from a list read again |
| G | `show::Show::show(&n)` and `shown(&n)` with a bound `T: Show`, where only a module that is not loaded has `impl Show for int` | today's `'int' does not implement trait 'Show'` and `does not satisfy the bound` |

These existing cases must keep their output, as they pin that a module in scope is never named: `diagnostics/compose_lookup` (`b.new()`, a static function of a composed struct in the same file) and `diagnostics/builtin_impl_calls` (`deref` on `int (*)[3]`, where the impl is on an array of another length).

Put `Point::origin()` and `Point::doubled()` in a row F as well: an error of name resolution ends the check before the type checker's errors, so they cannot share a file with the rows D.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='errors/* diagnostics/* gaps/diagnostics project/test_index* project/test_builtin_impls project/test_impl_grid project/test_typedef_statics project/test_vscode'`. `test_vscode` checks that the extension, which reads the `--names` output, ignores the new line.
- `make lint`, and `make docs` for the changed pages' links.
- Size: `git diff main -- src`, lines added minus lines removed, without blank lines and comments: at most 80.
- By hand: with the program of the gap case, `time build/release/cove check main.cove` twice. The second takes under 0.05 s.
- By hand in VS Code: Ctrl+. on `c.to_str()` offers `Import 'std::string'`, and applying it removes the error.
- Before the branch is done, one `make test`, and `make test-checked` once on the stack's tip, as `src/` changes.

---

## Documentation Impact

- `docs/spec/3-impl-blocks-and-traits.md`, 3.5, **Scope:** the error for a function that an impl out of scope defines names the impl's module, whether or not the program loads it.
- `docs/editors/checking-and-navigation.md`: the quick-fix table's row (line 32) gives one fix per module. In "Names that are not imported", add that methods are looked for in the same modules, with the `to_str` message as the example, and that a module Cove cannot read is not named for a method.
- `docs/build/editor-index.md`, Names: the `extends` line, its field, two keys as examples, and that `_` names have none.
- `architecture/3-declaration-collection.md`, "`ModuleNames`": the `extends` lines and `add_function_keys`. `architecture/4-type-checker.md:66`: `missing_impl_modules` and `method_modules` beside `error_out_of_scope`.
- `.agents/ssot/diagnostics.md`. Under Decisions, the user's (2026-12-29): the error for a method whose module the program does not load names the import to add. Under Plan choices, apart from it: the key, `_` functions are left out, all modules are named, no spelling suggestion beside a module. Under Known gaps, the entries of _Non-Goals_.

The tour, the rationale and the README do not state the message and stay as they are.

---

## Potential Challenges

- **A type that is null or unknown.** `qualifier_type` in `resolve.cpp` may give null; `add_function_keys` returns without a key.
- **The child process that reads the list has no list itself** (`Program::module_names` is null). It stops after collecting declarations, before any code that calls `missing_impl_modules`.

---

## Critical Files

- [src/sema/module_names.h](../src/sema/module_names.h), [src/sema/module_names.cpp](../src/sema/module_names.cpp): the list, and the precedent with `note_declaring_modules`.
- [src/sema/impls.cpp:195](../src/sema/impls.cpp#L195): `shared_symbol` and `functions_of`, whose owners the keys follow.
- [src/sema/types.cpp:1595](../src/sema/types.cpp#L1595): `mangled_type`.
- [src/sema/check_type.cpp:801](../src/sema/check_type.cpp#L801): `lookup_member` and `lookup_unpromoted`, what a lookup searches.
- [plans/implemented/unimported-names.md](implemented/unimported-names.md): why the list is made as it is.

---

## Non-Goals

Each of the first three is recorded as a known gap.

- **An error that names a trait.** `Show::show(&n)`, `T::Show::f` with a typedef `T` of `int`, an operator, or a bound such as `T: Show` does not name an unloaded module. A struct of Cove never has this case, since its trait impls are in the struct's module or the trait's, which are both loaded (spec 3.5). It arises for built-in types, pointers and C structs only. The message is true for the program as it is. New gap `gap:no-note-for-trait-impl-not-loaded`.
- **A module that Cove cannot read.** It gives no note about its methods. Its text could tell the name of a method, not surely its type.
- **A C struct that one file only sees declared and another sees defined.** Its place differs, so no module is named.
- **An impl whose bounds the type does not meet.** The module is named, as for a loaded module today, and after the import the next error says which bound is missing.
- **Completion.** `s.` does not offer methods that need an import. The list would have to hold each method's type and documentation, `dot` lines the receiver's keys, and `completion.js` would have to add the import; an estimate is 60 to 100 lines, most of them in the extension. It is a separate plan if wanted.

---

## Notes

[^size]: The user's aim was 50 lines. A prototype of this design came to 77 lines of code net, 114 with comments and blanks. About 30 of them make the key, 25 are in the checker, 15 choose the modules, and 9 write and read the lines.
    Fitting 50 would mean leaving out composed structs, pointer levels and the exact C struct and array parts of the key. The first two would leave the message silent for cases such as `c.to_str()` on a `char *`, and the last would make it wrong.

[^too-wide]: The first version of the prototype asked for methods and static functions alike at every depth, and wrote no array lengths. `diagnostics/compose_lookup` and `diagnostics/builtin_impl_calls` then said that `main` does not import `main`.

---

## Implementation Notes

- **The key is not the mangled form.** The plan wrote a type by its mangled form and added what that leaves out. The form leaves out more than the plan lists: `nullptr_t` has the form of `int`, so `nullptr.show()` named the module of an `impl Show for int`, and a struct's C name may be set by `[[export]]`, so two modules' structs can share it. The key now holds the type's text in messages and the declaration of each struct in it (`tag_identity`, `tag_identities` in place of `unmangled_parts`), as `p::Point.doubled` or `char *.to_str`. `diagnostics/method_not_loaded` has both cases, seen to fail before the change.
- **No module for a `->` that reaches no method.** The plan's `method_modules` asks for the target of every access. For `pp->m` with `int **pp` that is `int *`, whose impls the lookup does not search, so a file was told to import a module that it imports. And `AS_INT->show`, with a macro `(int *)rec_p`, is a field access to C, so a valid program was rejected. `method_modules` now gives none for both. `diagnostics/method_not_loaded` and `run/arrow_in_cast_macro` have the cases, seen to fail before the change. A scratch comparison of 25 types with impls, 43 receivers, each operator, and calls and reads found that a module is named exactly where importing it changes the error, and that nothing changes where the impls are in the file itself.
- **One function answers from both sources.** In the plan each caller passes the function that its lookup found out of scope (`hidden`) beside the keys. The lookups of a pointer level and of a built-in type's static function drop theirs, so those errors ignored a loaded module. `missing_impl_modules` now takes the owners searched (`SearchedOwner`), looks in the loaded impls of all of them, and reads the list only if none has the function, and `add_function_keys` became `function_keys`. `diagnostics/method_not_loaded` (`of_loaded`) has the cases, seen to fail before the change.
- **More known gaps.** The plan left two of its non-goals without a case; they have one now.
- **Opaque C structs.** A method of a C struct that no header of the program defines gets the error that the struct is incomplete, which names no module, also when the impl's module is loaded. Naming it would pass the size budget, so it is `gap:no-note-for-method-of-opaque-struct`.
