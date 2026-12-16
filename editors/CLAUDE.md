# Editor support

Extends the root `CLAUDE.md` for `editors/` and `tools/vscode/`; the extension's own documentation is `docs/editors.md`.

- `make vscode` writes `build/cove.vsix`, the VS Code extension of `editors/vscode/` (`docs/editors.md`), with Python's standard library and no npm: it regenerates `editors/vscode/syntaxes/cove.tmLanguage.json` from the lexer's `KEYWORDS` (`tools/vscode/gen_grammar.py`, which stops when a keyword has no colour class) when that is stale, then packages it (`tools/vscode/package_vsix.py`). `tests/project/test_vscode.sh` checks that the committed grammar is current, the package, `check.js` with node, and the debugger scripts with gdb and LLDB, skipping what is not installed. A change to the lexer's keywords updates `KEYWORD_CLASSES` and the grammar in the same change, and a change to the fields of `Str`, `String`, `List`, `SmallList` or `Error` updates `editors/vscode/debugger/`.
