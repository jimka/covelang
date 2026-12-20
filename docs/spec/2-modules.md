# 2. Modules

Each `.cove` file is one module, named by its path relative to the directory it is found in (2.6), and a target file stands in for it on its architecture (2.7). All imports appear at the top of the file, then its export lines, before any declaration.

An entry file named on the command line whose name does not end in `.cove`, such as a script ([Building Cove programs](../build/commands.md#scripts)), is the module `main`: it is named as if it were `main.cove` in its directory.

```cove
import geometry;                     // geometry.cove
import net::http;                    // net/http.cove
import net::tls as t;                // alias, see 2.5
import io { print, Writer as W };    // selective import, Writer renamed W
import shapes { * };                 // every name shapes exports, unqualified, see 2.5
import text::format;
import text::style { Color };
import c "stdio.h";                 // C header, see 2.4
import c "zlib.h" link "z";        // C header and library, see 2.4
import c "png.h" pkg "libpng";     // C header and pkg-config package, see 2.4
import c "lw.h" { __lw_word };      // C header, exposing a name with '__', see 2.4

export text::format;                // pass on a module, see 2.2
export { Color };                   // pass on a name, see 2.2
export c "zlib.h";                  // pass on a C header, see 2.2

struct Point {
    float x;
    float y;
}
```

## 2.1 Placement rule

A file consists of an import section followed by declarations. Only comments, blank lines, `import` statements and then export lines (2.2) may appear in the import section. An `import` after an export line is a compile error, `imports come before export lines`, and so is an `import` after any other token, `imports must come before all declarations and preprocessor lines`, and an export line after any other token, `export lines come right after the imports, before any declaration or preprocessor line`.

This lets the compiler read every file's dependencies with a cheap pre-pass, before full parsing.

The import section may also hold, as the file's first line, an interpreter line: a line whose first two characters are `#!`, such as `#!/usr/bin/env -S cove run`. The compiler ignores it, so that the file can run as a script; it still counts as a line for line numbers.

## 2.2 Visibility

- Every top-level declaration not marked `static` is exported.
- `static` keeps its C meaning: visible only within the module. A file-scope `constexpr` object is `static` too, as its internal linkage in C makes it (C23 6.2.2): with lib's `constexpr int LIMIT = 4;`, `lib::LIMIT` is an error, `'LIMIT' is static in module 'lib', as a file-scope 'constexpr' object is in C (C23 6.2.2)`. An enumerator gives other modules a constant.
- A name that starts with `_` is exported like any other, and internal by convention: its module, its library and their copies use it, programs do not. `*` does not bring it (2.5), and editor completion offers it only in the file that declares it ([editors](../editors/imports-and-completion.md#completion)).
- Importing a module makes visible in the importing file its exported declarations and what it passes on with its export lines (below). Imports are not transitive otherwise. The names of a module's `import c` headers, which depend on where the module was found (2.4), are visible in the module only, unless it passes them on.
- **Export lines.** After its imports, before anything else (2.1), a file may have export lines. Each names what an import line of the file brings, and imports nothing itself.
    - `export a::b;` passes on module `a::b`, which an import line of the file imports, with or without `as`, a list or `{ * }`. A module that imports the exporting module `m` gets what a direct import of `a::b` gives, reached through `m`: `a::b`'s exported declarations as `m::name` (2.5), the functions of its impls (3.5), and the C names `a::b` passes on, unqualified and as `m::name`. Passing on chains: what `a::b` passes on is passed on too. Export lines may form cycles, and a module reached by two paths counts once. A path after `export` always names a module: `export std::error::Error;` is an error that shows `export { error::Error };`.
    - `export c "h";` passes on what the file's `import c "h";` line makes visible in the module (2.4), its tags and the `__` names it lists included. `link` and `pkg` belong to the import line.
    - `export { n, m::k };` passes on the listed names. An entry `m::k` names what `m::k` names (2.5), a Cove declaration or a C name, where `m` is a module name the file's imports bind. A bare entry `n` is a name that an import list of the file binds by its own name, as `import std::error { Error };` binds `Error`, or a C name of the file's own `import c` headers. Importers of `m` reach a listed Cove declaration as `m::n`, and a listed C name unqualified and as `m::n`; `m::` reaches no other name of the entry's module, and an unlisted C name is not visible unqualified. The impls of an entry's module, and of the modules it passes on, are passed on as by `export a::b;` (3.5). A list names no tag. An entry renamed by `as` in its import is written `m::k`, and so is a name `*` brings. `as`, `*`, a name containing `__`, an empty list and a declaration of the module itself, which is exported already, are errors. Each error says what to write. A name listed twice, or listed from a module the file also passes on whole, is no error; two different declarations reaching an importer under one name are an error where it uses `m::name` (2.5).
    - `export import …`, the earlier form, is an error that gives the import line and the export line to write: `'export import' is no longer Cove: drop 'export' here and add 'export { Error };' after the imports`.
- `export` is a keyword. Importers reach what a module passes on through the module's name, `m::`, and by each name's own name.

```cove
// in shapes.cove
import shapes::circle;              // shapes/circle.cove: struct Circle and its impl

export shapes::circle;

struct Rect {
    float w;
    float h;
}

// in main.cove
import shapes;

shapes::Circle c = { 1.0f };
shapes::Rect r = { 2.0f, 3.0f };
float a = c.area();                 // the impl of shapes::circle is in scope through shapes
```

```cove
// in streams.cove
import std::libc::io { FILE, stdout, EOF };

export { FILE, stdout, EOF };       // passes on these three names only

// in main.cove
import streams;

int main() {
    FILE *out = stdout;             // visible unqualified, and as streams::stdout
    streams::printf("hi\n");        // error: module 'streams' has no declaration named 'printf'

    return streams::EOF < 0 ? 0 : 1;
}
```

```cove
// in zlib.cove, a binding module
import c "zlib.h" link "z";

export c "zlib.h";

// in gz.cove, which passes on one name of the header
import c "zlib.h" link "z";
export { z_stream };

int compress_all(z_stream *s);      // gz's own declaration, exported as gz::compress_all
```

## 2.3 Namespace and cycles

- Each module is its own namespace. Two modules may export the same name; they are told apart by qualification (2.5).
- Import cycles are allowed. The compiler collects all declarations of all modules first, then reads the expressions of file-scope declarations and checks function bodies, so forward declarations are never needed. A type declared below or in another module may stand in an initializer, an array size, an enumerator's value, a bit-field's width, `typeof`, `alignas`, `atomic`, an enum's fixed type and a `static_assert`: `static_assert(sizeof(Later) == 4);` above `struct Later { int v; }`, or `int sizes[sizeof(geo::Point)];`. A struct or union may name itself, or one declared below, through a pointer, by a typedef too, or by a typedef of its typedef: `typedef struct { Me *next; int v; } Me;`, `typedef struct { B *b; } A;` beside `typedef struct { A *a; } B;`, and `typedef struct { Me2 *next; int v; } Me;` beside `typedef Me Me2;` (7.4). So may a file-scope `constexpr` object declared below, wherever a constant may stand: in a function body, an array length, another constant's initializer and a type definition, unless, for a type definition, its type or initializer names a function or variable, directly or through another constant, as `sizeof(table)` does (7.4).
- A declaration's own form is read before the module's declarations and imports. Where that form turns on whether a name is a type, as a parameter `int (Later)`, which C reads as a function type when `Later` names one (C23 6.7.7.4), or on whether a call names a C macro, as `VEC(int) *p;` where an import list gives a Cove `VEC` (2.4), a name that the declarations and imports make other than Cove read it is an error at that place: `Cove read 'Later' here as a name, as it reads this declaration before the module's declarations and imports, which make it a type`.

## 2.4 C headers and the preprocessor

- `import c "header.h";` reads a C header's declarations through Clang and makes them visible in the module; an `export c "header.h";` line passes them on to the modules that import it, and an export list the names it lists (2.2). A module's headers are read, and included in the generated C, after the headers of the modules it imports, directly or not, so a header may rely on them: with `import std::libc;`, `import c "jpeglib.h";` works, although `jpeglib.h` needs `stdio.h` included first. These headers, the module's own and its imports' at any depth, make up the module's C file, and its generated C includes them and no other module's: a header's macros reach only the modules that import its module, directly or not, and a header that only a test file imports does not reach the code under test. Names that start with `__`, which C reserves for the implementation, are left out, but their types stay available inside the C types that use them. A module makes such a name visible by listing it (below). An object-like macro whose expansion is an expression has the C type of that expansion, as it reads at file scope after all the headers of the module's C file: `INT_MAX` and `EOF` are `int`, `NAN` is `float`, `SIZE_MAX` is `unsigned long` on 64-bit Linux, `stdout` is `FILE *`, `errno` is `int`, `NULL` is `void *`, and with a header's `#define GREETING "hi"`, `GREETING` is a `char` array like a string literal. An object-like macro whose expansion is a type is a type name with that type: with a header's `#define u8 unsigned char`, `u8 *p = buf;` declares `p`. An object-like macro whose expansion is neither an expression nor a type (a keyword, an attribute, nothing) has no Cove type; a call of a function-like macro is read as the C file reads it (below). Every macro hides a declaration of the same name, is visible where the header's other names are, works as in C, unqualified or as `m::name` (2.5), and is printed as written.
- What a header makes visible depends on where its module was found (2.6). In a module of the source root, a header makes visible its own declarations and those of its private files: the files it includes through private files only. A private file is in a directory named `bits`, has a name that starts with `_`, or has the header's own name, as a wrapper header reaches the real one with `#include_next`. Every `#include` counts, also one an include guard skips, so a header makes visible its names even when a module it imports, or another of its module's headers, included it first. So does a declaration that a header repeats under a conditional of its own: a header makes visible what it declares read alone, after none of the C file's other headers, so with glibc `import c "unistd.h";` brings `off_t` and `SEEK_SET` also after a module it imports read `stdio.h`, whose copies come first. Where such a header does not compile alone, as one that needs another header included before it, a name the module cannot otherwise see warns that Cove cannot tell whether the header declares it: `Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: …`. With glibc, `import c "stdio.h";` makes `FILE`, `EOF`, `stdout` and `printf` visible, but not `size_t` or `NULL`, which `stdio.h` takes from `stddef.h`; `import c "stddef.h";` or `import std::libc;` provides them. In a module found in `COVE_PATH` or the system directory, a header also makes visible what the headers it includes declare, at any depth (`stdio.h` brings `size_t`), every `#include` counting here too, and what it declares alone, so also what a header of a module it imports included first: this is C's meaning, so a library reads its headers the same way in every program, and `import std::libc;` gives every name of the C standard library headers it imports. The modules of the source root get C's meaning too with `c_visibility = "transitive"` in `cove.project`, or `--c-visibility transitive` (docs/build.md).
- `import c "header.h" link "a", "b";` also links the libraries `a` and `b` (`-la -lb`) into every program that contains the module. Each library is linked once. Libraries named by importing modules come before those named by the modules they import, so a module that wraps a static library imports the modules wrapping the libraries it uses. A module that holds only such a line and the export line that passes it on is a binding module: `zlib.cove` holding `import c "zlib.h" link "z";` and `export c "zlib.h";` is all a user needs, who writes `import zlib;` and calls `deflate`.
- `import c "header.h" pkg "p", "q";` names pkg-config packages. A package string is the package's name, or its name, a comparison and a version separated by single spaces, as pkg-config writes a requirement: `pkg "libpng >= 1.6"`; the comparison is `>=`, `<=`, `=`, `!=`, `<` or `>`, and any other form is an error. Every compile of a program that contains the module gets each package's compile flags (`pkg-config --cflags`), which also apply when `cove` reads the headers, and the link gets its link flags (`pkg-config --libs`) in the place a `link` library named there would take. Each package is listed once by its name, however many imports name it, so pkg-config runs once for its compile flags and once for its link flags, and each of the two runs gets every requirement the program's imports state for it. pkg-config decides whether the installed version meets them, and when it cannot give the flags, the error names the package and each requirement that states a version. An import may have both clauses, `link` first. A project may give a package's flags in `cove.project` instead, and then pkg-config is not asked and no version is checked (docs/build.md). A binding for a library that ships a `.pc` file is then two lines: `png.cove` holding `import c "png.h" pkg "libpng";` and `export c "png.h";`.
- `import c "header.h" { __a, __b };` makes the listed names visible like the header's other names, although they start with `__`: typed, visible in the module, passed on by an `export c "header.h";` line (2.2; an export list cannot list such a name), and then reachable as `m::__a` (2.5). Each listed name must start with `__`, and one of the module's own `import c` headers must declare it or define it as a macro, itself or through any header it includes, private or not, also in a module of the source root and when a header of a module it imports included that file first; anything else is an error. The C file's other names may be listed too, from any of the module's `import c` lines: a macro a `-D` flag defines, a macro clang predefines for the build's target and flags, as `__x86_64__` on x86-64, and a typedef clang declares itself (below). A macro the target does not predefine, `__aarch64__` on x86-64, or one a `-U` flag removes, is an error like any name the C file lacks, and an unlisted one is left to C like a header's `__` name. A listed name cannot be renamed with `as`. The list goes before `link` and `pkg`: `import c "zlib.h" { __x } link "z";`.
- A C name or tag that the module's C file declares but that the module cannot see, because a module two imports away brings it or a header includes it without making it visible, is used as declared and typed, with a warning that names a module that exposes it, to import, or else, for a name of another module's own header that the module does not pass on, where that header makes the name visible to the module, so that importing the header there helps, that module and the lines to write, `'deflate' is not visible here; module 'zlib' imports "zlib.h" but does not export it: write 'import c "zlib.h";' here, or 'export c "zlib.h";' in module 'zlib'` (the `export c` fix only for a module of the source root that the module imports directly, where it helps), or else the file that declares it and the header line that brings that file: `'low_value' is not visible here; module 'low' exposes it: import it`. A name or tag that starts with `__` gets no warning and stays unbound, as above.
- `struct X`, `union X` or `enum X` with no Cove declaration names the tag a header declares, which the module's C file must declare: one that only other modules' C files declare is an error, `'struct tm' is not declared in this module's C`, since the module's C would name another, incomplete type. An export list passes on no tag (2.2), so its importers get the warning above.
- Where no header of the module's C file defines the tag, `struct X` names the Cove struct, union or enum whose C name (3.6), its own or its `[[export]]` name, is `X` and that the module's generated C defines. That type belongs to the module's import cycle or to a module it imports at any depth. A struct without a tag that a typedef named `X` declares counts too (7.4). So `struct node` names an imported `struct [[export("node")]] Node`, and `impl struct node` is an impl of `Node`.
- A tag that neither a header of the module's C file nor such a Cove type declares is a new incomplete type, as in C: `struct node *next;`. Each use that needs it complete is an error at the use: a member, `sizeof`, `alignof`, an object or array of it, a pointer step over it, and a value of it. A value counts unless it is the operand of `&`, `sizeof` or `alignof`, the object of a member access, or the operand of `typeof` other than a call: C rejects every call whose result is incomplete, `typeof(made()) *p` too. A value or a pointer step reported so is not reported again where it is used: `typeof(made()) m;` is one error, at the call, and `p[0].x` one, at `[`. The error reads `'struct node' is incomplete here: neither a header of this module's C file nor a Cove type its C reads declares it, so C reads it as a new, incomplete type`. Where the module's C declares the name as another kind of tag, `union shape` beside a header's `struct shape`, each such use is the error that C rejects a tag written with another keyword.
- Cove does not look up a tag whose name has the form of a C name the generated C makes: the C name, its own or its `[[export]]` name, of a generic or of a function with a return type list, followed by `__` (`struct box__Box__int`, `struct num__parse__ret`). A tag that only starts with a module's prefix, `struct main__node`, is not such a name, as nothing generates it. Such a name may belong to an instance, a copy or a results struct (8.5), so each use that needs it complete warns that Cove cannot tell, and the C compiler checks it.
- A C tag means the definition the module's C file reads. Two headers of a program may define a tag of one name differently, as two translation units of C may, and each module sees the members of its own. Where the module's C file only declares the tag, it is incomplete there, as in C, also when a header of another module defines it. A Cove type that the module's generated C defines under its C name is the exception (above), and a value of the tag from a header's declaration is then that type. Otherwise each use the bullet above lists is an error that names the headers that define it, `'struct node' is incomplete here: this module's C file declares it but does not define it; 'a.h' and 'b.h' define it`, or says that none does. A pointer to it is the same type as a pointer to a definition of its kind and name, as C has it for a tag declared in one translation unit and defined in another, so it passes to the functions of the modules that define it, and a module that reads a definition reads that definition's members through it. For the same reason a method or trait impl written on it applies to its definitions too, after their own impls, and a trait implemented for both is a second impl of one type (3.3).
- clang declares a few structs itself, which no header defines and which C source reaches only through a typedef clang also declares: `struct __NSConstantString_tag` of `__NSConstantString` on every target, and `va_list`'s `struct __va_list_tag` on x86-64 and `struct __va_list` on AArch64. Such a struct is a C type like any other. Messages name it as C source does: by the typedef where that typedef names the struct (`__NSConstantString`, AArch64's `__builtin_va_list`), else by its own name. The generated C writes it through the typedef, so with a header's `typedef typeof(*(__NSConstantString *)0) ns_tag_t;`, `ns_tag_t` is complete, with its four members `isa`, `flags`, `str` and `length`. Its own tag name, written in a header or in Cove code, declares another, incomplete type, as in C. A struct clang declares itself that Cove cannot write so has a type Cove cannot tell (below).
- clang also declares typedefs itself, in every C file: `__builtin_va_list` and `__NSConstantString` on every target, `__builtin_ms_va_list` on x86-64 and AArch64, the SVE types such as `__SVInt8_t` and `__mfp8` on AArch64, and the vector types such as `__rvv_int8m1_t` on RISC-V 64. Other targets have their own, as PowerPC's `__vector_quad`. Like a header's names that start with `__`, such a name is visible only where one of the module's `import c` lines lists it, whichever header that line names: `import c "stdarg.h" { __builtin_va_list };`. An `export c` line for that header passes it on, and importers reach it as `m::__builtin_va_list` (2.5). A listed one has the type a header's typedef of it has. `__builtin_va_list` is `struct __va_list_tag[1]` on x86-64, the struct `__builtin_va_list` on AArch64 and `void *` on RISC-V 64. An unlisted one is still read as a type name, so `__NSConstantString *p = nullptr;` declares `p`, and it is passed to the C compiler as written (rule 3 below). A name the target lacks is not declared. On RISC-V 64, listing `__builtin_ms_va_list` is the error `C header 'stdarg.h' has no declaration named '__builtin_ms_va_list', and clang does not declare it for this build's target and flags`, and `__builtin_ms_va_list m;` is the error `'__builtin_ms_va_list' is not a declared type`. `__int128_t` and `__uint128_t`, which clang declares too, are errors in a list as in code, which name `int128_t` and `uint128_t` (7.1).
- A macro that a `-D` flag defines is a C name of every module, visible and typed like a `#define` of the module's C file read before its headers, so a header's definition of the name wins; a later `-U` flag removes it. With `--cflag -DBUF=64`, `BUF` is an `int` constant (7.13). Cove's own command defines `_DEFAULT_SOURCE` before the build's flags, for the C compiler and for reading the headers. With glibc, the headers then declare POSIX.1-2008's names and glibc's default additions, such as `clock_gettime` and `O_CLOEXEC`, but not GNU's, which need `_GNU_SOURCE`. A `-U_DEFAULT_SOURCE` flag removes it.
- A Cove file defines no macros: `#define`, `#undef`, `#pragma push_macro` and `#pragma pop_macro` are errors wherever they stand, also on a line the build skips, since macros are C, not Cove. A constant is a `constexpr` or an `enum`, a function-like macro an `inline` function or a generic (8), a type a `typedef`; a configuration macro, as `_GNU_SOURCE`, is a `-D` flag in `cflags`, and a macro that has to stay a macro goes in a C header brought in with `import c`. The error says so: `'#define' cannot be used in a Cove file: use 'constexpr' or an 'enum' for a constant, …`. libclang, the front end of the clang that the build compiles with, decides, with the build's flags and after the module's headers, which lines each `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef` and `#else` of a file keeps, and Cove reads only those lines, as if the others and the conditionals were not there, and prints them without the conditionals. So the two definitions of `pick` in `#ifdef FAST` … `#else` … `#endif` are one function, and code on a line the build skips is not checked: for this build it does not exist. When libclang cannot parse C with the build's flags, the build stops with an error at the file's first conditional or `#error`, since Cove cannot tell which code the program has; an error libclang reports at a line, as an active `#error`, is reported there. A file's `#error` and `#warning` lines, and the `#pragma` lines of its function bodies, stay where they stand in the module's `.c`; any other preprocessor line is an error (7.1). A macro has the definition the headers leave, the last one, a later header's redefinition or `#undef` included, the same in the `.c` and in the headers Cove prints: after `a.h`'s `#define limit 4` and `b.h`'s `#undef limit`, `int limit = 0;` is a local, and where a header undefines another header's macro, a use of the name names the declaration the macro hid, as `isalpha` after a header that has `#undef isalpha`, whose call takes values (below), and is an error when no visible declaration has that name. A `#error` that applies, an `#if` without its `#endif` is an error at its line.
- A call of a function-like macro of the module's C file, by an unqualified name that no Cove declaration gives, or as `m::name` where the import `m` exports the macro and declares no `name` (2.5), is what libclang reads it as after that C file, with the build's flags: a type, a statement, which may declare names, or an expression of the type C gives it.
    - A call that names a type is a type specifier, printed as written, its arguments being C tokens. With `#define VEC(T) struct vec_##T`, `VEC(int) *p = make();` declares `p`, a `struct vec_int *`, as `m::VEC(int) *q` declares `q` where the import `m` exports `VEC`, and `static VEC(int) *g;`, a member `VEC(int) *items;`, a parameter `VEC(int) *v`, `(VEC(int) *)q`, `sizeof(VEC(int))`, `va_arg(ap, VEC(int))` and `Box<VEC(int)>` take it as a type. Where only a type may come, at file scope, in a struct body or in a parameter list, a call that names no type is an error that says why: for a call that declares names, there or in a block, that Cove reads such declarations only in a function body, and a header read with `import c` can hold them, `'DECLARE_FN(one)' does not name a type: it expands to declarations, which Cove reads only in a function body; put the call in a header and import it with 'import c'`; for any other, libclang's reason.
    - A statement that is such a call and nothing more declares the variables and functions its expansion declares at the statement's own level, typed, as locals of its block: with `#define DECLARE_COUNTER(name) int name = 0`, after `DECLARE_COUNTER(hits);` `hits` is an `int`. An argument that spells a name it declares is C tokens, printed as written; the others are values, resolved, checked and lowered: with `#define DECLARE_INIT(name, v) int name = (v)`, in `DECLARE_INIT(y, helper())` the name `y` is printed as written and `helper` is the Cove function. A value argument sees a name the call declares where C does: in `DECLARE_INIT(n, sizeof n)` the second `n` is the declared one, while in `DECLARE_AFTER(n, n)`, with `#define DECLARE_AFTER(v, name) int tmp = (v), name`, the first is the `n` outside the call. One whose declarations are in a block of its own, as `FD_ZERO(&set);`, declares nothing.
    - A call that C reads as a statement but not as an expression, as `FD_ZERO(&set)`, whose expansion is `do … while (0)`, has no value: its type is `void`. It stands only as a statement of its own, and anywhere else it is an error: `'FD_ZERO' expands to a statement, which has no value; C takes a call of it only as a statement of its own`. As a whole argument of another macro's call, as in `RUN(FD_ZERO(&set))` with `#define RUN(s) do { s; } while (0)`, it is no error, since that macro decides where it stands, and its type is one Cove cannot tell. A macro whose expansion is an expression followed by `;`, as `#define TAIL(x) ((x) + 1);`, is no such statement, and a call of it where a value is needed has a type Cove cannot tell.
    - Any other call is an expression of the type C gives it, each argument standing for a value of its Cove type: with `#define FIRST(list) ((list)[0])` and `Node *nodes[1]`, `FIRST(nodes)` is a `Node *`, so `FIRST(nodes).value` is `FIRST(nodes)->value` (4.1); `MAX(1, 2.5)` is a `double`, `isdigit(c)` an `int` and `offsetof(struct Pair, b)` an `unsigned long`. C reads the call as in the function where it stands, so in a function whose parameter list ends in `...`, `va_start(ap)` is a `void`, while C rejects it in one that does not. With `va_list ap`, `va_arg(ap, Node *)` is a `Node *`, so `va_arg(ap, Node *).next` is `va_arg(ap, Node *)->next` (4.1). A literal, a type, an argument kept as written or not looked up (below) and a name that nothing binds or that names a C declaration stand for themselves. An argument's type may be a struct, union or enum without a tag: with `typedef struct { int a; int b; } Pair;` and `va_list ap`, `va_arg(ap, Pair)` is a `Pair`, so `va_arg(ap, Pair).a` reads its member. A call one of whose arguments has a type that reaches, at any depth, an enum whose underlying type Cove cannot tell (7.4) has a type Cove cannot tell, for that enum's reason, as has an object-like macro typed with such a local. A macro whose replacement is empty or one parenthesized group, as `MAX` and glibc's `assert`, is never a type or a declaration. The value of a statement that is a call is not used, so its type is not asked for.
    - A call whose type C cannot give with these arguments, as `CAT(a, b)` with `#define CAT(a, b) a##b`, which pastes them into a name, has a type Cove cannot tell (below), with C's reason; so has one with an argument whose type depends on a type parameter, and one with an argument whose type Cove cannot tell has that argument's.
- **Types Cove cannot tell.** An expression has a type Cove cannot tell when it has a C type Cove does not model, as `_Float16`; when it is a macro call C cannot type with stand-ins for its arguments (above), an object-like macro whose expansion libclang rejects as a value where it is used, with libclang's error, or a member that an object-like macro which C cannot type replaces; when it is a name only the C compiler knows, or one Cove leaves to it (rules 3 and 4 below), or one a macro call statement declares whose declaration libclang finds invalid; when it is a value of a struct clang declares itself that Cove cannot write in C (above); when it is a value of an enum whose underlying type Cove cannot tell (7.4), a decimal integer literal that no standard signed type holds, whose type the implementation chooses (C23 6.4.4.2),; and when an operator, `*`, `[]` or a call computes it from one of these, which passes the type on. Where `.`, `?.`, a method call, `??`, a `?.` chain's value, a conversion to `Str` (7.7) or an `[[exact]]` parameter (7.13) needs the type, a warning says once that Cove cannot tell it, what follows and why: `.` and a method call are printed as written, `?.` and `??` take the operand for a pointer, `??` after a chain tests only the chain (4.4), a chain's value stands where only a pointer may as written, and a string literal is not converted, which the C compiler then checks; for an `[[exact]]` argument it is an error. With `#define CAT(a, b) a##b`, `CAT(a, b).x` warns `Cove cannot tell the type of this operand, so '.x' is printed as written: libclang reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments`, and `half_get() ?? 0`, for a header's `_Float16 half_get(void)`, `Cove cannot tell the type of this operand, so '??' takes it for a pointer: the C type '_Float16' is one Cove does not model`. A member of such a value, and a `??` or a name whose warning was given, have the same type Cove cannot tell, which warns no more, so `u.a.b` warns at `.a` only, while an `[[exact]]` argument of it is still an error. Such a type cannot be a type argument (8.3). An expression whose type an earlier error left unknown gets no warning.
- An unqualified name that no local and no Cove declaration gives is placed by the first rule that applies:

    1. A visible C name of the other kind is an error: a type used as a value, as `int k = size_t;` or `int k = u8;` with a header's `#define u8 unsigned char`, or a value used as a type.
    2. A visible C name names it: `printf`, `stdout`, or a function a header of the module declares.
    3. A name that the module's C file declares or defines, although the module does not see it, names that declaration, typed, with a warning (above): `size_t` in a module that imports only `stdio.h`, or `low_value()` two imports away from the module that imports `low.h`; one that starts with `__`, as `__off_t`, is passed to the C compiler as written, with a type Cove cannot tell (above), whose reason says that an `import c` line of the module can list it. The C symbol (3.6) of a function or variable of the module or of a module it imports, which the generated C declares, an `[[export]]` name, names that function or variable, and its uses are checked as the Cove name's: `plus(1)` for `[[export("plus")]] int add(int a, int b)` is an error, `'plus' takes 2 arguments, but 1 was given`, and `plus` is no type. A generic's export name names no declaration, since its copies have names of their own (8.5).
    4. Any other name is asked of libclang, with the build's flags, after the module's C file. A name it knows, as a macro, a builtin, a keyword, a value or a type, is passed to it as written, with a type Cove cannot tell, whose warning, where a type is needed (above), says that only the compiler knows it: `__builtin_expect`, `__LINE__`, or a declaration that only that compiler's headers give; `__func__` written in Cove code gives the Cove function's name (7.4). clang counts the C library's functions among its builtins, but C23 requires a declaration before a call, so such a name with no declaration, as `memcpy` in a module whose C file has no `string.h`, is a name it does not know. A name it does not know is an error, `'twise' is not declared`, with a note when a module the file imports declares it, or when a module exposes it as a C name: `printf` in a module whose C file has no `stdio.h`. When libclang cannot read the module's C file, the name gets a warning that Cove cannot tell whether it is declared, with the reason, which its type gives too. libclang is asked before type checking.

    A `_` that a destructuring assignment discards names nothing (6.3). A qualified `m::name` keeps the rules of 2.5.

- Macros are a C feature, not a Cove one (their calls and the names they replace: below), but an object-like macro that is an expression has a type, and so has a call of a function-like macro (above), so `.` auto-derefs them like any pointer: `stdout.x` lowers to `stdout->x`, and `FIRST(nodes).value` to `FIRST(nodes)->value` (4.1). A macro whose expansion names a local or a parameter where it is used, directly or through the macros it reaches, is typed there, with that local, as C reads it: with `#define HERE here` and a local `P *here`, `HERE.y` is `HERE->y`, and with a header's `#define CUR cursor` and `extern long cursor;`, `CUR` beside a local `int *cursor` is an `int *`. A block-scope enumerator or tag it names, which Cove does not declare to libclang, or a local whose type depends on a type parameter, gives it a type Cove cannot tell (below).
- A call of a function-like macro, unqualified or as `m::name`, passes the arguments the C preprocessor splits: at each `,` outside parentheses, brackets and braces counting for nothing, an empty argument included. Their number follows C23: exactly the macro's parameters, or at least its named ones when it ends in `...`, so `MAX(1)` with `#define MAX(a, b) …` is an error, `'MAX' takes 2 arguments, but 1 was given`, as is `NONE(1)` with `#define NONE() 0`, while `OPT()` passes one empty argument to `#define OPT(x) …`. Each argument is read by how the macro's expansion uses it, as libclang answers for a call of the macro with marker arguments, with the build's flags:

    - A value, or where C reads either, a value or a type, is resolved and checked like any argument: `lenght` in `MAX(lenght, 0)` and in `CAST(long, lenght)` with `#define CAST(T, x) ((T)x)` is not declared.
    - A type, where only a type may stand, is resolved as a type, so `va_arg(args, my_t *)` reports `my_t`; an argument that is no type there is an error. Such an argument may name a type declared later in the file, as `offsetof(Later, x)` at file scope.
    - A member name of another argument, or a path of `.` and `[]` from it, as in `offsetof(struct Pair, b)` and `offsetof(Circle, base.x)`, or `f` in `GETF(s, f)` with `#define GETF(s, f) ((s).f)`, is checked against that argument's members as C declares them, its pointer levels removed, and printed as written, so a variable `b` of the module does not change it; its index expressions are values.
    - An argument C looks nothing up in, one the expansion drops, as `assert`'s under `NDEBUG`, stringizes, pastes into a name, declares, as `x` in `DECLARE(x)`, or uses as a label or a tag, is not compiled as Cove: it is neither parsed, resolved nor checked, and it is printed as written. So `NAME(any tokens at all)` with `#define NAME(x) #x` is valid, and under `NDEBUG`, `assert(p == self._last)` is valid where `_last` is declared only `#ifndef NDEBUG`.

    An argument that Cove's grammar continues past a `,` the preprocessor splits at, as the compound literal in `FWD((struct P){1, 2})`, is one argument with the use its pieces share; when the macro uses them differently, it is checked as one expression with a warning. A call of a name that nothing the frontend reads declares asks libclang the same of its name arguments, so `__builtin_offsetof(struct Pair, c)` reports `c`; when libclang does not know the callee, which only the C compiler declares, such an argument gets a warning that Cove cannot tell how it is used, and is left to the C compiler. A type argument is written and lowered like any other type, so a Cove type prints as its C name. Passing a type to a function is an error. A call is read as the module's C file leaves the macro; libclang reads it so too. Where a macro has several definitions of different texts, the one in effect is the one libclang expands there. After a header's `#pragma pop_macro`, libclang records no expansion of a definition it restores after an `#undef`, a definition whose replacement does not balance its brackets is not expanded, and none is where libclang cannot parse the probes, so Cove reads the name by its last definition and says so where that matters: a call of it is not counted or read by role, with a warning, `Cove cannot tell which of the definitions of 'F' is in effect here, so it does not check this call's arguments`; a local, parameter, label or field of its name gets one that Cove cannot tell whether it replaces it; and a use in text other modules read, a header or a copy, gets one that where a module that defines it otherwise reads the text, it gets the last definition. An object-like one still has the type of its expansion there.

- A local, a parameter, a label, a field or a member name may not be spelled like a macro of the module's C file where Cove prints it: its headers', and the macros the C compiler predefines or a `-D` flag defines. An object-like macro counts anywhere, a function-like one only where a `(` follows the name, at a call through a local, a parameter or a field, or a parameter declared `int cb(int)`: `int limit = 0;` with `#define limit 4` in a header is an error, `'limit' cannot be a local, a parameter or a label in this module: 'names.h' defines it as a macro, which replaces it in the generated C`. A field of a type definition is checked against the headers, which the types header holds, and its uses in each module against that module's C file, so `bx.slot` is an error in a module whose C file defines `slot` although the module that defines the struct does not. A C struct's member that an object-like macro defines, as glibc's `st_mtime`, keeps C's meaning (5.1), typed by C at the use: `s.st_mtime` has the type of `s.st_mtim.tv_sec`. A member call that a function-like macro replaces is an error, whatever the type of the value before `.` or `->`, since the C preprocessor expands the macro there: with `#define at(i) v[i]` in `pt.h`, `q.at(1)` is `the member 'at' is called here, but 'pt.h' defines it as a function-like macro, which the C preprocessor expands at this call; to call the member, put it in parentheses, as in '(s.at)(…)', which the preprocessor does not expand, or write what the macro expands to`; write `q.v[1]`, or `(q.at)(1)` for a member `at` of the struct, which C does not expand either. A function-like macro counts there only before `(`, so `p.foo` with `#define foo(x) (x)` is the struct's own member, or the error that it has none. A member of a value whose type Cove cannot tell (above) that is not such a call gets a warning, in place of the one for its `.`, that Cove cannot tell whether it is the member that the macro defines, as for a C struct, or one the macro replaces, and why: `Cove cannot tell whether 'slot' is the member that 'names.h' defines as a macro, as for a C struct, or one the macro replaces in the generated C: libclang reports "use of undeclared identifier 'ref_box'" for this call of 'REF' with stand-ins for its arguments`. Rename the name. Nor may a macro replace the C name of a Cove declaration (3.6) in the C file of a module whose generated C declares it, in its headers, as the module's code prints the name below them: with `twice.h`'s `#define twice(x) ((x) * 2)` in the C file of `main`, which imports `lib`, lib's `[[export("twice")]] int g(int x)` is an error, `function 'g' cannot have the C name 'twice' in module 'main': 'twice.h' defines it as a function-like macro, which replaces it in the generated C`. A module's text keeps its meaning in the other modules' C that includes it, its header, its types and its inline and generic copies: around that text, the generated C gives each name it spells, each name a macro among them reaches and each a `##` forms from a call it spells, the macro its module has there, undefined or defined again where the file that reads the text has another, and restores the including file's after (8.5); a header, whose readers are not known when it is printed, does so where the C file of a module that reads its module's headers, after its imports', defines the name otherwise after its headers.
- An identifier directly before a string literal, or directly after one on the same line, is a piece of that literal, which C concatenates once its macros expand: `printf("%" PRId64 "\n", n)`. The piece is resolved like any other name (above), so a misspelt `PRId46` is not declared. One that names a local, a Cove declaration, a predefined function name such as `__func__`, a C function, variable or constant, or a function-like macro is an error, `'count' cannot join the string literal next to it: only a macro that expands to a string literal can`. A literal of unprefixed literals alone has C23's type, a `char` array. Any other has the type libclang gives it in the module's C file as it stands on the literal's line, since a prefix's type depends on the target: `L"ab"` is an array of the target's `wchar_t`, and `u8"é"` one of `unsigned char`, C23's `char8_t`, so it is no `Str` (7.7). Pieces that C does not read as one literal, as a macro that expands to a variable or literals with two different encoding prefixes, are an error that gives libclang's reason. A literal with a piece libclang does not know, which the C compiler is asked about (rule 4 above), has no Cove type.
- `#include` is an error in a Cove file (7.1): a module comes in with `import`, a C header with `import c`. An include that depends on a condition, as under `#ifdef _WIN32` or `__has_include`, goes in a C header of your own, which the module imports.

## 2.5 Qualified names

Names from an imported module are used with `::`, prefixed by the module's name. Names declared in the current module are used unqualified.

```cove
import net::http;
import net::tls as t;
import io { print };

http::Request req = http::Request::new();
http::Response res = http::get("example.com");
t::Session s;
print("done");
req.send();          // methods need no qualification
```

- `import a::b;` binds the last path segment, `b`, as the module name in this file.
- `import a::b as x;` binds `x` instead. Use this when two imports end in the same segment.
- `import a::b { n1, n2 };` also makes the listed names usable unqualified. `b::n1` still works.
- `import a::b { n1, n2 as z };` makes `b::n2` usable unqualified as `z` instead of `n2`. `n2` alone is not bound, and `b::n2` still works. The alias stands for `b::n2` wherever an unqualified imported name may appear: with `import geo { Point as P };`, `P p;`, `struct P p;`, `P::new()`, `impl P` and `compose P base;` all refer to `geo::Point`. `n as n` is the same as `n`.
- A listed name may also be a C name or macro that `a::b` passes on (2.2, 2.4): `import std::libc::io { FILE };`. The file sees it unqualified anyway, so the list checks that `a::b` exposes it and binds nothing; a C name cannot be renamed with `as`, though `FILE as FILE` is the same as `FILE`. A listed name may not contain `__` (3.6), so a C name starting with `__` cannot be listed; `import c "h" { __foo };` makes one visible (2.4). As anywhere, a Cove declaration of the same name hides it, without an error, except a name `*` brings (below).
- `import a::b { * };` makes usable unqualified every name for which `b::name` names a Cove declaration: the exported declarations of `a::b` and what it passes on (2.2), as if each were listed, and `b::name` still works. `*` is the only entry of its list, and a C header's list cannot hold it (2.4). The C names `a::b` makes visible need nothing, since the file sees them unqualified already (2.4); a Cove name `*` brings hides a C name the file sees, as a listed one does, unless another import lists that C name. A `static` declaration is not brought, nor one whose name starts with `_`, also in a test file (7.9); `b::name` and a list still reach either where they may. A declaration of the module, or a name another import lists, a Cove declaration or a C name, hides a name `*` brings, without an error. A name for which two different declarations are found through `*`, from two imports or from two modules `a::b` re-exports at the same depth, is an error where it is used unqualified, and only there; a declaration reached twice counts once. With `a` holding `int n; int k; int x;`, `b` holding `int n; int k;` and `c` holding `int k;`, a file with `import a { * }; import b { * }; import c { k };` and its own `int x;` sees:

    | Use | Names | Why |
    |---|---|---|
    | `n` | error: ambiguous | `a` and `b` both give it through `*` |
    | `a::n` | `a`'s `n` | a qualified name is unaffected |
    | `k` | `c`'s `k` | a listed name hides what `*` brings |
    | `x` | the file's own `x` | a declaration of the module hides what `*` brings |

- Qualified names work everywhere a name can appear: types (`http::Request r;`), functions, constants, traits (`impl io::Writer for Logger`) and static functions (`http::Request::new()`).
- Method calls with `.` never need qualification, because methods are found through the type of the receiver (3.4).
- Module names have a namespace of their own in each file, and a module name is looked up only directly before `::`. A bare name never refers to a module, so a variable, function, parameter, local, type or C name may have the same name as a module: with `import util::io;`, `int io = 3;` is allowed and `io::answer()` still calls the module's function. Two imports that bind the same module name are an error.
- Before `::`, a module name wins over a type or trait of the same name: with `import lib;` and a struct `lib` in the file, `lib::f()` names module `lib`'s `f`. The struct's static functions are then reached through a typedef (`typedef struct lib L;`, `L::f()`) or as `Self::f()` inside its impls. A trait of that name is reached by importing the module under another name with `as`.
- A name made usable unqualified by `import a::b { n };` shares the file's namespace with the module's own declarations. A clash between it and a declaration of the module, or another unqualified imported name, is an error. An alias counts under its new name: `{ n as z }` clashes with a declaration named `z`. Names that `*` brings follow the softer rule above.
- In a module `m` that passes others on (2.2), `m::name` names `m`'s own declaration `name`, `static` or not. Without one, it searches by depth, as member lookup does (5.2): depth 1 is the modules whose import lines `m`'s export lines name, depth 2 the modules theirs name, and so on. The shallowest depth with a declaration wins; two different declarations there make `m::name` an error where it is used, and a module reached by two paths counts once. An import line that export lists name only for some names takes part only for those names, and for those it is searched as a module passed on whole is. A `static` declaration is not passed on and hides the name in the modules its own module passes on. In a test build a test file's `m::name` also names `m`'s own `static` declarations (7.9). A brace list `import m { name };` lists whatever `m::name` names, a Cove declaration or a C name. With `mid` holding `import a; import b; export a; export b; int n;`, `a` holding `import c; export c; int x; int y;`, `b` holding `import c; export c; int x;` and `c` holding `int y; int z; static int s;`, a file with `import mid;` sees:

| Use | Names | Why |
|---|---|---|
| `mid::n` | `mid`'s `n` | `mid`'s own declaration (depth 0) |
| `mid::y` | `a`'s `y` | depth 1 (`a`) beats `c`'s `y` at depth 2 |
| `mid::z` | `c`'s `z` | depth 2, reached through `a` and `b`: one declaration |
| `mid::x` | error: ambiguous | `a` and `b` both declare it at depth 1 |
| `mid::s` | error: no declaration | `c`'s `s` is `static`, so nothing is found |

With lists: `mid` holds `import a; import b; export { a::y, a::z, a::w }; export b;`, `a` holds `import c; export c; int x; int y; int w;`, `b` holds `int x; int w;` and `c` holds `int y; int z; int v;`. A file with `import mid;` sees:

| Use | Names | Why |
|---|---|---|
| `mid::y` | `a`'s `y` | listed; `a` declares it at depth 1, so `c`'s `y` at depth 2 loses |
| `mid::z` | `c`'s `z` | listed; `a` does not declare it, so the search goes on into `c`, which `a` passes on (depth 2) |
| `mid::x` | `b`'s `x` | `a`'s list does not name `x`, so only `b` passes one on |
| `mid::w` | error: ambiguous | `a` (listed) and `b` (whole) both declare it at depth 1 |
| `mid::v` | error: no declaration | not listed, and no module `mid` passes on whole reaches `c` |

- Names from `import c` headers are used unqualified, matching C's single namespace. `m::name` also names a C name that module `m` passes on: those of its `export c` headers, the C names its export lists give, and those the modules it passes on pass on (through an export list, only a listed name), when no Cove declaration is found for `m::name` (above), and lowers to plain `name`: `libc::printf`, `libc::EOF`, `libc::isdigit(c)`. Names that `m` sees only through its plain imports, or through its own headers that it does not pass on, are not reached. It reaches a C name that a Cove declaration hides: with `import std::libc;` and `int remove(int x)` in the file, `remove(8)` calls the Cove function and `libc::remove(path)` the C one.

## 2.6 Finding modules

`import a::b;` looks for `a/b.cove`, or its target file `a/b.<arch>.cove` (2.7), in these places, in order, and the first match wins:

1. The source root.
2. Each directory of the environment variable `COVE_PATH`, separated by `:`. Empty entries are skipped, and a relative entry is taken from the directory `cove` starts in.
3. The system directory: `COVE_HOME` if set, else `../lib/cove` beside the `cove` executable.

The same search applies to every import, wherever the importing module was found. The module keeps its name from the import path, so it is mangled as if it were in the source root. A module and a directory may share a name: `net.cove` and `net/http.cove` are the modules `net` and `net::http`, and importing one does not import the other.

The top-level name `std` is reserved for system modules: `import std::…` looks only in the system directory, and an entry file named `std::…` is an error.

| Import | Files that exist | Result |
|---|---|---|
| `import extra;` | `lib/extra.cove`, `/usr/local/lib/cove/extra.cove` | `lib/extra.cove`, when `lib` is on `COVE_PATH` |
| `import net::greet;` | `source/net/greet.cove`, `/opt/a/net/greet.cove` | `source/net/greet.cove`: the source root comes first |
| `import std::text;` | `source/std/text.cove`, `/usr/local/lib/cove/std/text.cove` | the system directory's file |
| `import std::text;` | `source/std/text.cove` only | error: cannot find module |

## 2.7 Target files

A module may have a version for one architecture in a target file beside its file: `group.x86_64.cove` is module `group` when the build targets x86-64, in place of `group.cove`. In each directory that 2.6 searches, `import group;` takes `group.<arch>.cove` if it exists, else `group.cove`, where `<arch>` is the build's architecture, and the first directory holding either file wins.

- The architecture is the first part of the target triple libclang gives with the build's C flags, so whatever selects the target counts: `--target=aarch64-linux-gnu` in `cflags`, or a package's flag. The names are the triple's: x86-64 is `x86_64` and 64-bit Arm is `aarch64`, which Apple's triples spell `arm64` and Cove reads as `aarch64`. There are no names for operating systems.
- Where the compiler gives no triple, as when it cannot be started, the target is unknown: an import of a module whose search directory holds a target file of it is an error, as Cove cannot tell which file is the module, and an import of any other module takes its file.
- The target is asked with the build's own flags, before the flags of the packages it imports (2.4) are known. When those flags make the compiler give another triple, the build is an error: give the target in the build's flags instead.
- A target file is the whole module: it has its own imports, and nothing of `group.cove` is read when it is used. Both files should declare the same names with the same types, which the compiler does not check. Generated C, diagnostics and `cove deps` name the file that was read.
- A target file is never a module of its own: `group.x86_64` is not a valid module name, so no import names it, and naming it as an entry file is an error. An entry file, such as a project's `source/main.cove`, a file named on the command line or a test file (7.8), is used as named, with no target file.
- A module may have target files only: `simd.x86_64.cove` alone is module `simd` on x86-64, and on any other target `import simd;` cannot find the module.

| Files | Target | Module `group` is |
|---|---|---|
| `source/group.cove`, `source/group.x86_64.cove` | `x86_64` | `source/group.x86_64.cove` |
| `source/group.cove`, `source/group.x86_64.cove` | `aarch64` | `source/group.cove` |
| `source/group.x86_64.cove` only | `aarch64` | error: cannot find module |
| `source/group.cove`, `lib/group.x86_64.cove` with `lib` on `COVE_PATH` | `x86_64` | `source/group.cove`: the source root comes first |

## 2.8 Documenting C names

A module documents the C names that its own `import c` headers bring with a doc statement: a doc comment, then `[[doc(…)]];` at file scope, naming them. Hover, completion, `cove query show` and the API reference then show that comment for the names, in place of the header's comment.

```cove
import c "math.h";
import c "time.h";

export c "math.h";
export c "time.h";

/**
 * The sine of `x`, in radians. `sinf` and `sinl` do the same for `float` and `long double`.
 *
 * Parameters:
 * - `x`: the angle.
 *
 * Returns:
 * - `double`, `float`, `long double`: its sine.
 *
 * Cost:
 * One call of the C library.
 *
 * See: C23 7.12.4.6.
 */
[[doc(sin, sinf, sinl)]];

[[doc(struct tm)]];          // A broken-down calendar time. See: C23 7.29.1.
[[doc(struct tm.tm_year)]];  // The years since 1900. See: C23 7.29.1.
```

The grammar:

```text
doc-statement:  '[' '[' 'doc' '(' entry (',' entry)* ')' (',' 'optional')? ']' ']' ';'      at file scope only
entry:          tag-keyword? identifier ('.' identifier)?
tag-keyword:    'struct' | 'union' | 'enum'
```

- The statement is C23's attribute declaration (C23 6.7), which declares nothing. Cove gives the attribute `doc` its meaning and prints no C for the statement, as for its other attributes. A `[[` followed by `doc(` starts a doc statement when `;` follows its attribute specifiers.
- `doc` and `optional` are attributes of the doc statement only. Elsewhere, as on a declaration, a struct member or a statement in a function body, each is an error that shows the statement's form. Attribute names are not keywords, so an identifier `doc` keeps its meaning.
- An entry is a name, a tag with its keyword, or a member after `.`, named by its tag or by a typedef of its struct or union: `memcpy`, `struct tm`, `struct tm.tm_year`, `div_t.quot`. A member of an anonymous member counts as a member of the enclosing struct or union.
- Each entry names a C name or tag that the module's own `import c` headers make visible to it (2.4), after their `__` lists, as a bare entry of an export list does (2.2). A member entry needs its struct or union there and the member among its fields. Anything else is an error, such as a name that only an imported module's headers bring.
- A statement needs a doc comment, found as a declaration's is: a comment at the end of its last line, else a comment alone on the lines directly above its first line. A statement without one is an error.
- A name, tag or member is documented once in a program; a member is one member whether an entry names its struct or union by its tag or by a typedef. A second entry of it, in the same statement, another statement or another module, is an error at the later one, in the order the program loads its modules, with a note at the first.
- `optional` after `doc(…)`, in the same brackets, allows names that a target lacks. An entry that the module's C file does not declare documents nothing, and so does a member that the build's struct or union lacks. An entry that the C file declares is checked as in a plain statement. No other attribute may follow `doc(…)`.

| Module | Statement | Result |
|---|---|---|
| `import c "string.h";` | `[[doc(memcpy)]];` under a doc comment | documented |
| `import std::libc::string;` only | `[[doc(memcpy)]];` | error: not a C name of this module's own headers |
| `import c "time.h";` | `[[doc(struct tm.tm_yaer)]];` | error: `struct tm` has no member `tm_yaer` |
| `import c "math.h";` | `[[doc(FP_FAST_FMA, FP_FAST_FMAL), optional]];` | each documented where the build defines it, else nothing |
| `import c "string.h";` | `[[doc(memcpy)]];` with no comment | error: no doc comment |
| `import c "string.h";` | `[[doc(memcpy)]] int x;` | error: `doc` stands in a statement of its own |
| `import c "string.h";` | `[[doc(__builtin_expect)]];` | error: not a C name of this module's own headers; the compiler explains clang's builtins itself |

The comment documents each name at every place a C file of the program declares it, in each program that loads the documenting module. Hover shows the header's declaration, then the comment, as Markdown. The comment is looked up by the place and the name in its name space of C (C23 6.2.3), a member's within its struct or union and a tag's apart from other names, so of the names one place declares, as `sin` and `sinf32` in glibc's `math.h`, only those a statement names show it, and a member, a tag and a function of one name that one macro call declares each show their own comment. Two different declarations of one macro, typedef or tag name in one program share the comment.

The comment follows the layouts of [the code conventions](../conventions.md#c-names): the layout of a function where a function or function-like macro is among the entries, else a type's prose; both end with a `See:` reference.
