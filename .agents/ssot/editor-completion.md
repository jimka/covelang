# Editor completion

From the index, only what the file can reach (`impl_in_scope`, what `m::name` resolves to); Cove `_` names only in their own file.

## Decisions

Editor completion (user decisions, 2026-11-26): completion follows the index, about 50 lines in `src/` (120 measured once the scope and `m::` rules were added), through the same command line and extension, with no language server; it offers only what the file can reach, methods of impls in scope as `impl_in_scope` decides (spec 3.5), and after `m::` exactly what `m::name` resolves to (spec 2.5), by the compiler's own lookup; Cove `_` names, after `.` and after `m::`, only in their own file, C names, a listed `__foo` among them, as the compiler resolves them; no swizzles for now.

## Plan choices

Plan choices, not the user's: completion from the last check's index, with `decl` records typed and `member` lines (eight fields) after the names for every type a detail names, at each pointer level and closed over member types; the receiver's type found by the extension from the nearest record of its name on an unchanged line, then fields, calls and subscripts; composed members merged by the extension; member lines program-wide and `scope` lines (pairs of modules) that the extension filters methods by; `m::` from `export` lines of each imported module, compacted along whole re-exports by `passes` lines and `none` lines; no keyword completion after `.` and `::`.

## Known gaps

- Editor completion: a receiver must start with a name with a record, the nearest such record at or above the cursor deciding its type (completion waits for the check of the typed text since the editor-accuracy plan, 2026-12-01), so a cast, `(p).`, `->`, a call of a function-like macro or of a function pointer and a type parameter `T` give none, and a name shadowed in another function can give the wrong type; a generic impl's method has its unsubstituted type, so a chain through one (`v.at(0).`) stops; members of two types spelled alike (structs of one name in two modules) are merged; a module that exposes a large header with C's visibility writes every name it exposes once (GTK 3: 30,681 export lines, about 3.5 MB); no swizzles or `T::` static functions.
