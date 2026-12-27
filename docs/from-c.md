# From C to Cove

This guide is for C programmers who bring existing code over. What stays the same: the ABI, the layout of your structs, your headers, your libraries and your C compiler, since Cove compiles to plain C. You can adopt it one file at a time, and C and Cove call each other in both directions. To learn the language itself, read [the tour](tour.md); to see why each feature is shaped as it is, read [the design rationale](rationale.md).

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

Your C code includes the generated header and calls the functions by their C names ([Calling Cove from C](#calling-cove-from-c) explains the names):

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

Generate the C, then compile it with your own files. With several modules, run `cove emit` on one that imports the others, directly or not, so that one run writes them all: a run replaces the files the previous run wrote in that directory. The generated C needs C23 and is written for clang's reading of the headers, so compile it with clang 20, `clang -std=c2x -D_DEFAULT_SOURCE`, `-Wno-psabi` if it passes vectors of 32 bytes or more by value without AVX, and the [`-fno-builtin-…` flags Cove passes](build/compiling.md) if it calls `fmaximum_num` or `fminimum_num`:

```sh
cove emit geo.cove -d build/cove
clang -std=c2x -D_DEFAULT_SOURCE -I build/cove main.c build/cove/*.c -o prog
```

**Move the build to Cove.** When most of the code is Cove, run `cove init` to create a project ([building programs](build/projects.md#creating-a-project)) and keep the remaining C as a library. A Cove module reaches it through its header, and `link` names the library:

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

## Calling C from Cove

`import c "header.h";` reads a header and makes its functions, types and macros usable unqualified and unchanged. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor). The details a C programmer meets first:

- **Visibility.** In your own modules a header makes visible what it declares itself, not what the headers it includes declare, so `import c "stdio.h";` gives `printf` and `FILE` but not `size_t`. Import `stddef.h`, or `std::libc`, for that. `c_visibility = "transitive"` in `cove.project` gives C's meaning back. A module's headers are its own: `export c "header.h";` after its imports passes one on to the modules that import it. A name from another module's header that it does not pass on, or from a header two imports away, still works, typed, with a warning that says what to write.
- **Names starting with `__`** are left out, since C reserves them for the implementation. List one to expose it: `import c "lw.h" { __lw_word };`. Any `import c` line may also list a type name that clang declares itself, which no header declares: `import c "stdarg.h" { __builtin_va_list };`.
- **Qualified C names.** With `import std::libc;`, `libc::remove(path)` reaches C's `remove` even where a Cove function of that name hides it. A local variable or parameter named `remove` there is an error: rename it.
- **Macros** are used as in C. An object-like macro that stands for a value has that value's type, so `INT_MAX` is an `int` and `stdout` a `FILE *`, and `.` auto-derefs it. Macros that take a type or expand to a string work too: `va_arg(args, int)`, `offsetof(Circle, base.x)`, `printf("%" PRId64 "\n", n)`. A function-like macro's call is what C makes of it: a type, as `VEC(int) *p`, a statement, which may declare, as `DECLARE_COUNTER(hits);`, or have no value, as `FD_ZERO(&set);`, or a value of the type C gives it, so `.` auto-derefs `FIRST(nodes).value`. Its arguments are counted as the C preprocessor splits them and checked by how the macro uses each: a value or a type as any argument, `offsetof`'s member against the struct's members, and one it stringizes, pastes or drops, as `assert`'s under `NDEBUG`, not at all. A local, parameter, label or field named like a macro of the module's C file is an error rather than silently replaced. `#if` around declarations works as in C, decided by the build's compiler. A header's macro that expands to a type, `#define u8 unsigned char`, is a type name.
- **One meaning per name.** As in C, a macro replaces a name in every line after it. A module's C file holds the headers of the modules it imports, so a private header there can change what a name means here. Cove gives the name the type and value that the C has, and warns where the source does not show it: `'limit' reads the macro in 'a.h', which module 'a' brings, not the declaration in 'limit.h'`. The same warning comes where two imports read one header differently ([Macros by place](rationale/macros-by-place.md)).
- **No macros of your own.** A Cove file has no `#define`, `#undef` or `#pragma push_macro`: write a constant as `constexpr` or an `enum`, a function-like macro as an `inline` function or a generic, a type as a `typedef`. A feature-test or configuration macro, as `_GNU_SOURCE` or `STB_IMAGE_IMPLEMENTATION`, goes in `cflags` as `-D_GNU_SOURCE`, so that it reaches the headers too; a macro that has to stay a macro goes in a C header you bring in with `import c`.
- **Names and calls are checked.** A name nothing declares, and a call with the wrong number of arguments, are errors from `cove check`, before the C compiler sees them; a builtin such as `__builtin_expect` is accepted, since the C compiler is asked about names no header declares, and one named but not called, as `__builtin_trap;`, is an error, as in C. A function of the C library called without its header, as `memcpy`, is not declared either, and the error's note gives the line to write, `import c "string.h";`.
- **Libraries.** `import c "zlib.h" link "z";` also links the library, so a module holding that line and `export c "zlib.h";` is all its users need to import. `import c "png.h" pkg "libpng";` takes the compile and link flags from pkg-config, or from a `[pkg.libpng]` table in `cove.project` ([packages](build/projects.md#packages)); `pkg "libpng >= 1.6"` also requires a version, which pkg-config checks. A module that holds only such a line and its `export c` line is a binding module for a C library.
- **Methods on C structs.** An `impl` block can attach to a struct from a header, and `compose` can take one ([the tour](tour.md#7-working-with-c), [spec 3.7](spec/3-impl-blocks-and-traits.md#37-impls-on-c-structs)).
- **Finding the C you still use.** `warn_c_names = true` in `cove.project`, or `--warn-c-names`, warns at each C name your modules use, their own headers' names included, except those a module passes on by an export list, such as std::io's `FILE` ([cove.project](build/projects.md#coveproject)).

## Calling Cove from C

Each module produces a generated header named by its C prefix (`geo.cove.h`, and `util__mathx.cove.h` for `util::mathx`) and a `.c` file when it has something to compile: a module that only declares types gets none. Each module's type definitions are in the types header of its import cycle, `geo.types.cove.h`, which its header includes with the C headers its code needs, so a C file can include one module header alone. C code includes the header and calls the mangled names ([spec 3.6](spec/3-impl-blocks-and-traits.md#36-symbol-names)):

| Cove | C name |
|---|---|
| `divmod` in module `geo` | `geo__divmod` |
| `struct Vec2` in module `geo` | `struct geo__Vec2` |
| method `length_squared` in `impl Vec2`, module `geo` | `geo__Vec2__length_squared(struct geo__Vec2 *self)` |
| `area` in `impl Measure for Circle`, module `geo` | `geo__Circle__geo__Measure__area` |
| `squared` in `impl int`, module `geo` | `geo__int__squared(int *self)` |
| `Stack<int>`, generic struct `Stack` in module `geo` | `struct geo__Stack__int` |

- **`self` is the first argument**, as a pointer to the struct: `geo__Vec2__length_squared(&v)`.
- **`[[export("c_name")]]`** gives a function or method a C name of your choice, so existing C callers keep their names:

```cove
impl Vec2 {
    [[export("vec2_norm1")]]
    float norm1() {
        return self.x + self.y;
    }
}
```

```c
// legacy.c
#include "geo.cove.h" // generated by cove

float diagonal(void) {
    struct geo__Vec2 v = { 3, 4 };
    return vec2_norm1(&v);   // self is the first argument
}
```

Cove code being ported may keep calling `vec2_norm1(&v)`: the name stands for the method, and the call is checked as `v.norm1()` is, its arguments, their count and its result ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)).

- **Generics.** Each instance of a generic struct is a struct, `struct <name>__<arguments>`, defined in each generated header that spells it; `[[export("vec")]]` after `struct` makes `Vec<int>` `struct vec__int` for C code. A generic function's copies are `static` in each Cove module, so C code cannot call them ([spec 8.5](spec/8-generics.md#85-lowering)).
- **Several results.** A function with a return type list returns a struct `struct <name>__ret` with the fields `_0`, `_1`, and so on, as `geo__divmod` does above.
- **Variable arguments.** A function defined with `...args` also gets a variant `<name>__va__` that takes a `va_list`, which C code may call with a `va_list` of its own ([spec 7.6](spec/7-6-named-variadic-parameters.md)).
- **`inline` functions** stay callable under their own name from C.

Rules: [spec 3.6](spec/3-impl-blocks-and-traits.md#36-symbol-names), [spec 7.4](spec/7-4-lowering.md).

## C that Cove rejects

Cove holds a fixed list of C23 ([the rationale](rationale/supported-c.md) explains why, and [the syntax changes](rationale/syntax-changes.md) the rest); the forms ported C meets most:

| C you have | Write in Cove | Rule |
|---|---|---|
| An identifier named `import`, `impl`, `trait`, `compose`, `defer`, `self`, `Self`, `atomic`, `complex` or `bitint` | Rename it | [spec 7.1](spec/7-1-supported-c.md) |
| `struct A { … } a;` | `struct A { … }` and a separate `A a;` | [spec 7.2](spec/7-2-definitions-end-at-the-closing-brace.md) |
| `int a, b;` or `float x, y;` as members | One declaration per name | [spec 7.3](spec/7-3-one-declarator-per-declaration.md) |
| `for (int i = 0, j = n; …)` | Declare `j` before the loop | [spec 7.3](spec/7-3-one-declarator-per-declaration.md) |
| `typedef int A, *B;` | One `typedef` per name | [spec 7.3](spec/7-3-one-declarator-per-declaration.md) |
| A declared name containing `__` | Rename it; names from C headers are unaffected | [spec 7.1](spec/7-1-supported-c.md) |
| `typedef unsigned __int128 uint128_t;`, or an identifier named `int128_t` or `uint128_t` | Delete the typedef, since both names are built in; rename the identifier | [spec 7.10](spec/7-10-128-bit-integers.md) |
| `__attribute__((cold))` and other GNU attributes | `[[gnu::cold]]` | [spec 7.1](spec/7-1-supported-c.md) |
| A union declared `__attribute__((transparent_union))` and the functions that take it | Both in a C header, brought in with `import c`; a Cove call passes a value of any member's type, as in C | [spec 7.1](spec/7-1-supported-c.md) |
| `_Generic(x, int: f, double: g)(x)` | The function for the type, or a generic function | [spec 7.1](spec/7-1-supported-c.md) |
| `int n = len; char buf[n];`, a variable-length array, or a parameter `int a[n]` | A constant length or an allocation; a pointer parameter, `int *a` | [spec 7.1](spec/7-1-supported-c.md) |
| `register int i;` | `int i;` | [spec 7.1](spec/7-1-supported-c.md) |
| `int f(int);` before `int f(int x) { … }` | Delete the prototype: a name may be used before its declaration | [spec 7.1](spec/7-1-supported-c.md) |
| `_Noreturn void die(void);` | `[[noreturn]] void die(void);` | [spec 7.1](spec/7-1-supported-c.md) |
| `_Bool`, `_Static_assert`, `_Alignas` and the other C11 spellings | `bool`, `static_assert`, `alignas` | [spec 7.1](spec/7-1-supported-c.md) |
| `_Atomic int`, `double _Complex`, `_BitInt(24)` | `atomic int`, `double complex`, `bitint(24)`; C headers keep C's spelling | [spec 7.1](spec/7-1-supported-c.md) |
| `__typeof__(x)`, `__inline__` and the other GCC spellings | `typeof(x)`, `inline` | [spec 7.1](spec/7-1-supported-c.md) |
| `({ … })`, `case 1 ... 3:`, `a ?: b` and the other GNU forms | An `inline` function, one `case` each, `a ? a : b` | [spec 7.1](spec/7-1-supported-c.md) |
| `#line 10 "x.c"` | Nothing: Cove writes the `#line` directives itself | [spec 7.1](spec/7-1-supported-c.md) |
| `#pragma pack(1)` before a struct | `[[gnu::packed]]` on the struct; a `#pragma` stays only inside a function body | [spec 7.1](spec/7-1-supported-c.md) |
| `typedef float v4 __attribute__((vector_size(16)));` | `typedef float v4 [[gnu::vector_size(16)]];`, or `float<4>` (`typedef float<4> Vec4;` for a name) | [spec 7.11](spec/7-11-vector-types.md) |
| A vector `a == b` used as a lane mask | `(a <= b) & (a >= b)`; `==` gives one `bool` | [spec 7.11](spec/7-11-vector-types.md) |
| `free(p)` with a `const char *p`, or another pointer conversion that drops `const` or `volatile` | `free((void *)p)`: only a cast drops a qualifier; or add the qualifier to the pointer that takes the value | [spec 7.1](spec/7-1-supported-c.md) |
| `p == 0xB8000` or `on ? p : 5`, a pointer beside an integer; `s == b` with a `char *s` and an `unsigned char *b`, pointers to different types | Cast one first: `p == (uint16_t *)0xB8000`, `s == (char *)b`; `p == 0`, and `==` with a `void *`, stay | [spec 7.1](spec/7-1-supported-c.md) |
| Vectors of different lane types in one operator: `v + n` with `float` and `int` lanes, `n & u` with `int` and `unsigned` lanes | A cast keeps the bits, `v + (float<4>)n`; `__builtin_convertvector(n, float<4>)` converts the values | [spec 7.11](spec/7-11-vector-types.md) |
| A call that ignores a result | Use it, cast it to `(void)`, or mark the function `[[discardable]]` | [spec 6.1](spec/6-return-values.md#61-must-use-results) |
| A file with CRLF line endings | Convert it to LF | [spec 7.1](spec/7-1-supported-c.md) |
| `(alignas(16) int[4]){ … }`, a compound literal with an alignment | A declared object, `alignas(16) int a[4] = { … };` | [spec 7.1](spec/7-1-supported-c.md) |
| A typedef and a struct tag with the same name but different types | Rename one | [spec 7.1](spec/7-1-supported-c.md) |
| `struct Outer o = { "one", 1, 2 };`, a brace list that leaves out a nested struct's, union's or array's braces | Braces for each nested aggregate, `{ { "one", 1 }, 2 }`, which the error shows; `{0}` and `{}` stay | [spec 5.5](spec/5-composition.md#55-initializers) |
| `#include "geo.cove"`, `#include <stdio.h>`, or an `#include` anywhere, such as an X-macro list in a body | `import geo;`, `import c "stdio.h";` at the top; a list macro in a header, expanded in the body; an include under `#ifdef` in a C header of your own, imported | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define LIMIT 64` | `constexpr int LIMIT = 64;`, or an `enum` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define MAX(a, b) ((a) > (b) ? (a) : (b))` | An `inline` function, or a generic for several types | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define u8 unsigned char` | `typedef unsigned char u8;` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define _GNU_SOURCE` at the top of the file, or another feature-test or configuration macro | `-D_GNU_SOURCE` in `cflags` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define _DEFAULT_SOURCE` or `#define _POSIX_C_SOURCE 200809L` at the top of the file | Nothing: Cove passes `-D_DEFAULT_SOURCE` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| A macro that has to stay a macro, an `#undef`, or `#pragma push_macro` and `pop_macro` | The same lines in a C header, brought in with `import c` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `q.at(1)`, a member call that a header's function-like macro replaces, as `#define at(i) v[i]` | What the macro expands to, `q.v[1]`; or `(q.at)(1)` for a member `at` the macro hides | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) |

[Spec 7.1](spec/7-1-supported-c.md) lists the C a Cove file holds, and [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) the rules for C headers.

## C patterns and their Cove form

| In C | In Cove | Why |
| --- | --- | --- |
| `#include "geo.h"` | `import geo;` | [Modules](rationale/modules.md) |
| `#include "geo.h"` and geo's names used without a prefix | `import geo { * };` | [Modules](rationale/modules.md) |
| `#include <stdio.h>` | `import c "stdio.h";` | [C headers](rationale/c-headers.md) |
| `#ifdef _WIN32` around `#include <windows.h>` | The condition and the include in a C header of your own, `import c "platform.h";` | [Supported C](rationale/supported-c.md) |
| `_Generic` over a value's type | A generic function | [Supported C](rationale/supported-c.md) |
| An undeclared name or a wrong argument count, found by the C compiler at the build | Found by `cove check`, and shown in the editor as you type | [Checked names and calls](rationale/checked-names-and-calls.md) |
| An X-macro list, `#include "ops.def"` inside a body with `X` defined around it | A list macro in a header, `#define OPS(X) X(1) X(2)`, expanded in the body as `OPS(CASE)`; an `#include` is an error | [Supported C](rationale/supported-c.md) |
| `#include <stdio.h>`, `<stdlib.h>`, `<string.h>` … | `import std::libc;` | [The standard library](rationale/the-standard-library.md) |
| `#include <string.h>` alone | `import std::libc::string;` | [The standard library](rationale/the-standard-library.md) |
| `#include <stdint.h>` and `<limits.h>` for `int32_t` and `INT32_MAX` | `import std::types;` | [The standard library](rationale/the-standard-library.md) |
| A macro that expands to a type, `VEC(int) *p = make();` | The same: `p` is a `struct vec_int *`, and `p.n` is `p->n` | [Macro calls](rationale/macro-calls.md) |
| A macro as an initializer or an array's length, `struct in6_addr a = IN6ADDR_ANY_INIT;`, `char b[CMSG_SPACE(sizeof(int))];` | The same | [Macro calls](rationale/macro-calls.md) |
| `char b[K];` with `static const int k = 5;` and `#define K k` in a header, a variable-length array in C | The same line, an array of the fixed length 5 | [Supported C](rationale/supported-c.md) |
| A statement macro that declares, `DECLARE_COUNTER(hits);` | The same: `hits` is declared, typed, as is a typedef, an enumerator or a tag | [Macro calls](rationale/macro-calls.md) |
| A loop macro, `LIST_FOREACH(p, &list, link) { … }` | The same, `defer` in its body included; a macro that ends in `if (…)` or `switch (…)` takes no body: write the `if` in Cove | [Macro calls](rationale/macro-calls.md#loop-macros) |
| `MAX(a)`, or a misspelt member in `offsetof(struct Pair, c)`, found by the C compiler at the build | Found by `cove check`, by how the macro uses each argument | [Checked macro calls](rationale/checked-macro-calls.md) |
| A local named like a header's macro, `int limit = 0;` beside `#define limit 4`, silently replaced | An error naming the header that defines the macro | [Checked macro calls](rationale/checked-macro-calls.md) |
| `#define` constants, function-like macros and type macros in a `.c` file | `constexpr` or an `enum`, an `inline` function or a generic, a `typedef`; a macro that has to stay one in a C header | [No macros of your own](rationale/no-macros-of-your-own.md) |
| A macro a later header `#undef`s or defines again, which an earlier header's macro uses | Each use read, typed and checked with the definition the headers leave; copies and headers keep their module's | [Macros by place](rationale/macros-by-place.md) |
| A struct in a header that a configuration macro lays out, `#ifdef WITH_TAG` around a member, read with the macro in one file and without it in another | A warning in a module that uses the other's functions with that struct; import the same headers in both modules, in one order | [Macros by place](rationale/macros-by-place.md) |
| A macro a `-D` flag defines, `cc -DBUF=64`, used in the code | The same with `--cflag -DBUF=64` or the project's `cflags`: typed as in C, `BUF` is an `int` | [C headers](rationale/c-headers.md) |
| `#ifdef FAST` around one definition of a function and `#else` around another | The same: the build's C compiler decides which is read | [Conditional code](rationale/conditional-code.md) |
| `#if defined(__x86_64__)` around SSE2 code, `#else` a portable version | `group.x86_64.cove` beside `group.cove` | [Target files](rationale/target-files.md) |
| `[[gnu::target("avx2")]]` copies with a `__builtin_cpu_supports` check, or `target_clones` | `[[cpu("avx2")]]` on the function | [Copies per instruction set](rationale/copies-per-instruction-set.md) |
| A comment above a prototype, in a header you wrap | `[[doc(name)]];` under a doc comment in the module that imports the header | [Documenting C names](rationale/documenting-c-names.md) |
| `fprintf(stdout, "%d\n", n)` | `stdout.printf("%d\n", n)` with `import std::io;` | [The standard library](rationale/the-standard-library.md) |
| `fopen(path, "r")` and a `NULL` test | `io::File *f, io::Error e = io::open_file(path, io::READ);` and `e.failed()`, with `import std::io;`; `path` a `Str`, `p.to_str()` for a C string | [The standard library](rationale/the-standard-library.md) |
| `fopen(path, "wx")`, or `open` with `O_CREAT \| O_EXCL` | `io::open_file(path, io::WRITE_NEW)`, `fs::open` for a descriptor, or `fs::write_file(path, bytes, io::WRITE_NEW)` for a whole file | [Files and paths](rationale/files-and-paths.md) |
| `remove(path)` and a test of its result | `fs::Error e = fs::remove(path);` and `e.failed()`, with `import std::fs;` | [The standard library](rationale/the-standard-library.md) |
| `rename(a, b)` and a test of its result | `fs::Error e = fs::rename(a, b);` and `e.failed()`, with `import std::fs;` | [The standard library](rationale/the-standard-library.md) |
| `fork`, `execvp` and `waitpid` to run a program | `os::Child c, os::Error e = os::spawn(args);`, then `c.wait()`, with `import std::os;` | [Processes](rationale/processes.md) |
| `waitpid(-1, &status, 0)` and `WIFEXITED`, `WEXITSTATUS` | `os::Child c, os::Status status, os::Error e = os::wait_any();`, then `status.code()` | [Processes](rationale/processes.md) |
| `getenv(name)` and a `NULL` test | `Str value, bool set = os::env(name);` | [Processes](rationale/processes.md) |
| `getaddrinfo`, a loop over its list and `freeaddrinfo` | `size_t n, net::Error e = net::resolve(host, port, found);` over an array `net::Address found[8];`, with `import std::net;` | [Networking](rationale/networking.md) |
| `socket`, `bind`, `listen` and `accept` | `net::TcpListener l, net::Error e = net::TcpListener::bind(address);`, then `l.accept()` | [Networking](rationale/networking.md) |
| `socket` and `connect` | `net::TcpStream s, net::Error e = net::TcpStream::connect(address);` | [Networking](rationale/networking.md) |
| `poll` over an array of `struct pollfd` | `size_t n, io::Error e = io::poll(entries, timeout);` over `io::PollEntry entries[n];`, with `import std::io;` | [Networking](rationale/networking.md) |
| `fcntl` with `F_GETFL`, then `F_SETFL` with `O_NONBLOCK` | `fd.set_nonblocking(true)` | [Networking](rationale/networking.md) |
| A non-blocking `connect`, `EINPROGRESS`, `poll` for `POLLOUT` and `getsockopt(SO_ERROR)` | `net::TcpStream::connect(address, .nonblocking = true)`, `io::poll` for `io::WRITABLE`, then `s.finish_connect()` | [Networking](rationale/networking.md) |
| `inet_pton` and `htons` into a `struct sockaddr_in` | `net::Address a, net::Error e = net::Address::parse("127.0.0.1:8080");` | [Networking](rationale/networking.md) |
| `opendir`, a `readdir` loop and `closedir` | `fs::Dir entries, fs::Error e = fs::open_dir(path);`, then `while (entries.next(&entry))` and `entries.close()`, with `import std::fs;` | [The standard library](rationale/the-standard-library.md) |
| `stat(path, &info)` for a file's size or kind | `fs::Metadata info, fs::Error e = fs::metadata(path);`, then `info.size` and `info.kind` | [The standard library](rationale/the-standard-library.md) |
| a loop of `mkdir` over each part of a path (`mkdir -p`) | `fs::Error e = fs::create_dir_all(path);` | [The standard library](rationale/the-standard-library.md) |
| `realpath(path, buffer)` | `String real, fs::Error e = fs::canonical(path);`, which also takes a path that does not exist yet | [The standard library](rationale/the-standard-library.md) |
| `fopen`, `fseek`, `ftell` and `fread` of a whole file into a `malloc`ed block | `String text, fs::Error e = fs::read_file(path);` | [The standard library](rationale/the-standard-library.md) |
| A `getopt_long` loop over an option table, reading `optarg` | `Args args = Args::make(argc, argv);` and `while (args.next(&arg))`, testing `arg.text == "-j"` and taking `Str v, bool given = args.value();`, with `import std::cli { Args, Arg };` | [The standard library](rationale/the-standard-library.md) |
| `clock_gettime(CLOCK_MONOTONIC, &t)` before and after, and a subtraction of the two `timespec`s | `time::Instant start = time::Instant::now();`, then `start.elapsed()`, a `time::Duration` in nanoseconds, with `import std::time;` | [The standard library](rationale/the-standard-library.md) |
| `nanosleep` in a loop that sleeps again for the time left after `EINTR` | `time::sleep(250 * time::MILLISECOND)`, with `import std::time;` | [The standard library](rationale/the-standard-library.md) |
| `clock_gettime(CLOCK_REALTIME, &t)` | `time::Time::now()`, Unix time in nanoseconds, with `import std::time;` | [The standard library](rationale/the-standard-library.md) |
| `gmtime_r` and `strftime`, or `snprintf` for the fraction | `time::DateTime::from(t).format(text)`, RFC 3339 into a `char text[time::BUFFER_SIZE]` | [The standard library](rationale/the-standard-library.md) |
| `strptime` or `sscanf`, then `timegm` | `time::DateTime::parse(text)`, then `time::Time::from(d)`, each with an `Error` | [The standard library](rationale/the-standard-library.md) |
| `pthread_create` or `thrd_create` with a `void *` argument | `thread::Thread t, thread::Error e = thread::spawn(&task);` with `impl thread::Task for Job`, then `t.join()`, with `import std::thread;` | [Threads](rationale/threads.md) |
| `atomic_load_explicit(&n, memory_order_acquire)` | `thread::load(&n, thread::ACQUIRE)`, with `import std::thread;` | [Threads](rationale/threads.md) |
| `srand(time(NULL))`, then `rand() % n` | `random::Rng rng, random::Error e = random::Rng::from_entropy();`, then `rng.below(n)`, with no modulo bias, with `import std::random;` | [The standard library](rationale/the-standard-library.md) |
| `rand() / (RAND_MAX + 1.0)` | `rng.fraction()`, a `double` in [0, 1) | [The standard library](rationale/the-standard-library.md) |
| reading `/dev/urandom`, or a `getrandom` loop | `random::Error e = random::fill_entropy(buf, sizeof buf);` | [The standard library](rationale/the-standard-library.md) |
| `fputs(s, f)`, or `fwrite(s, 1, n, f)` | `f.write(s)` with a `Str`; a C string as `f.write(string::view(p))` | [The standard library](rationale/the-standard-library.md) |
| `fgets(buf, n, f)`, then `strlen(buf)` | `Str line, io::Error e = f.read_line(buf, sizeof buf);`, or `f.read_line_slice(buf)`, empty at end of file | [The standard library](rationale/the-standard-library.md) |
| `setvbuf` and many small `fwrite`s | `io::FileWriter w = io::FileWriter::make(f, buf, sizeof buf);`, or `io::FileWriter::over(f, buf)`, `w.write(s)` per piece, then `w.flush()` once | [The standard library](rationale/the-standard-library.md) |
| `char *buf` grown with `malloc`, `realloc` and `strcat` | `String` with `append`, or `string::Builder`, whose appends keep the first failure for one check at the end, `import std::string;` | [The standard library](rationale/the-standard-library.md) |
| `snprintf` into a buffer grown by hand, or `open_memstream` and `fprintf` | `b.printf(format, …)` on a `string::Builder`, checked once with `b.error()`, with `import std::fmt;` | [The standard library](rationale/the-standard-library.md) |
| `strncmp(s, p, strlen(p)) == 0` | `s.starts_with(p)` on a `Str` | [The standard library](rationale/the-standard-library.md) |
| `strcmp(s, "quit") == 0`, or a length test and `memcmp` | `s == "quit"` on a `Str` or `String`, which compares the lengths, then the bytes | [String literals as Str](rationale/string-literals-as-str.md) |
| A function taking a pointer and a length it only reads, called as `f(s.data, s.len)` | `f(s)` for a `Str` parameter, with a `Str`, `String`, `Utf8` or literal `s` | [Strings and text](rationale/strings-and-text.md) |
| `strrchr(s, c)` or `memrchr(s, c, n)` | `s.rfind_byte(c)` on a `Str` | [The standard library](rationale/the-standard-library.md) |
| `strpbrk(s, set)` or `strcspn(s, set)` | `s.find_any(set)` on a `Str` | [The standard library](rationale/the-standard-library.md) |
| `strdup(s)` | `String t, Error e = String::from(s.to_str());` | [The standard library](rationale/the-standard-library.md) |
| `strlen(p)` to view a C string | `p.to_str()` | [The standard library](rationale/the-standard-library.md) |
| A C file run with `tcc -run`, or a shell script that compiles and runs one | `#!/usr/bin/env -S cove run` as its first line, and `chmod +x` | [Scripts](rationale/scripts.md) |
| `isdigit((unsigned char)c)` | `ascii::is_digit(c)`, `import std::text::ascii;` | [The standard library](rationale/the-standard-library.md) |
| `-1` and `errno`, or a result through a pointer and an error code | `int n, Error e = f(…);` and `e.failed()`, `import std::error;` | [The standard library](rationale/the-standard-library.md) |
| Many `malloc`ed nodes freed together, or an obstack | `Node *n = arena.make<Node>();` and `arena.reset(mark)`, `import std::mem::arena;` | [The standard library](rationale/the-standard-library.md) |
| `strdup` into an obstack, or `obstack_copy` | `Str copy = arena.copy_str(s);`, `import std::mem::arena;` | [The standard library](rationale/the-standard-library.md) |
| `int *items; size_t n, cap;` grown with `realloc` | `List<int>` with `push`, `import std::list;` | [The standard library](rationale/the-standard-library.md) |
| `void show(const struct vec *v)`, which can still write `v->items[i]` | `void show(const List<int> *v)` with `*v.at(i)`: read-only; `*v.at_mut(i) = x` needs a `List<int> *` | [The standard library](rationale/the-standard-library.md) |
| `memmove(&a[i + 1], &a[i], (n - i) * sizeof a[0]); a[i] = x; n++;` after growing | `v.insert(i, x)` on a `List`, and `v.remove(i)` for the reverse | [The standard library](rationale/the-standard-library.md) |
| `memcpy(&a[n], src, k * sizeof a[0]); n += k;` after growing | `v.extend((Slice<const int>){ src, k })` | [The standard library](rationale/the-standard-library.md) |
| `void f(const int *a, size_t n)` | `void f(Slice<const int> a)`, called as `f(arr)` or `f(v.as_slice())`, with `a[i]` checked, `import std::slice;` | [Arrays as slices](rationale/arrays-as-slices.md) |
| `a[i]` past `n`, found by a sanitizer or not at all | `s[i]` on a `Slice`, checked in every build; `s.data[i]` where the index is proven | [Arrays as slices](rationale/arrays-as-slices.md) |
| `f(&a[i], n - i)` or `f(a + i, j - i)` | `f(a[i:])` or `f(a[i:j])`, checked in every build | [Arrays as slices](rationale/arrays-as-slices.md) |
| An array of pointers to separately `malloc`ed objects, so pointers to them stay valid | `SegmentedList<T>`, whose `push` returns the element's address, `import std::list;` | [The standard library](rationale/the-standard-library.md) |
| `struct node *next;` into an array of nodes, or `uint32_t next;` indexes with a hand-written free list | `Handle<Node> next;` into a `Pool<Node>`, `import std::pool;` | [The standard library](rationale/the-standard-library.md) |
| `uint32_t next;` as an offset into a bump-allocated block, so the block can be copied or mapped | `Ref<Node> next;` into an `Arena`, `arena.at(next)`, `arena.ref(p)`, `import std::mem::arena;` | [Pools](rationale/pools.md) |
| `crc32(0, buf, len)` from zlib, or a hand-written FNV-1a loop | `crc32::update(0, buf, len)` with `import std::hash::crc32;`, or `hash::rapidhash(buf, len, 0)` with `import std::hash;` | [The standard library](rationale/the-standard-library.md) |
| `qsort(a, n, sizeof a[0], cmp)` and `bsearch` | `sort::sort<int>(a, n)`, or, on an array, `a[:].sort()`, or `v.as_slice_mut().sort()`, and `size_t i, bool found = sort::search<int>(a, n, key);`, or by a comparator, inlined in its own module or with link-time optimization, `sort::sort_with<Person>(a, n, by_age)` and `sort::search_with<Person, int>(a, n, 42, age_is)`, `import std::sort;` | [The standard library](rationale/the-standard-library.md) |
| A hand-written binary heap over an array, with sift-up and sift-down | `Heap<Node>` with `push` and `pop`, `import std::heap;`, or `heap::push_last_with` and `heap::pop_to_last_with` by a comparator over your own array | [The standard library](rationale/the-standard-library.md) |
| `int *buf; size_t head, tail, mask;` grown with `realloc`, a ring buffer used as a queue | `Deque<int>` with `push_back` and `pop_front`, `import std::deque;` | [The standard library](rationale/the-standard-library.md) |
| `qsort` where equal elements must keep their order, which C does not promise and glibc's merge sort happens to give | `sort::Error e = sort::sort_stable<T>(a, n);`, `import std::sort;` | [The standard library](rationale/the-standard-library.md) |
| `hsearch`, khash's `kh_put`, or a hand-written open-addressing table | `Map<Str, int>` with `m.insert(key)` and `m.get(key)`, `import std::map;` | [The standard library](rationale/the-standard-library.md) |
| A hand-written table whose keys are owned copies, `strdup`ed on insert, looked up by a `const char *` and a length so a parsed word needs no copy | `Map<String, int>` with `m.put(name, n)` and `m.get(view)`, `m.get(name)` or `m.get("word")`, each looked up by its `Str` form with no copy (`ops::Key`), `import std::map;` | [Maps and sets](rationale/maps-and-sets.md) |
| `tsearch` and `tfind`, BSD `tree.h`'s `RB_INSERT`, or a hand-written balanced tree | `OrderedMap<Str, int>` with `m.put(key, v)`, `m.get(key)` and `m.iter_from(key)`, `import std::ordered;` | [The standard library](rationale/the-standard-library.md) |
| khash's `for (k = kh_begin(h); k != kh_end(h); ++k) if (kh_exist(h, k))`, or glib's `GHashTableIter` | `auto it = m.iter(); for (const Entry<K, V> *e = it.next(); e != nullptr; e = it.next())` | [The standard library](rationale/the-standard-library.md) |
| `uint64_t bits[(n + 63) / 64]` with `bits[i / 64] \|= 1ull << (i % 64)` and a `__builtin_popcountll` loop | `BitSet` with `s.insert(i)`, `s.contains(i)` and `s.count()`, `import std::bitset;` | [The standard library](rationale/the-standard-library.md) |
| `snprintf(buf, sizeof buf, "%.17g", x)` | `fmt::format_double(buf, x)`, shortest and exact, into a `char buf[fmt::BUFFER_SIZE]`, with `import std::fmt;` | [The standard library](rationale/the-standard-library.md) |
| `strtod(s, &end)`, then tests of `errno` and `*end` | `double x, fmt::Error e = fmt::parse_double(text);`, exact and locale-free, with `import std::fmt;` | [The standard library](rationale/the-standard-library.md) |
| `simdutf_validate_utf8(p, n)` from simdutf's C API | `simdutf::Utf8 text, bool ok = simdutf::validate(s);`, a checked `Utf8` and the valid prefix, `import std::text::simdutf;` | [The standard library](rationale/the-standard-library.md) |
| `#include "geo.h"` in `shapes.h`, so that `shapes.h`'s includers get geo too | `import geo;` and `export geo;` in `shapes.cove` | [Export lines](rationale/export-lines.md) |
| `#include "zlib.h"` in `wrap.h`, so that `wrap.h`'s includers get zlib | `export c "zlib.h";` after `import c "zlib.h";` in `wrap.cove` | [Export lines](rationale/export-lines.md) |
| `geo_distance(a, b)` | `geo::distance(a, b)` | [Modules](rationale/modules.md) |
| `typedef struct Vec2 Vec2;` | Not needed: `Vec2 v;` just works | [Syntax changes](rationale/syntax-changes.md) |
| `struct Vec2 { … };` | `struct Vec2 { … }` | [Syntax changes](rationale/syntax-changes.md) |
| Brace elision, `struct Outer o = { "one", 1, 2 };` with `e`, a struct of two members, first | `Outer o = { { "one", 1 }, 2 };`: leaving out a nested aggregate's braces is an error that names it and shows them; `{0}` stays | [Inner braces](rationale/inner-braces.md) |
| `int a, b;` | `int a; int b;` | [Syntax changes](rationale/syntax-changes.md) |
| `vec2_length(&v)` | `v.length()` | [Methods and impl blocks](rationale/methods-and-impl-blocks.md) |
| `vec2_new(1, 2)` | `Vec2::new(1, 2)` | [Methods and impl blocks](rationale/methods-and-impl-blocks.md) |
| `size_t vec_len(const Vec *v)`, a function that only reads its struct | `size_t len() const` in `impl Vec` | [Const methods](rationale/const-methods.md) |
| `str_hash(s)` on a `const char *` | `s.hash()`, from `impl Hash for const char *` | [Generics](rationale/generics.md) |
| `p->next->value` | `p.next.value` | [Dot through pointers](rationale/dot-through-pointers.md) |
| `p ? p : fallback`, or a variable when `p` is a call | `p ?? fallback` | [Null-safe access](rationale/null-safe-access.md) |
| `p && p->next ? p->next->count : 0` | `p?.next?.count ?? 0` | [Null-safe access](rationale/null-safe-access.md) |
| `c.body.pos.x` with a plain field | `c.pos.x` with `compose Body body;` | [Composition](rationale/composition.md) |
| `__attribute__((warn_unused_result))` | The default; opt out with `[[discardable]]` | [Must-use results](rationale/must-use-results.md) |
| A `free` before each `return`, or `goto cleanup;` with labels in reverse order | `defer free(p);` after the allocation | [Deferred statements](rationale/deferred-statements.md) |
| `__attribute__((cleanup(free_ptr)))` on a variable | `defer free(p);` | [Deferred statements](rationale/deferred-statements.md) |
| `int parse(const char *s, Error *err)` | `(int, Error) parse(const char *s)` | [Multiple return values](rationale/multiple-return-values.md) |
| A container generated by a macro, `DEFINE_STACK(int)` | `struct Stack<T> { … }` used as `Stack<int>` | [Generics](rationale/generics.md) |
| The functions such a macro generates, `stack_int_push(&s, x)` | `s.push(x)`, from `impl<T> Stack<T>` | [Generics](rationale/generics.md) |
| A width chosen by a macro, `#ifndef POOL_INDEX` / `#define POOL_INDEX uint32_t` | `struct Pool<T, I = uint32_t>`, used as `Pool<Item>` or `Pool<Item, uint64_t>` | [Generics](rationale/generics.md) |
| Twin `float` and `double` functions, `sqrtf` beside `sqrt`, `lerpf` beside `lerp` | One body over `T: ops::Float`, called as `lerp<float>(…)` and `lerp<double>(…)` | [Generics](rationale/generics.md#the-bound-opsfloat) |
| Twin vector functions, `vec3f_dot(a, b)` beside `vec3d_dot(a, b)` | One `impl<T: ops::Float> T<3>`, called as `a.dot(&b)` on a `float<3>` or a `double<3>` | [Generics](rationale/generics.md#impls-on-vector-and-matrix-families) |
| `void *` with a size and a compare callback, as in `qsort`'s `int (*)(const void *, const void *)` | `T max<T: ops::Ord>(T a, T b)`, with `impl ops::Ord for Point`, or a callback the copy can inline, `T max<T>(T a, T b, inline bool (*less)(T, T))` | [Generics](rationale/generics.md) |
| A type-generic macro, `#define MAX(a, b) ((a) > (b) ? (a) : (b))` | `T max<T: ops::Ord>(T a, T b)`, called as `max(x, y)`, which infers `T` from its arguments | [Generics](rationale/generics.md) |
| A `void *` helper that grows a buffer through the container's address, `vec_grow(&v, sizeof(int))` | `(T *, size_t) grow<T>(T *data, size_t cap)`, called as `v.data, v.cap = grow<int>(v.data, v.cap);` | [Multiple return values](rationale/multiple-return-values.md) |
| Forward declarations and header files | Not needed | [Modules](rationale/modules.md) |
| `static inline` function in a header | `inline` on the function, in any module | [Inlining](rationale/inlining.md) |
| `__attribute__((always_inline))` | `[[inline]]` before the calling statement, also for a generic's call | [Inlining](rationale/inlining.md) |
| `va_list` with `va_start` and `va_end` boilerplate | `...args` | [Named variadic parameters](rationale/named-variadic-parameters.md) |
| A wrapper `f_default(x)` that calls `f(x, 0)`, or a macro that supplies an argument | `int f(int x, int flags = 0)`, called as `f(x)` | [Default arguments](rationale/default-arguments.md) |
| A `true` or `0` whose meaning the call does not say, `indent(2, 8, true)`, or a comment naming it, `/* tabs */ true` | `indent(2, .tabs = true)`, the arguments between left to their defaults | [Named arguments](rationale/named-arguments.md) |
| A `main` of `assert`s, or a test framework's `RUN_TEST(f)` list | `[[test]] void f()` in a `*_test.cove` file, run by `cove test` | [Tests](rationale/tests.md) |
| A link-time `--wrap`, a function pointer kept only for tests, or `#include "x.c"` to reach statics | `test::mock(f, fake)` and `m::name` in a `*_test.cove` file | [Mocks](rationale/mocks.md) |
| An `ASSERT_EQ` macro with a `_Generic` check of its operands, or `-Wconversion` around tests | `[[exact]]` parameters, as `test::equal` has | [Exact parameters](rationale/exact-parameters.md) |
| A timing loop with `clock_gettime`, best-of-N repetitions and a `volatile` sink | `[[bench]]` with `std::bench`, run by `cove test --bench` | [Benchmarks](rationale/benchmarks.md) |
| A pointer and `strlen("…")`, or a macro using `sizeof("…") - 1` | `"…"` where a `Str` is wanted, with `import std::string;` | [String literals as Str](rationale/string-literals-as-str.md) |
| `unsigned __int128`, GCC's `__uint128_t`, or a helper header around them | `uint128_t`, built in | [128-bit integers](rationale/128-bit-integers.md) |
| `struct { float x, y, z; }` with `vec3_add(a, b)`, or cglm's `glm_vec3_add(a, b, dest)` and `glm_vec3_normalize(v)` | `float<3>` and `a + b`, or `types::Vec3f` from `import std::types;`; `v.normalize()`, `v.dot(w)` and `a.cross(b)` with `import std::math;` | [Vector types](rationale/vector-types.md) |
| `__builtin_shufflevector(v, v, 2, 1, 0, 3)` or `_mm_shuffle_ps` | `v.zyxw`, also on an `__m128` its import lists: `import c "immintrin.h" { __m128 };` | [Vector types](rationale/vector-types.md) |
| `_mm_movemask_ps(_mm_cmpeq_ps(a, b)) == 0xF` | `a == b`, with `__m128` listed as above | [Vector types](rationale/vector-types.md) |
| cglm's `mat4` with `glm_mat4_mul(a, b, dest)` and `glm_mat4_mulv(m, v, dest)`; `glm_mat4_transp(m, t)` then `glm_mat4_mulv(t, v, dest)` | `float<4,4>` with `a * b` and `m * v`; `v * m`; or `types::Mat4f` from `import std::types;`, and `m.transpose()` with `import std::math;` | [Matrix types](rationale/matrix-types.md) |
| cglm's `glm_mat4_inv`, `glm_lookat`, `glm_perspective`, `glm_quat_mul`, `glm_quat_rotatev`, `glm_quat_slerp` | `m.inverse()`, `Mat4f::look_at`, `Mat4f::perspective` (depth 0..1) or `Mat4f::perspective_gl`, `a * b`, `q.rotate(v)`, `a.slerp(b, t)`, with `import std::math;` | [The standard library](rationale/the-standard-library.md) |
| A `float m[4][4]` multiplied by a triple loop | `float<4,4>` and `a * b`, twice as fast at `-O2` | [Matrix types](rationale/matrix-types.md) |
| A constructor per vector or matrix type, `vec3_splat(x)` or `mat4_identity()` | `Vec3::splat(x)` and `Mat4::identity()`, static functions of `impl Vec3` and `impl Mat4` | [Methods and impl blocks](rationale/methods-and-impl-blocks.md) |
| A `#define` constant shared through a header | An exported `enum` | [Modules](rationale/modules.md) |
| Header guards | Not needed | [Modules](rationale/modules.md) |

## Inlining where it pays

`[[inline]]` forces the calls of one statement ([spec 7.5](spec/7-5-inlining.md)). Measure with your C compiler before keeping one, since a forced call can also make code larger and slower.

**Force the fast path, not the growth path.** Mark the call every element takes, such as `push`, and leave the rare one inside it, such as `reserve`, to the compiler. clang often inlines such calls unasked; the mark makes sure of it.

```cove
// fill.cove
import std::list { List };

list::Error fill_squares(List<int> *out, int n) {
    for (int i = 0; i < n; i++) {
        [[inline]] list::Error pushed = out.push(i * i);    // forced: push, but not the reserve inside it

        if (pushed.failed()) {
            return pushed;
        }
    }

    return (list::Error){};
}

int main() {
    List<int> squares = {};

    if (fill_squares(&squares, 100).failed()) {
        return 1;
    }

    squares.free();

    return 0;
}
```

`[[inline]]` marks a declaration, an expression statement or a `return`, not an `if`, so give the result a name first. It forces every call written in its statement: `[[inline]] bool bad = v.push(next()).failed();` forces `next` and `failed` too.

**Split off a recursion's base case.** Put the test and the base case in one function and the recursive work in a second, and mark only the second one's calls of the first:

```cove
// build_tree.cove
struct Node {
    Node *left;
    Node *right;
}

Node *branch(Node **next, int depth) {
    Node *node = (*next)++;
    [[inline]] node.left = build(next, depth - 1);     // forced: the test and the leaf
    [[inline]] node.right = build(next, depth - 1);

    return node;
}

Node *build(Node **next, int depth) {
    if (depth == 0) {
        Node *leaf = (*next)++;
        leaf.left = nullptr;
        leaf.right = nullptr;

        return leaf;
    }

    return branch(next, depth);    // not marked: the recursion needs one real call
}

int main() {
    Node nodes[15];    // a tree of depth 3
    Node *next = nodes;

    return build(&next, 3) == nodes ? 0 : 1;
}
```

A leaf then costs no call, only the test and its work. That helps when the calls for leaves are much of the work, as in building a tree, and little when the compiler already removes them, as it can in a plain traversal. The same split works for generic functions. A function cannot force a call of itself, and a cycle of only forced calls cannot be inlined.

## Reading and debugging the generated C

The generated C carries `#line` directives, so gdb, lldb and compiler errors point at your `.cove` lines. Every build includes the debug information they need, also a release build ([building programs](build/projects.md#coveproject)). perf shows where a program spends its time, by `.cove` line, through [a converter for VS Code](profiling.md). `cove emit` writes the C to `build/<profile>/c` in a project, and to `cove-out` or the directory of `-d` for a single file, so you can read exactly what a construct became. See [the commands](build/commands.md#commands). For VS Code, and for readable std values and Cove names in gdb, see [editors and debugging](editors.md).
