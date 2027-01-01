# Working with C

C code and Cove code call each other directly.

- **Calling C from Cove:** `import c "header.h";`. In your own modules a header makes visible what it declares itself, not what the other headers it includes declare: `import c "stdio.h";` gives `printf` and `FILE` but not `size_t`, which comes with `import c "stddef.h";` or `import std::libc;`. Its functions, types and macros become available, unqualified and unchanged, in the module; `export c "header.h";` after the imports passes them on to the modules that import it. A module that uses a name the header's module does not pass on still gets it, typed, with a warning that says what to write. A macro that stands for a value has that value's type, so `INT_MAX` is an `int` and `stdout` a `FILE *` to Cove, and `.` auto-derefs it like any pointer. A macro that expands to a loop's head takes a body, `LIST_FOREACH(p, &list, link) { … }`. [From C to Cove](../from-c/calling-c-from-cove.md) covers qualified C names, names starting with `__`, linking libraries and pkg-config.
- **Methods on C structs:** an impl block can attach to a struct from a header, named by its typedef or by its tag, and `compose` can take one (any module may implement a trait for a C struct, `std::ops` traits included, since a C struct belongs to no module):

```cove
impl FILE {
    void line(const char *text) {
        fputs(text, self);
        fputc('\n', self);
    }
}

stdout.line("hello");    // calls FILE's method: stdout is a FILE *
```

- **Documenting C names:** a module that imports a header can give its names your own text, which hover, completion and the API reference then show in place of the header's comment. Write a doc comment, then `[[doc(…)]];` naming them ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)):

```cove
import c "kit.h";

export c "kit.h";

/**
 * Doubles `x`.
 *
 * Parameters:
 * - `x`: the number.
 *
 * Returns:
 * - `int`: twice `x`.
 *
 * Cost:
 * One addition.
 *
 * See: kit.h.
 */
[[doc(kit_twice)]];
```

- **The C standard library:** `import std::libc;` imports the common headers (`stdio.h`, `stdlib.h`, `string.h`, `math.h` and the rest listed on [its page](../std/libc.md)) and links `libm`. Write it in each module that calls libc. For fewer names, import a topic instead, such as `import std::libc::io;` for `stdio.h` or `import std::libc::string;` for `string.h`; its names are then also reachable as `io::printf`.
- **Variadic functions:** name the variable arguments, and Cove calls `va_start` and `va_end` for you. Inside, `args` is a `va_list`, which `vprintf` takes and `va_arg` reads, and `...args` as the last argument passes it on to another Cove function that names its own:

```cove
// tagged.cove
import std::io;

/**
 * `printf` with a prefix.
 *
 * Parameters:
 * - `tag`: the prefix, written in brackets.
 * - `fmt`: the format, as `printf` reads it.
 * - `...args`: the arguments after `fmt`.
 *
 * Returns:
 * - `io::Error`: the failure of the formatted write, or success.
 */
[[gnu::format(printf, 2, 3)]] io::Error tagged(const char *tag, const char *fmt, ...args) {
    stdout.printf("[%s] ", tag);

    return stdout.printf(fmt, ...args);    // forwards args to std::io's printf
}
```

Forwarding does not copy `args`, so to pass it on twice, forward a `va_copy` the first time. A function with plain `...` stays C. With `gnu::format`, as here, Cove checks each call's arguments against its format, as it does for `io::printf` and C's `printf`: a wrong type, a missing argument or an unused one is an error. Cove warns about a function that passes its format on without the attribute, and tells you what to write. `%s` also takes a `Str`, a `String` or another string type, which Cove passes as `%.*s` with its length, and `%.3s` prints at most three bytes of one.

- **Calling Cove from C:** every module gets a generated C header; [From C to Cove](../from-c/calling-cove-from-c.md) shows how C calls it, and how `[[export]]` gives a function a C name of your choice.
- **Porting C code:** most C pastes in unchanged; [From C to Cove](../from-c/c-that-cove-rejects.md) lists the exceptions.

Next: [Input, output and text](input-output-and-text.md)
