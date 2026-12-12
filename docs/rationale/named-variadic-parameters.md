# Named variadic parameters

`int log(const char *fmt, ...args)` names the variable arguments as a `va_list`. Another such function can receive it with `g(x, ...args)`. Rules: [spec 7.6](../spec/7-6-named-variadic-parameters.md).

```cove
// logger.cove
import std::io;

io::Error say(const char *fmt, ...args) {
    return io::printf(fmt, ...args);
}

io::Error warn(const char *fmt, ...args) {
    return say(fmt, ...args);
}
```
```c
// generated C, abridged
struct std__error__Error logger__say(const char *fmt, ...) { va_list args; va_start(args, fmt); struct std__error__Error cove_r__ = logger__say__va__(fmt, args); va_end(args); return cove_r__; }
struct std__error__Error logger__say__va__(const char *fmt, [[maybe_unused]] va_list args) {
    return std__io__printf__va__(fmt, args);
}
struct std__error__Error logger__warn__va__(const char *fmt, [[maybe_unused]] va_list args) {
    return logger__say__va__(fmt, args);
}
```

**Why.** C's `...` cannot be forwarded. To pass variable arguments on, a function needs a second `v` version that takes a `va_list`, and a wrapper with `va_start` and `va_end` for each. Cove writes both. The function keeps its C signature, so C callers and function pointers work. A forwarding call goes straight to the variant, with no re-packing.

**Cost.** One extra function per variadic function, and a wrapper that is one line. A forwarding call costs a direct call. `inline` makes no copy of such a function, since C compilers do not inline a function that calls `va_start`.

**Not chosen.**

- Copying the `va_list` on a forward: C passes it to `vprintf` without a copy, so Cove does too; use `va_copy` where you need one.
