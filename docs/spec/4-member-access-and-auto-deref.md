# 4. Member access and auto-deref

The `.` operator works on pointers to structs as well as structs: if the left operand has pointer type, it is dereferenced implicitly. Because `.` on a pointer is always an error in C, this changes the meaning of no valid C program.

```cove
struct Node {
    int value;
    struct Node *next;
}

Node *n = ...;
Node **pp = &n;

n.value;            // (*n).value, same as n->value
n.next.value;       // n->next->value
pp.value;           // (**pp).value
n.fun();            // methods too: T__Name__fun(n)
```

## 4.1 Rules

1. For `expr.m`, while the type of `expr` is a pointer type, replace `expr` with `*expr`. This applies to any depth of indirection.
2. The result must be a struct, union or vector type, otherwise it is an error. Arrays do not decay for `.`: an array operand is not a pointer, so `arr.m` is an error rather than `arr[0].m`. `.` on an array addresses the array itself, never one of its elements.
3. Member lookup then proceeds as in C, or as in section 3.4 for method calls, including members promoted from composed structs (section 5). A method call first looks at the operand's pointer levels, outermost first, and a built-in type's impls apply to it (3.8). A vector's members are its swizzles (7.11) and its impls' methods. A member has the qualifiers of the object it is part of, as in C (C23 6.5.3.4): with `const Line *c`, `c.from` is a `const Point` and `&c.from` a `const Point *`.
4. For method calls, `self` receives the address of the final struct. If the original operand already pointed to the struct directly, that pointer is passed unchanged and no copy or temporary is made.
5. The type `.` looks into is the one C gives the operand, so `?:` and `_Generic` have C's types (C23 6.5.16, 6.5.2.1). A branch of `?:` beside a pointer is a null pointer constant when it has type `nullptr_t`, when it is an integer constant expression of value 0 that Cove evaluates (7.13), or such an expression cast to `void *`, or when it is a macro, or a macro call, that the C compiler reads as one: then `?:` has the pointer's type, so `(c ? p : NULL).x` is `(c ? p : NULL)->x`. Two pointers give `void *` when one points to `void`, else the first's type when their pointees are compatible, each pointing to both pointees' qualifiers: `(c ? p : vp).x` is an error, as the operand is a `void *`. Two pointers to incompatible types are an error, `the branches of this '?:' point to the incompatible types 'int' and 'float'`, a type Cove does not model, as `_Float16`, being compatible only with itself, and so is a pointer beside anything else, `a branch of this '?:' is the pointer 'struct T *' and the other has type 'int', which is no null pointer constant` (C23 6.5.16); beside an integer Cove does not evaluate that may be a constant 0, as `sizeof(int) - 4`, or a macro call whose question wrote stand-ins, never constants, for its arguments, the type is one Cove cannot tell, while an operand that is a call, an assignment or an object that is no `constexpr` one makes a branch none (C23 6.6). Two branches that are no pointers and not both arithmetic have compatible structure or union types, both `void` or both `nullptr_t`, and `?:` has that type without qualifiers; any other pair is an error, `the branches of this '?:' have the types 'struct A' and 'struct B', which C23 6.5.16 does not allow together`. `??` (4.4) follows the same rules and says `'??'`. A `_Generic` selection is the association whose type is compatible (C23 6.2.7) with its controlling expression's type after lvalue conversion, which drops its qualifiers and turns an array or function into a pointer, else its `default`: `_Generic(k, int: pa, default: pb).x`, with `int k`, is `pa`'s member, and `_Generic(ci, int: 1.0, const int: 2)`, with `const int ci`, a `double`. A selection that is an lvalue is one, so a method called on it gets its address (3.4); one with no compatible association and no `default` is an error (C23 6.5.2.1). Where Cove cannot tell whether two types are compatible, the type is one it cannot tell (2.4).

`[]` does not auto-deref: `p[i]` keeps C's meaning whatever `p` points to, and the own `s[i]` of a slice, a `Str` or one of std's lists or deques is 7.14's. So `(*p)[i]` is the element where `p` points to one.

## 4.2 The arrow operator

`->` is kept with its C meaning, so existing C code compiles unchanged. Style guides may prefer `.` throughout.

## 4.3 Null pointers

Auto-deref adds no checks. Dereferencing a null or invalid pointer is undefined behaviour, exactly as with `->` in C. `?.` and `??` (4.4) test for null where the code asks for it.

## 4.4 Null-safe access

`p?.m` is `.` that first tests each pointer it goes through, and `a ?? b` supplies a value for a null pointer. Neither token is valid C23, which has no trigraphs.

```cove
struct Limits {
    int max;
}

struct Config {
    Limits *limits;
    const char *name;
}

const char *label(Config *cfg) {
    return cfg?.name ?? "unnamed";     // "unnamed" if cfg or cfg->name is null
}

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;     // 64 if cfg or cfg->limits is null
}
```

**The `??` operator**

1. `a ?? b` is `a` when `a` is not a null pointer, else `b`. `a` must have pointer type and is evaluated exactly once; `b` is evaluated only when `a` is null.
2. The result has the type `a ? a : b` would have.
3. `??` binds less tightly than `||` and more tightly than `?:`, and groups to the right: `a ?? b ?? c` is `a ?? (b ?? c)`, and `c ? a ?? b : d` is `c ? (a ?? b) : d`.
4. When `a` is a chain written directly before `??`, `b` is the result if a test of the chain fails, or if the chain's value is a null pointer. The chain's value may then have any type but `void`: `p?.count ?? 0`. An array value is never null, so only the chain's tests decide.

**The `?.` operator**

1. `p?.m` is `p.m` (4.1), except that each pointer level auto-deref passes is tested for null first. With `Node **pp`, `pp?.m` tests `pp` and `*pp`. The operand must be a pointer: `?.` on a struct or union is an error.
2. A chain is the postfix expression from the first `?.` on: the member accesses (`.`, `?.`, `->`), calls and subscripts that follow it. When a test fails, the rest of the chain is not evaluated, its call arguments included. Parentheses end a chain, and so do `++` and `--`. `.` never tests: in `p?.a.b`, a null pointer `a` is dereferenced as `p->a->b` would.
3. A chain whose value is a pointer gives that value, or a null pointer when a test fails; an array value decays to a pointer first. Any other value, `void` included, has nothing to give when a test fails, so such a chain may only be the left operand of `??`, the operand of `&` (`&p?.count` is `&p->count`, or a null pointer), or a value thrown away: an expression statement (`p?.close();`), the first or third clause of a `for`, the left operand of a comma, the right operand of a comma whose own value is thrown away, or the operand of a `(void)` cast, parentheses making no difference. A branch of `?:` is not one of them, since C requires both branches of a conditional to be `void` when one is. `int n = p?.count;` is an error. `&` follows C: a bit-field or a call's result has no address.
4. Methods are called through `?.` as through `.` (3.4), and the rules above apply to their results. Must-use (6.1) applies as for `p.m()`.
5. `?.` directly before a digit is `?` followed by a number, so `c?.5:1` keeps its C meaning. `?.` may follow `->`, as in `a->b?.c`, which tests `a->b`; `->` itself never tests.

**Placement.** Both operators need temporaries (7.4), so they may appear only inside a function body. In a `case` label or a `static` local's initializer they are not constant expressions, which the C compiler reports.
