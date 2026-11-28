# Editor Scope Completion — Implementation Plan

## Overview

The VS Code extension gains completion at a name with no `.` or `::` before it: while a name is typed, or on Ctrl+Space, it offers the names the compiler would resolve there. These are the locals and parameters of the blocks around the cursor that are declared above it, `self` and `Self` in an impl's function, the file's own declarations, the names its imports bind, the C names and macros it sees, the module names it can put before `::`, and the keywords. Today the provider returns nothing there, so VS Code shows its word list. Like completion after `.` and `m::`, everything comes from the index that `cove check --index` prints on each save, with no language server and no new option.

The index gains four kinds of line, all written in [src/sema/index.cpp](../src/sema/index.cpp): `block` lines give the extent of each scope a function body opens, `binding` lines the module names a file binds, `import` lines the names its imports bind unqualified, and `keyword` lines the lexer's keywords. Export lines, written today only for modules that another module imports ([src/sema/index.cpp:105-110](../src/sema/index.cpp#L105-L110)), are written for every module, so the file being edited has them too. Two small compiler changes support this: the parser records where a `for` ends ([src/parse/parse_stmt.cpp:322](../src/parse/parse_stmt.cpp#L322)), and the lexer exposes its keyword table ([src/lex/lexer.h:48](../src/lex/lexer.h#L48)). On the extension side, [editors/vscode/index.js](../editors/vscode/index.js) reads the new lines and [editors/vscode/completion.js](../editors/vscode/completion.js) gains `scopeNames`.

**Size budget (hard).** `src/`: at most **40 code lines of net growth** (no blank lines or comments), 37 measured, and at most 90 lines inserted in all, 87 measured, by `git diff main -- src/`. JavaScript: `completion.js` at most 40 code lines of net growth (37 measured), `index.js` at most 14 (12 measured); `extension.js` and `package.json` do not change. Tests and documents are not counted. Every addendum below was built and run in a scratch copy of `main` at `81d99c2`.[^prototype]

---

## Decisions Made by the User

1. Editor features come from `cove check --index`, read by the extension, with no language server (2026-11-26).
2. Completion offers only what the current file can reach, never every symbol of the program (2026-11-26).
3. Cove names starting with `_` show only in the file that declares them; C names, including a `__foo` listed with `import c "h" { __foo };`, show as the compiler resolves them (2026-11-26).
4. Ctrl+Space with no anchor offers meaningful names rather than VS Code's word list (2026-11-28, this request).

Every other choice below is this plan's. The brief's proposals were kept, with three changes: an ambiguous `*` name is not offered, keywords are offered, and the file's visible C names are not written per file but read from the export lines of the modules it imports.

---

## Architecture Decisions

### Scope completion reads the saved index, as `.` and `m::` completion do

The precedent is the editor-completion plan ([plans/implemented/editor-completion.md](implemented/editor-completion.md)): the compiler prints, after a check, what its own lookups decided, and the extension combines those lines. `moduleNames` ([editors/vscode/completion.js:162](../editors/vscode/completion.js#L162)) already builds what `m::` reaches from export and passes lines, and `membersAt` maps an edited buffer's lines with `lineMapping`. This plan adds lines of the same shapes: `import` lines have the eight fields of an export line and are read by the same code, and `binding` and `import` lines go into `Indexer::_sorted` beside the export lines. No resolution rule is repeated in JavaScript: which names a file's imports bind, which are ambiguous, and which C names a module exposes all come from the compiler's own maps.

### What is offered, in which order

`scopeNames` gathers names in this order, and the first of a name wins, which matches how cove resolves a bare name: locals before module-level names, Cove names before C names.[^order]

| Order | Names | Read from |
|---|---|---|
| 1 | locals and parameters in scope, latest first | `decl` records and `block` lines |
| 2 | `self` in a method; `Self` in any function of an impl | the kind of the function's block line |
| 3 | the file's own declarations, statics and `_` names included | the file's export lines whose declaration is in the file |
| 4 | the names its imports bind: listed, renamed with `as`, or by `*` | the file's `import` lines |
| 5 | the C names and macros it sees | the C names of its own export lines, then of the export lines of each module its `binding` lines name |
| 6 | the module names it can put before `::` | its `binding` lines |
| 7 | the keywords, except `self` and `Self` | `keyword` lines |

A C name is an export entry whose declaration file does not end in `.cove`, the test `moduleNames` already uses for its `_` rule. The `_` rule of decision 3 applies to every entry: a Cove name starting with `_` declared in another file is dropped, so `import kit { _kit_private };` binds the name but does not offer it. A local shows its type as the item's detail; any other name shows its declaration's line, as `m::` items do; a module name shows its file.

### Block lines give the scopes of locals

A `block` line has seven fields: `block`, the file, the line and byte column of the scope's start, the line and byte column of its end, and its kind. `Indexer::blocks` writes one for each scope the resolver opens inside a function body (C23 6.2.1):

| Scope | Start | End | Kind |
|---|---|---|---|
| a function definition, holding its parameters and type parameters | its name | its body's `}` | `method` (has `self`), `impl` (another impl function), `function` |
| a compound statement | `{` | `}` | `block` |
| a `for`, holding the declaration of its first clause | `for` | the last token of its body | `block` |

For `main.cove` of editor-index's fixture, whose `main` runs from line 4 to line 9:

```text
block|source/main.cove|4|5|9|1|function
block|source/main.cove|4|12|9|1|block
```

The lines come from each module's arenas, as the rest of the index does: every `Decl` with a body, and every `Stmt` of kind `Compound` or `For`. A `for` has no end place today, so `Parser::parse_for` sets `Stmt::end_loc` to the token before the parser's position once the body is parsed. A body that did not parse, which `cove check` goes on past, has no `}`, so `Indexer::block` writes nothing for a scope whose end has no file.[^blocks]

### The extension's rule for a local

A `decl` record whose kind is a local's (`variable`, `parameter`, `typeParameter`, `type`, `struct`, `enum`, `enumMember`, `function`) is offered when all three hold:

1. Its innermost block, the last block line, sorted by start, whose extent holds the record's place in the saved file, holds the cursor. That test runs in the buffer as it is now: both ends of the block map through `lineMapping` and the cursor lies after the start and at or before the end.
2. The record's own line maps, and its place comes before the cursor.
3. A `parameter` counts only when its innermost block is a function's. This drops the parameters of a function pointer declared in a body, such as `unused` in `void (*handler)(int unused)`.[^nested-params]

A record outside every block (a field, a parameter of a prototype, a trait's function) is never a local. Records are taken latest first, so an inner block's declaration hides an outer one of the same name. In the test's `main.cove`, with a line typed at each place:

| Cursor | Offered locals | Left out, and why |
|---|---|---|
| in the `for` body, after `long total = i;` | `total` (`long`), `i`, `handler`, `n` | the outer `int total` (hidden); `unused` (rule 3); `got` (another function); `sibling` and `later` (later in the text) |
| after the block that declares `sibling` | `total` (`int`), `handler`, `n` | `i` and `sibling`: their blocks do not hold the cursor |
| in `Box::get`, after `int got = self.v;` | `got`, `self`, `Self` | `n`, `total`: another function |
| at file scope | none | |

### Module-level names come from export lines, import lines and binding lines

- **Export lines for every module.** `write_index` no longer limits `Indexer::exports` to imported modules. The only modules that gain lines are those nothing imports, the program's main module and test files. Their export lines give a file's own declarations and the C names its own `import c` headers bring, which `scopeNames` reads from the file's export lines.
- **`import` lines.** `Indexer::bindings` writes one line per entry of `ModuleScope::imported` ([src/sema/symbols.h:102](../src/sema/symbols.h#L102)): `import`, the file, the name as bound, then the symbol's kind, place and static flag, as an export line ends. That map is what resolution reads. It holds listed names under their `as` names and the names `*` binds. `bind_wildcard_names` ([src/sema/collect.cpp:457](../src/sema/collect.cpp#L457)) keeps out a `*` name that another declaration hides, and moves one that two `*` imports give to `ambiguous_imports`, so neither gets a line. Using an ambiguous name is an error, so it is not offered.
- **`binding` lines.** `Indexer::bindings` also writes one line per entry of `ModuleScope::module_bindings`: `binding`, the file, the module name, the module's file. Those modules are the file's direct imports. `read_c_headers` makes a module's visible C names its own exported ones plus each direct import's ([src/sema/c_headers.cpp:1085-1094](../src/sema/c_headers.cpp#L1085-L1094)), so `scopeNames` takes the C names of each bound module's export lines. No file repeats a header's names.[^size]
- **`moduleNames` reads binding lines too.** It finds the module for `m::` in the file's binding lines instead of the `namespace` records of the saved text, which are lost when the import line is edited.[^module-names]

### Keywords are offered, from the lexer's table

`write_index` ends with a `keyword` line per entry of the lexer's `KEYWORDS`, which a new `keywords()` returns ([src/lex/lexer.cpp:18](../src/lex/lexer.cpp#L18)). The extension offers them last, except `self` and `Self`, which follow the block kind. Once the provider returns scope names, VS Code no longer shows its word list, which would otherwise have offered the keywords already written in open files.[^keywords]

### Where scope names are offered

`complete` picks one source by the text before the cursor:

| Text before the cursor | Result |
|---|---|
| `    geo::Po` | `moduleNames`, as today |
| `    p.x`, `    p?.` | `membersAt`, as today |
| `    p->`, `    x = 12`, `    T<int>::` | nothing; VS Code's word suggestions |
| `    to`, `    ` (Ctrl+Space) | `scopeNames` |

The test for nothing is `/(?:->|::|\b\d)\w*$/`, checked only when neither earlier case matched.

### Edited buffers degrade line by line

Records and block lines describe the saved file; `lineMapping` keeps those on lines outside the edited region, as for `.`. So a local declared since the last save is missing, and so are the locals of a block whose first or last line was edited, since rule 1 needs both ends. The line being typed is always edited, which is why rule 1 maps the block to the buffer rather than the cursor to the saved file. Module-level, imported, C and module names do not depend on the file's text: they follow the last save, so an import added since then shows after the next save, and one removed stays until then.

### Tests: the index test and the extension test

`tests/project/test_index.sh` gets the new lines in its exact expected index and a new part with blocks (a braceless `for` among them), binding and import lines (a rename, a `_` name, a `*` name, an ambiguous `*` name), main's export lines and the keywords. `test_vscode.sh` gets a binding line in its hand-written `moduleNames` index, with a second binding that has no record, and a part that runs `cove check --index` on a small project and checks `scopeNames` at four places, as the table above lists. The provider's dispatch is checked by hand in VS Code.

---

## Public API

The index format gains the `block`, `binding`, `import` and `keyword` lines above, and export lines for every module; the command line is unchanged.

`src/lex/lexer.h`:

```cpp
/** Every C23 and Cove keyword, for the editor index's keyword lines. */
std::span<const std::string_view> keywords();
```

`src/parse/ast.h`: `Stmt::end_loc` is now also set for `For`, to its last token.

`editors/vscode/index.js`: `parseIndex` returns its Map with four more properties: `imports`, a Map from a file to its import lines read as export lines are (`{ name, kind, file, line, isStatic }`); `bindings`, from a file to `{ name, file }` per module name; `blocks`, from a file to its blocks sorted by start, `{ line, start, endLine, end, kind }` with lines and UTF-16 columns from 0; `keywords`, an array.

`editors/vscode/completion.js`:

```js
function scopeNames(found, file, position) {} // Map name -> { name, kind, file, type? } | export entry
// module.exports = { registerCompletion, membersAt, moduleNames, scopeNames };
```

`found` is `entryOf(document)`'s `{ index, entry, mapping }`, and `position` is `{ line, character }` in the buffer as it is now.

---

## Ordered Implementation Steps

To run one project test, copy the fixture and run the script there, as `tests/run.sh` does: `rm -rf /tmp/t && cp -r tests/project/fixture /tmp/t && (cd /tmp/t && COVE=$PWD/build/debug_checked/cove bash -e $PWD/tests/project/test_index.sh)`, with `$PWD` the repository root, expanded before the `cd`.

1. **Test first.** Apply [Addendum: tests/project/test_index.sh](#addendum-testsprojecttest_indexsh). Run it. Check: it fails at its first `prints`, which now expects the block, binding, export and import lines.

2. **The end of a `for`.** In [src/parse/parse_stmt.cpp:322](../src/parse/parse_stmt.cpp#L322), after `stmt->body = parse_statement();` in `Parser::parse_for`, add `stmt->end_loc = _tokens[_pos - 1].loc;`. In [src/parse/ast.h:675](../src/parse/ast.h#L675), make the comment read ``* `end_loc` is the `}` of Compound, the `while` of DoWhile and the last token of For.`` The backend reads `end_loc` only for compound statements and do-while loops ([src/backend/c_statements.cpp:180](../src/backend/c_statements.cpp#L180), [:257](../src/backend/c_statements.cpp#L257)), so the generated C does not change. Check: `make` passes; `grep -n 'end_loc' src/backend/*.cpp` shows only those two lines.

3. **The keyword table.** In `src/lex/lexer.h`, add `#include <span>` and declare `keywords()` after `is_keyword`; in `src/lex/lexer.cpp`, define it after `is_keyword`, returning `KEYWORDS`. The table stays where it is, since `tools/vscode/gen_grammar.py` reads it from `lexer.cpp`. Check: `make` passes.

4. **The index lines.** Apply the `index.cpp` and `index.h` hunks of [Addendum: src changes](#addendum-src-changes). Check: `make` passes the clang-tidy gate; the test of step 1 passes.

5. **The extension.** Apply the hunks of [Addendum: editors/vscode changes](#addendum-editorsvscode-changes). Check: `node --check` passes on both files.

6. **Extension test.** Apply [Addendum: tests/project/test_vscode.sh](#addendum-testsprojecttest_vscodesh). Check: the script passes with node installed (run as above), and fails with step 5's `scopeNames` rule 3 removed.

7. **Documentation.** Apply [Addendum: docs changes](#addendum-docs-changes) and the CLAUDE.md edits in `## Documentation Impact`. Check: `make docs` builds with `--strict`.

8. **Full suite and budget.** `make test` passes. Count the non-blank, non-comment lines that `git diff main -- src/` adds and removes, and the same for each JavaScript file; each is within `## Overview`'s limits.

9. **VS Code by hand.** Run the manual rows of `## Expected Behaviour` and write which passed in the implementation notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/index.h` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

"Tested" means `tests/project/test_index.sh`, "node" the node part of `test_vscode.sh`.

| Case | Result | Test |
|---|---|---|
| `cove check --index` on editor-index's fixture, keyword lines left out | the 46 lines of today plus 2 block lines for `main.cove` after its names and 4 for `geo.cove` after its names (two `method`, two `block`), then, sorted among the export lines, `binding\|source/main.cove\|geo\|source/geo.cove`, main's export lines for `LIMIT`, `main` and `twice`, and `import\|source/main.cove\|Point\|struct\|source/geo.cove\|2\|8\|0`; 57 lines | tested |
| the same from the header cache | the same 57 lines | tested |
| the keyword lines | after the scope lines, one per entry of `KEYWORDS`, `keyword\|return`, `keyword\|int128_t` and `keyword\|self` among them | tested |
| a method, a function, its body, a braced and a braceless `for` | `method` and `function` blocks from the name to the `}`, `block` blocks, the braceless `for` ending at its `;` | tested |
| `import kit { Item, other_fn as renamed, _kit_private };`, `import wa { * };`, `import wb { * };`, both declaring `dup` | import lines for `Item`, `renamed`, `_kit_private`, `wa_only`; none for `other_fn` or `dup`; binding lines for `kit`, `wa`, `wb` | tested |
| main, which nothing imports, with `import c "main.h"` and `static int counter;` | export lines for `MAIN_LIMIT` (macro) and `counter` (static, `1`) | tested |
| the lib fixture of editor-completion's test | its export lines unchanged, and now also `export\|source/main.cove\|main\|…` | tested |
| scope names in the `for` body, after the sibling block, in a method, at file scope | as the table in "The extension's rule for a local", plus `Box`, `Item`, `MAIN_LIMIT`, `counter`, `kit`, `kit_c`, `main`, `renamed`, `sum`, `wa`, `wa_only`, `wb` at each place; never `_kit_private`, `dup`, `other_fn`, `unused`, `sibling` or `later` | node |
| the type of `total` | `long` in the `for` body, `int` after the sibling block | node |
| keywords | `return` offered; `self` not at file scope | node |
| `lib::` with only a binding line naming `lib` as `aliased` | `aliased::` reaches what `lib::` does | node |
| typing `to` on a new line in a function body | its locals, the file's names, imported and C names, module names, keywords; each local with its type | manual |
| Ctrl+Space on an empty line inside an impl's method | `self` and `Self` among the names | manual |
| `p->` and `x = 12` | VS Code's word suggestions only | manual |
| `p.` and `geo::` | the members and `m::` names, as before | manual |
| a local declared on the unsaved line, then Ctrl+Space on the next | not offered until the file is saved | manual |
| Ctrl+Space in a test file that imports `std::test` | `test` among the module names | manual |

---

## Verification

- `make` passes the clang-tidy gate; `make test` passes, `project/test_index` and `project/test_vscode` among them, with node installed.
- The `src/` and JavaScript counts are within `## Overview`'s limits.
- `make docs` builds with `--strict`.
- In VS Code, on the user's setup (a window connected to WSL, a release `cove` in `cove.path`, the extension installed from `make vscode`): open a copy of `tests/project/fixture` holding the files of `test_vscode.sh`'s scope part, save once, then try each `manual` row of `## Expected Behaviour` (Ctrl+Space reopens the list). Then open `tests/std` and try Ctrl+Space in a test file.

---

## Documentation Impact

- **`docs/build.md`**, section "The editor index": the edits in [Addendum: docs changes](#addendum-docs-changes).
- **`docs/editors.md`**, section "Completion": two paragraphs, in the same addendum.
- **`CLAUDE.md`:**
    1. Architecture item 7 (Driver): replace "Each module that another imports has `export` lines" with "Each module has `export` lines", and "to which a `passes` line after its records points" with "to which a `passes` line after its records and blocks points". After "with `none` for a name it does not reach." insert: "A file's `block` lines follow its names (`Indexer::blocks`): one per function definition, from its name to its body's `}` (kind `method`, `impl` or `function`), and per compound statement and `for`, whose `Stmt::end_loc` the parser sets to the last token of its body; `binding` lines (the file's `ModuleScope::module_bindings`) and `import` lines (its `ModuleScope::imported`, `Indexer::bindings`) are sorted with the export lines, and `keyword` lines, the lexer's `keywords()`, come last."
    2. Architecture item 9 (Editor support): replace "`moduleNames` combines" with "`moduleNames` finds the module a name binds in the `binding` lines and combines", and append: "`scopeNames` offers the names in scope at any other position (none after `->` or in a number): the `decl` records of `LOCAL_KINDS` whose innermost `block` line holds the cursor in the edited buffer and that come before it, latest first, a `parameter` only in a function's block, `self` and `Self` by that block's kind; then the document's export lines that it declares or that are C names, its `import` lines, the C names of the export lines of each module its `binding` lines name, its module names and the keywords, the first of a name winning and Cove `_` names only in their own file."
    3. Known gaps: in "Editor completion: …", replace "no swizzles, keywords or `T::` static functions." with "no swizzles or `T::` static functions." Append: "Scope completion: locals come from the saved records and block lines, so a local declared since the save, and the locals of a block whose first or last line changed, are missing, while module-level, imported and C names follow the last save; a C name that a directly imported module also declares in Cove, or reaches through a re-export, is missing, as its export line names the Cove declaration; the type parameters of a generic struct or impl are not offered inside it, and the parameters of a function pointer in a function's own parameter list are offered in its body; a body with a syntax error has no block lines, so its locals are missing; keywords are offered at any position, and the contextual `export` is not among them."
    4. Decisions already made: in the "Editor completion" bullet, replace "; no keyword completion, which would hide VS Code's word suggestions." with "; no keyword completion after `.` and `::`." After that bullet add: "- Editor scope completion (user decision, 2026-11-28): Ctrl+Space with no anchor offers the names in scope instead of VS Code's word list, through the same command line and extension, only what the file can reach, with editor completion's `_` rule. Plan choices, not the user's: locals from `block` lines (function definitions, compound statements, `for`s) and the `decl` records whose innermost block holds the cursor; a file's own declarations and C names from its export lines, now written for every module; `import` lines for the names its imports bind and `binding` lines for its module names, the C names of imported modules read from their export lines so that no file repeats a header's names; ambiguous `*` names not offered; keywords from the lexer's table, offered at any position, `self` and `Self` only in impl functions; `moduleNames` reading the binding lines."
- **No spec, rationale, from-c, README, tour or std change:** completion adds no language rule.

---

## Potential Challenges

- **An older `cove`.** `moduleNames` now needs binding lines, so an extension paired with a `cove` from before this plan offers nothing after `m::`; `docs/editors.md` already says to install both from one checkout.
- **Index size.** On `tests/std`'s test build the index grows from 2.03 to 2.16 MB (11,727 to 12,921 lines: 778 block, 125 binding, 69 import, 68 keyword and 154 more export lines), and the check takes the same 0.12 s. An entry module that imports a large header itself with C's visibility now writes its export lines once, as a library module already does.[^size]
- **Many items while typing.** In a std test file the provider returns up to about 650 names, mostly glibc's, each time VS Code asks at the start of a word; `scopeNames` took at most 3 ms on each file of `tests/std` and `parseIndex` 43 ms for that index. Details stay eager.[^details]
- **Stray statements of a broken body.** The arenas keep the `Stmt` nodes a failed body allocated before its error; their `end_loc` has no file, which `Indexer::block` skips.

---

## Critical Files

- [plans/implemented/editor-completion.md](implemented/editor-completion.md): the precedent, with its export and passes lines, `moduleNames` and its tests.
- [src/sema/index.cpp](../src/sema/index.cpp): `Indexer::module` (line 93), `exports` (120), `resolved` (165), `imports` (190), `write_index` (480).
- [editors/vscode/completion.js](../editors/vscode/completion.js): `complete` (43), `moduleNames` (162), `exportsOf`, `item`; [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex` (214), `lineMapping`, `entryOf`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): the scopes the block lines follow, `resolve_function_body` (143), `resolve_params` (184), `resolve_stmt` (947); bare-name order in `resolve_value_name` (543).
- [src/sema/collect.cpp:457](../src/sema/collect.cpp#L457): `bind_wildcard_names`; [src/sema/symbols.h:95-115](../src/sema/symbols.h#L95-L115): `ModuleScope`; [src/sema/c_headers.cpp:1085-1094](../src/sema/c_headers.cpp#L1085-L1094): `c_visible`.
- [tests/project/test_index.sh](../tests/project/test_index.sh) and [tests/project/test_vscode.sh](../tests/project/test_vscode.sh).

---

## Non-Goals

- **`T::` and `Self::` static functions, swizzles, signature help, a language server:** out of scope as asked.
- **Unsaved text or a check per keystroke:** the index reads saved files only, as before.
- **Keywords by context** (`return` only in a body, `impl` only at file scope): every keyword is offered everywhere.
- **Type parameters of a generic struct or impl inside it:** their `decl` records lie outside every block line; adding impl and struct scopes would need extents the AST does not keep for impls.
- **Lazy item details (`resolveCompletionItem`):** not needed at the measured cost.[^details]

---

## Addendum: src changes

A unified diff against `main` at `81d99c2`. The `index.h` hunk only rewrites the comment of `write_index`.

```diff
diff --git a/src/lex/lexer.cpp b/src/lex/lexer.cpp
index e75f8cf..822cd01 100644
--- a/src/lex/lexer.cpp
+++ b/src/lex/lexer.cpp
@@ -57,6 +57,10 @@ bool is_keyword(std::string_view word) {
     return contains(KEYWORDS, word);
 }
 
+std::span<const std::string_view> keywords() {
+    return KEYWORDS;
+}
+
 Lexer::Lexer(const SourceFile &file, uint32_t start_offset) : _file(file), _text(file.text) {
     advance(start_offset);
 
diff --git a/src/lex/lexer.h b/src/lex/lexer.h
index e7d9fe1..5e953b7 100644
--- a/src/lex/lexer.h
+++ b/src/lex/lexer.h
@@ -7,6 +7,7 @@
 #include <algorithm>
 #include <array>
 #include <cstdint>
+#include <span>
 #include <string_view>
 #include <vector>
 
@@ -47,6 +48,9 @@ bool contains(const std::array<std::string_view, N> &list, std::string_view word
 /** True if `word` is a C23 or Cove keyword. */
 bool is_keyword(std::string_view word);
 
+/** Every C23 and Cove keyword, for the editor index's keyword lines. */
+std::span<const std::string_view> keywords();
+
 /**
  * Converts source text to tokens on demand.
  *
diff --git a/src/parse/ast.h b/src/parse/ast.h
index bb596c0..05c958f 100644
--- a/src/parse/ast.h
+++ b/src/parse/ast.h
@@ -672,7 +672,7 @@ enum class StmtKind : uint8_t {
  * the call of Destructure.
  * `body` is the then-branch, loop body or labeled statement; labeled statements may have no body when the label
  * ends a block (C23).
- * `end_loc` is the `}` of Compound and the `while` of DoWhile.
+ * `end_loc` is the `}` of Compound, the `while` of DoWhile and the last token of For.
  */
 struct Stmt {
     StmtKind kind = StmtKind::Null;
diff --git a/src/parse/parse_stmt.cpp b/src/parse/parse_stmt.cpp
index dcb9880..aa6c793 100644
--- a/src/parse/parse_stmt.cpp
+++ b/src/parse/parse_stmt.cpp
@@ -320,6 +320,7 @@ Stmt *Parser::parse_for() {
 
     expect(")", "to close the for clauses");
     stmt->body = parse_statement();
+    stmt->end_loc = _tokens[_pos - 1].loc;
     pop_scope();
 
     return stmt;
diff --git a/src/sema/index.cpp b/src/sema/index.cpp
index adf16da..4a53f3b 100644
--- a/src/sema/index.cpp
+++ b/src/sema/index.cpp
@@ -9,6 +9,7 @@
 #include <set>
 #include <sstream>
 
+#include "lex/lexer.h"
 #include "sema/impls.h"
 #include "sema/lookup.h"
 
@@ -57,6 +58,11 @@ std::string target_of(const Loc &loc) {
     return loc.file == nullptr ? target_of("", 0, 0) : target_of(loc.file->path, loc.line, loc.col);
 }
 
+/** How an export or import line ends for a symbol: its kind, where it is declared, and 1 if static, else 0. */
+std::string declared(const Symbol &sym) {
+    return std::string(symbol_kind(sym)) + '\t' + target_of(declared_at(sym)) + '\t' + (sym.is_static ? "1" : "0");
+}
+
 class Indexer {
 public:
     explicit Indexer(std::ostream &out) : _out(out) {}
@@ -89,8 +95,11 @@ public:
         }
     }
 
-    /** Write the records of `module`'s file, in the order of their places, and, if `imported`, what `m::` reaches. */
-    void module(const Module &module, bool imported) {
+    /**
+     * Write the records of `module`'s file, in the order of their places, and its block lines; keep the names it binds
+     * and what `m::` reaches through it, which also gives completion the file's own names and C names.
+     */
+    void module(const Module &module) {
         _module = &module;
         imports();
         declarations();
@@ -101,21 +110,23 @@ public:
         }
 
         _lines.clear();
+        blocks();
+        bindings();
+        exports(module);
 
-        // Only an imported module can be `m`; a test file reaches the statics of the modules it names (spec 7.9).
-        if (imported) {
-            exports(module);
-        } else if (module.is_test_file) {
+        // A test file reaches the statics of the modules it names (spec 7.9).
+        if (module.is_test_file) {
             _sorted.insert("test\t" + module.file->path + '\n');
         }
     }
 
 private:
     /**
-     * Keep the `export` lines of `module`, which an importer names as `m` (spec 2.5): for each name `m::name` reaches,
-     * how it resolves, where that differs from what the first module `module` passes on whole resolves it to, and a
-     * `passes` line for each such module, written now so that its order is the imports' order. A module that passes on
-     * `module` in turn, a cycle, is not inherited from.
+     * Keep the `export` lines of `module`, which an importer names as `m`, and whose names declared in `module`'s file
+     * and C names are among those the file sees unqualified (spec 2.5): for each name `m::name` reaches, how it
+     * resolves, where that differs from what the first module `module` passes on whole resolves it to, and a `passes`
+     * line for each such module, written now so that its order is the imports' order. A module that passes on `module`
+     * in turn, a cycle, is not inherited from.
      */
     void exports(const Module &module) {
         std::set<std::string> names;
@@ -166,8 +177,7 @@ private:
         std::vector<Symbol *> found = exported_declarations(module, name);
 
         if (found.size() == 1) {
-            return std::string(symbol_kind(*found[0])) + '\t' + target_of(declared_at(*found[0])) + '\t' +
-                   (found[0]->is_static ? "1" : "0");
+            return declared(*found[0]);
         }
 
         const CDeclarations &c = module.c_exported;
@@ -186,6 +196,51 @@ private:
                target_of(c_name.file, c_name.line, c_name.col) + "\t0";
     }
 
+    /**
+     * Keep a `binding` line for each module name the file binds, which it can put before `::`, and an `import` line for
+     * each name its imports bind unqualified, listed or by `*` (spec 2.5); an ambiguous `*` name binds none.
+     */
+    void bindings() {
+        const std::string &file = _module->file->path;
+
+        for (const auto &[name, target] : _module->scope.module_bindings) {
+            _sorted.insert("binding\t" + file + '\t' + name + '\t' + target->file->path + '\n');
+        }
+
+        for (const auto &[name, sym] : _module->scope.imported) {
+            _sorted.insert("import\t" + file + '\t' + name + '\t' + declared(*sym) + '\n');
+        }
+    }
+
+    /**
+     * Write a `block` line for each scope a body opens (C23 6.2.1): a function definition's, from its name to its `}`,
+     * which holds its parameters and type parameters, then each compound statement's and each `for`'s. A body that did
+     * not parse, which `cove check` goes on past, has no `}` and so no line.
+     */
+    void blocks() {
+        for (const Decl &decl : _module->ast.all<Decl>()) {
+            bool in_impl = decl.sym != nullptr && decl.sym->impl != nullptr;
+
+            if (decl.body != nullptr) {
+                block(decl.name.loc, decl.body->end_loc, decl.has_self ? "method" : in_impl ? "impl" : "function");
+            }
+        }
+
+        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
+            if (stmt.kind == StmtKind::Compound || stmt.kind == StmtKind::For) {
+                block(stmt.loc, stmt.end_loc, "block");
+            }
+        }
+    }
+
+    /** Write a block line: its start and end, the `}` or the last token of a `for`, and its kind. */
+    void block(const Loc &from, const Loc &to, const char *kind) {
+        if (to.file != nullptr) {
+            _out << "block\t" << _module->file->path << '\t' << from.line << '\t' << from.col << '\t' << to.line << '\t'
+                 << to.col << '\t' << kind << '\n';
+        }
+    }
+
     /** Each imported module's name, to the module's file, and each listed name, to what it names. */
     void imports() {
         for (const Import &import : _module->imports.imports) {
@@ -479,14 +534,9 @@ private:
 
 void write_index(Program &program, std::ostream &out) {
     Indexer indexer(out);
-    std::set<const Module *> imported;
 
     for (const auto &module : program.modules) {
-        std::ranges::for_each(module->imports.imports, [&](const Import &import) { imported.insert(import.target); });
-    }
-
-    for (const auto &module : program.modules) {
-        indexer.module(*module, imported.contains(module.get()));
+        indexer.module(*module);
     }
 
     indexer.members(program);
@@ -499,6 +549,10 @@ void write_index(Program &program, std::ostream &out) {
             }
         }
     }
+
+    for (std::string_view word : keywords()) {
+        out << "keyword\t" << word << '\n';
+    }
 }
 
 } // namespace cove
diff --git a/src/sema/index.h b/src/sema/index.h
index bbdbbb9..c8be460 100644
--- a/src/sema/index.h
+++ b/src/sema/index.h
@@ -12,10 +12,11 @@ namespace cove {
 
 /**
  * Write the editor index of `cove check --index` (docs/build.md, The editor index): one tab-separated line per name in
- * each module's file, in the order of the modules and of the names in each file; then, sorted, a line per member of
- * each type those lines name and the lines of what `m::name` reaches through each imported module (spec 2.5); last a
- * line per pair of modules where the first can call the second's impls (spec 3.5). The program is not const because
- * an instance's fields are built on first use.
+ * each module's file, in the order of the modules and of the names in each file, then the file's blocks; then, sorted,
+ * a line per member of each type those lines name, the lines of what `m::name` reaches through each module and of the
+ * module names and names each file's imports bind (spec 2.5); then a line per pair of modules where the first can call
+ * the second's impls (spec 3.5); last a line per keyword. The program is not const because an instance's fields are
+ * built on first use.
  */
 void write_index(Program &program, std::ostream &out);
 
```

---

## Addendum: editors/vscode changes

A unified diff against `main` at `81d99c2`. `scopeNames` follows the rules of "The extension's rule for a local" and the order table; `before` compares two `{ line, character }` places.

```diff
diff --git a/editors/vscode/completion.js b/editors/vscode/completion.js
index 6fc5d03..6e93681 100644
--- a/editors/vscode/completion.js
+++ b/editors/vscode/completion.js
@@ -2,11 +2,12 @@
 // See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
 // SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 
-// Completion after `.` and `m::`, from the index of the last check (docs/build.md, The editor index): the fields and
-// methods of the type before the `.`, which the index lists under that type's spelling, and the declarations of a
-// module. The line being typed has no records, so the type comes from records of the same name on unchanged lines.
-// Only what the file can reach is offered: methods of impls in its scope (spec 3.5), as the index's scope lines say,
-// and after `m::` what `m::name` reaches (spec 2.5), as the index's export lines say.
+// Completion from the index of the last check (docs/build.md, The editor index): after `.` the fields and methods of
+// the type before it, which the index lists under that type's spelling; after `m::` the declarations of a module; and
+// elsewhere the names in scope. The line being typed has no records, so a type comes from records of the same name on
+// unchanged lines. Only what the file can reach is offered: methods of impls in its scope (spec 3.5), as the index's
+// scope lines say, after `m::` what `m::name` reaches (spec 2.5), as its export lines say, and elsewhere the locals of
+// the blocks that hold the cursor and the names the file sees, as its block, export, import and binding lines say.
 'use strict';
 
 const vscode = require('vscode');
@@ -16,7 +17,11 @@ const { entryOf, declarationOf } = require('./index');
 /** VS Code's item kind for each kind a member or a module's declaration has. */
 const ITEM_KINDS = { property: 'Field', composed: 'Field', method: 'Method', struct: 'Struct', enum: 'Enum',
     type: 'Class', interface: 'Interface', function: 'Function', variable: 'Variable', enumMember: 'EnumMember',
-    macro: 'Constant' };
+    macro: 'Constant', parameter: 'Variable', typeParameter: 'TypeParameter', namespace: 'Module', keyword: 'Keyword' };
+
+/** The kinds of `decl` record a block can declare: a body's declarations and a function's parameters. */
+const LOCAL_KINDS = new Set(['variable', 'parameter', 'typeParameter', 'type', 'struct', 'enum', 'enumMember',
+    'function']);
 
 /** The kinds of record whose detail is the type of a value that a receiver can start with. */
 const VALUE_KINDS = new Set(['variable', 'parameter', 'function', 'macro']);
@@ -39,14 +44,19 @@ function registerCompletion(context) {
     context.subscriptions.push(vscode.languages.registerCompletionItemProvider(selector, provider, '.', ':'));
 }
 
-/** The items at a position: what `m::` reaches after it, the receiver's members after `.`; else none. */
+/**
+ * The items at a position: what `m::` reaches after it, the receiver's members after `.`, none after `->`, another
+ * `::` or in a number, else the names in scope.
+ */
 function complete(document, position) {
     const found = entryOf(document);
     const before = document.lineAt(position.line).text.slice(0, position.character);
     const module = before.match(/\b([A-Za-z_]\w*)::\w*$/);
     const file = document.uri.fsPath;
     const members = () => membersAt(found, file, position.line, before);
-    const names = !found ? null : module ? moduleNames(found, file, module[1]) : members();
+    const scope = () => (/(?:->|::|\b\d)\w*$/.test(before) ? null : scopeNames(found, file, position));
+    const names = !found ? null : module ? moduleNames(found, file, module[1]) : /\.\w*$/.test(before) ? members() :
+        scope();
     const texts = new Map();
     const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
     const linesOf = path => found.index.get(path)?.lines ?? read(path);
@@ -160,16 +170,65 @@ function returnType(type) {
  * @param file - the document's file.
  */
 function moduleNames(found, file, name) {
-    const binding = found.entry.records.find(r => r.kind === 'namespace' && r.target &&
-        found.entry.lines[r.line].slice(r.start, r.end) === name);
-    const reached = binding ? [...exportsOf(found.index, binding.target.file, new Map()).values()] : [];
-
-    const isPrivate = e => e.name.startsWith('_') && e.file !== file && e.file.endsWith('.cove');
-    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(e);
+    const binding = (found.index.bindings.get(file) ?? []).find(b => b.name === name);
+    const reached = binding ? [...exportsOf(found.index, binding.file, new Map()).values()] : [];
+    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(e, file);
 
     return new Map(reached.filter(shown).map(e => [e.name, e]));
 }
 
+/** Whether a Cove name starting with `_`, private by convention, is declared in a file other than `file`. */
+function isPrivate(entry, file) {
+    return entry.name.startsWith('_') && entry.file !== file && entry.file.endsWith('.cove');
+}
+
+/**
+ * The names the document can use at `position`, by name, the first of a name winning (spec 2.5): the locals of the
+ * blocks that hold the cursor, declared before it, innermost and latest first, with `self` and `Self` in an impl's
+ * function; the file's own declarations, the names its imports bind, the C names it sees (spec 2.2), from its own
+ * export lines and those of the modules it imports; its module names; the keywords. Cove names starting with `_` count
+ * only in their own file.
+ *
+ * @param position - the cursor, in the document as it is now; the index's places are mapped to it by `found.mapping`.
+ */
+function scopeNames(found, file, position) {
+    const { index, entry, mapping } = found;
+    const blocks = index.blocks.get(file) ?? [];
+    const saved = (line, character) => ({ line, character });
+    const now = (line, character) => ({ line: mapping.toCurrent(line), character });
+    const holdsCursor = b => now(b.line).line >= 0 && now(b.endLine).line >= 0 &&
+        before(now(b.line, b.start), position) && !before(now(b.endLine, b.end), position);
+    const innermost = r => blocks.filter(b => before(saved(b.line, b.start), saved(r.line, r.start)) &&
+        !before(saved(b.endLine, b.end), saved(r.line, r.start))).at(-1);
+    const visible = (r, b = innermost(r)) => r.role === 'decl' && LOCAL_KINDS.has(r.kind) && b && holdsCursor(b) &&
+        (r.kind !== 'parameter' || b.kind !== 'block') && now(r.line).line >= 0 &&
+        before(now(r.line, r.start), position);
+    const result = new Map();
+    const add = e => !result.has(e.name) && !isPrivate(e, file) && result.set(e.name, e);
+
+    entry.records.filter(r => visible(r)).sort((a, b) => b.line - a.line || b.start - a.start).forEach(r =>
+        add({ name: entry.lines[r.line].slice(r.start, r.end), kind: r.kind, file: '', type: r.detail }));
+    const fn = blocks.find(b => b.kind !== 'block' && holdsCursor(b))?.kind;
+    [fn === 'method' && 'self', (fn === 'method' || fn === 'impl') && 'Self'].filter(Boolean)
+        .forEach(name => add({ name, kind: name === 'self' ? 'parameter' : 'struct', file: '' }));
+
+    const done = new Map();
+    const isC = e => !e.file.endsWith('.cove');
+    const bound = index.bindings.get(file) ?? [];
+    [...exportsOf(index, file, done).values()].filter(e => e.file === file || isC(e)).forEach(add);
+    (index.imports.get(file) ?? []).forEach(add);
+    bound.forEach(b => [...exportsOf(index, b.file, done).values()].filter(isC).forEach(add));
+    bound.forEach(b => add({ name: b.name, kind: 'namespace', file: '', type: b.file }));
+    index.keywords.filter(k => k !== 'self' && k !== 'Self').forEach(name => add({ name, kind: 'keyword', file: '' }));
+
+    return result;
+}
+
+/** Whether place `a`, `{ line, character }`, comes before place `b`. */
+function before(a, b) {
+    return a.line < b.line || (a.line === b.line && a.character < b.character);
+}
+
 /** A module's names, by name: its export lines, then those it inherits; `none` lines block a name, then go. */
 function exportsOf(index, module, done) {
     if (!done.has(module)) {
@@ -196,4 +255,4 @@ function item(member, linesOf) {
     return result;
 }
 
-module.exports = { registerCompletion, membersAt, moduleNames };
+module.exports = { registerCompletion, membersAt, moduleNames, scopeNames };
diff --git a/editors/vscode/index.js b/editors/vscode/index.js
index a57ec63..bb05adb 100644
--- a/editors/vscode/index.js
+++ b/editors/vscode/index.js
@@ -31,9 +31,15 @@ const MEMBER_FIELDS = 8;
 /** The fields of a scope or passes line: the line's kind and two modules' files. */
 const SCOPE_FIELDS = 3;
 
-/** The fields of a test line: `test` and a test file's path. */
+/** The fields of a test or keyword line: `test` and a test file's path, or `keyword` and a keyword. */
 const TEST_FIELDS = 2;
 
+/** The fields of a block line: `block`, the file, the line and column of its start and of its end, and its kind. */
+const BLOCK_FIELDS = 7;
+
+/** The fields of a binding line: `binding`, the file, a module name it binds and that module's file. */
+const BINDING_FIELDS = 4;
+
 /** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
 const indexes = new Map();
 
@@ -209,7 +215,9 @@ function semanticTokens(document, legend) {
  * each type to its members, `{ name, kind, file, line, type }`; `scopes`, from each module's file to the files of the
  * modules whose impls it can call; `exports`, from a module's file to its export lines, `{ name, kind, file, line,
  * isStatic }`; `passes`, from a module's file to the files of the modules whose exports it inherits; `tests`, the Set
- * of test files.
+ * of test files; `imports`, from a file to the names its imports bind, read as export lines are; `bindings`, from a
+ * file to its module names, `{ name, file }`; `blocks`, from a file to its blocks, sorted by their start, `{ line,
+ * start, endLine, end, kind }` in UTF-16 units from 0; `keywords`, the keywords.
  */
 function parseIndex(cwd, text) {
     const texts = new Map();
@@ -220,6 +228,7 @@ function parseIndex(cwd, text) {
         .length;
     const files = new Map();
     const [members, scopes, exports, passes, tests] = [new Map(), new Map(), new Map(), new Map(), new Set()];
+    const [imports, bindings, blocks, keywords] = [new Map(), new Map(), new Map(), []];
     const add = (map, key, value) => (map.get(key) ?? map.set(key, []).get(key)).push(value);
 
     for (const f of text.split('\n').map(row => row.split('\t'))) {
@@ -227,12 +236,20 @@ function parseIndex(cwd, text) {
 
         if (f.length === MEMBER_FIELDS && f[0] === 'member') {
             add(members, f[1], { ...declared(), type: f[7] });
-        } else if (f.length === MEMBER_FIELDS && f[0] === 'export') {
-            add(exports, fileOf(f[1]), { ...declared(), isStatic: f[7] === '1' });
+        } else if (f.length === MEMBER_FIELDS && (f[0] === 'export' || f[0] === 'import')) {
+            add(f[0] === 'export' ? exports : imports, fileOf(f[1]), { ...declared(), isStatic: f[7] === '1' });
         } else if (f.length === SCOPE_FIELDS && (f[0] === 'scope' || f[0] === 'passes')) {
             add(f[0] === 'scope' ? scopes : passes, fileOf(f[1]), fileOf(f[2]));
         } else if (f.length === TEST_FIELDS && f[0] === 'test') {
             tests.add(fileOf(f[1]));
+        } else if (f.length === TEST_FIELDS && f[0] === 'keyword') {
+            keywords.push(f[1]);
+        } else if (f.length === BINDING_FIELDS && f[0] === 'binding') {
+            add(bindings, fileOf(f[1]), { name: f[2], file: fileOf(f[3]) });
+        } else if (f.length === BLOCK_FIELDS && f[0] === 'block') {
+            const [file, line, endLine] = [fileOf(f[1]), f[2] - 1, f[4] - 1];
+            add(blocks, file, { line, start: columnOf(file, line, f[3] - 1), endLine,
+                end: columnOf(file, endLine, f[5] - 1), kind: f[6] });
         }
 
         if (f.length !== FIELDS) {
@@ -255,7 +272,8 @@ function parseIndex(cwd, text) {
             end: columnOf(file, line, column + length), kind: f[5], target: target || null, detail: f[9] });
     }
 
-    Object.assign(files, { members, scopes, exports, passes, tests });
+    blocks.forEach(list => list.sort((a, b) => a.line - b.line || a.start - b.start));
+    Object.assign(files, { members, scopes, exports, passes, tests, imports, bindings, blocks, keywords });
 
     return files;
 }
```

---

## Addendum: tests/project/test_index.sh

The `index` helper drops the keyword lines, which the last part checks on their own, so the exact expectations do not list 68 keywords. The last assertion of the export part changes: main now has export lines.

```diff
diff --git a/tests/project/test_index.sh b/tests/project/test_index.sh
index b6535d8..1a26104 100644
--- a/tests/project/test_index.sh
+++ b/tests/project/test_index.sh
@@ -6,12 +6,14 @@ source "$(dirname "$0")/lib.sh"
 
 # cove check --index (docs/build.md, The editor index): a line per name, with what it is and where it is declared; the
 # type of each declaration, the members of each type the lines name, whose impls each module can call, and what m::name
-# reaches through each imported module; the same lines when the C names come from the header cache; an index after a type error or a broken body, none after an
-# error that stops name resolution; the test build's files with --tests.
+# reaches through each module; each file's blocks, module names and imported names, and the keywords; the same lines
+# when the C names come from the header cache; an index after a type error or a broken body, none after an error that
+# stops name resolution; the test build's files with --tests.
 
-# index ARGS...: cove check --index ARGS, with `|` for each tab, as the expected lines below are written.
+# index ARGS...: cove check --index ARGS, with `|` for each tab, as the expected lines below are written, without the
+# keyword lines, which the last part checks.
 index() {
-    "$COVE" check --index "$@" | tr '\t' '|'
+    "$COVE" check --index "$@" | tr '\t' '|' | sed '/^keyword|/d'
 }
 
 printf 'int twice(int x);\n#define LIMIT 10\n' >source/calc.h
@@ -70,6 +72,8 @@ use|source/main.cove|6|45|4|interface|source/geo.cove|7|7|
 use|source/main.cove|6|51|4|method|source/geo.cove|18|9|
 use|source/main.cove|6|57|1|variable|source/main.cove|5|11|struct Point
 use|source/main.cove|8|12|5|variable|source/main.cove|6|9|int
+block|source/main.cove|4|5|9|1|function
+block|source/main.cove|4|12|9|1|block
 top|source/geo.cove|2|8|5|struct|source/geo.cove|2|8|
 decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|int
 decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|int
@@ -88,8 +92,17 @@ use|source/geo.cove|19|16|4|parameter|source/geo.cove|18|9|const struct Point *
 use|source/geo.cove|19|21|1|property|source/geo.cove|3|9|int
 use|source/geo.cove|19|25|4|parameter|source/geo.cove|18|9|const struct Point *
 use|source/geo.cove|19|30|1|property|source/geo.cove|4|9|int
+block|source/geo.cove|12|9|14|5|method
+block|source/geo.cove|18|9|20|5|method
+block|source/geo.cove|12|21|14|5|block
+block|source/geo.cove|18|22|20|5|block
+binding|source/main.cove|geo|source/geo.cove
 export|source/geo.cove|Area|interface|source/geo.cove|7|7|0
 export|source/geo.cove|Point|struct|source/geo.cove|2|8|0
+export|source/main.cove|LIMIT|macro|source/calc.h|2|9|0
+export|source/main.cove|main|function|source/main.cove|4|5|0
+export|source/main.cove|twice|function|source/calc.h|1|5|0
+import|source/main.cove|Point|struct|source/geo.cove|2|8|0
 member|struct Point|area|method|source/geo.cove|18|9|int (const struct Point *)
 member|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)
 member|struct Point|x|property|source/geo.cove|3|9|int
@@ -279,4 +292,90 @@ for name in dropped other_fn __secret whole_fn deeper_fn deep_c; do
     [[ $out != *"export|source/lib.cove|$name|"* ]]
 done
 
-[[ $out != *"export|source/main.cove|"* ]]
+grep -qxF 'export|source/main.cove|main|function|source/main.cove|3|5|0' <<<"$out"
+[[ $out != *"export|source/main.cove|own|"* ]]
+
+# Scope completion's lines: a block per function definition (`method` for one with `self`), compound statement and
+# `for`, a braceless `for` ending at its last token; a binding line per module name; an import line per name a list
+# binds, renamed or not, `_` names included, and per name `*` binds, but none for `dup`, which two `*` imports give;
+# the export lines of main, which nothing imports, with its own header's C names and its static marked; the keywords.
+printf 'int kit_c(int x);\n' >source/kit.h
+cat >source/kit.cove <<'COVE'
+import c "kit.h";
+
+struct Item {
+    int weight;
+}
+
+int other_fn(void) {
+    return 2;
+}
+
+int _kit_private(void) {
+    return 3;
+}
+COVE
+printf 'int dup(void) {\n    return 1;\n}\n\nint wa_only(void) {\n    return 2;\n}\n' >source/wa.cove
+printf 'int dup(void) {\n    return 3;\n}\n' >source/wb.cove
+printf '#define MAIN_LIMIT 4\n' >source/main.h
+cat >source/main.cove <<'COVE'
+import kit { Item, other_fn as renamed, _kit_private };
+import wa { * };
+import wb { * };
+import c "main.h";
+
+static int counter;
+
+struct Box {
+    int v;
+}
+
+impl Box {
+    int get() const {
+        return self.v;
+    }
+}
+
+int sum(int n) {
+    int total = 0;
+
+    for (int i = 0; i < n; i++) {
+        total += i;
+    }
+
+    for (int k = 0; k < n; k++) total += k;
+
+    return total;
+}
+
+int main() {
+    return sum(1) + renamed() + wa_only() + MAIN_LIMIT + kit_c(counter) - 10;
+}
+COVE
+out=$(index)
+
+for line in 'block|source/main.cove|13|9|15|5|method' \
+    'block|source/main.cove|18|5|28|1|function' \
+    'block|source/main.cove|18|16|28|1|block' \
+    'block|source/main.cove|21|5|23|5|block' \
+    'block|source/main.cove|21|33|23|5|block' \
+    'block|source/main.cove|25|5|25|43|block' \
+    'binding|source/main.cove|kit|source/kit.cove' \
+    'binding|source/main.cove|wa|source/wa.cove' \
+    'binding|source/main.cove|wb|source/wb.cove' \
+    'import|source/main.cove|Item|struct|source/kit.cove|3|8|0' \
+    'import|source/main.cove|_kit_private|function|source/kit.cove|11|5|0' \
+    'import|source/main.cove|renamed|function|source/kit.cove|7|5|0' \
+    'import|source/main.cove|wa_only|function|source/wa.cove|5|5|0' \
+    'export|source/main.cove|MAIN_LIMIT|macro|source/main.h|1|9|0' \
+    'export|source/main.cove|counter|variable|source/main.cove|6|12|1' \
+    'export|source/kit.cove|kit_c|function|source/kit.h|1|5|0'; do
+    grep -qxF "$line" <<<"$out"
+done
+
+[[ $out != *"import|source/main.cove|dup|"* ]]
+[[ $out != *"import|source/main.cove|other_fn|"* ]]
+keywords=$("$COVE" check --index | grep '^keyword' | tr '\t' '|')
+grep -qx 'keyword|return' <<<"$keywords"
+grep -qx 'keyword|int128_t' <<<"$keywords"
+grep -qx 'keyword|self' <<<"$keywords"
```

---

## Addendum: tests/project/test_vscode.sh

```diff
diff --git a/tests/project/test_vscode.sh b/tests/project/test_vscode.sh
index ac72f87..2f4246a 100644
--- a/tests/project/test_vscode.sh
+++ b/tests/project/test_vscode.sh
@@ -175,7 +175,7 @@ const moved = lineMapping(['a', 'b', 'c', 'd'], ['a', 'x', 'y', 'c', 'd']);
 assert.deepStrictEqual([0, 1, 2, 3].map(moved.toCurrent), [0, -1, 3, 4]);
 assert.deepStrictEqual([0, 1, 2, 3, 4].map(moved.toSaved), [0, -1, -1, 2, 3]);
 assert.strictEqual(declarationOf(['    struct Point {'], 0), 'struct Point');
-const { membersAt, moduleNames } = require(`${process.env.EXT}/completion.js`);
+const { membersAt, moduleNames, scopeNames } = require(`${process.env.EXT}/completion.js`);
 fs.writeFileSync(`${proj}/source/shapes.cove`, 'struct Base {\n    int id;\n}\n\nstatic int hidden;\n');
 fs.writeFileSync(`${proj}/source/use.cove`, 'import shapes;\n\nvoid f(const Circle *c) {\n}\n');
 const shapes = parseIndex(proj, [
@@ -207,6 +207,8 @@ assert.strictEqual(typed('    d.'), null);
 fs.writeFileSync(`${proj}/source/app.cove`, 'import lib;\n');
 const libs = parseIndex(proj, [
     'use\tsource/app.cove\t1\t8\t3\tnamespace\tsource/lib.cove\t1\t1\t',
+    'binding\tsource/app.cove\tlib\tsource/lib.cove',
+    'binding\tsource/app.cove\taliased\tsource/lib.cove',
     'passes\tsource/lib.cove\tsource/whole.cove',
     'passes\tsource/whole.cove\tsource/deeper.cove',
     'export\tsource/deeper.cove\tdeep_c\tfunction\tsource/deep.h\t1\t5\t0',
@@ -226,6 +228,7 @@ const app = `${proj}/source/app.cove`;
 const inApp = { index: libs, entry: libs.get(app), mapping: lineMapping(libs.get(app).lines, libs.get(app).lines) };
 const reached = ['LIB_LIMIT', '__listed', 'deep_c', 'deeper_fn', 'kept', 'own', 'whole_fn'];
 assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), reached);
+assert.deepStrictEqual([...moduleNames(inApp, app, 'aliased').keys()].sort(), reached); // a binding line, no record
 libs.tests.add(app);
 assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), [...reached, 'helper'].sort());
 assert.strictEqual(moduleNames(inApp, app, 'other').size, 0);
@@ -258,6 +261,47 @@ assert.deepStrictEqual(names('    o.'), ['b', 'c', 'd', 'deep']);
 assert.strictEqual(at('    o.').get('deep').type, 'long');
 assert.deepStrictEqual(names('    t.n.'), ['doubled']);
 assert.strictEqual(at('    arr.'), null);
+// The names in scope, against a real index, at a line typed where a saved line was: the locals of the blocks that
+// hold the cursor, declared before it, the innermost first (the loop's `long total`), a parameter of the function but
+// not of a local function pointer, `self` and `Self` only in a method; the file's own names, its static included, the
+// names its imports bind but not `_kit_private` or the ambiguous `dup`, the C names of its header and of kit's, its
+// module names and the keywords.
+const scope = `${process.cwd()}/scope`;
+fs.mkdirSync(`${scope}/source`, { recursive: true });
+fs.writeFileSync(`${scope}/cove.project`, '[project]\nname = "scope"\n');
+fs.writeFileSync(`${scope}/source/kit.h`, 'int kit_c(int x);\n');
+fs.writeFileSync(`${scope}/source/kit.cove`, 'import c "kit.h";\n\nstruct Item {\n    int weight;\n}\n\n' +
+    'int other_fn(void) {\n    return 2;\n}\n\nint _kit_private(void) {\n    return 3;\n}\n');
+fs.writeFileSync(`${scope}/source/wa.cove`, 'int dup(void) {\n    return 1;\n}\n\nint wa_only(void) {\n    return 2;\n}\n');
+fs.writeFileSync(`${scope}/source/wb.cove`, 'int dup(void) {\n    return 3;\n}\n');
+fs.writeFileSync(`${scope}/source/main.h`, '#define MAIN_LIMIT 4\n');
+fs.writeFileSync(`${scope}/source/main.cove`, [
+    'import kit { Item, other_fn as renamed, _kit_private };\nimport wa { * };\nimport wb { * };\nimport c "main.h";\n',
+    'static int counter;\n', 'struct Box {\n    int v;\n}\n',
+    'impl Box {\n    int get() const {\n        int got = self.v;\n\n        return got;\n    }\n}\n',
+    'int sum(int n) {\n    int total = 0;\n    void (*handler)(int unused) = nullptr;\n\n' +
+    '    for (int i = 0; i < n; i++) {\n        long total = i;\n\n        total += 1;\n    }\n\n' +
+    '    {\n        int sibling = 0;\n    }\n\n    int later = 1;\n\n    return total + later;\n}\n',
+    'int main() {\n    return sum(1) + renamed() + wa_only() + MAIN_LIMIT + kit_c(counter) - 10;\n}\n'].join('\n'));
+const inScope = parseIndex(scope, childProcess.execFileSync(process.env.COVE, ['check', '--index'], { cwd: scope })
+    .toString());
+const scopeFile = `${scope}/source/main.cove`;
+const typedAt = (after, text) => {
+    const entry = inScope.get(scopeFile);
+    const current = [...entry.lines.slice(0, after), text, ...entry.lines.slice(after)];
+    const found = { index: inScope, entry, mapping: lineMapping(entry.lines, current) };
+    return scopeNames(found, scopeFile, { line: after, character: text.length });
+};
+const named = m => [...m.keys()].filter(k => m.get(k).kind !== 'keyword').sort();
+const fileNames = ['Box', 'Item', 'MAIN_LIMIT', 'counter', 'kit', 'kit_c', 'main', 'renamed', 'sum', 'wa', 'wa_only',
+    'wb'];
+assert.deepStrictEqual(named(typedAt(25, '        t')), [...fileNames, 'handler', 'i', 'n', 'total'].sort());
+assert.strictEqual(typedAt(25, '        t').get('total').type, 'long');
+assert.deepStrictEqual(named(typedAt(32, '    t')), [...fileNames, 'handler', 'n', 'total'].sort());
+assert.strictEqual(typedAt(32, '    t').get('total').type, 'int');
+assert.deepStrictEqual(named(typedAt(14, '        g')), [...fileNames, 'Self', 'got', 'self'].sort());
+assert.deepStrictEqual(named(typedAt(7, '')), fileNames);
+assert.ok(typedAt(25, '        t').has('return') && !typedAt(7, '').has('self'));
 END
 fi
 
```

---

## Addendum: docs changes

````diff
diff --git a/docs/build.md b/docs/build.md
index 3cc337e..8665f08 100644
--- a/docs/build.md
+++ b/docs/build.md
@@ -219,9 +219,9 @@ use|source/main.cove|6|19|3|method|source/geo.cove|12|9|
 use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)
 ```
 
-The lines come file by file, in the order `cove deps` lists the modules, and within a file in the order of the names; a place has at most one line. A module's file is named as in diagnostics: relative to the project directory in a project, as the command line names it for a single file, and absolute for a module found in `COVE_PATH` or the system directory. A C declaration's file is named as libclang named it when it read the headers, absolute for a system header. Its place is where the header declares the name, or, for a declaration a macro writes, as glibc declares `sqrt` through `__MATHCALL`, where that macro is used; the header cache keeps these places. A reader takes the lines with ten fields as names, and the member, export, passes, test and scope lines below as what they are, and skips any other line, which a later version may add.
+The lines come file by file, in the order `cove deps` lists the modules, and within a file in the order of the names; a place has at most one line. A module's file is named as in diagnostics: relative to the project directory in a project, as the command line names it for a single file, and absolute for a module found in `COVE_PATH` or the system directory. A C declaration's file is named as libclang named it when it read the headers, absolute for a system header. Its place is where the header declares the name, or, for a declaration a macro writes, as glibc declares `sqrt` through `__MATHCALL`, where that macro is used; the header cache keeps these places. A reader takes the lines with ten fields as names, and the block, binding, export, import, member, passes, test, scope and keyword lines below as what they are, and skips any other line, which a later version may add.
 
-After the names come the `export`, `member` and `test` lines below, sorted, and last the `scope` lines. An editor's completion reads them. A `member` line is written for each field and method of each type that a line's detail names, of what that type points to, holds as an array or returns as a function, at any depth, and of the types of those members in turn. Each holds eight fields, separated by tabs:
+Each file's names are followed by its `block` lines. After the names of every file come the `binding`, `export`, `import`, `member` and `test` lines below, sorted, then the `scope` lines, and last the `keyword` lines. An editor's completion reads them. A `member` line is written for each field and method of each type that a line's detail names, of what that type points to, holds as an array or returns as a function, at any depth, and of the types of those members in turn. Each holds eight fields, separated by tabs:
 
 | Field | Meaning |
 |---|---|
@@ -250,7 +250,7 @@ scope|source/main.cove|source/geo.cove
 
 An editor offers a method of a member line only in a file whose scope lines name the method's file.
 
-Each module that another module imports also has lines for what `m::name` reaches when `m` names it ([spec 2.5](spec.md#25-qualified-names)): its declarations, what it passes on with `export import`, and the C names and macros it exposes. An `export` line holds eight fields: `export`, the module's file, the name, its kind (or `none`), where it is declared (for a C name, in its header), and `1` for a static declaration, which only a test file reaches, else `0`. A module that passes on another whole, with no list, writes a `passes` line (`passes`, its file, the other's file) right after its names, and export lines only for the names it resolves differently, with `none` for one it does not reach; its names are its export lines, then those of each module its passes lines name, in their order, the first of a name winning, without `none` names:
+Each module also has lines for what `m::name` reaches when `m` names it ([spec 2.5](spec.md#25-qualified-names)): its declarations, what it passes on with `export import`, and the C names and macros it exposes. An `export` line holds eight fields: `export`, the module's file, the name, its kind (or `none`), where it is declared (for a C name, in its header), and `1` for a static declaration, which only a test file reaches, else `0`. A module that passes on another whole, with no list, writes a `passes` line (`passes`, its file, the other's file) right after its names and block lines, and export lines only for the names it resolves differently, with `none` for one it does not reach; its names are its export lines, then those of each module its passes lines name, in their order, the first of a name winning, without `none` names:
 
 ```text
 passes|source/lib.cove|source/whole.cove
@@ -261,6 +261,24 @@ export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0
 
 Here `lib::` reaches `kept`, which `lib` lists from `part`, and `whole_fn`, from `whole`, but not `whole_helper`, which is static in `whole`. A `test` line (`test` and a file) names each test file of a test build.
 
+A module that nothing imports, such as the module of `main.cove` or a test file, has export lines too: completion reads from them the names a file declares and the C names it sees.
+
+For completion at a name with nothing before it, three more kinds of line say what a file can name there ([editors](editors.md#completion)). A `block` line, seven fields, gives each scope a function body opens: `block`, the file, the line and column of the scope's start and of its end, and its kind. A function definition's scope runs from its name to its body's `}` and holds its parameters and type parameters; its kind is `method` for a function with `self`, `impl` for another function of an impl, and `function` otherwise. A compound statement's scope runs from its `{` to its `}`, and a `for`'s from the `for` to the last token of its body; their kind is `block`. A `decl` line belongs to the innermost scope that holds its place. For `main.cove` of the first example:
+
+```text
+block|source/main.cove|4|5|9|1|function
+block|source/main.cove|4|12|9|1|block
+```
+
+A `binding` line, four fields, gives each module name a file binds, which it can put before `::`: `binding`, the file, the name and the module's file. An `import` line, with the fields of an export line, gives each name a file's imports bind unqualified, listed, renamed with `as` or brought by `*` ([spec 2.5](spec.md#25-qualified-names)); a name that two `*` imports give has none, since using it is an error. So a file sees unqualified its locals, the names of its own export lines that it declares or that are C names, the names of its import lines, and the C names of the export lines of each module its binding lines name ([spec 2.2](spec.md#22-visibility)):
+
+```text
+binding|source/main.cove|geo|source/geo.cove
+import|source/main.cove|Point|struct|source/geo.cove|2|8|0
+```
+
+Last comes a `keyword` line, two fields, for each keyword of the language, such as `keyword|return`.
+
 What the index leaves out: the segments of an import path before the module's name (`std` in `import std::string;`), the module before `::` of a C name (`io` in `io::printf`, with `std::libc::io` imported as `io`), C names in an import's list, attributes and their arguments, labels, macros and string pieces a `.cove` file defines, and compiler built-ins such as `__builtin_expect`. Names it knows but cannot place: members of a C struct, a C struct's tag, an enum's underlying type, and the type of an impl on a C struct, a built-in or pointer type or one instance of a generic struct. `self` points to its method's name. A method call through a trait points to the impl the call calls, not to the trait's declaration.
 
 ## Testing
diff --git a/docs/editors.md b/docs/editors.md
index 88a6754..783a6fb 100644
--- a/docs/editors.md
+++ b/docs/editors.md
@@ -61,8 +61,12 @@ After `.`, the extension offers the fields and methods of the value before it, t
 
 The line you are typing has no index yet, so the extension takes the value's type from the nearest line above, unchanged since the last save, that names a variable, parameter, function or macro of that name, and follows the fields, method calls and subscripts after it: `shape.base.`, `list.first().`, `points[i].`. Methods are offered only when the file can call them: their impl is in the file's own module, in a module it imports, or in one that an imported module passes on with `export import` ([spec 3.5](spec.md#35-impls-across-modules)); this holds for promoted methods too. Names that start with `_`, private by convention, are offered only in the file that declares them, as members and after `m::`; a C name after `m::` is offered as cove resolves it, so `__foo` appears when an `import c` lists it. When the type is not known, VS Code's own word suggestions remain.
 
+Anywhere else, as you type a name or press Ctrl+Space, the extension offers the names you can use there, as cove would resolve them: the locals and parameters of the blocks around the cursor that are declared above it, the innermost first, with `self` and `Self` in a method; the file's own declarations; the names its imports bind, listed, renamed with `as` or brought by `*`, but not a name two `*` imports give, which is an error to use ([spec 2.5](spec.md#25-qualified-names)); the C names and macros it sees ([spec 2.2](spec.md#22-visibility)); the module names it can put before `::`; and the keywords. A local shows its type, any other name its declaration. Names that start with `_` are offered only in the file that declares them. After `->` and inside a number it offers nothing, and VS Code's word suggestions remain.
+
 Completion misses a value declared since the last save, an expression that does not start with a name, such as a cast or `(p).`, members reached through `->`, a call of a function-like macro or a function pointer, a type parameter `T`, and what a generic struct's method returns, as in `v.at(0).`. A name declared in two functions takes the type of the nearest mention above the cursor.
 
+The names in scope follow the last save too: a local declared since then is missing, as are the locals of a block whose first or last line you changed, and a declaration, import or header added since then appears after the next save. The type parameters of a generic struct or impl are not offered inside it, and the parameters of a function pointer in a function's own parameter list are offered in its body. A C name that an imported module also declares in Cove, or reaches through one of its re-exports, is not offered.
+
 ## Building from VS Code
 
 The extension defines the problem matcher `$cove`, which reads cove's errors and those of the C compiler, so a task's errors appear in the Problems view. A build task in `.vscode/tasks.json`:
````

---

## Notes

[^prototype]: The prototype was `git archive main` at `81d99c2` in the session's scratch directory with every addendum applied. `make PROFILE=release` passed the clang-tidy gate (`2 warnings generated.` per file, as on `main`: suppressed findings). `make PROFILE=release test` passed 379 of 379, `test_index.sh` and `test_vscode.sh` with the addenda among them; the MkDocs check was skipped there for want of a venv, and `mkdocs build --strict` with the main checkout's venv built the site with the documentation addendum. `test_vscode.sh` failed with rule 3 removed from `scopeNames`, and its `aliased` assertion fails against today's `moduleNames`. The expected lines in the test addendum are the prototype's output. The debug build (`debug_checked`, with ASan) and VS Code itself were not run. Code-line counts: `src/` adds 48 and removes 11 (net 37, 87 lines inserted with comments, 23 removed); `completion.js` adds 45 and removes 8 (net 37); `index.js` adds 15 and removes 3 (net 12).

[^order]: `Resolver::resolve_value_name` ([src/sema/resolve.cpp:543-563](../src/sema/resolve.cpp#L543-L563)) looks a bare name up as a local first (`find_local`), then at module level (`lookup_file_scope`, which calls `find_unqualified`: own symbols, then `ModuleScope::imported`), then as a C name of `Module::c_visible` (`bind_c_name`). An own declaration and an imported name of one name are a collection error, so their order in the table does not matter. Module names live in a namespace of their own (spec 2.5), so a module and a value of one name can both exist; the table offers the value, as module names come after values.

[^blocks]: The block lines follow the scopes the resolver pushes inside functions: `resolve_function_body` declares the parameters in one scope around the body ([src/sema/resolve.cpp:143](../src/sema/resolve.cpp#L143)), and `resolve_stmt` opens one for each `Compound` and `For` ([src/sema/resolve.cpp:952](../src/sema/resolve.cpp#L952)). The resolver keeps no places for its scopes, while the AST keeps `Stmt::loc` and, for compound statements, `end_loc`, so the indexer reads extents from the arenas as it reads everything else. Rejected: recording each local's scope end in the resolver, which would add a field to each of the five kinds of declaration `LocalRef` names (`Decl`, `Param`, `TagDecl`, `Enumerator`, `TypeParam`) and pass places through `push_scope`; and a line per local with its end, which repeats what a block line per scope says. A function's block starts at its name rather than its `(` so that a generic function's type parameters, written between the two, fall inside it.

[^nested-params]: `resolve_params` gives the parameters of every function declarator a scope of their own that closes at the `)` ([src/sema/resolve.cpp:184](../src/sema/resolve.cpp#L184)), so `unused` in `void (*handler)(int unused)` is never in scope. The index has no extent for that scope, as a function type keeps only the place of its `(`. Rule 3 covers such a declarator in a body, where the innermost block is a compound statement. In the function's own parameter list, as `ignored` in `int sum(int n, void (*cb)(int ignored))`, the innermost block is the function's, so `ignored` is offered in the body; the prototype showed it, and the plan leaves it as a known gap rather than add a parser field for the `)`.

[^size]: Writing each file's visible C names (`Module::c_visible`) in full was rejected for size: in `tests/std` a test file that imports a `std::libc` topic sees about 650 C names, which every such file would repeat, and a module that exposes all of GTK 3 would repeat its 30,681 names in every file that imports it. Through binding lines, a header's names are written once, in the export lines of the module that exposes them, and each importer adds one binding line. The cost is the gap that a C name some directly imported module also declares in Cove is not offered, since `Indexer::resolved` gives the export line to the Cove declaration ([src/sema/index.cpp:165-187](../src/sema/index.cpp#L165-L187)); the compiler would resolve the bare name to the C name through `c_visible`.

[^module-names]: Today `moduleNames` takes the target of a `namespace` record whose text is the name. Those records sit on the import line and on each `m::` use, so an edited import line loses them, and the file's direct imports, which `scopeNames` needs for C names, cannot be listed from them. With binding lines both functions read one source. The hand-written index of `test_vscode.sh` keeps its `namespace` record, which gives the file its entry, and gains a binding for `aliased` with no record, which only binding lines can serve.

[^keywords]: The editor-completion plan left keywords out because VS Code shows its word-based suggestions only when no provider returns items, and returning keywords at every name would have hidden the words of open files. Scope completion returns items at every name anyway, so the words are hidden either way, and the keywords replace the ones among them. The table comes from the compiler rather than a list in `completion.js`, which would drift from `KEYWORDS`; the committed TextMate grammar is generated from the same table, but reading keywords back out of its regular expressions would be fragile. `export`, a keyword only before `import`, is not in `KEYWORDS` and is not offered.

[^details]: `item` reads each declaration's line from its file, once per file and request. For the names a std test file sees, these are 25 files, which `readLines` read in under 1 ms in the prototype. A file that sees all of GTK would read several hundred headers per request; `resolveCompletionItem` could defer that, and is left for when it shows.

## Implementation Notes

- **The addenda against the start point.** Every addendum applied unchanged to `main` at `210ec97` (`81d99c2` plus the plan), with no drift. The one change to the plan's code is cosmetic: `scopeNames` gains a blank line after the statement that adds the locals and another before the one that adds `self` and `Self`, as `CODE_CONVENTIONS.md` asks around statements over several lines.
- **CLAUDE.md's decision bullet.** As *Documentation Impact* has it, the user's decision is the request itself, Ctrl+Space offering the names in scope, with the earlier rules of what a file can reach; the user approved the plan as written ("Implement it as written", 2026-11-28), and on reading round 3's report asked that its choices, the three it names among them (keywords offered, ambiguous `*` names not offered, a Cove `_` name hidden outside its file even when an import lists it), be recorded as the plan's choices, open to change. A first version of the bullet had called those three user decisions.
- **Budget**, measured with `git diff main`, counting non-blank, non-comment lines: `src/` adds 48 and removes 11, **net 37 of 40**, 88 lines inserted of 90; `completion.js` adds 47 and removes 8, **net 39 of 40**; `index.js` adds 15 and removes 3, **net 12 of 14**; `extension.js` and `package.json` unchanged. Audit round 3's fixes added two code lines to `completion.js` and one comment line to `index.cpp`.
- **Tests.** `test_index.sh` failed at its first expected index before the `src/` change and passed after it; the node part of `test_vscode.sh` failed at the `aliased` assertion before the extension change, passed after it, and failed again with rule 3 removed from `scopeNames` (`unused` offered). The full suite passed on the debug build (`debug_checked`, ASan and UBSan), which the prototype had not run: 380 of 380, the website among them.
- **Docs build.** As for editor-completion, `make docs` would install MkDocs into the worktree over the network; the site was built with the main checkout's venv of the same pinned versions, `mkdocs build --strict`, which passed.
- **Pre-existing build output.** clang-tidy prints `2 warnings generated.` per file, as at the start point: suppressed findings that do not fail the gate.
- **The provider, outside VS Code.** VS Code was not run, as the user asked. A scratch node script stubbed the `vscode` module, stored a real index of a small project (`geo` and `std::libc::io` imported, an impl with a method) through `registerIndex`'s `update`, and called the registered provider as VS Code would. Typing `to` in `main` gave its locals with their types (`total: int`, `p: struct Point`), the file's names, stdio's C names, the module names and the keywords; an empty line in `Box::get` gave `got`, `self` and `Self` first; `p->` and `x = 12` gave `undefined`, so VS Code's words remain; `p.` gave `x` and `y` and `geo::` gave `Point`, as before; a local on an unsaved line was not offered on the next. With `std::libc::io`'s C visibility, the C names include the include guards stdio's headers define (`_BITS_TYPES_H`), as `m::` already offered them.
- **Audit round 1: no list at a lone `:`.** The rule: scope names are offered only where a name can start with nothing before it that picks another source; the provider's trigger characters are `.` and `:`, and a `:` that ends a label, `case` or `default` (or starts `::` after anything but a module name) offers nothing, as it did before this plan, when `membersAt` returned null there. The plan's test for nothing, `/(?:->|::|\b\d)\w*$/`, missed the lone `:`, so typing `default:` opened about 650 names and Enter could accept one; it is now `/(?:->|:|\b\d)\w*$/`, which still covers `::`, since `m::` is matched first. Only `complete` reads the test. `test_vscode.sh` now registers the provider against a stubbed `registerCompletionItemProvider` and a real index and checks its dispatch: nothing after `default:`, `case 1:`, a label, `->`, a number and `Box<int>::`, no scope names after `.` on a `long`, the module's names after `kit::`, and the names in scope after `case 1: t`; it failed at `default:` before the fix. `docs/editors.md` and `CLAUDE.md` say where nothing is offered.
- **Audit round 3: the locals of the blocks that hold the cursor.** The rule: a local is a `decl` record of a local's kind whose innermost block holds the cursor, in the buffer as it is now; the blocks that hold the cursor are nested, so every such innermost block lies in the outermost block that holds it. The plan's `visible` looked for the innermost block of every record, `use` records included, among every block of the file, before testing the record's role and kind, so a request cost records × blocks: 81 ms on a 4,000-line file and about 2 s at 24,000 lines. `scopeNames` now finds the outermost block that holds the cursor first (blocks are sorted by start, so it is the first), keeps the blocks inside it, tests role and kind first and looks for the innermost block among those only, so a request is linear in the file (1 ms on the same 4,000-line file). Only `scopeNames` reads these rules; `self` and `Self` read the kind of that outermost block, the function's whenever the function's block maps, as before. On that file the round-3 code and this one gave the same names at 572 positions, unedited and with a line edited 1, 3 or 5 lines above the cursor.
    - *Audit round 4: the outermost block, not the function's.* Round 3's fix first took the function block that holds the cursor, so with the function's first or last line edited, when that block no longer maps, it offered no locals at all, where the plan's code still offered those of the inner blocks whose own lines are unchanged. It now takes the outermost block that holds the cursor, whatever its kind, which is the function's when it maps. `test_vscode.sh` edits `sum`'s first line and asks on the unchanged blank line in its loop's body, expecting the loop's `total` (as `long`) and `i` but not `n` or `handler`; it failed with round 3's fix.
- **Audit round 3: the kinds the tests did not reach.** Nothing tested the `impl` block kind, a static function of an impl that gets `Self` without `self`, or the local kinds beyond variables and parameters. `test_index.sh` now expects the `impl` block of a static `zero` in a second `impl Box`, and `test_vscode.sh` checks `Self` without `self` in a static `make`, and `T`, a block-scope typedef, an enum and its enumerator, a struct and a prototype, but not the struct's field or the prototype's parameter, in a generic `pick` (the struct and the prototype added in audit round 4), both added at the end of the scope file so that the places the other assertions name stay put. Removing `impl` from the kinds that get `Self` makes `test_vscode.sh` fail. These passed before the fix, as the code was right; the fix is the coverage.
- **Audit round 3: what a broken body keeps.** The plan (*Potential Challenges*), the comment of `Indexer::blocks` and CLAUDE.md said that a body with a syntax error gives no block lines. In fact its function, whose body is left null, and each statement the error falls inside, whose end is never set, give none, while the compound statements and `for`s finished before the error keep theirs, with their locals. The comment and CLAUDE.md's known gap now say so; nothing in the code changed.
- **VS Code by hand, for the user.** Not run. With a release `cove` built from this branch in `cove.path` and the extension installed from `make vscode` in a window connected to WSL: copy `tests/project/fixture`, write into it the files of `test_vscode.sh`'s scope part (`kit.h`, `kit.cove`, `wa.cove`, `wb.cove`, `main.h`, `main.cove`) and save once. Then check, Ctrl+Space reopening the list:
    1. On a new line in `sum`'s loop body, type `to`: the locals (`total` as `long`, `i`, `handler`, `n`), the file's names (`Box`, `counter`, `main`, `sum`), the imported `Item`, `renamed` and `wa_only`, the C names `MAIN_LIMIT` and `kit_c`, the module names `kit`, `wa` and `wb`, and the keywords; never `_kit_private`, `dup`, `other_fn`, `unused`, `sibling` or `later`.
    2. Ctrl+Space on an empty line in `Box::get`: `self` and `Self` among the names.
    3. After `p->`, after `x = 12` and right after the colon of `default:`: VS Code's word suggestions only.
    4. After `p.` and after `kit::`: the members and the module's names, as before.
    5. Declare `int fresh = 1;` on a new line without saving, then Ctrl+Space on the next line: `fresh` is not offered until the file is saved.
    6. Open `tests/std` and press Ctrl+Space in a test file that imports `std::test`: `test` is among the module names.
- **Added at the user's request, outside the plan: the warning for a cove older than the extension.** The user asked for it on 2026-11-28, after a `cove` from before `cove check` gave the extension nothing and no clear message. The rule: the extension writes only command lines its own version of `cove` accepts, so status 2, a command line `cove` rejects, means an older `cove`; `runCheck` then reports that `cove.path` names a `cove` older than the extension, once, as other failures without a located diagnostic. `test_vscode.sh` points `cove.path` at a script that prints a usage line and exits with 2, and failed with the old message, cove's usage line, before the change. It adds three code lines to `check.js`, which has no budget of its own in this plan.
- **Added at the user's request, outside the plan: completion order and no word list.** The user decided on 2026-11-28 that Ctrl+Space where nothing fits shows nothing rather than VS Code's word list, and that items sort by the closest context first, within each context functions and then other names, alphabetical, after `m::` the module's own names first and after `p.` p's own members first. The rule: each entry carries a rank, which `item` writes into `sortText` before a function flag and the name, so VS Code keeps the order among equally good matches; `scopeNames` ranks the innermost block holding the cursor 0 and each block outwards one more, then the file's names, imported names, C names, module names and keywords; `moduleNames` ranks by the module's distance through `passes` lines, a list's re-export after them and C names last; `membersOf` by pointer level and `compose` depth; `package.json` sets `editor.wordBasedSuggestions` to `off` for `[cove]`. `test_vscode.sh` checks the order through the provider against a real index, the ranks of `m::` and `o.`, and the manifest's default, and failed at the first of them before the change. It adds 12 code lines to `completion.js`, which with the plan's 39 makes 51 against the plan's 40, an overrun the user's request brings, and 2 to `package.json`. By hand in VS Code: Ctrl+Space in `sum`'s loop body lists `total` and `i` before `handler` and `n`, then `main`, `pick`, `sum` before `Box`; after `p->` it shows no suggestions.
- **Added at the user's request, outside the plan: what choosing an item inserts.** On 2026-11-28 the user approved adding these as proposed. The rule: `item` sets `insertText` where the next thing is certain, a module name with `::` and the command `editor.action.triggerSuggest`, a function or method that is not generic with `()`, a `SnippetString` `name($0)` when its parameters, from its type (a member's or a local's) or else its declaration's line, count any beyond `void` and a method's `self`, and a keyword of `SPACED_KEYWORDS` with a space; a generic function (`name<` on its declaration's line), a variable, a type, a field and the other keywords stay bare, and no item has commit characters. `test_vscode.sh` checks the insertions through the provider against a real index (`kit`, `sum`, `main`, `kit_c`, `pick`, `struct`, `if`, `return`, `int`, `total`, and the method `get` and field `v` after `made.`), and failed at them before the change. It adds 15 code lines to `completion.js`, 66 against the plan's 40 with the two additions before it. By hand in VS Code: choose `kit` from Ctrl+Space and the list of `kit::` opens; choose `sum` and the cursor stands inside `sum()`.
    - *The user's rules for types and `return` (2026-11-28).* Types and typedefs, with type parameters and the type keywords, insert with a space; a generic struct with the snippet `name<$1> $0` and a generic function with `name<$1>($2)`, both told by `<` after the name on the declaration's line; `return` with a space unless the text before the name on the saved line of the function block that holds the cursor ends in `void`, the index giving functions no return type; when that line is edited, or outside a function, it keeps the space. `test_vscode.sh` appends a generic `Pair` and a `void touch` to its scope file and failed at the new insertions before the change. `completion.js` now holds 83 code lines over the start point, against the plan's 40.
    - *One stop per type parameter (the user's, 2026-11-28).* A generic's snippet has a stop per type parameter, numbered in order and holding the parameter's name from the declaration's line, its bounds cut at `:`, so Tab walks from the first to the last and then past `> ` for a type, or into the brackets for a function: `Pair<${1:K}, ${2:V}> $0`, `pick<${1:T}>($2)`.
    - *The trailing space only at the end of the line (the user's report, 2026-11-28).* `int` chosen while typing over `T` in `Stack<T>` inserted `int `, as the type rule always added a space. `complete` now adds the space after a type, a spaced keyword or a generic's `>` only when nothing but the rest of the word at the cursor follows on the line, so type arguments, casts and `sizeof(int)`, whose `)` VS Code has already typed, and a space already there get none; `test_vscode.sh` asks with `>`, `)`, ` x` and `, V>` after the cursor, and failed before the change.
