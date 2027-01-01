# Editors and Debugging

Cove comes with a VS Code extension, in `editors/vscode/` of the repository. It colours `.cove` files and `cove` blocks in Markdown, checks `.cove` files with `cove check` as you type and when you save, unsaved text included, and shows their errors and warnings, formats a file with `cove fmt`, takes you to definitions, implementations and type definitions, also from the examples in doc comments, finds references, highlights a name's occurrences, shows types and doc comments on hover, with links in their examples, lists a file's declarations in the outline and the program's in Go to Symbol in Workspace, shows callers and callees, renames a declaration and its uses across the project, turns a selected expression into a variable and selected statements into a function, puts a variable's initializer in place of its uses, changes a function's parameters with its calls, writes a doc comment's layout, switches between `io::printf` and `printf`, renames and moves modules with their imports, colours names by what they are, shows the imports a file does not use and removes them, sorts the imports, completes members after `.`, a module's names after `::`, import paths and lists after `import`, and names that are not imported yet with their import, shows a function's parameters while you type its call, lets you set breakpoints in `.cove` files, and makes gdb and LLDB show std's types readably and Cove names in the call stack. It has no dependencies and needs no network. Debugging uses the debuggers you already have: the generated C carries `#line` directives, and every build includes debug information ([building programs](build/projects.md#coveproject)), so gdb and LLDB stop on Cove lines.

Each group of the extension's features has a page of its own. Installing the extension, its settings and other editors follow the list.

- [Checking and navigation](editors/checking-and-navigation.md)
    - [Errors and warnings as you type](editors/checking-and-navigation.md#errors-and-warnings-as-you-type)
    - [Quick fixes](editors/checking-and-navigation.md#quick-fixes)
    - [Navigation, hover and colours](editors/checking-and-navigation.md#navigation-hover-and-colours)
    - [Formatting](editors/checking-and-navigation.md#formatting)
- [Refactoring](editors/refactoring.md)
    - [Renaming](editors/refactoring.md#renaming)
    - [Extracting a variable](editors/refactoring.md#extracting-a-variable)
    - [Inlining a variable](editors/refactoring.md#inlining-a-variable)
    - [Extracting a function](editors/refactoring.md#extracting-a-function)
    - [Changing a signature](editors/refactoring.md#changing-a-signature)
    - [Renaming and moving modules](editors/refactoring.md#renaming-and-moving-modules)
    - [Adding missing cases](editors/refactoring.md#adding-missing-cases)
    - [Adding a doc comment](editors/refactoring.md#adding-a-doc-comment)
    - [Writing a name with or without its module](editors/refactoring.md#writing-a-name-with-or-without-its-module)
- [Unused imports and completion](editors/imports-and-completion.md)
    - [Unused imports](editors/imports-and-completion.md#unused-imports)
    - [Sort Imports](editors/imports-and-completion.md#sort-imports)
    - [Completion](editors/imports-and-completion.md#completion)
    - [Parameter hints](editors/imports-and-completion.md#parameter-hints)
- [Building and debugging](editors/debugging.md)
    - [Building from VS Code](editors/debugging.md#building-from-vs-code)
    - [Debugging in VS Code](editors/debugging.md#debugging-in-vs-code)
    - [What the debugger shows](editors/debugging.md#what-the-debugger-shows)
    - [gdb and LLDB on the command line](editors/debugging.md#gdb-and-lldb-on-the-command-line)
- [Limits](editors/limits.md)

## Installing the extension

Build the package in the repository, then install it:

```sh
make vscode                                # writes build/cove.vsix; needs only python3
code --install-extension build/cove.vsix
```

The extension runs where your files and `cove` are. If VS Code runs on Windows with your code in WSL, run both commands in the terminal of a VS Code window connected to WSL, so that the extension is installed in WSL; the Extensions view then lists Cove under "WSL". "Install from VSIX…" in the Extensions view's menu of that window does the same. To update, build and install again; to remove the extension, run `code --uninstall-extension covelang.cove`.

Debugging also needs Microsoft's C/C++ extension (`ms-vscode.cpptools`) with gdb, or CodeLLDB (`vadimcn.vscode-lldb`), installed in the same place.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `cove.path` | `cove` | The `cove` that checks `.cove` files: a name on `PATH` or an absolute path |
| `cove.checkOnSave` | `true` | Check the text of the open `.cove` files 300 ms after an edit and when one is saved, and a file of a project or single file with no index yet when it opens; when off, no check runs and navigation and completion have no index |
| `cove.warnMissingDocs` | `true` | Warn at each function without a doc comment in a file checked alone, outside a project; in a project, [`warn_missing_docs`](build/projects.md#coveproject) in `cove.project` decides |

Point `cove.path` at a release build (`make PROFILE=release`, then `build/release/cove`, or an installed `cove`): the default `build/debug_checked/cove` checks with sanitizers and is about twenty times slower. Take cove and the extension from one checkout: each version of the extension reads one format of the index ([Sections and lines](build/editor-index.md#sections-and-lines)), and at another it says whether cove or the extension is the older.

## Other editors

The VS Code extension is the only one so far. `cove check` works from any editor that can run a command on save and read `path:line:column: severity: message` lines, and the grammar in `editors/vscode/syntaxes/cove.tmLanguage.json` is a TextMate grammar, which several editors read. `cove check --index` prints the same index for any tool ([the editor index](build/editor-index.md#the-editor-index)), and `--unsaved` takes any editor's unsaved text ([checking](build/commands.md#checking)); a thin language server around it is the planned route for other editors.
