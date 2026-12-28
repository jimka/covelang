# Supported C

A Cove file holds a fixed list of C23 and Cove's additions. Every other C form is an error at its token or line, and the error names the form to write, or says there is none. C headers stay full C. Rules: [spec 7.1](../spec/7-1-supported-c.md).

```cove
// supported.cove
// `bool` for `_Bool`, `atomic`, `complex` and `bitint` for `_Atomic`, `_Complex` and `_BitInt`, `[[gnu::cold]]` for
// `__attribute__((cold))`, and no `register`, each an error in Cove
bool ready = true;
atomic long hits;
double complex unit = 1.0;
bitint(24) sample = 0;

[[gnu::cold]] void report(void) {}

int count(int limit) {
    int total = 0;

    for (int i = 0; i < limit; i++) {
        total += i;
    }

    return total;
}
```
```c
// generated C, abridged
bool supported__ready = true;
_Atomic long supported__hits;
double _Complex supported__unit = 1.0;
_BitInt(24) supported__sample = 0;
[[gnu::cold]] void supported__report(void) {
}
int supported__count(int limit) {
    int total = 0;
    for (int i = 0; i < limit; i++) {
        total += i;
    }
    return total;
}
```

**Why.**

- Cove's checks, lowering and editor read every construct that a file holds. So no construct reaches the C compiler unread, with a meaning Cove did not check.
- Without a file's own macros, `_Generic`, statement expressions and `__extension__` lose their reason: they serve macros, and generics serve the rest.
- A positional `#include` needed per-line macro records, three findings and the editor's own completions. An `import c` header needs none of them. A conditional include goes into a C header of your own.
- Cove judges the length of a variable-length array where it has the names, by the operand rules of C23 6.6. It asks libclang about a header macro and its call. Where it cannot ask about the use exactly as the program has it, the C compiler judges the length, and rejects one that is not constant.
- A header macro that reads a `const` object, `#define K k` with `static const int k = 5;`, looks like a constant, yet C makes `char b[K];` a variable-length array. Cove prints `char b[sizeof(struct { char length[__builtin_constant_p(0) ? (K) : 0]; })];`. clang takes a `?:` on `__builtin_constant_p` for a constant expression wherever it can compute it, so the array has the fixed length its reader expects. A member's length must be constant, so clang rejects any other value there instead of making the array's length variable.
- C's rules for the operands of operators (C23 6.5) are checked by Cove. So `d % 2` with a `double d` is an error that names the types in Cove's words, and the editor shows it as you type.
- clang only warns about `p == 5`, a pointer beside an integer, and about `p == q` with an `int *p` and a `float *q`. Both are errors in Cove, under `<` and the other comparisons too. C23 allows neither, and `p == 5` is easily a forgotten `*`. Code that means a fixed address says so with a cast: `p == (uint16_t *)0xB8000`. Under `==` and `!=`, a null pointer constant, such as `0` or `nullptr`, needs no cast, and neither does a `void *`.
- A number where a pointer is wanted, `f(n)` with an `int *` parameter, is easily a forgotten `&`. The C compiler refuses it, but only when the program is built. Cove reports it as you type, in its own words. Code that means a fixed address says so with a cast: `f((int *)0x1000)`.
- clang only warns about a pointer of the wrong type, such as a `char *` for an `int *` parameter. The function then reads the bytes of one type as another. Cove reports it as an error, also where the types differ only in sign, as C23 does. `strlen((char *)bytes)` says that reading the bytes as another type is meant. `void *` needs no cast.
- C23 spelled `bool`, `alignas`, `static_assert` and `thread_local` in lowercase but kept `_Atomic`, `_Complex` and `_BitInt`, reserved names that break no C program's identifiers. Cove has no such programs, so it takes the plain words for all of them, one spelling per type in code, messages and hover.

**Cost.** Porting renames and deletes: the error for each form names its replacement. A comparison of unlike pointers, or a conversion between them, gets a cast, which costs nothing at run time. A conditional include moves into a C header. A macro as an array length costs one question to libclang, a few milliseconds the first time and nothing measurable once the answers cache holds it. Porting renames three more words, which the error names; a C name spelled `atomic`, `complex` or `bitint` cannot be named in Cove, and `complex.h`'s macro `complex` means the same type.

**Not chosen.**

- "C23 plus" with a table of exceptions: every extension it did not list went to the C compiler unread.
- `-Werror=vla` on the generated C: it fires on the variable-length parameters of project headers. And it reports only at the build, in the compiler's words.
- Keeping `#include` with positional visibility: it needs rules of Cove's own for where the names and macros of each header take effect, for what `import c` already gives.
- Both spellings of `atomic`, `complex` and `bitint`: two ways to write each type, and messages that would follow only one.
- A warning for `_Atomic`, `_Complex` and `_BitInt`: the error names the fix, as for `_Bool`, and no file keeps two styles.
- clang's warnings for the comparisons of a pointer: ported C would compile unchanged. But `cove check` runs no C compiler, so the mistake would show only at the build, as a warning.
- An ordering qualifier such as `weak_atomic`: an operator keeps C's sequentially consistent order, and explicit orders are `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)`.
