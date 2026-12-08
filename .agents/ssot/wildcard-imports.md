# Wildcard imports

`{ * }` binds every name of the module and its re-exports, statics and names starting with `_` excluded; the module's own and listed names hide a `*` name silently; two `*` names clash only where used.

## Decisions

Wildcard imports (user decisions, 2026-11-27): `import a::b { * };` binds unqualified what `b::name` names for every name of `a::b` and its re-exports, statics excluded, as if each were listed (spec 2.5); a declaration of the module or a name another import lists, Cove or C, hides a `*` name silently, and two `*` names clash only where used (the soft rule, over one where every clash is an error at the import). The plan's other choices, which the user approved as written (`plans/implemented/wildcard-imports.md`): `*` alone in its list and not after `import c`; `import a::b { * };` with `export a::b;` (since 2026-12-03; before, `export import a::b { * };`), a whole re-export that also binds `*`.

Names starting with `_` (user decision, 2026-12-06, "go with the recommendations", `plans/implemented/std-internal-names.md`): `*` brings no name starting with `_`, as it brings no static; `m::_name` and a list still reach one (spec 2.2, 2.5).
