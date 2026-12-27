# Modules, headers and macros

Each table shows how C organizes files and uses macros, beside the Cove form. The last column links to the reasons.

## Modules and headers

| In C | In Cove | Why |
| --- | --- | --- |
| `#include "geo.h"` | `import geo;` | [Modules](../rationale/modules.md) |
| `#include "geo.h"` and geo's names used without a prefix | `import geo { * };` | [Modules](../rationale/modules.md) |
| `#include <stdio.h>` | `import c "stdio.h";` | [C headers](../rationale/c-headers.md) |
| `#ifdef _WIN32` around `#include <windows.h>` | The condition and the include in a C header of your own, `import c "platform.h";` | [Supported C](../rationale/supported-c.md) |
| An undeclared name or a wrong argument count, found by the C compiler at the build | Found by `cove check`, and shown in the editor as you type | [Checked names and calls](../rationale/checked-names-and-calls.md) |
| `#include <stdio.h>`, `<stdlib.h>`, `<string.h>` … | `import std::libc;` | [The standard library](../rationale/the-standard-library.md) |
| `#include <string.h>` alone | `import std::libc::string;` | [The standard library](../rationale/the-standard-library.md) |
| `#include <stdint.h>` and `<limits.h>` for `int32_t` and `INT32_MAX` | `import std::types;` | [The standard library](../rationale/the-standard-library.md) |
| A comment above a prototype, in a header you wrap | `[[doc(name)]];` under a doc comment in the module that imports the header | [Documenting C names](../rationale/documenting-c-names.md) |
| `#include "geo.h"` in `shapes.h`, so that `shapes.h`'s includers get geo too | `import geo;` and `export geo;` in `shapes.cove` | [Export lines](../rationale/export-lines.md) |
| `#include "zlib.h"` in `wrap.h`, so that `wrap.h`'s includers get zlib | `export c "zlib.h";` after `import c "zlib.h";` in `wrap.cove` | [Export lines](../rationale/export-lines.md) |
| `geo_distance(a, b)` | `geo::distance(a, b)` | [Modules](../rationale/modules.md) |
| Forward declarations and header files | Not needed | [Modules](../rationale/modules.md) |
| A `#define` constant shared through a header | An exported `enum` | [Modules](../rationale/modules.md) |
| Header guards | Not needed | [Modules](../rationale/modules.md) |

## Macros and conditional code

| In C | In Cove | Why |
| --- | --- | --- |
| An X-macro list, `#include "ops.def"` inside a body with `X` defined around it | A list macro in a header, `#define OPS(X) X(1) X(2)`, expanded in the body as `OPS(CASE)`; an `#include` is an error | [Supported C](../rationale/supported-c.md) |
| A macro that expands to a type, `VEC(int) *p = make();` | The same: `p` is a `struct vec_int *`, and `p.n` is `p->n` | [Macro calls](../rationale/macro-calls.md) |
| A macro as an initializer or an array's length, `struct in6_addr a = IN6ADDR_ANY_INIT;`, `char b[CMSG_SPACE(sizeof(int))];` | The same | [Macro calls](../rationale/macro-calls.md) |
| `char b[K];` with `static const int k = 5;` and `#define K k` in a header, a variable-length array in C | The same line, an array of the fixed length 5 | [Supported C](../rationale/supported-c.md) |
| A statement macro that declares, `DECLARE_COUNTER(hits);` | The same: `hits` is declared, typed, as is a typedef, an enumerator or a tag | [Macro calls](../rationale/macro-calls.md) |
| A loop macro, `LIST_FOREACH(p, &list, link) { … }` | The same, `defer` in its body included; a macro that ends in `if (…)` or `switch (…)` takes no body: write the `if` in Cove | [Macro calls](../rationale/macro-calls.md#loop-macros) |
| `MAX(a)`, or a misspelt member in `offsetof(struct Pair, c)`, found by the C compiler at the build | Found by `cove check`, by how the macro uses each argument | [Checked macro calls](../rationale/checked-macro-calls.md) |
| A local named like a header's macro, `int limit = 0;` beside `#define limit 4`, silently replaced | An error naming the header that defines the macro | [Checked macro calls](../rationale/checked-macro-calls.md) |
| `#define` constants, function-like macros and type macros in a `.c` file | `constexpr` or an `enum`, an `inline` function or a generic, a `typedef`; a macro that has to stay one in a C header | [No macros of your own](../rationale/no-macros-of-your-own.md) |
| A macro a later header `#undef`s or defines again, which an earlier header's macro uses | Each use read, typed and checked with the definition the headers leave; copies and headers keep their module's | [Macros by place](../rationale/macros-by-place.md) |
| A struct in a header that a configuration macro lays out, `#ifdef WITH_TAG` around a member, read with the macro in one file and without it in another | A warning in a module that uses the other's functions with that struct; import the same headers in both modules, in one order | [Macros by place](../rationale/macros-by-place.md) |
| A macro a `-D` flag defines, `cc -DBUF=64`, used in the code | The same with `--cflag -DBUF=64` or the project's `cflags`: typed as in C, `BUF` is an `int` | [C headers](../rationale/c-headers.md) |
| `#ifdef FAST` around one definition of a function and `#else` around another | The same: the build's C compiler decides which is read | [Conditional code](../rationale/conditional-code.md) |
| `#if defined(__x86_64__)` around SSE2 code, `#else` a portable version | `group.x86_64.cove` beside `group.cove` | [Target files](../rationale/target-files.md) |
| `[[gnu::target("avx2")]]` copies with a `__builtin_cpu_supports` check, or `target_clones` | `[[cpu("avx2")]]` on the function | [Copies per instruction set](../rationale/copies-per-instruction-set.md) |
