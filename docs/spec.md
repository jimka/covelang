# Cove Language Specification

Oct 21, 2026 · Jimmy Karlsson

## 1. Overview

Cove is the C of section 7.1 plus seven additions: file-level modules, impl blocks and traits that attach functions to struct types, automatic pointer dereferencing on member access, struct composition with member promotion, must-use return values by default, multiple return values, and generic functions, structs and impls, with trait bounds and operator traits. What this document does not specify means what ISO C23 says. This document states the rules; the [design rationale](rationale.md) explains why each feature is shaped as it is.

**Goals**

- Every addition lowers to plain C with no runtime support and no hidden allocation.
- C interop stays zero-cost: same ABI, same layout, callable from and to C.
- Most valid C remains valid Cove (see section 7 for exceptions).

**Non-goals (v0)**

- Dynamic dispatch, exceptions, garbage collection.
- Replacing the C preprocessor beyond what modules require.

File extension: `.cove`. Compiler command: `cove`. Repository: `covelang`.

## 2. Modules

Each `.cove` file is one module, named by its path relative to the directory it is found in (2.6), and a target file stands in for it on its architecture (2.7). All imports appear at the top of the file, then its export lines, before any declaration.

An entry file named on the command line whose name does not end in `.cove`, such as a script ([Building Cove programs](build.md#scripts)), is the module `main`: it is named as if it were `main.cove` in its directory.

```cove
import geometry;                    // geometry.cove
import net::http;                   // net/http.cove
import net::tls as t;               // alias, see 2.5
import io { print, Writer as W };   // selective import, Writer renamed W
import shapes { * };                // every name shapes exports, unqualified, see 2.5
import text::format;
import text::style { Color };
import c "stdio.h";                 // C header, see 2.4
import c "zlib.h" link "z";        // C header and library, see 2.4
import c "png.h" pkg "libpng";     // C header and pkg-config package, see 2.4
import c "lw.h" { __lw_word };      // C header, exposing a name with '__', see 2.4
export text::format;                // pass on a module, see 2.2
export { Color };                   // pass on a name, see 2.2
export c "zlib.h";                  // pass on a C header, see 2.2

struct Point { float x; float y; }
```

### 2.1 Placement rule

A file consists of an import section followed by declarations. Only comments, blank lines, `import` statements and then export lines (2.2) may appear in the import section. An `import` after an export line is a compile error, `imports come before export lines`, and so is an `import` after any other token, `imports must come before all declarations and preprocessor lines`, and an export line after any other token, `export lines come right after the imports, before any declaration or preprocessor line`.

This lets the compiler read every file's dependencies with a cheap pre-pass, before full parsing.

The import section may also hold, as the file's first line, an interpreter line: a line whose first two characters are `#!`, such as `#!/usr/bin/env -S cove run`. The compiler ignores it, so that the file can run as a script; it still counts as a line for line numbers.

### 2.2 Visibility

- Every top-level declaration not marked `static` is exported.
- `static` keeps its C meaning: visible only within the module. A file-scope `constexpr` object is `static` too, as its internal linkage in C makes it (C23 6.2.2): with lib's `constexpr int LIMIT = 4;`, `lib::LIMIT` is an error, `'LIMIT' is static in module 'lib', as a file-scope 'constexpr' object is in C (C23 6.2.2)`. An enumerator gives other modules a constant.
- A name that starts with `_` is exported like any other, and internal by convention: its module, its library and their copies use it, programs do not. `*` does not bring it (2.5), and editor completion offers it only in the file that declares it ([editors](editors.md#completion)).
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

struct Rect { float w; float h; }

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

### 2.3 Namespace and cycles

- Each module is its own namespace. Two modules may export the same name; they are told apart by qualification (2.5).
- Import cycles are allowed. The compiler collects all declarations of all modules first, then reads the expressions of file-scope declarations and checks function bodies, so forward declarations are never needed. A type declared below or in another module may stand in an initializer, an array size, an enumerator's value, a bit-field's width, `typeof`, `alignas`, `_Atomic`, an enum's fixed type and a `static_assert`: `static_assert(sizeof(Later) == 4);` above `struct Later { int v; }`, or `int sizes[sizeof(geo::Point)];`. So may a file-scope `constexpr` object declared below, wherever a constant may stand: in a function body, an array length, another constant's initializer and a type definition, unless, for a type definition, its type or initializer names a function or variable, directly or through another constant, as `sizeof(table)` does (7.4).
- A declaration's own form is read before the module's declarations and imports. Where that form turns on whether a name is a type, as a parameter `int (Later)`, which C reads as a function type when `Later` names one (C23 6.7.7.3), or on whether a call names a C macro, as `VEC(int) *p;` where an import list gives a Cove `VEC` (2.4), a name that the declarations and imports make other than Cove read it is an error at that place: `Cove read 'Later' here as a name, as it reads this declaration before the module's declarations and imports, which make it a type`.

### 2.4 C headers and the preprocessor

- `import c "header.h";` reads a C header's declarations through Clang and makes them visible in the module; an `export c "header.h";` line passes them on to the modules that import it, and an export list the names it lists (2.2). A module's headers are read, and included in the generated C, after the headers of the modules it imports, directly or not, so a header may rely on them: with `import std::libc;`, `import c "jpeglib.h";` works, although `jpeglib.h` needs `stdio.h` included first. These headers, the module's own and its imports' at any depth, make up the module's C file, and its generated C includes them and no other module's: a header's macros reach only the modules that import its module, directly or not, and a header that only a test file imports does not reach the code under test. Names that start with `__`, which C reserves for the implementation, are left out, but their types stay available inside the C types that use them. A module makes such a name visible by listing it (below). An object-like macro whose expansion is an expression has the C type of that expansion, as it reads at file scope after all the headers of the module's C file: `INT_MAX` and `EOF` are `int`, `NAN` is `float`, `SIZE_MAX` is `unsigned long` on 64-bit Linux, `stdout` is `FILE *`, `errno` is `int`, `NULL` is `void *`, and with a header's `#define GREETING "hi"`, `GREETING` is a `char` array like a string literal. An object-like macro whose expansion is a type is a type name with that type: with a header's `#define u8 unsigned char`, `u8 *p = buf;` declares `p`. An object-like macro whose expansion is neither an expression nor a type (a keyword, an attribute, nothing) has no Cove type; a call of a function-like macro is read as the C file reads it (below). Every macro hides a declaration of the same name, is visible where the header's other names are, works as in C, unqualified or as `m::name` (2.5), and is printed as written.
- What a header makes visible depends on where its module was found (2.6). In a module of the source root, a header makes visible its own declarations and those of its private files: the files it includes through private files only. A private file is in a directory named `bits`, has a name that starts with `_`, or has the header's own name, as a wrapper header reaches the real one with `#include_next`. Every `#include` counts, also one an include guard skips, so a header makes visible its names even when a module it imports, or another of its module's headers, included it first. So does a declaration that a header repeats under a conditional of its own: a header makes visible what it declares read alone, after none of the C file's other headers, so with glibc `import c "unistd.h";` brings `off_t` and `SEEK_SET` also after a module it imports read `stdio.h`, whose copies come first. Where such a header does not compile alone, as one that needs another header included before it, a name the module cannot otherwise see warns that Cove cannot tell whether the header declares it: `Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: …`. With glibc, `import c "stdio.h";` makes `FILE`, `EOF`, `stdout` and `printf` visible, but not `size_t` or `NULL`, which `stdio.h` takes from `stddef.h`; `import c "stddef.h";` or `import std::libc;` provides them. In a module found in `COVE_PATH` or the system directory, a header also makes visible what the headers it includes declare, at any depth (`stdio.h` brings `size_t`), every `#include` counting here too, and what it declares alone, so also what a header of a module it imports included first: this is C's meaning, so a library reads its headers the same way in every program, and `import std::libc;` gives every name of the C standard library headers it imports. The modules of the source root get C's meaning too with `c_visibility = "transitive"` in `cove.project`, or `--c-visibility transitive` (docs/build.md).
- `import c "header.h" link "a", "b";` also links the libraries `a` and `b` (`-la -lb`) into every program that contains the module. Each library is linked once. Libraries named by importing modules come before those named by the modules they import, so a module that wraps a static library imports the modules wrapping the libraries it uses. A module that holds only such a line and the export line that passes it on is a binding module: `zlib.cove` holding `import c "zlib.h" link "z";` and `export c "zlib.h";` is all a user needs, who writes `import zlib;` and calls `deflate`.
- `import c "header.h" pkg "p", "q";` names pkg-config packages. A package string is the package's name, or its name, a comparison and a version separated by single spaces, as pkg-config writes a requirement: `pkg "libpng >= 1.6"`; the comparison is `>=`, `<=`, `=`, `!=`, `<` or `>`, and any other form is an error. Every compile of a program that contains the module gets each package's compile flags (`pkg-config --cflags`), which also apply when `cove` reads the headers, and the link gets its link flags (`pkg-config --libs`) in the place a `link` library named there would take. Each package is listed once by its name, however many imports name it, so pkg-config runs once for its compile flags and once for its link flags, and each of the two runs gets every requirement the program's imports state for it. pkg-config decides whether the installed version meets them, and when it cannot give the flags, the error names the package and each requirement that states a version. An import may have both clauses, `link` first. A project may give a package's flags in `cove.project` instead, and then pkg-config is not asked and no version is checked (docs/build.md). A binding for a library that ships a `.pc` file is then two lines: `png.cove` holding `import c "png.h" pkg "libpng";` and `export c "png.h";`.
- `import c "header.h" { __a, __b };` makes the listed names visible like the header's other names, although they start with `__`: typed, visible in the module, passed on by an `export c "header.h";` line (2.2; an export list cannot list such a name), and then reachable as `m::__a` (2.5). Each listed name must start with `__`, and one of the module's own `import c` headers must declare it or define it as a macro, itself or through any header it includes, private or not, also in a module of the source root and when a header of a module it imports included that file first; anything else is an error. A listed name cannot be renamed with `as`. The list goes before `link` and `pkg`: `import c "zlib.h" { __x } link "z";`.
- A C name or tag that the module's C file declares but that the module cannot see, because a module two imports away brings it or a header includes it without making it visible, is used as declared and typed, with a warning that names a module that exposes it, to import, or else, for a name of another module's own header that the module does not pass on, where that header makes the name visible to the module, so that importing the header there helps, that module and the lines to write, `'deflate' is not visible here; module 'zlib' imports "zlib.h" but does not export it: write 'import c "zlib.h";' here, or 'export c "zlib.h";' in module 'zlib'` (the `export c` fix only for a module of the source root that the module imports directly, where it helps), or else the file that declares it and the header line that brings that file: `'low_value' is not visible here; module 'low' exposes it: import it`. A name or tag that starts with `__` gets no warning and stays unbound, as above.
- `struct X`, `union X` or `enum X` with no Cove declaration names the tag a header declares, which the module's C file must declare: one that only other modules' C files declare is an error, `'struct tm' is not declared in this module's C`, since the module's C would name another, incomplete type. A tag no header of the program declares is a new incomplete type, as in C: `struct node *next;`. An export list passes on no tag (2.2), so its importers get the warning above.
- A C tag means the definition the module's C file reads. Two headers of a program may define a tag of one name differently, as two translation units of C may, and each module sees the members of its own. Where the module's C file only declares the tag, it is incomplete there, as in C, also when a header of another module defines it: a member access, `sizeof` or `alignof` of it is an error that names the headers that define it, `'struct node' is incomplete here: this module's C file declares it but does not define it; 'a.h' and 'b.h' define it`, or says that none does. A pointer to it is the same type as a pointer to a definition of its kind and name, as C has it for a tag declared in one translation unit and defined in another, so it passes to the functions of the modules that define it, and a module that reads a definition reads that definition's members through it. For the same reason a method or trait impl written on it applies to its definitions too, after their own impls, and a trait implemented for both is a second impl of one type (3.3).
- A macro that a `-D` flag defines is a C name of every module, visible and typed like a `#define` of the module's C file read before its headers, so a header's definition of the name wins; a later `-U` flag removes it. With `--cflag -DBUF=64`, `BUF` is an `int` constant (7.13).
- A Cove file defines no macros: `#define`, `#undef`, `#pragma push_macro` and `#pragma pop_macro` are errors wherever they stand, also on a line the build skips, since macros are C, not Cove. A constant is a `constexpr` or an `enum`, a function-like macro an `inline` function or a generic (8), a type a `typedef`; a configuration macro, as `_GNU_SOURCE`, is a `-D` flag in `cflags`, and a macro that has to stay a macro goes in a C header brought in with `import c`. The error says so: `'#define' cannot be used in a Cove file: use 'constexpr' or an 'enum' for a constant, …`. libclang, the front end of the clang that the build compiles with, decides, with the build's flags and after the module's headers, which lines each `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef` and `#else` of a file keeps, and Cove reads only those lines, as if the others and the conditionals were not there, and prints them without the conditionals. So the two definitions of `pick` in `#ifdef FAST` … `#else` … `#endif` are one function, and code on a line the build skips is not checked: for this build it does not exist. When libclang cannot parse C with the build's flags, the build stops with an error at the file's first conditional or `#error`, since Cove cannot tell which code the program has; an error libclang reports at a line, as an active `#error`, is reported there. A file's `#error` and `#warning` lines, and the `#pragma` lines of its function bodies, stay where they stand in the module's `.c`; any other preprocessor line is an error (7.1). A macro has the definition the headers leave, the last one, a later header's redefinition or `#undef` included, the same in the `.c` and in the headers Cove prints: after `a.h`'s `#define limit 4` and `b.h`'s `#undef limit`, `int limit = 0;` is a local, and where a header undefines another header's macro, a use of the name names the declaration the macro hid, as `isalpha` after a header that has `#undef isalpha`, whose call takes values (below), and is an error when no visible declaration has that name. A `#error` that applies, an `#if` without its `#endif` is an error at its line.
- A call of a function-like macro of the module's C file, by an unqualified name that no Cove declaration gives, or as `m::name` where the import `m` exports the macro and declares no `name` (2.5), is what libclang reads it as after that C file, with the build's flags: a type, a statement that declares names, or an expression of the type C gives it.
    - A call that names a type is a type specifier, printed as written, its arguments being C tokens. With `#define VEC(T) struct vec_##T`, `VEC(int) *p = make();` declares `p`, a `struct vec_int *`, as `m::VEC(int) *q` declares `q` where the import `m` exports `VEC`, and `static VEC(int) *g;`, a member `VEC(int) *items;`, a parameter `VEC(int) *v`, `(VEC(int) *)q`, `sizeof(VEC(int))`, `va_arg(ap, VEC(int))` and `Box<VEC(int)>` take it as a type. Where only a type may come, at file scope, in a struct body or in a parameter list, a call that names no type is an error that says why: for a call that declares names, there or in a block, that Cove reads such declarations only in a function body, and a header read with `import c` can hold them, `'DECLARE_FN(one)' does not name a type: it expands to declarations, which Cove reads only in a function body; put the call in a header and import it with 'import c'`; for any other, libclang's reason.
    - A statement that is such a call and nothing more declares the variables and functions its expansion declares at the statement's own level, typed, as locals of its block: with `#define DECLARE_COUNTER(name) int name = 0`, after `DECLARE_COUNTER(hits);` `hits` is an `int`. An argument that spells a name it declares is C tokens, printed as written; the others are values, resolved, checked and lowered: with `#define DECLARE_INIT(name, v) int name = (v)`, in `DECLARE_INIT(y, helper())` the name `y` is printed as written and `helper` is the Cove function. A value argument sees a name the call declares where C does: in `DECLARE_INIT(n, sizeof n)` the second `n` is the declared one, while in `DECLARE_AFTER(n, n)`, with `#define DECLARE_AFTER(v, name) int tmp = (v), name`, the first is the `n` outside the call. One whose declarations are in a block of its own, as `FD_ZERO(&set);`, declares nothing.
    - Any other call is an expression of the type C gives it, each argument standing for a value of its Cove type: with `#define FIRST(list) ((list)[0])` and `Node *nodes[1]`, `FIRST(nodes)` is a `Node *`, so `FIRST(nodes).value` is `FIRST(nodes)->value` (4.1); `MAX(1, 2.5)` is a `double`, `isdigit(c)` an `int` and `offsetof(struct Pair, b)` an `unsigned long`. A literal, a type, an argument kept as written or not looked up (below) and a name that nothing binds or that names a C declaration stand for themselves. A macro whose replacement is empty or one parenthesized group, as `MAX` and glibc's `assert`, is never a type or a declaration. The value of a statement that is a call is not used, so its type is not asked for.
    - A call whose type C cannot give with these arguments, as `CAT(a, b)` with `#define CAT(a, b) a##b`, which pastes them into a name, has a type Cove cannot tell (below), with C's reason; so has one with an argument whose type depends on a type parameter, and one with an argument whose type Cove cannot tell has that argument's.
- **Types Cove cannot tell.** An expression has a type Cove cannot tell when it has a C type Cove does not model, as `_Float16`; when it is a macro call C cannot type with stand-ins for its arguments (above), an object-like macro whose expansion libclang rejects as a value where it is used, with libclang's error, or a member that an object-like macro which C cannot type replaces; when it is a name only the C compiler knows, or one Cove leaves to it (rules 3 and 4 below), or one a macro call statement declares whose declaration libclang finds invalid; when it is a value of an enum whose underlying type Cove cannot tell (7.4), a decimal integer literal that no standard signed type holds, whose type the implementation chooses (C23 6.4.4.1),; and when an operator, `*`, `[]` or a call computes it from one of these, which passes the type on. Where `.`, `?.`, a method call, `??`, a `?.` chain's value, a conversion to `Str` (7.7) or an `[[exact]]` parameter (7.13) needs the type, a warning says once that Cove cannot tell it, what follows and why: `.` and a method call are printed as written, `?.` and `??` take the operand for a pointer, `??` after a chain tests only the chain (4.4), a chain's value stands where only a pointer may as written, and a string literal is not converted, which the C compiler then checks; for an `[[exact]]` argument it is an error. With `#define CAT(a, b) a##b`, `CAT(a, b).x` warns `Cove cannot tell the type of this operand, so '.x' is printed as written: libclang reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments`, and `half_get() ?? 0`, for a header's `_Float16 half_get(void)`, `Cove cannot tell the type of this operand, so '??' takes it for a pointer: the C type '_Float16' is one Cove does not model`. A member of such a value, and a `??` or a name whose warning was given, have the same type Cove cannot tell, which warns no more, so `u.a.b` warns at `.a` only, while an `[[exact]]` argument of it is still an error. Such a type cannot be a type argument (8.3). An expression whose type an earlier error left unknown gets no warning.
- An unqualified name that no local and no Cove declaration gives is placed by the first rule that applies:

    1. A visible C name of the other kind is an error: a type used as a value, as `int k = size_t;` or `int k = u8;` with a header's `#define u8 unsigned char`, or a value used as a type.
    2. A visible C name names it: `printf`, `stdout`, or a function a header of the module declares.
    3. A name that the module's C file declares or defines, although the module does not see it, names that declaration, typed, with a warning (above): `size_t` in a module that imports only `stdio.h`, or `low_value()` two imports away from the module that imports `low.h`; one that starts with `__`, as `__off_t`, is passed to the C compiler as written, with a type Cove cannot tell (above). The C symbol (3.6) of a function or variable of the module or of a module it imports, which the generated C declares, an `[[export]]` name, names that function or variable, and its uses are checked as the Cove name's: `plus(1)` for `[[export("plus")]] int add(int a, int b)` is an error, `'plus' takes 2 arguments, but 1 was given`, and `plus` is no type. A generic's export name names no declaration, since its copies have names of their own (8.5).
    4. Any other name is asked of libclang, with the build's flags, after the module's C file. A name it knows, as a macro, a builtin, a keyword, a value or a type, is passed to it as written, with a type Cove cannot tell, whose warning, where a type is needed (above), says that only the compiler knows it: `__builtin_expect`, `__LINE__`, or a declaration that only that compiler's headers give; `__func__` written in Cove code gives the Cove function's name (7.4). A name it does not know is an error, `'twise' is not declared`, with a note when a module the file imports declares it, or when a module exposes it as a C name: `printf` in a module whose C file has no `stdio.h`. When libclang cannot read the module's C file, the name gets a warning that Cove cannot tell whether it is declared, with the reason, which its type gives too. libclang is asked before type checking.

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

### 2.5 Qualified names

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

### 2.6 Finding modules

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

### 2.7 Target files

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

## 3. Impl blocks and traits

Impl blocks attach functions to struct types, either directly (inherent impls) or as an implementation of a trait. All calls lower to direct calls of ordinary C functions; there is no dispatch at runtime.

```cove
struct Counter { int n; }

impl Counter {                          // inherent impl
    static Counter new() { return (Counter){ 0 }; }
    int get() { return self->n; }
}

trait Incrementable {
    void inc(int by);
    static Self zero();
}

impl Incrementable for Counter {        // trait impl
    void inc(int by) { self->n += by; }
    static Self zero() { return Counter::new(); }
}

Counter c = Counter::new();   // Counter__new()
c.inc(2);                     // Counter__Incrementable__inc(&c, 2)
int n = c.get();              // Counter__get(&c)
```

### 3.1 Methods and static functions

- A function in an impl block is a **method** and receives an implicit first parameter `self` of type `T *`, where `T` is the impl's struct type. The generated C marks it `[[maybe_unused]]`, so a method that never reads `self` draws no unused-parameter warning from the C compiler.
- A method declared with `const` after its parameter list, `int len() const`, is a **const method**: its `self` has type `const T *`, so the method can be called on a `const` value (3.4). A trait declares a const method alike. `const` on a static function is an error. Inside a const method, `self` is a pointer to `const` as in C, so writing through it is reported by the C compiler.
- A function marked `static` inside an impl block or trait is a **static function** and has no `self`. Inside impls and traits, `static` means only this; it does not mean module-private.
- Inside a trait or impl, `Self` names the implementing struct type.

### 3.2 Inherent impls

`impl T { <function definitions> }`

- A type may have several inherent impl blocks, in any modules (see 3.5).
- Each function name may be defined only once across all inherent impls of a type in the whole program.

### 3.3 Traits

`trait Tr { <function declarations> }` declares a set of required methods and static functions.

- `impl Tr for T { ... }` must define every function the trait declares, with matching signatures (`Self` replaced by `T`) and constness, and nothing else. Each impl function also marks the same parameters `[[exact]]` as the trait's declaration (7.13).
- Each type may implement a given trait at most once in the whole program.
- A trait function may have type parameters of its own, `U apply<U>(U (*f)(int));`; the impl's function must have as many, with the same bounds at each position (8.7).
- Traits are checked at compile time only, and also serve as bounds on type parameters (8.7). v0 has no default method bodies or trait objects.

### 3.4 Calls

Member calls `expr.m(args)` are resolved during type checking:

1. Apply auto-deref (section 4) until `expr` has struct or vector type `T`. First, while `expr` is a pointer, a method of an impl in scope on that pointer type wins (3.8).
2. If `T` has a field named `m`, or `T` is a vector and `m` a swizzle (7.11), it is a field access (existing C behaviour).
3. Otherwise, if an inherent impl of `T` in scope defines method `m`, call it.
4. Otherwise, look among trait impls for `T` in scope. Exactly one must define `m`.
5. Otherwise, repeat steps 2 to 4 for the structs `T` composes, one depth at a time (section 5).
6. `self` receives `&expr`, or the address of the composed field the member was found in. A C variable is an lvalue, and so is a macro, or a call of a function-like macro, whose expansion C can take the address of (C23 6.5.3.2), as libclang answers: with `#define FIRST (g_pairs[0])`, `FIRST.swap()` passes `&FIRST`. If `expr` is not an lvalue, it is stored in a temporary that lives until the end of the full expression; for a promoted method only the composed field the method was found in is stored. If the object `self` points to is `const` (a `const` lvalue, a member or element of one, or after auto-deref the target of a `const T *`), the method must be const (3.1), else it is an error. A copy of a receiver that is not an lvalue is not `const`, so any method may be called on it. `Tr::m(p)` follows the same rule for the object `p` points to.

Qualified forms:

| Form | Meaning |
| --- | --- |
| `T::f(args)` | Static function `f` of `T`, inherent first, then traits |
| `T::Tr::f(args)` | Static function `f` from trait `Tr`'s impl for `T` |
| `Tr::m(p, args)` | Method `m` from trait `Tr`'s impl for the type `p` points to, with `p` passed as `self` |

When a module is bound as `T` or `Tr` in the file, the module wins (2.5): `T::f` names the module's `f`. A first segment that names a type that is no struct, as a C typedef of `unsigned long` or a Cove typedef of `int`, is an error that points to `Self::f()`, how an impl on that type calls its static function (3.8): `'size_t' in 'size_t::make' is a C typedef of 'unsigned long', not a struct or trait; an impl's static functions on it are called as 'Self::make()' inside the impl`; one that names another C name is an error that says so. A method defined in both an inherent impl and a trait impl resolves to the inherent one; the trait version is reachable through `Tr::m`. A method defined by two trait impls for one type must be called in qualified form. A method with the same name as one of its struct's own fields, composed fields included, is an error. A method may share its name with a promoted field, which it then shadows (5.2).

A call passes as many arguments as the callee's prototype has parameters, `self` aside, and at least as many when the prototype ends in `...`; anything else is an error, at the first argument too many or at the callee. A function-like macro takes the arguments C23 counts for it (2.4). A callee of no Cove type, such as a name passed to the C compiler (2.4), takes any arguments, and so does a C function without a prototype, which only a `-std` before C23 gives. A call on a line the preprocessor skips is not checked.

As the first argument of `std::test`'s `mock` and `unmock`, `T::m` and `T::Tr::m` may name a method (7.9).

With an impl of one of `std::ops`'s operator traits, `==`, `!=`, `<`, `<=`, `>`, `>=`, `+`, `-`, `*` and `/` on two values of a struct call the impl's function (8.8).

### 3.5 Impls across modules

Impls may appear in modules other than the one declaring the type.

- **Orphan rule:** `impl Tr for T` must appear in the module that declares `T` or the module that declares `Tr`. This keeps unrelated modules from writing conflicting implementations. A C struct, built-in or pointer type belongs to no module, so any module may implement a trait for one; each has at most one impl of a trait in the whole program (3.3, 3.7, 3.8). For an instance of a generic struct, `impl Tr for Stack<int>`, the module that declares the generic stands in for `T`'s (8.6).
- **Inherent impls** may appear in any module, which allows extension methods. Name uniqueness (3.2) is checked across the whole program.
- **Scope:** An impl's functions can be called only where the module containing the impl is the current module, is imported directly, or is passed on by an export line (2.2), whole or for a listed name, by a module imported directly. Impls in the type's own module are therefore available wherever the type is named directly (`T` or `m::T`), since naming it requires importing its module. Code that only receives a `T` value, or names the type through another module's typedef, must import `T`'s module to call them.

### 3.6 Symbol names

| Declaration | Symbol |
| --- | --- |
| Function, type or global `n` in module `a::b` | `a__b__n` |
| `m` in `impl T` | `<path of T>__m` |
| `m` in `impl Tr for T` | `<path of T>__<path of Tr>__m` |
| `m` in `impl T` or `impl Tr for T`, `T` a C struct (3.7) | `<impl module>__<T>__m` or `<impl module>__<T>__<path of Tr>__m` |
| `m` in `impl T` or `impl Tr for T`, `T` a built-in or pointer type (3.8) | `<impl module>__<T's C-name form>__m` or `<impl module>__<T's C-name form>__<path of Tr>__m`, such as `unsigned_long` or `const_char_ptr` |
| Copy of generic function `f` in module `a::b` (8.5) | `a__b__f__<arguments>` |
| Copy of `m` in `impl<T> S<T>`, `S` in module `a::b` (8.6) | `a__b__S__m__<arguments>`, the impl's arguments first |
| `m` in `impl S<A>` or `impl Tr for S<A>`, an impl on one instance (8.6) | `<impl module>__<instance>__m` or `<impl module>__<instance>__<path of Tr>__m` |
| Instance of generic struct `S` in module `a::b` (8.5) | `a__b__S__<arguments>` |

For example, `new` in `impl Request` in module `net::http` becomes `net__http__Request__new`, and `write` in `impl io::Writer for Request` becomes `net__http__Request__io__Writer__write`. Struct tags in the generated C use the same names. Examples elsewhere in this spec omit the module path for brevity. `main` is never mangled, except outside a test file in a test build (7.8).

A name declared in Cove may not contain `__`, so mangled symbols cannot collide with user code. The rare remaining collisions, such as identifiers with leading or trailing underscores joining into the same string, are detected by a whole-program check and reported as errors. It covers every C name the generated C defines at file scope: the symbols, the results struct of each function with several results (7.4), and the copies and instances of generics (8.5), tags apart from other names, as C keeps them apart. So `Box<int *>` and `Box<struct int_ptr>`, with `int_ptr` a C struct, which both print `main__Box__int_ptr`, are an error, `the C symbol name 'main__Box__int_ptr' of the instance 'struct Box<struct int_ptr>' collides with the instance 'struct Box<int *>' in module 'main'`, and so are a function `f` of module `a` with several results and a struct `ret` of module `a::f`, which both print `a__f__ret`; `struct [[export("thing")]] Thing` beside `[[export("thing")]] int thing;` is not.

A C name is also checked against the C files of the program. A Cove declaration whose C name a C file of the program declares or defines as a macro is checked in the C file of each module whose generated C declares it: its own module, the modules whose `.c` includes its module's header for an exported function or variable, and those whose types header includes its module's for a type, an enumerator or a file-scope `constexpr` object its types header defines (7.4). A function or variable with external linkage is also checked in every other module whose C file declares the name as a function or variable with external linkage, as the linker joins the two (C23 6.2.7); a `static` one there is another entity (C23 6.2.2). In a C file that holds Cove's declaration, a `static` declaration of the name is an error, as Cove's declaration after it would take its internal linkage there (C23 6.2.2): `static int on_tick(int code);` beside `[[export("on_tick")]] int tick(int code)`. A macro of the name is the error of 2.4. Otherwise libclang reads, after the C file, a declaration that stands for the one Cove prints, and an error it reports there is Cove's: `[[export("puts")]] double shout(double x)` beside `stdio.h` is `the C name 'puts' of function 'shout' clashes with the C of module 'main': libclang reports "conflicting types for 'puts'"`, `struct [[export("tm")]] Moment { int a; }` beside `time.h` gets `"redefinition of 'tm'"`, and lib's `[[export("labs")]] int my_abs(int x)` gets `"conflicting types for 'labs'"` once for each module whose C file has `stdlib.h`, whether it imports `lib` or not. A compatible declaration passes, such as `[[export("on_event")]] void handle(int code)` beside `void on_event(int);`, or a struct Cove defines beside a C file that only declares its tag; a module whose `import c` headers declare a function or variable's name so leaves its declaration to C's, which its header would only repeat for its importers, who read those headers too, except a function's that carries an attribute or `_Noreturn`, which C's may lack. Cove spells an array of a length it does not compute as one of unknown length, so the C compiler compares that length where both declarations meet, as it does a declaration whose type Cove cannot spell: a return type list, or a C type Cove does not model and has no spelling for. Names from C may contain `__` and are used as written, never mangled: a header's declarations, predefined identifiers such as `__LINE__`, and compiler built-ins such as `__builtin_expect`. `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` written in a Cove function give its name as declared, `"at"` in `impl Box { int at(int i) … }` and `"id"` in every copy of `T id<T>(T x)`, rather than its symbol, as C23 6.4.2.2 names the enclosing function (7.4). The attribute `[[export("c_name")]]` overrides a declaration's symbol, for use from C, and Cove code may use that name too (2.4); its name may not contain `__`, as a name declared in Cove may not, so it never takes a name Cove generates. A struct takes it after `struct`, where C places a struct's attributes: `struct [[export("vec")]] Vec<T>`; before `struct`, in a declaration with no declarator, it belongs to no declaration, as in C23, and is ignored with a warning. On a generic function or struct it sets the prefix of the C names of its copies and instances (8.5), `ident__int` for `[[export("ident")]] T id<T>(T x)` and `struct vec__int` for `Vec<int>`, so C code can use the instance structs; the copies stay `static` in each module.

### 3.7 Impls on C structs

An impl block may attach to a struct that an `import c` header declares (2.4), and then works as on a Cove struct: methods, static functions, traits, `Self`, auto-deref and promotion through `compose` (5).

```cove
import c "stdio.h";
import c "time.h";

impl FILE {
    void line(const char *text) { fputs(text, self); fputc('\n', self); }
}

impl struct tm {
    int year() { return self.tm_year + 1900; }
}

stdout.line("hi");       // main__FILE__line(stdout, "hi") in module main
```

- The struct is named by a C typedef the module sees (2.2, 2.4), possibly as `m::name` (2.5), that denotes an unqualified struct: `impl FILE`, `impl div_t`. `impl struct tm` names it by its tag, which a header of the module's C file must declare (2.4). Inside its impls `Self` prints as the header names the struct, `struct tm` or `div_t`, however the impls name it. A Cove declaration of the same name wins, as for any C name. A Cove typedef names the C struct its chain of plain typedefs ends at: with `typedef struct tm Tm;`, `impl Tm` and `Tm::f()` work. The struct may be incomplete, as an opaque handle is (`typedef struct sqlite3 sqlite3;`), because methods receive a pointer.
- Static functions are called through a C or Cove typedef of the struct (`csize::square(3)`, `Tm::f()`), or as `Self::f()` inside its impls.
- Inherent impls may be in any module, and each function name is defined once per struct program-wide (3.2), however the impls name the struct: with glibc, `FILE` and `struct _IO_FILE` are the same struct. The scope rule of 3.5 applies unchanged.
- Any module may hold `impl Tr for T`, `std::ops` traits included; a C struct has at most one impl of each trait in the whole program (3.3).
- Symbol names (3.6) take the impl's module in place of `T`'s path, and `T` as the impl names it, without `struct` or a module: `line` in `impl FILE` in module `io::ext` is `io__ext__FILE__line`, and `show` in `impl fmt::Show for struct tm` in module `app` is `app__tm__fmt__Show__show`.

### 3.8 Impls on built-in and pointer types

An impl block may also attach to a built-in arithmetic type or a pointer type, which then has methods and may implement traits, so it meets user bounds (8.7):

```cove
impl int { int squared() { return *self * *self; } }
impl size_t { size_t doubled() { return *self * 2; } }
impl char * { size_t len() { return strlen(*self); } }

trait Hash { size_t hash(); }
impl Hash for const char * { size_t hash() { … } }

int n = 6;    n.squared();          // main__int__squared(&n)
char *s = …;  s.len();              // main__char_ptr__len(&s)
```

- **Allowed types:** an unqualified built-in arithmetic type (`bool`, the `char` types, the integer types, `int128_t` and `uint128_t` included (7.10), `float`, `double`, `long double`), a vector type (7.11), or an unqualified pointer to one, or an unqualified pointer to a built-in type, qualified or not, `void` included, to a struct or instance, or to another such pointer. Pointers to unions, functions, arrays and enums, `_BitInt` and `_Complex` are left out. Any other type is an error: `impl const int`, `impl char *const`, `impl void`, `impl int (*)(int)`, `impl _BitInt(8)`, and `impl U *` for a union `U`.
- **Naming:** keywords and declarators as in a type name, `impl unsigned long`, `impl const char *`, `impl char **`, `impl FILE *`, `impl struct tm *`, `impl Point *`, `impl Stack<int> *`, or a C or Cove typedef that names an allowed type: `impl size_t` attaches to the type `size_t` names (`unsigned long` on LP64), and with `typedef int Index;`, `impl Index` to `int`. Impls that name one type alike share it: `impl size_t` and `impl unsigned long` may not both define `f` (3.2).
- `Self` is the type and `self` a pointer to it: in `impl char *`, `self` is a `char **`, or a `char *const *` in a const method.
- **Calls:** `x.m()` passes `&x`, or a copy in a one-element array when `x` is not an lvalue (3.4 step 6). With `impl int { int squared() }`, `impl char * { size_t len() }` and `impl char { bool is_digit() }` in module `main`:

    | Call | Lowers to |
    | --- | --- |
    | `n.squared()` with `int n` | `main__int__squared(&n)` |
    | `(2 + 3).squared()` | `main__int__squared((int[1]){ (2 + 3) })` |
    | `s.len()` with `char *s` | `main__char_ptr__len(&s)` |
    | `s.is_digit()` | `main__char__is_digit(s)` |
    | `(s + 1).is_digit()` | `main__char__is_digit((s + 1))` |
    | `pp.len()` with `char **pp` | `main__char_ptr__len(pp)` |

    `Tr::m(&x)` calls a trait's method too: with `impl Hash for int` and `impl Digest for int` both defining `hash`, `n.hash()` is ambiguous (3.4) and `Hash::hash(&n)` calls `Hash`'s.

- **Pointer levels:** for a method call `x.m(…)`, the receiver's pointer levels are visited from the outside in before auto-deref goes past them (4.1). The shallowest level whose type has an impl in scope that defines the method `m` decides; otherwise lookup goes on at the last, non-pointer level as before. `self` follows the depth: `&x` at depth 0, `x` at depth 1, `*x` at depth 2. Only calls look at pointer levels: `p.x` without a call keeps its meaning, whatever `impl Point *` defines.

    | Receiver `x` | Impls in scope | `x.m()` calls | `self` gets |
    | --- | --- | --- | --- |
    | `char *s` | `impl char *` defines `m` | the `char *` impl | `&s` |
    | `char *s` | `impl char *` lacks `m`; `impl char` defines it | the `char` impl | `s` |
    | `char **pp` | `impl char *` defines `m` | the `char *` impl | `pp` |
    | `Point *p` | `impl Point *` and `impl Point` both define `m` | the `Point *` impl | `&p` |
    | `Point *p` | only `impl Point` defines `m` | the `Point` impl | `p` |
    | `const char *c` | only `impl char *` | not found | — |

- **Exact types:** the receiver must have the impl's type, apart from its own top-level qualifiers; `.` converts nothing, so `impl const char *` does not apply to a `char *`.
- **Static functions** are called only as `Self::f()` inside the type's impls; `int::zero()` is not a name.
- **Trait impls** may be in any module, since these types belong to no module (3.5), with at most one impl per trait and type in the whole program: `impl Show for size_t` and `impl Show for unsigned long` in two modules are an error on LP64. An impl of a `std::ops` trait is an error, since C defines the operators of arithmetic, vector and pointer types (8.8).
- **Symbol names** (3.6) take the impl's module and the type's C-name form of 8.5: `squared` in `impl int` in module `main` is `main__int__squared`, `doubled` in `impl size_t` is `main__unsigned_long__doubled` on LP64, `len` in `impl char *` is `main__char_ptr__len`, `dot` in `impl Vec3` is `main__float_x3__dot` (7.11), and `hash` in `impl hash::Hash for const char *` in module `box` is `box__const_char_ptr__hash__Hash__hash`. `Self` prints as C spells the type, `typeof(char *)` for a pointer, so `len`'s head is `size_t main__char_ptr__len(typeof(char *) *self)`.

## 4. Member access and auto-deref

The `.` operator works on pointers to structs as well as structs: if the left operand has pointer type, it is dereferenced implicitly. Because `.` on a pointer is always an error in C, this changes the meaning of no valid C program.

```cove
struct Node { int value; struct Node *next; }

Node *n = ...;
Node **pp = &n;

n.value;            // (*n).value, same as n->value
n.next.value;       // n->next->value
pp.value;           // (**pp).value
n.fun();            // methods too: T__Name__fun(n)
```

### 4.1 Rules

1. For `expr.m`, while the type of `expr` is a pointer type, replace `expr` with `*expr`. This applies to any depth of indirection.
2. The result must be a struct, union or vector type, otherwise it is an error. Arrays do not decay for `.`: an array operand is not a pointer, so `arr.m` is an error rather than `arr[0].m`. `.` on an array addresses the array itself, never one of its elements.
3. Member lookup then proceeds as in C, or as in section 3.4 for method calls, including members promoted from composed structs (section 5). A method call first looks at the operand's pointer levels, outermost first, and a built-in type's impls apply to it (3.8). A vector's members are its swizzles (7.11) and its impls' methods.
4. For method calls, `self` receives the address of the final struct. If the original operand already pointed to the struct directly, that pointer is passed unchanged and no copy or temporary is made.
5. The type `.` looks into is the one C gives the operand, so `?:` and `_Generic` have C's types (C23 6.5.15, 6.5.1.1). A branch of `?:` beside a pointer is a null pointer constant when it has type `nullptr_t`, when it is an integer constant expression of value 0 that Cove evaluates (7.13), or such an expression cast to `void *`, or when it is a macro, or a macro call, that the C compiler reads as one: then `?:` has the pointer's type, so `(c ? p : NULL).x` is `(c ? p : NULL)->x`. Two pointers give `void *` when one points to `void`, else the first's type when their pointees are compatible, each pointing to both pointees' qualifiers: `(c ? p : vp).x` is an error, as the operand is a `void *`. Two pointers to incompatible types are an error, `the branches of this '?:' point to the incompatible types 'int' and 'float'`, a type Cove does not model, as `_Float16`, being compatible only with itself, and so is a pointer beside anything else, `a branch of this '?:' is the pointer 'struct T *' and the other has type 'int', which is no null pointer constant` (C23 6.5.15); beside an integer Cove does not evaluate that may be a constant 0, as `sizeof(int) - 4`, or a macro call whose question wrote stand-ins, never constants, for its arguments, the type is one Cove cannot tell, while an operand that is a call, an assignment or an object that is no `constexpr` one makes a branch none (C23 6.6). Two branches that are no pointers and not both arithmetic have compatible structure or union types, both `void` or both `nullptr_t`, and `?:` has that type without qualifiers; any other pair is an error, `the branches of this '?:' have the types 'struct A' and 'struct B', which C23 6.5.15 does not allow together`. `??` (4.4) follows the same rules and says `'??'`. A `_Generic` selection is the association whose type is compatible (C23 6.2.7) with its controlling expression's type after lvalue conversion, which drops its qualifiers and turns an array or function into a pointer, else its `default`: `_Generic(k, int: pa, default: pb).x`, with `int k`, is `pa`'s member, and `_Generic(ci, int: 1.0, const int: 2)`, with `const int ci`, a `double`. A selection that is an lvalue is one, so a method called on it gets its address (3.4); one with no compatible association and no `default` is an error (C23 6.5.1.1). Where Cove cannot tell whether two types are compatible, the type is one it cannot tell (2.4).

`[]` does not auto-deref: `p[i]` keeps C's meaning whatever `p` points to, and a slice's own `s[i]` is 7.14's.

### 4.2 The arrow operator

`->` is kept with its C meaning, so existing C code compiles unchanged. Style guides may prefer `.` throughout.

### 4.3 Null pointers

Auto-deref adds no checks. Dereferencing a null or invalid pointer is undefined behaviour, exactly as with `->` in C. `?.` and `??` (4.4) test for null where the code asks for it.

### 4.4 Null-safe access

`p?.m` is `.` that first tests each pointer it goes through, and `a ?? b` supplies a value for a null pointer. Neither token is valid C23, which has no trigraphs.

```cove
struct Limits { int max; }
struct Config { Limits *limits; const char *name; }

const char *label(Config *cfg) {
    return cfg?.name ?? "unnamed";     // "unnamed" if cfg or cfg->name is null
}

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;     // 64 if cfg or cfg->limits is null
}
```

**The `??` operator**

1. `a ?? b` is `a` when `a` is not a null pointer, else `b`. `a` must have pointer type and is evaluated exactly once; `b` is evaluated only when `a` is null.
2. The result has the type `a ? a : b` would have.
3. `??` binds less tightly than `||` and more tightly than `?:`, and groups to the right: `a ?? b ?? c` is `a ?? (b ?? c)`, and `c ? a ?? b : d` is `c ? (a ?? b) : d`.
4. When `a` is a chain written directly before `??`, `b` is the result if a test of the chain fails, or if the chain's value is a null pointer. The chain's value may then have any type but `void`: `p?.count ?? 0`. An array value is never null, so only the chain's tests decide.

**The `?.` operator**

1. `p?.m` is `p.m` (4.1), except that each pointer level auto-deref passes is tested for null first. With `Node **pp`, `pp?.m` tests `pp` and `*pp`. The operand must be a pointer: `?.` on a struct or union is an error.
2. A chain is the postfix expression from the first `?.` on: the member accesses (`.`, `?.`, `->`), calls and subscripts that follow it. When a test fails, the rest of the chain is not evaluated, its call arguments included. Parentheses end a chain, and so do `++` and `--`. `.` never tests: in `p?.a.b`, a null pointer `a` is dereferenced as `p->a->b` would.
3. A chain whose value is a pointer gives that value, or a null pointer when a test fails; an array value decays to a pointer first. Any other value, `void` included, has nothing to give when a test fails, so such a chain may only be the left operand of `??`, the operand of `&` (`&p?.count` is `&p->count`, or a null pointer), or a value thrown away: an expression statement (`p?.close();`), the first or third clause of a `for`, the left operand of a comma, the right operand of a comma whose own value is thrown away, or the operand of a `(void)` cast, parentheses making no difference. A branch of `?:` is not one of them, since C requires both branches of a conditional to be `void` when one is. `int n = p?.count;` is an error. `&` follows C: a bit-field or a call's result has no address.
4. Methods are called through `?.` as through `.` (3.4), and the rules above apply to their results. Must-use (6.1) applies as for `p.m()`.
5. `?.` directly before a digit is `?` followed by a number, so `c?.5:1` keeps its C meaning. `?.` may follow `->`, as in `a->b?.c`, which tests `a->b`; `->` itself never tests.

**Placement.** Both operators need temporaries (7.4), so they may appear only inside a function body. In a `case` label or a `static` local's initializer they are not constant expressions, which the C compiler reports.

## 5. Composition

A field declared with `compose` has its members, both fields and methods, promoted into the enclosing struct. This is composition, not inheritance: it is resolved entirely at compile time, lowers to plain field access, and does not change layout or ABI.

```cove
struct Shape { float x; float y; }

impl Shape {
    void move(float dx, float dy) { self->x += dx; self->y += dy; }
    float area() { return 0; }
    void describe() { printf("area %f\n", self.area()); }
}

struct Circle {
    compose Shape base;
    float r;
}

impl Circle {
    float area() { return 3.14159f * self->r * self->r; }
}

Circle c = { .x = 0, .y = 0, .r = 2 };

c.move(1, 1);             // Shape__move(&c.base, 1, 1)   promoted method
float x  = c.x;           // c.base.x                      promoted field
float a1 = c.area();      // Circle__area(&c)              own method shadows
float a2 = c.base.area(); // Shape__area(&c.base)          explicit path
c.describe();             // Shape__describe(&c.base)      prints "area 0"
```

### 5.1 Syntax

`compose T name;` inside a struct body, where `T` is a struct type, possibly qualified (`compose geo::Shape base;`) or named by its tag (`compose struct tm when;`), which a header of the module's C file must declare (2.4).

- The field name is required. The composed field is an ordinary field: `c.base` and `&c.base` work, and C code sees a normal struct member.
- A struct may compose several structs, and composed structs may themselves compose others.
- `T` is a type name, possibly qualified or a typedef, or `struct` and a tag, that denotes an unqualified struct with a definition in a Cove module or in an `import c` header (2.4). Unions, enums, other types and structs whose members the compiler cannot see, such as an opaque C struct, are rejected.
- `compose` declares exactly one field, by value: no array, bit-field, initializer or second declarator. It may appear in any struct body, including a block-scope struct and a C11 anonymous struct member, but not in a union.
- Macros see the C layout, as C code does: write `offsetof(Circle, base.x)`, not `offsetof(Circle, x)`, which is an error that names `base.x` (2.4).
- A member that a header reaches through a macro, such as POSIX's `sa_handler`, is not promoted, because the macro expands to a path of its own: write `s.act.sa_handler`.
- v0 composes by value only. Composing through a pointer is an open question (section 9).

### 5.2 Lookup rules

Member lookup searches by depth: depth 0 is the struct's own members, depth 1 the members of the structs it composes, and so on. At each depth, fields come first, then inherent methods, then trait methods, as in 3.4.

- **Shallowest wins.** A member at a lower depth shadows any member of the same name further down, including a field shadowing a method.
- **Same-depth clashes are errors on use.** If two composed structs at the same depth both provide `m`, then `expr.m` is an error. The struct definition itself is legal, and the explicit path (`expr.a.m`) resolves it.
- Diamonds, where one struct is reached through two composed structs, are same-depth clashes and follow the same rule.
- The fields of a C11 anonymous struct or union member are the struct's own fields (depth 0), as in C. A `compose` field inside an anonymous struct member promotes into the enclosing struct like one declared directly.
- Promoted methods are found only where their impl is in scope (3.5). An impl function out of scope is not a candidate, so the search continues.

### 5.3 Promoted methods

- A promoted method receives the address of the composed field as `self`: `c.move(1, 1)` becomes `Shape__move(&c.base, 1, 1)`.
- Through auto-deref the address is computed without a copy: with `Circle *p`, `p.move(1, 1)` becomes `Shape__move(&p->base, 1, 1)`. For a receiver that is not an lvalue only the composed field is copied: `make().move(1, 1)` becomes `Shape__move((struct Shape[1]){ make().base }, 1, 1)`.
- The composed field of a `const` object is `const`, so with `const Circle c`, `c.move(1, 1)` is an error unless `move` is const (3.4).
- Static functions are not promoted. `Circle::new()` does not find `Shape::new()`.
- Trait impls do not transfer. Promoted trait methods can be called through `.`, but `Circle` does not count as implementing a trait because `Shape` does.

### 5.4 No overriding

A struct can shadow a promoted method for its own callers, but cannot change what the composed struct's methods call. Inside a `Shape` method, `self` is a `Shape *`, so `self.area()` always resolves to `Shape__area`. In the example above, `c.describe()` prints `area 0`. There is no virtual dispatch.

### 5.5 Initializers

Designated initializers may use promoted field names, resolved by the same lookup rules: `(Circle){ .x = 1, .r = 2 }` lowers to `{ .base.x = 1, .r = 2 }`. Each field designator is looked up in the type the previous one reached, and nested brace lists in the type they initialize, so `.pos.x = 1` and fields promoted from deeper structs work too.

- Initializing the composed field as a whole (`.base = { … }`) also works. Using both forms for the same composed field in one brace list is an error. This covers every composed field on the promoted path: `.outer = { … }` together with a `.y` promoted through `outer.base` is an error. Writing the path out (`.base = { … }, .base.x = 1`) keeps its C meaning.
- A designator that names a method, or no member, is an error.
- A positional item directly after a promoted designator is an error, because C would continue inside the composed field: write `{ .x = 1, .y = 2 }`, not `{ .x = 1, 2 }`.
- Each nested aggregate has its own braces. An item, positional or designated, that initializes a struct, union, array or vector member or element is a brace list, or an expression that initializes it whole: a value of its type, a string literal for an array of characters (C23 6.7.10), or a literal for a `Str` (7.7). Brace elision, where C gives an item without braces to the aggregate's first member or element and the items after it to the rest (C23 6.7.10), is an error that names the member or element and shows its braces: with `struct Entry { Str key; int value; }` and `struct Outer { Entry e; int x; }`, `Outer o = { "one", 1, 2 };` is an error that says to write `{ "one", 1 }` for `e`. An anonymous struct or union member is one member and takes its own braces too. Not elision, and valid: `{}`; `{0}`, C's zero initializer for any object, also one whose first member is an aggregate; a vector's own list (7.11); a designator that names a nested member, `.in.b = 1`.
- Positional items follow C's current-object rule (C23 6.7.10): each fills the next member or element of the list's object, and of a union its first member. A designator moves the place, and the positional items after it continue from the next member or element, past the end of the aggregate the designator went into to the member after it. Cove places every item this way, a C struct's members included, and checks it against its member or element. With `struct In { int a; int b; }`:

    | List | Where the items go |
    | --- | --- |
    | `R r = { { 1, 2 }, "abc" };`, `struct R { In in; Str s; }` | `r.in.a`, `r.in.b`, and `r.s`, a `Str` of length 3 (7.7) |
    | `D d = { .in.b = 5, "abc" };`, `struct D { In in; Str s; }` | `d.in.b`, then `d.s` |
    | `W w = { { { 1, 2 }, { 3 }, 4 }, "abc" };`, `struct W { struct c_rec r; Str s; }`, a header defining `struct c_rec { int a[2]; union { int i; float f; }; int z; };` | `w.r.a[0]`, `w.r.a[1]`, `w.r.i`, `w.r.z`, `w.s` |

- Where Cove cannot tell whether an item without braces needs them, because the member or element has a type it cannot see (2.4) that libclang does not read as a scalar, or a type parameter, opaque in a generic body (8.4), or the item has such a type in an aggregate, as a C macro that expands to a brace list (`PTHREAD_MUTEX_INITIALIZER`), the items from there pass to C as written, which places them by its own rule. The same holds where the place depends on what Cove cannot see: the type of the list's object, a designator's index it cannot compute, or a designator into a member whose type it cannot see or an array whose length it cannot compute. The first of those items whose meaning depends on its place, a literal that would become a `Str` (7.7) or a brace list, gets a warning that says why. A scalar type Cove does not model, as `_Float16`, takes an item without braces. With `struct W { wide w; Str s; }`, `wide` a typedef of `char __attribute__((vector_size(128)))`, a vector wider than Cove's (7.11), `W w = { 1, "lost" };` warns at `"lost"` that the item before it may fill `w` or need braces of its own, while with `struct H { half h; Str s; }`, `half` a typedef of `_Float16`, `H h = { 1, "kept" };` converts `"kept"`. A designated item that Cove can follow puts the place back on its path.

### 5.6 Conversions

Composition adds no implicit conversions in v0. To pass a `Circle` where a `Shape *` is expected, write `&c.base`. Implicit upcasting and downcasting are open questions (section 9).

## 6. Return values

### 6.1 Must-use results

Every Cove function with a non-void return type behaves as if declared C23 `[[nodiscard]]`: a call whose result is ignored produces a warning.

```cove
int parse(const char *s);
[[discardable]] Counter *reset(Counter *c);

parse("42");          // warning: result of parse() is unused
(void)parse("42");    // fine: explicit discard
```

- `[[discardable]]` on a function or method opts it out. Typical uses are functions that return `self` for chaining.
- An operator trait's operator that calls an impl's function (8.8), `p + q;` on two structs or two `T`, is checked as a call of that function; on a `T`, whose copy's function is unknown, it is always must-use, as a bound's method is (8.7).
- Casting a call to `void` discards its result explicitly, as in C.
- A result is ignored when the call's value is thrown away: the call is an expression statement or the first or third clause of a `for`, the left operand of a comma, or the right operand of a comma, a branch of `?:` or either operand of `??` whose own value is thrown away, or the call that ends a `?.` chain whose value is thrown away (4.4). Parentheses make no difference. Calls through function pointers are not checked, because the property belongs to the function, not to its type.
- Functions from imported C headers keep C semantics: they are must-use only if the header marks them `[[nodiscard]]` or `__attribute__((warn_unused_result))`. A function the header also defines as a macro is never must-use, since the macro is called.
- The check is done by the Cove frontend, so it does not depend on the C compiler or backend. `-Werror` makes it an error.

### 6.2 Multiple return values

A function may return several values. Its return type is a list of two or more types in parentheses:

```cove
struct Error { int code; }

(int, Error) parse(const char *s) {
    if (s[0] < '0' || s[0] > '9') {
        return 0, (Error){ 1 };
    }

    return s[0] - '0', (Error){ 0 };
}
```

- A return type list is allowed on a function declared or defined at file scope, and on a function in an impl or trait, method or static, generic or not (8.1, 8.6). Specifiers such as `static` and `[[discardable]]` go before the list: `static (int, Error) parse(const char *s);`.
- Inside such a function, `return a, b;` returns one value per type, in order: the comma separates values instead of being the comma operator. Each value is converted to its type as if by assignment, as `return` converts to a function's return type (C23 6.8.6.4), so `return 1, 0;` in a function returning `(int, int *)` returns a null pointer. The values are evaluated left to right. To use the comma operator in a value, parenthesize it: `return (log(), n), err;`.
- `return g();` returns the values of a call whose function has the same return types. Types match as trait signatures match their results (3.3): top-level qualifiers are ignored. Any other `return` in such a function is an error, `return;` included.
- A block-scope declaration of such a function, a declarator for a pointer to one, and a typedef of one are errors (section 9).
- The element types follow C's rules for struct members, except that an array type written in the list is an error, since a returned value could not be copied out of an array field. Cove adds no other rule, and the C compiler reports a type that cannot be a member, including an array hidden behind a typedef.
- Trait conformance compares return type lists element by element (3.3).
- Each such function returns a struct of its own (7.4), so two functions with the same list of types return different C types. Cove has no tuple type, so the difference cannot be observed in Cove. C callers see the struct. Each copy of a generic function returns a struct of its own too (8.5).

### 6.3 Destructuring

A destructuring declaration or a destructuring assignment takes the values of a call apart. `_` discards a value.

```cove
int n, Error err = parse("7");     // declares n and err
n, err = parse("x");               // assigns both
_, Error last = parse("3");        // declares only last
int count, _ = parse("4");
int digits, Error _ = parse("5");  // a discard may name its type
```

- A destructuring declaration is a statement at block scope. Each element is a type and a name, `_`, or a type and `_`, a typed discard. Elements take no storage class, attributes, alignment or initializer. The one `=` follows the last element and is followed by the call.
- The call is evaluated first. Then each element is declared in order and initialized from its value, as if by its own declaration. A name is in scope from its element on, so a later element's type may use it: `int n, typeof(n) m = f();`. Names in the call refer to what was in scope before the statement.
- A destructuring assignment `a, b = f();` is an expression statement whose right operand is a call that returns several values. Each target is an expression C can assign to, or `_`; a swizzle of several lanes is not one (7.11). The call is evaluated first, then each target is assigned its value, left to right. When `f()` returns one value, `a, b = f();` keeps its C meaning.
- The number of elements or targets must equal the number of values.
- In both forms `_` always discards, even where a variable named `_` is in scope, and declares or assigns nothing. A typed discard `T _` converts its value to `T` as the element `T name` would, so a value that cannot initialize a `T` is an error, and then discards it; two in one block do not clash. Elsewhere `_` is an ordinary identifier: `int _ = 1;` and a parameter `int _` declare a variable named `_`.
- Neither form is allowed at file scope or in a clause of a `for`.

### 6.4 Where a multi-value call may appear

A call of a function with a return type list may only be:

- the call of a destructuring declaration or assignment (6.3),
- the value of `return` in a function with the same return types (6.2),
- an expression statement, `f();`, which warns that the result is unused (6.1),
- an expression statement cast to `void`, `(void)f();`.

Parentheses around the call make no difference. Anywhere else it is an error: in an initializer, an operand, an argument, a condition, any clause of a `for`, or a branch of `?:`. The same holds for method calls `x.m()` and the qualified forms `T::f()`, `T::Tr::f()` and `Tr::m(p)`. A destructuring uses the values, even when some are `_`, so it never warns.

## 7. Compatibility and lowering

Section 7.1 lists the C a Cove file holds; the rest of this section gives the rules Cove adds to it and how it lowers.

### 7.1 Supported C

A `.cove` file holds the C this section lists, beside Cove's additions, and each construct means what ISO C23 says unless this document says otherwise. Any other C is an error at its token or line that names the form to write, or says there is none. A rule of the lexical elements and of which preprocessor lines a file holds applies on a line the build skips too, as the file is the same in every build, and the build stops once every file is lexed; where a `#pragma` stands is judged on the lines the build keeps. C headers read with `import c` are full C, and so is what a header's macro expands to: `tgmath.h`'s `sqrt(x)` keeps its `_Generic`.

**Lexical elements**

- Comments, `//` and `/* */`. A `//` comment does not end in `\`.
- Identifiers of ASCII letters, digits and `_`. A character beyond ASCII and a universal character name stand only in literals and comments (a Unicode design is open).
- C23's keywords (6.4.1) but `register`, `_Generic`, `_Imaginary`, `_Noreturn`, `_Decimal32`, `_Decimal64`, `_Decimal128` and the C11 spellings `_Alignas`, `_Alignof`, `_Bool`, `_Static_assert` and `_Thread_local`; `__int128` (7.10); Cove's keywords (below).
- Integer constants: decimal, octal, `0x` hexadecimal and `0b` binary, with `'` digit separators and the suffixes `u`, `l`, `ll`, `wb` and `uwb` in C23's combinations, in either case. Floating constants: decimal ones, and hexadecimal ones with a `p` exponent, with the suffixes `f` and `l` in either case.
- Character constants of one character, plain or with `u8`, `u`, `U` or `L`, with C23's escape sequences; a plain or `u8` constant's characters are its bytes, and a `u8` one holds one UTF-8 code unit, so not `u8'\u00e9'` (C23 6.4.4.5). String literals, plain or with `u8`, `u`, `U` or `L`, joined when adjacent, and a header macro's name as a piece of one (2.4).
- C23's punctuators but the digraphs `<:`, `:>`, `<%`, `%>` and `%:`, and Cove's `::`, `??` and `?.` (4.4).
- A backslash-newline only inside a preprocessor line.

**Preprocessor lines:** `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else` and `#endif`, which the C compiler decides first (2.4); `#error` and `#warning`; and, inside a function body, `#pragma`, but `push_macro` and `pop_macro`. They stay where they stand in the module's `.c`. A `#pragma` is not checked. One outside a function body is an error, as it would not reach what Cove prints elsewhere: a type definition, an exported declaration and a copy of a generic or `inline` function are printed into headers (5, 7.5, 8.5), so a `#pragma pack` before a struct would not change it; write `[[gnu::packed]]` or `[[gnu::aligned(n)]]` for a layout, and a flag in `cflags` for a diagnostic. A body's `#pragma` goes with the body into its copies.

**Declarations:**

- `typedef`, `extern`, `static`, `thread_local`, `constexpr` objects (2.2, 7.4), `inline` (7.5), `auto` without a type (C23's inference; a file-scope variable that its module's header declares spells its type, 7.4), `const`, `volatile`, `restrict` and `_Atomic`;
- `alignas` of a type or a constant on an object or a member;
- `static_assert` with or without a message;
- declarators of pointers, arrays and functions, nested ones included, as in `int (*f)(int)`, and abstract ones in type names;
- array parameters with `static` and qualifiers, as `int a[static 4]`;
- struct, union and enum definitions, unnamed ones in a typedef or a member, `struct X;`, flexible array members, bit-fields, anonymous members, and enums with a fixed underlying type;
- `f()` as a prototype of no parameters;
- block-scope `extern` declarations;
- a typedef of a function type, and a function declared through it.

A file-scope name is declared once in its module: a prototype before the definition, a tentative definition again or an `extern` before the definition is an error, since a name may be used before its declaration (2.3).

**Types:**

- `void`, `bool`, `char`, the integer and real floating types in C23's combinations;
- `_BitInt(N)` (7.10);
- `float _Complex`, `double _Complex` and `long double _Complex`;
- `int128_t`, `uint128_t` and `__int128` (7.10);
- vector types (7.11);
- `typeof` and `typeof_unqual`.

`_Float16`, `__bf16`, `__float128` and the `_FloatN` names are names only the C compiler knows (2.4). An array's length is an integer constant expression (C23 6.6). An operand that makes it none, as a local, a parameter, a variable that is not `constexpr`, a call or a header macro that expands to one, is an error: a variable-length array, and any variably modified type, `[*]` included, is not Cove. Where the length holds a function-like macro's call or a name only the C compiler knows, Cove cannot tell whether it is a constant, and a warning says so; an enum constant, `enum { N = MAX(2, 3) };`, names such a length, and the C compiler checks it.

**Statements:** blocks, `if`, `else`, `while`, `do`, `for` with a declaration, `switch`, `case`, `default`, `break`, `continue`, `return`, `goto` and labels, C23's labels before declarations and at a block's end included, expression and null statements, and Cove's `defer` (7.12).

**Expressions and initializers:**

- C23's operators, the comma operator included;
- casts and compound literals;
- `sizeof` of a value or a type, and `alignof` of a type;
- `nullptr`, `true` and `false`;
- `__func__` (7.4);
- names only the C compiler knows, as `__builtin_expect` and `__LINE__` (2.4);
- brace lists with `.f =` and `[i] =` designators, nested ones, `{}` and `{0}`, each nested aggregate with its own braces (5.5).

**Conversions.** A value converted as if by assignment, as an initializer or a brace list item, an argument for a parameter of the callee's prototype, the value of `return`, the right operand of `=`, a value of `return a, b;` or a destructured element or target (6.2, 6.3), converts as C23 6.5.16.1 allows. Where the value, after array and function decay, or the type it converts to is a structure or union, the other must be a compatible structure or union, qualifiers aside, and anything else is an error at the value, at the `=` of an assignment: `cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)`. Where Cove cannot tell the value's type (2.4), a warning gives the reason and the C compiler judges the conversion. Every other conversion, and a `return` with a value in a `void` function, is the C compiler's to judge, which reports it at its Cove line.

**Casts and scalar operands.** A cast's type is `void` or a scalar type and its operand a scalar (C23 6.5.4), and a cast to or from a structure or union otherwise is an error at the cast's `(`: `cannot cast 'struct A' to 'int': …`, also `(A)a` of a value of its own type, which clang accepts. A cast to a union from a value of one of its member types, `const`, `volatile` and `restrict` aside, a GNU extension clang accepts, stays allowed: `(U)i` with `union U { int i; float f; }`, but not `(U)e` of an enum `e` whose underlying type is `int`, nor a value for an `_Atomic int` member, as a value is never atomic. A structure or union as the condition of `if`, `switch`, `while`, `do` or `for`, the first operand of `?:` or an operand of `!`, `&&` or `||` is an error at that operand: `a condition cannot have the structure or union type 'struct A' (C23 6.8.4, 6.8.5)`. A cast between scalar and vector types keeps its meaning (7.11). A cast to a structure is an error whatever its operand, also one Cove cannot tell the type of, and so is a cast of a structure or union to a C type Cove does not model but knows by its spelling (2.4), as `_Float16`. Where Cove cannot tell whether a union takes the operand, a warning gives the operand's reason, and a cast of a structure or union to a type Cove cannot tell at all, as a `typeof` of a name only the C compiler knows, warns with that type's reason, unless a warning gave it already; the C compiler then judges the cast. Cove computes the length of a string literal without a prefix and the length a brace list gives an array of unknown length, 5 in `int a[] = { 1, [4] = 2 };` and in `(int[]){ 1, [4] = 2 }`. Where an array length Cove does not compute, as `int (*)[sizeof(int) - 1]`, or that of a list with a designator whose index it does not evaluate or whose next item continues inside an element, as `{ [1].x = 1, 2 }`, or a member's type it cannot tell, keeps it from telling whether a member has the operand's type, a warning names the union and says so, and the C compiler judges the cast. An operand Cove cannot tell the type of is the C compiler's to judge in the other places.

**Attributes:** C23's standard attributes in C23's places, with C23's `__name__` spellings of attribute names and prefixes; Cove's (`export`, `discardable`, `inline`, `test`, `bench`, `exact`); and a compiler's, with its prefix, as `[[gnu::cold]]`, but `gnu::mode`, `gnu::transparent_union` and `gnu::cleanup`, and `gnu::vector_size` other than after a typedef's name (7.11).

**Not in Cove.** Each of these is an error that says what to write:

| C | Write instead |
| --- | --- |
| `#include`, `#include_next` | `import c "header.h";`, or `import name;` for a Cove module, at the top; a conditional include in a C header of your own, imported (2.4) |
| `#define`, `#undef`, `#pragma push_macro`, `#pragma pop_macro` | `constexpr`, an `enum`, an `inline` function, a generic, a `typedef`, a `-D` flag, or a C header (2.4) |
| `#line`, `#embed`, `#ident`, `#assert`, a null `#`, `_Pragma` | nothing for `#line`, which Cove writes itself; a C header for `#embed`; `#pragma` for `_Pragma`; none for the rest |
| a `#pragma` outside a function body | `[[gnu::packed]]` or `[[gnu::aligned(n)]]`; a flag in `cflags` (above) |
| `_Bool`, `_Alignas`, `_Alignof`, `_Static_assert`, `_Thread_local` | `bool`, `alignas`, `alignof`, `static_assert`, `thread_local` |
| `__typeof__`, `__auto_type`, `__alignof__`, `__inline__`, `__restrict__`, `__const__`, `__volatile__`, `__signed__`, `__thread`, `__int128_t`, `__uint128_t`, `__FUNCTION__`, `__PRETTY_FUNCTION__`, and their forms without the trailing `__` | `typeof`, `auto`, `alignof`, `inline`, `restrict`, `const`, `volatile`, `signed`, `thread_local`, `int128_t`, `uint128_t`, `__func__` |
| `_Noreturn` | `[[noreturn]]` |
| `register` | nothing: delete it |
| `_Generic` | a function for the type, or a generic function (8) |
| `_Imaginary`, a complex integer type | a `_Complex` floating type |
| `_Decimal32`, `_Decimal64`, `_Decimal128` and their `df`, `dd`, `dl` literals | none in Cove; a C header may declare them |
| `__attribute__((…))`, `__declspec(…)` | `[[gnu::…]]`; none for `__declspec` |
| `[[gnu::mode]]`, `[[gnu::transparent_union]]` | the type it would give, as `int8_t`; a C header for a transparent union |
| `[[gnu::cleanup(f)]]` | `defer f(&x);` (7.12) |
| `[[gnu::vector_size(n)]]` but after a typedef's name | `float<4>` (7.11) |
| `__extension__`, `__label__`, `__real__`, `__imag__`, `__asm__` | nothing for `__extension__`; `creal`, `cimag`; none for `__label__`; a C header's `inline` function for `__asm__` |
| statement expressions `({ … })`, case ranges `case 1 ... 3:`, computed `goto *p` and `&&label`, `a ?: b`, range designators `[0 ... 9] =`, designators `x: 1` | an `inline` function or a generic; one `case` each; a `switch`; `a ? a : b`, or `a ?? b` for a pointer (4.4); each index; `.x = 1` |
| a K&R definition `int f(a) int a; { … }` | `int f(int a) { … }` |
| `auto int x;` | `int x;`, or `auto x = …;` |
| `int (x);`, a declarator name in parentheses | `int x;` |
| `alignas` on a function | none |
| a struct, union or enum defined in a type name or a parameter list, `sizeof(struct { int a; })` | a definition before it, named there |
| `alignof(x)` of a value | `alignof(typeof(x))` |
| a variable-length array, `[*]`, a variably modified type | a constant length, an allocation, or a pointer parameter (above) |
| a second file-scope declaration of a name, as a prototype before its definition | one declaration (above) |
| `int a, b;` and other declaration lists | one declarator per declaration (7.3) |
| `struct A { … } a;` | `struct A { … }` and `A a;` (7.2) |
| a brace list that leaves out a nested aggregate's braces | its braces, `{ { "one", 1 }, 2 }` (5.5) |
| `(alignas(16) int[4]){ … }` | a declared object, `alignas(16) int a[4] = { … };` |
| `'ab'`, `L'ab'`, a plain `'é'` | one character, a string, or `U'é'` |
| a number with another suffix or form, as `1.0f16`, `2.0i`, `1q`, `09`, `0x1.0` | a cast, as `(_Float16)1.0`, or the number in C23's form |
| a digraph | the plain token |
| a character beyond ASCII or a universal character name in a name | an ASCII name |
| a backslash-newline outside a preprocessor line, a `//` comment ending in `\` | one line; no `\` |
| an attribute without a prefix that is neither C23's nor Cove's, as `[[noinline]]` | the prefix, `[[gnu::noinline]]` |

**Changed meanings:**

- **New keywords.** `import`, `export` (2.2), `impl`, `trait`, `compose`, `defer` (7.12), `self`, `Self`, `int128_t` and `uint128_t` (7.10) are keywords.
- **Tags.** A struct, union or enum tag declared in Cove, by a definition or by `struct Node;`, is a type name (`Node n;` means `struct Node n;`), but naming a tag, as in `struct stat st;`, does not make it one.
- **Must-use results.** A non-void result is must-use (6.1).
- **Operators.** `::` qualifies a name (2.5), and `??` and `?.` are null-safe access (4.4), where `?.` before a digit keeps its C meaning (`c?.5:1`).
- **Names.** A name declared in Cove has no `__`, while a C name may, as `__builtin_expect`.
- **Files.** A source file uses LF line endings, and a first line starting with `#!` is ignored (2.1).
- **Imports.** `import` comes only at the top.
- **Vectors.** `==` and `!=` on two vectors give one `bool` (7.11).
- **`_BitInt`.** `_BitInt(N)` takes a decimal width.
- **Conditionals.** A file's `#if` lines are decided before Cove reads it, so code on a line the build skips is not checked (2.4).
- **Macros.** A function-like macro's call where only a type may come names one (2.4). A local, parameter, label or field does not have a macro's name (2.4). A member call that a function-like macro replaces is an error (2.4).

### 7.2 Definitions end at the closing brace

`struct`, `union`, `enum`, `impl` and `trait` definitions end at their closing `}`. No semicolon is needed.

```cove
struct Point { float x; float y; }
Point origin;
```

- A `;` after the `}` is still accepted and ignored, so existing C definitions keep parsing.
- A named struct, union or enum definition may not be followed by declarators. `struct A { int x; } a;` is an error; declare `a` separately. Without this rule, a definition followed by `a = foo();` on the next line would be ambiguous, since in C that is a declaration of `a` with an initializer.
- Unnamed struct and union types keep C syntax, including the `;`, because the definition is part of an enclosing declaration. This covers `typedef struct { … } Name;`, variables such as `struct { int x; int y; } origin;`, and anonymous members such as `union { int i; float f; };` inside another struct.
- Statements still end with `;`.

### 7.3 One declarator per declaration

A declaration declares at most one name. C's declaration lists, where several comma-separated declarators share one set of specifiers, are an error.

```cove
int a, b;                          // error
int a;
int b;

struct Point { float x; float y; }   // not float x, y;
```

- The rule applies wherever C allows a declaration list: file and block scope, the first clause of a `for`, typedefs (`typedef int A, *B;`), function declarations (`int f(void), g(void);`), and struct and union members, bit-fields included.
- In a `for` loop, declare the second variable before the loop: `for (int i = 0, j = n; …)` becomes `int j = n;` followed by `for (int i = 0; …)`. The comma operator is not affected, so `for (i = 0, j = n; i < j; i++, j--)` still works.
- At block scope, a `,` followed by another type and name, or by `_`, starts a destructuring declaration instead (6.3).
- Lists that are not declaration lists stay: parameter lists, enumerator lists, initializer lists, attribute lists and `_Generic` associations.
- Declarations in imported C headers are C and keep their lists (2.4). Macro bodies are C too: a `#define` whose expansion holds a declaration list is not checked.
- One name per declaration keeps a declaration's type in one place. In C, `int *a, b;` declares a pointer and an `int`.

### 7.4 Lowering

The reference compiler first lowers Cove to C23, then hands the result to a C compiler; an LLVM IR backend may replace this later with identical semantics. The example from section 3 lowers to:

```c
struct Counter { int n; };

struct Counter Counter__new(void) { return (struct Counter){ 0 }; }
int  Counter__get(struct Counter *self) { return self->n; }
void Counter__Incrementable__inc(struct Counter *self, int by) { self->n += by; }
struct Counter Counter__Incrementable__zero(void) { return Counter__new(); }

struct Counter c = Counter__new();
Counter__Incrementable__inc(&c, 2);
int n = Counter__get(&c);
```

The examples here and in the other documents leave out the `[[maybe_unused]]` on each generated `self` (3.1).

- Each module becomes a generated header `<prefix>.cove.h`, holding its exported declarations and the copies of 7.5, and one `.c` file when it has a definition other than that of a constant its types header defines, a `static_assert` or a preprocessor line. A module with none of these, such as one that only imports C headers or declares types and such constants, has no `.c` file. Each import cycle, or each module outside one, gets a types header `<prefix>.types.cove.h`, named after its first module: the types headers of the cycles it imports, its modules' `import c` headers (2.4), then its type definitions and the file-scope `constexpr` objects of its modules that name no function or variable, directly or through another constant, where a call of a method, through `.`, `->` or its trait, and an operator of `std::ops` on structs (8.8) name the impl's function, each after the definitions it needs (`struct Grid { int rows[ROWS]; }` after `ROWS`, `constexpr int SUM = LATER + 1;` after `LATER`), which its modules' headers include, so import cycles that use each other's types by value still compile. The `.c` first declares its module's other statics and defines its constants that name a function or variable, as `constexpr size_t N = sizeof(table) / sizeof(table[0]);`, and its variables that cannot be declared ahead, an array of unknown length, one whose type defines a struct, union or enum, or one whose type is inferred; each comes after the declarations and definitions its type, and a definition's initializer, name. Its code follows, so `int size(void) { return N; }` above `N` and `table` compiles, and so does `static int counts[N];` below `N`. A type definition may name no function and no variable that is not a `constexpr` object, even under `sizeof` or `typeof`, as the types header comes before them: `struct Sized { int x[sizeof(table)]; }` is an error, `'table' is a variable, which a type definition cannot name: the types header defines types before any function or variable is declared`. An operator of `std::ops` on structs and a bound's method call an impl's function (8.7, 8.8), so a type definition holds neither: beside `impl ops::Add for V`, `struct Summed { char c[sizeof((V){ 1 } + (V){ 2 })]; }` is an error, `'Add::add' is a function, which a type definition cannot name: …`. An instance of a generic struct is a type definition too, so the operator on a type parameter is an error for an instance whose argument is such a struct, `Sum<V>`, which the error names, `'Add::add' is a function, which the instance 'struct Sum<struct V>' cannot name: …`, and not for one whose argument keeps C's operator, `Sum<int>`. Nor may it name a constant that names one: beside `constexpr int SCRATCH = (int)sizeof(scratch);`, `struct Counted { int seen[SCRATCH]; }` is an error, `'SCRATCH' cannot be used in a type definition: it depends on 'scratch', a function or variable, so it is defined in its module's '.c', after the types header`. Declarations that Cove cannot order, each needing the other first, are an error at one of them: `constexpr int A = B + 1;` beside `constexpr int B = A + 1;`, `constexpr size_t SZ = sizeof(struct S);` beside `struct S { int a[SZ]; }`, and `constexpr size_t SPAN = sizeof(spans);` beside `static size_t spans[] = { SPAN };`, `'SPAN' cannot be declared: Cove cannot order it before the declarations its type or initializer names`. Every generated file reaches `cove_types.h` first, which holds the prelude every generated file shares, the hooks of the mocks (7.9) and the prototype of `cove_assert__` (below).
- A module's header declares each of its exported functions and variables and each static a test file names (7.9), an array of unknown length as an incomplete array, `extern int lib__table[];`. A function with a definition, which its prototype declares again, and a variable its header declares, may not have a type that defines a struct, union or enum at any depth of its declarator, since C would read each declaration as a new type: `struct { int x; } origin;` is an error, `'origin' is declared twice in the generated C, but its type defines a struct, which each declaration would define anew; give it a tag or a typedef`. A `static` variable may, as its definition is its only declaration. A variable its header declares may not have an inferred type either, as C23 infers a type only from an initializer, which only the definition has (6.7.10); a `constexpr` object may, as a header that holds it defines it, initializer included. So an exported `auto counted = 6;` is an error, `'counted' is declared twice in the generated C, but its type is inferred from its initializer, which only its definition has; write the type`, and so is a `static auto` that a test file names (7.9). A `static auto count = 5;` that no test names is defined among its `.c`'s declarations, its only declaration. A declaration the header prints, and the initializer of a reached `constexpr` that names a function or variable, which the header defines (7.9), may not name a static of its module that the header does not declare, a constant its types header defines aside; the header prints its declarations in the order the `.c` does: beside `static int scratch[4];`, `int sized[sizeof(scratch)];` is an error at `scratch`, `'scratch' is static in its module, but the module's header prints it in the declaration of 'sized'`.
- The generated C carries `#line` directives, so debuggers and compiler errors point at the original `.cove` source. Each statement, the `else` of an `if` and the `while` of a do-while, each member, enumerator and closing `}` of a struct, union or enum body, and each operand, operator and designator of a statement or declaration maps to the line it is written on. Inside a statement the C is padded with newlines and, where it goes back to an earlier line, as for the calls of a method chain, which C prints outermost first, or after a body that takes more lines than the source, carries a `#line`. Inside a macro call's arguments, and between a macro's name and its `(`, C leaves a `#line` undefined, so there the mapping only moves forwards: where the C prints a later line's code before an earlier line's, or takes more lines than the source, the rest of the call maps to later lines. A call is taken as a macro's when its callee as the C prints it, a method or a module's function by its C name, is or ends in a name that some C file of the program defines as a macro, as a C struct's member may, or is a name that only the C compiler knows.
- Inside the arguments of a call taken as a macro's, a value with commas Cove adds is one expression in parentheses, so the preprocessor splits the arguments where the Cove text does (C23 6.10.5). These values are a conversion to `Str` or `Slice` (7.7, 7.14), always a compound literal and never a bare brace list, a swizzle of several lanes, and a list with a spread item (7.11). With `#define LEN_OF(s) ((s).len)` and a struct `W` whose member `s` is a `Slice<int>`, `LEN_OF((W){ a }.s)` in module `m` lowers to `LEN_OF((struct m__W){((struct std__slice__Slice__int){ a, sizeof (a) / sizeof (a)[0] })}.s)`.
- A method call passes the receiver's address as the first argument: `&x` for an lvalue, the pointer itself after auto-deref (`p`, `*pp`), and, when the receiver is not an lvalue, a one-element array compound literal `(struct T[1]){ x }`, which lives until the end of the enclosing block and so covers the full expression (3.4). A const method's `self` is printed `const struct T *self`, in its prototype and definition; its calls lower like any method call.
- A promoted member lowers to its full field path: `c.x` to `c.base.x`, `p.x` to `p->base.x`, and the designator `.x` to `.base.x`. A promoted method receives `&c.base`, `&p->base`, or a copy of the composed field when the receiver is not an lvalue (5.3).
- A function with a return type list returns a struct of its own, named after its symbol: `(int, Error) parse(…)` in module `num` returns `struct num__parse__ret { int _0; struct num__Error _1; }`. The struct is defined just before the function's prototype, in the module's header, or in its `.c` file for a `static` function. A copy of a generic function returns a struct named after the copy, `struct box__first__int__ret` for `first<int>` of module `box` (8.5). Returns and destructuring lower to plain statements whose temporaries are declared in order, so the values are evaluated left to right. In a function `f` of module `num` returning `(int, Error)`:

    ```text
    return n, err;              { int cove_v0__ = n; struct num__Error cove_v1__ = err; return (struct num__f__ret){ cove_v0__, cove_v1__ }; }
    return parse(s);            { auto cove_r__ = num__parse(s); return (struct num__f__ret){ cove_r__._0, cove_r__._1 }; }
    int n, Error e = parse(s);  auto cove_r12_5__ = num__parse(s); int n = cove_r12_5__._0; struct num__Error e = cove_r12_5__._1;
    n, _ = parse(s);            auto cove_r13_5__ = num__parse(s); n = cove_r13_5__._0;
    int n, Error _ = parse(s);  auto cove_r14_5__ = num__parse(s); int n = cove_r14_5__._0; [[maybe_unused]] struct num__Error cove_r14_5_1__ = cove_r14_5__._1;
    ```

    A generated name ends in exactly two underscores after a letter or digit, which neither a Cove identifier nor a mangled symbol can (3.6). A destructuring's temporary carries its line and column, so two in one block differ. A typed discard is a `[[maybe_unused]]` variable named after the temporary and its value's index, which the C compiler checks and drops. Why each form is C23-equivalent to its Cove meaning: a value of `return a, b;` initializes a temporary of its element type, and initialization converts as if by assignment (C23 6.7.10), which is the conversion 6.2 requires. A call's result goes into an `auto` temporary, which takes the callee's struct type exactly (C23 6.7.10), so no conversion happens there. Each destructuring element is then initialized, or each target assigned, from one field, which converts it as its own declaration or assignment would (6.3). Braces end a scope, and with it the life of a compound literal (C23 6.5.2.5), such as one in the call or the copy of a receiver that is not an lvalue (3.4), so a destructuring assignment in a block gets none, as a declaration gets none, and a label before it in a block is followed by `;`, as before a declaration; the body of a control statement is a block in C already (C23 6.8.4, 6.8.5), so a destructuring assignment there is braced. Jumping past the temporary is allowed, since a struct type is never variably modified. The generated C needs C23 `auto`, which clang 20 has.

- A generic function becomes one `static` copy per list of type arguments in each module that uses it, and a generic struct one struct per list of type arguments, defined in each generated file that spells it (8.5). A module header that holds the copies of 7.5 also holds the generic copies they call, each guarded so a translation unit defines it once (8.5).
- `??` and `?.` (4.4) store each value they test in a temporary, declared just before the statement that holds them as `[[maybe_unused]] typeof_unqual(<value>) cove_n<line>_<col>_<level>__;`, at the operator's line and column, level 0 for `??` and 1 to n for the pointer levels a `?.` tests. A declaration keeps its names in scope, so its temporaries come before it unbraced, as they do for an expression statement in a block, whose compound literals live to the end of the block (C23 6.5.2.5); any other statement is wrapped in braces with them, and a `for` whose condition or increment needs temporaries moves its first-clause declaration into those braces before them. With `T t;` standing for each declaration:

    ```text
    int n = cfg?.limits?.max ?? 64;   T t1; T t2; int n = ((t1 = cfg) && (t2 = t1->limits) ? t2->max : 64);
    name = p ?? "anon";               T t0; name = ((t0 = p) ? t0 : "anon");
    q = p?.next ?? q;                 T t1; T t0; q = ((t1 = p) && (t0 = t1->next) ? t0 : q);
    q = p?.next;                      T t1; q = ((t1 = p) ? t1->next : nullptr);
    p?.close();                       T t1; ((t1 = p) ? (void)Node__close(t1) : (void)0);
    int *c = &p?.count;               T t1; int *c = ((t1 = p) ? &t1->count : nullptr);
    x = pp?.value ?? 0;               T t1; T t2; x = ((t1 = pp) && (t2 = *t1) ? t2->value : 0);
    ```

    Why each form is C23-equivalent to its Cove meaning: `typeof_unqual` does not evaluate an operand whose type is not variably modified, and a declaration without an initializer runs no code, so nothing moves before the statement. Each operand is evaluated once, where it was written, by the assignment to its temporary, whose type is the operand's own without qualifiers, as its value has after lvalue conversion, so no conversion happens. `&&` and `?:` evaluate their first operand first, with a sequence point after it, and their second only when needed, which is the rule that a failed test skips the rest. `t ? t : b` has the type of `a ? a : b` (4.4); `nullptr` beside a pointer gives that pointer's type, and two `void` branches are allowed. Braces end a scope, and with it the life of a compound literal, so an expression statement in a block gets none, while the body of a control statement is a block in C already (6.8.4, 6.8.5) and a label in a block takes its statement's temporaries unbraced too. Jumping past a declaration of a type that is not variably modified is allowed; a `goto` or `case` that jumps past a statement whose tested operand has a variably modified type is rejected by the C compiler. `[[maybe_unused]]` covers an operand of `sizeof`, `typeof` or `_Generic`, which is not evaluated. The generated C needs C23 `typeof_unqual`, which clang 20 has.

    Vector operations store values read more than once in temporaries declared the same way, with the vector's spelled type in place of `typeof_unqual` (7.11).

- A `defer` prints nothing where it stands; its deferred statement is copied to each place where control leaves its scope (7.12).

- A call of C's `assert`, the macro of `<assert.h>`, written in a Cove function keeps C's `assert` around its condition and adds, after `||`, a call of the `_Noreturn` function `cove_assert__` with the condition as written in Cove, as C's `#` spells its tokens, the call's file and line, and the function's name as declared. When the condition is false, `cove_assert__` prints `<file>:<line>: <function>: assertion failed: <condition>` to stderr and aborts; when it holds, nothing is called, and after the assert the C compiler knows that it holds, as after C's own. C's `assert` still decides, so `NDEBUG` keeps its C meaning: the condition is then not evaluated, and Cove prints the call as written, as it does every argument that a macro drops (2.4). `cove_types.h` declares `cove_assert__`, and the generated file `cove-assert.c` defines it, only when the program prints such an assert. C's `assert` is a macro named `assert` defined in the file where `#include <assert.h>` defines it with the build's flags, when that file is a system header, as libclang tells; one that another header gives, even a file named `assert.h` of one's own or in a system directory, is an ordinary macro call. In `List<T>`'s method `at`:

    ```text
    assert(i < self._len);    assert((i < self->_len) || (cove_assert__("i < self._len", ".../std/list.cove", 103, "at"), false));
    ```

    which, for `v.at(0)` on an empty `List`, prints `.../std/list.cove:103: at: assertion failed: i < self._len`. The predefined identifiers of the function's name, `__func__` and gcc's `__FUNCTION__` and `__PRETTY_FUNCTION__`, print as a string literal of the same name, `"at"`, where they are written in Cove code and no declaration gives them (3.6); in a macro's expansion, which is C, they keep C's meaning, the function's C name.

- An enum computes as its underlying type (C23 6.7.2.2, 6.3.1.1): `w + 0` is an `unsigned long` for `enum Wide : unsigned long`, and an `int` for `enum Small : unsigned char`, whose type promotes. The type is the fixed one, else the one that clang chooses with the build's flags: a header's enum's is read with its declaration, and a Cove enum's is asked of libclang, by its values and attributes after the module's C file, when the enum's type is first needed, so `NEXT` of `enum Next { NEXT = HUGE + 1 }` asks about `enum Big` first. So clang makes `enum Color { RED, GREEN }` an `unsigned int`, and `-fshort-enums` an `unsigned char`. A fixed type that does not hold one of its enum's values is an error. An enumeration constant's own type is C23 6.7.2.2's: the enum's type when the enum has a fixed type or a value outside `int`, else `int`. Cove cannot tell the type of a Cove enum with a value Cove does not evaluate (7.13), of one libclang rejects, and of any enum, a header's too, with values no integer type holds, which clang truncates and warns of (`-Wenum-too-large`, read also under `-w` and in a system header), a header's constants then having the truncated values the program has, which an `[[exact]]` parameter does not take as values its type holds (7.13); arithmetic on such an enum's values has a type Cove cannot tell (2.4), whose warning says which of these it is: `Cove does not evaluate the value of 'WORD', so it cannot ask libclang the underlying type of 'enum Sized'`.

- Struct layout and calling convention are those of the target's C ABI.

### 7.5 Inlining

Cove inlines nothing itself. It places copies of function bodies where the C compiler of another module can see them.

- **`inline` on a function**, impl functions included, is a hint, while `[[inline]]` at a call forces inlining (decided, section 9). An exported `inline` function gets a copy of its body in its module's header, and every call of the function, in any module, calls that copy, which the C compiler may inline. The original stays in the module's `.c` file, so `&f` and C callers still reach one function. A `static inline` function needs no copy, since only its module can call it.
- **`[[inline]]` before a statement** inlines every call of a Cove function in that statement, nested calls included: method calls, promoted methods, `T::f()`, `T::Tr::f()` and `Tr::m(p)`. The callee need not be `inline`, and may be generic (8.1, 8.6). Calls of C functions, macros and function pointers, a bound's methods (8.7) and operators (8.8) are left alone.
- `[[inline]]` may mark an expression statement, a `return`, a block-scope declaration or a destructuring declaration (6.3). It is an error on any other statement, on a statement that calls no Cove function it can inline, and on a file-scope declaration or an impl function, which are marked `inline` instead, as is a parameter: `inline` on a parameter of a generic function gives each function it receives a copy of its own (8.1), and `[[inline]]` before a parameter is an error that says so.
- A call that cannot be inlined is an error: the callee has no body Cove sees, or takes a variable number of arguments; or the `[[inline]]` calls that are not refused lead from the callee back to the function the call is in, the callee itself included, whatever their type arguments, as each copy would hold the next for ever. A call of the function it is in gets `a function cannot inline a call to itself`; with `ping` forcing a call of `pong` and `pong` one of `ping`, both calls are errors, `cannot inline 'pong()': its '[[inline]]' calls lead back to 'ping', so the inlining would never end`. So is a call in a generic body whose callee a function of an impl on one instance replaces (8.6), for a copy where it does, unless that function has type parameters of its own.
- **A forced generic call** calls an always-inline copy for its type arguments, `<copy name>__always_inline__`, beside the ordinary copy that unmarked calls keep (8.5). Forcing a call forces nothing inside the callee's body: an unmarked call there stays as written, and a marked one is forced in each copy for that copy's types.
- A copy of a body is a second function in another translation unit, so the body may not define a `static` local that is not `const`. The body of an exported function may not use a `static` function or variable of its module either, other than a file-scope `constexpr` object its types header defines (7.4), even when every `[[inline]]` call is in that module, because its copy is in the header. A `static` function's copy is in its own `.c` file and may use them. An exported `inline` function must follow both rules too. A copy may call generic functions; the header then also holds their copies (8.5), guarded so each translation unit defines one.

```cove
// calc.cove
inline int twice(int x) { return 2 * x; }
int add(int a, int b) { return a + b; }

// in main: [[inline]] n = calc::add(1, 2);   int m = calc::twice(3);
```

lowers to the header

```c
int calc__twice(int x);
[[maybe_unused]] static inline int calc__twice__inline__(int x);
int calc__add(int a, int b);
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b);

[[maybe_unused]] static inline int calc__twice__inline__(int x) { return 2 * x; }
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b) { return a + b; }
```

and, in `main.c`, `n = calc__add__always_inline__(1, 2);` and `int m = calc__twice__inline__(3);`. The copies are `static inline`, so no inline function with external linkage appears in the generated C, and C23's rules for those (6.7.4) never apply. Copies made for `[[inline]]` carry `gnu::always_inline`, which clang honors at every optimization level. Copy names end in two underscores as generated names do (7.4). A header that holds copies includes the headers of its module's imports after its prototypes, so a body may call them and import cycles still work. So does a header whose declarations name another module's function or variable, as a constant defined in place because a test file names it (7.9) may, or an exported `int copy[sizeof other::table];`: such a declaration, and those whose type names it, come after those includes.

### 7.6 Named variadic parameters

A function may name its variable arguments, `...args` in place of the final `...`. In the body, `args` is a `va_list` that Cove has started with `va_start` and ends with `va_end` when the function returns. The body passes it on or reads it with `va_arg`, and a call whose last argument is `...args` forwards it to another such function:

```cove
// log.cove
import c "stdio.h";
import c "stdarg.h";

[[gnu::format(printf, 2, 3)]] int say(const char *tag, const char *fmt, ...args) {
    printf("[%s] ", tag);
    return vprintf(fmt, args);
}

int sum(int count, ...args) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }
    return total;
}

[[gnu::format(printf, 1, 2)]] int warn(const char *fmt, ...args) {
    return say("warning", fmt, ...args);      // forwards args
}
```

- `...name` may end the parameter list of any function declarator. Only a function definition gives it meaning; in a declaration, a trait's included, the name has no effect, as a parameter name in a prototype has none. Plain `...` keeps its C meaning.
- Every parameter before `...name` must have a name.
- `args` is a parameter of type `va_list`, as in the definition of `vprintf`, so the body does not call `va_start` or `va_end` on it. Where `va_list` is an array type, as on x86-64, `&args` is therefore not a `va_list *`; copy `args` with `va_copy` first. `va_arg` and `va_copy` come from `stdarg.h`, which the module imports like any header (2.4).
- **Forwarding:** a call whose last argument is `...e`, where `e` is a `va_list`, passes `e` in place of variable arguments, after exactly the parameters before the callee's `...name`. `e` may be the function's own `args`, a copy made with `va_copy`, or a `va_list` a function with plain `...` started itself. The callee must be a Cove function whose definition has a named variadic parameter, called in any form of 3.4. A function with plain `...`, a C function, a macro or a function pointer is an error.
- Forwarding passes `e` as C passes a `va_list` to `vprintf`, without a copy, so once the callee has read from it, `e` may only be ended (C23 7.16). To forward the same arguments twice, forward a copy first:

    ```cove
    va_list copy;
    va_copy(copy, args);
    int once = sum(count, ...copy);
    va_end(copy);
    int twice = once + sum(count, ...args);
    ```

- A forwarding call is a call of the function: its result is must-use unless the function is `[[discardable]]` (6.1), and a function with a return type list forwards in the positions of 6.4, such as `return pair(n, ...args);`.
- A call without `...e`, and `&f`, reach `f` itself, an ordinary variadic C function, so function pointers and C callers work unchanged.
- `inline` on such a function makes no copy (7.5), since C compilers do not inline a function that calls `va_start`. `[[inline]]` reports a call of one, forwarding or not, as one that takes a variable number of arguments (section 9).

The function becomes a wrapper of a second function, its **va_list variant**, named after its symbol (3.6) with `__va__` appended (7.4), which takes its parameters and then `[[maybe_unused]] va_list args`, since a body need not read it, and holds its body. In module `log`, `say` lowers to

```c
int log__say(const char *tag, const char *fmt, ...) { va_list args; va_start(args, fmt); int cove_r__ = log__say__va__(tag, fmt, args); va_end(args); return cove_r__; }
int log__say__va__(const char *tag, const char *fmt, [[maybe_unused]] va_list args) {
    printf("[%s] ", tag);
    return vprintf(fmt, args);
}
```

and `say("warning", fmt, ...args)` to `log__say__va__("warning", fmt, args)`. The wrapper's temporary has the function's return type as written; a `void` function's wrapper calls the variant as a statement. With no parameter before `...args`, the wrapper calls `va_start(args, 0)`, since C23 reads only its first argument (C23 7.16.1.4). The variant's prototype follows the function's, in the module's header, or in its `.c` file for a `static` function, after `#include <stdarg.h>`. The variant gets the function's attributes, except `deprecated` and `gnu::sentinel`, however spelled, which stay on the function, so the C compiler checks neither on a forwarding call, and `gnu::format(printf, 2, 3)`, also spelled `__format__`, which becomes `gnu::format(printf, 2, 0)`, the form for a function that takes a `va_list`. C code may call the variant with a `va_list` of its own.

Why the lowering is C23-equivalent: the wrapper invokes `va_start` and `va_end` in the same function, as C23 7.16.1 requires, and a `va_list` may be passed to another function, which reads the variable arguments with `va_arg` in order (C23 7.16). The variant's result initializes a temporary of the same type, so no conversion happens, and the wrapper returns it. A forwarding call passes its other arguments to the variant's parameters, which are the function's, so they convert as in a call of the function (C23 6.5.2.2).

### 7.7 String literals as Str

The compiler knows `std::string::Str` ([docs/std/string.md](std/string.md)). A string literal converts to it where its value is converted to a `Str` as if by assignment. A struct named `Str` in any other module is an ordinary struct.

```cove
// labels.cove
import std::string { Str };

struct Label { Str text; int width; }

static Str units[] = { "B", "KiB", "MiB" };

Str unit(int i) {
    return i >= 0 && i < 3 ? units[i] : "?";
}

size_t measure(Str s) { return s.len; }

int main() {
    Label total = { "total", 8 };
    Str nul = "a\0b";

    return measure("four") == 4 && nul.len == 3 && total.text.len == 5 && unit(1).len == 3 ? 0 : 1;
}
```

- A literal converts in these places: the initializer of an object at any scope, including a brace list item, wherever its position or designators place it (5.5); an argument whose parameter in the callee's prototype is `Str`, in any call form of 3.4, but not an argument after `...`; the value of `return` in a function returning `Str`, and a value of `return a, b;` whose element type is `Str` (6.2); the right operand of `=`; and a branch of `?:` that is itself in one of these places. A `?:` with a literal beside a `Str` anywhere else is an error, as C23 6.5.15 allows no array beside a structure: `(flag ? s : "lit").len`; so is a `??` with one, `p?.name ?? "none"`. Parentheses around the literal make no difference. The type may be `Str` with any qualifiers, through any typedef.
- A literal converts when it is a `char` array (2.4): its pieces have no encoding prefix and its string macros expand to none, so `"%" PRId64` and `PRId64 "\n"` convert. The `u`, `U` and `L` forms, a literal with such a piece, and one with no Cove type (2.4) keep their C meaning.
- The `Str`'s `data` points to the literal's array, which has static storage duration (C23 6.4.5), so it stays valid after the function returns. Its `len` counts every byte of the array but the terminating null character: `"a\0b"` has length 3, and `""` has length 0, with `data` pointing at the null character.
- A literal item for a `Str` member or element fills it whole; a `Str` is no aggregate that needs braces of its own (5.5). A brace list for a `Str` object itself keeps its C meaning, since its first member is `const char *`.

    | Cove | Meaning |
    | --- | --- |
    | `static const Str words[] = { "if", "else" };` | two elements, lengths 2 and 4 |
    | `Entry e = { "one", 1 };`, `Entry` being `struct Entry { Str key; int value; }` | `key` is `"one"` with length 3, `value` is 1 |
    | `Str s = { "abc", 2 };` | C's meaning: `data` is `"abc"`, `len` is 2 |
    | `Str s = { "abc" };` | C's meaning: `data` is `"abc"`, `len` is 0 |

- Everywhere else a literal is C's `char` array: `printf("hi")`, `const char *p = "hi";`. A literal never converts to a `std::text::utf8::Utf8` (section 9). A value that is not a literal, a `char *` included, never converts to a `Str`: it is the conversion error of 7.1, with a note that a C string becomes a `Str` with its method `to_str()`, which also names `std::string` where the file does not import it (3.5).

When the literal itself, not in parentheses, is the whole initializer of an object or of a brace list item, outside a macro's argument (7.4), it lowers to a brace list of `Str`'s two fields; everywhere else, to a compound literal of `Str`'s struct type holding that list. In module `m`:

| Cove | Generated C |
| --- | --- |
| `Str s = "hi";` | `struct std__string__Str s = { "hi", sizeof("hi") - 1 };` |
| `static const Str w[] = { "if" };` | `static const struct std__string__Str w[] = {{ "if", sizeof("if") - 1 }};` |
| `n = m::width("abc");` | `n = m__width((struct std__string__Str){ "abc", sizeof("abc") - 1 });` |
| `static const Entry e = { "one", 1 };` | `static const struct m__Entry e = {{ "one", sizeof("one") - 1 }, 1};` |

Why the lowering is C23-equivalent: the array converts to a pointer to its first element, which initializes `data` (C23 6.3.2.1, 6.7.10). `sizeof` of a string literal is the size of its array, the terminating null character included, and its operand is not evaluated (C23 6.4.5, 6.5.3.4), so the length is an integer constant expression and no second string exists. A brace list of an address constant and an integer constant expression is a valid initializer for an object of static storage duration (C23 6.6, 6.7.10); a compound literal is not, which is why a whole initializer gets the braces alone. The brace list stands where the literal stood, for the `Str` the literal initializes, since every enclosing aggregate has its own braces (5.5).

### 7.8 Tests

A test is a function marked `[[test]]` in a test file: a module of a project's source root, `source/` (2.6), whose name ends in `_test`, such as `scores_test` from `source/scores_test.cove`. Only a project has test files: in the build of a single file, every module is an ordinary one whatever its name, so a mark there is an error. `cove test` builds the project's test files into one program, the test build ([Building Cove programs](build.md#testing)). Every other build ignores the files it does not import.

- `[[test]]` takes no arguments and marks an exported function `void name()` with a body, at file scope and without type parameters. Anywhere else it is an error, in every build: in a function body, on a struct, union or enum, in a trait or an impl, with arguments, or in a file that is no test file. A mark's error names the first of these conditions its declaration fails, as `'f' is static`. `cove test` also reads every `.cove` file under `source/` that the test build does not load, so a mark there is an error too, judged on the lines the C compiler keeps there, which are decided with that file's own imports (2.4); a file there that does not lex, or whose imports cannot be loaded while it holds a mark, fails the run, since Cove cannot tell whether it holds a test.
- A benchmark is a function marked `[[bench]]`, under `[[test]]`'s rules. A test build holds both; `cove test` runs the tests, and `cove test --bench` the benchmarks ([Building Cove programs](build.md#benchmarks)). A function marked both is a benchmark.
- `[[test]]` and `[[bench]]` are consumed by Cove and change nothing about the function.
- A test build has a `main` of its own. A `main` in a test file is an error; a `main` in another module is renamed `<prefix>__main` in the test build, and returns 0 when its body reaches its `}`, so a test can call it (7.9).
- In a test build a test file takes no `[[export]]`, and no function of its impls on one instance may hide a function of a module that is not a test file (8.6): either would change the code under test for every test. Impls on the test file's own types, and functions that hide nothing, are allowed.
- `std::test`'s `equal`, `equal_text` and `equal_c_text` take their arguments as they are: their parameters are `[[exact]]` (7.13). Test code otherwise converts as C does.
- A test file may mock functions and reach other modules' statics (7.9).
- A helper module for tests is a test file without tests. When another test file imports it, it gets no warning for having no test, and the rules of a test file apply to it as to any.
- **Checks:** every call whose result is `std::test`'s `Outcome`, whatever the callee (a function of `std::test` named directly or in parentheses, a pointer to one, or a function of the test's own that returns one), passes that result through `std::test::report`, with the call's file, line and the text of that line. `report` prints a failure that no report has printed yet, so a failed check inside a function of the test's own is printed once, at the check, and stops the test if the result is `FATAL`. The enum and `report` are a language item, recognized by module and name as `Str` is (7.7). Calls in `std::test`'s own file, and of `report`, are left alone.
- **Results:** `cove test` runs each test in a process of its own and judges it from the records that its processes append to a results file, its end and its output ([Building Cove programs](build.md#testing)): a test passes when its function returned and its process exited 0, or when it called `std::test::expect_abort(text)` and then ended by `SIGABRT` after printing `text`; a failed check or a skip in any of its processes decides before either, and so does a test that `std::test` finds it cannot judge, as one whose `expect_abort` text is over 256 bytes, which fails with that reason. No exit status alone passes a test.

```c
std__test__report__inline__(std__test__check__inline__(n == 1), "source/a_test.cove", 8, "test::check(n == 1);");
```

### 7.9 Mocks and statics in tests

In a test build (7.8), `std::test::mock(f, fake)` makes every call of `f` call `fake` until `unmock(f)` or the end of the test's process, and a test file reaches every module's `static` names.

- **Statics.** In a test file, `m::name` and `import m { name };` name `m`'s own `static` declaration too. It stays `static` in Cove, so 7.5's and 8.4's rules apply to it as before, and gets external linkage in the test build's C: it is declared in `m`'s header without `static` and without `inline`, a `constexpr` object that names a function or variable is defined there, while one its types header defines needs nothing (7.4), and an array of unknown size is declared incomplete. Naming a static generic gives every static of its module external linkage, since its copy is printed in the test file. Outside a test build, and in a module no test file names, statics are unchanged. The module that defines `main` is reached like any other, its `main` as `m::main` (7.8).
- **Targets.** `f` is a function's name: a Cove function, a generic's copy (`twice<int>`), a static, a binding without a body, a C function a header of the file declares, or a method or static function written `T::m`, `T::Tr::m` or `T::m<A>`. The C name that `[[export]]` gives a Cove function names that function, so it is mocked as the Cove function is. In mock's and unmock's first argument, `T::m` names a method when `T` has no static function `m`, and `T` may be a typedef written in Cove of a built-in or pointer type to name its impls' functions (3.8). `fake` has `f`'s type, a method's with `self` as its first parameter, or is a pointer to a function of that type: `mock(lib::f, g)` with `int f(int x)` and `static long g(long x)` is an error, `the fake must have the type of 'lib::f', 'int (int)', but it has 'long (long)'`. A fake whose type Cove cannot tell is left to C (below). For a function with several results, `fake` must be the name of a function of `f`'s type.
- **Where it applies.** A mocked Cove function is replaced in every call: direct, through a pointer or table saved at any time, in its inline, always-inline and generic copies, a bound's method and an operator (8.7, 8.8). A mocked C function or binding is replaced in each use of its name in Cove code, `&f` included, also through a block-scope declaration of the function, which names the external function in C, but not where C calls it: in a C library, a header's inline function, a macro's expansion, or through a pointer saved before `mock` ran. `std::test`'s own code is never replaced, so a check reports under any mock.
- **Errors.** `f` cannot be: a variable; a C name a macro also defines; a C name the file's headers do not declare, such as a `__builtin_`; a function that does not return, as clang reads its declaration, whatever attribute or macro says so, or a C function for which Cove cannot tell, when C reports an error for a call of it with a stand-in per parameter; a Cove function with variable arguments; one with an attribute that lets the C compiler assume what it does (`const`, `pure`, `malloc`, `noreturn`, `returns_nonnull`, `unsequenced`, `reproducible`, `leaf`, `alloc_size`, `assume_aligned`, with any prefix, also spelled `__name__`); or a generic's copy inside a generic function. A mocked C function in a file-scope, `static` or `constexpr` initializer is an error, and so is one as the argument of a `cleanup` attribute, with any prefix, which the C compiler calls where no hook is. Outside a test build `mock` and `unmock` are errors. Each refused case is mocked by putting a Cove function in between.
- **Release.** Under `cove test --release`, mocks have no hooks: a call of `mock` or `unmock` checks its arguments and skips the test, as `std::test::skip` does, also from a process the test forked, and the program is compiled as without mocks. A macro is not an error there.
- **Lowering.** Each mocked function, copy and C name has a hook, `void (*<C name>__mock__)(void)`, declared in `cove_types.h` and defined in the generated main. A mocked Cove function's definitions start, on the line of their `{`, with `if (h != nullptr) { return ((typeof(f) *)h)(args); }`; an always-inline copy of a generic tests its ordinary copy's hook. A mocked C name `f` prints as `(*(h != nullptr ? (typeof(f) *)h : &f))`. `mock(f, g)` prints as `((void)(h = (void (*)(void))_Generic((g), typeof(f) *: (g))))`, which keeps C's check of a fake whose type Cove cannot tell; with several results the hook holds an adapter `cove_fake<n>__` that calls `g` and returns its values in `f`'s struct (7.4). An unnamed parameter of a mocked function gets the name `cove_p<i>__`.

```c
int dep__plain(int x) { if (dep__plain__mock__ != nullptr) { return ((typeof(dep__plain) *)dep__plain__mock__)(x); }
    return x + 1;
}
```

### 7.10 128-bit integers

`int128_t` and `uint128_t` are built-in types: signed and unsigned integers of 128 bits, for products and sums that overflow 64 bits.

```cove
uint128_t product = (uint128_t)a * b;    // a and b are uint64_t
uint64_t low = (uint64_t)product;
uint64_t high = (uint64_t)(product >> 64);
```

- **Names.** `int128_t` and `uint128_t` are keywords (7.1) and need no import. Declaring either name is an error, also as a typedef pasted from C, `typedef unsigned __int128 uint128_t;`: delete such a typedef.
- **C's spelling.** `__int128`, the GCC and Clang extension, is accepted: `__int128` and `signed __int128` are `int128_t`, and `unsigned __int128` is `uint128_t`. They combine with no other type keyword: `long __int128` and `unsigned int128_t` are errors. Diagnostics, mangled names and the generated C name the types `int128_t` and `uint128_t`, however they were written.
- **Conversions.** They are integer types of rank above `long long`, so the usual arithmetic conversions treat them as C treats `__int128`: `uint64_t * uint128_t` is `uint128_t`, `int128_t + unsigned long` is `int128_t`.
- **Literals.** No literal has a 128-bit type. A literal keeps its C type, at most `unsigned long long`; a wider constant is a cast and a shift, `(uint128_t)1 << 100`.
- **C headers.** A header's `__int128` and `unsigned __int128`, also through a typedef or GCC's `__int128_t` and `__uint128_t`, have these types (2.4); in a Cove file `__int128_t` and `__uint128_t` are errors that name `int128_t` and `uint128_t` (7.1).
- **Elsewhere.** They are arithmetic built-in types like the others: an impl may attach to them (3.8, `impl uint128_t` with symbols `<module>__uint128_t__m`), they may be type arguments (8.3, copies `…__uint128_t`), and they satisfy the operator traits as C defines their operators (8.8).
- **Bit-precise and complex types.** `_BitInt(N)` and `unsigned _BitInt(N)`, whose width `N` is a decimal literal of at least 2 bits signed and 1 unsigned, and `float _Complex`, `double _Complex` and `long double _Complex`, written in Cove or read from a header, are arithmetic built-in types with C23's usual arithmetic conversions. A bit-precise type ranks above every standard type of less width and below the standard types of its width, and is not promoted, so `_BitInt(24) + int` is `int`, `_BitInt(8) + _BitInt(8)` is `_BitInt(8)` and `unsigned _BitInt(64) + long` is `unsigned long`. A complex operand makes the result complex, of the higher real type: `float _Complex * double` is `double _Complex`. They may be type arguments (8.3, copies `…__bitint24`, `…__unsigned_bitint24`, `…__double_complex`), and they satisfy the operator traits as C defines their operators, a complex type all but `Ord`, since C has no `<` on complex numbers (8.8). No impl attaches to them (3.8). The C compiler checks a width against its limit.
- **Lowering.** `cove_types.h` declares both names before any `import c` header:

    ```c
    #ifdef __SIZEOF_INT128__
    __extension__ typedef __int128 int128_t;
    __extension__ typedef unsigned __int128 uint128_t;
    #endif
    ```

    and every 128-bit type prints as one of them. `__extension__` keeps `-pedantic-errors` from rejecting `__int128`. A C header may declare the same typedef with the same type, which C allows; one that declares either name as another type is reported by the C compiler. On a target without a 128-bit integer, a program that uses the types fails in the C compiler, and one that does not compiles; Cove targets 64-bit platforms.

### 7.11 Vector types

A vector type holds a fixed number of lanes of one arithmetic type and has C's operators lane by lane, as the GCC and Clang vector extension defines them; the C compiler lowers them to SSE, AVX or NEON as its flags allow.

```cove
typedef float<3> Vec3;
typedef float<4> Vec4;
float<4> mix(float<4> a, float<4> b, float t);    // no typedef needed
typedef float V8f [[gnu::vector_size(32)]];       // C's form: 32 bytes, 8 lanes
```

- **Declaring.** A type followed by a lane count in angle brackets, `float<4>`, is a vector of that many lanes of that type. It works wherever a type does: in declarations, parameters, return types and return type lists, members, casts, compound literals, `sizeof`, `typeof`, impl heads such as `impl float<4>` and `impl int32_t<4>`, and type arguments such as `Pair<float<2>>`, whose `>>` closes both lists (8.3). The count is a decimal integer literal and follows all the declaration specifiers, which may come in any order (`unsigned char<16>`, `char unsigned<16>`, `long long<2>`); `const float<4>` and `float const<4>` are a `const` vector. Qualifiers and storage classes go before the type, so `float<4> const v` is an error. The type before `<` is a built-in type or a typedef name the file knows as a type (`int32_t<4>`, `Real<2>`). After a type, `<` followed by a number is a lane count and anything else type arguments; in an expression, `n < 4 > m` with a value `n` stays two comparisons. `[[gnu::vector_size(n)]]` after a typedef's name declares a vector of `n` bytes, as in C, also with a decimal integer literal; anywhere else it is an error (7.1). `[[vector(n)]]`, Cove's earlier spelling, is an error that shows the new one. A C header's vector types, such as `immintrin.h`'s `__m128` and `__m256i`, are vector types too; their names start with `__`, so an import lists them to make them visible (2.4): `import c "immintrin.h" { __m128, __m256i };`.
- **Lanes.** The lane type is an integer type other than `bool`, also through a typedef such as `int32_t`, or `float` or `double`. The lane count is 3, or a power of two whose lanes take at most 64 bytes; `vector_size` counts bytes, which must be a power of two:

    | Type | Result |
    | --- | --- |
    | `float<4>` | 4 lanes |
    | `double<8>` | 8 lanes, 64 bytes |
    | `typedef int32_t I4 [[gnu::vector_size(16)]];` | 4 lanes of `int` |
    | `float<5>`, `double<16>`, `float<0>` | an error: no such lane count |
    | `typedef float V3 [[gnu::vector_size(12)]];` | an error; write `float<3>` |
    | `float<4u>`, `float<N>`, `typedef float V [[gnu::vector_size(4 * 4)]];` | an error: not a decimal integer literal |
    | `bool<4>`, `long double<2>`, `CharPtr<2>` with `typedef char *CharPtr;` | an error: no such lane type |
    | `Vec4<2>` with `typedef float<4> Vec4;`, `T<4>` for a type parameter `T` | an error: a vector and a type parameter are no lane type |

- **Three lanes.** A 3-lane vector is stored as 4 lanes: a `Vec3` takes 16 bytes and is aligned to 16. Nothing in Cove reads the fourth lane: no swizzle, no literal subscript, no comparison. Keep packed points in a `float[3]` or a struct, and spread them into a vector to compute.
- **Types.** Two vector types are the same when their lane types and counts agree; typedefs are transparent, so `Vec4` and `__m128` are one type, while `Vec3` and `Vec4` are two. Messages write a vector type as its lane type's built-in name and its count: `float<4>`, and `int<4>` for `int32_t<4>`.
- **Operators.** With `Vec4 v, w` and `Vec3 p`:

    | Operands | Result type |
    | --- | --- |
    | `v + w`, `v - w`, `v * w`, `v / w`, `v % w`, `v & w`, `v \| w`, `v ^ w`, `v << w`, `v >> w` | `Vec4`, the left operand's type |
    | `v * 2`, `2.0f - v` | `Vec4`: the scalar applies to each lane, when it converts to the lane type without loss |
    | `v < w`, `v <= 1`, `v > w`, `v >= w` | the lane mask, `int<4>`: each lane -1 or 0 |
    | `v == w`, `v == 0` | `bool`: every lane equal |
    | `v != w` | `bool`: some lane differs |
    | `p + v`, `p == v` | an error: lane counts differ |
    | `-v`, `+v`, `~v` | `Vec4` |

    The two operands must have the same lane count, and the result has the left one's type. The lane mask of 8-byte lanes has `long` lanes, of 4-byte lanes `int`, of 2-byte `short` and of 1-byte `signed char`. For a lane mask of equality, write `(a <= b) & (a >= b)`. `&&`, `||`, `!` and conditions keep C's rules.

- **Conversions.** A vector converts implicitly only to a vector of the same lane count: `Vec4 v = p;` with `Vec3 p` is an error. The rule holds through pointers too: `Vec4 *q = &p;` is an error. A cast keeps C's meaning and reinterprets the bits: `(IVec4)v` gives the bit patterns of `v`'s floats.
- **Subscripts.** `v[i]` is one lane, as in C. An integer constant whose value Cove knows (7.13) at or past the lane count is an error, so `p[3]` on a `Vec3` is, and so is `p[N]` with `#define N 3`.
- **Swizzles.** On a vector of up to 4 lanes, `.` followed by 1 to 4 of the letters `x`, `y`, `z` and `w`, lanes 0 to 3, names lanes:

    | `Vec4 v`, `Vec2 w` | Meaning |
    | --- | --- |
    | `v.x` | lane 0, an lvalue of the lane type: `v.x = 1`, `v.y++` |
    | `v.zyx`, `v.xxyy` | a new vector of that many lanes of the lane type; letters may repeat |
    | `v.zx = w` | stores `w`'s lanes into lanes 2 and 0; letters may not repeat |
    | `v.xy += w` | `v.xy = v.xy + w`, with `v` evaluated once |

    Read, a swizzle of several lanes gives a new vector, not an lvalue: only `=` and compound assignment store through it, as the table shows. So `&`, `++` and `--` on it are errors, as is any write into its lanes through another swizzle or a subscript, such as `v.xy.x = 1`, and a destructuring target that is one or reaches into one (6.3), such as `v.zw` in `n, v.zw = f();`. A lane, `v.x` or `v[0]`, has no address, as clang has it, so a method called on one receives a copy (3.4 step 6). A letter past the lane count (`p.w` on a `Vec3`), a swizzle of a vector of more than 4 lanes (use subscripts) and a swizzle after `?.` or `->` are errors. A swizzle counts as a field in member lookup (3.4): it comes before a method of the same name. Its object is evaluated once.

- **Brace lists.** A vector item without a designator in a vector's brace list gives all its lanes: `(Vec4){ p, 1 }`, `Vec4 h = { v.xy, v.zw };`. The items may not give more lanes than the vector has: `(Vec3){ 1, 2, 3, 4 }` is an error. Missing lanes are zero, as in C. A vector member or element of an enclosing list has its own braces, as any aggregate (5.5).
- **Impls, generics, bounds.** A vector type takes impls as a built-in type does (3.8): `dot` in `impl Vec3` is `main__float_x3__dot`, and `impl float<3>` names the same type as `impl Vec3`. It may be a type argument (8.3), with the mangled form `float_x4` (8.5). It satisfies `Add`, `Sub`, `Mul` and `Div` through C's operators, and not `Eq` or `Ord` (8.8).
- **Lowering.** A vector type prints as `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`, 3 lanes as 4, its qualifiers before it and its lane type as written (`int32_t<4>` prints `typeof(int32_t __attribute__((vector_size(4 * sizeof(int32_t)))))`), and a typedef of one as `typedef typeof(…) main__Vec3;`; a typedef in C's form keeps its attribute. Each value read more than once goes in a temporary `[[maybe_unused]] <spelled type> cove_n<line>_<col>_<level>__;`, placed before the statement as in 7.4: level 0 for a mask, a swizzle's object or a written value, 1 for the address written into, 2 for a spread item. With `V2` and `V4` standing for the spelled types and `T t0;` for each temporary's declaration, in module `main`, with `Vec4 v, x`, `Vec2 u, w`, `Vec3 a, c, p`, `Vec4 *g()`, `Vec3 f()` and `Vec4 h()`:

    ```text
    Vec2 y = v.yx;                  main__Vec2 y = (V2){ v[1], v[0] };
    Vec2 b = h().ww;                T t0; main__Vec2 b = (t0 = main__h(), (V2){ t0[3], t0[3] });
    v.zx = w;                       T t0; (t0 = w, v[2] = t0[0], v[0] = t0[1]);
    v.xy += w;                      T t0; (t0 = (V2){ v[0], v[1] } + (w), v[0] = t0[0], v[1] = t0[1]);
    g().xy = w;                     T t1; T t0; (t1 = &(*main__g()), t0 = w, (*t1)[0] = t0[0], (*t1)[1] = t0[1]);
    u = v.zx = w;                   T t0; u = (t0 = w, v[2] = t0[0], v[0] = t0[1], t0);
    bool e = a == c;                T t0; bool e = ((t0 = (a == c)), (bool)((t0[0] & t0[1] & t0[2]) != 0));
    bool d = v != x;                T t0; bool d = ((t0 = (v != x)), (bool)((t0[0] | t0[1] | t0[2] | t0[3]) != 0));
    bool m = v == x;                T t0; bool m = ((t0 = (v == x)), (bool)((t0[0] & t0[1] & t0[2] & t0[3]) != 0));
    Vec4 k = { p, 1 };              main__Vec4 k = {p[0], p[1], p[2], 1};
    Vec4 q = (Vec4){ v.xy, v.zw };  main__Vec4 q = (main__Vec4){v[0], v[1], v[2], v[3]};
    Vec4 r = (Vec4){ f(), 1 };      T t2; main__Vec4 r = (main__Vec4)(t2 = main__f(), (V4){t2[0], t2[1], t2[2], 1});
    Vec4 s = { h().zy, 7, 8 };      T t0; main__Vec4 s = (t0 = main__h(), (V4){t0[2], t0[1], 7, 8});
    ```

    Why each form is C23-equivalent to its Cove meaning: each value read more than once is evaluated once, by the assignment to its temporary, which has the value's own type, so no conversion happens; the comma operator sequences that assignment before the reads; a brace list's items are evaluated in an unspecified order (C23 6.7.10), so a temporary is assigned before the list, in a comma expression, never inside it; an operand that names a variable is read directly, since reading it again has no effect, unless it is `volatile`, whose every read counts. A write whose value is thrown away leaves out the final `, t0`. A vector operation that needs a temporary is allowed only in a function body. The generated C passes `-Wno-psabi`: clang otherwise warns that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags.

### 7.12 Deferred statements

`defer` before a statement postpones that statement, the deferred statement, until control leaves the block holding the `defer`: at the block's closing `}`, or by a `return`, `break`, `continue` or `goto` that leaves it. The rules follow ISO/IEC TS 25755, the defer technical specification that C2y is expected to adopt as `_Defer`, narrowed where the last bullets say.

```cove
int first_byte(const char *path) {
    FILE *in = fopen(path, "rb");

    if (in == nullptr) {
        return -1;
    }

    defer fclose(in);

    char *buffer = malloc(4096);

    if (buffer == nullptr) {
        return -1;          // runs fclose(in)
    }

    defer free(buffer);

    return fread(buffer, 1, 4096, in) > 0 ? buffer[0] : -1;    // runs free(buffer), then fclose(in)
}
```

- **Placement.** A `defer` is an item of a block, `{ ... }`. It cannot follow a label or an attribute, or be the body of `if`, `else`, a loop or a `case`. The deferred statement is any statement but a declaration, a block included, and may hold `defer`s of its own, which run when its own blocks end.
- **When it runs.** Reaching `defer` runs nothing. The deferred statement runs when control leaves the defer's scope, from the `defer` to the end of its block: by reaching the `}`, by a `return`, by a `break` or `continue` that leaves the block, or by a `goto` to a label outside the scope, also one earlier in the same block. Inner blocks run theirs first, and each block runs its deferred statements latest first. In a loop body a `defer` runs on each iteration that reaches it; a `break` out of a `switch` runs those of the blocks inside the switch.
- **Returned values.** `return e;` evaluates `e` and converts it to the return type before the deferred statements run, so `defer free(p); return p->len;` reads `p->len` first. So do `return a, b;` and `return g();` (6.2). In a function with a named variadic parameter, deferred statements run before `va_end` (7.6).
- **What skips them.** A call that does not return, such as `exit`, `abort`, `longjmp` or a `[[noreturn]]` function, leaves without running deferred statements, as does a signal.
- **Jumps.** A `goto`, `case` or `default` may not jump into a defer's scope from outside it: forward past a `defer` in the same block, or into a block past its `defer`. Jumping out of the scope, also backward to before the `defer`, is allowed and runs it.
- **Inside a deferred statement.** No `return`, and no `break` or `continue` that leaves it. No labels, and so no `goto`; no `case` or `default` of a switch outside it; no `static` or `thread_local` declaration. The TS allows labels and `goto` inside a deferred block, and does not mention statics; Cove forbids them because each exit runs a copy (lowering, below).
- **Names.** While a `defer` is pending, from the `defer` to the end of its block and in the blocks inside it, declaring a name the deferred statement uses is an error: a variable, typedef, function, tag or enumerator. Names declared inside the deferred statement do not count, and declarations inside a later deferred statement are not checked against an earlier one. A C name used as `m::name` counts as `name`.
- **Elsewhere.** Must-use (6.1) applies inside a deferred statement, and `[[inline]]` may mark it (`defer [[inline]] buf.release();`, 7.5).
- **Lowering.** The deferred statement is printed as written before the `}` of its block, unless the block's last statement is a jump, and in braces before each jump that leaves its scope, so it runs where the TS runs it. In a function `f` of module `num` returning `int` with `defer free(p);` pending, and, for `break`, `defer f(); defer g();` in a loop body:

    ```text
    { defer free(p); use(p); }      { use(p); free(p); }
    return n + 1;                   { int cove_r__ = n + 1; free(p); return cove_r__; }
    break;                          { g(); f(); break; }
    ```

    In a function `f` returning `(int, Error)`, `return n, err;` becomes `{ int cove_v0__ = n; struct num__Error cove_v1__ = err; free(p); return (struct num__f__ret){ cove_v0__, cove_v1__ }; }` and `return parse(s);` becomes `{ auto cove_r__ = num__parse(s); free(p); return (struct num__f__ret){ cove_r__._0, cove_r__._1 }; }`.

    Every path to one of those places has passed the `defer`, because no jump may enter its scope past it, so the copies need no flag at run time. `return e;` initializes a temporary of the declared return type, and initialization converts as if by assignment (C23 6.7.10), which is the conversion `return` makes (C23 6.8.6.4), so the value is computed and converted before the copies; `return` of the temporary then converts nothing. A copy names what the deferred statement names: every copy lies inside the defer's block after the `defer`, where C's scopes (C23 6.2.1) give each name the declaration it had at the `defer` unless a declaration after the `defer` hides it, which the Names rule forbids. A label in a copy would repeat in the function (C23 6.8.1), and a `static` in a copy would be a second object, so both are forbidden. Each copy that declares temporaries of 7.4 is braced, so two copies in one block never declare one name twice. Each copy carries the deferred statement's own `#line`s, so a debugger shows the `defer` line at each exit and a breakpoint there stops at every copy.

### 7.13 Exact parameters

A parameter declared `[[exact]] T v` takes no implicit conversion: its argument must already have type `T`, or be a constant that `T` holds exactly. An argument that would convert, as C converts an argument by assignment (C23 6.5.2.2), is an error at that argument. Of Cove's conversions to a language item, only a string literal's to `Str` (7.7) applies, which `equal_text` relies on; an array or a slice converts to no slice (7.14), so it must have the slice parameter's own type. Cove consumes the attribute, and the generated C is the same as without it. `std::test`'s `equal`, `equal_text` and `equal_c_text` mark both their parameters (7.8).

```cove
bool same([[exact]] long a, [[exact]] long b);
```

Parentheses around an argument are looked through, and each branch of a `?:` is judged on its own, since the result is one of the branches' values, once the `?:` has converted it to its own type (C23 6.5.15). That conversion must keep the branch's value: a constant branch must be one the `?:`'s type holds, and another branch of a type whose every value it holds, so `f ? 1u : -1` is an error, as its `-1` becomes 4294967295. An enum branch counts as its underlying type there (7.4). Each expression left, a leaf, passes when one of these holds:

1. **A constant of the parameter's own kind:** a character constant that holds one character or one escape sequence, such as `'a'` or `'\xC3'`, for a `char` parameter; `nullptr` for a pointer; an enumerator of the parameter's enum, a Cove one or a header's.
2. **A constant the parameter's type holds exactly,** for a parameter of an arithmetic built-in type (an integer type, `bool`, `char`, `_BitInt(N)` or a real floating type, not an enum): an integer constant whose value Cove knows (below), or a floating literal, under unary `+` and `-`, for a floating parameter. "Exactly" means on every 64-bit target: `char` holds only 0 to 127, as its sign differs by target, and `long double` holds what `double` holds. A `float` literal fits every real floating type, and a `double` one fits `double`, `long double`, and `float` when its value is a `float`'s; a `long double` literal is judged by its type, so it converts to `double`.
3. **The same type:** the leaf's type after lvalue conversion, without top-level qualifiers and with an array or function decayed to a pointer, is the parameter's without top-level qualifiers. Typedefs are seen through, so `size_t` is `unsigned long`; an enum is a type of its own, not its underlying type. Qualifiers below the top level and a function pointer's parameter types are not compared, as the C compiler checks them.
4. **An object pointer for a `void *`:** the leaf points to an object type and the parameter to `void`, a conversion that keeps the address (C23 6.3.2.3).

Anything else converts and is an error. A leaf or parameter that is a type parameter gets 8.4's error instead. A leaf whose type Cove cannot tell (2.4), such as a function-like macro call it cannot type, a decimal literal above `LONG_MAX` or a `_BitInt` literal beyond 64 bits, and a parameter whose type it cannot tell, get an error that says Cove cannot tell and why, which a cast of the argument answers: `take_int(HALF(i))`, with `#define HALF(x) ((_Float16)(x))`, cannot tell `since Cove does not know the argument's type (the C type '_Float16' is one Cove does not model)`. So does a constant for rule 2 when its type is one Cove cannot tell, an enum's (7.4) among them, or when it is a macro whose expansion references a constant of such an enum, as its value need not be one its type holds. One whose type an earlier error left unknown gets none.

**Constants.** Cove knows the value of an integer constant expression (C23 6.6) made of:

- integer literals, with the type of C23 6.4.4.1: the first of their suffix's list that holds the value, so `4294967296` is a `long` and `0xFFFFFFFF` an `unsigned int`, and a `_BitInt` literal within 64 bits the least width that holds it, at least 2 for `wb` and 1 for `uwb`: `5wb` is a `_BitInt(4)`, `5uwb` an `unsigned _BitInt(3)`;
- `true` and `false`, and character constants of one byte from 0 to 127 without a prefix;
- character constants with a prefix and one character, an escape sequence or one UTF-8 sequence, whose code point their type holds, the type the C compiler gives them, as libclang answers for the target: `char16_t` for `u`, `char32_t` for `U` and `wchar_t` for `L`; `L'ab'`, of several characters, has a value C leaves to the implementation, and `u'ab'` none;
- enumerators of Cove's enums: an enumerator with `= e` takes `e`'s value, which may name an enumerator before it, the first without takes 0 and each later one the previous plus 1. Their type is the C compiler's (7.4), which is that of C23 6.7.2.2, the enum's when it has a fixed underlying type, else `int` when every value fits `int`, else the enum's, but where clang before 20 types a constant that fits `int` as `int`; Cove cannot tell it while a value is one it does not evaluate;
- `constexpr` objects of integer type, at file or block scope, with their initializer's value;
- C names with a value: a header's object-like macros and enumeration constants, as libclang evaluates them, the constants with the C compiler's type, as Cove's (7.4);
- `+`, `-`, `~` and `!`, the binary arithmetic, bitwise, shift, comparison and logical operators, and casts to integer types, over those, as C computes them: unsigned results wrap, operands convert to their common type first, and `0 && e` and `1 || e` are 0 and 1 whatever `e`'s value, as C evaluates no `e`. `!`, `&&` and `||` depend only on whether a value is 0, so they have a value even where arithmetic on the same constant has none (below): `(_BitInt(200))1 || 0` is 1, though arithmetic on a `_BitInt(200)` has no value Cove gives. A cast of an operand whose value Cove does not evaluate gives a result judged by the cast's type, so `(size_t)N` answers the cannot-tell error below; a cast of a constant without a value in C keeps that error.

Any other expression, such as `sizeof`, a variable, a call, a `?:` inside arithmetic or a macro defined only on the command line, is no constant Cove evaluates, and is judged by its type. A constant without a value Cove can give is an error that says why: C leaves its value undefined (signed overflow, division by zero, a shift by a negative count or by the width or more, a left shift of a negative value); C leaves it to the implementation (a conversion to a signed type that does not hold the value, a right shift of a negative value); or Cove cannot tell, as it does not evaluate what the value depends on (an enumerator `= sizeof(int)`, the enumerators after it, arithmetic on an enum whose underlying type Cove cannot tell (7.4), a 128-bit value from 2 to the 127 up, arithmetic on a `_BitInt(N)` wider than 128 bits), which a cast answers.

**Which calls are checked.** `[[exact]]` is read from the called function's first declaration and its definition. Every call Cove resolves to a function checks it: a direct call, a call of a generic function's copy with the parameter types after substitution, a method call, `T::f(…)`, `Tr::m(p, …)`, and a call through a bound (8.7), which reads the trait's declaration. A trait function and each impl of it mark the same parameters (3.3). A call through a function pointer is not checked, `(*f)(…)` and `(&f)(…)` included, since a pointer's type carries no attribute, as C's `[[nodiscard]]` is not part of a type. The rule applies in every build and module; a generic body is checked once with its type parameters opaque (8.4), so its copies need no check of their own.

**Where it may be written.** `[[exact]]` goes only before a parameter's type and its other specifiers, as in `[[exact]] int v` or `[[exact]] const char *s`, of a function declared at file scope, in an impl or in a trait. Anywhere else it is an error: after a parameter's name or a specifier, as in `int [[exact]] v`, on a declaration, and on a parameter of a function pointer, a typedef of a function type, a type name or a block-scope function declaration, whose calls the rule cannot see.

| Call, with `static bool same<T: ops::Eq>([[exact]] T got, [[exact]] T expected)` | Result |
| --- | --- |
| `same<int>(i, 5)`, `same<size_t>(n, 5)` | passes: the same type, and 5 fits |
| `same<int>(n, 5)` for a `size_t n` | error: `unsigned long` converts to `int` |
| `same<long>(l, i)` for an `int i` | error: `int` converts to `long`, whether or not the value is kept |
| `same<uint8_t>(b, b + 1)` | error: `b + 1` is an `int` and no constant |
| `same<uint8_t>(b, UINT8_MAX)` / `same<uint8_t>(b, UINT8_MAX + 1)` | passes / error: the macro's value is 255, and 256 does not fit |
| `same<int>(i, HUGE)` / `same<long>(l, HUGE)` with `enum Big { HUGE = 3000000000 }` | error / passes: 3000000000 fits `long`, not `int` |
| `same<unsigned>(u, -1)` | error: `unsigned` does not hold -1 |
| `same<int>(i, INT_MAX + 1)` | error: signed overflow has no value in C |
| `same<long>(l, f ? 1u : -1)` | error: the `?:` converts `-1` to `unsigned int` |
| `same<bool>(f, i != 0)` | error: a comparison is an `int`; write `check(i != 0)` |
| `same<float>(x, 0.1)` | error: 0.1 is not exact in a `float`; write `0.1f` |
| `same<const void *>(p, s)` for an `int *p` and a `char *s` | passes: object pointers keep their address |

### 7.14 Arrays as slices

The compiler knows `std::slice::Slice` ([docs/std/slice.md](std/slice.md)). An array, or a `Slice<T>`, converts to a slice where its value is converted to a slice as if by assignment, in the places 7.7 lists for a literal and `Str`, and a `Slice<T>` also as a destructured value (6.3). A struct named `Slice` in any other module is an ordinary struct.

```cove
// slices.cove
import std::io;
import std::slice { Slice };

static const int primes[] = { 2, 3, 5, 7 };

long total(Slice<const int> s) {
    long sum = 0;

    for (size_t i = 0; i < s.len; i++) {
        sum += s[i];
    }

    return sum;
}

void double_all(Slice<int> s) {
    for (size_t i = 0; i < s.len; i++) {
        s[i] *= 2;
    }
}

int main() {
    int counts[] = { 1, 2, 3 };
    Slice<int> all = counts;

    double_all(counts);
    io::printf("%ld %ld\n", total(primes), total(all));
    io::printf("%ld\n", total(counts[1:]));

    return 0;
}
```

It prints `17 12`, then `10`: after `double_all`, `counts` holds 2, 4 and 6, and `counts[1:]` is its last two elements.

- An array converts when it is an lvalue of known length: a variable at any scope, a member, an element of an array of arrays such as `grid[1]`, or a compound literal. The slice views the array, and its length is the array's element count. The slice's element type must be the array's, or that type with qualifiers added, as C converts `T *` to a pointer to `T` with any qualifiers added and to no other (C23 6.5.16.1); `_Atomic` is no qualifier that can be added or dropped, as an atomic type is no qualified version of its type and may differ in size and alignment (C23 6.2.5), so `Slice<_Atomic T>` and `Slice<T>` convert to neither: `const int ca[4]` converts to a `Slice<const int>` or a `Slice<const volatile int>`, never to a `Slice<int>`, and `long l[4]` to no `Slice<int>`.
- A `Slice<T>` converts to a slice of `T` with qualifiers added, such as a `Slice<const T>` or a `Slice<volatile T>`, with the same `data` and `len`; never to one that drops a qualifier, so a `Slice<const T>` never converts to a `Slice<T>`.
- Nothing else converts, and each refusal is the conversion error of 7.1 with a note that says why: a string literal, which converts to `Str` only (7.7); an array that is not an lvalue, such as `make().items`, which ends with its full expression; an array of no length, `extern int u[];`; a pointer, a parameter declared as an array among them, which C makes a pointer, with a note showing the slice written with its length, `(Slice<const int>){ p, n }`; and an array or slice of another element type.
- `return a;` of a slice converted from an array of automatic storage duration, a parameter, a block-scope variable neither `static`, `extern` nor `thread_local`, a compound literal in a function, or a member or element of one, `*&a` of one among them, is an error, `the slice would outlive the array it views, which ends when the function returns`, also as a value of `return a, b;` (6.2) and in either branch of a returned `?:`.
- A `?:` with a slice in one branch waits for its target, as a literal beside a `Str` does (7.7). Where its value is converted to a slice, each branch converts to that slice or gets its own error and note, at the branch and with the type it was written with: `take(c ? a : ca)`, with `int a[4]`, `const int ca[4]` and `void take(Slice<int>)`, is an error at `ca`. The same holds for every `?:` with a slice target, a brace list item's included, and so for two arrays or an array beside a pointer, which elsewhere keep C's meaning, a pointer. Where it gets no slice target, a slice beside an array or a slice gives the `?:` one slice type, as C23 6.5.15 gives two pointer branches one type: a slice of the first slice's element, with the other branch's qualifiers but `_Atomic` added when its element has the same type, so `c ? ca : s`, with `Slice<int> s`, is a `Slice<const int>`, and each branch converts to it or gets its error and note, as `xs` does in `c ? at : xs`, with `Slice<_Atomic int> at` and `int xs[2]`; beside anything else, the error is C23 6.5.15's, of the `?:`. A target of another type than `void` ends the wait: the `?:` with one slice type gets the one error of converting that slice, as `Str x = c ? s : "lit";` does, at the `?:`, and one without gets C23 6.5.15's.

**Indexing.** `s[i]`, where `s` has the type `Slice<T>` with any qualifiers, is `*s.at(i)`: an lvalue of type `T`, so `s[i] = x`, `s[i]++` and `&s[i]` work as they do on an array, and `sizeof s[i]` evaluates nothing. The index must have an integer type, and a constant index must not be negative: `s[1.5]` and `s[-1]` are errors at compile time, where C would convert either silently to the `size_t` that `at` takes. std::slice's impls must be in scope, as for any method call (3.5); where they are not, the error names what was written, `'[]' on 'struct Slice<int>' needs 'import std::slice;'`. `[]` does not auto-deref (4.1), so `ps[i]`, with `ps` a `Slice<int> *`, keeps C's meaning, element `i` of an array of slices, and `i[s]` is not a slice's element. The index is checked in every build, whatever the profile's `asserts` says ([docs/build.md](build.md)): an index at or past `len` prints `<file>:<line>: index <i> is past the end of a slice of length <n>` to `stderr`, naming the Cove line of `s[i]` or `s.at(i)`, and aborts as `abort()` does, without flushing `stdout`. `s.data[i]` is not checked.

**Sub-slices.** `x[a:b]`, where `x` is an array of known length that is an lvalue or a value whose type is `Slice<T>` with any qualifiers, is `x.slice(a, b)` on `x` converted to a slice of its element type first: the elements from `a` up to `b`, the end excluded. `x[a:]` is `x.slice_from(a)`, and a missing start is 0: `x[:b]` is `x[0:b]` and `x[:]` is `x[0:]`. `x` is evaluated once. A sub-slice is a new slice, not an lvalue, so `x[a:b] = s`, `&x[a:b]` and a write to its `len` or `data` are errors: Cove's `'=' needs an lvalue, but '[a:b]' makes a new slice` for the constant form below, the C compiler's for a call. An array that does not convert gets the error and note of a conversion above, and an array whose element type cannot be a type argument (8.3), such as `int grid[2][3]` or an array of a struct declared at block scope, has no sub-slice: `'[a:b]' would make a slice of 'int[3]', which cannot be a type argument`. Each bound must have an integer type, and a constant bound must not be negative, as an index (`a slice's bound cannot be negative`). std::slice's impls must be in scope (3.5), for every form; where they are not, the error names what was written, `'[a:b]' needs 'import std::slice;'`. `[a:b]` does not auto-deref, `Str` and pointers have none (the error is `'[a:b]' takes an array or a slice, not 'int *'`), and it is not a member designator (2.4).

- The bounds are checked in every build, as an index is: `a > b` or `b > len` prints `<file>:<line>: range <a>:<b> is not within a slice of length <n>` to `stderr`, naming the Cove line of `x[a:b]` or of the call of `slice` or `slice_from`, and aborts.
- On an array of known length, bounds that are integer constant expressions Cove knows (7.13), a missing end counting as the length, must satisfy `a <= b <= length`, or the error is `'[2:9]' is not within the 4 elements of 'int[4]'`. Such a sub-slice is the slice `{ x + a, b - a }`, with no call and no check when the program runs; of an array with static storage duration it is a constant expression (C23 6.6), so a static initializer may hold it.
- `return` of a sub-slice of an array of automatic storage duration is the error above, at the `[` for constant bounds and at the array otherwise. A pointer into such an array that a std::slice method gives, as `return buf[0:2].at(0);` does, is the same error, named for the pointer: `the pointer would outlive the array it points into, which ends when the function returns`.

When the array itself, not in parentheses, is the whole initializer of an object declared with its type or of a brace list item, outside a macro's argument (7.4), it lowers to a brace list of the slice's two fields; everywhere else, to a compound literal of the slice's struct type holding that list. A slice converted to a slice with qualifiers added is read through a union of the two slice types, a destructured one too. Each call of `at`, `slice` or `slice_from`, from `s[i]`, `x[a:b]` or written, calls std::slice's `_at`, `_slice` or `_slice_from` with the call's file and line. A sub-slice of an array with constant bounds lowers to the brace list `{ (x) + (a), (b) - (a) }` in the same places, its bounds as written, a missing start as 0 and a missing end as the array's length. In module `m`, with `static int primes[4]`, `static constexpr int FROM = 2`, `long total(Slice<const int> s)`, `Slice<int> w`, `int counts[4]`, `size_t k` and `(Slice<int>, int) f()`, on line 12 of `main.cove`, the destructuring's temporary written `t`:

| Cove | Generated C |
| --- | --- |
| `Slice<int> s = primes;` | `struct std__slice__Slice__int s = { m__primes, sizeof (m__primes) / sizeof (m__primes)[0] };` |
| `total(primes)` | `m__total((struct std__slice__Slice__const_int){ m__primes, sizeof (m__primes) / sizeof (m__primes)[0] })` |
| `total(w)` | `m__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ w }).to)` |
| `Slice<const int> r, int n = f();` | `auto t = m__f(); struct std__slice__Slice__const_int r = ((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ t._0 }).to; int n = t._1;` |
| `t += s[i];` | `t += std__slice__Slice___at__const_int(&s, i, "main.cove", 12)[0];` |
| `int *p = w.at(2);` | `int *p = std__slice__Slice___at__int(&w, 2, "main.cove", 12);` |
| `static Slice<int> part = primes[1:3];` | `static struct std__slice__Slice__int m__part = { (m__primes) + (1), (3) - (1) };` |
| `total(counts[FROM:])` | `m__total((struct std__slice__Slice__const_int){ (counts) + (m__FROM), (4) - (m__FROM) })` |
| `Slice<int> mid = counts[1:k];` | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, sizeof (counts) / sizeof (counts)[0] }, 1, k, "main.cove", 12);` |
| `Slice<int> whole = counts[:];` | `struct std__slice__Slice__int whole = { (counts) + (0), (4) - (0) };` |
| `w[1:]` | `std__slice__Slice___slice_from__int(&w, 1, "main.cove", 12)` |

Why the lowering is C23-equivalent: the array converts to a pointer to its first element, which initializes `data` (C23 6.3.2.1, 6.7.10). `sizeof (a) / sizeof (a)[0]` is the array's element count, and `sizeof` does not evaluate its operand (C23 6.5.3.4), so the array is evaluated once, by `data`, and the list is a constant initializer at file scope, as a brace list of an address constant and an integer constant expression is (C23 6.6); a compound literal is not, which is why a whole initializer gets the braces alone. Pointers to `T` and to `T` with non-atomic qualifiers added, such as `const T`, have the same representation and alignment (C23 6.2.5), so reading the union's other member gives the same pointer and length (C23 6.5.2.3), and the slice is evaluated once. `_at(i, file, line)` returns `&data[i]` after its check, so `_at(...)[0]` is `data[i]` (C23 6.5.2.1). `(x) + (a)` points at element `a` of the array, which converts to a pointer to its first element (C23 6.5.6), and `(b) - (a)` is an integer constant expression the C compiler evaluates.

## 8. Generics

A generic function or struct takes type parameters, and each use names its type arguments. Each list of type arguments gets its own copy in the generated C (8.5), so a generic costs what the same code written by hand for each type costs, and nothing at run time.

```cove
T max<T>(T a, T b, bool (*less)(T, T)) { return less(a, b) ? b : a; }
struct Stack<T> { T items[4]; size_t count; }

Stack<int> s = {};
int m = max<int>(3, 5, less_int);
```

Type parameters may have trait bounds (8.7), and operator traits give a bounded `T` and structs C's operators (8.8). Impls on built-in and pointer types are in 3.8. Not part of Cove yet: type inference of type arguments, integer parameters (`Array<T, 16>`), specialisation and default type arguments. Every use writes its type arguments, so each can be added later without changing the meaning of existing code.

### 8.1 Generic functions

`<T, U>` after a function's name declares its type parameters, which are type names in its return type, parameters and body.

- A generic function is defined at file scope or in an impl (8.6), with its body; a declaration without a body, a block-scope declaration and a typedef are errors. It may be `static`. A function declared in a trait may have type parameters without a body (8.7).
- It may have a return type list (6.2), as may a function of a generic impl. It cannot have a named variadic parameter (7.6) yet, nor can a function of a generic impl.
- Its body is copied into every module that uses it (8.5), so it follows the rules of a copied body (7.5): no `static` local that is not `const`, and, unless the function is `static`, no use of a `static` function or variable of its module but a file-scope `constexpr` object its types header defines.
- A function name is either generic or not: another declaration of a generic function's name is an error.
- **`inline` on a parameter** whose type is a pointer to a function gives each function a call passes there a copy of the generic of its own (8.5), so the C compiler sees one function in each copy and can inline it, as C++ does for a lambda: `void sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *))`. It is a hint, as on a function (7.5), and goes among the parameter's specifiers, of a generic function defined at file scope or in an impl, with type parameters of its own or of its impl. Anywhere else it is an error, as is `[[inline]]` before a parameter:

    | Source | Result |
    | --- | --- |
    | `void sort_with<T>(T *d, size_t n, inline int (*compare)(const T *, const T *))` | accepted |
    | `int apply<T>(T x, inline int f)` | error: not a pointer to a function |
    | `int apply(int x, inline int (*f)(int))` | error: `apply` is not generic, so it has no copies |
    | `void each<T>(T *d, size_t n, int (*f)(inline int (*g)(int)))` | error: a parameter of a function pointer |
    | `int apply<T>(T x, [[inline]] int (*f)(T))` | error: write `inline` |

    A trait's function and a trait impl's function take none either, nor does a typedef or a block-scope declaration.

### 8.2 Generic structs

`<T, U>` after a struct's tag declares its type parameters, which are type names in its body: `struct Pair<A, B> { A first; B second; }`.

- A generic struct is defined at file scope, with its body. A union or enum cannot have type parameters.
- Its type parameters may have bounds, `struct Sorted<T: ops::Ord>`, checked at each instance (8.7).
- Its body cannot define a struct, union or enum, except an anonymous member (`union { T a; int b; };`): declare the type at file scope instead.
- Impls on a generic struct, for every instance or for one, are described in 8.6.
- An instance is a struct like any other: its members are the generic's with the arguments put in, and `compose`, member promotion (5.2) and designated initializers (5.5) work on it.

### 8.3 Type arguments

A generic is always named with its type arguments, as many as it has parameters: `max<int>`, `Stack<Vec2>`, `geo::Pair<int, Stack<int>>`. A non-generic name with type arguments is an error.

- After a type name, `<` always starts type arguments, since `<` cannot follow a type name in C. After a name in an expression, it starts them only when the name denotes a generic function and no local declaration hides it: with `int max = 1;` in scope, `max < n` compares.
- A `>>` that ends two lists of type arguments closes both: `Stack<Stack<int>>`. Elsewhere `>>` is a shift.
- Typedefs are transparent: `Stack<size_t>` and `Stack<unsigned long>` are one type where `size_t` is `unsigned long`, and so are `Stack<Index>` and `Stack<int>` with `typedef int Index;`. Qualifiers count: `Stack<const int>` and `Stack<int>` are different types.
- A type argument may be any type that any module can spell and a copy can hold by value:

    | Type argument | Result |
    | --- | --- |
    | `int`, `const char *`, `size_t`, `FILE *`, `Vec2`, `geo::Vec2`, `Stack<int>`, `int (*)(int)`, a vector type such as `float<4>`, `Vec4` or `__m128` (7.11), a type parameter of the enclosing generic | accepted |
    | `void`, a function type | an error; a pointer to one is accepted |
    | an array type, or a type containing one | an error |
    | an incomplete struct, such as a declared but never defined `struct Fwd` or an opaque C struct | an error; a pointer to one is accepted |
    | a struct declared at block scope or without a tag (`typedef struct { … } P;`), even behind a pointer | an error |
    | `typeof(nullptr)`, or a C type the frontend cannot see | an error |

### 8.4 Checking generic bodies

A generic body is checked once, with each type parameter standing for every type at once, not once per copy. With no bounds, a body may do with a value of type `T` only what works for every type: copy it, assign it with `=`, take its address, take its size and alignment, pass it and return it. An operand whose own type is `T` is checked; a pointer to `T` has every operation of a pointer, except as the operand of `_Generic`: a selection on a type that holds a `T`, or with one among its association types, is an error.

With `T a, b` and `T *p`:

| Allowed | Error |
| --- | --- |
| `T c = a;` `c = b;` `T *q = &a;` | `a + b`, `a < b`, `a == b`, `a && b`, `!a`, `-a`, `~a`, `*a`, `a++`, `++a`, `a += b` |
| `sizeof(T)`, `sizeof a`, `alignof(T)` | `a[0]`, `a()`, `(int)a`, `a.x`, `p->x`, `p.x` |
| `f(a)` for a parameter of type `T`, `return a;` | `if (a)`, `while (a)`, `a ? x : y`, `switch (a)`, `_Generic(a, …)`, `_Generic(p, …)`, `_Generic(0, T: …)` |
| `(void)a;` `(T){0}` `*p` `p[1]` `p + 1` `p == q` `c ? a : b` | `T z = 0;`, `int n = a;`, `return 0;` in a function returning `T`, `c ? a : 0` |
| `max<T>(a, b, less)`, `Stack<T> s;`, `push<T>(&s, a)` | |

A type parameter converts only to and from itself: initializing, assigning, passing, returning or choosing between a `T` and a value of another type is an error, also for a value of `return a, b;` and an element or target of a destructuring (6.2, 6.3): with `(T, int) pair<T>(T x)`, `T e, int n = pair<T>(x);` is allowed and `int a, int n = pair<T>(x);` is an error. Conversions through pointers and in brace lists are left to the C compiler. A structure or union converts only to a compatible one in a body too, with its type arguments as written (7.1): with `Box<T> b`, `Box<int> c = b;` is an error, as the two are compatible only in the copy for `int`.

**What a body needs of its arguments.** A type argument keeps its qualifiers (8.3), so in a copy `T` is its argument as given, `const int` included. Checking a body once also records what its copies need of each argument where C rejects a qualified one:

| The body, with `T a, b; T *p;` | Need of `T`'s argument |
| --- | --- |
| `a = b`, `*p = b`, `p[i] = b`, `s = t` with `Box<T> s, t`: an assignment to a value holding a `T` by value, not under `const` | modifiable: not `const`, nor a struct or union with a `const` member at any depth |
| `free(p)`, `memcpy(p, q, n)`, `void *v = p;`, `return p;` in a function returning `void *`: a `T *` converted to a pointer to another type | no qualifier that type's pointee lacks, `_Atomic` apart, which C converts to `void *` and reports as incompatible pointer types for any other pointee: `void *` takes none, `const void *` takes `const` |
| `a.show()` with `show` not const on a receiver that is an lvalue, `a.swap_with(&b)` with a `Self *other` parameter (8.7) | no qualifier: the impl's `Self` is the type without qualifiers |

Reading, initializing (`T c = a;`), taking the address, passing and returning need nothing, and an explicit cast converts with C's meaning and needs nothing. Each use of a generic whose type arguments hold no type parameter, wherever it is written, is checked against the copies it makes, as 8.5 prints them: through the function that hides a generic impl's function (8.6) and the impls that bound calls and operators call (8.7, 8.8). A need its argument breaks is an error at the use, with a note for each use on the way and one at the line with the need. With `ro`, a `Slice<const int>` of a `Slice<T>` whose `sort` calls `sort::sort<T>`, `ro.sort()` reports, `<std>` standing for the library's directory and `…` for a line and column in it:

```text
main.cove:10:8: error: 'Slice<const int>::sort' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)
main.cove:5:44: note: through 'std::sort::sort<const int>', used here
<std>/std/sort.cove:…: note: through 'std::sort::sort_with<const int>', used here
<std>/std/sort.cove:…: note: through 'std::sort::_swap<const int>', used here
<std>/std/sort.cove:…: note: 'std::sort::_swap<const int>' assigns here
```

With `T first<T>(const T *p) { return *p; }`, `void peek<T>(T *p) { const void *q = p; (void)q; }`, `void copy_box<T>(Box<T> *a, const Box<T> *b) { *a = *b; }` and `struct C { const int k; }`:

| Use | Result |
| --- | --- |
| `first<const int>(&n)` | allowed: reading needs nothing |
| `peek<const int>(&n)` | allowed: `const void *` keeps `const` |
| `copy_box<C>(&d, &e)` | an error: `struct C` has a `const` member |

A bound adds what its trait declares: its methods (8.7) and, for an operator trait, its operators (8.8).

### 8.5 Lowering

- **A generic function** becomes a `[[maybe_unused]] static` copy for each list of type arguments, in the `.c` file of each module that uses it: its prototype after the module's declarations and before its code, or, when one of the declarations calls it (7.4), before that declaration, its definition after the code. Its prototype and its definition each get, for the names the body spells, those their macros' expansions use and those a `##` forms from a call the body spells, the macros its generic's module has in its `.c`, each undefined and defined again around them where the module has another, and the file's own restored after (2.4): so the macros of the module's headers do not reach a copy of another module's generic, which means what its generic's module checked. Where a `##` takes its operands from another macro's expansion, as `CAT` in `#define BASE_OF CAT(BA, SE)`, Cove cannot tell the names it forms, and each call that copies the function warns: `Cove cannot tell which names 'CAT' forms with '##' in the expansion of 'BASE_OF', so a macro of this module's C file spelled so may reach the copy of 'lib::pick<int>'`; so does a header declaration or type that spells such a macro. Each module has its own copies, so the C compiler can inline them without link-time optimization, and adding a use compiles only that module again. A generic function or method written `inline` has `static inline` copies, a hint to the C compiler as in 7.5. The address of a copy, `&max<int>`, can therefore differ between modules, and names the shared copy, not one a call makes for the function it passes to an `inline` parameter (**Inline parameters** below). A module that declares only generics has no `.c` file of its own. A copy that calls a function of its generic's module includes that module's header, even in a module that does not import it. A call that `[[inline]]` forces calls a copy of its own, `[[gnu::always_inline, maybe_unused]] static inline`, named after the copy with `__always_inline__` appended: `box__max__int__always_inline__` (7.5). It is printed, guarded and, for several results, given its struct as any copy is, under that name.
- **Inline parameters:** a call whose argument for an `inline` parameter (8.1) names a function calls a copy of its own for that function. An argument names a function when, without parentheses and one unary `&`, it is the name of a Cove function, of a copy of a generic function (`less<T>`) or of a C function, or, in a copy, an `inline` parameter whose argument named one. The copy's C name is the usual one followed, for each `inline` parameter in order, by `__fn__` and the C name of the function, or by `__fn__` alone where the argument names none, then by `__always_inline__` for a forced call. The copy's body is the generic's: it still calls through the parameter, and as every call of the copy passes the same function, the C compiler replaces the parameter with it and can inline it. Any other argument, such as a variable, calls the shared copy, which keeps its usual name and is still correct, only not specialised for one function. A mock of the generic (7.9) replaces every copy for its type arguments. In module `main`, with `sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *))` in `std::sort`:

    | Call | Copy called |
    | --- | --- |
    | `sort::sort_with<int>(a, n, by_age)` | `std__sort__sort_with__int__fn__main__by_age` |
    | `sort::sort_with<int>(a, n, &by_name)` | `std__sort__sort_with__int__fn__main__by_name` |
    | `sort::sort_with<int>(a, n, pick)`, `pick` a variable | `std__sort__sort_with__int` |
    | `_quicksort<T>(data, n, nullptr, limit, compare)` in the copy for `by_age` | `std__sort___quicksort__int__fn__main__by_age` |
    | `sort_with<T>(data, n, less<T>)` in the copy of `sort<int>` | `std__sort__sort_with__int__fn__std__sort__less__int` |

- **Several results:** a copy of a function with a return type list (6.2) returns a struct of its own, named after the copy: in module `box`, the copy of `(T, bool) first<T>(…)` for `int` returns `struct box__first__int__ret { int _0; bool _1; }`, and `pop` of `impl<T> Vec<T>` on a `Vec<int>` returns `struct box__Vec__pop__int__ret`. The struct is defined just before the copy's prototype, and both are skipped where `<copy name>__copy__` is already defined (see **Copies in headers**), so a translation unit defines the struct once.
- **A generic struct** becomes one struct per list of type arguments, defined in each generated file whose text spells it, a types header, a module header or a `.c` file, with the instances its definition spells, after those it uses by value, and forward-declared there. Each definition is guarded by `#ifndef <instance name>__instance__`, so a translation unit defines it once, and two definitions in two translation units are one C type (C23 6.2.7). So a new instance compiles again only the modules whose files spell it.
- **Names:** the C name of a copy or an instance is the generic's (3.6), its `[[export]]` name if it has one, `__`, and each argument's mangled form, joined by `__`. A builtin is its spelling with spaces as `_`; a vector its lane type's form, `_x` and its lane count, `float_x4`, `float_x3` (7.11); a Cove struct, union or enum its C name; an instance its C name, and `_end` inside another form, so a `_ptr` after it applies to the instance: `Box<P> *` is `…Box__P_end_ptr` and `Box<P *>` is `…Box__P_ptr`; a C tag its tag name, or its typedef name if it has no tag; a pointer its pointee's form, `_ptr`, and `_const`, `_volatile`, `_restrict` or `_atomic` for its own qualifiers; any other qualified type its form after `const_`, `volatile_`, `restrict_` or `atomic_`; a function type `fn_`, its parameters' forms joined by `_and_` (`void` for none, then `_va` if variadic), `_to_`, its result's form and `_end`, which keeps `int (*)(long, long)` apart from `int (*)(long long)` and `int *(*)(int)` from `int (**)(int)`. As in C, the own qualifiers of a function's result and parameters are not part of its type, also where a type argument puts them there, so `void (*)(const int)` is `void (*)(int)` and `const int (*)(void)` is `int (*)(void)`. In module `box`, with `Vec2` from module `main`:

    | Use | C name |
    | --- | --- |
    | `max<int>` | `box__max__int` |
    | `max<Vec4>` | `box__max__float_x4` |
    | `max<size_t>` (LP64) | `box__max__unsigned_long` |
    | `max<const char *>` | `box__max__const_char_ptr` |
    | `max<char *const>` | `box__max__char_ptr_const` |
    | `Stack<Vec2>` | `struct box__Stack__main__Vec2` |
    | `Pair<int, Pair<int, double>>` | `struct box__Pair__int__box__Pair__int__double_end` |
    | `max<Stack<int> *>`, `max<Stack<int *>>` | `box__max__box__Stack__int_end_ptr`, `box__max__box__Stack__int_ptr_end` |
    | `Stack<FILE *>` (glibc) | `struct box__Stack___IO_FILE_ptr` |
    | `Stack<int (*)(int)>` | `struct box__Stack__fn_int_to_int_end_ptr` |

    Two names that clash, which only a type or module named like part of a mangled form can cause (a C tag `int_ptr`, a struct `and_x` or `P_end`), are reported by the C compiler for instances and copies, and by Cove for two impl heads whose types share a form (3.8), such as `impl Box<P> *` beside `impl Box<P_end *>`, whose functions would share C names.

- **Spelling:** in a copy or an instance, `T` prints as its argument, made from the argument's type, so a typedef prints as what it names: bare for an unqualified builtin, struct, union or enum, else as `typeof(<type name>)`, which keeps declarators right for pointers and function pointers:

    | `T` is | `T x;` | `const T x;` |
    | --- | --- | --- |
    | `int` | `int x;` | `const int x;` |
    | `Vec2` | `struct main__Vec2 x;` | `const struct main__Vec2 x;` |
    | `size_t` (LP64) | `unsigned long x;` | `const unsigned long x;` |
    | `const char *` | `typeof(const char *) x;` | `const typeof(const char *) x;` |
    | `int (*)(int)` | `typeof(int (*)(int)) x;` | `const typeof(int (*)(int)) x;` |
    | `Vec4` | `typeof(float __attribute__((vector_size(4 * sizeof(float))))) x;` | `const typeof(float __attribute__((vector_size(4 * sizeof(float))))) x;` |

- **Termination:** a generic whose copies need ever deeper type arguments, as `grow<T>` calling `grow<T *>`, would never finish. A type argument may nest at most 32 levels of pointers, function types and instances; past that, the build stops with an error at the generic.
- **Copies in headers:** an exported `inline` function's copy, or an `[[inline]]` callee's, is in its module's header (7.5) and may call generic functions. That header then also holds the copies they call, prototypes before the inline copies and definitions after them. Each copy's prototype is wrapped in `#ifndef <copy name>__copy__`, `#endif`, and its definition in `#ifndef <copy name>__copy__`, `#define <copy name>__copy__`, `#endif`, in headers and `.c` files alike, so a `.c` file that includes such a header and uses the same copy defines it once.

### 8.6 Generic impls

An impl of a generic struct is either generic, for every instance, or for one instance.

```cove
impl<T> Stack<T> {
    static Stack<T> new() { Stack<T> s = {}; return s; }
    void push(T x) { self.items[self.count++] = x; }
    Stack<U> map<U>(U (*f)(T)) { … }
}

impl Stack<int> { int total() { … } }             // one instance
impl Show for Stack<int> { void show() { … } }    // a trait impl on one instance

Stack<int> s = Stack<int>::new();
s.push(3);
Stack<double> h = s.map<double>(half);
```

- **A generic impl** is written `impl<T, U> S<T, U>`, with the struct's type parameters in order, each once and nothing else; they are type names in the whole impl, and `Self` is `S<T, U>`, which takes no type arguments of its own: `Self<int>` and `Self<int>::new()` are errors, in any impl or trait. Any other head with type parameters, such as `impl<T> S<int>` or `impl S` without arguments, is an error, and so are type parameters on the impl of a struct that is not generic. The impl's parameters may have bounds, and must repeat those of the struct (8.7).
- **Its functions** are generic functions (8.1) whose type parameters are the impl's, followed by their own: a method's receiver gives the impl's (`s.push(3)` on a `Stack<int>`), a static function's are written before `::` (`Stack<int>::new()`, `Self::new()` inside the impl), and a function's own follow its name (`s.map<double>(f)`, `Stack<double>::from<int>(a, 3, f)`). Each list of arguments gets a copy (8.5), named after the impl's arguments, then the function's own: `box__Stack__push__int`, `box__Stack__map__int__double`. A function with type parameters of its own may be a method or a static function, also in a trait impl (8.7). A function's own type parameter may not be named like one of the impl's. `Self` takes no type arguments of its own: it always names `S<T, U>` with the impl's parameters, or the instance. Writing a static function of a generic impl without the struct's type arguments, `Stack::new()`, is an error.
- **A trait impl for every instance**, `impl<T: ops::Eq> ops::Eq for Stack<T>`, conforms to the trait with `Self` as `S<T>` and applies to each instance whose arguments satisfy its bounds (8.7). A struct has at most one impl of a trait for every instance, which follows the orphan rule (3.5) with the generic struct's module.
- **An impl on one instance**, `impl S<int>` or `impl Tr for S<int>`, takes built-in types, structs, typedefs, pointers and instances as type arguments, and attaches to that instance only, as an impl attaches to a struct. An inherent one may be in any module (3.5); a trait impl must be in the module that declares the generic struct or the one that declares the trait.
- **Hiding:** an instance's own impl of a trait wins over the trait impl for every instance, for that instance, in member calls, `Tr::m(p)`, bounds and operators alike: with `impl<T: Show> Show for Stack<T>` and `impl Show for Stack<int>`, `Stack<int>` uses its own impl, and needs nothing of `int`, while every other instance uses the generic one. A function of an impl on one instance hides the generic impl's inherent function of the same name for that instance, in every module and inside the generic's copies too, which call the instance's function wherever they are printed. Every other instance uses the generic one. The hiding function must have the hidden one's signature: the same static-ness, the same number of type parameters of its own, and the generic function's type with the instance's arguments in place of the impl's parameters, since a generic body that calls it was checked against the generic one. In a test build a test file's function may not hide one of a module under test (7.8). Code that does not import the hiding impl's module gets the error and hint of 3.5, not the generic function. With `impl<T> Stack<T> { void push(T x); }` in module `box`:

    | Impls | `c.push('x')` on a `Stack<char>` | `s.push(1)` on a `Stack<int>` |
    | --- | --- | --- |
    | only the generic impl | the copy `box__Stack__push__char` | `box__Stack__push__int` |
    | plus `impl Stack<char> { void push(char x) }` in `main` | `main__box__Stack__char__push`, also inside a generic copy for `char` | `box__Stack__push__int` |
    | plus `impl Stack<char> { long push(char x) }` | an error: not the generic `push`'s signature | |

- **`<` after a member name or a qualified name** that does not denote a generic function starts type arguments when the token after it starts a type name and the matching `>` is directly followed by `(`. A type name is never an operand of a comparison, so no C expression changes meaning; the only Cove expression read differently is `x.m < A > (y)` with `A` a type. `Stack<int>::` always starts an expression, also at the start of a statement:

    | Source in a body | Parsed as |
    | --- | --- |
    | `Stack<int> s = Stack<int>::new();` | the static function `new` of `Stack<int>` |
    | `Stack<double>::from<int>(a, 3, f)` | the struct's arguments `<double>`, the function's `<int>` |
    | `Vec2::scaled<float>(2)` | type arguments of an impl function of a struct that is not generic |
    | `x = s.get<Pair<int, int>>(k);` | type arguments; `>>` closes both lists |
    | `bool b = a.n < c > (d);` with variables `c` and `d` | two comparisons, as in C |
    | `bool b = a.n < size;` | a comparison: no `>` follows |
    | `Stack<int>::of(8).show();` | an expression statement |

- **Lowering:** a generic impl prints nothing itself, and a module with nothing else to compile has no `.c` file. A method call of a generic impl's function calls its copy, `box__Stack__push__int(&s, 4)`; a receiver that is not an lvalue is copied as the instance, `(struct box__Stack__int[1]){ … }`. An impl on one instance prints like any impl, its functions named `<impl module>__<instance>__m` (3.6): `main__box__Stack__int__total`. A copy that calls a hiding function of a module it does not import includes that module's header.

### 8.7 Bounds

`<T: Tr>` bounds a type parameter by a trait, and `+` joins several: `<T: ops::Ord + show::Show>`. Bounds may be written on the type parameters of generic functions, structs and impls, and of functions declared in traits and defined in impls.

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }
struct Sorted<T: ops::Ord> { T items[8]; size_t count; }
impl<T: ops::Ord> Sorted<T> { void insert(T x) { … } }
impl<T: ops::Eq> ops::Eq for Stack<T> { bool equals(const Self *other) const { … } }
trait Mapper { U apply<U>(U (*f)(int)); }
```

A bound names a trait (3.3), possibly through its module; anything else is an error.

**Satisfaction.** A type satisfies a bound if:

- it is a type parameter that has the same bound;
- the bound is an operator trait the type satisfies as C defines its operators (8.8); or
- an impl of the trait applies to it, anywhere in the program: the type's own, or for an instance with none of its own the trait impl for every instance (8.6), when the instance's arguments satisfy that impl's bounds.

`Point` has `impl ops::Ord for Point` and `impl Show for Point`, `Vec2` has no impls, and `Stack<T>` has `impl<T: ops::Eq> ops::Eq for Stack<T>`:

| Type argument | `ops::Eq` | `ops::Ord` | `ops::Add` | `Show` |
| --- | --- | --- | --- | --- |
| `int`, `const int`, `double` | yes | yes | yes | no |
| `enum Color` | yes | yes | no | no |
| `const char *` | yes | yes | no | no |
| `int (*)(int)` | yes | no | no | no |
| `Point` | no | yes | no | yes |
| `Vec2` | no | no | no | no |
| `Stack<int>` | yes, `int` is `Eq` | no | no | no |
| `Stack<Vec2>` | no, `Vec2` is not `Eq` | no | no | no |
| `T: ops::Ord` | no | yes | no | no |

With `impl<T: Show> Show for Stack<T>`, `Stack<Point>` satisfies `Show` and `Stack<int>` does not; adding `impl Show for Stack<int>` makes it satisfy `Show` through its own impl, whatever the generic impl needs of `int`.

**Where bounds are checked.** Wherever type arguments are given, each must satisfy every bound of the parameter it is given for, else the build stops with an error naming the type, the bound, the parameter and the generic:

| Use | Checked against |
| --- | --- |
| `max<Point>(…)`, `Stack<int>::from<double>(…)` | the impl's parameters, then the function's own |
| `Sorted<Vec2> s;`, `Sorted<T> *p` in a generic | the struct's parameters |
| `s.largest()`, `s.map<U>(f)`, `p.apply<double>(f)`, `Mapper::apply<double>(&p, f)` | the impl's parameters with the receiver's arguments, then the function's own |
| `impl<T> Sorted<T>`, `impl Sorted<int>`, `impl Sorted<int> *`, `impl Box<Sorted<int>>` | the struct's parameters, once at the impl head, for every instance it names |

A struct's bounds are repeated by whatever names it with a type parameter: `void f<T>(Sorted<T> *p)` is an error, `void f<T: ops::Ord>(Sorted<T> *p)` is not, and `impl<T> Sorted<T>` is reported once at its head, not again at `Self` inside it. A body is checked once against its bounds, never per copy.

**Calling a bound's methods.** With `T a` and `const T *p`, `a.m(args)` and `p.m(args)` call method `m` of the bound that declares it; exactly one of `T`'s bounds must declare `m`. On `p`, `m` must be const (3.4). Its type is the trait's declaration with `Self` as `T`; type arguments of its own follow its name as for a method (8.6), `a.apply<double>(half)`, and are checked against its bounds. `->` keeps its C meaning and cannot call it, a bound's static functions cannot be called yet, and an operator trait's methods are reached only through their operators, except `ops::Ord`'s `compare` (8.8). `Tr::m(p)` with `p` a pointer to a `T` is an error; `p.m()` calls the bound's method. A call's result must be used (6.1). A method that is not const, called on a `T`, needs an argument without qualifiers (8.4). In each copy the call calls the function of the impl for the copy's type, its inline copy (7.5), or its own copy for a generic function: with `T: show::Show`, `x.show()` in the copy for `Point` is `geo__Point__show__Show__show(&x)`.

**Trait functions with type parameters.** An impl's function must have as many type parameters as the trait's, with the same set of bounds at each position, and the trait's type once its parameters are read as the impl's. With `trait Mapper { U apply<U>(U (*f)(int)); }` and `trait Picker { U pick<U: ops::Ord>(U a, U b); }`:

| Impl for `Point` | Result |
| --- | --- |
| `V apply<V>(V (*f)(int)) { … }` | conforms: `V` reads as `U` |
| `double apply(double (*f)(int)) { … }` | an error: no type parameter |
| `U pick<U>(U a, U b) { … }` | an error: the bound `Ord` is missing |
| `U pick<U: ops::Ord + ops::Eq>(U a, U b) { … }` | an error: the bounds differ |

Such a function is generic: `p.apply<double>(half)` and `Mapper::apply<double>(&p, half)` both call the copy `geo__Point__geo__Mapper__apply__double`.

### 8.8 Operator traits

The standard module `std::ops` declares six traits, whose functions give structs and bounded type parameters C's operators:

```cove
trait Eq  { bool equals(const Self *other) const; }
trait Ord { int compare(const Self *other) const; }
trait Add { Self add(const Self *other) const; }    // Sub, Mul and Div alike: sub, mul, div
```

| Operator | Trait | Lowering of `a op b` | Type |
| --- | --- | --- | --- |
| `==` | `Eq` | `equals(a, b)` | `int` |
| `!=` | `Eq` | `!equals(a, b)` | `int` |
| `<`, `<=`, `>`, `>=` | `Ord` | `(compare(a, b) < 0)`, with the operator in place of `<` | `int` |
| `+`, `-`, `*`, `/` | `Add`, `Sub`, `Mul`, `Div` | `add(a, b)`, `sub(a, b)`, `mul(a, b)`, `div(a, b)` | the operands' |

The compiler knows these traits by their module and name; no user module can be called `std::ops` (2.6).

**Built-in types** satisfy them as C defines the operators, with no impl: `Eq` arithmetic types, enums and pointers; `Ord` arithmetic types but complex ones (7.10), enums and pointers to objects; `Add`, `Sub`, `Mul` and `Div` arithmetic built-in types. Vector types satisfy `Add`, `Sub`, `Mul` and `Div` as C defines their operators, lane by lane, and neither `Eq` nor `Ord`, since their `==` gives one `bool` (7.11). A copy for a built-in or vector type keeps C's operator.

**Operands.** In a generic body, an operator in the table with an operand of type `T` needs both operands of type `T`, qualifiers aside, and a bound of `T` that is the operator's trait; with `T: ops::Ord`, `a < b` and `*p < a` are allowed, `a == b` needs `ops::Eq`, and `a < 1` is an error. Other operators (`%`, compound assignment, unary `-`, the bitwise operators) keep the rules of 8.4. In any code, generic or not, the operator on two values of one struct type calls the function of the impl of its trait that applies to that type (8.7), found anywhere in the program; with none, it is an error. Any other mix, such as `p < 3`, is left to the C compiler.

**Three-way compare.** With `T: ops::Ord`, `T a, b` and `const T *p, *q`, `a.compare(&b)` and `p.compare(q)` call `compare` as a bound's method (8.7), with type `int`: in a struct's copy, the function of its impl; in a copy for a type that satisfies `Ord` as C does, `-1`, `0` or `1`, each operand evaluated once into a temporary declared before the statement, the argument converted to `const T *`, with the qualifiers `T`'s type argument brings, as a call's is, then `t0 < t1 ? -1 : t0 > t1`, so a NaN gives `0` and pointers compare as `<` does. Since it needs a statement to declare its temporaries before, a bound's `compare` outside a function body, such as in a parameter's array length, is an error. `equals`, `add`, `sub`, `mul` and `div` stay reachable only through their operators.

**Lowering.** The operator becomes a direct call of the impl function, which the C compiler can inline. Each operand is passed as its address when it is an lvalue qualified at most `const`, else as a copy in a one-element array, `(struct T[1]){ a }`, as a method's receiver is (3.4); the trait's functions are const methods taking a `const Self *`. An operand's qualifiers count those of an object it is a member of (`h.p` with `const Holder h`) and, in a copy, those a type argument brings (`a` in `max<volatile Point>`). In module `box`, with `T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }` and `Point` in module `geo`, `t0` and `t1` standing for a compare's temporaries `cove_n<line>_<col>_0__` and `cove_n<line>_<col>_1__`, at its `(`:

| Source | For `int` | For `Point` |
| --- | --- | --- |
| `return a < b ? b : a;` | `return a < b ? b : a;` | `return (geo__Point__std__ops__Ord__compare(&a, &b) < 0) ? b : a;` |
| `return *x != *y;` with `const T *x, *y` | `return *x != *y;` | `return !geo__Point__std__ops__Eq__equals(&*x, &*y);` |
| `return a + b + c;` | `return a + b + c;` | `return geo__Point__std__ops__Add__add((struct geo__Point[1]){ geo__Point__std__ops__Add__add(&a, &b) }, &c);` |
| `bool lt = p < q;` in ordinary code | | `bool lt = (geo__Point__std__ops__Ord__compare(&p, &q) < 0);` |
| `s == t` with `Stack<int> s, t` | | `box__Stack__std__ops__Eq__equals__int(&s, &t)` |
| `return a.compare(&b);` | `return ((t0 = *(&a)), (t1 = *(const typeof(int) *){ &b }), t0 < t1 ? -1 : t0 > t1);` | `return geo__Point__std__ops__Ord__compare(&a, &b);` |

Each form has the C23 meaning of the operator or call (7.4): an operator's call converts nothing, since both operands already have the parameter's type, a `compare`'s argument converts to `const T *`, `T` with the qualifiers its type argument brings, as a call's does, the array copy lives until the end of the enclosing block, `!` and `compare(…) < 0` give an `int` as C's comparisons do, and a generic trait impl's function is called through its copy (8.6). An exported `inline` impl function is called through its inline copy.

## 9. Open questions

These defaults were chosen for v0 and are the most likely to change.

- [ ] **Trait extensions:** default method bodies and trait objects (`dyn Tr`).
- [ ] **Private impl members:** a way to keep individual impl functions module-private, since `static` is taken inside impls.
- [ ] **Implicit upcasting:** let `Circle *` convert to `Shape *` by computing `&p->base`, preserving null pointers. It would never apply by value, to arrays, or to `T **`.
- [ ] **Downcasting:** an explicit container-of built-in to get from a `Shape *` back to the `Circle` containing it.
- [ ] **Pointer composition:** `compose T *name;`, promoting members through a pointer via auto-deref.
- [ ] **Pointers to multi-value functions:** declarators and typedefs for pointers to functions with a return type list (6.2), such as `(int, Error) (*fp)(const char *)`. A pointer obtained without a declarator, `auto fp = parse;`, already works, and calls through it follow 6.4.
- [ ] **Block-scope declarations of multi-value functions:** `(int, Error) parse(const char *s);` inside a function body. At block scope `(int, …` starts a cast, so telling the two apart needs more lookahead.
- [ ] **Inlining forwarding calls:** a forwarding call (7.6) calls a function that takes a `va_list`, which C compilers can inline. `inline` and `[[inline]]` could give such calls a copy of the va_list variant (7.5).
- [ ] **Literals as Utf8:** a string literal where a `std::text::utf8::Utf8` is wanted does not convert (7.7), since that would skip `utf8::validate`. The compiler could check the literal's bytes at compile time and convert it.
- [ ] **Null-coalescing assignment:** `p ??= q;`, assigning `q` only when `p` is null, as C# has.
- [ ] **Error-only defer:** `errdefer`, a deferred statement that runs only when the function returns an error, as in Zig. It needs a rule for what counts as an error return, such as a failed `std::error` `Error` among the values.

**Decided: const self.** A method is const when it says so, `int len() const`, as in C++ (3.1), rather than by default, which stays deferred below; calling a method that is not const on a `const` receiver is an error. No method can be declared for a `volatile` or `_Atomic` receiver: calling one on such a receiver passes a qualified pointer as `self`, which the C compiler reports. A bound's method that is not const, called on a `T` lvalue whose type argument is qualified (`x.show()` in the copy for `const geo::Point`, 8.7), is an error at the use that makes the copy (8.4); a copy of a receiver that is not an lvalue is unqualified and takes it.

**Decided: inline hint or force.** `inline` on a function stays a hint: it makes the body visible to callers and leaves the decision to the C compiler. Forcing belongs to the call site: `[[inline]]` before a statement always inlines its Cove calls (7.5).

**Decided: auto-deref depth.** Auto-deref applies through any number of pointer levels (4.1), rather than one level to keep indirection visible.

**Decided: a chain of a value that is not a pointer.** `int n = p?.count;` is an error rather than giving `&p->count` implicitly; `&p?.count` asks for the address and `p?.count ?? 0` for a default (4.4).

**Decided: no macro definitions in Cove files.** `#define`, `#undef` and `#pragma push_macro` and `pop_macro` are errors in a `.cove` file (2.4), rather than macros local to their file, which needed rules for where each takes effect against the order in which Cove prints the C; Cove has a form for what such a macro does, and a macro that has to stay a macro goes in a C header brought in with `import c`.

**Considered and deferred: const by default.** Declarations would be immutable unless marked `mut`, with methods taking `const T *self` unless marked `mut`. It was set aside for v0 because it needs a per-pointer-level `mut` placement rule, adds friction at every C API that writes through a pointer, and stops most pasted C code from compiling. Struct fields would stay mutable, with mutability coming from the binding, if it is revisited.
