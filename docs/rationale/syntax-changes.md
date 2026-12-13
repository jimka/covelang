# Syntax changes

Cove rejects a few C forms, so that the rest of Cove parses without guessing. Definitions end at `}`, a declaration declares one name, a tag you declare is a type name, and source files use LF line endings. Rules: [spec 7.1](../spec/7-1-supported-c.md), [7.2](../spec/7-2-definitions-end-at-the-closing-brace.md), [7.3](../spec/7-3-one-declarator-per-declaration.md).

```cove
// syntax.cove
struct Point {
    float x;
    float y;
}

Point origin;
```
```c
// generated C, abridged
struct syntax__Point {
    float x;
    float y;
};
struct syntax__Point syntax__origin;
```

**Why.** Each rule removes an ambiguity that Cove's other features would otherwise inherit.

- If `struct A { … } a;` were allowed, `struct A { … }` followed by `a = foo();` would read as a declaration.
- A `,` after a declarator is free for `int n, Error e = f();`. One name per declaration also ends `int *a, b;`, where `b` is not a pointer.
- A tag you declare is a type name, so `Node n;` works. But naming a tag, as in `struct stat st;`, does not make it one, so `stat(…)` still calls the function.
- Cove rejects CR bytes because the lexer has no use for them.
- The alignment of a parameter or a cast, which C23 forbids, is an error. Cove rejects the alignment of a compound literal, which C23 allows, rather than printing it. Keeping it would need two more fields on an expression, and a visit in each stage that reads the type of a compound literal. And clang rejects the result anyway.
- Cove rejected a `u8` literal while clang 18 was one of the compilers. clang 18 gives the elements of a `u8` string the type `char`, where C23 gives `char8_t`, an `unsigned char`. So the literal's type, and whether it converts to a `Str`, would have depended on the compiler. With clang 20 alone, which follows C23, a `u8` literal has C23's meaning.
- Cove rejects a member call that a function-like macro of a header replaces, such as `q.at(1)` with `#define at(i) v[i]`, because the preprocessor makes the call another member before C reads it, which the call does not show. `(q.at)(1)` calls a member that the macro hides, as in C. An object-like member macro, such as glibc's `st_mtime`, stays: it renames a member, the way C libraries keep old names.

**Cost.** None at run time. The cost is on porting: the rules reject some C, and [From C to Cove](../from-c.md#c-that-cove-rejects) shows the replacement for each form.

**Not chosen.**

- Making every tag a type name: after `struct stat st;`, the name `stat` would be a type name and the call `stat(…)` would no longer parse.
