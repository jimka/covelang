# Editors and Debugging

Cove comes with a VS Code extension, in `editors/vscode/` of the repository. It colours `.cove` files and `cove` blocks in Markdown, checks each `.cove` file you save with `cove check` and shows its errors and warnings, takes you to definitions, finds references, shows types on hover, lists a file's declarations in the outline and colours names by what they are, completes members after `.` and a module's names after `::`, lets you set breakpoints in `.cove` files, and makes gdb and LLDB show std's types readably and Cove names in the call stack. It has no dependencies and needs no network. Debugging uses the debuggers you already have: the generated C carries `#line` directives, and every build includes debug information ([building programs](build.md#coveproject)), so gdb and LLDB stop on Cove lines.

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
| `cove.path` | `cove` | The `cove` that checks saved files: a name on `PATH` or an absolute path |
| `cove.checkOnSave` | `true` | Check each `.cove` file when it is saved, and a file of a project or single file with no index yet when it opens; when off, no check runs and navigation and completion have no index |

Point `cove.path` at a release build (`make PROFILE=release`, then `build/release/cove`, or an installed `cove`): the default `build/debug_checked/cove` checks with sanitizers and is about twenty times slower.

## Errors and warnings on save

When you save a `.cove` file, the extension runs [`cove check`](build.md#checking) and shows what it reports in the editor and in the Problems view. Which check runs depends on the file:

| Saved file | Runs, in |
|---|---|
| a file under `source/` of a project | `cove check --index`, in the project directory |
| a test file, `source/…/name_test.cove` | `cove check --tests --index`, in the project directory |
| a file under `source/` of a library, a project without `source/main.cove` | `cove check --tests --index`, in the project directory |
| any other `.cove` file | `cove check --index name.cove`, in the file's directory |

The extension adds `--index`, and keeps the index the check prints for navigation (see below).

Each check replaces what the last check of the same project, or of the same single file, reported. So after you save a test file you see the errors of the test build, and after you save another file those of the program. `cove check` reads files as saved, so unsaved changes in other files are not seen. A check that cannot run, such as one with a `cove` older than the `check` command, shows a message instead, once: later saves that fail the same way stay quiet. So a library with neither `source/main.cove` nor a test file, where cove has nothing to check, shows cove's message at the first save and no diagnostics until it has one of them.

Checks run only in a workspace you trust, since `cove check` runs pkg-config and passes your project's C flags to libclang.

## Navigation, hover and colours

The extension answers go to definition (F12, or Ctrl+click), hover, Find All References (Shift+F12), the outline (the Outline view and Ctrl+Shift+O) and semantic colours from the index of the last check ([the editor index](build.md#the-editor-index)). The first time you open a file of a project or a single file, the extension checks it, so these work before your first save.

| Feature | What it gives |
|---|---|
| Go to definition | the declaration of a variable, parameter, field, function, method, type, trait or module, also one in std, and for a C name its declaration in the header |
| Hover | the declaration's line, and for a variable, parameter, field, enum constant or macro its type, as cove's messages spell it |
| Find All References | every use of the same declaration in the program, or in the test build for a test file |
| Outline | the file's declarations at file scope and the functions of its impls, each with its impl |
| Semantic colours | each name coloured by what it is, which corrects the grammar's guesses about lower-case typedefs, function pointers and macros |

The index follows your files as saved. While a file has unsaved changes, the lines above and below those you changed since the last save keep their navigation and colours; the changed lines have none, and show the grammar's colours, until you save. A check that stops before name resolution, as after a syntax error outside a function body, keeps the last index. The program's index and the test build's are kept apart, and a test file uses the test build's. Install the extension and `cove` from the same checkout: an older `cove` rejects `--index`, and every save then shows its usage text.

## Completion

After `.`, the extension offers the fields and methods of the value before it, through pointers at any depth and through composed structs; a field shows its type and a method its declaration. After `m::`, it offers every name `m::name` reaches: m's declarations, what it passes on with `export import`, and the C names and macros it exposes, statics too in a test file. Both come from the last check's index ([the editor index](build.md#the-editor-index)).

The line you are typing has no index yet, so the extension takes the value's type from the nearest line above, unchanged since the last save, that names a variable, parameter, function or macro of that name, and follows the fields, method calls and subscripts after it: `shape.base.`, `list.first().`, `points[i].`. Methods are offered only when the file can call them: their impl is in the file's own module, in a module it imports, or in one that an imported module passes on with `export import` ([spec 3.5](spec.md#35-impls-across-modules)); this holds for promoted methods too. Names that start with `_`, private by convention, are offered only in the file that declares them, as members and after `m::`; a C name after `m::` is offered as cove resolves it, so `__foo` appears when an `import c` lists it. When the type is not known, VS Code's own word suggestions remain.

Completion misses a value declared since the last save, an expression that does not start with a name, such as a cast or `(p).`, members reached through `->`, a call of a function-like macro or a function pointer, a type parameter `T`, and what a generic struct's method returns, as in `v.at(0).`. A name declared in two functions takes the type of the nearest mention above the cursor.

## Building from VS Code

The extension defines the problem matcher `$cove`, which reads cove's errors and those of the C compiler, so a task's errors appear in the Problems view. A build task in `.vscode/tasks.json`:

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "cove build",
      "type": "shell",
      "command": "cove build",
      "problemMatcher": "$cove",
      "group": { "kind": "build", "isDefault": true }
    }
  ]
}
```

The matcher reads paths relative to the workspace folder, which is where they are when the project is the folder you opened. A C compiler's error carries the column of the generated C, not of your line.

## Debugging in VS Code

Click in the gutter of a `.cove` file to set a breakpoint, as in C. A launch configuration in `.vscode/launch.json` starts the program that `cove build` writes, `build/debug/<name>`, `<name>` being the project's name in `cove.project`. One configuration for the C/C++ extension with gdb, and one for CodeLLDB:

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Debug with gdb",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "MIMode": "gdb",
      "preLaunchTask": "cove build"
    },
    {
      "name": "Debug with CodeLLDB",
      "type": "lldb",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "preLaunchTask": "cove build"
    }
  ]
}
```

The extension adds the commands that load its debugger scripts to every such configuration, so you write nothing else. In conditions and the Watch view, `.` works as in Cove: `self.x == 3`, `shape.size` through a pointer.

## What the debugger shows

std's types show their contents instead of their fields:

| Value | Shown as |
|---|---|
| `Str` | `"hello" (len 5)` |
| `String`, short enough to stay inline | `"short" (len 5, inline)` |
| `String` on the heap | `"a longer text…" (len 40, cap 55)` |
| `Vec<T>`, `SmallVec<T, C>` | `len 6, cap 8`, and the elements, which you can open |
| `Error` | `success`, or `code 2, domain ERRNO` |

A string shows at most 200 bytes and a container its first 1,000 elements. A `Pool<T>` shows its slots through the `Vec` it holds.

With gdb, the call stack shows Cove names: `geo::Shape::area` for the C function `geo__Shape__area`, and `std::string::String::append` for its inline copy. A copy of a generic function shows its type arguments as further names, `std::vec::Vec::push::int`. CodeLLDB shows the C names.

## gdb and LLDB on the command line

Load the scripts yourself, from the repository or from the installed extension (in WSL, `~/.vscode-server/extensions/covelang.cove-0.1.0/debugger/`):

```sh
gdb -ex 'source editors/vscode/debugger/cove_gdb.py' build/debug/hello
lldb -o 'command script import editors/vscode/debugger/cove_lldb.py' build/debug/hello
```

A `source` line with the script's absolute path in `~/.gdbinit` loads it in every gdb session. In gdb, `bt` then shows Cove names and `print` std's values; in LLDB, `frame variable` shows std's values.

## Limits

- A method call is not debugger syntax: `v.sum()` does not evaluate, while the C function does, `geo__Vec2__sum(&v)`.
- A promoted member needs the composed field's path: `circle.base.id`, not `circle.id`.
- `??` and `?.` are not debugger syntax, and the temporaries they and multiple return values use show among the locals as `cove_…__`.
- C macros cannot be evaluated.
- Only the types in the table above have printers; others show their fields.
- The colours come from a grammar, which guesses where it would need to resolve names: a CamelCase name is coloured as a type and a name before `(` as a function, so a lower-case typedef, a function-like macro or a function pointer can get the wrong colour. Semantic colours correct this once a check has indexed the file.
- Navigation misses what the index leaves out ([the editor index](build.md#the-editor-index)), such as the module in `io::printf` for a C function, and references of a trait's method declaration find none, since each call points to the impl it calls.

## Other editors

The VS Code extension is the only one so far. `cove check` works from any editor that can run a command on save and read `path:line:column: severity: message` lines, and the grammar in `editors/vscode/syntaxes/cove.tmLanguage.json` is a TextMate grammar, which several editors read. `cove check --index` prints the same index for any tool ([the editor index](build.md#the-editor-index)); a thin language server around it is the planned route for other editors.
