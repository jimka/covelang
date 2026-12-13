# Null-safe access

`p?.m` is `.` that tests each pointer it goes through, and `a ?? b` gives `b` when the pointer `a` is null. Rules: [spec 4.4](../spec/4-member-access-and-auto-deref.md#44-null-safe-access).

```cove
// config.cove
struct Limits {
    int max;
}

struct Config {
    Limits *limits;
}

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;
}
```
```c
// generated C, abridged
int config__max_of(struct config__Config *cfg) {
    { [[maybe_unused]] typeof_unqual(cfg) cove_n6_15_1__; [[maybe_unused]] typeof_unqual(cove_n6_15_1__->limits) cove_n6_23_1__; return ((cove_n6_15_1__ = cfg) && (cove_n6_23_1__ = cove_n6_15_1__->limits) ? cove_n6_23_1__->max : 64);
    }
}
```

**Why.** Following pointers that may be null is everyday C: a configuration with optional parts, a list whose next node may be missing, a lookup that may fail. The C repeats each step: `cfg && cfg->limits ? cfg->limits->max : 64`. A step that is a call either runs twice or needs a variable declared before the statement. `?.` says once where a null pointer is expected, and `??` gives the default. Both are explicit: `.` still never tests, so code that knows its pointers are valid pays nothing. A chain that ends at an `int` has no `int` to give when a test fails. So it takes `?? default`, or `&` for an address, which can be null.

**Cost.** The tests you would write by hand, and one temporary per tested value, which the C compiler keeps in a register. Each operand runs once. The generated C needs C23 `typeof_unqual`, which clang 20 has.

**Not chosen.**

- Giving the address of a value that is not a pointer without `&`, so that `int *n = p?.count;` works: the chain's type would change from `int` to `int *` without the code saying so. `&p?.count` says it.
- `?.` on a struct value: a value is never null, so there is nothing to test.
- Testing at `.` too, or only the first level: `.` keeps C's meaning of no checks. `?.` tests every level auto-deref passes, so `pp?.x` on a `Node **` is safe at both levels.
- GNU C's `a ?: b` or statement expressions `({ … })` in the generated C: they are not standard C23. A temporary declared before the statement and the standard `?:` give the same evaluation.
- `??=`: left open ([spec 9](../spec/9-open-questions.md)).
