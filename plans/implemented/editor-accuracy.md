---
depends-on: [unseen-c-types, checked-macro-calls, checked-test-conversions]
---

# Editor Accuracy, Part 1: Answers From the Current Text — Implementation Plan

## Overview

This is the first of three plans that make the VS Code extension and `cove query` tell the developer the truth. They keep the decided architecture: no language server, the index of `cove check --index` with unsaved buffers through `--unsaved`, and `cove query` with `cove-mcp` ([.agents/ssot/editor-index.md](../.agents/ssot/editor-index.md), [editor-support.md](../.agents/ssot/editor-support.md)). The order is:

1. **`editor-accuracy`** (this plan): every answer comes from a check of the text as it is now, or says plainly that it does not.
2. **`editor-accuracy-index`**: the index records what the compiler knows instead of leaving the extension to guess (types and members, reads and writes, calls and addresses, declaration spans, type definitions).
3. **`editor-accuracy-debugger`**: gdb and LLDB spell Cove names from a table the build writes, not by splitting C names.

[Addendum: Gap Classification](#addendum-gap-classification) lists every editor and query gap of the ssot files and of the earlier plans' hand-offs, with the plan that closes it or the reason it stays.

Today an editor feature answers from the last index it holds. The lines edited since that check have no records, so the answer there is empty, or comes from a fallback ([editors/vscode/index.js:146](../editors/vscode/index.js#L146) `recordAt`, [navigation.js:79](../editors/vscode/navigation.js#L79)). While a function body does not parse, the extension keeps the earlier index with no sign of it ([index.js:117](../editors/vscode/index.js#L117)). And several things the developer is working on are not seen at all: a C header's unsaved text, a new file never saved, a file no build loads, and the other build's diagnostics of a file both builds hold ([check.js:206](../editors/vscode/check.js#L206)).

This plan changes that in four places:

- **The parser goes on** past the three syntax errors that typing makes most: a `;` missing at the end of a line, a member name missing after `.`, `->` or `?.`, and a name missing after `::`. It reports each as today and continues, so the index stays current while a statement is typed ([src/parse/](../src/parse/)).
- **The extension waits for a current index.** A provider whose document has changed since its index read it first lets the pending check finish, or starts one, then answers ([editors/vscode/check.js](../editors/vscode/check.js), `settle`). When the check still keeps an earlier index, a status bar item and the hover say so and name the body that does not parse.
- **The checks see what the editor holds**: unsaved C headers through libclang ([src/sema/c_headers.cpp](../src/sema/c_headers.cpp)), unsaved files that are not on disk through module search and test discovery, and both builds' diagnostics of a file together.
- **The checks report what the refactorings relied on the C compiler for**: a second declaration of a name in one block, an `[[export]]` function reached through a C declaration, and two extract cases that change what a name means.

**Size budget (hard).** `src/`: at most **170 code lines** of net growth, about **265** with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **160 code lines** net, about **240** in all. `tools/cove_mcp.py`: about 10. Code lines are counted as `## Verification`'s size formula counts them: lines holding only a closing bracket count, blank lines and comments do not. Tests and documents are not counted. The estimate is 158 and 150.[^budget]

---

## Decisions Made by the User

1. The accuracy series (2026-11-30): the VS Code extension and the agent queries tell the developer the truth, built on the decided architecture: no language server, the index from `cove check --index` with `--unsaved`, and `cove query` and `cove-mcp`. Every editor and query gap is classified as (a) wrong or misleading information, which is closed, or (b) a clearly reported limit, which may stay, with its reason.
2. The approach: "If any information is missing where we're trying to make a decision, don't just try to patch it, take a step back, look at what we need to add so that the required information is available when we need it, and plan an implementation and possible restructuring given the new knowledge about the problem at hand. Simple, holistic code is very important."
3. No questions in this series: each open point is decided by the recommendation that best serves the cornerstones and recorded as a plan choice. Spec section 9 is untouched.
4. Kept from earlier decisions: refactorings act only on project declarations and edit only project files (2026-11-29); editor features work on unsaved buffers where possible (2026-11-29); unused imports pause while the program has errors, and say so (2026-11-29).

---

## Architecture Decisions

### Every provider answers from an index that has read the document as it is

A provider that reads an index first calls `ready(document)` ([editors/vscode/index.js](../editors/vscode/index.js), new). `ready` awaits check.js's `settle(document)`. `settle` clears the document's pending check timer. Then, for each target the answer needs, it awaits the check its slot runs, and runs one when the target's index has still not read the document as it is now (`isCurrent`). Only then does the provider look up the record at the cursor.

The precedent is the refactorings' `currentIndexes` ([editors/vscode/refactor.js:76](../editors/vscode/refactor.js#L76)) with `isExact` ([refactor.js:58](../editors/vscode/refactor.js#L58)), which check every target first when an index is behind. `isExact` moves into index.js as the store's `isCurrent`, and `currentIndexes` keeps its refusal on top of it.[^await]

Which targets each answer needs:

| Provider | Targets settled |
|---|---|
| definition, hover, document highlights, Go to Implementation, Go to Type Definition, completion, preparing the call hierarchy | the document's own target |
| references, incoming and outgoing calls | every target of the document (`targetsOf`), then every index a save made stale (`stale`) |
| workspace symbols | every project of the workspace without an index, then every stale index |

`settle` runs at most one check per target, so a check that keeps an earlier index ends the wait. Semantic colours do not wait: VS Code asks for them again when a check ends (`onDidChangeSemanticTokens`), and an edited line shows no colour meanwhile.

### The parser goes on past three syntax errors that typing makes

Three errors are reported as today, with the same text at the same place, and parsing goes on as if the missing token were there:

| Text being typed | Error, as today | Parsed as |
|---|---|---|
| `p.` then a line `return 0;` | `expected a member name, found 'return'` | `p.<missing>`; the statement ends at the end of the line |
| `total = f(x)` then a line `return total;` | `expected ';' after expression, found 'return'` | `total = f(x);` |
| `Point::` then a line `}` | `expected a name after '::', found '}'` | `Point::<missing>`; the statement ends at the end of the line |

The `;` rule applies only when the token that should be `;` starts a later line than the token before it. `int x = a` followed by `+ b;` on the next line never reaches it, since the expression goes on. `x = 1 y = 2;` on one line stays the fatal error it is.[^recover]

A missing member name gives a `Member` expression with an empty `member.name`, placed at the operator. A missing segment after `::` gives a `NamePath` whose last segment is empty. Every later stage leaves these alone. The type checker gives the expression the unknown type after checking its operand (`find_member`, `Incomplete`). The resolver leaves the path unbound with no finding. The index writes no record for an empty name ([src/sema/index.cpp:703](../src/sema/index.cpp#L703) already skips one). So the check still fails, with only the parser's error, and its index holds the rest of the body. Plan 2 reads the operand's type at the operator for completion.

The precedent is `cove check`'s recovery from a body that does not parse ([src/parse/parser.cpp:51](../src/parse/parser.cpp#L51) `parse_group_bodies`) and the errors reported without stopping their stage ([src/main.cpp:536](../src/main.cpp#L536)).

### A kept index says so, and names the body that does not parse

`partial` lines gain the place of each function whose body did not parse: `partial`, the file, and the line and column of the function's name. The extension's `update` still keeps a target's earlier index when the new one has a `partial` line or the check printed none. It marks the kept index with why it was kept:

- `kept.bodies`: the places of the `partial` lines;
- `kept.stopped`: true when the check printed no index.

A status bar item (`index.js`, `showIndexState`) shows the active document's state:

| State | Text | Tooltip |
|---|---|---|
| its index is kept for a body | `$(history) Cove: earlier index` | `geo.cove:12: the body of 'area' does not parse, so the editor answers from the last check that read it` |
| its index is kept, no index printed | `$(history) Cove: earlier index` | `The last check stopped before name resolution, as after a syntax error outside a function body, so the editor answers from an earlier check` |
| it is under a project's `source/` and no index of its targets holds it | `$(circle-slash) Cove: not in any build` | `Nothing imports this module and it is not a test file, so no check reads it` |
| otherwise | hidden | |

Clicking it opens the Problems view, as the unused-imports item does ([editors/vscode/imports.js:29](../editors/vscode/imports.js#L29)). That item stays hidden while the index is kept, since its pause has the same cause. A hover from a kept index ends with one line in italics: `*From an earlier check: geo.cove:12 does not parse.*`

`cove query` names the bodies too. After its answer it prints a note per `partial` line, `note: source/geo.cove:12:5: the body of 'area' does not parse, so its calls and uses are left out`, before the general note for other errors.

### Both builds' diagnostics of a file show together

`runCheck` keeps each build's diagnostics by file (`report.found`). After a check it sets each file's diagnostics to those of every build, each diagnostic once by range, severity and message (`showDiagnostics`). Today the build checked last replaces the other's in a file both hold ([check.js:206](../editors/vscode/check.js#L206)).

With every build's errors visible, the refactorings' test for a new error is exact. `newErrors` ([refactor.js:155](../editors/vscode/refactor.js#L155)) compares a message with the current ones after a `normalize` function the caller gives, applied to both sides. The rename's `normalize` writes every whole word that is the old or the new name as one placeholder. This replaces the pairing of quotes in [rename.js:203](../editors/vscode/rename.js#L203), which a possessive apostrophe misled.[^normalize]

| Current error | Error in the renamed text, `count` to `total` | New? |
|---|---|---|
| `'count' is not declared` at line 4 | `'total' is not declared` at line 4 | no |
| `a vector's lanes are 'count'` | `a vector's lanes are 'total'` | no (the apostrophe no longer matters) |
| none | `'total' is already declared in this block, on line 3` | yes |

### The checks read the editor's C headers and its files that are not on disk

`checkWith` sends, besides the unsaved Cove documents, every unsaved document whose file ends in `.h`, and every open Cove document whose file is not on disk ([check.js:232](../editors/vscode/check.js#L232)). `cove check --unsaved` already reads any path ([src/support/source.cpp:55](../src/support/source.cpp#L55)). Three readers of the disk use those texts:

- **libclang**: every `clang_parseTranslationUnit2` call of the header reader passes the unsaved texts of files not ending in `.cove` after its in-memory file (`unsaved_c_files`). The header cache's check compares a recorded digest with the unsaved text when there is one ([c_headers.cpp:886](../src/sema/c_headers.cpp#L886)).
- **Module search**: `fs::is_regular_file` in [src/modules/module_graph.cpp:228](../src/modules/module_graph.cpp#L228), [:260](../src/modules/module_graph.cpp#L260) and [:475](../src/modules/module_graph.cpp#L475) becomes `source_exists`, true for a file or an unsaved text.
- **Test discovery**: `find_test_files` ([src/project/test_runner.cpp:131](../src/project/test_runner.cpp#L131)) adds each unsaved path under its root that it would have found on disk.

The configured C compiler cannot read an editor's text. `probe_c_names` (added by checked-names-and-calls) and `decide_conditionals` (added by unseen-c-types) run it over files that include the module's headers. So for a module whose header context read an unsaved header, each of them, where it takes that module's answers, reports one warning per such header at the header's line 1:

```text
calc.h:1:1: warning: Cove reads this header's unsaved text, but the C compiler, which Cove asks about '#if' lines and names it cannot find, reads it as saved; save it to have those answers follow (spec 2.4)
```

The header reader records which unsaved headers each module's context read (`Program::unsaved_headers`, by `Module::index`). The index lists every header the checks read (`header` lines), so that the extension checks again each target whose index lists a header when the header's document changes or is saved.[^headers]

### The checks report what the refactorings left to the C compiler

Three refactoring gaps came from checks `cove check` does not make. They are closed in the compiler, where they also correct `cove check`'s own diagnostics:

- **A name declared twice in one block** (C23 6.7, constraint 3): `declare_local` ([src/sema/resolve.cpp:908](../src/sema/resolve.cpp#L908)) reports `'x' is already declared in this block, on line 3 (C23 6.7)` when the innermost block scope holds the name already, unless both declarations are `extern`. A rename that makes such a clash is then refused by its check.
- **An `[[export]]` function reached through a C declaration**: in `ImportUses::name` ([src/sema/unused_imports.cpp:134](../src/sema/unused_imports.cpp#L134)), a bare name bound to a C declaration also marks each import whose module reaches a module that defines a function whose C name it is (`exported_by`). Such an import is used: removing it can leave the function undefined at link time.
- **Two extract refusals**: extract variable refuses a selection that names a variable its own declaration declares (`int n = f(n);`), and extract function refuses a `register` local that would go by pointer. Their texts are in `## Expected Behaviour`.

`written_operand` (new, [src/parse/ast.h](../src/parse/ast.h)) gives the operand an assignment, `++` or `--` stores into. `mark_pointers` ([src/sema/extract.cpp:570](../src/sema/extract.cpp#L570)) uses it today's way; plan 2's index uses it for writes.

### What no check reads is said, not skipped

- The status item's `not in any build` state, above.
- `cove query` on a file subject, `outline FILE` or `FILE:LINE[:COL]`, that no index holds: `error: 'source/old.cove' is in neither build: nothing imports it, and it is not a test file`.
- A rename, a change of signature and a module move show, after their edit, `Not searched, as no build loads them: source/old.cove, source/draft.cove` when `.cove` files under the local root are in no index the targets hold (`unsearched`, refactor.js).
- A module move with `files.participants.timeout` at `0`, which makes VS Code run no participant, warns after the move: `Imports were not updated: files.participants.timeout is 0, so VS Code did not ask the Cove extension`.
- Workspace symbols first check each project of the workspace without an index, so a project none of whose files was opened is listed.
- A Cove document closed without saving makes its targets check again, from the saved file.
- `targetsOf` ([check.js:141](../editors/vscode/check.js#L141)) skips a test file under a directory whose name starts with `.`, as `cove test` does (spec 7.8), so it no longer starts a test build that fails.

### Agent queries run the checkout's own cove

`cove_path` ([tools/cove_mcp.py:53](../tools/cove_mcp.py#L53)) resolves a relative `$COVE` per call against the checkout holding the call's `path`: the nearest directory at or above `path` that holds a `.git` entry. When no executable is there, it uses the server's own, and the answer ends with `note: answered by <that cove> and its std, as <checkout> has none built`. So in a worktree the answers about std come from that worktree's `lib/std` once it is built, and before then they say whose they are.[^mcp]

---

## Public API

### The index (docs/build.md, The editor index)

```text
partial|source/geo.cove|12|5       # was: partial|source/geo.cove; one line per body that did not parse
header|/usr/include/stdio.h        # new: each file the checks' header reading read, sorted
```

### `src/support/source.h`

```cpp
/** The paths `--unsaved` gave a text for, canonical, sorted. */
std::vector<std::string> unsaved_paths();

/** The text `--unsaved` gave for `path`, compared canonically; null when it gave none. */
const std::string *unsaved_text(const std::string &path);

/** Whether `path` is a regular file or has a text `--unsaved` gave, as module search and test discovery ask. */
bool source_exists(const std::string &path);
```

### `src/program.h`

```cpp
// struct Program
/** The files the header reader read, parsed or through its cache, sorted: the index's `header` lines. */
std::vector<std::string> c_header_files;

/** By Module::index: the headers with an unsaved text that the module's header context read. */
std::vector<std::set<std::string>> unsaved_headers;
```

### `src/sema/c_headers.h`

```cpp
/**
 * Warn once per header that `module`'s context read with an unsaved text, at its line 1: the C compiler, whose answers
 * for `module` are being taken, reads it as saved (spec 2.4).
 */
void warn_unsaved_headers(const Program &program, const Module &module);
```

### `src/parse/ast.h`

```cpp
// struct Expr
/** Member: the `.`, `->` or `?.` token; the member's place when its name is missing (the parser's recovery). */
Loc op_loc;

/** The operand `e` stores into: an assignment's left side, the operand of `++` or `--`; else null. */
const Expr *written_operand(const Expr &e);
```

### `src/parse/parser_internal.h`

```cpp
/** Consume `;`, or, when the next token starts a later line than the last one consumed, report it missing and go on. */
void expect_semicolon(std::string_view context);

/** The place of the last token consumed. */
const Loc &previous_loc() const;
```

### `editors/vscode/check.js`

```js
// registerCheckOnSave returns, besides checkNow:
/** Bring the indexes an answer for `document` reads up to its text: `all` adds its other targets and stale indexes. */
settle(document, all = false) // -> Promise<void>
```

### `editors/vscode/index.js`

```js
// the store gains:
isCurrent(target, file)  // its index exists, is not stale, and does not hold `file` or holds it as it is now
staleTargets()           // the targets of the indexes a save made stale
readersOf(file)          // the targets whose index lists `file` in its header lines
useSettle(settle)        // check.js's settle, which ready() awaits
// and the module exports:
ready(document, all = false) // -> Promise<void>, awaiting the settle given to useSettle
```

### `editors/vscode/refactor.js`

```js
/** The `.cove` files under the target's local root that none of `indexes` holds. */
unsearched(indexes, target) // -> string[]
/** As today, but comparing messages after `normalize`, which the caller gives and which applies to both sides. */
newErrors(errors, normalize = message => message)
```

---

## Internal Structure

`settle`, inside `registerCheckOnSave` beside `checkDocument`, so that it reaches `timers`, `checks` and `enabled`:

```js
const settle = async (document, all = false) => {
    const file = document.uri.fsPath;
    clearTimeout(timers.get(file));
    timers.delete(file);
    const own = enabled(document) ? targetsOf(file) : [];
    const wanted = all ? [...own, ...index.staleTargets()] : own.slice(0, 1);

    for (const target of wanted) {
        await checks.get(target.key)?.done;

        if (!index.isCurrent(target, file)) {
            await runCheck(target, collection, checks, reports, index);
        }
    }
};
```

`runCheck` sets `check.done = run.then(...)`, its returned promise, beside `check.child`.

The `;` rule, in [src/parse/parser.cpp](../src/parse/parser.cpp) beside `expect` (line 190):

```cpp
void Parser::expect_semicolon(std::string_view context) {
    if (at(";") || peek().loc.line <= previous_loc().line) {
        expect(";", context);

        return;
    }

    error(peek().loc, "expected ';' " + std::string(context) + ", found " + describe(peek()));
}
```

The member name, in [src/parse/parse_expr.cpp:319](../src/parse/parse_expr.cpp#L319), replacing `advance()` and `expect_identifier`:

```cpp
const Token &op = advance();
member->op = member->null_safe ? "." : std::string(op.text);
member->op_loc = op.loc;

if (at_identifier()) {
    member->member = expect_identifier("a member name");
} else {
    error(peek().loc, "expected a member name, found " + describe(peek()));
    member->member = Ident{"", op.loc};
}
```

---

## Ordered Implementation Steps

1. **Parser recoveries.**
    - [src/parse/ast.h](../src/parse/ast.h): add `Expr::op_loc` and `written_operand`, declared beside `strip_parens` (line 794) and defined in [src/parse/ast.cpp](../src/parse/ast.cpp): `Assign` gives `lhs`; `PostIncDec`, and `Unary` with `op` `++` or `--`, give their operand (`lhs`); anything else null.
    - [src/parse/parser_internal.h](../src/parse/parser_internal.h) and [parser.cpp](../src/parse/parser.cpp): add `previous_loc` (`_tokens[_pos - 1].loc`, the first token's for `_pos` 0) and `expect_semicolon` as `## Internal Structure` shows.
    - Replace `expect(";", …)` by `expect_semicolon(…)` at [parse_stmt.cpp:112](../src/parse/parse_stmt.cpp#L112), [:304](../src/parse/parse_stmt.cpp#L304), [:379](../src/parse/parse_stmt.cpp#L379), [:406](../src/parse/parse_stmt.cpp#L406) and [parse_decl.cpp:329](../src/parse/parse_decl.cpp#L329). Leave the `for` clauses (`parse_stmt.cpp:328`) and `static_assert` (`parse_decl.cpp:271`) as they are.
    - [parse_expr.cpp:309-321](../src/parse/parse_expr.cpp#L309): the member as `## Internal Structure` shows. The `NULL_SAFE_PLACEMENT` check stays before it.
    - `parse_name_path` ([parser.cpp:478](../src/parse/parser.cpp#L478)): after the loop, when `_in_body` and `at("::")` with no identifier after it, report `expected a name after '::', found …` at the next token, advance past `::`, and push `Ident{"", <the '::' loc>}`.
    - Check: `cove check` of a scratch body with `p.` on its own line before `return 0;` prints exactly `expected a member name, found 'return'`, exits 1, and with `--index` prints no `partial` line.
2. **Later stages leave the empty names alone.**
    - `find_member` ([src/sema/check_expr.cpp:817](../src/sema/check_expr.cpp#L817)): after `check_expr(member->lhs)`, return `MemberLookup{.outcome = MemberLookup::Outcome::Incomplete}` when `name` is empty.
    - `resolve_value_name` ([src/sema/resolve.cpp:586](../src/sema/resolve.cpp#L586)) and `resolve_type_name` (line 231): when the path's last segment is empty, return before any lookup, so it stays unbound with no finding.
    - `mark_pointers` ([src/sema/extract.cpp:581](../src/sema/extract.cpp#L581)): `stored` becomes `written_operand(e) != nullptr` and `mark(written_operand(e))` for it; the `&` case stays.
    - Check: the step 1 file gives one error only; `Point::` before `}` gives one error only.
3. **`partial` lines with places.** In `blocks` ([src/sema/index.cpp:269](../src/sema/index.cpp#L269)), write `partial\t<file>\t<line>\t<col>\n` for each `Decl` with `has_body && body == nullptr`, at its name's place, in place of the one line per file. Check: a scratch file with two broken bodies gives two `partial` lines.
4. **Query notes and files in neither build** ([src/sema/query.cpp](../src/sema/query.cpp)).
    - `Index` gains `std::vector<Place> partial`, filled by `parse_index` from four-field `partial` lines.
    - `Querier::answer` (line 201): before answering a file subject (the `outline` subject, or a place's file), when no record's file is `same_file` with it, report `'<file>' is in neither build: nothing imports it, and it is not a test file` with `error_general` and return false. After any answer, print for each `partial` place `note: <file>:<line>:<col>: the body of '<name>' does not parse, so its calls and uses are left out`, `<name>` being `name(record(place))`.
    - Check: `test_query.sh` cases of `## Expected Behaviour`.
5. **Unsaved texts in the support layer.** [src/support/source.h](../src/support/source.h) and [source.cpp](../src/support/source.cpp): add `unsaved_paths`, `unsaved_text` and `source_exists` over `g_unsaved` (line 30), as `## Public API` gives them. `source_exists` is `fs::is_regular_file(path, ec) || unsaved_text(path) != nullptr`.
6. **Module search and test discovery.**
    - [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `fs::is_regular_file(...)` at lines 228, 260 and 475 becomes `source_exists(...)`.
    - `find_test_files` ([src/project/test_runner.cpp:131](../src/project/test_runner.cpp#L131)): after its walk, add each of `unsaved_paths()` that lies under the canonical `root`, ends in `_test.cove`, has no path component below `root` starting with `.`, and is not already found; keep the list sorted as the walk leaves it.
    - Check: `cove check --unsaved` with a module text for a path that is not on disk, imported by `main.cove`, checks it.
7. **Unsaved headers in the header reader** ([src/sema/c_headers.cpp](../src/sema/c_headers.cpp), [src/program.h](../src/program.h)).
    - Add `Program::c_header_files` and `Program::unsaved_headers` (sized to the module count by `read_c_headers`).
    - `unsaved_c_files(const CXUnsavedFile &main)`, a free function in the anonymous namespace: `main`, then a `CXUnsavedFile` per entry of `unsaved_paths()` not ending in `.cove`, pointing into `unsaved_text`'s string. Each `clang_parseTranslationUnit2` call (today lines 377 and 779, the probes and the context parse) passes its vector's `data()` and `size()` in place of `&file, 1`.
    - Where the context parse records its inclusions (today lines 796-801), also add each included file with an unsaved text (`unsaved_text(name) != nullptr`) to `program.unsaved_headers[module.index]`, the module whose context is parsed.
    - The cache check (today line 886) compares `digest` with `text_digest(*unsaved_text(path))` when there is one, else reads the file as today.
    - Fill `program.c_header_files` with the `_files` keys after a parse, and with the cache's paths after a cache hit (the loop at lines 879-889), sorted and unique.
    - Add `warn_unsaved_headers` (declared in [c_headers.h](../src/sema/c_headers.h)): for each path of `program.unsaved_headers[module.index]`, `warning(path, 1, 1, <the message of ## Architecture Decisions>)`. `support/diag.h` has an `error(path, line, col, …)` for files Cove does not read itself (line 41); add its `warning` twin there.
    - Call `warn_unsaved_headers(program, module)` in `probe_c_names` for each module whose Unknown names it asks about, and in `decide_conditionals` for each module whose preprocessor conditionals it decides, whether the answer comes from a run or from their caches.
    - In `write_index` ([src/sema/index.cpp:730](../src/sema/index.cpp#L730)), after the `scope` lines, write `header\t<path>\n` per `program.c_header_files` entry.
    - Check: `test_c_headers.sh` cases of `## Expected Behaviour`.
8. **A name declared twice in one block.** `declare_local` ([src/sema/resolve.cpp:908](../src/sema/resolve.cpp#L908)): when `_locals.back().names` holds the name, report `'<name>' is already declared in this block, on line <n> (C23 6.7)` at the new name, `<n>` the earlier declaration's line (its `decl` or `param` name's), unless both are `Decl`s whose groups have `STORAGE_EXTERN`; keep the first binding. Check: `tests/diagnostics/redeclared_local/`.
9. **`[[export]]` functions reached through C.** In `ImportUses` ([src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp)), build once a map from the C name of each function with an `export` attribute (`export_name`, [src/sema/collect.cpp:85](../src/sema/collect.cpp#L85), non-empty) to its module. In `name` (line 134), when `bare && path.c_decl != nullptr` and the map holds `last`, mark used each import whose module `reaches` (added by module-c-visibility) that module. Check: `tests/diagnostics/unused_imports/` gains the case of `## Expected Behaviour`.
10. **Extract refusals** ([src/sema/extract.cpp](../src/sema/extract.cpp)).
    - `variable_refusal` (line 251): add a row before `{!braced, …}`: when `holder->decl` is set and a `Name` expression under `found.expr` (walk `operands`) has `name.local.decl` among `holder->decl->decls`, return `The expression names '<name>', which its own declaration declares: before the declaration, the name would mean another.` The message names the variable, so `variable_refusal` returns `std::string`, and `write_variable`'s `refusal` (line 322) becomes a `std::string`.
    - `write_function` (line 663): after `mark_pointers`, refuse with `'<name>' is declared 'register', so its address cannot be taken: it would go to the new function by pointer.` the first local with `pointer` whose `ref.decl` has a group with `STORAGE_REGISTER`.
    - Check: `test_extract.sh` cases of `## Expected Behaviour`.
11. **check.js.**
    - `runCheck` (line 165) keeps `check.done` (its promise) and, per build, `report.found`, the Map `parseDiagnostics` gave. Replace the two loops at lines 202-210 by `showDiagnostics(collection, reports, files)`, a new function: for each file of the build's old and new `found`, set the file's diagnostics to those of every report's `found`, each once by `range`, `severity` and `message`, and delete a file no report holds.
    - Add `settle` as `## Internal Structure` shows, and return it beside `checkNow`.
    - `checkWith` (line 232): `dirty` holds, besides dirty Cove documents, dirty documents with `scheme` `file` whose path ends in `.h`, and open Cove documents whose file `fs.existsSync` does not find.
    - Header documents: the change handler, for a document whose path ends in `.h`, times a check of each of `index.readersOf(file)`; a save does the same at once. Neither needs `enabled`'s language test, only the trust and `cove.checkOnSave` tests.
    - `onDidCloseTextDocument`: for a Cove document that `isDirty` when closed, `index.outdate(file)` and `runCheck` each of `targetsOf(file)`.
    - `targetsOf` (line 141): the test file test also requires that no component of the relative name starts with `.`.
12. **index.js.**
    - Move `isExact` from refactor.js; the store gains `isCurrent`, `staleTargets`, `readersOf` and `useSettle` (`## Public API`), and keeps each key's target (`targets`, a Map set by `update`).
    - `parseIndex` (line 354): `partial` lines of four fields fill `partial`, a Map from file to the places (`placeOf`), and `header` lines a Set `headers`.
    - `update` (line 114): a kept index gets `kept = { bodies: [...parsed.partial.values()].flat(), stopped: !text }`; a replaced one starts without `kept`.
    - Add `ready` and the status item `showIndexState`, refreshed on `changed` and `onDidChangeActiveTextEditor`, as `## Architecture Decisions` gives it. The `not in any build` state needs the file under a project's `source/` (`checkTarget(file).key !== file`) and, for every target of `targetsOf(file)`, an index that is current (`has`) and does not hold the file.
    - `definition`, `hover` and `references` become `async` and start with `await ready(document)`, `references` with `all` true. `hover` appends the kept line when `found.index.kept`, naming the first of `kept.bodies` by its file's base name and line, or saying `the last check stopped before name resolution` for `stopped`.
13. **navigation.js and completion.js.** `registerNavigation(context, index, checkNow)` takes the store and `checkNow`, as `registerRename` does ([editors/vscode/rename.js:32](../editors/vscode/rename.js#L32)); extension.js passes them and calls `index.useSettle(settle)`. `highlights`, `implementation`, `typeDefinition`, `prepare` and `complete` await `ready(document)`; `incoming` and `outgoing` await `ready` of the item's document with `all`. `workspaceSymbols` becomes `async`: it finds `**/cove.project` (excluding `**/build/**` and `**/.worktrees/**`), and for each target of `targetsOf(<dir>/source/main.cove)` with no index runs `checkNow`, one after another, then answers.
14. **imports.js.** `showPause` (line 40) also requires `!entryOf(document).index.kept`.
15. **refactor.js and the refactorings.**
    - `currentIndexes` uses the store's `isCurrent`. Add `unsearched`. `newErrors` takes `normalize` as `## Public API` gives it.
    - rename.js `problemOf` (line 201): `normalize` replaces each whole word `p.old` or `name` by `\u0000`; delete `QUOTED`.
    - rename.js `renameTo`, signature.js `changeSignature` and module.js `moveEdit`: after computing their edits, when `unsearched` of the targets' indexes is not empty, `vscode.window.showInformationMessage('Not searched, as no build loads them: ' + <files relative to the project, joined by ', '>)`.
    - module.js `registerModuleMoves` (line 37): register `onDidRenameFiles`, warning as `## Architecture Decisions` says when `files.participants.timeout` is `0` and a moved path ends in `.cove` or is a folder.
    - signature.js: `SIDE_EFFECT` (line 38) becomes `/\(|\+\+|--|(^|<<|>>|[^=!<>])=(?!=)/`. `callItems` (line 482) also notes a removed argument when a record of its file whose detail has the word `volatile` lies inside the argument's text (`placeAt` of its start and end).
16. **cove-mcp.** [tools/cove_mcp.py](../tools/cove_mcp.py): `cove_path` keeps `$COVE` as given; `run_query` (line 83) resolves a relative one against the checkout of the call's `path` (`checkout_of`, the nearest directory at or above it holding `.git`), falling back to the server's start directory with the note of `## Architecture Decisions` appended to the result.
17. **Tests and documents.** Write the tests of `## Expected Behaviour`, then the documents of `## Documentation Impact`. Run `make` once and `make test` through the guarded wrapper once.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp`, `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_expr.cpp`, `src/parse/parse_stmt.cpp`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/resolve.cpp`, `src/sema/extract.cpp`, `src/sema/index.cpp`, `src/sema/query.cpp`, `src/sema/unused_imports.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/program.h`, `src/support/source.h`, `src/support/source.cpp`, `src/support/diag.h`, `src/support/diag.cpp` |
| Modify | `src/modules/module_graph.cpp`, `src/project/test_runner.cpp`, `src/backend/c_probe.cpp` (both plans' C compiler runs) |
| Modify | `editors/vscode/check.js`, `index.js`, `navigation.js`, `completion.js`, `imports.js`, `refactor.js`, `rename.js`, `signature.js`, `module.js`, `extension.js` |
| Modify | `tools/cove_mcp.py` |
| Create | `tests/diagnostics/redeclared_local/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/typing_recovery/main.cove`, `expected.txt` |
| Modify | `tests/diagnostics/unused_imports/main.cove`, `expected.txt` |
| Modify | `tests/project/test_index.sh`, `test_query.sh`, `test_c_headers.sh`, `test_check.sh`, `test_extract.sh`, `test_vscode.sh` |
| Modify | `docs/editors.md`, `docs/build.md`, `ARCHITECTURE.md`, `CLAUDE.md` (stage list only if a stage's summary changes) |
| Modify | `.agents/ssot/README.md`, `editor-index.md`, `editor-support.md`, `editor-scope-completion.md`, `editor-completion.md`, `editor-refactoring.md`, `agent-queries.md`, `unused-imports.md`, `parsing.md`, `c-headers.md` |

---

## Expected Behaviour

Parser and check (diagnostics tests unless marked):

| Input | Result |
|---|---|
| a body with `p.` on its own line, then `return 0;` | one error, `expected a member name, found 'return'`; `cove check --index` prints the body's other records and no `partial` line (`test_index.sh`) |
| `total = f(x)` at a line's end, `return total;` next | one error, `expected ';' after expression, found 'return'`; the index has `total`'s uses |
| `x = 1 y = 2;` on one line | the fatal error as today; the body has a `partial` line |
| `int x = a` / `+ b;` over two lines | no error |
| `Point::` on its own line before `}` | one error, `expected a name after '::', found '}'`; the index has the `Point` record before it |
| `int a = 1; int a = 2;` in one block | `'a' is already declared in this block, on line 3 (C23 6.7)` |
| `int a = 1; { int a = 2; }` | no error |
| `extern int e; extern int e;` in one block | no error |
| `int f(int x) { int x = 1; }` | no error from Cove (parameters are a scope of their own in the resolver); C's rule stays the C compiler's[^params] |
| a file whose `[[export("pub_fn")]]` function of module `lib` is called only through a prototype in the file's own header, with `import lib;` and `--warn-unused-imports` | no unused-import warning |
| two broken bodies | two `partial` lines, each at its function's name (`test_index.sh`) |

Query (`test_query.sh`):

| Query | Answer |
|---|---|
| `outline source/old.cove`, a file nothing imports | `error: 'source/old.cove' is in neither build: nothing imports it, and it is not a test file`, status 1 |
| `callers twice` with a broken body `area` in `geo.cove` | the callers, then `note: source/geo.cove:12:5: the body of 'area' does not parse, so its calls and uses are left out`, then the general note |

Headers and unsaved files (`test_c_headers.sh`, `test_check.sh`):

| Input | Result |
|---|---|
| `calc.h` declares `int twice(int);` on disk; `--unsaved` gives it `int twice(int); int thrice(int);`; `main.cove` calls `thrice(1)` | no error, and `thrice` has a `use` record with a target in `calc.h` |
| the same, then `cove check` without `--unsaved` | `thrice` is an error (checked-names-and-calls' message), and the header cache is read again, not trusted |
| an unsaved `calc.h` and a module whose names need the probe | the check prints the unsaved-header warning at `calc.h:1:1` once |
| `--unsaved` gives `source/new.cove`, not on disk, which `main.cove` imports | the check finds it, with no error |
| `--unsaved` gives `source/new_test.cove`, not on disk | `cove check --tests` loads it |
| `cove check --index` | one `header` line per header read, sorted, the same after a cache hit |

Extract (`test_extract.sh`):

| Selection | Answer |
|---|---|
| `f(n)` in `int n = f(n);`, an outer `n` declared | `refuse` `The expression names 'n', which its own declaration declares: before the declaration, the name would mean another.` |
| statements storing into `register int r` | `refuse` `'r' is declared 'register', so its address cannot be taken: it would go to the new function by pointer.` |

Extension (`test_vscode.sh`, with the stub; the rest manual):

| Action | Result |
|---|---|
| hover on a name on a line typed since the last check | the provider awaits a check, then shows the hover of the new index (stub: one check spawned, the hover answers) |
| definition requested while a check runs for the slot | awaits that check; spawns none when it gave a current index |
| a test build reports an error in `geo.cove` that the program does not | the file shows both builds' diagnostics; neither check removes the other's (stub) |
| the same diagnostic from both builds | shown once (stub) |
| rename `count` to `total` with a current error quoting `'count'` | not refused for it (stub, `newErrors` with `normalize`) |
| a check prints `partial\|source/geo.cove\|12\|5` after an index | the earlier index answers; `kept.bodies` holds the place; the status item reads `$(history) Cove: earlier index` (stub) |
| a check prints no index after an index | `kept.stopped` true; the tooltip says the check stopped before name resolution (stub) |
| a file under `source/` that neither index holds, both indexes current | the status item reads `$(circle-slash) Cove: not in any build` (stub) |
| a dirty `calc.h` document | `checkWith` sends its text (stub); a change to it times a check of each target whose index lists it (stub) |
| a dirty Cove document closed | its targets are checked again (stub) |
| `targetsOf` with a test file only under `source/.old/` | one target (stub) |
| Go to Symbol in Workspace in a workspace with an unopened project | the project is checked, then its symbols are listed (stub) |
| a rename with `source/old.cove` in no index | the information message names it (stub) |
| a module move with `files.participants.timeout` 0 | the warning (manual) |
| typing `p.` then pausing | no status item; completion after `.` gets an index that holds the body (manual; plan 2 completes from it) |

cove-mcp (`test_query.sh`'s MCP part): with `COVE=build/debug_checked/cove` and a `path` inside a scratch checkout holding a `.git` file and no `build/`, the result ends with the `answered by` note.

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` through the guarded wrapper passes, once, with the tests above.
- `node --check` of every changed `.js` file passes (part of `test_vscode.sh`).
- `grep -n 'QUOTED' editors/vscode/rename.js` finds nothing; `grep -n 'function isExact' editors/vscode/refactor.js` finds nothing.
- `grep -n 'is_regular_file' src/modules/module_graph.cpp` finds nothing.
- In VS Code (manual): type `p.` on a new line of a body; the Problems view shows the member error and no status item appears; hover a name on the line above, which answers without waiting for a pause. Break a body with an unclosed `(`; the status item names it, and the hover of a name in another function ends with the kept line.
- Size: with `BASE` the branch this plan's branch started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines: `+` lines minus `-` lines at most 170, and all lines, comments and blanks included, near 265. The same over `editors/vscode/*.js`: at most 160, near 240.

---

## Documentation Impact

- `docs/editors.md`:
    - "Errors and warnings as you type" (line 27): C headers' unsaved text is read by Cove, with the warning for the C compiler's answers; a module or test file not yet saved is found; both builds' diagnostics show together; a document closed without saving is checked again.
    - "Navigation, hover and colours" (line 63): providers wait for the check of the text you typed; the status item's two states; the hover's kept line; the three syntax errors the check goes on past.
    - "Completion" (line 278-282): the names in scope follow the text as typed; drop "a local declared since then is missing".
    - "Renaming" and the other refactorings: the `Not searched` message; the module move warning; a same-block clash is now refused by the check.
    - "Limits" (line 363): drop the `lines you changed since that check` and frozen-index sentences.
- `docs/build.md`: "Checking" (line 238): `--unsaved` texts may be C headers and files not on disk, with the warning. "The editor index" (line 261): the four-field `partial` line, the `header` lines. "Queries" (line 408): the per-body note and the neither-build error.
- `ARCHITECTURE.md`: item 2 (the three recoveries, `expect_semicolon`, `op_loc`), item 3 (the redeclaration error), item 6 (unsaved headers, `warn_unsaved_headers`, `c_header_files`), item 7 (module search and test discovery read unsaved texts; query notes), item 9 (`settle`, `ready`, the status item, merged diagnostics, `unsearched`).
- `.agents/ssot/`:
    - `editor-index.md`: drop the gaps on lines edited since the check, the frozen index, unsaved headers, files not on disk, closed files, stale indexes and the dotted test directory; record the plan choices (`settle`, three recoveries, the status item, merged diagnostics).
    - `editor-scope-completion.md`: drop "locals come from the last check's records" and the syntax-error clause.
    - `editor-refactoring.md`: drop R1's and M2's "a file no build loads is not edited" in favour of the message; the same-scope clash, the quote pairing, the build-only error, the participants timeout, EV2's own-declaration name, EF2's `register`; record the `normalize` choice.
    - `agent-queries.md`: drop "a file that neither build loads is not queried" and the `.mcp.json` worktree gap; record the per-body note.
    - `unused-imports.md`: drop the `[[export]]` gap.
    - `parsing.md`: record the three recoveries as a plan choice.
    - `c-headers.md`: record the unsaved header texts and the C compiler warning.
    - `README.md`: the editor-index line gains "answers wait for a check of the current text".
- `CLAUDE.md`: the `cove-mcp` paragraph ("Querying Cove code") gains that a relative `COVE` is resolved in the call's checkout.

---

## Potential Challenges

- **Existing error tests with a missing `;` or member name** now get the same first error but may get later ones the old stop hid. Read each changed `expect` or `expected.txt` against the new output, line by line; a cascade means a recovery parses wrongly and is a defect, not a test to rewrite.
- **`settle` and the slot**: `runCheck` kills the slot's running child, whose promise then resolves without an update; `settle` awaits `done` first so that it never kills a check it could have used.
- **Many completion requests**: VS Code asks once per word start and per trigger character, and `settle` runs nothing when the index is current, so a pause after typing costs one check, as today.
- **libclang and unsaved paths**: `CXUnsavedFile::Filename` must be the path libclang opens. Pass the canonical path `unsaved_paths` gives; libclang matches it against the include it resolves through the same canonical directories.
- **A cache written from unsaved text** records that text's digest, so the next check of the saved file sees a different digest and parses again.

---

## Critical Files

- [editors/vscode/refactor.js:58-98](../editors/vscode/refactor.js#L58): `isExact` and `currentIndexes`, the precedent for `settle`.
- [editors/vscode/check.js:42-217](../editors/vscode/check.js#L42): `registerCheckOnSave`, `runCheck`, `checkWith`.
- [editors/vscode/index.js:87-153](../editors/vscode/index.js#L87): the store, `entryOf`, `recordAt`.
- [src/parse/parser.cpp:45-110](../src/parse/parser.cpp#L45), [:190-220](../src/parse/parser.cpp#L190): body recovery, `expect`, `fail_here`.
- [src/parse/parse_expr.cpp:309-330](../src/parse/parse_expr.cpp#L309): the member expression.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): the two parses, inclusions and the cache check; and checked-names-and-calls' `Context` and `probe_c_names`, unseen-c-types' `decide_conditionals`.
- [src/support/source.cpp:23-110](../src/support/source.cpp#L23): `read_unsaved`, `load_source`.
- [src/sema/extract.cpp:244-330](../src/sema/extract.cpp#L244), [:565-600](../src/sema/extract.cpp#L565): `variable_refusal`, `mark_pointers`.
- `tests/project/test_vscode.sh`: the VS Code stub the extension tests run in.

---

## Non-Goals

- **Recovery from other syntax errors.** A missing operand, an unclosed bracket or a missing declarator still stops the body, which then keeps an earlier index, said by the status item. More recoveries can follow the same pattern when typing shows a need.
- **The C compiler reading unsaved headers.** It cannot; the warning says so where it matters.
- **Waiting for semantic colours.** They follow at the check's end, about 0.3 to 0.5 s after a pause; an edited line has no colour meanwhile, and plan 2 makes the grammar colour no name by guess.
- **Index-model changes** (types, members, access, spans): plan `editor-accuracy-index`.

---

## Addendum: Gap Classification

(a) is wrong or misleading information, closed by the plan named; (b) is a clearly reported limit that stays, with its reason. "Earlier" names an earlier plan of the series that closes the gap.

**editor-support.md**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| the grammar colours names by guess | a | `editor-accuracy-index`: the grammar colours no name; semantic tokens do |
| a library with neither `main.cove` nor a test file gets no diagnostics | b | cove's message says the entry file is missing; there is nothing to check (user decision, 2026-11-26) |
| diagnostics of a file outside the workspace stay until its target's next check | b | they are that build's last check's, like every file's |
| the frame filter spells type arguments as names | a | `editor-accuracy-debugger` |
| CodeLLDB keeps mangled names | b | LLDB has no hook that renames frames; the C name shown is the real symbol |
| printers' layouts tested only where gdb or LLDB is installed | b | a test-coverage limit; CLAUDE.md requires the update with the layout change |
| the `Vec` printers skip a struct named `ret` | a | `editor-accuracy-debugger` |
| a C program's `a__b` shows as `a::b` | a | `editor-accuracy-debugger` |
| the problem matcher resolves paths against the workspace folder | b | a task's directory is unknown to the matcher; the documented `fileLocation` setting fixes it in one line |

**editor-index.md, navigation**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| highlights show an assignment as a read | a | `editor-accuracy-index` (access) |
| Go to Implementation misses `impl box_t *` from the struct | a | `editor-accuracy-index` (the impl line's type) |
| a prototype's definition is not an implementation | a | `editor-accuracy-index` |
| on an edited declaration line it gives the declaration | a | this plan (`settle`) |
| Go to Type Definition by spelling, tags only | a | `editor-accuracy-index` (`type` lines) |
| workspace symbols only of held indexes | a | this plan (unopened projects checked) |
| workspace symbols without fields | a | `editor-accuracy-index` |
| workspace symbols without C declarations or locals | b | a header holds tens of thousands of names that would drown the project's; locals are not reachable by name from elsewhere; Go to Definition reaches both |
| the call hierarchy counts `&f` as a call | a | `editor-accuracy-index` (access) |
| calls through function pointers and macros missed | a | `editor-accuracy-index`: listed and labelled as not followed |
| no caller for a use outside every function | a | `editor-accuracy-index`: a file-scope item |
| calls of a body with a syntax error missed | a | this plan: the kept index answers and says so; queries name the body |
| an impl function gets its trait's bound calls | a | `editor-accuracy-index`: labelled as through the trait |
| no type hierarchy | b | Go to Implementation lists the same impls (plan choice) |

**editor-index.md, the index**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| attributes and names inside a `.cove` file's macros have no record | b | both are C, passed through as written (spec 2.4, 7.1); rename confirms their words |
| a `.cove` file's own macro has no target | a | `editor-accuracy-index` (own macro places) |
| an impl on a built-in type has no target | b | a keyword has no declaration to go to |
| a hover by lines and brackets | a | `editor-accuracy-index` (`span` lines) |
| a file under `source/` nothing imports has no index | a | this plan: the status item says so |
| edited lines have no records until the next check ends | a | this plan (`settle`); colours: b, they follow at the check's end and nothing wrong shows meanwhile |
| the index stays at the last check while a body does not parse | a | this plan: recoveries, the status item, the hover line |
| a C header's unsaved text is not seen | a | this plan |
| a file not on disk is not found | a | this plan |
| a file closed without saving keeps the discarded text's results | a | this plan |
| unsaved text over 64 MiB is rejected | b | a clear error; no source is near that size |
| an index older than the last save answers | a | this plan (`settle` with `all`, the status item for a check that printed none) |
| references from an edited declaration line search one index | a | this plan (`settle`) |
| a save of a file both builds hold runs two checks | b | time, not information |
| a test file only under a dotted directory starts a failing test build | a | this plan (`targetsOf`) |
| the header cache keeps each C member's file | b | memory, not information |
| doc comment: name not on the declaration's first line, or an attribute line between | a | `editor-accuracy-index` (`span` lines) |
| doc comment: a blank line between, a group of C declarations, any `//` above counts, doc tags as written | b | the documented doc-comment rule, applied exactly |
| doc comment: C header text read as Markdown | a | `editor-accuracy-index`: shown as plain text |
| no documentation for locals' completion items | a | `editor-accuracy-index` |
| no documentation for `self`, `Self`, module names, keywords | b | they have no declaration comment |
| a bound method call on `T` has an empty detail | a | `editor-accuracy-index` |

**editor-completion.md and editor-scope-completion.md**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| a receiver from the nearest record of its name (casts, `(p).`, `->`, macro and pointer calls, `T`, shadowing, new values) | a | this plan (current index) and `editor-accuracy-index` (`dot` lines) |
| a generic impl's method has its unsubstituted type | a | `editor-accuracy-index` |
| types spelled alike share member lines (one is lost) | a | `editor-accuracy-index` (type ids) |
| a large header's export lines | b | size, not information |
| no swizzles | b | user decision (2026-11-26) |
| no `T::` static functions | a | this plan (`::` recovery) and `editor-accuracy-index` (`static` lines) |
| locals from the last check | a | this plan |
| a C name shadowed by a Cove declaration of an import is missing | a | `editor-accuracy-index` (`cname` lines) |
| a struct's or impl's type parameters not offered; a function pointer's parameters offered | a | `editor-accuracy-index` (block lines) |
| a body with a syntax error loses its locals | a | this plan (recoveries, kept index) |
| keywords offered anywhere | b | keywords are offered as the language's words, ranked by what is typed; no context is claimed |
| the contextual `export` not offered | a | `editor-accuracy-index` |

**editor-refactoring.md**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| rename, change signature, module moves: files no build loads not edited | a | this plan (`Not searched` message) |
| rename: a same-block clash left to the C compiler | a | this plan (redeclaration error) |
| rename: C code using generated names breaks | b | C outside Cove is not read; `[[export]]` gives a stable name (documented) |
| rename: attributes, comments, doc comments, strings not edited | b | they name the declaration by spelling only; the preview shows what changes |
| rename waits for both builds | b | time |
| rename: an error only one build reports counts as new | a | this plan (merged diagnostics) |
| rename: quote pairing with a possessive apostrophe | a | this plan (`normalize`) |
| module moves: an import path not on its `import` line | b | the moved state is checked, and a failing check leaves imports unchanged with a warning |
| module moves: C code, name collisions, comments and documents, an emptied folder | b | C is not read; collisions are reported by the next check; text by spelling is not a use; the folder is visible |
| module moves: a failing check moves files and keeps imports | b | warned (plan choice) |
| module moves: `files.participants.timeout` 0 updates nothing silently | a | this plan (warning) |
| change signature: calls in macros or C | b | macro bodies and C are not read; listed in the documentation |
| change signature: argument counts left to the C compiler | — | earlier: checked-names-and-calls checks counts |
| change signature: a use that is not a call is listed | b | told in the dialog |
| change signature: lists by text, `//` refused, line breaks lost | b | a refusal, or formatting |
| change signature: parameter names by a rule | b | the rule is C's declarator rule; an unnamed parameter is refused |
| change signature: side effects judged from text | a | this plan (`<<=`, `>>=`, `volatile`) |
| change signature: a new value's names resolve at each call | b | the documented meaning of the feature |
| change signature: an unknown name in the value passes | — | earlier: checked-names-and-calls |
| change signature: doc comments, instance impls, return types | b | spelling only; refused by the check; out of the feature |
| extract variable: unmatched whole expressions | b | refused |
| extract variable: a name of its own declaration | a | this plan |
| extract variable: a bit-field into `auto` | b | C23 gives the type; the value is the same |
| extract variable: the query checks one build | b | the edit is checked in both |
| extract function: impls | b | spec 9's open question |
| extract function: `register` by pointer | a | this plan |
| extract function: a VLA's size or `typeof` names a local | — | earlier: checked-names-and-calls makes the unknown name an error, which the check refuses |
| extract function: function-local types, dangling addresses, header macros | b | user decisions, 2026-11-30 |
| extract function: an attributed statement as first or after last | b | refused |

**agent-queries.md**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| a C declaration found by place only | a | `editor-accuracy-index` |
| a local found by place only | b | the error says to give its place; locals are many and unqualified |
| a field qualified only through member lines; a trait's function without its trait | a | `editor-accuracy-index` (containers) |
| a qualifier matches path segments | b | file path segments are how files are named; the answer is right |
| a declaration line cut at `//` in a string; `show` counts brackets | a | `editor-accuracy-index` |
| `callers` counts `&f`, misses pointer and macro calls and file-scope uses | a | `editor-accuracy-index` |
| `callers` misses a body with a syntax error | a | this plan (the note) |
| a file neither build loads is not queried | a | this plan (the error) |
| diagnostics only as the note | b | the note says to run `cove check`, which shows them (plan choice) |
| two checks per query | b | time |
| `.mcp.json` runs the main tree's cove in a worktree | a | this plan |

**unused-imports.md**

| Gap | Class | Closed by, or why it stays |
|---|---|---|
| an import bringing a C header in a file with `import c`; a trait impl outside its trait's module | b | the user's kept rules |
| a C struct tag, an impl on a C struct, a name nothing resolves | — | earlier: checked-names-and-calls and module-c-visibility |
| preprocessor and attribute words by spelling | b | user decision (2026-11-29) |
| an import made redundant by another | b | the import is used; redundancy is another question |
| a program with an error judges none | b | user decision, flagged by the status item |
| no fix for an import with a comment inside | b | the hint shows; the fix is withheld rather than guessed |
| a hint on an edited line until the next check | b | it follows within one check |
| with the key on, a finding shows twice | b | both are true; the hint fades, the warning lists |
| an `[[export]]` function reached through C | a | this plan |

**The earlier plans' hand-offs**

| Hand-off | Class | Closed by, or why it stays |
|---|---|---|
| module-c-visibility: a hover saying a name is not visible | b | already true: the warning is reported at each use, and VS Code shows it in the hover |
| module-c-visibility: tag completion after `struct` | a | `editor-accuracy-index` (`tag` lines) |
| module-c-visibility: a quick fix adding the import a warning names | a | `editor-accuracy-index` (`hidden` lines) |
| unseen-c-types: fading skipped lines, "not compiled in this build" on hover | a | `editor-accuracy-index` |
| unseen-c-types: references in skipped lines | b | the lines are not compiled, so they hold no references; they are faded and say why |
| unseen-c-types: completion in skipped lines | a | `editor-accuracy-index`: none offered, rather than names of another configuration |
| unseen-c-types: hovers explaining a macro call's type | a | `editor-accuracy-index` |
| checked-names-and-calls: Go to Definition of a file's own macro | a | `editor-accuracy-index` |

---

## Notes

[^budget]: Estimate by area, in code lines: parser recoveries 30 (`expect_semicolon` 9, `previous_loc` 3, the member 7, `::` 6, `op_loc` and `written_operand` 5); later stages 7; `partial` lines 2; query notes and the neither-build error 20; `source.cpp` 16; module search and test discovery 12; unsaved headers 45 (the unsaved file list 9, two parses 4, inclusions 4, the cache check 3, `c_header_files` 6, `warn_unsaved_headers` and its two calls 10, `diag` 5, index lines 4); the redeclaration 10; `[[export]]` 12; extract 16 (the own-declaration row 10, `register` 6); total 158 added, with `mark_pointers`' 4 removed lines counted against it. The extension: check.js 50 (`settle` 14, `showDiagnostics` 12, `checkWith` 3, headers 12, closing 5, `targetsOf` 2, `done` 2); index.js 50 (store 12, `ready` 4, status item 22, hover 4, `parseIndex` 4, the three async providers 4); navigation.js 18; completion.js 2; imports.js 1; refactor.js 10; rename, signature, module 17 (messages 6, the timeout 6, side effects 5); about 150 with the deleted `QUOTED` lines and `isExact` moved.

[^await]: The other designs considered: a fallback to the nearest record (today's completion, and Go to Implementation's declaration), which guesses; and showing nothing on an edited line, which is silent. Waiting is what the refactorings already do, and a check of a mid-size project takes 70 to 80 ms (check.js's `CHECK_DELAY_MS` comment), so the wait is short. A language server would keep a model in memory, which the decided architecture rules out ([editor-index.md](../.agents/ssot/editor-index.md), 2026-11-26).

[^recover]: These three are what a statement looks like while it is typed: VS Code closes brackets as they open, so `f(` becomes `f()` and `if (` becomes `if ()`, while `.`, `::` and the end of a statement are typed last. Recovering at a `;` on the same line would turn a typo such as `x = 1 y = 2;` into two statements silently, so it stays an error that stops the body. Statement-level recovery that skips to the next `;` was rejected: it would drop the statement being typed, so the `.` would have no operand to type, and a skipped declaration would make every later use of its name an error.

[^normalize]: Writing the new name back as the old only inside quotes needed the quotes paired, and an apostrophe in `a vector's lanes` paired them wrongly. Replacing both names by one placeholder on both sides needs no pairing. A message could only be taken for an existing one if, at the same place, it says the same thing up to the two names, which is the same error.

[^headers]: libclang takes unsaved files directly (`CXUnsavedFile`), so Cove's own reading of declarations, types, macros and visibility follows the editor. The configured C compiler has no such input: gcc reads `#include`d files from disk, and copying the headers into a temporary tree would not catch an `#include "x.h"` resolved next to the including header. So the C compiler's answers are reported as reading the saved file, at the header, the place the developer is editing.

[^params]: The resolver gives a function's parameters a block scope of their own, outside the body's. C23 6.2.1 puts them in the body's outermost block, so `int x` there is an error that the C compiler reports. Making the resolver share that scope is a separate change; this plan's rule is exact for every block it judges.

[^mcp]: `.mcp.json` names `build/debug_checked/cove` relative to where the server starts, the main tree. A worktree's agents pass paths in the worktree, so std and the compiler's behaviour came from the main tree silently.

---

## Implementation Notes

1. **One error per place while typing** (deviation, my choice pending the user's review). The plan's `expect_semicolon` reports a missing `;` at the token after the last one consumed, which is the same token at which a missing member name or `::` name was just reported, so `p.` before `return 0;` would give two errors where `## Expected Behaviour` gives one. `report_missing` remembers the token it reported at (`Parser::_missing_at`), and `expect_semicolon` is quiet at that token. It also builds the `expected <what>, found …` text, since `describe` is local to parser.cpp.
2. **`Point::` before `}` is no declaration** (deviation): `path_names_type` read `Point` of `Point::` as a type, so the statement parsed as a declaration and failed on `}`. A path followed by `::` with no name after it now names no type; no complete code has that shape.
3. **The redeclaration rule** (deviation, my choice pending the user's review): beyond "unless both are `extern`", a block-scope function declaration counts as having linkage (C23 6.2.2), two typedefs are left to the C compiler, since C23 6.7 allows a typedef to be redefined to the same type and Cove cannot tell the types apart before checking, and a tag, a type parameter or a parameter is never judged (a parameter list is no block, so the message would be wrong; the C compiler reports a duplicate parameter).
4. **Linked C names** (deviation, my choice pending the user's review): the plan marks imports for a C-declared name that is an `[[export]]` function's C name. A C declaration of any Cove function's or variable's C name links to it the same way, mangled names included, so `linked_c_names` maps the C name of every function and variable that is neither `static` nor generic, and of every impl function that is not generic, to its module. `export_name` was not reused, as it reports a malformed attribute again.
5. **Extract function's `register` rule** covers a `register` parameter too (`Param::is_register`), whose address C does not take either. `own_declared_name` walks the expression's operands for the extract variable rule.
6. **Neither build** (deviation): the query judges a file subject by the `scope` lines, which name every module a build loaded, rather than by records, since an imported module with no declaration has no record of its own; and only a `.cove` file, as a C header is in no build either and keeps its own message.
7. **Each context's files, not per-module sets** (deviation, my choice pending the user's review): `Program::unsaved_headers` and `Program::c_header_files` would be empty after a header cache hit, as nothing is parsed then. `Context::files` records the files each context's parse read, as libclang names them, kept in the header cache as `cfile` lines after its `context` line; `header` lines are their union, and the warning for the names probe takes the module's context files. `decide_conditionals` runs before the headers are read (unseen-c-types, Note 1), so it warns for the files its own `-E` run included, or its cache lists (`read_kept` now fills them): exactly what the C compiler read. `warn_unsaved_headers` therefore lives in `c_probe.cpp`, beside both callers, and takes a set of files; the path `warning` of `diag.cpp` reports one warning once.
8. **How libclang names an unsaved header** (deviation, the plan's Potential Challenges assumed the canonical path): libclang names a file given in `CXUnsavedFile` by that name, while an include directive's file (`clang_getIncludedFile`) has the include's spelling, `source/calc.h` through `-I source`; the two `CXFile`s differed, so strict visibility took the header's declarations for another file's and warned that `thrice` was not visible. `name_unsaved_headers` names each unsaved header as each `-I` directory of the flags under which it lies spells it, which is libclang's name for the saved file, else by its canonical path; and `attribute_files_strictly` matches an include directive's file to the unit's by `clang_getFileUniqueID`, so a spelling neither covers still attributes exactly.
9. **Providers answer through `ready(document, all, answer)`** (deviation): the plan makes `definition`, `hover` and `references` `async`. `ready` returns `answer()` at once when no settle was given and a promise otherwise, which VS Code takes alike; the tests' stub registers providers without extension.js and calls them synchronously throughout. Completion, highlights, implementations, type definitions and the call hierarchy go through it too; workspace symbols check projects only when `registerNavigation` gets `checkNow`.
10. **`kept` replaces the kept index's `paused`**: a kept index used to be marked `paused` true, which the unused-imports item showed as `errors`. The item now stays hidden while the index is `kept`, as the plan says, and the hints stay off then too (`unusedIn`); `paused` is only the error count of the two-field `unused` line.
11. **Smaller choices**: the three refactorings share `reportUnsearched`; `unsearched` skips names starting with `.`, as an editor's lock file `.#a.cove`; `checkProjects` skips a project without `source/`; the move warning tells a folder by `fs.statSync` of its new path.
12. **The change-signature row phase 1 dropped is restored** in tests/project/test_vscode.sh with a fixture of its own, `sigx`, whose check fails (`third(1, 2)` with `int third(int a)`): the extension's own count refusal, `The call at source/main.cove:14:16 passes 2 arguments, where 'third' takes 1.`, beside the new side-effect rows.
13. **Tests**: written before the code for the parser recoveries, the redeclaration, unused imports, extract, the query notes and error, unsaved files and headers, cove-mcp and the extension's behaviours, each watched failing first (for the extension, by breaking the code under test once it passed); test_index.sh's two-`partial` case was written after its code. tests/project/test_index.sh's expected index gains the `header|source/calc.h` line, and test_vscode.sh's kept-index and unused-imports rows follow the four-field `partial` line and item 10. The VS Code rows the plan marks manual (typing `p.` and pausing, a real move with `files.participants.timeout` at 0, the status item in a window) were not run here, as no editor is available; the stub covers the item's text and the move warning.
14. **Size** (overrun, my choice pending the user's review): by `## Verification`'s formula against a35cfaa, after every audit fix, `src/` grows by 329 code lines net (371 added, 42 removed) against the hard budget of 170, and 503 in all against about 265; `editors/vscode/*.js` by 183 net (268 added, 85 removed) against the hard budget of 160, and 295 in all against about 240; `tools/cove_mcp.py` by 27, its docstrings counted, against about 10. Before the audit they were 279 and 148: the audit's fixes added about 50 to `src/` (the line-end `;` and its bracket count, the query's reasons, `run_query`'s stopped builds) and 35 to the extension (the slot's build and hand-on, `readsNow`, `runEach`, `earlier`, the walk of `unsearched`). By file in `src/`, net code lines at the tip: `c_headers.cpp` about +63 (estimate 45 for all of the unsaved headers: the `-I` naming and the unique-id match of item 8, `cfile` cache lines), `parser.cpp` about +45, `unused_imports.cpp` +30 (12: `linked_c_names`), `query.cpp` about +34, `extract.cpp` +25 (16), `resolve.cpp` +24 (10 for the redeclaration: `redeclares` with item 3's cases), `test_runner.cpp` +18, `c_probe.cpp` +15, `source.cpp` +15, `diag.cpp` +11, `main.cpp` about +8, the rest under 10 each. Every line serves the plan's design or a deviation or fix recorded here.
15. **Verification**: `make test` through the guard passed, 438 passed and 0 failed, before the audit, and again after round 1's fixes, after round 2's and after item 18's at the final tip. `mkdocs build --strict` (the main tree's venv) gives only the two spec.md list warnings of earlier phases.
16. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - **`settle` decides by what the build's last check read, not by the index's lines** (B1). Invariant: a target is settled for a document when its index is not stale and its last check read the document's text as it is now (`readsNow` over the texts the check sent, kept as `report.sent`); a kept index, whose lines never match, settled per request before, so a body that did not parse started a check at every cursor move. `settle` waits for every check its slot runs before deciding, so two requests at once share one check instead of the second killing the first; a header's and a dirty close's checks run one after the other (`runEach`), since a project's builds share one slot. Readers: `settle` only; refactorings keep the store's `isCurrent` for `NOT_CURRENT`, and the targets `settle` takes with `all` are each taken once. test_vscode.sh pins two concurrent requests, three requests on a kept index, and a header's save in a two-build project (each failed with the code before).
    - **A missing name at a line's end ends its statement** (B2; the plan said so, its code did not). Invariant: after a missing member name or `::` name, a next token on a later line that could continue the expression gets a `;` before it, which `peek` gives at `_line_end` and `advance` consumes without moving (`end_line_at_missing`), so `p.` above `(void)x;`, `++i;` or `*out = 1;` gives one error and the next line parses as written; a closing or separating token is left to the enclosing parser. Readers: every parser loop, through `peek` and `advance`. tests/diagnostics/typing_recovery covers `(`, `++`, `*` and `::` before `(`, and a member name on the next line.
    - **Messages about a file no build loads say only what is known** (B3). The query tells a file it cannot read, a build that gave no index (`Query::stopped`, from `run_query`), and otherwise says no import from the entry file or a test file reaches it; the status item judges only indexes their checks printed, and for a file no index holds shows its target's kept state. Readers: `Querier::report_unloaded`, `showIndexState`; docs/build.md, docs/editors.md, agent-queries.md and editor-index.md follow.
    - **Decision files** (B4): editor-completion.md's gap follows completion's wait, and editor-refactoring.md keeps the two same-scope clashes the C compiler still judges, a local named like a parameter and two typedefs.
    - **Tests for the deviations** (B5): test_c_headers.sh asks the names probe and the `#if` probe each alone and together, and reads an unsaved header included through `..`, which no `-I` directory spells, with no visibility warning (it fails without the unique-id match); tests/diagnostics/unused_imports keeps an import that links a variable read through its mangled C name.
    - Advisories taken: the blank line after the probe's warning call, the long lines, the `read_kept` comment. Not taken: `-isystem` and other include flags in `name_unsaved_headers` (the unique-id match makes such a header's declarations exact; only its spelling differs), header detection by `.h`, the first check's partial index (no earlier index to keep), `-Werror` on the new warning, an import reaching the defining module only through a cycle, the volatile typedef and the `.worktrees` exclusion. **Manual-verify step** (the reviewer's advisory): in VS Code, close an edited `.cove` file with Don't Save; if VS Code reverts the document before the close event, so that `isDirty` is false there, the revert's change event checks the targets instead, which the stub cannot show.

17. **Audit round 2 fixes**:
    - **A replaced check hands its waiters on** (N1, the root of round 1's B1(b) and (c)). Invariant: a waiter of a check resolves only once a check of its build that started after it has ended. `runCheck` keeps the slot's build (`check.key`); a check replaced by a later check of its build resolves with that check's end, and one replaced by the other build's check runs again after it, unless a check of its build runs by then, which it then follows. So a save while a request waits makes the request answer from the save's index, and a test file's save during a header's checks leaves no build behind the header. Readers: `settle`, `runEach`, `checkNow`'s callers. test_vscode.sh pins both (each failed with the round 1 code).
    - **A build's first incomplete check is marked too** (B3's remainder). Invariant: an index answers with `kept` set whenever its build's last check stopped or left a body out, `earlier` telling whether it is an earlier check's; the status item reads `incomplete index` for a first one, so `not in any build` comes only from indexes their checks printed whole, and the hover's line only from an earlier index. Readers: `showIndexState`, `hoverAt`, imports.js's `kept` tests.
    - Advisory taken: the comment in `run_query` is back above the loop it describes. Not taken: the `;` a line's end stands for inside an open bracket (`f(p.` above `(1));`, rare, which a bracket depth would avoid), the other build's kept state for a file no index holds, a two-build close test.
18. **After the audit's cap** (round 3, the final round, was the last; these changes are unreviewed, my choice pending the user's review, each a small exact fix of output that was false):
    - **A first incomplete index stays no earlier check's** (round 3's BLOCKING 1, from round 2's fix): a second check that stops or leaves a body out kept the first's index but marked it `earlier`, so the item and the hover claimed an earlier check that never read the body. `update` carries the held index's `earlier` false forward. test_vscode.sh pins two incomplete checks in a row.
    - **No `;` for a line's end inside an open bracket** (round 3's BLOCKING 2, from round 1's fix): `twice(p.` above `-1);` got a fatal error about a `;` that is not in the source. `end_line_at_missing` counts the brackets the statement opened since its first token (`_statement_start`, set by `parse_block_item` and `parse_statement`) and stops the line only at depth 0; and `expect_semicolon` stays quiet at a token whose error is reported already, also on one line (`p. }`), so Note 1's one error per place holds. tests/diagnostics/typing_recovery covers a call's argument, a brace initializer and `p. }`; parsing.md records the continuation-line case (`area = p.` above `* p.h;`) the line end reads as a new statement.
    - **Messages about a file no build loads state the fact** (round 3's BLOCKING 3, original): a target file of another architecture is reached by its import, so "no import reaches it" was false for it. The query says `'<file>' is in no build: neither check loads it` and the item `No build of this project loads this file, so no check reads it`; the documents give both causes.
    - **`unsearched` walks without failing** (round 3's BLOCKING 4, original): the recursive `readdirSync` threw on an unreadable directory, failing a rename of a file checked alone in `/tmp`. The walk now skips dot-names as it goes and names an unreadable directory, with a `/`, as not searched; a unit test in test_vscode.sh covers both.
    - **Recorded state** (round 3's BLOCKING 5): item 14's figures are measured again at the tip, and editor-support.md and editor-index.md name the `incomplete index` state and `earlier`.
    - Not taken (round 3's advisories): naming unsaved headers by their canonical path alone, outdating the indexes that read a header on its change, `settle` with `all` while `checkOnSave` is off, bodiless `extern` declarations in `linked_c_names`, the redundant re-check of a cross-build chain, the `.worktrees` exclusion, `peek` ahead of the line-end `;`, `Expr::op_loc` (for plan 2), the plan links in the ssot entries (valid once the plan moves to `plans/implemented/`).

19. **Post-cap review fixes (2026-12-01)**, after rebasing onto checked-test-conversions' fix-ups (conflicts kept both: the `Printed` place beside the recovery fields, the misplaced-include report after `warn_unsaved_headers` in `decide_conditionals`, `note_contents` with `Context::files`, whose `cfile` lines fit the new cache format as lines of their own; `assert_file`'s parse now passes the unsaved texts too, as every other parse does). Nothing this phase added served only an include in a body, so nothing became dead.
    - **The bracket count is the innermost statement's** (cornerstones report, phase 8 #1): `_statement_start` stayed at the last inner statement, so `} while (p.` above `- i > 0);` got a second, fatal error. `StatementStart` sets it for each statement, block item, top-level item and impl item and gives the enclosing one's back; at file scope this changes nothing a test can see, since pass 1 skips bodies and the start there was 0, but it keeps the field's meaning everywhere.
    - **Each index keeps its own check's facts** (#2): `own`, the bodies its check left out and whether it stopped, replaces the one bit `earlier` stood for; a check that leaves something out keeps the held index only if that one left out none of the same bodies, by file, impl and name (the review round's BLOCKING finding: two impls' functions of one name in one file are two bodies, so `parseIndex` gives each body the `container` of the `top` record at its place), and the item and the hover name the body the kept index's own check left out.
    - **An unreadable directory has its own cause** (#3): it, and a link that leads nowhere, is named in a second message, `Not searched, as they cannot be read: …`.
    - **The query names the checks that ran** (#4): `Query::checks`, so one check alone reads `'cove check one.cove' does not load it`.
    - **The unsearched walk follows directory links** (#5) as `find_test_files` does: outside the root it walks them, inside it does not, and a directory walked already is not walked again; a file counts by its real path, as an index may name it through a link or not, so a loop needs no report: nothing in it goes unsearched (my choice pending the user's review; the report said to report a loop).
    - Review round (one, read-only): its BLOCKING finding is the impl identity above. Advisories taken: the stale test comment, the store's doc comment on a stopped index, the walk's wording beside `find_test_files`, this item's wording. Not taken: naming every left-out body rather than the first, as the tooltip names `bodies[0]`; quoting a single file's path with spaces in the check's command; the `run 'cove check'` hints for a single file or a tests-only library (base, plan M).
