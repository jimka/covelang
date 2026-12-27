# Structs and methods

An `impl` block attaches functions to a struct. Add one to `geo.cove`:

```cove
impl Vec2 {
    static Vec2 new(float x, float y) {
        return (Vec2){ x, y };
    }

    float length() const {
        return sqrtf(self.x * self.x + self.y * self.y);
    }

    [[discardable]] Vec2 *scale(float k) {
        self.x *= k;
        self.y *= k;

        return self;
    }
}
```

- **Methods get `self` for free.** Inside `scale`, `self` is a `Vec2 *` pointing at the receiver. You never declare it.
- **`const` after the parameter list** makes `self` a `const Vec2 *`: `length` only reads the vector, so it can be called on a `const Vec2`, and calling `scale` on one is an error.
- **`static` means no `self`.** `new` is a static function, called on the type rather than a value. (Inside an impl, `static` does not mean private.)
- **`[[discardable]]`** lets callers ignore `scale`'s return value, which exists only for chaining. [Return values](return-values.md) explains why that matters.

Calling them:

```cove
Vec2 v = Vec2::new(3, 4);       // Vec2__new(3, 4)
float len = v.length();         // Vec2__length(&v)          5.0
v.scale(2);                     // Vec2__scale(&v, 2)
v.scale(2).scale(0.25f);        // chains: scale returns Vec2 *
float l2 = Vec2::new(1, 1).length();    // a temporary is made for you
```

The comments show what each line compiles to. A method call is just a C function call with the receiver's address passed first.

## Default and named arguments

A parameter can have a default, which a call that leaves the argument out passes:

```cove
int indent(int depth, int width = 8, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int a = indent(2);        // indent(2, 8, false)      16
int b = indent(2, 3);     // indent(2, 3, false)      6
```

Any parameter can have one, and a call fills the parameters in order, so the ones you leave out come after the last argument you write. A default is a constant, checked where you declare it ([spec 7.15](../spec/7-15-default-arguments.md)). std's allocator parameters default to `nullptr`, the heap, so `String::from("name")` needs no allocator argument.

An argument can also name its parameter, which skips the defaults before it:

```cove
indent(2, .tabs = true);   // indent(2, 8, true)
sort::sort_stable_with<Person>(people, n, .compare = by_name);
```

Named arguments come after the positional ones, in the order the parameters are declared ([spec 7.16](../spec/7-16-named-arguments.md)).

## Dot works on pointers

In Cove you can use `.` on pointers as well as values; the compiler dereferences for you. That is why `self.x` works above even though `self` is a pointer. It also tidies up pointer-heavy code:

```cove
struct Node {
    int value;
    struct Node *next;
}

int sum(Node *n) {
    int total = 0;

    for (; n; n = n.next) {    // n->next
        total += n.value;      // n->value
    }

    return total;
}
```

It works through any number of pointer levels, and for method calls too: `p.length()` on a `Vec2 *p` passes `p` straight through without copying. `->` still works if you prefer it, and existing C code using it compiles unchanged. Like `->`, auto-deref does no null checks.

## Null-safe access

`?.` is `.` with a null test at every pointer it goes through, and `??` gives a fallback for a null pointer:

```cove
const char *title(Doc *doc) {
    return doc?.meta?.title ?? "untitled";    // "untitled" if doc, doc->meta or the title is null
}

int pages(Doc *doc) {
    return doc?.meta?.pages ?? 0;            // an int needs a default
}

void finish(Doc *doc) {
    int *count = &doc?.meta?.pages;          // the address, or null
    doc?.close();                            // calls close only when doc is not null
}
```

- When a test fails, the rest of the chain is skipped, call arguments included. Parentheses end a chain.
- `.` still never tests: `doc?.meta.title` tests `doc` but not `meta`.
- A chain that gives an `int` needs `??` or `&`: `int n = doc?.meta?.pages;` is an error, because there is no `int` to give when a test fails.

Each tested value is stored once in a temporary, so a call in the chain runs once, and the C is the `if` you would have written. The rules are in [spec 4.4](../spec/4-member-access-and-auto-deref.md#44-null-safe-access).

Next: [Traits and extension methods](traits-and-extension-methods.md)
