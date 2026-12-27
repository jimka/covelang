# Import lists

`import a::b { n as z };` renames, no `from … import`; a list may name C names, never renamed; a `__` C name only through `import c "h" { __foo };`.

## Decisions

Renaming an imported name uses the brace list: `import a::b { n as z };` binds `b::n` unqualified as `z` only, and `z` stands for it wherever the listed name could (spec 2.5). There is no `from … import` form. A list may also name a C name or macro the module exposes, which it checks but does not bind, since the file sees it already, and which cannot be renamed; a C name starting with `__` cannot be listed, as no listed name may contain `__`, and `import c "h" { __foo };` makes one visible (user decisions, 2026-11-19). A C header's list may also name a typedef clang declares itself, from any `import c` line, as no header declares it (user decision, 2026-12-17, [c-headers.md](c-headers.md)).

## Known gaps

- Importing the same module twice in one file is an error (`gap:module-imported-twice`), a scaffold choice the spec does not cover.
