# Adopting Cove

## Adopting Cove file by file

**Keep your build.** Convert one `.c` file to a `.cove` module, generate its C with `cove emit`, and compile the generated files in your existing build. Take a module `geo.cove` with a function that has a C name of your choice and a function with two results:

```cove
// geo.cove
struct Vec2 {
    float x;
    float y;
}

impl Vec2 {
    float length_squared() {
        return self.x * self.x + self.y * self.y;
    }
}

[[export("geo_distance")]]
int distance(int a, int b) {
    return a < b ? b - a : a - b;
}

(int, int) divmod(int a, int b) {
    return a / b, a % b;
}
```

Your C code includes the generated header and calls the functions by their C names ([Calling Cove from C](calling-cove-from-c.md) explains the names):

```c
// main.c
#include <stdio.h>
#include "geo.cove.h"

int main(void) {
    struct geo__divmod__ret qr = geo__divmod(7, 2);
    printf("%d %d %d\n", geo_distance(3, 10), qr._0, qr._1);
    return 0;
}
```

Generate the C, then compile it with your own files. With several modules, run `cove emit` on one that imports the others, directly or not, so that one run writes them all: a run replaces the files the previous run wrote in that directory. The generated C needs C23 and is written for clang's reading of the headers, so compile it with clang 20, `clang -std=c2x -D_DEFAULT_SOURCE`, `-Wno-psabi` if it passes vectors of 32 bytes or more by value without AVX, and the [`-fno-builtin-…` flags Cove passes](../build/compiling.md) if it calls `fmaximum_num` or `fminimum_num`:

```sh
cove emit geo.cove -d build/cove
clang -std=c2x -D_DEFAULT_SOURCE -I build/cove main.c build/cove/*.c -o prog
```

**Move the build to Cove.** When most of the code is Cove, run `cove init` to create a project ([building programs](../build/projects.md#creating-a-project)) and keep the remaining C as a library. A Cove module reaches it through its header, and `link` names the library:

```cove
import c "legacy.h" link "legacy";

export c "legacy.h";
```

Other modules that use the library import that module, which passes the header on with its `export c "legacy.h";` line.

The project's `cove.project` says where the header and the library are:

```toml
[build]
cflags = ["-I../c"]
ldflags = ["-L../c"]
```

**Which to choose.** Keep your build while Cove is a few files among much C, or while another tool owns the build. Move to a project when the Cove modules are the program: `cove build` compiles only the modules that changed, in parallel, and finds the modules and headers for you.

## Reading and debugging the generated C

The generated C carries `#line` directives, so gdb, lldb and compiler errors point at your `.cove` lines. Every build includes the debug information they need, also a release build ([building programs](../build/projects.md#coveproject)). perf shows where a program spends its time, by `.cove` line, through [a converter for VS Code](../profiling.md). `cove emit` writes the C to `build/<profile>/c` in a project, and to `cove-out` or the directory of `-d` for a single file, so you can read exactly what a construct became. See [the commands](../build/commands.md#commands). For VS Code, and for readable std values and Cove names in gdb, see [editors and debugging](../editors.md).
