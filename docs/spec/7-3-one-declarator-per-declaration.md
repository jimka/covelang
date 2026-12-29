# 7.3 One declarator per declaration

A declaration declares at most one name. C's declaration lists, where several comma-separated declarators share one set of specifiers, are an error.

```cove
int a, b;                          // error
int a;
int b;

struct Point {
    float x;    // not float x, y;
    float y;
}
```

- The rule applies wherever C allows a declaration list: file and block scope, the first clause of a `for`, typedefs (`typedef int A, *B;`), function declarations (`int f(void), g(void);`), and struct and union members, bit-fields included.
- In a `for` loop, declare the second variable before the loop: `for (int i = 0, j = n; …)` becomes `int j = n;` followed by `for (int i = 0; …)`. The comma operator is not affected, so `for (i = 0, j = n; i < j; i++, j--)` still works.
- At block scope, a `,` followed by another type and name, or by `_`, starts a destructuring declaration instead (6.3). With `e` declared before, `int b, e = f();` is still an error; to declare only `b` and assign both values of `f()`, write `int b;` and then `b, e = f();`, as the message says.
- Lists that are not declaration lists stay: parameter lists, enumerator lists, initializer lists, attribute lists and `_Generic` associations.
- Declarations in imported C headers are C and keep their lists (2.4). Macro bodies are C too: a `#define` whose expansion holds a declaration list is not checked.
- One name per declaration keeps a declaration's type in one place. In C, `int *a, b;` declares a pointer and an `int`.
