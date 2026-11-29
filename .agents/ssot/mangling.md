# Mangling

`__` separators; no `__` in a Cove or `[[export]]` name, a C name may have one; `main` unmangled except in a test build (`<prefix>__main`).

## Decisions

Symbols are mangled with `__` separators (`net__http__Request__new`); a name declared in Cove may not contain `__`, nor may an `[[export]]` name (user decision, 2026-11-22), while a name from C may (`__builtin_expect`). `main` is never mangled, except in a test build, where a `main` outside a test file becomes `<prefix>__main` so that tests can call it and reach its module (user decision, 2026-11-23).
