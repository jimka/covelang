# Editor index

Editor features from `cove check --index`, no language server; saved files only.

## Decisions

Editor index (user decisions, 2026-11-26): editor features come from `cove check --index`, which the VS Code extension reads through VS Code's provider APIs, with no language server: go to definition, hover (type and signature), references, outline and semantic tokens over the TextMate grammar; other editors later through a thin LSP wrapper of the same command line.

## Plan choices

Plan choices, not the user's: ten tab-separated fields per line for the whole program (an impl function's `top` line has an eleventh since the std-doc-comments plan), roles `top`, `decl` and `use`, VS Code's semantic token types as kinds; the index printed only after name resolution succeeded, the extension keeping the last one; saved files only, with the extension mapping an edited buffer's lines by its unchanged first and last lines; one process per save, plus a check on open when a target has no index; C names' places from libclang's expansion location, kept in the header cache; hover as the declaration's line and `describe_type`'s spelling; one index per check target.

## Known gaps

- Editor index: the module before `::` of a C name (`io::printf`) has no record, since resolution drops it; neither do import path segments before the module's name, C names in import lists, attributes, labels and names inside a `.cove` file's macros; members of C structs, C tags, an enum's underlying type and the type of an impl on a C struct, built-in, pointer type or instance have no target; a trait method's uses point to the impl the call calls, so references of the trait's own declaration find none; `self` points to its method's name; a hover shows one line of a declaration that spans several; a file under `source/` that no module imports, nor any test file, has no index; references search one check's index, the program's or the test build's; while a buffer has unsaved edits, the lines between its first and last edit have no records; a doc comment is looked for only at the end of the line the index gives, the name's, and directly above it, so a declaration whose name is not on its first line (glibc's `extern int` on a line of its own), or with a blank or attribute line between, shows none, a comment above a group of C declarations documents only the first, any `//` comment directly above a declaration counts, a note to maintainers included, the text is read as Markdown, so `<…>` or a pair of `*` outside backticks in a C header's comment may be lost or shown as emphasis and doc tags (`@param`, gtk-doc) show as written, and completion items of locals, `self`, `Self`, module names and keywords get no documentation; a bound method call on a `T` keeps an empty detail, as the checker records no type for its callee.
