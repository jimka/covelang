# Building and debugging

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

The extension adds the commands that load its debugger scripts to every such configuration, so you write nothing else. The scripts need a gdb or LLDB with Python 3.9 or later. A gdb that cannot load its script, one built without Python for instance, stops the launch with gdb's own message. In conditions and the Watch view, `.` works as in Cove: `self.x == 3`, `shape.size` through a pointer.

## What the debugger shows

std's types show their contents instead of their fields:

| Value | Shown as |
|---|---|
| `Str` | `"hello" (len 5)` |
| `String`, short enough to stay inline | `"short" (len 5, inline)` |
| `String` on the heap | `"a longer text…" (len 40, cap 55)` |
| `List<T>`, `SmallList<T, C>` on the heap | `len 6, cap 8`, and the elements, which you can open |
| `SmallList<T, C>` with its elements inline | `len 1, cap 4, inline`, and the elements |
| `Error` | `success`, or `code 2, domain ERRNO` |

A string shows at most 200 bytes and a container its first 1,000 elements. A `Pool<T>` shows its slots through the `List` it holds.

The scripts learn Cove's names from the file every build writes beside the executable, `<executable>.cove-names` ([`debug_info`](../build/projects.md#coveproject)): the Cove name of each C function the program defines, each copy listed under its own C name, and of each instance's struct. A container is found by it, so a `List` of a struct named `ret` shows its elements and the results struct of `List<int>::pop` its fields. With gdb, the call stack shows the Cove names: `geo::Shape::area` for the C function `geo__Shape__area`, `std::string::String::append` for its inline copy, and a copy of a generic function with its type arguments, `std::list::List<int>::push`. gdb looks a frame up in the names file beside the object that holds its code, the executable or a shared library, so a build without debug information shows them too, and a compiler's clone such as `geo__sum.constprop.0` shows as its function, `geo::sum`. A function the file does not list keeps its C name, which is its true symbol: a C program's `a__b` shows as `a__b`, and so does every frame of a binary whose names file was deleted or not copied with it. CodeLLDB shows the C names in the call stack, as LLDB has no hook that renames a frame.

## gdb and LLDB on the command line

Load the scripts yourself, from the repository or from the installed extension (in WSL, `~/.vscode-server/extensions/covelang.cove-0.1.0/debugger/`):

```sh
gdb -ex 'source editors/vscode/debugger/cove_gdb.py' build/debug/hello
lldb -o 'command script import editors/vscode/debugger/cove_lldb.py' build/debug/hello
```

A `source` line with the script's absolute path in `~/.gdbinit` loads it in every gdb session. In gdb, `bt` then shows Cove names and `print` std's values; in LLDB, `frame variable` shows std's values.
