# Profiling Cove Programs

Cove has no profiler of its own and needs none. Every build carries debug information that names `.cove` files and lines ([cove.project](build/projects.md#coveproject)), Linux perf samples the program, `cove-perf2cpuprofile` turns perf's text into a `.cpuprofile` file, and VS Code shows it: a table of functions with the Cove names that the build's names file gives, and a time above each sampled line of your source.

## What you need

- Linux perf (Debian and Ubuntu: `linux-tools-generic`), Python 3.9 or later for the converter, and VS Code, whose built-in profile viewer opens `.cpuprofile` files.
- `make PROFILE=release install` installs the converter as `cove-perf2cpuprofile`, beside `cove`. In a clone of the repository it is `tools/perf2cpuprofile.py`.
- On WSL, `/usr/bin/perf` looks for the tools of the running kernel, which no package provides for WSL's kernel, and fails with `WARNING: perf not found for kernel …-microsoft`. Run the perf that `linux-tools-generic` installed, under its versioned directory, instead: `ls /usr/lib/linux-tools*/perf` lists one per installed version, `/usr/lib/linux-tools-<version>/perf`. An alias saves typing the path:

    ```sh
    alias perf="$(ls /usr/lib/linux-tools*/perf | sort -V | tail -n 1)"
    ```

- perf profiles your own programs in user space when `kernel.perf_event_paranoid` is 2 or less. Some distributions set a higher value; `sudo sysctl kernel.perf_event_paranoid=2` lowers it until the next reboot.
- The container image holds the converter and Python 3 but not perf ([Container images](build/container-images.md)): record on your own machine.

## Recording a profile

In a project directory:

```sh
cove build --release
perf record -F 997 --call-graph dwarf -o build/perf.data -- build/release/hello
perf script -F time,ip,sym,dso,srcline --full-source-path -i build/perf.data | cove-perf2cpuprofile > build/hello.cpuprofile
code build/hello.cpuprofile
```

- Profile the release build: it is what ships, and it has debug information too.
- `-F 997` samples 997 times a second, a prime, so that sampling does not fall into step with a periodic timer.
- `--call-graph dwarf` walks the stack through the debug information, since optimized C keeps no frame pointers.
- The program's arguments follow the program, after `--`.
- Record the executable, not `cove run`, which would record the compilers too.
- The files go in `build/`, which the `.gitignore` of `cove init` ignores.
- `dso` names the executable or library of each frame, beside which the converter reads the names file.
- Convert before you edit the source or rebuild: perf reads the lines from the executable, and the converter the names file beside it, both as the recorded build left them.

## Reading it in VS Code

The viewer opens as a table of functions with their own ("self") and total time. Clicking a row opens its file at its line, and VS Code then shows times above the sampled lines of that file (`Clear` removes them). A Cove function's row stands at its definition line and holds that line's own time, and each other line a sample ended on is a row `name:line` below it. A C function's row has no line: each line its samples ended on is a row below it. A flame chart needs the extension *Flame Chart Visualizer for JavaScript Profiles* (`ms-vscode.vscode-js-profile-flame`).

The times are the run's length shared out in proportion to the samples, as `perf report` counts them. The samples of every thread go into one tree.

Each frame's names come from the names file beside the executable or library that holds its code, `<executable>.cove-names`, which every build of a Cove executable writes ([cove.project](build/projects.md#coveproject)). It lists each function and copy under its C name with its Cove name and definition line. A name the file does not list, and every name of a library without one, keeps its C name:

| Symbol in the executable | Shown as | Why |
|---|---|---|
| `geo__Vec__weight` | `geo::Vec::weight` | a method of `impl Vec` in module `geo` |
| `geo__twice__inline__`, `geo__twice__always_inline__` | `geo::twice` | inline copies merge with their function ([spec 7.5](spec/7-5-inlining.md)) |
| `geo__sum` above `geo__sum__va__` | `geo::sum`, twice in a row | a named variadic function's wrapper, then the variant that holds its body ([spec 7.6](spec/7-6-named-variadic-parameters.md)) |
| `box__max__int`, `box__Stack__push__int` | `box::max<int>`, `box::Stack<int>::push` | a generic's copy, with its type arguments |
| `main` | `main::main` | the program's `main` in module `main` |
| `geo__sum.constprop.0` | `geo::sum` | a compiler's clone merges with its function |
| `__GI___qsort_r` | `__GI___qsort_r` | C, in a library without a names file |
| `clib__helper` | `clib__helper` | a C function of the project, which the names file does not list |
| `geo__fib`, built with `--no-debug-info` | `geo::fib`, with no line | the names file lists it; without debug information perf finds no line |

`[unknown]` is time in the kernel, which perf does not name for an unprivileged user.

## Optimized code, debug builds and sanitizers

- Inlined functions still appear as frames of their own, since perf reads the inlining from the debug information. With optimization, a line's code may be moved or merged with another's, so time can land on a neighbouring line.
- The debug profile (`-O0`) profiles code that does not ship; use it only to see unoptimized code line by line.
- Sanitizers slow a program unevenly, so never profile with them. To check a program with them instead, with reports that name `.cove` lines, run `cove run --cflag -fsanitize=address,undefined`. To use them in every debug build, put them in `cove.project`:

    ```toml
    [profile.debug]
    cflags = ["-O0", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    ldflags = ["-fsanitize=address,undefined"]
    ```

    A report reads like `source/main.cove:5:14: runtime error: signed integer overflow: …`: the line is Cove's, the column the generated C's. For tests, see [Testing](build/testing.md#testing).

    AddressSanitizer also reports memory that was never freed, when the program ends. It misses a block when an old copy of its pointer is still somewhere on the stack or in a register, so no report is no proof. `LSAN_OPTIONS=use_stacks=0:use_registers=0 cove run --cflag -fsanitize=address` ignores both and finds those too, but it also reports what `main` still holds in a program that ends by calling `exit`.

## Limits

- `perf script` looks up each address's line through addr2line, which is slow on executables with much debug information: a small Cove program converts 3,832 samples in 0.14 s, but 223 samples of a 33 MB executable took 11 s. A shorter run or a lower `-F` helps.
- DWARF unwinding copies 8 KB of stack per sample, so `perf.data` grows by about 8 MB a second at `-F 997`, and a stack deeper than that copy is cut short; `--call-graph dwarf,65528` copies the most perf allows.
- A C function's row has no line, since perf prints no definition line and the names file lists only Cove's functions. A line that only calls other functions gets no time of its own.
- The converter says on standard error what it could not do: `no frame names its executable` when `perf script` ran without the `dso` field, and `<executable>: no names file …` for an executable with Cove frames but no names file beside it, whose functions then keep their C names.
- Without debug information (`--no-debug-info`, `debug_info = false`), frames keep their Cove names but have no lines; C libraries without debug information have neither.
- `perf report --stdio --sort sym,srcline` gives the same lines as text, with C names.
