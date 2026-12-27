# No macros of your own

A Cove file defines no macros. `#define`, `#undef` and `#pragma push_macro` and `pop_macro` are errors there, and the error says what to write instead. Macros stay where C keeps them, in headers, which Cove reads and checks. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// own.cove
constexpr int LIMIT = 64;

typedef unsigned char u8;

inline int twice(int x) {
    return x * 2;
}

int main() {
    u8 small = (u8)twice(LIMIT);

    return small == 128 ? 0 : 1;
}
```
```c
// generated C, abridged: typed C declarations in place of `#define LIMIT 64`, `#define u8 unsigned char` and
// `#define twice(x) ((x) * 2)`, the inline copy in the header
typedef unsigned char own__u8;
constexpr int own__LIMIT = 64;
[[maybe_unused]] static inline int own__twice__inline__(int x) {
    return x * 2;
}
int main(void) {
    own__u8 small = (own__u8)own__twice__inline__(own__LIMIT);
    return small == 128 ? 0 : 1;
}
```

**Why.** Everything a macro of a C file does has a Cove form, which is typed, scoped, and exported or `static` as Cove's other declarations are:

- a constant is a `constexpr` or an `enum`;
- a function-like macro is an `inline` function, or a generic where it works on several types;
- a type is a `typedef`.

A configuration macro, as `_GNU_SOURCE`, must reach the headers before anything includes them, so it is a `-D` flag in `cflags`. A macro that has to stay one is C: a header keeps it, and `import c` brings it in.

A file's own macros were the one C feature that needed rules of Cove's own. Every question, the guards of copies and the editor had to follow which definition applied at which line. And a macro that spelled a Cove name never reached its mangled C name. Without them, a module's `.c` has one set of macros, the one its headers leave.

**Cost.** A C file ported to Cove rewrites its macros, which the error lists, or keeps them in a header of its own. A file that has to keep macros in its code stays C ([From C to Cove](../from-c/adopting-cove.md#adopting-cove-file-by-file)).

**Not chosen.**

- Macros local to their file, as before: Cove prints the C in an order of its own, so it would need rules for where each macro takes effect in that order. Those rules would buy only what Cove's own declarations already give.
- Only object-like `#define`s: a second way to write a constant, still with those rules.
- `#undef` of a header's macro, to reach the function it hides: a header that undefines it, imported after the first, does the same as C reads it.
