# Macros by place

A macro in a module's code means the definition that the module's C headers leave: the last one, if a header defines it again. Cove keeps that meaning wherever the code ends up: in the module's `.c` file, in the headers Cove writes for it, and in code that other modules compile, such as a copy of a generic function. Where another module defines the macro differently, Cove puts the original definition back around that code. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 8.5](../spec/8-generics.md#85-lowering).

```cove
// with caps.h: #define CAP 4, which caps' generic pick uses, and recap.h: #undef CAP, #define CAP 1
import caps;
import c "recap.h";

int main() {
    int a[4] = { 10, 20, 30, 40 };

    return caps::pick<int>(&a);    // 40: caps' CAP
}
```

A copy of another module's generic gets that module's macros of the names it spells, defined again around the copy:

```c
// generated C, abridged: main's header includes recap.h
#pragma push_macro("CAP")
#undef CAP
#define CAP 4
static int caps__pick__int(int (*a)[CAP]);
#pragma pop_macro("CAP")
```

**Why.** The meaning of a macro in C depends on its file. A later header may define a name again or undefine it, and the C files of two modules hold different headers. Cove keeps one record per macro, typed by the definition the headers leave. One lookup, `c_meaning`, reads that record, so every question about the macro gets the same answer. The record holds the definition's text, so a guard can write back the macros of each piece of code.

Another module's private macro can also replace a name that a module sees. The C file of `main` includes the headers of the modules it imports, and the preprocessor does not know which of them are private to their module:

```cove
// with sizes passing on limit.h: enum { limit = 5 };, and units' private units.h: #define limit 9L
import sizes;
import units;

int main() {
    return (int)limit;    // 9: units.h's macro
}
```

The headers of `units` come last because its name does, not because its import line is last ([C headers](c-headers.md) says why).

Cove gives `limit` the macro's type and value, because the C that runs does. It warns, because nothing in the source shows it: `'limit' reads the macro in 'units.h', which module 'units' brings, not the declaration in 'limit.h'; '#undef limit' in a header this module imports itself, after its others, gives the declaration back`.

Two imports can also pass on one header that they read differently: `net` includes `config.h`, which makes `lib.h` define `MAX` as 2, and in `y`, which includes `lib.h` alone, `MAX` is 1. A module that imports both has one C file with one `MAX`, and `net`'s headers come first in it, so `y::MAX` is 2 there, and Cove warns. To get `y`'s value, use the name in a module that imports only `y`, or through a function of `y`.

The same can happen to a C struct. A value of it that passes between the two modules would then be read wrong, with no word from the C compiler, which sees one module at a time:

```cove
// with config passing on config.h: #define WITH_TAG 1, and wire's packet.h, whose struct packet has an int tag before
// its int size under #ifdef WITH_TAG
import config;
import wire;

int main() {
    struct packet p = { .size = 5 };

    return wire::size_of(p);    // 0: wire reads the tag as the size
}
```

Cove compares how the two C files lay the struct out, and warns: `module 'wire' reads the 'struct packet' of 'packet.h:1' with 'size' as int at bit 0, but this module's C reads it with 'size' as int at bit 32, so a value passed between the two is read wrong: import the same headers in both, in one order`. Here, import `config` in `wire` as well, so that both read the tag.

**Cost.** One batch of probes in the parse that types macros. A guard adds a `#define` only for a macro that the piece spells and that a C file reading the piece defines otherwise. So each C file that reads the piece sees its macros as the piece's module does, and gets its own definitions back after the piece.

**Not chosen.**

- Hiding a module's private macro from the C of the modules that import it: their own headers are read after its headers and may need the macro.
- Probing a macro only where its header defines it: a header's macro could not see a later header that defines what it uses.
- Asking a question per use of an object-like macro: a parse per place for every use.
- Listing the names a copy reaches through `##` from the configured compiler's `-E`: its output is fully expanded. A formed name that is a macro is already replaced there, and the names met on the way are not printed. C23 defines `##` on a call's arguments as written, so Cove computes them from the call, and warns where only another expansion gives them.
