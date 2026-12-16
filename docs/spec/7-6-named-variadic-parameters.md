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
