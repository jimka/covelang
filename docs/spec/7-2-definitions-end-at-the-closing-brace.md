# 7.2 Definitions end at the closing brace

`struct`, `union`, `enum`, `impl` and `trait` definitions end at their closing `}`. No semicolon is needed.

```cove
struct Point {
    float x;
    float y;
}

Point origin;
```

- A `;` after the `}` is still accepted and ignored, so existing C definitions keep parsing.
- A named struct, union or enum definition may not be followed by declarators. `struct A { int x; } a;` is an error; declare `a` separately. Without this rule, a definition followed by `a = foo();` on the next line would be ambiguous, since in C that is a declaration of `a` with an initializer.
- Unnamed struct and union types keep C syntax, including the `;`, because the definition is part of an enclosing declaration. This covers `typedef struct { … } Name;`, variables such as `struct { int x; int y; } origin;`, and anonymous members such as `union { int i; float f; };` inside another struct.
- Statements still end with `;`.
