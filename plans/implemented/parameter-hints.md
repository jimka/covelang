---
depends-on: [parameter-hover-docs]
---

# Parameter Hints — Implementation Plan

## Overview

While you type a call in VS Code, a popup shows the signature of the called function with the current parameter highlighted. Below it stands what the function's doc comment says about that parameter:

```text
int apply(int factor, int offset = 0)
          ^^^^^^^^^^  (highlighted)
`factor`: how much to scale by
```

The popup opens after `(` and `,`, after completion inserts a call, and with VS Code's command "Trigger Parameter Hints". The compiler says which call holds which text and which parameter each argument gives, on a new `call` line of the editor index. The parser also goes on after an argument that is not finished, so a call has its lines while you type it. The extension shows the popup from a new file, `editors/vscode/hints.js`.

**Start branch:** `feature/parameter-hover-docs`, once that plan is implemented. Line numbers are of its own start, `feature/doc-and-import-rewrites` (b0154b18), and differ from `main`. Find each place by its symbol name.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **90** | **140** |
| `editors/vscode/` | **110** | **180** |

A working prototype has 64 code lines in `src/`, some still to wrap at 120 columns, and 99 in `editors/vscode/`, both with almost no doc comments. If a count passes its limit, stop and report.

---

## Architecture Decisions

The user decided (2026-12-24) that parameter hints get a plan of their own, apart from hover. Everything below is a choice of this plan.

The precedents are completion after `.`, which waits for a check of the current text and then reads the index ([editors/vscode/completion.js](../editors/vscode/completion.js), `membersAt`), and the parser's `report_missing` for a member name not typed yet ([src/parse/parse_expr.cpp:370](../src/parse/parse_expr.cpp#L370)).

### The compiler says which parameter an argument gives

A new `call` line stands beside the `list` line of each call. For each argument it gives the number of the parameter, counted as `item` lines count them, without `self`. A `-` means that the argument gives none. The extension only finds the argument that holds the cursor.

With `int f(int a, int b = 2)`, `int m(int a, int b)` in `trait Tr`, and `int wide(int a, ...args)`, the cursor at `|`:

| Text | Numbers | Highlighted |
|---|---|---|
| `f(\|)` | `0` | `a` |
| `f(1,\|)` | `0,1` | `b`; an argument not typed yet counts |
| `f(1\|, 2)` | `0,1` | `a` |
| `f(.b = \|)` | `1` | `b` |
| `f(1, .\|)` | `0,-` | none; completion offers the names |
| `f(1, 2, \|)` | `0,1,-` | none: `f` has no third parameter |
| `f(g(1), \|)` | `0,1` | `b` |
| `f(g(\|))` | `0` of `g` | `g`'s first |
| `p.m(1, \|)` | `0,1` | `b` |
| `Tr::m(&p, \|)` | `-,0` | `a`; at `&p` none, as `&p` is `self` |
| `wide(1, 2, 3\|)` | `0,1,1` | `...args` |

### `list` and `item` lines cover every call the project writes

The lines for calls depend today on where the called function is declared: only functions of the source root have them. They now depend on where the call is written: every call in a module of the source root whose callee has a name and a function type, also of std, of C and through a pointer.[^call-scope] Calls written inside std keep having none.

This changes one rule, "a call's `list` line means its function is the project's own". Two places rely on it, and both already ask for the declaration first: Change Signature (`signature.js`), which refuses a function outside the project before it reads a list, and `called_name`, which this plan rewrites. No other reader exists.

### What each callee shows

| Callee | Signature | Text |
|---|---|---|
| a Cove function, static function or method, also of std | as declared, defaults included, up to its `)` | the parameter's text as hover shows it |
| a trait impl's function | the impl's | the same, with the trait's item by position |
| a method called on a type parameter `T` | the trait function's | the same |
| a generic function or method | as declared, `T id<T>(T v, int n)`, not the instance's types | the same |
| a C function with a doc statement | from its type, `void * memcpy(void *, const void *, unsigned long)` | the item of the doc statement, by position |
| a C function without one | from its type | none |
| a function pointer, `fp(…)`, `(*fp)(…)`, a field | from its type, `int fp(int, int)` | none |
| a function-like macro, a clang builtin, a name nothing declares, a callee without a name as in `get()(1)` | no popup | |
| `Tr::m(` before its first argument | no popup, as Cove finds the function by that argument's type | |

The signature of a declared function is its text, so it matches hover. The signature of any other callee is written by the compiler, with types spelled as in messages, because a C declaration may come from a macro.[^c-text]

The function's own description is not shown: the popup stays open while you type, and hover has the description.

### A C parameter's item is found by position

A doc statement uses the C standard's parameter names, and headers use others, as `__dest` for `s1`. So the item is taken by its position. It is taken only when the section lists exactly as many labels as the function has parameters, `...` counted. Otherwise no text is shown.

797 of the 836 documented C functions of std that take parameters pass this rule. The other 39 share a comment with a function that takes other parameters, as `printf` with `vprintf`.[^shared-docs]

### The parser goes on after an unfinished argument

Experiments show that a call with its `)` already has records while its arguments are missing. VS Code writes that `)` itself after a typed `(`. Two unfinished forms lose the whole function body today: an operand not typed, `f(1 + )` or `f(.b = )`, and a missing `)`.

- **An operand missing inside a call's arguments,** before `)`, `,`, `]` or `;`, is reported with today's message. The parser keeps an empty `MacroTokens` expression in its place, as for a named argument without a value, and goes on.
- **A missing `)` before `;`** is reported with today's message, or not at all when the missing operand was reported at that `;`. The list then ends there.

| Text | Error | The body's records |
|---|---|---|
| `f(1 + );` | expected an expression, found `)` | kept |
| `f(, 2);` | expected an expression, found `,` | kept |
| `f(;` | expected an expression, found `;` | kept |
| `f(1;` | expected `)` to close the argument list, found `;` | kept |
| `f(` and then a line `int x = 1;` | as today | lost, as today |
| `return (1 + );` | as today | lost, as today |

The syntax errors keep their place and text. Since the body is now checked, its other errors show beside them, such as `'f' takes 2 arguments, but 1 was given`. The first condition holds only inside a call's arguments: elsewhere no caller is certain to consume the token, and the parser could loop.

### Only an index of the current text answers

The provider answers only when the index read the file as it is now (`isExact`). While some body does not parse, the extension keeps an earlier index, and no popup opens on changed text. The status bar already says why.

### When a check runs

VS Code asks the provider about 120 ms after a key, by its own delay.

| Event | What the provider does | Popup after |
|---|---|---|
| `(`, `,`, the command, a call chosen in completion | checks at once, in place of the check due 300 ms after the edit | about 120 ms and one check |
| `)` while the popup is open | the same, so the popup closes or moves outwards soon | the same |
| another key while the popup is open | waits for the check due 300 ms after the last edit | about 300 ms and one check |
| the cursor moves, nothing edited | reads the index | at once, no check |

So `(` and `,` cost at most one check each, as `.` does for completion. Any other key costs none beyond today's. The popup keeps its last state while a check runs.

`settle` in `check.js` gets a third parameter, `later`, which waits for the pending check instead of starting it.

### Items after `.` in a named argument get their text

The `argument` line gets the place of its parameter's name, three more fields. The items completion offers there then show the parameter's text through `docTextOf`, with no code in `completion.js`. The parameter-hover-docs plan lists this as a non-goal; it costs two lines here.

---

## Public API

**The index** (`docs/build/editor-index.md`):

- **`call`, seven fields:** `call`, the file, line and column of the called name, as its `list` line has them; the parameter numbers, separated by commas; the signature; and the parameters' byte ranges in it, as `14-20,22-34`. The last two are empty for a function declared in Cove, whose declaration has a `list` line. There is one number per argument, and one more after a `,` that no argument follows. `f()` has one.
- **`argument`, nine fields:** as today, then the file, line and column of the parameter's name.

```text
call|source/main.cove|35|5|0,1||
call|source/main.cove|36|5|0,1|void * memcpy(void *, const void *, unsigned long)|14-20,22-34,36-49
argument|source/main.cove|35|7|a|int|source/main.cove|18|11
```

**The extension,** internal:

```js
// parseIndex: a new property, from a file to its calls
calls: Map<string, { file, line, character, passes: (number | null)[], signature, ranges: [number, number][] }[]>

function docItems(text, label)                            // index.js: every { name, item } under `label`, `name` with its backticks
function ready(document, all, answer, later = false)      // index.js
settle(document, all = false, later = false)              // check.js
function registerParameterHints(context)                  // hints.js, its only export
```

---

## Internal Structure

**`src/sema/index.cpp`.** `called_name` is replaced by three functions. Split `call_line` further if it passes 30 lines, for instance into the numbers and the signature.

```cpp
/** The name a call spells for what it calls, after `::` or `.`; null where its callee is no name. */
static const Ident *called_name(const Expr &callee);

/** The Cove function, method or bound's trait function `call` calls by name; null for another callee. */
static const Decl *called_function(const Expr &call, const Expr &callee) {
    const Ident *name = called_name(callee);
    const Symbol *sym = callee.kind == ExprKind::Name ? callee.name.sym : nullptr;
    bool function = sym != nullptr && sym->kind == SymbolKind::Function && sym->decl->is_function();

    return call.method != nullptr        ? call.method->decl
           : call.bound_trait != nullptr ? find_trait_function(*call.bound_trait->trait_def, name->name)
           : function                    ? sym->decl
                                         : nullptr;
}

/** Keep the `call` line; false when Cove cannot tell the callee's parameters, and the call gets no lines. */
bool call_line(const Expr &call, const Expr &callee, const Ident &name);
```

In `call_line`:

- `type` is `callee.sem` through its pointers and arrays. Without a Cove function, `type` must be a `SemKind::Function`, else return false.
- `params` is the number of the declaration's parameters whose `loc.file` is set, which leaves `self` out, or `type->params.size()`. `variadic` comes from the same source.
- `skipped` is 1 for a function with `self` called by a name, as in `Tr::m(&p)`, else 0.
- Write one number for each `i` below `max(args.size(), commas.size() + 1)`:

| Argument `i` | Number |
|---|---|
| a named one with `param` set | `position` |
| a named one without | `-` |
| after the last argument, when some argument is named | `-` |
| `i < skipped` | `-` |
| `...e`, forwarding a list | `params` |
| any other | `i - skipped`; `params` when that is larger and the callee is variadic |

- A number that is not below `params`, plus 1 when variadic, becomes `-`.

`ArgName` gets `size_t position = 0`, as its last member. `name_arguments` sets it beside `named.param`, to `at - skipped`.

**`src/parse/`.** The parser gets `int _open_calls = 0`. The branch for calls in `parse_postfix_tail` raises it before the loop over arguments and lowers it after:

```cpp
_open_calls--;
call->close = peek().loc;

// A list still being typed ends at the `;`, so that its call and its body keep their nodes.
if (at(";") && _missing_at != _pos) {
    report_missing("')' to close the argument list");
} else if (!at(";")) {
    expect(")", "to close the argument list");
}
```

Before `parse_primary`'s last `fail_here`:

```cpp
// An operand of a call's argument not typed yet: empty tokens, of unknown type, and parsing goes on.
if (_open_calls > 0 && (at(")") || at(",") || at("]") || at(";"))) {
    report_missing("an expression");

    return _ast.make<Expr>(ExprKind::MacroTokens, tok.loc);
}
```

**`editors/vscode/hints.js`:**

```js
function registerParameterHints(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const typing = vscode.SignatureHelpTriggerKind.ContentChange;
    const provider = { provideSignatureHelp: (document, position, token, { triggerKind }) => ready(document, false,
        () => (token.isCancellationRequested ? null : hintAt(document, position)), triggerKind === typing) };
    context.subscriptions.push(vscode.languages.registerSignatureHelpProvider(selector, provider,
        { triggerCharacters: ['(', ','], retriggerCharacters: [')'] }));
}
```

`hintAt(document, position)` returns a `SignatureHelp` or null:

1. Take `entryOf(document)`. Return null without one, or when `isExact(index, file)` is false.
2. Of the file's `calls`, keep those whose list holds the cursor: after the `(` and not after the `)`. Take the one whose `(` comes last. Return null for none.
3. The argument is the first item whose `end` is not before the cursor, else the place after the last item. Its number is `passes` at that index.
4. The record at the call's place gives the target. Return null without a record.
5. Build the label and the ranges with one of the two functions below.
6. Set `activeParameter` to the number, or to the count of parameters for none, which VS Code highlights as nothing. Give only the active parameter a `documentation`, a `MarkdownString`.

The label of a declared function comes from its own `list`:

```js
function declaredSignature(index, target, linesOf, file) {
    const { open, items, comment } = index.lists.get(placeKey(target));
    const lines = linesOf(target.file);
    // The text between two places, its lines joined; kept apart where a `//` comment would swallow the next one.
    const written = (from, to) => lines.slice(from.line, to.line + 1).map((line, n) => line.slice(
        n === 0 ? from.character : 0, from.line + n === to.line ? to.character : undefined).trim()).filter(Boolean)
        .join(comment ? '\n' : ' ');
    const startOf = place => ({ line: spanOf(index, place).first, character: spanOf(index, place).start });
    let label = `${written(startOf(target), open)}(`;
    const ranges = items.map(({ start, end, name }, n) => {
        const from = label.length + (n ? 2 : 0);
        label += (n ? ', ' : '') + written(name ? startOf(name) : start, end);

        return [from, label.length];
    });
    const text = n => (items[n].name ? docTextOf(index, items[n].name, linesOf, { kind: 'parameter' }, file) : '');

    return { label: `${label})`, ranges, text };
}
```

A named parameter starts at its type (its `span` line), so a `// low` after the previous comma stays out of it.

`typedSignature(index, call, target, linesOf, named)` takes the label and the ranges from the `call` line. Its text is the item at the same position of `docItems(…, 'Parameters:')`, read from the comment `cdocOf` gives, when both counts are equal.

---

## Ordered Implementation Steps

1. **Check what this plan builds on.** On the start branch, `editors/vscode/index.js` must have `docItem(text, label, name)`, `parameterDoc(index, place, number, linesOf)` and `index.parameters`, and `docTextOf` must give a parameter's item for the place of its name. `cove check --index` must write `list` and `item` lines for std's declarations, with the name's place for `...args`. Where a name or signature differs, use the implemented one. If one of these facts does not hold, stop and report.
2. **`src/parse/parser_internal.h`, `src/parse/parse_expr.cpp`: unfinished arguments.** As under Internal Structure. A function-like macro's own arguments are read by `parse_macro_arguments`, before `_open_calls` is raised; leave that function alone.
3. **`tests/project/test_index.sh`: the parser's cases.** In `forms` ([line 213](../tests/project/test_index.sh#L213)), `return twice((a + ));` and `return pick<int>((a + ), 1);` now keep their bodies. Move both to the part below, "the body parses on", with cases for the rest of the table of unfinished arguments, and correct the line numbers after `forms`. Check: `make test ONLY='errors/* diagnostics/*'` passes unchanged.
4. **`src/parse/ast.h`, `src/sema/check_expr.cpp`: `ArgName::position`.**
5. **`src/sema/index.cpp`: the lines.** Replace `called_name` ([line 1975](../src/sema/index.cpp#L1975)). In `lists`, a call gets its lines when `_module->in_source_root`, the name passes `spells`, and `call_line` returns true; pass `skipped` as the `list` line's receiver mark. In `arguments` ([line 531](../src/sema/index.cpp#L531)), add `target_of(named.offered[k].name.loc)`. Update the functions' comments.
6. **`tests/project/test_index.sh`: the lines.** Leave `call` lines out in the test's `index` helper, as it does `word` lines, and check them with a part of their own (T1). The first expected index gains the `list` and `item` line of the C call `twice(p.x)`, and the three expected `argument` lines gain three fields.
7. **`editors/vscode/check.js`: `later`.** Keep `{ timer, done, end }` per file in `timers`, where `done` is a promise that `end` resolves. Write one function, `stopTimer(file)`, that clears the timer, calls `end` and forgets the entry. `checkDocument`, `onChange`, `settle` and `stopAll` use it. With `later`, `settle` first awaits `done` while the file has an entry. Do not use `Promise.withResolvers`: the extension supports VS Code 1.90, whose Node lacks it.
8. **`editors/vscode/index.js`.** Add `call: 7` to `FIELDS` and change `argument` to 9. Read `calls`, with the ranges converted from bytes to UTF-16 units, and the place on `named`. Give `ready` its parameter `later`. Split `docItems` out of `docItem`, which then finds its name in `docItems`' result. Export `cdocOf` and `docItems`.
9. **`editors/vscode/hints.js`, `extension.js`, `completion.js`.** Write `hints.js` with the license header, and register it in `activate`. Export `before` from `completion.js`. In `item`, a function that takes arguments and is not generic gets the command `editor.action.triggerParameterHints`, since VS Code does not see inserted brackets as typed.
10. **`tests/project/test_vscode.sh`.** Add `registerSignatureHelpProvider`, `SignatureHelp`, `SignatureInformation`, `ParameterInformation` and `SignatureHelpTriggerKind` to the `vscode` stub. [Line 1149](../tests/project/test_vscode.sh#L1149) asserts that `sum`'s item has no command; it now has the one above. Add T2, T3 and T4.
11. **Documentation,** as Documentation Impact lists it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/hints.js` |
| Modify | `src/parse/ast.h`, `src/parse/parser_internal.h`, `src/parse/parse_expr.cpp` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js`, `editors/vscode/check.js`, `editors/vscode/completion.js`, `editors/vscode/extension.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors.md`, `docs/editors/imports-and-completion.md`, `docs/editors/limits.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md`, `.agents/ssot/editor-completion.md`, `.agents/ssot/parsing.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are automated but those under Manual in Verification.

**T1, `test_index.sh`.** The numbers of the first table under Architecture Decisions, one `call` line each. Also:

- The `memcpy` line of Public API; a `call` line through `(*fp)(1, 2)` at `fp`'s place.
- No `call`, `list` or `item` line for a macro's call, `nosuch(1)`, `s[i]` or `Tr::m()`.
- Every `call` line has a `list` line at the same place, and none is written for a file outside the project.
- The table of unfinished arguments: the errors in order, and whether a `partial` line names the function.

**T2, `test_vscode.sh`: the popup.** One table-driven test. A row is a statement with `|` for the cursor, the label, the highlighted text and the parameter's text. Each row runs a real `cove check --index --unsaved`. Each cell gives the highlighted parameter:

| Callee | `(\|)` | after a `,` | `.name = \|` | first argument, cursor moved back |
|---|---|---|---|---|
| project function | first, its item | second | the named one | first |
| the same in `if (…)`, `for (…)`, `return`, an initializer | first | second | | |
| static function `P::make` | first | second | the named one | first |
| method `p.m`, its trait's item only | first, ``From `Tr::m`:`` | second | the named one | first |
| `Tr::m(&p, …)` | no popup | first | the named one | none |
| method on a type parameter, `t->m` | first | second | the named one | first |
| generic function | first | second | the named one | first |
| std method, `s.append` | first, its item | none | first | |
| variadic Cove function | first | `...args`, also for the third and fourth | | first |
| C function with a doc statement, `memcpy` | `s1`'s item | `s2`'s item | no highlight | `s1`'s item |
| C function without one, of a project header | first, no text | second, no text | | |
| `printf` of `std::libc::io` | first, no text | `...`, no text | | |
| function pointer | first, no text | second, no text | | |
| macro, undeclared name | no popup | no popup | | |

Further rows:

- `|f(1, 2)` and `f(1, 2)|` give no popup.
- `assert(f(1, |))` shows `f`.
- A call over three lines shows its second parameter on the third.
- `s.append("(|")` shows `append`.
- `f(1 + |)`, `f(1, buf[|])` and `f(1,|;` show the parameter.
- `f(a ? 1|)` gives no popup.
- A declaration over two lines with `// low` after its first `,` highlights `int hi` alone for the second parameter.
- A default `"http://x  y"` shows unchanged.

**T3, `test_vscode.sh`: checks.** Count the processes started:

- `f()` typed, asked with a trigger character: one check, and the pending one does not follow.
- Three edits 100 ms apart, each asked with `ContentChange`: one check for all.
- Asked again at another argument without an edit: none, with the other parameter highlighted.
- A request cancelled while it waits gives null.

**T4, `test_vscode.sh`: completion.** After `f(1, .`, the details of the item `b` hold its item. `f`'s item has the hints command; `main`'s, which takes nothing, and a generic function's have none.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/* run/* errors/* diagnostics/* api/*'
make lint
make docs
# added lines: all, then code; the same two for editors/vscode
base=$(git merge-base HEAD feature/parameter-hover-docs)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

**Cost.** The index of `tests/std`, whose tests hold 11,693 calls, grows by at most 40,000 lines and 0.7 MB of 33.8 MB, with the lines of parameter-hover-docs. The check's time may not grow measurably; compare both builds in turn, at least four times each.[^measured]

**Manual,** in VS Code after `make vscode`:

- Type `memcpy(buf, src, 4);` key by key. The highlight moves with each `,`, and the popup closes after `)`.
- Move the cursor back with the arrow keys. The highlight follows at once.
- Choose a function in completion. The popup opens.
- Type `f(1, 2, `. Nothing is highlighted.

Before calling the branch done, run the full `make test` and `make test-checked` as `CLAUDE.md` says.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/build/editor-index.md` | the `call` line, with the example of Public API; `call` in the list of kinds in their order; the paragraph on `list` and `item` lines: every call written in the source root; the `argument` line's nine fields; the paragraph on `partial` lines: an unfinished argument keeps its body |
| `docs/editors/imports-and-completion.md` | a new section _Parameter hints_: when the popup opens, the table of callees, and that VS Code's `editor.parameterHints.enabled` turns it off; under Completion, that items after `.` in an argument show their parameter's text, and that choosing a function opens the popup |
| `docs/editors.md` | the feature in the opening paragraph and the new section in the list |
| `docs/editors/limits.md` | no popup for macros, for `Tr::m(` before its first argument, and while a function body does not parse; no text for a C function that shares its doc statement with one that takes other parameters |
| `ARCHITECTURE.md` | item 2: `_open_calls` and the two unfinished forms, beside `report_missing`; item 7: `call` lines and what `list` lines cover; item 9: `hints.js`, `later`, `docItems` |
| `.agents/ssot/editor-index.md` | _Plan choices of parameter-hints_; in _Plan choices of editor-index-facts_, a note that this plan supersedes "only for calls of the source root's functions and methods" |
| `.agents/ssot/editor-completion.md` | the user's decision of 2026-12-24 for a plan of its own; the popup's plan choices; the limits as known gaps |
| `.agents/ssot/parsing.md` | plan choice: which unfinished arguments the parser goes on after, and why only inside a call |
| `.agents/ssot/README.md` | the lines of these areas |

The language does not change, so the spec, the tour and the rationale stay as they are. `lib/` does not change, so `make api-docs` is not needed.

---

## Potential Challenges

- **An endless loop in the parser.** A missing operand consumes no token. Inside a call's arguments, each enclosing rule either consumes the `)`, `,`, `]` or `;`, or stops with an error. Do not widen the condition beyond `_open_calls > 0`.
- **More errors for one mistake.** `f(1;` now also says that `f` takes two arguments. Both are true, and the syntax error comes first.
- **VS Code asks again at each key.** Its token cancels the earlier request, and `hintAt` runs only for the last one. The waiting requests share one check, as `settled` is true after the first.
- **`plans/doc-example-links.md` and a plan for type parameter docs change `docTextOf` too.** `hints.js` only calls `docTextOf`, so it follows whichever comes first.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `lists`, `list`, `called_name`, `callee_of`, `callee`, `arguments`
- [src/parse/parse_expr.cpp](../src/parse/parse_expr.cpp): `parse_postfix_tail`, `parse_argument_name` (the precedent for an empty `MacroTokens`), `parse_primary`
- [src/parse/parser.cpp](../src/parse/parser.cpp): `report_missing`, `expect_semicolon`
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `name_arguments`, `place_arguments`
- [editors/vscode/check.js](../editors/vscode/check.js): `registerCheckOnSave`
- [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex`, `ready`, `isExact`, `docTextOf`, `cdocOf`
- [editors/vscode/completion.js](../editors/vscode/completion.js): `registerCompletion`, the precedent for a provider that waits for a check
- `plans/parameter-hover-docs.md`, `WRITING.md`, `tests/CLAUDE.md`, `editors/CLAUDE.md`

---

## Non-Goals

- **Function-like macros.** Cove knows how many parameters a macro has, but not their names or types.
- **Function pointers' parameter names and docs.** They have no `item` line of a function.
- **Struct initializers, type arguments and `[[…]]` arguments.** They are no calls.
- **A missing `)` before anything but `;`,** and a missing operand outside a call. They stop the body as today.
- **A trailing `,` in a call.** Cove accepts `f(1,)` today, which C does not. This plan leaves that as it is.
- **A popup from an earlier index.** It could name the wrong argument.

---

## Notes

[^call-scope]: The lines were limited to the project's functions because only Change Signature read them. Writing them
    for calls inside std's own modules too would multiply them for text that nobody edits there. A std file opened
    in the editor is checked alone, so its directory is the source root and its calls have lines.
    A separate line kind that repeats the places of `(`, `,` and `)` was rejected: the places would then have two
    sources. So was finding the call by scanning the text back from the cursor, which has to guess at strings,
    comments, casts and `<`.

[^c-text]: glibc declares `sqrt` through `__MATHCALL`, and `memcpy` with `__THROW __nonnull ((1, 2))` and names such as
    `__dest`. Header text would be unreadable in the first case and noisy in the second.

[^shared-docs]: Counted on 2026-12-24 over std's doc statements, by comparing each entry's `cdocentry` count with its
    comment's labels. The 39 are the `printf` and `scanf` families with their `v` forms, `getline` with `getdelim`,
    `mkstemp`, and the `random_r` family. The comment says in words which function takes which parameter, which no
    tool can read exactly. Two ways close the gap: a doc statement for each function in `lib/`, or a doc layout that
    names the function in the item.

[^measured]: The prototype, on 2026-12-24 on the start branch of parameter-hover-docs: 299,885 lines and 34.48 MB
    against 261,474 and 33.84 MB. The user time was 3.2 to 3.5 s with and without it, over four runs each. On a file
    of five lines, a popup came 55 ms after a request with a trigger character and 365 ms after the last of three
    quick edits, with one check for the three, and in 1 ms after a cursor move. All `errors/*`, `diagnostics/*`,
    `run/*` and `api/*` checks passed. Only `test_index` and `test_vscode` needed the changes the steps name.

---

## Implementation Notes

- **`docItems` takes a comment's lines,** the result of `commentLines`, not text, as the branches before left `docItem`.
  It returns every name of an item, in its backticks. `docItem` keeps its interface.
- **`ArgName::position` counts by the declaration's `has_self`.** The checker's `skipped` is 0 for `Tr::m(&p, .b = )`,
  which then gave no parameter.
- **`...args` has no `span` line,** so its text starts after the `,` before it. Giving it one changed what extracting
  code refuses.
- **Names in import and export lists drop the command** that opens the popup, as they are inserted bare.
- **`stopAll` drops the waiting requests' timers without answering them,** as an answer would start a check.
- **An unfinished call's statement gives one error (audit round 1),** where the plan accepts follow-on errors. They
  were wrong: with a `)` missing, an outer call's arguments counted for the inner one, `none(;` "was given" an argument,
  and a macro's arguments were looked up as names. Invariant: from the statement's first token to the missing one, only
  the syntax error is printed; other errors there are counted, so that each stage still knows that it failed.
  `mark_unfinished` keeps the rule in `diag.cpp`, the one place every error passes, instead of a test at each check that
  reads an argument. Before the branch such a body gave no other error either. Pending review.
- **Only a printed syntax error marks its statement (audit round 2).** The parser tries readings of a macro's argument
  with diagnostics postponed, and a dropped one had silenced a finished statement. `mark_unfinished` now does nothing
  while they are postponed, as `stop_at` does, so no caller has to know. `cove query` says how many errors it shows
  (`shown_error_count`); every stage keeps the full count.
- **The index grows more than the plan's limit in bytes.** Over `tests/std` it gains 33,771 lines, within 40,000, but
  1.74 MB against 0.7 MB, with the paths of the two checkouts made equal: 485 KB are `call` lines, the rest the `item`
  and `list` lines the plan asks for. The plan's two figures cannot
  come from checkouts with paths of one length, as 38,000 more lines take more than 0.64 MB. The check's time is the same,
  2.6 s of user time with and without, over six runs each. Pending review.
- **VS Code's workbench was read,** version of 2026-12: it asks 120 ms after a key, asks again as `ContentChange` at each
  edit and at each cursor move by a key, closes the popup on a null answer and on a move by the mouse, and shows only the
  highlighted parameter's text, as the plan assumes. The popup was not tried by hand in VS Code.
- **User decision, 2026-12-25:** the C functions that share a doc comment show their signature without text for now. The
  trailing `,` of `f(1,)` is not decided and stays accepted.
- **Size:** 200 lines in `src/`, 124 of them code, past the plan's 140 and 90: 62 and 38 are for the rule above, and
  it is within the budget without it. 178 in `editors/vscode/`, 110 of them code, within it. One line of
  `index.js`, the table `FIELDS`, is over 120 columns like its neighbours.
- **`project/test_impl_grid` fails on the start branch too:** `gen_api.py` asks for `Type parameters:`, which that test's
  generated library lacks. Not changed here.
- **Mutated programs:** 1,590 of `tests/run` with calls broken while being typed gave no hang, crash or changed success
  against the start branch's compiler, 490 of them on the sanitized build.
- **Not run here:** the full `make test` and `make test-checked`, which run once on the chain's tip.
