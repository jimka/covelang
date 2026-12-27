# Documenting modules and types

## What a type parameter's item says

An item says what the type stands for in this declaration, and what the caller chooses with it. Hover shows the item
alone, wherever the type parameter is used, so it reads without the rest of the comment.

| Say | Do not say |
| --- | --- |
| The role: "a slot: an `Entry` in a map, the key in a set" | "the type `T`", "a type parameter" |
| What the type must be when no bound says it: "an element, whose size must not be 0" | The bounds, which the signature shows |
| A default with what it means: "`uint32_t`, its default, for 4 bytes" | The default alone |
| What is read from a type that carries a number: "a type whose size in bytes is the number of inline elements, such as `Cap4`" | |
| Where a type that a bound decides comes from: "the form that a key is looked up by, `K` itself without an `ops::Key` impl" | |

Where no bound can state what the type must be, the body states it too: the function that relies on it starts with a
`static_assert`, such as `static_assert(sizeof(T) > 0, "an element's size must not be 0");`. Cove reports one that fails
at the use, where it can tell ([spec 8.4](../spec/8-generics.md#84-checking-generic-bodies)).

## Modules, types and traits

- **A module's doc comment** opens the file, after the license header and before any `//` notes. It is the first
  `/** … */` comment before the first import, export line or declaration. Its parts, a blank comment line between
  them:
    1. A description of at most 60 words: what the module is for, and its main types and functions as code spans.
    2. `Example:`, a label line followed directly by a fenced `cove` block of at most 12 lines.
    3. `See:` links to the module's guide and API pages, by their site addresses, since a relative link means nothing
       in hover. A new module's API page counts before `make api-docs` first writes it.
- The guide page keeps the long form, read from start to end. The module doc comment is the short form, for a
  glance. A target file has a module doc comment of its own: one sentence on what it adds, and the same `See:` links.
- A program's modules may have a module doc comment; a library's must.
- **A struct's, union's or enum's doc comment** describes the type: what a value represents, its zero value, who
  owns what it points to and for how long, and the rules between its fields. A generic struct's `Type parameters:`
  section comes next, with an item for each, as a function's does. `Example:` and `See:` sections follow. A
  library's public type has an `Example:`: a struct's or union's makes a value, uses it and frees it, and an enum's
  passes or tests a value.
- **A variable's doc comment** is laid out as a type's. A library's public variable has an `Example:` with one typical
  use. A typedef has one where its use is not obvious, which its author judges.
- A type's doc comment never lists the members. Each member has its own comment, so a list by hand would say each
  thing twice and drift from the declaration. The editor and the API reference generate the list from the members'
  comments, as below.
- **A trait's doc comment** says what a type that implements the trait promises, and who calls its functions. A generic
  trait's has a `Type parameters:` section next, as a struct's. Then
  `Example:` shows a short impl, as `Classify`'s does in [the example module](a-module-written-by-these-rules.md). Do
  not list the types that implement it: the API reference lists them.
- **A generic impl's doc comment** stands directly above it. In a library, an impl has one only when no other
  declaration describes one of its type parameters: not the struct it is on, nor the trait it implements or bounds the
  parameter with. `impl<T: ops::Float> T<3>` is such an impl. The comment is a description, then `Type parameters:`
  with those parameters.
- **A function of a trait impl** has no doc comment, unless the impl deviates from or adds to the trait function's
  documentation. Its doc comment then says only that, as `Str`'s `classify` does in the example module. It uses the
  function layout's sections only for the parameters, results and cost it has something to say about: a `Cost:` where
  its cost differs from what the trait function's `Cost:` says.
- Hover, completion and the API reference show the trait function's doc comment for such a function, after its own
  when it has one.

Hover on `Tally` shows:

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│ struct Tally                                                                                             │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────┘
Counts of bytes by class. The zero `Tally`, `{}`, has counted nothing. It owns no memory, so it needs no cleanup,
and a copy counts on by itself. `total` is always the sum of `counts`.

Fields:
- `size_t counts[OTHER + 1]`: the bytes of each class, indexed by `Class`
- `size_t total`: the bytes of every class together
```

For an enum, the list is "Values:", with each enumerator's name and value, then its comment. Neither list shows a
member whose name starts with `_`. For a typedef, the editor adds a vector's lanes and operators or a matrix's columns
and operators, and the impls in scope through it with their functions, so a typedef's doc comment lists none of them
either.
