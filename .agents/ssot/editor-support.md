# Editor support

One VS Code extension with no dependencies, packaged as a local `.vsix`; debugging through `#line`, no debug adapter.

## Decisions

Editor support (user decisions, 2026-11-26): one VS Code extension with no dependencies (no npm at run or build time) holding the language definition, a generated standalone TextMate grammar (semantic colours later, from the editor index), breakpoints in `.cove` files for cpptools and CodeLLDB, a problem matcher, gdb and LLDB printers for std types and a gdb frame decorator for Cove names; debugging through `#line` with existing debuggers, no debug adapter and no DWARF rewriting; not published, only packaged as a local `.vsix`, with the name `cove` and publisher `covelang` (id `covelang.cove`) kept as placeholders; a saved file of a library (a project without `source/main.cove`) checks the test build, and a library that has nothing to check degrades quietly, documented rather than detected.

## Plan choices

Plan choices, not the user's: `editors/vscode/` and `tools/vscode/`, the grammar generated from the lexer's `KEYWORDS` and committed with a `make test` check, packaging with Python's `zipfile`, `extensionKind` workspace, check on save with `--tests` for a saved test file and each check replacing its target's diagnostics, a failure without a located diagnostic shown once per target until a check succeeds or fails otherwise, the scripts added through debug configuration providers only while the extension is active, printers for `Str`, `String`, `Vec`, `SmallVec` and `Error`.

## Known gaps

- Editor support: the grammar guesses where it cannot resolve (a CamelCase name is a type, a name before `(` a function, a lower-case typedef, a function-like macro or a function pointer may be coloured wrongly); check on save sees saved files only, a library with neither `source/main.cove` nor a test file gets no diagnostics, only cove's message at its first save, a check of the test build replaces the project's program diagnostics and the reverse, and diagnostics of a file outside the workspace stay until the next check of their target; the frame filter cannot tell type arguments from names (`std::vec::Vec::push::int`), and CodeLLDB keeps mangled names; the printers know std's layouts as they are, and `test_vscode.sh` notices a change of layout only where gdb or LLDB is installed; the `Vec` and `SmallVec` printers skip a C name ending in `__ret`, a method's results struct (`std__vec__Vec__pop__int__ret`), so an instance whose last type argument is a struct named `ret` prints as a plain struct; a launch of a C program while the extension is active also gets the scripts, so a C function named `a__b` shows as `a::b`; the problem matcher resolves relative paths against the workspace folder, so a project in a subfolder needs its own `fileLocation`.
