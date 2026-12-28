# Asserts

A failed `assert` in Cove code prints the place, the function as Cove declares it, and the condition as written in Cove; `__func__` gives the same name. Rules: [spec 7.4](../spec/7-4-lowering.md).

```cove
// score.cove
import std::libc::assert;

int tens(int score) {
    assert(score >= 0);

    return score / 10;
}
```
```c
// generated C, abridged
int score__tens(int score) {
    assert((score >= 0) || (cove_assert__("score >= 0", "source/score.cove", 5, "tens"), false));
    return score / 10;
}
// cove-assert.c
void cove_assert__(const char *text, const char *file, int line, const char *function) {
    fprintf(stderr, "%s:%d: %s: assertion failed: %s\n", file, line, function, text);
    abort();
}
```

`tens(-1)` prints `source/score.cove:5: tens: assertion failed: score >= 0`.

**Why.** The developer reads Cove. C's message for an assert in std's `Arena::alloc`, `Assertion 'p <= self->_end' failed` in `std__mem__arena__Arena__alloc`, names code they did not write: the `->` that auto-deref added, and the mangled name of a method. With Cove's message, a test's `expect_abort` can match the line as the developer wrote it. Cove keeps C's `assert` around the condition, so `NDEBUG` stays with the C preprocessor. Only the preprocessor knows whether a flag, a profile or a header defines it.

**Cost.** None while the condition holds. The `||` calls the helper only when the condition fails, as C's `assert` calls its own failure function. The helper is `_Noreturn`, so the C compiler still knows after the assert that the condition holds. With `NDEBUG`, nothing is evaluated. A program that prints an assert gets one more small file, `cove-assert.c`, and a prototype in `cove_types.h`. The condition's text is a string in the program, as C's `#expr` already is. When a system header defines an `assert`, a build that reads the C headers parses `#include <assert.h>` once more, to learn which file is C's. The header cache keeps the answer.

**Not chosen.**

- A condition of Cove's own, `cond ? (void)0 : fail(...)`, without C's `assert`: Cove would need to know whether `NDEBUG` is set at each place, which only the C preprocessor knows.
- Calling glibc's `__assert_fail` with Cove's text: it is a libc internal, which musl declares differently and macOS replaces with `__assert_rtn`.
- The Cove text as a string inside the condition, `assert(("p <= self._end", cond))`: C's message would still print C's text beside it.
- `assert` as a Cove keyword: `assert.h` stays the user's header, and `std::libc::assert` a plain import.
- Recognizing `assert` by its header's name, `assert.h`, or as any system header's: a project's own `assert.h` would be taken for C's, and so would a system directory's header whose `assert` logs and goes on. Instead, Cove asks libclang in which file `#include <assert.h>` defines `assert` with the build's flags, and takes only that file's.
- `__func__` in macro expansions as the Cove name: the expansion spells `__func__`, so only a `#define` or a declaration of that reserved identifier could change what it names (C23 7.1.3). A `static const char` name of Cove's is not one the expansion spells. Cove rewrites `__func__` written in Cove code, and a macro's stays C.
- The helper `static inline` in `cove_types.h`: that header comes before every C header of the program, so the `<stdio.h>` it needs would come first too. A header that defines `_GNU_SOURCE` before its own includes would then lose it.
