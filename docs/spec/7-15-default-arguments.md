# 7.15 Default arguments

Any parameter of a function may have a default, written `T name = value`. A call by name that leaves the parameter out passes its default.

```cove
// defaults.cove
import std::io;

constexpr int TAB = 4;

int indent(int depth, int width = TAB * 2, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int main() {
    io::printf("%d %d %d\n", indent(2), indent(2, 3), indent(2, 3, true));

    return 0;
}
```

It prints `16 6 2`.

**Where.** Any parameter may have a default, also one before a parameter without a default. A default stands on a parameter of these functions:

- a function declared at file scope;
- a static function or a method of an inherent impl (3.2);
- a generic function or method (8.1, 8.6).

A default anywhere else is an error, with the message `a default is given only to a parameter of a function declared at file scope or in an inherent impl, and without '...'; …`. These places take none:

- a function with `...` or `...args` (7.6);
- a trait's function or a trait impl's function (3.3);
- a function pointer, a typedef of a function type and a type name;
- a block-scope declaration of a function.

**What.** A default is one of these constants:

- a literal, as written: an integer, floating, character or Boolean literal, under parentheses and unary `+` and `-`;
- a string literal whose pieces are all string literals, so no macro name such as `PRId64` (2.4);
- `nullptr`;
- an integer constant expression whose value Cove knows (7.13, Constants), such as `TAB * 2` or a macro of the module's C file.

Anything else, `sizeof` included, is an error: `the default of 'n' is no constant whose value Cove knows: …`. Where Cove cannot tell the constant's type, as with an enum whose underlying type it cannot tell (7.4), the reason follows `knows` in parentheses. An integer constant expression C gives no value, such as `INT_MAX + 1`, whose overflow is undefined, gets 7.13's error, which says why: `the default of 'n' has no value: …`. A string literal is a default only for a `Str` parameter (7.7) or a pointer to `const`, since writing to a literal is undefined. `int f(char *s = "x")` is an error.

**Checked once.** Cove checks a default where it is declared, as it checks the argument of an `[[exact]]` parameter (7.13), whether or not the parameter is marked. So `uint8_t b = 300`, `int *p = 0` and `float x = 0.1` are errors, each with 7.13's message, which names `the default of 'b'` and `its parameter`, and says `the default` where an argument's says `the argument`. A parameter whose type is a type parameter takes no constant (8.4), but `T *p = nullptr` takes `nullptr`.

**Calls.** These calls are calls by name: `f(…)`, `(f)(…)`, `T::f(…)`, `x.m(…)`, `f<int>(…)` and a call of a promoted method (5.3).

- A call by name passes from the number of the callee's parameters without a default up to all of them, `self` aside. Any other count is an error: `'indent' takes 1 to 3 arguments, but 4 were given`.
- The arguments take the parameters in order. Each parameter after the last argument must have a default. With `int gap(int a = 1, int b)`, `gap(5)` is the error `this call of 'gap' leaves out 'b', which has no default (spec 7.15)`, and a call passes `a` too: `gap(5, 6)`, or names `b`, leaving `a` out: `gap(.b = 6)` ([7.16](7-16-named-arguments.md)).
- A call through a pointer, `(*f)(…)` and `(&f)(…)` included, passes every argument, as the function's type carries no defaults.

**Lowering.** The function's definition, prototype and type do not change. The C call passes the default of each parameter left out. A literal prints as written. Any other integer constant prints as its value, so the caller's C file never names what it may not see, such as a static constant or a macro of the callee's module. In module `defaults`:

| Cove | Generated C |
| --- | --- |
| `indent(2)` | `defaults__indent(2, 8, false)` |
| `indent(2, 3)` | `defaults__indent(2, 3, false)` |

C callers of an `[[export]]` function pass every argument, and so does a mock's fake (7.9). Each build writes every caller's C anew from the default's current value, so a changed default reaches every call at the next build.
