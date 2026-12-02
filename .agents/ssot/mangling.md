# Mangling

`__` separators; no `__` in a Cove or `[[export]]` name, a C name may have one; `main` unmangled except in a test build (`<prefix>__main`); one table of every printed C name, tags apart.

## Decisions

Symbols are mangled with `__` separators (`net__http__Request__new`); a name declared in Cove may not contain `__`, nor may an `[[export]]` name (user decision, 2026-11-22), while a name from C may (`__builtin_expect`). `main` is never mangled, except in a test build, where a `main` outside a test file becomes `<prefix>__main` so that tests can call it and reach its module (user decision, 2026-11-23).

## Plan choices

The whole-program check of spec 3.6 covers every C name the generated C defines at file scope, symbols, results structs (`<C name>__ret`), copies and instances, in one table, `Program::printed_names`, with tags apart from other names, as C keeps them: `struct [[export("thing")]] Thing` beside `[[export("thing")]] int thing;` passes (`plans/implemented/c-side-clashes.md`, 2026-12-02).
