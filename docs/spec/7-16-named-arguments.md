# 7.16 Named arguments

An argument may name its parameter, written `.name = value`. A named argument may leave out the parameters with a default before it (7.15).

```cove
// named.cove
import std::io;

int indent(int depth, int width = 8, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int main() {
    io::printf("%d %d %d\n", indent(2, .tabs = true), indent(.depth = 3), indent(1, .width = 4));

    return 0;
}
```

It prints `2 24 4`.

**Order.** Positional arguments come first, then named ones, in the order the parameters are declared, each parameter once. An argument after a named one that is not named, `...e` included (7.6), is an error: `a positional argument cannot follow a named one; name it, or move it before them (spec 7.16)`. With `indent` as above, these calls are errors:

| Call | Error |
| --- | --- |
| `indent(2, .depht = 1)` | `'indent' has no parameter 'depht' (spec 7.16)`, with the note `'indent' is declared here` |
| `indent(2, .depth = 3)` | `'indent' is given 'depth' twice (spec 7.16)` |
| `indent(2, .tabs = true, .width = 3)` | `'width' comes before 'tabs' among the parameters of 'indent', so its argument goes first (spec 7.16)` |

Each parameter left out needs a default, as in 7.15. With `int gap(int a = 10, int b)`, `gap(.b = 2)` leaves `a` out and passes 10. With `int pad(int left = 0, int width, int fill = 32)`, `pad(.fill = 1)` is the error `this call of 'pad' leaves out 'width', which has no default (spec 7.15)`. A call with a named argument that passes too few gets this error in place of 7.15's count error, so with `int mix(int a, int b, int c)`, `mix(1, .c = 3)` is `this call of 'mix' leaves out 'b', which has no default (spec 7.15)`. The error of an `[[exact]]` parameter (7.13) names a named argument as it is written, as in `argument '.b' of 'same'`.

**Which calls.** A call takes names when Cove knows the declaration of the function it calls: a function declared at file scope, in an impl or in a trait. These are the calls by name of 7.15, `f(…)`, `(f)(…)`, `T::f(…)`, `x.m(…)`, `f<int>(…)` and a call of a promoted method (5.3), and two calls of a trait's function, `Tr::m(p, …)` and a call through a bound (8.7).

- A call of a trait impl's function names the trait's parameters, whatever the impl calls them. With `trait Scale { int scaled(int factor) const; }` and an impl whose parameter is `k`, the call is `b.scaled(.factor = 2)`.
- `self` is a keyword and is never named: `b.grow(.self = &b)` is the error `expected a parameter's name, found 'self'`.
- A C function, a call through a pointer and any other callee take no names, since their types carry none and a C function's names may differ between its declarations: `'fp' takes no named arguments: only a call by name of a function Cove declares at file scope, in an impl or in a trait has the parameter names they need (spec 7.16)`.
- A function-like macro's arguments are C's (2.4), so `.x = 1` there means what C's preprocessor makes of it.

**Names are API.** Every parameter of a Cove function can be named, so renaming one can break its callers.

**Lowering.** The C call passes the arguments in the order of the parameters, each default left out in its place (7.15). In module `named`:

| Cove | Generated C |
| --- | --- |
| `indent(2, .tabs = true)` | `named__indent(2, 8, true)` |
| `indent(.depth = 3)` | `named__indent(3, 8, false)` |
