# Inlining

`inline` on a function lets the compilers of its callers inline it. `[[inline]]` before a statement inlines every Cove call in it, an operator on a struct and a call of a generic too. In a generic, it inlines what each copy calls. Rules: [spec 7.5](../spec/7-5-inlining.md).

```cove
// fast.cove
inline int twice(int x) {
    return 2 * x;
}

T same<T>(T x) {
    return x;
}

int main() {
    [[inline]] int a = twice(same<int>(2));

    return twice(a) - 8;
}
```
```c
// generated C, abridged
[[maybe_unused]] static inline int fast__twice__inline__(int x) {
    return 2 * x;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__twice__always_inline__(int x) {
    return 2 * x;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__same__int__always_inline__(int x);
int main(void) {
    int a = fast__twice__always_inline__(fast__same__int__always_inline__(2));
    return fast__twice__inline__(a) - 8;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__same__int__always_inline__(int x) {
    return x;
}
```

In the next example, `a < b` calls the `compare` of `T`'s impl. The copy for `Version` forces that call, and in the copy for `int` the operator is C's own:

```cove
// smaller.cove
import std::ops;

struct Version {
    int major;
    int minor;
}

impl ops::Ord for Version {
    int compare(const Version *other) const {
        return self.major != other.major ? self.major - other.major : self.minor - other.minor;
    }
}

T smaller<T: ops::Ord>(T a, T b) {
    [[inline]] bool less = a < b;

    return less ? a : b;
}

int main() {
    Version old = { 1, 2 };
    Version new = { 1, 9 };

    return smaller<Version>(new, old).minor + smaller<int>(3, 1) - 3;    // 2 + 1 - 3 is 0
}
```
```c
// generated C, abridged: the two copies of smaller
static struct smaller__Version smaller__smaller__smaller__Version(struct smaller__Version a, struct smaller__Version b) {
    bool less = (smaller__Version__std__ops__Ord__compare__always_inline__(&a, &b) < 0);
    return less ? a : b;
}
static int smaller__smaller__int(int a, int b) {
    bool less = a < b;
    return less ? a : b;
}
```

**Why.** A C compiler can inline only a body it can see, and a function in another `.c` file is invisible to it. Link-time optimization is the exception: a project's release build uses it ([building programs](../build/projects.md#coveproject)), but a debug build and a single file do not. C's own `inline` is easy to get wrong across files. So Cove puts the body in the module's header as a `static inline` copy, and leaves the choice to the compiler.

Forcing belongs to the call: `[[inline]]` calls a copy marked `always_inline`, and an error says when a call cannot be inlined. A generic's call needs forcing as much as another call. The generic's copy in the module lets the compiler inline it, but does not make it, and gcc stops after a number of call sites. So a forced generic call has a copy of its own, and the generic's other calls keep theirs. Cove inlines nothing itself.

In a generic's body, only the type arguments decide what a bound's method or an operator calls. Cove knows them in each copy, so it forces the call there. Where a copy's call cannot be inlined, the error names that copy.

Forced calls can lead back to their caller: `ping` forcing `pong` and `pong` forcing `ping`. They would make copies without end, which gcc reports as "function not inlinable" and clang compiles as ordinary calls without a word. So Cove reports each call of the cycle.

**Cost.** Each file that includes the header compiles the copies, a little compile time. At `-O0` each file that calls an `inline` function keeps its own copy. A forced generic call adds one copy per module and list of type arguments. Forced code can be larger and slower, so force only where it pays ([From C to Cove](../from-c/inlining-where-it-pays.md)).

**Not chosen.**

- `inline` as a force: the hint stays a hint, as in C, and force is at the call, where the author knows.
- C's model, an inline definition in the header and a declaration in the `.c` file: C23 forbids an inline definition with external linkage to use any name with internal linkage. Such a name may be a `static inline` helper of a C header, so bodies that look fine would be rejected. A `static` copy has no such limit.
- `always_inline` on a generic's one copy: it would force the calls nobody marked.
- A second, clang-only lowering with attributes on statements: it is worth its code only if the copies become a problem.
