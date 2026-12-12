# Deferred statements

`defer free(p);` runs `free(p)` when the block is left, however it is left. Rules: [spec 7.12](../spec/7-12-deferred-statements.md).

```cove
// cleanup.cove
import std::libc;

long sum_squares(int n) {
    long *squares = malloc(sizeof(long) * (size_t)n);

    if (squares == nullptr) {
        return -1;
    }

    defer free(squares);

    long total = 0;

    for (int i = 0; i < n; i++) {
        squares[i] = (long)i * i;
        total += squares[i];
    }

    return total;
}
```
```c
// generated C, abridged
long cleanup__sum_squares(int n) {
    long *squares = malloc(sizeof(long) * (size_t)n);
    if (squares == nullptr) {
        return -1;
    }
    long total = 0;
    for (int i = 0; i < n; i++) {
        squares[i] = (long)i * i;
        total += squares[i];
    }
    { long cove_r__ = total;
        free(squares);
        return cove_r__;
    }
}
```

**Why.** Each acquisition in C needs its release on every way out: a `free` before each `return`, or a `goto cleanup` ladder whose labels must stay in the reverse order of the acquisitions. `defer` writes the release once, next to the acquisition, and the compiler puts it at every exit. It is block-scoped as in the C TS. So a `defer` in a loop body runs on each iteration, and the copies are fixed at compile time.

**Cost.** None at run time beyond the deferred statements themselves, which run where hand-written C would run them. There is no flag and no list. Code size grows with each exit that runs a copy, so a long deferred statement belongs in a function.

**Not chosen.**

- Go's function-scoped `defer`: a `defer` in a loop would need a run-time list.
- `[[gnu::cleanup(f)]]`: one function on one variable, and not standard C.
- A goto-cleanup chain in the generated C: a `defer` reached only on some paths needs a run-time flag.
- Printing C2y's `_Defer`: clang 20 lacks it.
- Renaming later declarations instead of rejecting them: it would change the C names a debugger shows, and could not rename a C function such as `free` hidden by a local.
- Labels inside a deferred statement: each copy would repeat them.
- `errdefer`: left open ([spec 9](../spec/9-open-questions.md)).
