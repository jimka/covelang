# Named variadic parameters

`int log(const char *fmt, ...args)` names the variable arguments as a `va_list`. Another such function can receive it with `g(x, ...args)`. Rules: [spec 7.6](../spec/7-6-named-variadic-parameters.md).

```cove
// logger.cove
import std::io;

[[gnu::format(printf, 1, 2)]] io::Error say(const char *fmt, ...args) {
    return io::printf(fmt, ...args);
}

[[gnu::format(printf, 1, 2)]] io::Error warn(const char *fmt, ...args) {
    return say(fmt, ...args);
}
```
```c
// generated C, abridged
[[gnu::format(printf, 1, 2)]] struct std__error__Error logger__say(const char *fmt, ...) { va_list args; va_start(args, fmt); struct std__error__Error cove_r__ = logger__say__va__(fmt, args); va_end(args); return cove_r__; }
[[gnu::format(printf, 1, 0)]] struct std__error__Error logger__say__va__(const char *fmt, [[maybe_unused]] va_list args) {
    return std__io__printf__va__(fmt, args);
}
[[gnu::format(printf, 1, 0)]] struct std__error__Error logger__warn__va__(const char *fmt, [[maybe_unused]] va_list args) {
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

**A function that passes a format on.** `say` has `gnu::format`, so Cove checks its calls as it checks those of `io::printf`. Without the attribute, a wrong argument, such as a `Str` under `%s`, would print nonsense without a word. So Cove tells you to write it, and the editor inserts it:

```text
logger.cove:4:11: warning: Cove does not check calls of 'say' against 'fmt', which it passes on with its arguments as the format of 'io::printf'; declare it '[[gnu::format(printf, 1, 2)]]' (spec 7.6)
```

It is a warning, not an error, because the function may be right as it is. One that prints a raw text on one path and a format on another may be called with a raw text that holds a `%`. Only you know whether every call passes a format.

**`%s` with a text.** C's `printf` has no conversion for a text with a length, only `%.*s`, which takes the length and the pointer apart. Cove knows the type of each argument, so it writes that form for you, for a `Str` as here and for every value that a `Str` parameter takes, such as a `String`:

```cove
io::printf("%s: %d\n", name, count);    // Str name
```

```c
[[maybe_unused]] struct std__string__Str cove_n8_15_1__;
(cove_n8_15_1__ = name, std__io__printf("%.*s: %d\n", (int)(cove_n8_15_1__.len < __INT_MAX__ ? cove_n8_15_1__.len : __INT_MAX__), cove_n8_15_1__.data, count));
```

The temporary has the text evaluated once, also where `name` is a call. The length is cut to the largest `int`, where a cast alone could give a negative one, which `printf` reads as no limit. The cost over `%.*s` written by hand is that one comparison. A format in a variable cannot be rewritten, so a text under one is an error.

A `String`, a `Utf8` or a string type of your own goes as its `as_str()`, which costs what the call written out costs. You can pass a `Utf8` to a function that takes a `Str` without a call, so `%s` works the same way. A precision cuts the text: `%.3s` prints at most three bytes. Its number then stands where `__INT_MAX__` does, so it costs nothing more.

**Not chosen.**

- `{}` placeholders, as in Rust or Zig: `printf`'s conversions are known to every C programmer, and one format syntax serves Cove's functions and C's.
- `%.*s` with a text: its `int` would become the smaller of two lengths, but another branch of the format may print that `int` as a number. It is an error; use a number in the format, or pass a length and `data` as in C.
- Two lengths for the branches of `c ? "%.2s" : "%s"`: the length would have to depend on `c`, which may have side effects. It is an error; write a call for each.
- A table of the conversions in Cove: clang has one, for `printf` and `scanf`, and Cove asks it, so the two always agree.
- Checking the calls by what the body does, without the attribute: a call would then be an error because of a line in another function's body, perhaps in another module, and nothing in the declaration would say so. A function that prints a raw text on one path would have right calls refused. The attribute says it once, to readers, to the C compiler and to C callers.
- Copying the `va_list` on a forward: C passes it to `vprintf` without a copy, so Cove does too; use `va_copy` where you need one.
