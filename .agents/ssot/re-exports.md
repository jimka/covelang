# Re-exports

`export import` passes on a module whole or a list; `m::name` searches by depth like `compose`; `as` and empty lists are errors.

## Decisions

Re-exports (spec 2.2, 2.5, 3.5): `export import a::b;` passes the whole module on. Importers of the re-exporting module `m` reach its declarations as `m::name`, can call its impls' functions, and see its C names unqualified and as `m::name`; re-exports chain (user decisions, 2026-11-18). `m::name` searches by depth like `compose`: m's own declaration, then its re-exports, shallowest first, a same-depth clash an error on use, a module reached twice counted once. `export` is a keyword only before `import`; `export import a::b { n };` re-exports only the listed names, Cove declarations or C names `a::b` exposes, which also bind in the re-exporting file as a plain list's do; impls still pass on whole; `as` on the module or in the list, an empty list and `export import c` are errors (user decisions, 2026-11-18 and 2026-11-19).

## Known gaps

- `m::name` for a C name prints as `name`, which a local of that name captures in the generated C.
