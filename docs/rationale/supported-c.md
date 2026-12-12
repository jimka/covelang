# Supported C

A Cove file holds a fixed list of C23 and Cove's additions. Every other C form is an error at its token or line, and the error names the form to write, or says there is none. C headers stay full C. Rules: [spec 7.1](../spec/7-1-supported-c.md).

```cove
// supported.cove
// `bool` for `_Bool`, `[[gnu::cold]]` for `__attribute__((cold))`, and no `register`, each an error in Cove
bool ready = true;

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
- Cove judges the length of a variable-length array where it has the names, by the operand rules of C23 6.6. Where only the C compiler can judge a length, Cove says so.

**Cost.** Porting renames and deletes: the error for each form names its replacement. A conditional include moves into a C header. A function-like macro's call as an array length gets a warning that Cove cannot tell whether the length is constant, with the fix: name the length with an enum constant, which the C compiler checks.

**Not chosen.**

- "C23 plus" with a table of exceptions: every extension it did not list went to the C compiler unread.
- `-Werror=vla` on the generated C: it fires on the variable-length parameters of project headers. And it reports only at the build, in the compiler's words.
- Keeping `#include` with positional visibility: it needs rules of Cove's own for where the names and macros of each header take effect, for what `import c` already gives.
