# C name warnings

`warn_c_names`, off by default; a C name passed on by an export list is quiet.

## Decisions

C name warnings (user decisions, 2026-11-28): a compile flag turns warnings at each use of a C name on, off by default; a C name that a Cove module passes on by name in an export list (since 2026-12-03; before, an `export import` list) does not warn (std::io's `FILE`, `stdin`, `stdout`, `stderr`, `EOF`, `size_t`, std::types::integer's `int32_t`, `size_t` and the rest), while direct uses of `printf`, `memcpy`, `NULL`, `assert` and `malloc` still warn; names from a module's own `import c` headers warn too (the user's change, 2026-11-28, replacing their exemption the same day, which hid `printf` in a module that imports `stdio.h` itself).

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/c-name-warning.md`): the flag as `[build] warn_c_names` and `--warn-c-names`, with no option to turn the key off; source-root modules only, test files excepted; any quiet path wins; a module's own list counts as its own; `m::name` quiet only when m passes the name on by a list; an own-header C name that an export list names bare is quiet in the module and its importers, by "any quiet path wins" (the user's choice of `plans/export-lines.md`'s recommendation, 2026-12-03), while a header passed on with `export c` adds nothing quiet; `-Werror` applies; the message `'<name>' is a C name, not a Cove declaration (warn_c_names)`.

## Known gaps

- C name warnings: `warn_c_names` follows `Binding::c_name`, so a name Cove leaves to the C compiler unbound (one a header the module cannot see declares, a whole macro argument, one an untyped declaration may declare, and the names the C compiler confirms, builtins and those on lines it skips, spec 2.4), C tags and members, `T::f` on a C typedef, attributes and names in macro expansions do not warn (`gap:places-without-a-warning`; the head of an impl on a C typedef does); a single file in VS Code gets no such warnings, as the extension passes no option.
