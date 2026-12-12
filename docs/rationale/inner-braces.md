# Inner braces

In a brace list, each nested struct, union, array or vector has its own braces. C's brace elision lets an item without braces start filling a nested aggregate. In Cove it is an error that names the member and shows its braces. Rules: [spec 5.5](../spec/5-composition.md#55-initializers).

```cove
// braces.cove
struct Entry {
    const char *key;
    int value;
}

struct Table {
    Entry first;
    int count;
}

Table table = { { "one", 1 }, 1 };
Table empty = {0};
```
```c
// generated C, abridged
struct braces__Table braces__table = {{"one", 1}, 1};
struct braces__Table braces__empty = {0};
```

Without the inner braces, `Table table = { "one", 1, 1 };` is an error that says to write `{ "one", 1 }` for `first`.

**Why.** With brace elision, where an item goes depends on counting the members of every nested type. So a member added to `Entry` silently moves every later item of every list that leaves out its braces. A reader has to do that counting, and so did the compiler. Following C's elision took four things:

- a stack of the objects being filled;
- a rule for a string literal that elision brought to a `Str`;
- a warning where a type Cove cannot see might start elision;
- an error for the hidden lane of a 3-lane vector.

With braces required, each item fills one member or element, which the text shows and the checker reads directly.

**Cost.** None at run time: the generated C is the same list with its braces. Porting C that leaves out braces means adding them. The error shows where, and which items go inside. `{0}` stays valid as C's zero initializer, and `{}` as C23's.

**Not chosen.**

- Following C's brace elision: the counting above, in every reader and in the checker.
- A warning, as gcc's `-Wmissing-braces`: the checker would still have to follow elision to place the items after it.
