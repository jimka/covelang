# Re-exports

`export` lines after the imports pass on a module (`export a::b;`), a header (`export c "h";`) or names (`export { n, m::k }`); an export line imports nothing; `m::name` searches by depth like `compose`; `import c` is private.

## Decisions

Export lines (spec 2.1, 2.2, 2.4; user decisions, 2026-12-03; `research/export-lines.md`, `plans/implemented/export-lines.md`): re-exports move to lines of their own, `export { a, b };` naming what a module passes on, while `import` lines only say what the module uses; a whole module is passed on by its full module path, `export std::types::integer;`, not by the name its import binds; a whole C header with `export c "zlib.h";`; export lines stand after the imports, before anything else; a listed name passes on its source module's impls whole; a module's own non-`static` declarations stay exported by default, so export lines name only what comes from elsewhere; `import c "h";` is private to its module, its names visible to importers only through `export c "h";` or a name in `export { … }`, which replaces spec 2.2's "second exception". The user also chose, the same day, each recommendation of the plan's questions: an export line imports nothing, it names an import line of its file; `export` is a reserved keyword, replacing the 2026-11-18 decision that it is one only before `import`; a bare entry is a name an import list of the file binds by its own name or a C name of the file's own headers, any other written `m::n`; a name listed twice, or also passed on whole, is no error; an own-header C name listed bare is quiet under `warn_c_names`, in the module and its importers. These replace, of the decisions of 2026-11-18 and 2026-11-19 below, the `export import` form, its list that both bound and passed on names, `export` as a keyword only before `import`, and `export import c` as an error.

Kept from the earlier decisions (spec 2.2, 2.5, 3.5; user decisions, 2026-11-18 and 2026-11-19): what a whole re-export passes on: the module's declarations as `m::name`, its impls' functions, and its C names unqualified and as `m::name`; passing on chains; `m::name` searches by depth like `compose`: m's own declaration, then what it passes on, shallowest first, a same-depth clash an error on use, a module reached twice counted once; a passed-on name cannot be renamed, and an empty list is an error.

`m::name` hidden by a local (user decision, 2026-12-25): `m::name` for a C name prints as `name`, so where the generated C would read a local of that name it is an error that names the local, and the generated C renames nothing.

## Plan choices

Not the user's; open to change (`plans/implemented/export-lines.md`).

- Where a local hides the C name a path prints, `m::name`'s or a Cove symbol's `[[export]]` name (plans `silent-wrong-results`, 2026-12-25, and `small-review-fixes`, 2026-12-26): the error stands where the printed name would mean the local, a parameter, a block-scope typedef or enumerator included. In an argument of a macro call that itself declares `name` (`MacroAnswer::declares`), `m::name` is always an error, whatever order C reads the two in, so `DECLARE_AFTER(m::limit, limit)`, which C reads right, is one too: renaming the declared name always works (plan choice, pending user review). Not chosen: asking libclang which of the two each place reads, by rewriting the call into valid C, as each macro form needed another stand-in. Accepted are a macro's name, which the preprocessor replaces first; a name that only a macro's expansion reaches; a local declared `extern` in the block, also by a macro call, or a function's block-scope declaration, the same C object; a parameter's default, printed as its value; a type argument, printed as part of the copy's name; a tag, but for a struct, union or enum, which only a tag hides; and a type parameter.
- An export line is attached to the import line it names by the text of the file alone, in the import pre-pass, which marks that line passed on whole (`Import::passes_whole`) or for a name (`Import::passed_names`); everything downstream reads `Import::passes_on`, as it read `export import`. `export c` takes no `link` or `pkg`.
- `[[export]]` is unchanged: an attribute name may be a keyword.
- A path after `export` always names a module; `export a::b::n;` with `a::b` imported is an error that shows `export { b::n };`.
- The errors and their texts: the plan's `### The errors and their texts`; each says what to write. The user accepted, on 2026-12-04, the size these fix-it texts cost the scanner (about 405 added code lines in `src/` against the plan's 320).
- A wrapper's API may use a C type of a header it does not pass on: importers hold such a value with `auto`, and spelling the type warns as for any name the module cannot see.
- `export import …` is an error giving the import line and the export line to write (`legacy_export`); during the migration the same function lowered it.

## Known gaps

- An `[[export]]`ed method called through `.`, or by an operator, where a local has its C name: only the checker knows the method and only the resolver the locals, so the C compiler reports the call, `called object type 'int' is not a function`, or, for a local that can be called, calls that (plan `small-review-fixes`). `Tr::m(p)` alike.
