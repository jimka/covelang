# 6. Return values

## 6.1 Must-use results

Every Cove function with a non-void return type behaves as if declared C23 `[[nodiscard]]`: a call whose result is ignored produces a warning.

```cove
int parse(const char *s);
[[discardable]] Counter *reset(Counter *c);

parse("42");          // warning: result of parse() is unused
(void)parse("42");    // fine: explicit discard
```

- `[[discardable]]` on a function or method opts it out. Typical uses are functions that return `self` for chaining.
- An operator trait's operator that calls an impl's function (8.8), `p + q;` with a struct operand or on two `T`, is checked as a call of that function; on a `T`, whose copy's function is unknown, it is always must-use, as a bound's method is (8.7).
- Casting a call to `void` discards its result explicitly, as in C.
- A result is ignored when the call's value is thrown away: the call is an expression statement or the first or third clause of a `for`, the left operand of a comma, or the right operand of a comma, a branch of `?:` or either operand of `??` whose own value is thrown away, or the call that ends a `?.` chain whose value is thrown away (4.4). Parentheses make no difference. Calls through function pointers are not checked, because the property belongs to the function, not to its type.
- Functions from imported C headers keep C semantics: they are must-use only if the header marks them `[[nodiscard]]` or `__attribute__((warn_unused_result))`. A function the header also defines as a macro is never must-use, since the macro is called.
- The check is done by the Cove frontend, so it does not depend on the C compiler or backend. `-Werror` makes it an error.

## 6.2 Multiple return values

A function may return several values. Its return type is a list of two or more types in parentheses:

```cove
struct Error {
    int code;
}

(int, Error) parse(const char *s) {
    if (s[0] < '0' || s[0] > '9') {
        return 0, (Error){ 1 };
    }

    return s[0] - '0', (Error){ 0 };
}
```

- A return type list is allowed on a function declared or defined at file scope, and on a function in an impl or trait, method or static, generic or not (8.1, 8.6). Specifiers such as `static` and `[[discardable]]` go before the list: `static (int, Error) parse(const char *s);`.
- Inside such a function, `return a, b;` returns one value per type, in order: the comma separates values instead of being the comma operator. Each value is converted to its type as if by assignment, as `return` converts to a function's return type (C23 6.8.7.5), so `return 1, 0;` in a function returning `(int, int *)` returns a null pointer. The values are evaluated left to right. To use the comma operator in a value, parenthesize it: `return (log(), n), err;`.
- `return g();` returns the values of a call whose function has the same return types. Types match as trait signatures match their results (3.3): top-level qualifiers are ignored. Any other `return` in such a function is an error, `return;` included.
- A block-scope declaration of such a function, a declarator for a pointer to one, and a typedef of one are errors (section 9).
- The element types follow C's rules for struct members, except that an array type written in the list is an error, since a returned value could not be copied out of an array field. Cove adds no other rule, and the C compiler reports a type that cannot be a member, including an array hidden behind a typedef.
- Trait conformance compares return type lists element by element (3.3).
- Each such function returns a struct of its own (7.4), so two functions with the same list of types return different C types. Cove has no tuple type, so the difference cannot be observed in Cove. C callers see the struct. Each copy of a generic function returns a struct of its own too (8.5).

## 6.3 Destructuring

A destructuring declaration or a destructuring assignment takes the values of a call apart. `_` discards a value.

```cove
int n, Error err = parse("7");     // declares n and err
n, err = parse("x");               // assigns both
_, Error last = parse("3");        // declares only last
int count, _ = parse("4");
int digits, Error _ = parse("5");    // a discard may name its type
```

- A destructuring declaration is a statement at block scope. Each element is a type and a name, `_`, or a type and `_`, a typed discard. Elements take no storage class, attributes, alignment or initializer. The one `=` follows the last element and is followed by the call.
- The call is evaluated first. Then each element is declared in order and initialized from its value, as if by its own declaration. A name is in scope from its element on, so a later element's type may use it: `int n, typeof(n) m = f();`. Names in the call refer to what was in scope before the statement.
- A destructuring assignment `a, b = f();` is an expression statement whose right operand is a call that returns several values. Each target is an expression C can assign to, or `_`; a swizzle of several lanes is not one (7.11). The call is evaluated first, then each target is assigned its value, left to right. When `f()` returns one value, `a, b = f();` keeps its C meaning.
- The number of elements or targets must equal the number of values.
- In both forms `_` always discards, even where a variable named `_` is in scope, and declares or assigns nothing. A typed discard `T _` converts its value to `T` as the element `T name` would, so a value that cannot initialize a `T` is an error, and then discards it; two in one block do not clash. Elsewhere `_` is an ordinary identifier: `int _ = 1;` and a parameter `int _` declare a variable named `_`. So where nothing declares `_`, `_ = f();` is an error, which says to write `(void)f();` (6.1) where `f` returns something.
- Neither form is allowed at file scope or in a clause of a `for`.

## 6.4 Where a multi-value call may appear

A call of a function with a return type list may only be:

- the call of a destructuring declaration or assignment (6.3),
- the value of `return` in a function with the same return types (6.2),
- an expression statement, `f();`, which warns that the result is unused (6.1),
- an expression statement cast to `void`, `(void)f();`.

Parentheses around the call make no difference. Anywhere else it is an error: in an initializer, an operand, an argument, a condition, any clause of a `for`, or a branch of `?:`. The same holds for method calls `x.m()` and the qualified forms `T::f()`, `T::Tr::f()` and `Tr::m(p)`. A destructuring uses the values, even when some are `_`, so it never warns.
