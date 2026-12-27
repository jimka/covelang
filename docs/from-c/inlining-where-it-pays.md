# Inlining where it pays

`[[inline]]` forces the calls of one statement ([spec 7.5](../spec/7-5-inlining.md)). Measure with your C compiler before keeping one, since a forced call can also make code larger and slower.

**Force the fast path, not the growth path.** Mark the call every element takes, such as `push`, and leave the rare one inside it, such as `reserve`, to the compiler. clang often inlines such calls unasked; the mark makes sure of it.

```cove
// fill.cove
import std::list { List };

list::Error fill_squares(List<int> *out, int n) {
    for (int i = 0; i < n; i++) {
        [[inline]] list::Error pushed = out.push(i * i);    // forced: push, but not the reserve inside it

        if (pushed.failed()) {
            return pushed;
        }
    }

    return (list::Error){};
}

int main() {
    List<int> squares = {};

    if (fill_squares(&squares, 100).failed()) {
        return 1;
    }

    squares.free();

    return 0;
}
```

`[[inline]]` marks a declaration, an expression statement or a `return`, not an `if`, so give the result a name first. It forces every call written in its statement: `[[inline]] bool bad = v.push(next()).failed();` forces `next` and `failed` too.

**Split off a recursion's base case.** Put the test and the base case in one function and the recursive work in a second, and mark only the second one's calls of the first:

```cove
// build_tree.cove
struct Node {
    Node *left;
    Node *right;
}

Node *branch(Node **next, int depth) {
    Node *node = (*next)++;
    [[inline]] node.left = build(next, depth - 1);     // forced: the test and the leaf
    [[inline]] node.right = build(next, depth - 1);

    return node;
}

Node *build(Node **next, int depth) {
    if (depth == 0) {
        Node *leaf = (*next)++;
        leaf.left = nullptr;
        leaf.right = nullptr;

        return leaf;
    }

    return branch(next, depth);    // not marked: the recursion needs one real call
}

int main() {
    Node nodes[15];    // a tree of depth 3
    Node *next = nodes;

    return build(&next, 3) == nodes ? 0 : 1;
}
```

A leaf then costs no call, only the test and its work. That helps when the calls for leaves are much of the work, as in building a tree, and little when the compiler already removes them, as it can in a plain traversal. The same split works for generic functions. A function cannot force a call of itself, and a cycle of only forced calls cannot be inlined.
