# Editor scope completion

Ctrl+Space offers the names in scope, with no fallback to word suggestions; sorted closest context first; choosing inserts brackets, `::`, spaces or type-parameter stops.

## Decisions

Editor scope completion (user decision, 2026-11-28): Ctrl+Space with no anchor offers the names in scope instead of VS Code's word list, through the same command line and extension, only what the file can reach, with editor completion's `_` rule; the user approved the plan as written ("Implement it as written", 2026-11-28). Also the user's (2026-11-28): no fallback to VS Code's word suggestions where nothing fits; items sorted closest context first, functions then other names, each alphabetical, within each context, after `m::` the module's own names first and after `p.` p's own members first. What choosing an item inserts, as proposed (the user approved adding it, 2026-11-28; the details are proposals, open to change): a module name with `::` and completion opened again, a function or method with its brackets, the cursor inside when it takes arguments, a keyword always followed by more with a space, everything else bare, and no commit characters; and the user's (2026-11-28): types and typedefs with a space, a generic one with `<>` and a stop per type parameter, Tab moving from one to the next and after the last past `> `, and `return` with a space unless its function returns `void`.

Names that are not imported (user decisions, 2026-12-24): completion also offers the names of modules the file does not import, and choosing one adds the import in the same edit. Every name that contains the typed text is offered, in order of exactness: `printf` first for `print`, then `fprintf`, `snprintf` and the others.

## Plan choices

From the unimported-names plan (`plans/implemented/unimported-names.md`, 2026-12-24), not the user's and open to change: a second provider asks `cove check --names`, so the names in scope never wait for it, and it gives up after 500 ms; one or two letters offer only names that start with them; VS Code's match score orders the items, then `sortText`: names in scope, then shorter names, the alphabet, the module; `editor.suggest.matchOnWordStartOnly` is off for Cove, also for names in scope and members, as VS Code hides `fprintf` for `print` otherwise; a module that cannot be read adds no item and no message.


Plan choices, not the user's and open to change (`plans/implemented/editor-scope-completion.md`): keywords offered, from the lexer's table, at any position, `self` and `Self` only in impl functions; ambiguous `*` names not offered; a Cove `_` name hidden outside its file even when an import lists it; locals from `block` lines (function definitions, compound statements, `for`s) and the `decl` records whose innermost block holds the cursor; a file's own declarations and C names from its export lines, now written for every module; `import` lines for the names its imports bind and `binding` lines for its module names, the C names of imported modules read from their export lines so that no file repeats a header's names; `moduleNames` reading the binding lines. From the editor-accuracy-index plan (2026-12-01): `cname` lines join a module's C names; `generic` blocks over a generic struct or impl hold its type parameters, a parameter is offered only when its innermost block is a function definition's, so a `prototype` block's are not; `self`, `Self` and `return`'s space from the function block that holds the cursor; `export` offered at file scope; a local's item keeps its type as detail and gets its declaration's doc comment.

Plan choices of editor-index-facts (`plans/implemented/editor-index-facts.md`, 2026-12-02): a C name told by its `cdecl` line, not its file's name. The C names of a file's own `#include`s, from its `csee` lines, went with `#include` (supported-c, 2026-12-03).

## Known gaps

- Scope completion: keywords are offered at any position.
- Names that are not imported are offered for a new file only once it is saved, and in comments and strings where Ctrl+Space is pressed, as the names in scope are.
