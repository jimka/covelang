---
depends-on: [editor-index]
---

# Editor Completion — Implementation Plan

## Overview

The VS Code extension offers completion after `.`, the fields and methods of the value before it, and after `m::`, every name `m::name` reaches from the file. Both come from the index that `cove check --index` already prints on each save (the editor-index plan). There is no language server and no new command or option. The index gains four things: each `decl` record gets the declared type in its detail field; `member` lines follow the names, listing the fields and methods of every type that a detail names; `scope` lines say, for each module, which modules' impls it can call; and `export` lines say, for each module that another imports, what `m::name` reaches through it: its own declarations, what its `export import`s pass on, and its C names, as the compiler's `exported_declarations` and `Module::c_exported` decide. A new `editors/vscode/completion.js` reads them, and offers only what the file can reach under Cove's scope rules (spec 3.5). The line being typed has no records yet, so it finds the receiver's type from records of the same name on lines unchanged since the save.

The compiler side is in editor-index's `src/sema/index.cpp` (the member, scope and export lines), plus four small changes: `Decl::sem` and `Param::sem` in [src/parse/ast.h](../src/parse/ast.h) keep the declared types, set in `Checker::check_group` ([src/sema/check.cpp:84](../src/sema/check.cpp#L84)) and `Checker::param_type` ([src/sema/check_type.cpp:347](../src/sema/check_type.cpp#L347)), and `Checker::check_tag` builds the fields of every module-level struct ([src/sema/check.cpp:164-167](../src/sema/check.cpp#L164-L167)). The extension gains `completion.js` and small changes to `index.js` and `extension.js`.

**Size budget (hard).** `src/`: at most **120 code lines of net growth** (no blank lines or comments), 120 measured, and at most 200 lines inserted in all (200 measured), measured with `git diff main -- src/` against the tree after editor-index has landed: 53 for the member lines and declared types, 7 for the scope lines, and 60 for the export lines that the user's `m::` rule needs.[^budget] JavaScript: `completion.js` at most 108 code lines, `index.js` at most 19 more, `extension.js` at most 2 more; `package.json` changes two strings and gains no line. Tests and documents are not counted. Every file in the addenda was built and run for this plan in a scratch copy of editor-index's prototype: the C++ passed the clang-tidy gate and the 347 tests of `make test`, and the JavaScript ran in node and in a private VS Code 1.144.[^prototype]

Line numbers are those of `main` at `8cd0038`. editor-index adds a line near the top of `src/parse/ast.h`, so the steps there name the struct too. Files that the earlier plans create (`index.cpp`, `index.js`, `test_index.sh`, `docs/editors.md`) are cited by those plans' addenda.

---

## Decisions Made by the User

1. Completion comes after the index, as a small follow-up of about 50 lines in `src/`, served through the same command line and extension, with no language server (2026-11-26).
2. Completion offers only what the current file can reach: methods of an impl only when its module is the file's own, imported directly, or re-exported by a directly imported module, as `impl_in_scope` decides (spec 3.5). The rule holds for everything completion offers, through `.` (methods, promoted members included) and through `m::` (2026-11-26).
3. Cove names starting with `_` are hidden outside the file that declares them, after `.` and after `m::` alike; C names are unaffected, so after `m::` a listed `__foo` C name still shows, and any other C name stays as the compiler resolves it (2026-11-26).
4. No swizzles for now (2026-11-26).
5. A `src/` budget of about 55 lines is accepted, re-set to what the scope rule measures, with any growth justified (2026-11-26).
6. `m::` offers exactly what `m::name` resolves to from that file, less the `_` names of decision 3: m's own declarations, what it passes on through `export import`, whole or listed only (`Import::passes_on`), chained by depth as `exported_declarations` searches, and the C names and macros m exposes (`Module::c_exported`), without names starting with `__` unless listed; computed by the compiler's own functions, not repeated in JavaScript, and kept compact in the index (2026-11-26).

Every other choice below is this plan's and may be changed. The brief's proposals were kept: the scope of the `src/` budget, the tests in `test_index.sh` and `test_vscode.sh`, and the three documents. Keyword completion, which the brief offered as free, is left out (see below).

---

## Architecture Decisions

### Completion reads the saved index; the extension finds the receiver's type by name

The index lists, for each type, its fields and methods. The extension reads the text before the cursor, finds the name the receiver starts with, takes that name's type from the nearest record of it on an unchanged line, and follows the fields, calls and subscripts after it through the member lists. This follows editor-index's shape: the compiler prints what it knows after a check, and `index.js` answers each request from memory, mapping an edited buffer's lines with `lineMapping`.[^design]

| Text before the cursor | How the type is found | Offered |
|---|---|---|
| `    pc.` | `pc`: `struct Circle *` | `struct Circle`'s fields and methods, then those of the struct its `compose` field holds |
| `    f(c.base.i` | `c`: `const struct Circle *`; `.base`: `struct Base` | `struct Base`'s members; VS Code filters them by the typed `i` |
| `    arr[n + f(1)].base.` | `arr`: `struct Circle[]`; `[…]`: `struct Circle`; `.base`: `struct Base` | `struct Base`'s members |
| `    s.as_str().` | `s`: `struct String`; `.as_str`: `struct Str (const struct String *)`; `()`: `struct Str` | `struct Str`'s members |
| `    pair.left().` | `.left`: `T * (struct Pair<T> *)`; `()`: `T *` | nothing of ours; VS Code's word suggestions |
| `    (c).` | no name before the `.` | nothing of ours |

### `decl` records carry the declared type

A `decl` record's detail field, empty in editor-index, now holds the type the declaration declares, spelled as for a `use`: `decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|struct Point`. This covers locals, parameters, fields and a trait's functions. `top` records are unchanged. Hovers, the outline and references do not read a `decl` record's detail, so they behave as before.[^decl-types]

The checker records the type on the node: `Decl::sem` in `Checker::check_group`, which now calls `decl_type` for every declaration, and `Param::sem` in `Checker::param_type`. Before this change `check_group` called `decl_type` only for a declaration with an initializer.

### Member lines: eight fields, after the names

| Field | Meaning |
|---|---|
| 1 | `member` |
| 2 key | the type, spelled by `describe_type` without its own top-level qualifiers: `struct Point`, `struct Vec<int>`, `char *` |
| 3 name | the member's name |
| 4 kind | `property` (a field), `composed` (a field declared with `compose`) or `method` |
| 5–7 | where the member is declared, as editor-index writes a target; empty, `0`, `0` for a C struct's member |
| 8 type | a field's type; a method's function type, `self` first |

The member lines of the editor-index test's fixture, with `|` for each tab:

```text
member|struct Point|area|method|source/geo.cove|18|9|int (const struct Point *)
member|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)
member|struct Point|x|property|source/geo.cove|3|9|int
member|struct Point|y|property|source/geo.cove|4|9|int
```

They come after every module's records, sorted and each once. editor-index's readers take only lines of ten fields, so they skip these.

### Scope lines: whose impls each module can call

After the member lines, `write_index` prints a `scope` line, three fields, for each pair of loaded modules where `impl_in_scope(from, to)` holds: `scope`, the file of `from`, the file of `to`. They come in `program.modules` order, by `from` and then by `to`. A method's member line already names the file its impl is in, so the extension keeps a method only when that file is among the document's scope lines.[^scope]

With `main` importing `shapes` and `hub`, and `hub` written `import hidden; export import passed;`:

```text
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/shapes.cove
scope|source/main.cove|source/hub.cove
scope|source/main.cove|source/passed.cove
```

`hidden.cove`, which `hub` imports without passing it on, is not in `main`'s scope, so a method of `impl Base` there is not offered in `main.cove`, while one in `passed.cove` is. Fields are not filtered: Cove has no field privacy, so any value's fields are reachable.

### Which types get member lines

Every type that a detail field describes, at each pointer level, and the types of the members printed, in turn. `Indexer::described` keeps each type it spells; `Indexer::members` then walks that list, which grows as members are printed. The walk takes each type, then its pointee while it is a pointer, and stops at a key it has already printed.[^closure]

| A detail names | Keys printed, if they have members |
|---|---|
| `const struct Circle *` | `const struct Circle *`, then `struct Circle` |
| `struct Circle *const` | `struct Circle *`, then `struct Circle` |
| `char *` | `char *` (an `impl char *`'s methods), then `char` |
| `struct Circle`, with `compose Base base;` | `struct Circle`, then `struct Base`, the type of a member printed |

### What counts as a member

- **Fields:** a struct's or union's `TagInfo::fields`, with C11 anonymous members already flattened, for Cove and C structs alike. `Checker::check_tag` now builds the fields of every module-level struct, not only of generic ones, and `type_members` builds an instance's with `TypeTable::instance_fields`. A struct whose fields no code has read yet therefore lists them, which is when completion is most wanted.[^fields-built]
- **Methods:** the functions with `self` of every impl whose type is the type's impl symbol (`impl_type_symbol`), or, for an instance, its generic's symbol: inherent and trait impls, generic impls, and impls on built-in and pointer types. Static functions are left out, since `.` cannot call them. Every impl's methods are listed, and the extension keeps those the scope lines allow.
- **Promoted members** are not printed. A `composed` field tells the extension to add its struct's members after the outer struct's own.

`write_index` takes the program non-const, for `instance_fields`.

### The extension's lookup rules

1. **The receiver.** In the text before the cursor, `(…)` and `[…]` are replaced, innermost first, by a call mark and a subscript mark. The receiver is then a name followed by any of `.name`, `?.name`, a call mark or a subscript mark, ending in `.` or `?.` and the start of a member name. `->` is not followed.[^chain]
2. **The name's type** is the detail of the nearest record at or above the cursor's line, on a line that `lineMapping` maps (unchanged since the save), whose text is the name, whose kind is `variable`, `parameter`, `function` or `macro`, and whose role is not `top`.

    | Saved records, then `p.` typed on line 9 | Type used |
    |---|---|
    | `decl` of parameter `p` (`struct Circle *`) on line 3, a `use` of it on line 7 | line 7's, `struct Circle *` |
    | `Point p` in an earlier function on line 2, parameter `Circle *p` on line 5 | line 5's, `struct Circle *` |
    | `p` declared only on a line edited since the save | none |

3. **Each step:** a name is the member of that name, and its type; a call mark is a function type's result (the text before its last ` (`); a subscript mark is an array's element (`T[]` to `T`) or a pointer's pointee.
4. **The members of a type:** for each pointer level, outermost first, the members under that level's key, without its own qualifiers, leaving out each method whose file is not in the document's scope; at each level, the composed fields' structs are searched after the level's own members, with the same filter, so a promoted method also needs its impl in scope. The first member of a name wins, so a pointer impl's method comes before a field of the struct it points to, and an outer struct's member before a promoted one. Chain steps use the same filtered members, so a chain cannot pass through a method the file cannot call.
5. **Shown:** names that start with `_`, private by convention, only when declared in the document's own file: members after `.`, filtered by `membersAt`, and Cove names after `m::`, filtered by `moduleNames`, which tells a Cove name from a C name by its declaration's file ending in `.cove`. A C name keeps what the compiler resolves, so a listed `__foo` still shows. A field shows its type as the item's detail; a method or a module's declaration shows its declaration's line from the saved file, cut before any `{`.[^underscore]

When there is no type, or the type has no members, the provider returns nothing, and VS Code shows its word suggestions as before.

### Export lines: what `m::name` reaches, per module, inherited along whole re-exports

For each module that some module imports, which are the modules `m::` can name, the index writes what `m::name` resolves to, computed by the compiler's lookup (spec 2.5):

- the candidate names are the module's own symbols, those of every module it re-exports (`Module::reexports`), and the keys of its `c_exported`, which already folds in what its re-exports pass on and leaves out `__` names it does not list;
- each candidate resolves as `Indexer::resolved` says: the one declaration `exported_declarations` returns (own, else the shallowest re-export that passes it on, lists respected), marked static if it is the module's own static; else, with no declaration at all, the C name or macro in `c_exported`; else nothing, which covers a name two re-exports at one depth declare.

An `export` line has eight fields, like a member line: `export`, the module's file, the name, its kind (one of the index's kinds, or `none`), the declaration's file, line and column (a C header's for a C name), and `1` for a static, else `0`.

To keep re-exports from repeating whole lists, a module writes a `passes` line (three fields: `passes`, its file, the other's file) for each module it passes on whole, `export import x;` with no list, unless that module re-exports it back (a cycle). It then writes export lines only for the names whose resolution differs from what the first such module resolves them to, with kind `none` for a name it does not reach although that module does. The extension combines them: a module's names are its own lines, then each passed module's names in the order of the passes lines, the first of a name winning, with `none` names taken out. By induction over the passes lines, which never form a cycle, that equals the compiler's resolution for every name.[^modules]

| `lib.cove` | `lib::` offers | Why |
|---|---|---|
| `export import whole;` (`whole_fn`, and `export import deeper;` with `deeper_fn` and the C name `deep_c` of `deep.h`) | `whole_fn`, `deeper_fn`, `deep_c` | inherited through `passes` lines; `lib` writes no line for them |
| `export import part { kept };` (`kept`, `dropped`) | `kept` | its own export line; `dropped` is not passed on |
| `import other;` (`other_fn`) | nothing | not passed on |
| `import c "lib.h" { __listed };` (`lib_c`, `LIB_LIMIT`, `__secret`, `__listed`) | `lib_c`, `LIB_LIMIT`, `__listed` | `__secret` is not listed |
| `static int helper(void)` | `helper` in a test file only | marked static; a test file reaches statics (spec 7.9) |
| `static int whole_helper(void)` in `whole.cove` | nothing | `none`: `whole::whole_helper` names it, `lib::whole_helper` does not |
| `int _helper(void)` | nothing outside `lib.cove` | its export line is written; the extension hides a Cove `_` name outside its own file (decision 3) |

A test file, which reaches a module's statics, gets a `test` line (two fields: `test`, its file); the extension offers static names only in a document with one. The module the document binds as `m` is the target file of a `namespace` record whose text is `m` in the document's own records, as editor-index writes for each import and each `m::` use.

### No keyword completion

The provider returns nothing except after `.` and `::`. VS Code shows its word-based suggestions only when no language provider returns items, so offering keywords at every name would hide the document's own words.[^keywords]

### Swizzles of `feature/vector-types` are not offered

Completion offers no swizzles (`v.xy`). Once that branch lands, methods of an impl on a vector type appear without more work, under the key `float [[vector(4)]]` that its `describe_type` gives.[^vector]

### Tests: extended project and node tests

`tests/project/test_index.sh` (editor-index's) gets the new details, export, member and scope lines in its expected index, and a new part with composed fields, a generic instance, an impl on a pointer type, a struct no code reads, and two extension-method modules behind a hub module: one the hub imports, which must be out of `main`'s scope, and one it re-exports, which must be in. A last part checks the export lines of the `lib.cove` table above, those it must write and those it must not. `test_vscode.sh`'s node part checks `membersAt`, with an out-of-scope and a re-exported method, and `moduleNames` on a hand-written index with passes, `none`, listed, C and static names. The provider itself is checked by hand in VS Code.

---

## Public API

The index format gains the `decl` details and the member, scope, export, passes and test lines above; the command line is unchanged.

`src/sema/index.h` (editor-index's), the signature changes:

```cpp
void write_index(Program &program, std::ostream &out);   // was const Program &
```

`src/parse/ast.h`:

```cpp
struct Param {
    // …
    const SemType *sem = nullptr;   // new: the type after adjustment, set by Checker::param_type
};

struct Decl {
    // …
    const SemType *sem = nullptr;   // new: the declared type, set by Checker::check_group
};
```

`editors/vscode/index.js` (editor-index's): `parseIndex` returns its Map with two new properties: `members`, a Map from each key to an array of `{ name, kind, file, line, type }` (`line` from 0, `file` absolute or `''`), `scopes`, a Map from each module's absolute file to the absolute files of the modules whose impls it can call, `exports`, from a module's file to its export lines as `{ name, kind, file, line, isStatic }`, `passes`, from a module's file to the files it inherits from, in order, and `tests`, the Set of test files. `entryOf` is exported:

```js
// module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, entryOf };
```

`editors/vscode/completion.js` (new):

```js
function registerCompletion(context) {}          // the provider, started by '.' and ':'
function membersAt(found, file, line, before) {} // Map name -> member, or null; `file` is the document's
function moduleNames(found, file, name) {}       // Map name -> what file's `name::` reaches
// module.exports = { registerCompletion, membersAt, moduleNames };
```

`found` is what `entryOf(document)` returns: `{ index, entry, mapping }`.

---

## Implementation

The checker's three changes, in full:

```cpp
// Checker::check_group (src/sema/check.cpp:84) — the line becomes two:
        decl->sem = decl_type(decl);
        check_initializer(decl->init, decl->init != nullptr ? decl->sem : nullptr);

// Checker::check_tag (src/sema/check.cpp:164-165) — comment and condition:
    // The backend finds a generic's fields built, to print each instance's (spec 8.5), and cove check --index every
    // struct's, to list its members.
    if (tag->name.sym != nullptr) {

// Checker::param_type (src/sema/check_type.cpp:347) — after `_param_types[&param] = adjusted;`:
    param.sem = adjusted;
```

`Indexer::members`, which `write_index` calls after the last module:

```cpp
    void members(Program &program) {
        std::set<std::string> keys;

        for (size_t i = 0; i < _typed.size(); i++) {
            for (const SemType *level = _typed[i]; level != nullptr;
                 level = level->kind == SemKind::Pointer ? level->base : nullptr) {
                SemType bare = *level;
                bare.quals = 0;

                std::string key = describe_type(&bare);

                if (!keys.insert(key).second) {
                    break;
                }

                type_members(program, *level, key);
            }
        }

        for (const std::string &line : _sorted) {
            _out << line;
        }
    }
```

After `indexer.members(program)`, `write_index` ends with the scope lines:

```cpp
    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
    for (const auto &from : program.modules) {
        for (const auto &to : program.modules) {
            if (impl_in_scope(*from, *to)) {
                out << "scope\t" << from->file->path << '\t' << to->file->path << '\n';
            }
        }
    }
```

The export lines are written from `Indexer::module`, after the module's records, for a module that `write_index` found among the imports' targets:

```cpp
    void exports(const Module &module) {
        // … collect `names`: own and re-exported symbols, and the keys of c_exported's three maps
        for (const Import &import : module.imports.imports) {
            bool whole = import.is_export && import.names.empty() && import.target != nullptr;

            if (whole && std::ranges::find(import.target->reexports, &module) == import.target->reexports.end()) {
                passed.push_back(import.target);
                _out << "passes\t" << module.file->path << '\t' << import.target->file->path << '\n';
            }
        }

        for (const std::string &name : names) {
            std::string own = resolved(module, name);
            std::string inherited;

            for (size_t i = 0; inherited.empty() && i < passed.size(); i++) {
                inherited = resolved(*passed[i], name);
            }

            if (own != inherited) {
                _sorted.insert("export\t" + module.file->path + '\t' + name + '\t' +
                               (own.empty() ? "none\t\t0\t0\t0" : own) + '\n');
            }
        }
    }
```

`resolved` returns the last five fields as one string, so "differs" is a string compare, and a C name's place compares by value, since each module's `c_exported` holds copies. The `passes` lines go straight to the output, in import order, which is the order the extension inherits in; the export, member and test lines go to one sorted set, `_sorted` (editor-index's `_members` renamed). `impl_in_scope` and `exported_declarations` are declared in `sema/impls.h` and `sema/lookup.h`, which `index.cpp` already includes. `_typed` grows while the loop runs, because `type_members` spells each member's type through `described`; the loop indexes it, so nothing is invalidated. `described` pushes every type it is given, null and unknown included; the loop skips null, and an unknown type's key has no members. The whole diff of `index.cpp` is in [Addendum: src/sema/index.cpp and index.h](#addendum-srcsemaindexcpp-and-indexh), and `completion.js` in [Addendum: editors/vscode/completion.js](#addendum-editorsvscodecompletionjs).

---

## Ordered Implementation Steps

1. **Test first.** Apply [Addendum: tests/project/test_index.sh changes](#addendum-testsprojecttest_indexsh-changes). Run it as editor-index's step 9 does. Check: it fails at its first `prints`, which now expects the details, member, export and scope lines.

2. **The declared types.** In [src/parse/ast.h](../src/parse/ast.h): in `struct Param` (line 202 on `main`), after `bool is_register = false;`, add a blank line, `/** Type checking: the parameter's type after adjustment, for cove check --index; null until checked. */` and `const SemType *sem = nullptr;`. In `struct Decl`, after `Symbol *sym = nullptr;` under `/** Resolution. */` (line 314 on `main`), add a blank line, `/** Type checking: the type it declares, for cove check --index; null until checked. */` and `const SemType *sem = nullptr;`. `SemType` is already declared at the top of the file. In [src/sema/check.cpp:84](../src/sema/check.cpp#L84) and [src/sema/check_type.cpp:347](../src/sema/check_type.cpp#L347), make the changes in `## Implementation`. Check: `make` passes.

3. **Every struct's fields.** In `Checker::check_tag` ([src/sema/check.cpp:164-165](../src/sema/check.cpp#L164-L165)), replace the comment and condition as in `## Implementation`. Check: `make test` passes with no change to any expected output.[^decl-types]

4. **The member, scope and export lines.** Apply [Addendum: src/sema/index.cpp and index.h](#addendum-srcsemaindexcpp-and-indexh) to editor-index's `src/sema/index.cpp` and `src/sema/index.h`. `src/main.cpp`'s call `cove::write_index(program, std::cout)` already passes a non-const program. Check: `make` passes the clang-tidy gate; the test of step 1 passes (run as there).

5. **The extension.** Create `editors/vscode/completion.js` from [Addendum: editors/vscode/completion.js](#addendum-editorsvscodecompletionjs), and apply [Addendum: index.js and extension.js changes](#addendum-indexjs-and-extensionjs-changes). In `editors/vscode/package.json`, change `description` to `"Cove language support: highlighting, diagnostics on save, navigation, completion, breakpoints, and std's types and Cove names in gdb and LLDB"`, and in the description of `cove.checkOnSave` change `navigation and semantic colours use its index` to `navigation, completion and semantic colours use its index`. Check: `node --check` passes on each `.js` file; `python3 -m json.tool editors/vscode/package.json` succeeds.

6. **Extension test.** Apply [Addendum: test_vscode.sh changes](#addendum-test_vscodesh-changes). Check: `make test` passes `project/test_vscode` with node installed.

7. **Documentation.** Make the edits in `## Documentation Impact`, with the texts of [Addendum: docs/build.md changes](#addendum-docsbuildmd-changes) and [Addendum: docs/editors.md changes](#addendum-docseditorsmd-changes). Check: `make docs` builds with `--strict`.

8. **Full suite and budget.** `make test` passes. `git diff --numstat main -- src/` and a count of non-blank, non-comment lines are within `## Overview`'s limits, measured against the tree with editor-index applied; count `completion.js` and the growth of `index.js` and `extension.js` the same way.

9. **VS Code by hand.** Run the manual checks in `## Verification`, and write which passed in the implementation notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/completion.js` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/index.cpp` (editor-index's) |
| Modify | `src/sema/index.h` (editor-index's) |
| Modify | `editors/vscode/index.js` (editor-index's) |
| Modify | `editors/vscode/extension.js` |
| Modify | `editors/vscode/package.json` |
| Modify | `tests/project/test_index.sh` (editor-index's) |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

"Tested" means `tests/project/test_index.sh`, "node" the node part of `test_vscode.sh`.

| Case | Result | Test |
|---|---|---|
| `cove check --index` on editor-index's fixture | its 37 lines, five `decl` lines now with a type (`struct Point`, `int`, `int`, `int`, `int (const Self *)`), then two export lines for `geo` (`Area`, `Point`; `main`, which nothing imports, has none), the four member lines above, then three scope lines (`main` to `main` and `geo`, `geo` to `geo`); 46 lines | tested |
| the same from the header cache | the same 46 lines | tested |
| `Circle` (`compose Base base; int r;`) used only as `const Circle *c` | under `struct Circle`: `base` (`composed`, type `struct Base`) and `r` (`property`, `int`); under `struct Base`: `id` and `ident` | tested |
| `Pair<int> pair = {};` with `impl<T> Pair<T> { T *left() … }`, no field read | `struct Pair<int>`'s `first` and `second` typed `int`, and `left` typed `T * (struct Pair<T> *)` | tested |
| `impl char * { char head() const … }` and a parameter `char *text` | under `char *`: `head` (`method`, type `char (char *const *)`) | tested |
| a local and a parameter | `decl` with `struct Pair<int>`, `const struct Circle *`, `char *` | tested |
| `impl Base` methods `hidden` in `hidden.cove` and `passed` in `passed.cove`; `hub.cove` is `import hidden; export import passed;`; `main` imports `hub` | both under `struct Base` (member lines are program-wide); scope lines from `main` to `main`, `shapes`, `hub` and `passed`, none to `hidden` | tested |
| `lib.cove` of the table in "Export lines" | `passes` from `lib` to `whole` and from `whole` to `deeper`; for `lib`, export lines for `LIB_LIMIT`, `__listed`, `_helper`, `helper` (static), `kept`, `lib_c`, `own` and `whole_helper` (`none`), and none for `dropped`, `other_fn`, `__secret` or the inherited `whole_fn`, `deeper_fn`, `deep_c` | tested |
| `lib::` in `app.cove` with those lines | `LIB_LIMIT`, `__listed`, `deep_c`, `deeper_fn`, `kept`, `own`, `whole_fn`, not `_helper`; `helper` too once `app.cove` has a test line; nothing for an unbound `other::` | node |
| `c.` with `c` a `const struct Circle *` parameter on a saved line, `use.cove`'s scope holding `shapes` and `passed` but not `hidden` | `base`, `id`, `ident`, `passed`, `r`; not `hidden` | node |
| `f(c.base.i` | `id`, `ident`, `passed` | node |
| `c.base.ident().` (an `int`) | null | node |
| `d.`, a name with no record | null | node |
| `p.` in `main.cove` of a project, a new unsaved line | the fields and methods, methods with their declaration's line, fields with their type | manual |
| `s.` with `s` a `String` | its methods, none of its `_` fields | manual |
| `geo::` | `Point`, `Area` | manual |
| `lib::` in the `lib.cove` fixture | `LIB_LIMIT`, `__listed`, `deep_c`, `deeper_fn`, `kept`, `lib_c`, `own`, `whole_fn`, each with its declaration's line; not `_helper` | manual |
| `c.` with the files of `test_index.sh`'s scope part (step 3 of its addendum) | `base`, `id`, `ident`, `passed`, `r`; not `hidden` | manual |
| `n.` with `n` an `int` | VS Code's word suggestions only | manual |
| a value declared on the unsaved line, then `.` | VS Code's word suggestions only | manual |

---

## Verification

- `make` passes the clang-tidy gate; `make test` passes, `project/test_index` and `project/test_vscode` among them, with node installed.
- `git diff main -- src/` within `## Overview`'s limits, against the tree with editor-index applied; the JavaScript counts within theirs.
- `make docs` builds with `--strict`.
- In VS Code, on the user's setup (a window connected to WSL, a release `cove` in `cove.path`, the extension installed from `make vscode`): open `tests/project/fixture` after replacing its sources by editor-index's test files, save once, then on a new line in `main` type each `manual` row of `## Expected Behaviour` and check the list (Ctrl+Space reopens it). Then do the same with the files of `test_index.sh`'s scope part and its export part, for the scope and `lib::` rows. Also type `p.` inside a function of a file under `lib/std/` reached through F12.
- Write in the implementation notes which manual rows passed.

---

## Documentation Impact

- **`docs/build.md`**, in editor-index's section "The editor index": the edits in [Addendum: docs/build.md changes](#addendum-docsbuildmd-changes).
- **`docs/editors.md`**: the edits in [Addendum: docs/editors.md changes](#addendum-docseditorsmd-changes).
- **`CLAUDE.md`:**
    1. Architecture item 7 (Driver), after editor-index's sentence on `cove check --index`: "A `decl` record's detail is the declared type (`Decl::sem`, set by `Checker::check_group`, which calls `decl_type` for every declaration, and `Param::sem`, set by `param_type`). After the names come `member` lines (`Indexer::members`, `type_members`): each field and method of each type a detail names, at each pointer level, and of the types of those members in turn, keyed by `describe_type` without top-level qualifiers, sorted; methods are the functions with `self` of the impls on the type's `impl_type_symbol` and, for an instance, its generic's, program-wide. Then `scope` lines, one per pair of modules for which `impl_in_scope` holds. Each module that another imports writes, after its records, `export` lines of what `m::name` reaches through it (`Indexer::exports`, `resolved`: `exported_declarations`, else `Module::c_exported`; statics marked, `test` lines naming test files), only where that differs from the first module it passes on whole, to which a `passes` line points, with `none` for a name it does not reach. `Checker::check_tag` builds every module-level struct's fields, and the index an instance's (`TypeTable::instance_fields`, so `write_index` takes the program non-const)."
    2. Architecture item 9 (Editor support), at the end: "`completion.js` completes after `.` and `m::` from the index: `membersAt` replaces calls and subscripts in the text before the cursor, takes the type of the name the receiver starts with from the nearest record of that name on a line `lineMapping` keeps, follows fields, calls and subscripts through the member lines (`parseIndex`'s `members`), and adds composed structs' members, keeping a method only when its file is in the document's `scopes` (spec 3.5); Cove names starting with `_`, members or `m::` names, only in their own file, C names unfiltered; `moduleNames` combines a module's export lines with those of the modules its `passes` lines name, the first of a name winning and `none` taking a name out, statics only in a test file."
    3. Known gaps, at the end: "Editor completion: a receiver must start with a name whose record is on a line unchanged since the save, the nearest such record above the cursor deciding its type, so a value declared since the save, a cast, `(p).`, `->`, a call of a function-like macro or of a function pointer and a type parameter `T` give none, and a name shadowed in another function can give the wrong type; a generic impl's method has its unsubstituted type, so a chain through one (`v.at(0).`) stops; members of two types spelled alike (structs of one name in two modules) are merged; a module that exposes a large header with C's visibility writes every name it exposes once (GTK 3: 30,681 export lines, about 3.5 MB); no swizzles, keywords or `T::` static functions."
    4. Decisions already made, after editor-index's bullet: "- Editor completion (user decisions, 2026-11-26): completion follows the index, about 50 lines in `src/` (60 measured once the scope rule was added), through the same command line and extension, with no language server; it offers only what the file can reach, methods of impls in scope as `impl_in_scope` decides (spec 3.5), and after `m::` exactly what `m::name` resolves to (spec 2.5), by the compiler's own lookup; Cove `_` names, after `.` and after `m::`, only in their own file, C names, a listed `__foo` among them, as the compiler resolves them; no swizzles for now. Plan choices, not the user's: completion from the saved index, with `decl` records typed and `member` lines (eight fields) after the names for every type a detail names, at each pointer level and closed over member types; the receiver's type found by the extension from the nearest record of its name on an unchanged line, then fields, calls and subscripts; composed members merged by the extension; member lines program-wide and `scope` lines (pairs of modules) that the extension filters methods by; `m::` from `export` lines of each imported module, compacted along whole re-exports by `passes` lines and `none` lines; no keyword completion, which would hide VS Code's word suggestions."
- **No spec, rationale, from-c, README, tour or std change:** completion adds no language rule, and `docs/editors.md` already has a tour link.

---

## Potential Challenges

- **The plans this one builds on.** It edits editor-index's `index.cpp`, `index.h`, `index.js`, `test_index.sh` and documents, and vscode-extension's `extension.js`, `package.json` and `test_vscode.sh`. Implement it after them, as the frontmatter says.
- **More declarations are lowered.** `decl_type` now runs for every declaration and `fields_of` for every struct, so a type that nothing used before is lowered and checked. The 347 tests passed with no change; if a later test shows a new diagnostic for an unused declaration, it is a real problem the checker had skipped, not a regression of this plan.[^decl-types]
- **`feature/vector-types` touches three of these files.**[^vector] Its `check_group` adds a `decl_type(decl)` call for vector typedefs in the same loop as step 2; after both land, that call is redundant and the merge keeps step 2's two lines. Its `decl_type` hunk ends a few lines before `param_type`'s line 347. Its `ast.h` additions are in `Initializer` and `Expr`, away from `Param` and `Decl`. `CLAUDE.md` conflicts; keep both.
- **Output size.** On the research's 37,000-line fixture, whose modules import `std::libc`, the index grows from 6.68 to 7.31 MB: 121 member lines, 551 scope lines, 3,176 export lines (453 kB, 1,064 of them `std::libc`'s) and the `decl` types; the check takes about 5 ms more. An export line costs about 90 bytes plus the module's path, once per imported module. A module that exposes all of GTK 3, as a library module does with C's visibility, writes 30,681 export lines, about 3.5 MB with a short path; a module that re-exports it whole writes one `passes` line instead of a copy, and `parseIndex` reads the 30,000 lines in about 30 ms.[^budget]

---

## Critical Files

- [plans/editor-index.md](editor-index.md): `index.cpp`'s `Indexer` (`declare`, `described`, `record`, `write_index`), `index.js` (`entryOf`, `parseIndex`, `lineMapping`, `declarationOf`) and `test_index.sh`, which this plan edits; its providers are the precedent for the new one.
- [plans/vscode-extension.md](vscode-extension.md): `extension.js` and the rule of one file per feature ("Each feature is a file of its own"), and `test_vscode.sh`'s node part with its `vscode` stub.
- [src/sema/impls.h:101](../src/sema/impls.h#L101): `impl_in_scope`, the scope rule, defined at [src/sema/impls.cpp:66](../src/sema/impls.cpp#L66); [src/sema/impls.h:26](../src/sema/impls.h#L26): `ImplInfo`; [src/sema/impls.h:52](../src/sema/impls.h#L52): `ImplTable::all`; [src/sema/impls.h:73](../src/sema/impls.h#L73): `impl_type_symbol`.
- [src/sema/types.h:40-58](../src/sema/types.h#L40-L58): `Field`, `FieldsState`, `TagInfo` (`fields`, `type_args`, `sym`); [src/sema/types.cpp:402](../src/sema/types.cpp#L402): `instance_fields`; [src/sema/types.cpp:553](../src/sema/types.cpp#L553): `describe_type`.
- [src/sema/check_type.cpp:307](../src/sema/check_type.cpp#L307): `decl_type` and `param_type` (336); [src/sema/check_type.cpp:356](../src/sema/check_type.cpp#L356): `fields_of`; [src/sema/check_type.cpp:455](../src/sema/check_type.cpp#L455): `lookup_member`, whose order of fields, methods and composed structs the extension follows.
- [src/sema/check.cpp:66](../src/sema/check.cpp#L66): `check_group`; [src/sema/check.cpp:159](../src/sema/check.cpp#L159): `check_tag`.
- [src/sema/lookup.h:26-40](../src/sema/lookup.h#L26-L40): `exported_declarations` and `lookup_exported` (defined at [src/sema/lookup.cpp:186](../src/sema/lookup.cpp#L186)), the `m::name` rule `resolved` calls; [src/program.h:36-56](../src/program.h#L36-L56): `Module::reexports` and `c_exported`; [src/sema/resolve.cpp:495](../src/sema/resolve.cpp#L495): `c_exports_naming`, the C fallback `resolved` follows; [src/modules/imports.cpp:240](../src/modules/imports.cpp#L240): `Import::passes_on`.

---

## Non-Goals

- **Unsaved text, a placeholder at the cursor, or a check per keystroke:** editor-index reads saved files only, and this plan keeps that.[^design]
- **Keyword completion:** it would hide VS Code's word suggestions.[^keywords]
- **`T::` completion of static functions, completion of local names in scope, signature help:** not asked for; local names in scope would need the parser's scopes, which it discards.
- **Swizzles:** none for now, as the user decided; they belong to the unmerged vector-types branch.[^vector]
- **Members of a bounded type parameter `T`, and substituted types of a generic impl's methods:** a `T` has no key of its own, since two generics may both call theirs `T`; substituting would need the type arguments of each instance's call.
- **Navigation from a completion item, documentation in items:** the item's detail shows the declaration's line, as a hover does.

---

## Addendum: src/sema/index.cpp and index.h

A unified diff against editor-index's `src/sema/index.cpp` (its addendum):

```diff
--- src/sema/index.cpp
+++ src/sema/index.cpp
@@ -4,7 +4,9 @@
 
 #include "sema/index.h"
 
+#include <algorithm>
 #include <map>
+#include <set>
 #include <sstream>
 
 #include "sema/impls.h"
@@ -59,8 +61,36 @@
 public:
     explicit Indexer(std::ostream &out) : _out(out) {}
 
-    /** Write the records of `module`'s file, in the order of their places. */
-    void module(const Module &module) {
+    /**
+     * Write a `member` line for each field and method of each type a detail described, at each of its pointer levels,
+     * and of the types of those members in turn, sorted (docs/build.md, The editor index).
+     */
+    void members(Program &program) {
+        std::set<std::string> keys;
+
+        for (size_t i = 0; i < _typed.size(); i++) {
+            for (const SemType *level = _typed[i]; level != nullptr;
+                 level = level->kind == SemKind::Pointer ? level->base : nullptr) {
+                SemType bare = *level;
+                bare.quals = 0;
+
+                std::string key = describe_type(&bare);
+
+                if (!keys.insert(key).second) {
+                    break;
+                }
+
+                type_members(program, *level, key);
+            }
+        }
+
+        for (const std::string &line : _sorted) {
+            _out << line;
+        }
+    }
+
+    /** Write the records of `module`'s file, in the order of their places, and, if `imported`, what `m::` reaches. */
+    void module(const Module &module, bool imported) {
         _module = &module;
         imports();
         declarations();
@@ -71,9 +101,91 @@
         }
 
         _lines.clear();
+
+        // Only an imported module can be `m`; a test file reaches the statics of the modules it names (spec 7.9).
+        if (imported) {
+            exports(module);
+        } else if (module.is_test_file) {
+            _sorted.insert("test\t" + module.file->path + '\n');
+        }
     }
 
 private:
+    /**
+     * Keep the `export` lines of `module`, which an importer names as `m` (spec 2.5): for each name `m::name` reaches,
+     * how it resolves, where that differs from what the first module `module` passes on whole resolves it to, and a
+     * `passes` line for each such module, written now so that its order is the imports' order. A module that passes on
+     * `module` in turn, a cycle, is not inherited from.
+     */
+    void exports(const Module &module) {
+        std::set<std::string> names;
+        std::vector<const Module *> passed;
+        auto add_names = [&names](const auto &map) {
+            std::ranges::for_each(map, [&names](const auto &entry) { names.insert(entry.first); });
+        };
+
+        for (const Module *source : module.reexports) {
+            add_names(source->scope.symbols);
+        }
+
+        add_names(module.scope.symbols);
+        add_names(module.c_exported.typedefs);
+        add_names(module.c_exported.values);
+        add_names(module.c_exported.macros);
+
+        for (const Import &import : module.imports.imports) {
+            bool whole = import.is_export && import.names.empty() && import.target != nullptr;
+
+            if (whole && std::ranges::find(import.target->reexports, &module) == import.target->reexports.end()) {
+                passed.push_back(import.target);
+                _out << "passes\t" << module.file->path << '\t' << import.target->file->path << '\n';
+            }
+        }
+
+        for (const std::string &name : names) {
+            std::string own = resolved(module, name);
+            std::string inherited;
+
+            for (size_t i = 0; inherited.empty() && i < passed.size(); i++) {
+                inherited = resolved(*passed[i], name);
+            }
+
+            if (own != inherited) {
+                _sorted.insert("export\t" + module.file->path + '\t' + name + '\t' +
+                               (own.empty() ? "none\t\t0\t0\t0" : own) + '\n');
+            }
+        }
+    }
+
+    /**
+     * What `m::name` names when `m` names `module`, as an export line's last five fields: kind, place, and 1 if static
+     * (spec 2.5): the one declaration `exported_declarations` finds, else the C name or macro `module` exposes; empty
+     * if it names nothing or is ambiguous.
+     */
+    static std::string resolved(const Module &module, const std::string &name) {
+        std::vector<Symbol *> found = exported_declarations(module, name);
+
+        if (found.size() == 1) {
+            return std::string(symbol_kind(*found[0])) + '\t' + target_of(declared_at(*found[0])) + '\t' +
+                   (found[0]->is_static ? "1" : "0");
+        }
+
+        const CDeclarations &c = module.c_exported;
+        const auto *names = c.typedefs.contains(name) ? &c.typedefs : c.values.contains(name) ? &c.values : &c.macros;
+        auto decl = names->find(name);
+
+        if (!found.empty() || decl == names->end()) {
+            return "";
+        }
+
+        const CName &c_name = decl->second;
+        bool function = c_name.type != nullptr && c_name.type->kind == SemKind::Function;
+        const char *value = c_name.is_macro ? "macro" : function ? "function" : "variable";
+
+        return std::string(names == &c.typedefs ? "type" : value) + '\t' +
+               target_of(c_name.file, c_name.line, c_name.col) + "\t0";
+    }
+
     /** Each imported module's name, to the module's file, and each listed name, to what it names. */
     void imports() {
         for (const Import &import : _module->imports.imports) {
@@ -105,7 +217,7 @@
 
             for (const DeclGroup *group : tag.members) {
                 for (const Decl *decl : group->decls) {
-                    declare(decl->name, "property", nullptr);
+                    declare(decl->name, "property", nullptr, decl->sem);
                 }
             }
 
@@ -124,7 +236,7 @@
             bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
             const char *kind =
                 is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
-            declare(decl.name, kind, decl.sym);
+            declare(decl.name, kind, decl.sym, decl.sem);
             type_params(decl.type_params);
         }
 
@@ -136,7 +248,7 @@
 
         for (const Type &type : _module->ast.all<Type>()) {
             for (const Param &param : type.params) {
-                declare(param.name, "parameter", nullptr);
+                declare(param.name, "parameter", nullptr, param.sem);
             }
 
             declare(type.va_param.name, "parameter", nullptr);
@@ -156,11 +268,12 @@
 
     /**
      * Declare `name`: with `sym`, a module-level symbol or impl function, which an outline shows, at the symbol's
-     * place (a function's first declaration) and with an impl function's impl as its detail; else at its own place.
+     * place (a function's first declaration) and with an impl function's impl as its detail; else at its own place,
+     * with `type`, its declared type, as its detail.
      */
-    void declare(const Ident &name, const char *kind, const Symbol *sym) {
+    void declare(const Ident &name, const char *kind, const Symbol *sym, const SemType *type = nullptr) {
         if (sym == nullptr) {
-            record("decl", name, kind, target_of(name.loc));
+            record("decl", name, kind, target_of(name.loc), described(type));
 
             return;
         }
@@ -170,6 +283,43 @@
         record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), container);
     }
 
+    /**
+     * Keep the member lines of `type` under `key`: the fields of a struct, union or instance, whose fields are built
+     * here if no code named one, then the methods of the type's impls and of its generic's impls.
+     */
+    void type_members(Program &program, const SemType &type, const std::string &key) {
+        TagInfo *tag = type.kind == SemKind::Tag ? type.tag : nullptr;
+        bool instance = tag != nullptr && !tag->type_args.empty();
+        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
+        const std::vector<Field> *fields =
+            instance ? program.types.instance_fields(*tag) : (built ? &tag->fields : nullptr);
+
+        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
+            const Field &field = (*fields)[i];
+            member(key, field.name, field.is_composed ? "composed" : "property", field.loc, field.type);
+        }
+
+        const Symbol *own = impl_type_symbol(program.impls, &type);
+        const Symbol *generic = instance ? tag->sym : nullptr;
+
+        for (const ImplInfo &impl : program.impls.all) {
+            for (const auto &[name, function] : impl.functions) {
+                bool method = function->decl != nullptr && function->decl->has_self;
+
+                if (method && (impl.type == own || impl.type == generic)) {
+                    member(key, name, "method", function->loc, function->decl->sem);
+                }
+            }
+        }
+    }
+
+    /** Keep a member line: the type's key, the member's name, kind, place and type. */
+    void member(const std::string &key, const std::string &name, const char *kind, const Loc &at,
+                const SemType *type) {
+        _sorted.insert("member\t" + key + '\t' + name + '\t' + kind + '\t' + target_of(at) + '\t' +
+                        described(type) + '\n');
+    }
+
     /** Names in types, calls, expressions and designators, and tags named without a body. */
     void uses() {
         // Calls first: the name a method call calls is the method's, which no other record may take.
@@ -284,8 +434,10 @@
         }
     }
 
-    /** A value's type as a hover shows it; empty when the frontend does not know it. */
-    static std::string described(const SemType *type) {
+    /** A value's type as a hover shows it, kept for `members`; empty when the frontend does not know it. */
+    std::string described(const SemType *type) {
+        _typed.push_back(type);
+
         return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
     }
 
@@ -311,17 +463,40 @@
     std::ostream &_out;
     const Module *_module = nullptr;
 
+    /** Every type a detail described, in order, and the types of their members, for `members`. */
+    std::vector<const SemType *> _typed;
+
     /** The current module's records by their offset: the first record for a place wins, and they print in order. */
     std::map<uint32_t, std::string> _lines;
+
+    /** The `member`, `export` and `test` lines, sorted, each once. */
+    std::set<std::string> _sorted;
+
 };
 
 } // namespace
 
-void write_index(const Program &program, std::ostream &out) {
+void write_index(Program &program, std::ostream &out) {
     Indexer indexer(out);
+    std::set<const Module *> imported;
 
     for (const auto &module : program.modules) {
-        indexer.module(*module);
+        std::ranges::for_each(module->imports.imports, [&](const Import &import) { imported.insert(import.target); });
+    }
+
+    for (const auto &module : program.modules) {
+        indexer.module(*module, imported.contains(module.get()));
+    }
+
+    indexer.members(program);
+
+    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
+    for (const auto &from : program.modules) {
+        for (const auto &to : program.modules) {
+            if (impl_in_scope(*from, *to)) {
+                out << "scope\t" << from->file->path << '\t' << to->file->path << '\n';
+            }
+        }
     }
 }
 
```

In `src/sema/index.h`, the declaration and its comment become:

```cpp
/**
 * Write the editor index of `cove check --index` (docs/build.md, The editor index): one tab-separated line per name in
 * each module's file, in the order of the modules and of the names in each file, then a line per member of each type
 * those lines name, then a line per pair of modules where the first can call the second's impls (spec 3.5); after
 * each imported module's records, what `m::name` reaches through it (spec 2.5). The program is not const because an
 * instance's fields are built on first use.
 */
void write_index(Program &program, std::ostream &out);
```

---

## Addendum: editors/vscode/completion.js

```js
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion after `.` and `m::`, from the index of the last check (docs/build.md, The editor index): the fields and
// methods of the type before the `.`, which the index lists under that type's spelling, and the declarations of a
// module. The line being typed has no records, so the type comes from records of the same name on unchanged lines.
// Only what the file can reach is offered: methods of impls in its scope (spec 3.5), as the index's scope lines say,
// and after `m::` what `m::name` reaches (spec 2.5), as the index's export lines say.
'use strict';

const vscode = require('vscode');
const { readLines } = require('./check');
const { entryOf, declarationOf } = require('./index');

/** VS Code's item kind for each kind a member or a module's declaration has. */
const ITEM_KINDS = { property: 'Field', composed: 'Field', method: 'Method', struct: 'Struct', enum: 'Enum',
    type: 'Class', interface: 'Interface', function: 'Function', variable: 'Variable', enumMember: 'EnumMember',
    macro: 'Constant' };

/** The kinds of record whose detail is the type of a value that a receiver can start with. */
const VALUE_KINDS = new Set(['variable', 'parameter', 'function', 'macro']);

/** What a call and a subscript become in the text before the cursor, once their brackets are taken out. */
const CALL = '\u0001';
const INDEX = '\u0002';

/** The qualifiers at the end of a type's spelling, which belong to the outermost pointer. */
const TRAILING_QUALIFIERS = /(?:\s*\b(?:const|volatile|restrict|_Atomic))+$/;

/**
 * Register the completion provider, which `.` and `:` start.
 *
 * @param context - the extension's context.
 */
function registerCompletion(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const provider = { provideCompletionItems: complete };
    context.subscriptions.push(vscode.languages.registerCompletionItemProvider(selector, provider, '.', ':'));
}

/** The items at a position: what `m::` reaches after it, the receiver's members after `.`; else none. */
function complete(document, position) {
    const found = entryOf(document);
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const module = before.match(/\b([A-Za-z_]\w*)::\w*$/);
    const file = document.uri.fsPath;
    const members = () => membersAt(found, file, position.line, before);
    const names = !found ? null : module ? moduleNames(found, file, module[1]) : members();
    const texts = new Map();
    const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
    const linesOf = path => found.index.get(path)?.lines ?? read(path);

    return names ? [...names.values()].map(m => item(m, linesOf)) : undefined;
}

/**
 * The members of the receiver that `before`, the text of line `line` up to the cursor, ends with: a name, then any
 * fields, method calls and subscripts, each after `.` or `?.`, then `.` or `?.` and the start of a member's name.
 * Members starting with `_`, private by convention, count only in the file that declares them.
 *
 * @param found - the document's index entry, from `entryOf`.
 * @param file - the document's file, whose scope decides which impls' methods count.
 * @returns a Map from each member's name to the member; null if the receiver's type is not known or has none.
 */
function membersAt(found, file, line, before) {
    const scope = found.index.scopes.get(file) ?? [];
    let text = before;

    for (let last = null; last !== text;) {
        last = text;
        text = text.replace(/\([^()]*\)/g, CALL).replace(/\[[^[\]]*\]/g, INDEX);
    }

    const chain = text.match(/([A-Za-z_]\w*)((?:[\u0001\u0002]|\??\.[A-Za-z_]\w*)*)\??\.\w*$/);
    let type = chain && typeOfName(found, chain[1], line);

    for (const step of chain?.[2].match(/[\u0001\u0002]|\w+/g) ?? []) {
        const member = step === CALL || step === INDEX ? null : membersOf(found.index, scope, type).get(step);
        type = step === CALL ? returnType(type) : step === INDEX ? elementType(type) : member?.type;
    }

    const members = type ? membersOf(found.index, scope, type) : null;
    const isPrivate = ([name, member]) => name.startsWith('_') && member.file !== file;
    [...(members ?? [])].filter(isPrivate).forEach(([name]) => members.delete(name));

    return members?.size ? members : null;
}

/**
 * The type of `name` at line `line` now: the detail of the nearest record at or above that line, on a line not edited
 * since the index was made, that names a variable, parameter, function or macro called `name`.
 */
function typeOfName(found, name, line) {
    let best = null;

    for (const r of found.entry.records) {
        const now = found.mapping.toCurrent(r.line);
        const named = found.entry.lines[r.line].slice(r.start, r.end) === name;

        if (named && r.role !== 'top' && r.detail && VALUE_KINDS.has(r.kind) && now >= 0 && now <= line &&
            (!best || now >= best.now)) {
            best = { now, type: r.detail };
        }
    }

    return best?.type ?? null;
}

/**
 * The members of a value of `type`, by name: at each pointer level, outermost first, the members the index lists
 * under that level's spelling, then those of the structs its composed fields hold. A method counts only when its impl
 * is in a module of `scope`, the files of the modules whose impls the file can call. The first member of a name wins.
 */
function membersOf(index, scope, type, result = new Map(), seen = new Set()) {
    for (let level = type && unqualified(type); level && !seen.has(level); level = pointee(level)) {
        const own = (index.members.get(level) ?? []).filter(m => m.kind !== 'method' || scope.includes(m.file));
        seen.add(level);
        own.forEach(member => result.set(member.name, result.get(member.name) ?? member));
        own.filter(m => m.kind === 'composed').forEach(m => membersOf(index, scope, m.type, result, seen));
    }

    return result;
}

/** A type's spelling without its own qualifiers: a pointer's after its `*`, any other type's before it. */
function unqualified(type) {
    const bare = type.replace(TRAILING_QUALIFIERS, '');

    return bare.endsWith('*') ? bare : bare.replace(/^(?:(?:const|volatile|restrict|_Atomic) )+/, '');
}

/** What a pointer points to, without its qualifiers; null for any other type. */
function pointee(type) {
    return type.endsWith('*') ? unqualified(type.slice(0, -1).trimEnd()) : null;
}

/** An array's or a pointer's element; null for any other type. */
function elementType(type) {
    const bare = type && unqualified(type);

    return bare?.endsWith('[]') ? bare.slice(0, -2) : bare && pointee(bare);
}

/** A function type's result, `int` in `int (const struct Point *)`; null for any other type. */
function returnType(type) {
    return type?.match(/^(.*) \(.*\)$/)?.[1] ?? null;
}

/**
 * What `m::name` reaches for a module the document binds as `name` (spec 2.5), by name: the module's export lines, then
 * what it inherits from each module it passes on whole, the first of a name winning, with the names it cannot reach
 * (`none`) taken out; statics only in a test file, and Cove names starting with `_` only in the file that declares
 * them, while C names, a listed `__foo` among them, stay as the compiler resolves them.
 *
 * @param file - the document's file.
 */
function moduleNames(found, file, name) {
    const binding = found.entry.records.find(r => r.kind === 'namespace' && r.target &&
        found.entry.lines[r.line].slice(r.start, r.end) === name);
    const reached = binding ? [...exportsOf(found.index, binding.target.file, new Map()).values()] : [];

    const isPrivate = e => e.name.startsWith('_') && e.file !== file && e.file.endsWith('.cove');
    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(e);

    return new Map(reached.filter(shown).map(e => [e.name, e]));
}

/** A module's names, by name: its export lines, then those it inherits; `none` lines block a name, then go. */
function exportsOf(index, module, done) {
    if (!done.has(module)) {
        const result = new Map((index.exports.get(module) ?? []).map(e => [e.name, e]));

        for (const passed of index.passes.get(module) ?? []) {
            exportsOf(index, passed, done).forEach((e, name) => result.set(name, result.get(name) ?? e));
        }

        [...result].filter(([, e]) => e.kind === 'none').forEach(([name]) => result.delete(name));
        done.set(module, result);
    }

    return done.get(module);
}

/** A completion item: a field shows its type, anything else its declaration's line, read through `linesOf`. */
function item(member, linesOf) {
    const result = new vscode.CompletionItem(member.name, vscode.CompletionItemKind[ITEM_KINDS[member.kind]]);
    const isField = member.kind === 'property' || member.kind === 'composed';
    const line = member.file && !isField ? declarationOf(linesOf(member.file), member.line) : '';
    result.detail = line ? line.replace(/\s*\{.*$/, '') : member.type;

    return result;
}

module.exports = { registerCompletion, membersAt, moduleNames };
```

---

## Addendum: index.js and extension.js changes

A unified diff against editor-index's `index.js` and its version of `extension.js`:

```diff
--- editors/vscode/index.js
+++ editors/vscode/index.js
@@ -22,6 +22,18 @@
 /** The fields of an index line: role, file, line, column, length, kind, target file, line and column, detail. */
 const FIELDS = 10;
 
+/**
+ * The fields of a member line (`member`, the type, the member's name, kind, file, line and column, and its type) and of
+ * an export line (`export`, the module's file, the name, kind, file, line and column, and 1 if static).
+ */
+const MEMBER_FIELDS = 8;
+
+/** The fields of a scope or passes line: the line's kind and two modules' files. */
+const SCOPE_FIELDS = 3;
+
+/** The fields of a test line: `test` and a test file's path. */
+const TEST_FIELDS = 2;
+
 /** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
 const indexes = new Map();
 
@@ -187,7 +199,11 @@
  *
  * @param cwd - the directory relative paths start from.
  * @param text - the index cove printed.
- * @returns a Map from each Cove file to `{ lines, records }`.
+ * @returns a Map from each Cove file to `{ lines, records }`, with properties for completion: `members`, a Map from
+ * each type to its members, `{ name, kind, file, line, type }`; `scopes`, from each module's file to the files of the
+ * modules whose impls it can call; `exports`, from a module's file to its export lines, `{ name, kind, file, line,
+ * isStatic }`; `passes`, from a module's file to the files of the modules whose exports it inherits; `tests`, the Set
+ * of test files.
  */
 function parseIndex(cwd, text) {
     const texts = new Map();
@@ -197,8 +213,26 @@
     const columnOf = (file, line, bytes) => Buffer.from(linesOf(file)[line] ?? '').subarray(0, bytes).toString()
         .length;
     const files = new Map();
+    const [members, scopes, exports, passes, tests] = [new Map(), new Map(), new Map(), new Map(), new Set()];
+    const add = (map, key, value) => (map.get(key) ?? map.set(key, []).get(key)).push(value);
+
+    for (const f of text.split('\n').map(row => row.split('\t'))) {
+        const declared = () => ({ name: f[2], kind: f[3], file: f[4] && fileOf(f[4]), line: f[5] - 1 });
+
+        if (f.length === MEMBER_FIELDS && f[0] === 'member') {
+            add(members, f[1], { ...declared(), type: f[7] });
+        } else if (f.length === MEMBER_FIELDS && f[0] === 'export') {
+            add(exports, fileOf(f[1]), { ...declared(), isStatic: f[7] === '1' });
+        } else if (f.length === SCOPE_FIELDS && (f[0] === 'scope' || f[0] === 'passes')) {
+            add(f[0] === 'scope' ? scopes : passes, fileOf(f[1]), fileOf(f[2]));
+        } else if (f.length === TEST_FIELDS && f[0] === 'test') {
+            tests.add(fileOf(f[1]));
+        }
+
+        if (f.length !== FIELDS) {
+            continue;
+        }
 
-    for (const f of text.split('\n').map(row => row.split('\t')).filter(fields => fields.length === FIELDS)) {
         const file = fileOf(f[1]);
         const [line, column, length, targetLine] = [f[2] - 1, f[3] - 1, Number(f[4]), f[7] - 1];
         const target = f[6] && { file: fileOf(f[6]), line: targetLine };
@@ -215,6 +249,8 @@
             end: columnOf(file, line, column + length), kind: f[5], target: target || null, detail: f[9] });
     }
 
+    Object.assign(files, { members, scopes, exports, passes, tests });
+
     return files;
 }
 
@@ -250,4 +286,4 @@
     return (lines[line] ?? '').trim().replace(/\s*\{$/, '');
 }
 
-module.exports = { registerIndex, parseIndex, lineMapping, declarationOf };
+module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, entryOf };
--- editors/vscode/extension.js
+++ editors/vscode/extension.js
@@ -7,6 +7,7 @@
 'use strict';
 
 const { registerCheckOnSave } = require('./check');
+const { registerCompletion } = require('./completion');
 const { registerDebugSetup } = require('./debug');
 const { registerIndex } = require('./index');
 
@@ -17,6 +18,7 @@
  */
 function activate(context) {
     registerCheckOnSave(context, registerIndex(context));
+    registerCompletion(context);
     registerDebugSetup(context);
 }
```

`references` in `index.js` iterates the Map's entries, which do not include the properties `parseIndex` adds, so it is unaffected.

---

## Addendum: tests/project/test_index.sh changes

1. The header comment's first sentence gains, after "where it is declared;": `the type of each declaration, the members of each type the lines name, whose impls each module can call, and what m::name reaches through each imported module;`.

2. In `expected`, five lines gain a detail:

    ```text
    decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|struct Point
    decl|source/main.cove|6|9|5|variable|source/main.cove|6|9|int
    decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|int
    decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|int
    decl|source/geo.cove|8|9|4|method|source/geo.cove|8|9|int (const Self *)
    ```

    and after its last line (`use|source/geo.cove|19|30|1|property|source/geo.cove|4|9|int`) come:

    ```text
    member|struct Point|area|method|source/geo.cove|18|9|int (const struct Point *)
    member|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)
    member|struct Point|x|property|source/geo.cove|3|9|int
    member|struct Point|y|property|source/geo.cove|4|9|int
    scope|source/main.cove|source/main.cove
    scope|source/main.cove|source/geo.cove
    scope|source/geo.cove|source/geo.cove
    ```

    and before the member lines come `geo`'s export lines:

    ```text
    export|source/geo.cove|Area|interface|source/geo.cove|7|7|0
    export|source/geo.cove|Point|struct|source/geo.cove|2|8|0
    ```

    The expected index is then 46 lines: the 37, two export lines, four member lines and three scope lines.

3. At the end of the file, after the `cove build --index` check, add:

    ````sh
    # Member and scope lines: composed fields, a struct no code reads a field of, an instance's fields and its generic
    # impl's method, an impl on a pointer type, the declared types of parameters and a local, and two extension methods
    # behind a hub: `hidden`, whose module the hub imports, is out of main's scope; `passed`, re-exported, is in it.
    cat >source/shapes.cove <<'COVE'
    struct Base {
        int id;
    }

    impl Base {
        int ident() const {
            return self.id;
        }
    }

    struct Circle {
        compose Base base;
        int r;
    }

    struct Pair<T> {
        T first;
        T second;
    }

    impl<T> Pair<T> {
        T *left() {
            return &self.first;
        }
    }

    impl char * {
        char head() const {
            return **self;
        }
    }
    COVE
    printf 'import shapes { Base };\n\nimpl Base {\n    int hidden() const {\n        return 0;\n    }\n}\n' >source/hidden.cove
    printf 'import shapes { Base };\n\nimpl Base {\n    int passed() const {\n        return 1;\n    }\n}\n' >source/passed.cove
    printf 'import hidden;\nexport import passed;\n' >source/hub.cove
    cat >source/main.cove <<'COVE'
    import shapes { Circle, Pair };
    import hub;

    int area(const Circle *c, char *text) {
        Pair<int> pair = {};

        return 0;
    }

    int main() {
        return 0;
    }
    COVE
    out=$(index)

    for line in 'decl|source/main.cove|4|24|1|parameter|source/main.cove|4|24|const struct Circle *' \
        'decl|source/main.cove|4|33|4|parameter|source/main.cove|4|33|char *' \
        'decl|source/main.cove|5|15|4|variable|source/main.cove|5|15|struct Pair<int>' \
        'member|char *|head|method|source/shapes.cove|28|10|char (char *const *)' \
        'member|struct Base|hidden|method|source/hidden.cove|4|9|int (const struct Base *)' \
        'member|struct Base|id|property|source/shapes.cove|2|9|int' \
        'member|struct Base|ident|method|source/shapes.cove|6|9|int (const struct Base *)' \
        'member|struct Base|passed|method|source/passed.cove|4|9|int (const struct Base *)' \
        'member|struct Circle|base|composed|source/shapes.cove|12|18|struct Base' \
        'member|struct Circle|r|property|source/shapes.cove|13|9|int' \
        'member|struct Pair<int>|first|property|source/shapes.cove|17|7|int' \
        'member|struct Pair<int>|left|method|source/shapes.cove|22|8|T * (struct Pair<T> *)' \
        'member|struct Pair<int>|second|property|source/shapes.cove|18|7|int' \
        'scope|source/main.cove|source/main.cove' \
        'scope|source/main.cove|source/shapes.cove' \
        'scope|source/main.cove|source/hub.cove' \
        'scope|source/main.cove|source/passed.cove' \
        'scope|source/hub.cove|source/hidden.cove'; do
        grep -qxF "$line" <<<"$out"
    done

    [[ $out != *"scope|source/main.cove|source/hidden.cove"* ]]
    ````

    Each line was printed by the prototype for these files.

4. After that part, add the export part:

    ````sh
    # Export lines: what `lib::name` reaches. `lib` passes on `whole` whole, which passes on `deeper`, so `lib` writes a
    # passes line and only what differs: its own names, the listed `kept` of `part` (not `dropped`), its own header's C
    # names with the listed `__listed` (not `__secret`), its static `helper` marked, its `_helper`, which completion hides
    # outside lib.cove, and `none` for `whole`'s static.
    # `other`, which it imports without passing it on, gives it nothing.
    printf 'int lib_c(int x);\nint __secret(void);\nint __listed(void);\n#define LIB_LIMIT 3\n' >source/lib.h
    printf 'int deep_c(void);\n' >source/deep.h
    cat >source/lib.cove <<'COVE'
    export import whole;
    export import part { kept };
    import other;
    import c "lib.h" { __listed };

    int own(void) {
        return other_fn();
    }

    static int helper(void) {
        return 0;
    }

    int _helper(void) {
        return 6;
    }
    COVE
    printf 'export import deeper;\n\nint whole_fn(void) {\n    return 1;\n}\n\nstatic int whole_helper(void) {\n    return 0;\n}\n' >source/whole.cove
    printf 'import c "deep.h";\n\nint deeper_fn(void) {\n    return 2;\n}\n' >source/deeper.cove
    printf 'int kept(void) {\n    return 3;\n}\n\nint dropped(void) {\n    return 4;\n}\n' >source/part.cove
    printf 'int other_fn(void) {\n    return 5;\n}\n' >source/other.cove
    printf 'import lib;\n\nint main() {\n    return lib::own() + lib::kept() + lib::LIB_LIMIT - 6;\n}\n' >source/main.cove
    out=$(index)

    for line in 'passes|source/lib.cove|source/whole.cove' \
        'passes|source/whole.cove|source/deeper.cove' \
        'export|source/lib.cove|LIB_LIMIT|macro|source/lib.h|4|9|0' \
        'export|source/lib.cove|__listed|function|source/lib.h|3|5|0' \
        'export|source/lib.cove|helper|function|source/lib.cove|10|12|1' \
        'export|source/lib.cove|kept|function|source/part.cove|1|5|0' \
        'export|source/lib.cove|lib_c|function|source/lib.h|1|5|0' \
        'export|source/lib.cove|own|function|source/lib.cove|6|5|0' \
        'export|source/lib.cove|_helper|function|source/lib.cove|14|5|0' \
        'export|source/lib.cove|whole_helper|none||0|0|0' \
        'export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0' \
        'export|source/deeper.cove|deep_c|function|source/deep.h|1|5|0' \
        'export|source/deeper.cove|deeper_fn|function|source/deeper.cove|3|5|0'; do
        grep -qxF "$line" <<<"$out"
    done

    for name in dropped other_fn __secret whole_fn deeper_fn deep_c; do
        [[ $out != *"export|source/lib.cove|$name|"* ]]
    done

    [[ $out != *"export|source/main.cove|"* ]]
    ````

    Every expected line was printed by the prototype, and each name it offers for `lib` was checked by compiling `(void)lib::<name>;`: the eight reach (`_helper` too, which the extension then hides), and `helper`, `dropped`, `other_fn`, `__secret` and `whole_helper` are errors outside a test file.

---

## Addendum: test_vscode.sh changes

In part 3's `node -` block, after editor-index's additions and before `END`, add:

```js
const fs = require('fs');
const { membersAt, moduleNames } = require(`${process.env.EXT}/completion.js`);
fs.writeFileSync(`${proj}/source/shapes.cove`, 'struct Base {\n    int id;\n}\n\nstatic int hidden;\n');
fs.writeFileSync(`${proj}/source/use.cove`, 'import shapes;\n\nvoid f(const Circle *c) {\n}\n');
const shapes = parseIndex(proj, [
    'use\tsource/use.cove\t1\t8\t6\tnamespace\tsource/shapes.cove\t1\t1\t',
    'decl\tsource/use.cove\t3\t22\t1\tparameter\tsource/use.cove\t3\t22\tconst struct Circle *',
    'top\tsource/shapes.cove\t1\t8\t4\tstruct\tsource/shapes.cove\t1\t8\t',
    'top\tsource/shapes.cove\t5\t12\t6\tvariable\tsource/shapes.cove\t5\t12\t',
    'member\tstruct Base\tid\tproperty\tsource/shapes.cove\t2\t9\tint',
    'member\tstruct Base\tident\tmethod\tsource/shapes.cove\t9\t9\tint (const struct Base *)',
    'member\tstruct Base\thidden\tmethod\tsource/hidden.cove\t4\t9\tint (const struct Base *)',
    'member\tstruct Base\tpassed\tmethod\tsource/passed.cove\t4\t9\tint (const struct Base *)',
    'member\tstruct Circle\tbase\tcomposed\tsource/shapes.cove\t12\t18\tstruct Base',
    'member\tstruct Circle\tr\tproperty\tsource/shapes.cove\t13\t9\tint',
    'scope\tsource/use.cove\tsource/use.cove',
    'scope\tsource/use.cove\tsource/shapes.cove',
    'scope\tsource/use.cove\tsource/passed.cove',
].join('\n'));
const file = `${proj}/source/use.cove`;
const use = shapes.get(file);
const typed = text => {
    const current = [...use.lines.slice(0, 3), text, ...use.lines.slice(3)];
    const members = membersAt({ index: shapes, entry: use, mapping: lineMapping(use.lines, current) }, file, 3, text);
    return members && [...members.keys()].sort();
};
assert.deepStrictEqual(typed('    c.'), ['base', 'id', 'ident', 'passed', 'r']);
assert.deepStrictEqual(typed('    f(c.base.i'), ['id', 'ident', 'passed']);
assert.strictEqual(typed('    c.base.ident().'), null);
assert.strictEqual(typed('    d.'), null);
fs.writeFileSync(`${proj}/source/app.cove`, 'import lib;\n');
const libs = parseIndex(proj, [
    'use\tsource/app.cove\t1\t8\t3\tnamespace\tsource/lib.cove\t1\t1\t',
    'passes\tsource/lib.cove\tsource/whole.cove',
    'passes\tsource/whole.cove\tsource/deeper.cove',
    'export\tsource/deeper.cove\tdeep_c\tfunction\tsource/deep.h\t1\t5\t0',
    'export\tsource/deeper.cove\tdeeper_fn\tfunction\tsource/deeper.cove\t3\t5\t0',
    'export\tsource/lib.cove\tLIB_LIMIT\tmacro\tsource/lib.h\t4\t9\t0',
    'export\tsource/lib.cove\t__listed\tfunction\tsource/lib.h\t3\t5\t0',
    'export\tsource/lib.cove\thelper\tfunction\tsource/lib.cove\t10\t12\t1',
    'export\tsource/lib.cove\tkept\tfunction\tsource/part.cove\t1\t5\t0',
    'export\tsource/lib.cove\town\tfunction\tsource/lib.cove\t6\t5\t0',
    'export\tsource/lib.cove\t_helper\tfunction\tsource/lib.cove\t14\t5\t0',
    'export\tsource/lib.cove\twhole_helper\tnone\t\t0\t0\t0',
    'export\tsource/part.cove\tdropped\tfunction\tsource/part.cove\t5\t5\t0',
    'export\tsource/whole.cove\twhole_fn\tfunction\tsource/whole.cove\t3\t5\t0',
    'export\tsource/whole.cove\twhole_helper\tfunction\tsource/whole.cove\t7\t12\t1',
].join('\n'));
const app = `${proj}/source/app.cove`;
const inApp = { index: libs, entry: libs.get(app), mapping: lineMapping(libs.get(app).lines, libs.get(app).lines) };
const reached = ['LIB_LIMIT', '__listed', 'deep_c', 'deeper_fn', 'kept', 'own', 'whole_fn'];
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), reached);
libs.tests.add(app);
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), [...reached, 'helper'].sort());
assert.strictEqual(moduleNames(inApp, app, 'other').size, 0);
```

`typed` inserts the text as a new, unsaved line 3 (from 0) of `use.cove`, so the parameter's `decl` record on line 2 is the nearest one above. The scope lines give `use.cove` the modules `shapes` and `passed`, not `hidden`, so `passed` is offered and `hidden` is not. The second index is the export part's output for `lib` (less `lib_c`), read from `app.cove`: inherited names come through the two passes lines, `whole_helper` is taken out by its `none` line, `_helper` is hidden because `app.cove` does not declare it while the C name `__listed` stays, and the static `helper` appears once `app.cove` is a test file. `parseIndex` and `lineMapping` are the names editor-index's additions already took from `index.js`, and `completion.js` uses no part of the `vscode` stub when it loads.

---

## Addendum: docs/build.md changes

In editor-index's section "The editor index":

1. The table's `detail` row becomes: ``| detail | for a `use`, the type of what it names as cove's messages spell it, such as `struct Point` or `int (int)`, when it is known; for a `decl`, the type it declares, spelled the same way; for the `top` line of an impl's function, the impl, such as `Point` or `Point::Area`; otherwise empty |``.

2. The last sentence of the paragraph that starts "The lines come file by file" becomes: `A reader takes the lines with ten fields as names, and the member, export, passes, test and scope lines below as what they are, and skips any other line, which a later version may add.`

3. Before the paragraph that starts "What the index leaves out", add:

    ````markdown
    After the names come `member` lines, which an editor's completion reads: one for each field and method of each type that a line's detail names, at each of its pointer levels, and of the types of those members in turn, sorted. Each holds eight fields, separated by tabs:

    | Field | Meaning |
    |---|---|
    | `member` | the line's kind |
    | type | the type as cove's messages spell it, without its own qualifiers: `struct Point`, `struct Vec<int>`, `char *` |
    | name | the member's name |
    | kind | `property` (a field), `composed` (a field declared with `compose`, whose struct's members are promoted, [spec 5](spec.md#5-composition)) or `method` |
    | file, line, column | where the member is declared, as for a name; an empty file and `0` and `0` for a member of a C struct |
    | member type | a field's type, or a method's function type with `self` as its first parameter, as cove's messages spell it |

    For `struct Point` with a method `sum`, two of its lines are:

    ```text
    member|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)
    member|struct Point|x|property|source/geo.cove|3|9|int
    ```

    The methods are those of every impl on the type, inherent or trait, in any module, and for an instance of a generic struct also those of the generic's impls, with its type parameters as written, as `T * (struct Pair<T> *)`; static functions are left out. A method's file is its impl's module. Two types that cove's messages spell alike, as structs of one name in two modules, share their member lines.

    Last come `scope` lines, three fields each: `scope`, a module's file, and the file of a module whose impls it can call ([spec 3.5](spec.md#35-impls-across-modules)): itself, a module it imports, or a module one of those passes on with `export import`. A module's lines come together:

    ```text
    scope|source/main.cove|source/main.cove
    scope|source/main.cove|source/geo.cove
    ```

    An editor offers a method of a member line only in a file whose scope lines name the method's file.

    Each module that another module imports also writes, after its own lines, what `m::name` reaches when `m` names it ([spec 2.5](spec.md#25-qualified-names)): its declarations, what it passes on with `export import`, and the C names and macros it exposes. An `export` line holds eight fields: `export`, the module's file, the name, its kind (or `none`), where it is declared (for a C name, in its header), and `1` for a static declaration, which only a test file reaches, else `0`. A module that passes on another whole, with no list, writes a `passes` line (`passes`, its file, the other's file) and export lines only for the names it resolves differently, with `none` for one it does not reach; its names are its export lines, then those of each module its passes lines name, in their order, the first of a name winning, without `none` names:

    ```text
    passes|source/lib.cove|source/whole.cove
    export|source/lib.cove|kept|function|source/part.cove|1|5|0
    export|source/lib.cove|whole_helper|none||0|0|0
    export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0
    ```

    Here `lib::` reaches `kept`, which `lib` lists from `part`, and `whole_fn`, from `whole`, but not `whole_helper`, which is static in `whole`. A `test` line (`test` and a file) names each test file of a test build.
    ````

---

## Addendum: docs/editors.md changes

1. The page's first paragraph: after editor-index's "takes you to definitions, finds references, shows types on hover, lists a file's declarations in the outline and colours names by what they are," add "completes members after `.` and a module's names after `::`,".
2. The Settings table: in the `cove.checkOnSave` row, `navigation has no index` becomes `navigation and completion have no index`.
3. A new section after editor-index's "Navigation, hover and colours":

    ````markdown
    ## Completion

    After `.`, the extension offers the fields and methods of the value before it, through pointers at any depth and through composed structs; a field shows its type and a method its declaration. After `m::`, it offers every name `m::name` reaches: m's declarations, what it passes on with `export import`, and the C names and macros it exposes, statics too in a test file. Both come from the last check's index ([the editor index](build.md#the-editor-index)).

    The line you are typing has no index yet, so the extension takes the value's type from the nearest line above, unchanged since the last save, that names a variable, parameter, function or macro of that name, and follows the fields, method calls and subscripts after it: `shape.base.`, `list.first().`, `points[i].`. Methods are offered only when the file can call them: their impl is in the file's own module, in a module it imports, or in one that an imported module passes on with `export import` ([spec 3.5](spec.md#35-impls-across-modules)); this holds for promoted methods too. Names that start with `_`, private by convention, are offered only in the file that declares them, as members and after `m::`; a C name after `m::` is offered as cove resolves it, so `__foo` appears when an `import c` lists it. When the type is not known, VS Code's own word suggestions remain.

    Completion misses a value declared since the last save, an expression that does not start with a name, such as a cast or `(p).`, members reached through `->`, a call of a function-like macro or a function pointer, a type parameter `T`, and what a generic struct's method returns, as in `v.at(0).`. A name declared in two functions takes the type of the nearest mention above the cursor.
    ````

---

## Notes

[^prototype]: The prototype was a copy of editor-index's scratch prototype (`8cd0038` with editor-index's `src/` changes and a stand-in for cove-check) with this plan's `src/` changes. Built with `make PROFILE=release`, the changed files passed `clang-tidy --warnings-as-errors='*'`, and `make test` passed 347 of 347 with the final code. The new expected lines of `test_index.sh` are its output; its last two parts were run as written, and the first fixture twice, the second time from the header cache. The node assertions passed against `completion.js` and the changed `index.js`. A re-export cycle (`ca` and `cb` passing each other on) gave both modules full lists and no passes line. In a private VS Code 1.144, offline, with its own profile and extensions directory, and with the extension made of editor-index's files plus these: on the scope part's files, `c.` offered `base`, `id`, `ident`, `passed` and `r`, and not `hidden`, and `text.` on a `char *` offered `head`; on the export part's files, `lib::` offered `LIB_LIMIT` (`#define LIB_LIMIT 3`), `__listed`, `deep_c`, `deeper_fn`, `kept`, `lib_c`, `own` and `whole_fn`, each with its declaration's line, and not `_helper`; on the earlier fixture with std's strings, `s.` offered `String`'s methods and none of its `_` fields; `n.` on an `int` returned no items of ours and 18 word suggestions. Nothing was installed into the user's VS Code. Code-line counts: `src/` 120 net (116 in `index.cpp`, 4 elsewhere), 200 lines inserted; `completion.js` 108; `index.js` 19 more; `extension.js` 2 more.

[^budget]: The member lines and declared types take 53 code lines and the scope lines 7, as before. The export lines take 60: `exports` (the candidate names, the passes lines and the comparison, 33), `resolved` (20) and the imported-module set and its test in `write_index` and `module` (7). Writing every module's full list without passes lines would save about 12 of them, at the cost of repeating a re-exported module's names once per module that passes it on. Dropping the static mark and the `test` lines would save 5 more, but test files would then miss the statics `m::name` reaches for them.

[^design]: Three designs were weighed. A placeholder at the cursor, which the research prototyped, sends the unsaved buffer to `cove check` and asks for the members of the expression before the mark; it needs buffers on stdin, which editor-index decided against, and a check on each `.`. Recording each member access's receiver type at its site does not help, because the line being typed is always edited, so no site record on it is mapped. Recording each declaration's type and each type's members, and resolving the name in the extension, works from the saved index with no new input and covers the common case: a name declared or used on a saved line, completed on an edited line.

[^decl-types]: Without types on `decl` records, the nearest typed record of a name would be its last use, so a parameter or local declared on a saved line and not used yet would have none, and the search would go on to an earlier function's variable of the same name. `decl_type` is memoized, and before this plan the checker lowered a declaration's type only when it had an initializer, was used, or was a function with a body; now every declaration's type is lowered once. The 347 tests passed with no changed output. Fields go through the same loop, from `check_tag`'s `check_group`, so their `decl` records get types too; the `Field` entries are built separately by `fields_of`. The trait function's detail `int (const Self *)` spells the trait's `Self`, which no editor feature reads.

[^fields-built]: `Checker::fields_of` builds a Cove struct's fields on its first member access or designator, so before this plan a struct whose fields no code had touched kept `FieldsState::NotBuilt` and an empty `fields` vector; that is the moment a user first types `p.`. `check_tag` already built the generic structs' fields for the backend; dropping the `!tag->type_params.empty()` test builds all of them, as `check_group` has just lowered the same member types. An instance's fields are built by `TypeTable::instance_fields` the first time code reads one, or when the backend prints the instance, which `cove check` does after the index; the index builds them for the instances a detail names, which are the instances the program uses, so the backend's output does not change, and `cove check` writes no C.

[^closure]: Listing every tag of the program would include every struct of every C header the program reads, thousands for GTK, most of which no Cove code names. Taking only the types that details name, and the types their members have, keeps the list to what a receiver in the program can have. On the research's 37,000-line fixture this is 121 member lines; the `decl` types and member lines add 103 kB to a 6.68 MB index and about 5 ms to a 300 ms check. Keys are `describe_type`'s spelling, the only type information the index carries in its details; a key per type identity would change editor-index's detail field. The cost is that two types spelled alike share a list.

[^scope]: `impl_in_scope` depends on the module asking (spec 3.5), while the member lines are one list for the program. Two other shapes were weighed. A member list per module would repeat each type's methods once for every module that can name the type. Putting each module's imports in the index and applying spec 3.5 in JavaScript would repeat the rule, re-exports included, outside the compiler. The scope lines are `impl_in_scope`'s own answers, so the extension applies the compiler's rule without knowing it, and the method's file, already in its member line, is the impl's module. They are one line per pair, n squared calls of a function that scans a module's imports: 551 lines and well under a millisecond for the 50 modules of the research's largest fixture. Fields need no filter: Cove has no field privacy, and a value's type is reachable whenever the value is.

[^chain]: Replacing bracketed groups, innermost first, turns `arr[n + f(1)].base.` into `arr`, a subscript mark, `.base` and `.`, so arguments and index expressions of any form are skipped without parsing them; an unclosed `(` before the receiver, as in `f(c.`, stays and is not part of the match. `->` is left out because Cove calls methods only through `.`, and offering methods after `->` would offer calls that are errors. `?.` is followed like `.`, as spec 4.4 gives it the same member lookup.

[^underscore]: std's containers and strings keep private fields with a leading `_` (`String::_len`, `Vec::_data`), read through methods, and the code conventions prefix private fields the same way; C library structs such as glibc's `struct _IO_FILE` have only such members. The spec has no privacy rule, so the filter is the extension's: a struct's own file still sees them, as its impls need them. After `m::` the same holds for Cove names, while C names follow the compiler: a header's `_`-names, such as glibc's `_IO_FILE` or a listed `__foo`, are what `import c` made visible. A Cove name is told from a C one by its declaration's file, a `.cove` file, since a header never is one; this costs one condition and needs nothing more from the index.

[^modules]: `resolved` is the resolver's own rule, called rather than restated: `exported_declarations` first (as `lookup_exported` and `Resolver::c_exports_naming` do), and a C name only when it returns nothing, from `c_exported`, which `read_exports` and the re-export fold in `read_c_headers` fill without unlisted `__` names. Only `lookup_exported`'s static rule is left to the extension, through the static mark and `test` lines, since it depends on the file asking. Writing the whole list for every module was measured first: a module that passes on a module exposing GTK 3 then repeats its 30,681 names. The passes lines make a re-export cost only its differences. Equality is checked on the printed fields, so whatever the first passed module resolves differently from the re-exporting module is written explicitly, and the extension's combination equals the compiler's for every candidate name; a cycle is never inherited along, so the recursion ends. Only modules that some module imports write lines, so an entry file that reads GTK's headers with C's visibility writes none. Each `lib::name` the prototype offered was compiled as `(void)lib::name;` to check it.

[^keywords]: VS Code asks completion providers in groups by how well their selector matches, and its word-based suggestions come from a provider ranked after a language's own, used only when no earlier provider returned an item. The prototype showed it: at `c.`, VS Code listed our four items and no word; at `n.` on an `int` and at a plain word, where the provider returned nothing, it listed 18 words of the document. A provider that returned keywords at every name would therefore replace those words with a fixed list.

[^vector]: `git diff --stat main...feature/vector-types` lists 41 files. Of this plan's it touches `src/parse/ast.h` (`Initializer::spread_type`, `Expr::swizzle` and `temporary_types`, `SWIZZLE_LETTERS`, and a doc comment near line 109, none near `Param` or `Decl`), `src/sema/check.cpp` (a `decl_type(decl)` call for vector typedefs in `check_group`'s loop, beside step 2's line), `src/sema/check_type.cpp` (`decl_type`'s comment and a vector block before its memo store, ending a few lines above `param_type`), and `CLAUDE.md`. A swizzle is a `Member` expression with `Expr::swizzle`, not a field, so the index has no member lines for it; offering swizzles would be JavaScript that reads the lane count from the type's spelling. A vector type's impls have type symbols, which `impl_type_symbol` returns, so their methods get member lines under the vector's spelling with no change here.

## Implementation Notes

- **The addenda against the real editor-index files.** The C++ diff applied to the implemented `index.cpp` as written, except that the real file has no `_members` set to rename, so `_sorted` is new, with its comment and a blank line. The `index.js` and `extension.js` diffs applied unchanged: the real `update` stores an empty index for a target with none, and `parseIndex` of an empty text now also carries the five empty completion properties, which `entryOf` never reaches, as that index holds no file. In `test_vscode.sh` the node block already declares `fs` (the real part 3 drives `registerCheckOnSave`), so the addendum's `const fs = require('fs');` is left out; its assertions are as written and run after the existing ones, while the asynchronous part 3 checks other projects.
- **Budget**, measured against the start point `5a5b4c8` (editor-index implemented), counting non-blank, non-comment lines: `src/` adds 132 code lines and removes 12, **net 120 of 120**; lines inserted in all 205 against 200, three over being `_sorted`'s comment, declaration and blank line above, and two audit round 2's guard below with its comment line. `completion.js` **110 of 108**, the two over being audit round 1's breadth-first search below (108 before it), `index.js` 19 more of 19, `extension.js` 2 more of 2; `package.json` two strings changed, no line added.
- **CLAUDE.md's decision bullet** in *Documentation Impact* says the `src/` size was "60 measured once the scope rule was added", written before decision 6 raised the budget for the export lines; the bullet says "120 measured once the scope and `m::` rules were added", the measured size.
- **Docs build.** As for editor-index, `make docs` would install MkDocs into the worktree over the network; the site was built with the main checkout's venv of the same pinned versions, `mkdocs build --strict`, which passed with the new `#completion` anchor in `editors.md`.
- **Pre-existing build output.** clang-tidy prints `2 warnings generated.` per file, as at the start point: suppressed findings that do not fail the gate.
- **VS Code, in a private Linux VS Code 1.144** (its own `--user-data-dir` and `--extensions-dir` in the session scratchpad, under a private X server in a network namespace with loopback only, workspace trust off), the extension loaded from the branch's `editors/vscode/` as the development path, `cove.path` a wrapper running the branch's release build with `COVE_HOME` the branch's `lib/`, and completion asked through `vscode.executeCompletionItemProvider` at a line inserted unsaved after the first check, as typing it would. Every manual row of *Expected Behaviour* passed. On editor-index's fixture with a `String s` and an `int n` added to `main`: `p.` gave `area` and `sum` (`int sum() const`) and `x` and `y` (`int`); `s.` gave `String`'s twelve methods with their lines (`inline Error append(Str text)`, …) and none of its `_` fields; `geo::` gave `Area` (`trait Area`) and `Point` (`struct Point`); `n.` and a `Point q` declared on the unsaved line before `q.` gave no item of ours and 24 and 25 word suggestions. In `lib/std/string.cove`, reached through the project's index, `self.` inside `String::reserve` gave the methods and the `_` fields, as the file declares them. On `test_index.sh`'s scope part: `c.` gave `base`, `id`, `ident`, `passed` and `r`, not `hidden`; `text.` gave `head` (`char head() const`); `pair.` gave `first` and `second` (`int`) and `left` (`T *left()`). On its export part: `lib::` gave `LIB_LIMIT` (`#define LIB_LIMIT 3`), `__listed`, `deep_c`, `deeper_fn`, `kept`, `lib_c`, `own` and `whole_fn`, each with its declaration's line, and not `_helper` or the static `helper`; `whole::` in `lib.cove` gave `whole_fn`, `deeper_fn` and `deep_c`, not the static `whole_helper`. Not checked: the Remote-WSL window of *Verification*, which needs the user's own VS Code.
- **Audit round 1: what a chain reaches, tested against a real index.** The node part of `test_vscode.sh` fed `membersAt` hand-written indexes only, so nothing checked that the compiler lists what the extension follows; a new part runs `cove check --index` on a small project and asserts `t.view().`, `pt?.view().`, `arr[t.n].`, a `_` field of another file hidden, and promotion at two depths. Written first, it failed at the first two rules below, one after the other.
    - *The member closure follows every step a chain takes.* The rule: every type a completion step can yield (a pointer's pointee, an array's element, a function's result) has member lines. The plan's walk (`level->kind == SemKind::Pointer ? level->base : nullptr`) descended through pointers only, so a call returning a struct, or an array of structs, listed nothing unless another detail named that struct; `t.view().` and `arr[1].` gave nothing. `Indexer::members` now steps through `SemType::base`, which is exactly those three; its only reader is the member loop, the base chain is finite and the key set still stops at a repeated key, so it ends as before. (This note first said that keys of array and function types have no members; audit round 2 found that false, below.)
    - *Promotion one depth at a time.* The rule: among composed structs, the shallowest member of a name wins (spec 5.2, as `lookup_member` searches). The plan's `membersOf` recursed into each composed field depth-first, so a depth-2 member under the first composed field beat a depth-1 member under the second (`o.deep` offered `Base`'s `int` where the compiler types it `long`). It now takes, at each pointer level, the level's members, then all the composed structs of that depth together, then theirs; its readers, `membersAt`'s listing and each chain step, keep "the first member of a name wins". The recursion's `seen` set guarded against two structs spelled alike composing each other (the index merges them); each depth now skips a struct already searched at that pointer level, which keeps that guard, and pointer levels end because each pointee's spelling is shorter.
    - *Where the lines come.* `docs/build.md`, `CLAUDE.md` and `index.h` said the export lines follow each module's records; they are sorted with the member and test lines after all the names (only a `passes` line follows its module's names), as the plan's code writes them. The text now says so, and `Indexer::members`'s comment names the export and test lines it prints too.
- **Audit round 2: impls are looked up only for a type that can have them.** The rule: `impl_type_symbol` is asked only for a struct, built-in or pointer type, the types an impl attaches to (spec 3.8), as the checker's callers ask it (`lookup_type_impls`, `check_expr.cpp`'s `Builtin` test). `type_members` asked it for any type a detail or the walk named; `mangled_type` spells an array, results or unknown type as its default built-in, `int`, so every array (since round 1's start, from a declaration's detail) and, after round 1's walk, a function's results type listed the methods of an `impl int`, which std::test's `Show` impls put in every test build. `type_members` now looks the impl symbol up only for those three kinds, else null; the method loop compares it with `ImplInfo::type`, which collection never leaves null, so a null `own` matches no impl. Written first, the real-index test's new `impl int` part failed at `arr.`, which offered `doubled`, and passes with the guard, as does `t.n.`, which offers it.
