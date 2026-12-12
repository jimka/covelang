# Dot through pointers

`.` works on a value and on a pointer to it, at any depth of pointers. `->` keeps its C meaning. Rules: [spec 4](../spec/4-member-access-and-auto-deref.md).

```cove
// pointers.cove
struct Node {
    int value;
    struct Node *next;
}

int second(Node **head) {
    return head.next.value;
}
```
```c
// generated C, abridged
int pointers__second(struct pointers__Node **head) {
    return (*head)->next->value;
}
```

**Why.** In C the operator you write depends on whether you hold a value or a pointer. Changing a variable's type then means rewriting every access to it. The compiler knows the type, so it can pick `.` or `->` for you. That also lets `self.x` in a method read like `v.x` on a value. Any depth works because C code often has `Node **`. A rule that stopped at one level would give you an error message for something the compiler can see how to fix. The type `.` reads is the one C gives the operand, so `?:` and `_Generic` are typed as C types them. `c ? p : NULL` is `p`'s type because `NULL` is a null pointer constant, which the C compiler itself tells for a macro. A `_Generic` selection is the association C selects, and an lvalue when that one is.

**Cost.** None. The generated C has the `*` and `->` you would have written.

**Not chosen.**

- Letting an array decay for `.`, so that `arr.x` means `arr[0].x`: a future `arr.m()` should mean a method on the array, not on its first element, so `arr.x` is an error.
- Counting any `void *` branch of `?:` as `NULL`, and any integer as a null pointer: `(c ? p : vp).x` would print `->x` on a `void *`, which only the C compiler would report.
- Refusing a method call on a `_Generic` selection: with the selection known, a selected lvalue passes its address and anything else is copied, like any receiver.
- A null check on each dereference: it would add code C does not have. So `p.x` on a null `p` is undefined behaviour, as `p->x` is ([spec 4.3](../spec/4-member-access-and-auto-deref.md#43-null-pointers)). `?.` adds the checks where you ask for them ([Null-safe access](null-safe-access.md)).
