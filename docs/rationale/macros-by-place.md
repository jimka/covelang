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

**Why.** The meaning of a macro in C depends on its file. A later header may define a name again or undefine it, and the C files of two modules hold different headers. Cove keeps one record per macro, typed by the definition the headers leave. One lookup, `macro_at`, reads that record, so every question about the macro gets the same answer. The record holds the definition's text, so a guard can write back the macros of each piece of code.

**Cost.** One batch of probes in the parse that types macros. A guard adds a `#define` only for a macro that the piece spells and that a C file reading the piece defines otherwise. So each C file that reads the piece sees its macros as the piece's module does, and gets its own definitions back after the piece.

**Not chosen.**

- Probing a macro only where its header defines it: a header's macro could not see a later header that defines what it uses.
- Asking a question per use of an object-like macro: a parse per place for every use.
- Listing the names a copy reaches through `##` from the configured compiler's `-E`: its output is fully expanded. A formed name that is a macro is already replaced there, and the names met on the way are not printed. C23 defines `##` on a call's arguments as written, so Cove computes them from the call, and warns where only another expansion gives them.
