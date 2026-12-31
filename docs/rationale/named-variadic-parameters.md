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

**Checked formats.** A `printf` call with a wrong argument is undefined behaviour in C: it prints nonsense or crashes. The C compiler only warns, at build time and with the generated names. Cove makes each mismatch an error at the argument, so the editor shows it while you type:

```text
main.cove:6:37: error: '%d' takes 'int', but this argument has type 'unsigned long' (spec 7.6)
```

An argument that no conversion uses is an error too. C ignores it, but it is a mistake in the format or in the call. A format in a variable stays allowed, as for translated messages, and then only an argument that no conversion could take is an error. The check runs in the compiler alone and adds nothing at run time.

**`%s` with a `Str`.** C's `printf` has no conversion for a text with a length, only `%.*s`, which takes the length and the pointer apart. Cove knows the type of each argument, so it writes that form for you:

```cove
io::printf("%s: %d\n", name, count);    // Str name
```

```c
[[maybe_unused]] struct std__string__Str cove_n8_15_1__;
(cove_n8_15_1__ = name, std__io__printf("%.*s: %d\n", (int)(cove_n8_15_1__.len < __INT_MAX__ ? cove_n8_15_1__.len : __INT_MAX__), cove_n8_15_1__.data, count));
```

The temporary has the text evaluated once, also where `name` is a call. The length is cut to the largest `int`, where a cast alone could give a negative one, which `printf` reads as no limit. The cost over `%.*s` written by hand is that one comparison. A format in a variable cannot be rewritten, so a `Str` under one is an error.

**Not chosen.**

- `{}` placeholders, as in Rust or Zig: `printf`'s conversions are known to every C programmer, and one format syntax serves Cove's functions and C's.
- The shorter of a precision and the length for `%.3s` with a `Str`: Cove would have to read the precision out of the conversion. It is an error instead.
- A table of the conversions in Cove: clang has one, for `printf` and `scanf`, and Cove asks it, so the two always agree.
- Copying the `va_list` on a forward: C passes it to `vprintf` without a copy, so Cove does too; use `va_copy` where you need one.
