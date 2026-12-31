# 7.6 Named variadic parameters

A function may name its variable arguments, `...args` in place of the final `...`. In the body, `args` is a `va_list` that Cove has started with `va_start` and ends with `va_end` when the function returns. The body passes it on or reads it with `va_arg`, and a call whose last argument is `...args` forwards it to another such function:

```cove
// log.cove
import c "stdio.h";
import c "stdarg.h";

[[gnu::format(printf, 2, 3)]] int say(const char *tag, const char *fmt, ...args) {
    printf("[%s] ", tag);

    return vprintf(fmt, args);
}

int sum(int count, ...args) {
    int total = 0;

    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }

    return total;
}

[[gnu::format(printf, 1, 2)]] int warn(const char *fmt, ...args) {
    return say("warning", fmt, ...args);      // forwards args
}
```

- `...name` may end the parameter list of any function declarator. Only a function definition gives it meaning; in a declaration, a trait's included, the name has no effect, as a parameter name in a prototype has none. Plain `...` keeps its C meaning.
- Every parameter before `...name` must have a name.
- `args` is a parameter of type `va_list`, as in the definition of `vprintf`, so the body does not call `va_start` or `va_end` on it. It is the target's `va_list` whether or not the module imports `stdarg.h`, so `va_arg(args, Node *).next` is `va_arg(args, Node *)->next` (4.1). Where `va_list` is an array type, as on x86-64, `&args` is therefore not a `va_list *`; copy `args` with `va_copy` first. `va_arg` and `va_copy` come from `stdarg.h`, which the module imports like any header (2.4).
- **Forwarding:** a call whose last argument is `...e`, where `e` is a `va_list`, passes `e` in place of variable arguments, after exactly the parameters before the callee's `...name`. `e` may be the function's own `args`, a copy made with `va_copy`, or a `va_list` a function with plain `...` started itself. The callee must be a Cove function whose definition has a named variadic parameter, called in any form of 3.4. A function with plain `...`, a C function, a macro or a function pointer is an error.
- Forwarding passes `e` as C passes a `va_list` to `vprintf`, without a copy, so once the callee has read from it, `e` may only be ended (C23 7.16). To forward the same arguments twice, forward a copy first:

    ```cove
    va_list copy;
    va_copy(copy, args);
    int once = sum(count, ...copy);
    va_end(copy);
    int twice = once + sum(count, ...args);
    ```

- A forwarding call is a call of the function: its result is must-use unless the function is `[[discardable]]` (6.1), and a function with a return type list forwards in the positions of 6.4, such as `return pair(n, ...args);`.
- A call without `...e`, and `&f`, reach `f` itself, an ordinary variadic C function, so function pointers and C callers work unchanged.
- `inline` on such a function makes no copy (7.5), since C compilers do not inline a function that calls `va_start`. `[[inline]]` reports a call of one, forwarding or not, as one that takes a variable number of arguments (section 9).

The function becomes a wrapper of a second function, its **va_list variant**, named after its symbol (3.6) with `__va__` appended (7.4), which takes its parameters and then `[[maybe_unused]] va_list args`, since a body need not read it, and holds its body. In module `log`, `say` lowers to

```c
int log__say(const char *tag, const char *fmt, ...) { va_list args; va_start(args, fmt); int cove_r__ = log__say__va__(tag, fmt, args); va_end(args); return cove_r__; }
int log__say__va__(const char *tag, const char *fmt, [[maybe_unused]] va_list args) {
    printf("[%s] ", tag);
    return vprintf(fmt, args);
}
```

and `say("warning", fmt, ...args)` to `log__say__va__("warning", fmt, args)`. The wrapper's temporary has the function's return type as written; a `void` function's wrapper calls the variant as a statement. With no parameter before `...args`, the wrapper calls `va_start(args, 0)`, since C23 reads only its first argument (C23 7.16.1.4). The variant's prototype follows the function's, in the module's header, or in its `.c` file for a `static` function, after `#include <stdarg.h>`. The variant gets the function's attributes, except `deprecated` and `gnu::sentinel`, however spelled, which stay on the function, so the C compiler checks neither on a forwarding call, and `gnu::format(printf, 2, 3)`, also spelled `__format__`, which becomes `gnu::format(printf, 2, 0)`, the form for a function that takes a `va_list`. C code may call the variant with a `va_list` of its own.

Why the lowering is C23-equivalent: the wrapper invokes `va_start` and `va_end` in the same function, as C23 7.16.1 requires, and a `va_list` may be passed to another function, which reads the variable arguments with `va_arg` in order (C23 7.16). The variant's result initializes a temporary of the same type, so no conversion happens, and the wrapper returns it. A forwarding call passes its other arguments to the variant's parameters, which are the function's, so they convert as in a call of the function (C23 6.5.3.3).

## Formats

A call whose callee takes a `printf` or `scanf` format is checked against it. The callee is one of these:

- a Cove function or method declared with `[[gnu::format(printf, f, a)]]`, also spelled `__format__`, where `f` is the number of the format's parameter and `a` that of its first argument, a method's hidden `self` being number 1;
- a C function with `...` that clang knows to take a format, as `fprintf`, when its last named parameter points to `char`. A function-like macro may implement the function under its name, as glibc's `printf` with `_FORTIFY_SOURCE`. It counts as the function when its `...` starts at the format.

A call through a function pointer or by any other function-like macro is the C compiler's to check. So is a call that leaves the format, or an argument the format describes, to a default (7.15), and one of a C function that takes a struct or union by value before its format. For any other call, each of these is an error, at the argument or the conversion it is about:

- an argument of a type that its conversion does not take, as clang's `-Wformat` judges it, the `int` of a `*` for a width or a precision included. `%d` does not take a `size_t`. `%s` takes a `char *`, or a value of a string type as below;
- a conversion without an argument;
- an argument that no conversion uses, which C evaluates and ignores (C23 7.23.6.1);
- a conversion that clang does not know or calls undefined.

```cove
io::printf("%zu\n", count);                       // count is a size_t
io::printf("%s\n", name);                         // name is a Str
io::printf("%d\n", count);                        // error: '%d' takes 'int'
io::printf("%d\n", 1, 2);                         // error: no conversion uses the 2
```

- **Known formats:** the format is known when it is a string literal, a concatenation with macros such as `"%" PRId64` included, or a `?:` whose branches are both known. Each branch is checked.
- **Any other format,** as one in a variable, is allowed. Its arguments are not judged, except that a struct, a union, a vector or a matrix is an error, since no conversion takes one.
- **Forwarding:** in a call that ends in `...args`, or of a function whose `a` is 0, only the format's own text is checked.
- **Type parameters:** where the type of an argument depends on a type parameter, each copy is checked with its own types (8.4), so a generic function that nothing calls reports nothing.
- **Types Cove cannot tell:** an argument of such a type (2.4) is the C compiler's to check, with a warning that says so. The other arguments of the call are checked as in any call. A bit-field of a type wider than `int` is such an argument, since its width decides whether C promotes it to `int`. In a call that each copy checks, Cove gives no warning.

### Functions that pass a format on

Without `gnu::format`, Cove does not check the calls of a function that passes its format on. Cove warns about such a function, names the attribute to write, and notes the call that passes the format on:

```text
main.cove:4:6: warning: Cove does not check calls of 'warn' against 'format', which it passes on with its arguments as the format of 'io::printf'; declare it '[[gnu::format(printf, 1, 2)]]' (spec 7.6)
main.cove:5:15: note: the format is passed on here
```

The warning is given where all of these hold:

- The body has a call of a function with a `printf` or `scanf` format, and passes that function a `va_list`. The `va_list` is the last argument. The callee is a Cove function with `gnu::format`, or a C function that clang knows to take a format, as `vprintf`, whose last parameter is the `va_list` and the one before it the format.
- The call's format is a parameter of the function, passed by its name.
- The body does not change that parameter, and has no macro that names or may change it. Cove does not see a macro that pastes the name of the parameter or of a `va_list` together with `##`.
- The body uses its `va_list`s only in calls that pass them on with this format, in `va_start`, `va_copy` and `va_end`, and in a cast to `void`. Any other use, as by `va_arg`, by `&`, or by a call with another format, may read arguments that this format does not describe. So may a macro that stands for `va_arg` or `va_start` under another name.
- For a trait's function, every impl that passes its format on needs the same attribute, and every other impl leaves its arguments alone, as one with an empty body does.

The third number of the attribute depends on the function:

| The function's arguments | Third number |
| --- | --- |
| `...args`, or `...` with `va_start` | the number of the first variable argument |
| a parameter of type `va_list` | 0 |
| both, and it passes on the parameter | no warning |

- **Traits:** calls of a trait's function are checked by the trait's declaration, so the warning stands there, and the attribute goes there. An attribute on the impl's function alone checks no call.
- **Wrappers of wrappers:** a function that passes its format on to a function of this kind is told once that one has the attribute. A call of the function itself, or of the trait's own function by an impl, counts as if it had the attribute already.
- **Calls that stay unchecked:** if a function's callers may pass a text that is no format, copy the parameter to a variable, `const char *text = format;`, and pass that on. Cove then gives no warning.

### A `Str` under `%s`

In a known format of `printf`'s kind, `%s` takes a `Str` of `std::string` and a value of any other string type (8.8), such as a `String`, a `std::text::utf8::Utf8` or a type of your own that implements `AsStr`. The value goes as its `Str` view, as it does to a parameter declared `Str` (7.7).

These arguments are evaluated first, from left to right, each once, and then the others. The conversion then prints the text's bytes as `%.*s` does, so C's functions stop at a zero byte inside the text.

| In the format | In the C | |
| --- | --- | --- |
| `%s` | `%.*s` | |
| `%-10s`, `%*s` | `%-10.*s`, `%*.*s` | flags and a width stay |
| `%.3s`, `%-8.3s` | `%.*s`, `%-8.*s` | at most three bytes of the text |
| `%.s` | `%.*s` | no bytes, as in C |
| `c ? "%s\n" : "[%5s]\n"` | `c ? "%.*s\n" : "[%5.*s]\n"` | each branch is rewritten |
| `c ? "%.2s\n" : "%s\n"` | | an error: one length goes to both branches, so they must cut alike |
| `%.*s`, `%1$s` | | an error: no `*` as the precision and no argument number |
| `%ls`, `%d` | | an error: they take a `wchar_t *` and an `int` |

- **A precision** is the most bytes to print, as for a C string, and may cut a UTF-8 character in two. One that does not fit an `int` cuts nothing.
- **Where:** the value is one of the arguments of the callee's `...`, and the call is in a function body. Anywhere else it is an error, as it is under a `scanf` format and under a format that is not known. A call that Cove does not check, as one through a function pointer or of a function without `gnu::format`, passes the struct as it is, which `%s` prints wrongly. Cove warns about most such functions, as above.
- **The conversion stands whole in one literal,** and is itself written without an escape: `"%-10" "s"` and `"\x25s"` with a `Str` or a `String` are errors.
- **Other string types:** the value becomes `x.as_str()`, a call of the `as_str` of its impl of `AsStr`. The impl must be in scope as a method's (3.5), or the argument is the error it is for a `Str` parameter.
- **Numbers and pointers** keep their C meaning under every conversion, also where their type implements `AsStr`: `%s` prints a `const char *` as a C string and is an error for a `long`. A pointer to a string type is an error; write `*p`.
- **Nothing is freed.** A `String` that a call returns prints, but its memory leaks unless you keep the value in a variable and free it. An argument that changes or frees a `String` printed by the same call leaves its view invalid.
- **Type parameters:** in a generic function, each copy passes the argument by its own type: `io::printf("%s\n", x)` takes a `Str` in one copy, a `String` in the next and a `const char *` in another. An impl of `AsStr` for a type that a type parameter decides need not be in scope in the generic's module, as for a bound's method (8.7).

`io::printf("%s: %d\n", name, count)` with a `Str name` lowers to

```c
[[maybe_unused]] struct std__string__Str cove_n8_15_1__;
(cove_n8_15_1__ = name, std__io__printf("%.*s: %d\n", (int)(cove_n8_15_1__.len < __INT_MAX__ ? cove_n8_15_1__.len : __INT_MAX__), cove_n8_15_1__.data, count));
```

The temporary is declared as those of 7.4 are, and its last number is the argument's index in the call. A text longer than `INT_MAX` is cut to that length. With a precision, its number takes the place of `__INT_MAX__`. Another string type's value is assigned as its view, so `io::printf("%.3s\n", s)` with a `String s` lowers to

```c
[[maybe_unused]] struct std__string__Str cove_n9_15_1__;
(cove_n9_15_1__ = std__string__String__std__string__AsStr__as_str__inline__(&s), std__io__printf("%.*s\n", (int)(cove_n9_15_1__.len < 3 ? cove_n9_15_1__.len : 3), cove_n9_15_1__.data));
```

Why the lowering is C23-equivalent: the comma operator evaluates the assignments before the call (C23 6.5.18), and C leaves the order of a call's arguments open (C23 6.5.3.3), so this order is one it allows. `%.*s` takes an `int` and a pointer to characters, and writes at most that many bytes, so the text needs no zero byte at its end (C23 7.23.6.1). Each expression is evaluated once, by the assignment, so another argument that changes the variable does not change the text.
