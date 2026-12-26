# Macro calls

A call of a function-like macro is what the module's C file makes of it: a type, a statement, which may declare names, or a value of the type C gives it. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// with vec.h: struct vec_int { int n; };, #define VEC(T) struct vec_##T and #define FIRST(list) ((list)[0])
import c "vec.h";

int first_size(VEC(int) **lists) {
    VEC(int) *p = FIRST(lists);

    return p.n + FIRST(lists).n;
}
```
```c
// generated C, abridged, in module vec
int vec__first_size(VEC(int) **lists) {
    VEC(int) *p = FIRST(lists);
    return p->n + FIRST(lists)->n;
}
```

**Why.** libclang already preprocesses and types the module's C file. So Cove asks it what a call is, rather than guessing from the macro's tokens. Guessing went wrong: `VEC(int) *p` was read as a product, `DECLARE_COUNTER(hits);` left `hits` undeclared, and `.` on a macro's result could not auto-deref. A call that names a type is printed as written, since its arguments are C tokens that C pastes, as in `struct vec_##T`.

In a statement that declares, only the argument that spells a declared name is C tokens, as the role probes read it, since C looks up nothing in a name it declares. The other arguments are values. So `helper()` in `DECLARE_INIT(y, helper())` is the Cove function, lowered, and a typo there is an error.

What a call declares takes two questions, each asked where Cove knows enough for it. Parsing needs to know the names, since C cannot be parsed without knowing which names are types. So the first question asks which names the call declares, where they are visible, and which argument means which of them. Cove's own types are not known yet, so each argument is only the names it uses. Type checking then asks for the types, with a value of its Cove type for each argument. An argument that reads a declared name, as the second of `DECLARE_INIT(n, sizeof n)`, waits until that name has its type.
A value's type depends on the arguments. So each argument stands for a value of its Cove type, with a Cove struct defined as Cove prints it.

Where C cannot type a call that way, its type carries C's reason. Wherever a decision needs that type, a warning says that Cove cannot tell the type, and why, rather than printing a guess. Every other type that Cove cannot tell carries its own reason the same way: a C type it does not model as `_Float16`, a name only the C compiler knows, or an enum whose underlying type libclang does not give. What an operator computes from such a type passes the reason on, so one cause gets one warning. It is a warning, not an error, since C judges the code Cove prints there. An `[[exact]]` argument is an error, as its promise is one that C does not check.

A call whose expansion is a statement, as `FD_ZERO`'s `do … while (0)`, has no value, so its type is `void`. Cove reports it where a value is needed, which C would report only in the generated C. A question asks in a function whose parameter list ends in `...` exactly when the call's own function's does, so `va_start` reads as in the program. A question also writes the target's `va_list` as C spells it, so `va_arg` has its type argument's type.

A macro that expands to a brace list, as `IN6ADDR_LOOPBACK_INIT`, is no expression, so it has no type to ask for. There Cove asks the question that decides: does C take it as the initializer of an object of this type? An array's length asks another: is this call an integer constant expression, and what is its value? For that one, each constant argument is written as a constant, since a stand-in never is one.

```cove
import c "netinet/in.h";
import c "sys/socket.h";

void receive(void) {
    struct in6_addr loopback = IN6ADDR_LOOPBACK_INIT;
    char control[CMSG_SPACE(sizeof(int))];
}
```
```c
// the C of the two questions, abridged
struct in6_addr __cove_object__ = IN6ADDR_LOOPBACK_INIT;
__typeof__(char[(CMSG_SPACE(sizeof(int))) ? 1 : 1]) *__cove_constant__;  // a constant or a variable length
```

**Cost.** One parse of a module's C file per new question, with a precompiled preamble, so that the next question about that file costs less. The answers are kept in the answers cache, a file per module C file ([The C header cache](../build/compiling.md#the-c-header-cache)), until the module's list of headers changes, or a header that its C file reads changes. A macro whose replacement is one parenthesized group, as `MAX` and `assert`, is never asked about as a type. A statement's value is not asked for. A value question that C rejects asks two statement questions more, to tell a statement from an expression that ends in `;`.

**Not chosen.**

- Looking for a `{` in the macro's tokens: the macro may reach the brace through others, and a brace says nothing of whether the list fits the type.
- Expanding macros in Cove from their tokens: it repeats the preprocessor and meets the C library's reserved internals.
- Reading the types from the generated C after it is printed: printing needs them, for `.` and `->`.
- Lowering a type call's arguments as Cove: `VEC(Point)` would print `VEC(struct main__Point)`, which pastes to `struct vec_struct main__Point`.

## Loop macros

A macro that expands to a loop's head takes the statement after its call as the loop's body:

```cove
// with each.h: #define EACH(i, n) for (int i = 0; i < (n); i++)
import c "each.h";

int sum(int n) {
    int total = 0;

    EACH(i, n) {
        total += i;
    }

    return total;
}
```
```c
// generated C, abridged, in module each
int each__sum(int n) {
    int total = 0;
    EACH(i, n) {
        total += i;
    }
    return total;
}
```

C code hides loops in such macros, `LIST_FOREACH` of `<sys/queue.h>` among them, and a body cannot be passed as an argument without losing its lines and its checks. The question that asks for the names of a call ends in a `;`. libclang says which statement of the expansion that `;` is a part of. So the same question tells whether the call lacks a loop's body, and which names the body sees. Cove then treats the call and its body as any other loop. So a `defer` in the body runs in each round, and `i` has the type that the macro gives it.

A loop macro that is itself the body of an `if` or a loop is printed in braces. Without them, an `else` of Cove's would bind to an `if` inside the macro, and a macro that declares before its loop would leave the loop outside the `if`.

**Cost.** None: the question about a call's names is asked anyway, and the generated C is what is written.

**Not chosen.** A body after a macro that ends in `if (…)` or `switch (…)`. An `else` of Cove's after it would have to be matched with an `if` that only the expansion holds. A macro that already ends in `else` takes none.
