# Editor completion

From the index, only what the file can reach (`impl_in_scope`, what `m::name` resolves to); Cove `_` names only in their own file.

## Decisions

Editor completion (user decisions, 2026-11-26): completion follows the index, about 50 lines in `src/` (120 measured once the scope and `m::` rules were added), through the same command line and extension, with no language server; it offers only what the file can reach, methods of impls in scope as `impl_in_scope` decides (spec 3.5), and after `m::` exactly what `m::name` resolves to (spec 2.5), by the compiler's own lookup; Cove `_` names, after `.` and after `m::`, only in their own file, C names, a listed `__foo` among them, as the compiler resolves them; no swizzles for now.

## Plan choices

Plan choices, not the user's: completion from the index of a check of the text as it is, with `decl` records typed; since the editor-accuracy-index plan (2026-12-01), the receiver after `.`, `->` and `?.` from the `dot` line at the operator, and its members from the `member` lines (ten fields) of its type number, in rank order as the indexer computes them, at each pointer level and one composed depth at a time, a generic impl's methods with the instance's types and a type parameter's bound methods unscoped; `scope` lines (pairs of modules) that the extension filters scoped methods and static functions by; tags after `struct`, `union` and `enum` from `tag` lines, static functions after `T::` from `static` lines under the type's declaration, through a typedef's type line; nothing in a skipped line; `m::` from `export` lines of each imported module, compacted along whole re-exports by `passes` lines and `none` lines; no keyword completion after `.` and `::`.

## Known gaps

- Editor completion: where the check gives no `dot` line, as when the line does not parse or the operand's type is not known, nothing is offered, and the check's diagnostic says why; a module that exposes a large header with C's visibility writes every name it exposes once (GTK 3: 30,681 export lines, about 3.5 MB); no swizzles.
