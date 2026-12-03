# Declarators

One declarator per declaration (`int a, b;` is rejected); at block scope a `,` before a type and name starts a destructuring.

## Decisions

One declarator per declaration: C declaration lists (`int a, b;`, `float x, y;` members, `for (int i = 0, j = n; …)`, `typedef int A, *B;`) are rejected at the `,` (spec 7.3). Parameter, enumerator and initializer lists are unaffected. At block scope, a `,` before another type and name, or `_`, starts a destructuring declaration (`int n, Error e = f();`, spec 6.3).

One declaration per name and no parentheses around a name (user decision, 2026-12-03, supported-c.md): a declarator's name in parentheses, `int (x);`, and a second file-scope declaration of a function or variable, a prototype before its definition included, are errors (spec 7.1).
