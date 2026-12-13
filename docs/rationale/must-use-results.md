# Must-use results

A call that ignores a result gives a warning. Cast to `void`, or mark the function `[[discardable]]`, when ignoring it is right. Rules: [spec 6.1](../spec/6-return-values.md#61-must-use-results).

```cove
// in results.cove
int parse(const char *s);

int main() {
    parse("42");            // warning: result of parse() is unused
    int n = parse("42");    // fine
    (void)parse("42");      // fine: discarded on purpose

    return n;
}
```
```c
// generated C, abridged
int main(void) {
    int n = results__parse("42");
    (void)results__parse("42");
    return n;
}
```

**Why.** The commonest silent bug in C is a dropped error code. Making the result matter by default turns it into a diagnostic. Functions that return something only for chaining, or whose result is rarely useful, say so with `[[discardable]]`. Functions from C headers are exempt unless the header marks them `[[nodiscard]]` or `warn_unused_result`, so `printf` and `memcpy` stay quiet.

**Cost.** None in the output: the generated C is the same with or without the warning. Build with `-Werror` to make the warning an error.

**Not chosen.**

- Checking calls through function pointers: the property belongs to the function, not to its type, as with `[[nodiscard]]` in C ([spec 6.1](../spec/6-return-values.md#61-must-use-results)).
