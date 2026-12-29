# Generics

A generic function or struct takes type parameters, `max<T>` or `struct Stack<T>`, and each use names its type arguments, `push<int>(&s, x)` or `Stack<int>`. Rules: [spec 8](../spec/8-generics.md).

```cove
// stack.cove
import std::types;

struct Stack<T> {
    T items[4];
    size_t count;
}

void push<T>(Stack<T> *s, T value) {
    s->items[s->count] = value;
    s->count++;
}

int first(int x) {
    Stack<int> s = {};
    push<int>(&s, x);

    return s.items[0];
}
```
```c
// generated C, abridged
struct stack__Stack__int {        // in each file that spells Stack<int>
    int items[4];
    size_t count;
};

[[maybe_unused]] static void stack__push__int(struct stack__Stack__int *s, int value);
int stack__first(int x) {
    struct stack__Stack__int s = {};
    stack__push__int(&s, x);
    return s.items[0];
}
[[maybe_unused]] static void stack__push__int(struct stack__Stack__int *s, int value) {
    s->items[s->count] = value;
    s->count++;
}
```

**Why.** C writes a container once per element type, by hand or with a macro that expands to a struct and its functions. Or it writes the container once for all types, with `void *`, a size and a compare callback. That costs a pointer per element, a call per comparison and every check the compiler could have made. A generic is the macro done by the compiler: one copy per list of type arguments (monomorphization), with real types in it. So `Stack<int>` is the struct you would have written, and `push<int>` the function.

Each module that uses a copy gets a `static` copy of its own. So the C compiler can inline it without link-time optimization, and a new use compiles only that module. A generic written `inline` passes the hint on to its copies, for a C compiler that would not inline one unasked.

Cove checks a body once, against what every type supports, rather than once per copy as C++ checks templates. So an error in a generic shows at the generic, not at a use three modules away. A call may leave out the type arguments its arguments decide, and still makes the copy that the call with them written makes.

Methods of a generic struct come from `impl<T> Stack<T>`. Its functions are generic functions, copied like any other, so `s.push(x)` costs what `push<int>(&s, x)` costs. An impl may also name one instance, `impl Stack<char>`. Its function replaces the function of the same name in the generic impl, for that instance. The replacement holds in every module and inside the generic's own copies. So a type can get a faster or different version without a second container. The replacing function must keep the signature of the generic one, since Cove checked the generic body that calls it against that signature. Rules: [spec 8.6](../spec/8-generics.md#86-generic-impls).

An impl's head may also list, after the struct's parameters, a parameter that a bound decides: `impl<K: Elem<E>, V, E> Shelf<K, V>` gives `Shelf<Bag, long>` the `E` that `Bag`'s impl of `Elem` names. A type implements a trait once, so the struct's arguments decide `E`, as they decide `T` of `total<X: Matrix<T>, T>` at a call. A lookup by a key's own form needs it: a map's `get` takes the form its key type names, with no second function for strings ([spec 8.6](../spec/8-generics.md#86-generic-impls)). That trait, `ops::Key`, is one every type satisfies: a type with no impl is its own key ([Maps and sets](maps-and-sets.md)). Each copy spells the decided argument in its C name, `main__Shelf__head__main__Bag__long__int`, and costs what the same function written for `Bag` costs. Deciding may ask about larger types or come back to the question it answers, so Cove cuts such a chain off at the question met again or at 256 questions at once, and every question in progress then fails with it: the compiler follows a chain once, rather than every path through it, which may double per link ([spec 8.6](../spec/8-generics.md#86-generic-impls)).

A bound, `T: ops::Ord`, lets a body use what a trait declares. Cove still checks the body once, against the bound. The operator traits of `std::ops` give a bounded `T` C's operators. In the copy for a built-in type, the operator stays. In the copy for a struct, it calls the function of the struct's impl directly, as ordinary code does too. A bounded body may also call `compare` of `Ord`, a three-way result that no operator gives. So a search can stop at an equal key with one call. In the copy for a built-in type, `compare` compares the two values with `<` and `>`. Rules: [spec 8.7](../spec/8-generics.md#87-bounds) and [spec 8.8](../spec/8-generics.md#88-operator-traits).

```cove
// order.cove
import std::ops;

struct Point {
    int x;
    int y;
}

impl ops::Ord for Point {
    int compare(const Self *other) const {
        return self.x < other.x ? -1 : self.x > other.x;
    }
}

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

Point later(Point p, Point q) {
    return max<Point>(p, q);
}
```
```c
// generated C, abridged
int order__Point__std__ops__Ord__compare(const struct order__Point *self, const struct order__Point *other) {
    return self->x < other->x ? -1 : self->x > other->x;
}
struct order__Point order__later(struct order__Point p, struct order__Point q) {
    return order__max__order__Point(p, q);
}
[[maybe_unused]] static struct order__Point order__max__order__Point(struct order__Point a, struct order__Point b) {
    return (order__Point__std__ops__Ord__compare(&a, &b) < 0) ? b : a;
}
```

C's `qsort` reaches the comparison through a function pointer. Here it is a direct call that the C compiler can inline, and the copy for `int` is `a < b` itself. An impl anywhere in the program satisfies a bound. An impl may cover every instance of a generic struct whose arguments satisfy its bounds: `impl<T: ops::Eq> ops::Eq for Stack<T>`. An instance's own impl wins over it. Impls may also attach to built-in and pointer types, `impl Hash for int` or `impl Hash for const char *`, so those types meet user bounds too ([spec 3.8](../spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types)). Their operators stay C's.

C computes `a + b` of two `uint8_t`s as an `int`, but a body checked once has only one type for it, `T`. So a copy for a small integer type or an enum converts the result back, `(unsigned char)(a + b)`. Without that, `(a + b) / c` would give another value than `T sum = a + b; sum / c`, and `auto sum = a + b;` would be an `int` in that copy alone. Rules: [spec 8.8](../spec/8-generics.md#88-operator-traits).

A function passed through a pointer, as `less` is to the `max<T>` of [spec 8](../spec/8-generics.md), is inlined only while it is the only function that the module's copy receives. The reason: clang puts the function in place of the parameter only when every call of the `static` copy passes the same one. A second order for the same type in the same module made every comparison in the copy of `std::sort` an indirect call. On a Ryzen 9 7900 (2026-12-06), that made the sort this much slower:

| Elements | Time with two orders, against one |
| --- | --- |
| ints | 2.7 to 3.9 times as slow |
| 32-byte records | 1.3 to 1.4 times as slow |

A parameter written `inline` gives each function that a call passes there a copy of its own. So each copy sees one function, as C++ gives each lambda a type of its own and Rust each closure. Rules: [spec 8.1](../spec/8-generics.md#81-generic-functions) and [spec 8.5](../spec/8-generics.md#85-lowering).

```cove
// apply.cove
int twice_of<T>(T x, inline int (*f)(T)) {
    return 2 * f(x);
}

int plus_one(int x) {
    return x + 1;
}

int plus_two(int x) {
    return x + 2;
}

int both(int x) {
    return twice_of<int>(x, plus_one) + twice_of<int>(x, plus_two);
}
```
```c
// generated C, abridged
int apply__both(int x) {
    return apply__twice_of__int__fn__apply__plus_one(x, apply__plus_one) +
           apply__twice_of__int__fn__apply__plus_two(x, apply__plus_two);
}
[[maybe_unused]] static int apply__twice_of__int__fn__apply__plus_one(int x, int (*f)(int)) {
    return 2 * f(x);
}
[[maybe_unused]] static int apply__twice_of__int__fn__apply__plus_two(int x, int (*f)(int)) {
    return 2 * f(x);
}
```

A type argument keeps its qualifiers. So a `Slice<const int>` is the read-only view that std's containers give, and a body that writes to a `T` cannot take one. Cove checks the body once, and that check also records what the body needs of its arguments:

- a modifiable `T`, where the body assigns to one;
- the qualifiers that a pointer type keeps, where the body converts a `T *` to it;
- a conversion that spec 7.11 and 7.17 allow for a vector or a matrix, where a type parameter behind a pointer decides it, such as `float *f = p;` with a `T *p`;
- pointers to compatible types, where the body compares or subtracts them, as in `p == q` or `p - q` with a `T *p` and an `int *q`;
- an unqualified `T`, where the body calls a method of a bound that is not const;
- a `T` with which a `static_assert` in the body holds, such as `static_assert(sizeof(T) > 0);`.

So when a body writes, Cove reports a `const` argument given to it at the use, with the path of copies to the line that writes ([spec 8.4](../spec/8-generics.md#84-checking-generic-bodies)). The C compiler would otherwise report it inside the generic's file. Cove reports a vector or matrix argument that a conversion cannot take the same way. Clang would only warn inside the copy, for a matrix naming the prelude's struct.

A failed `static_assert` is reported at the use too, because clang would name a line of std and a mangled type, and the editor would show nothing. Cove computes no sizes, so it judges only a condition that needs no more than whether a size is 0. The C compiler checks every other one.

A trailing type parameter may have a default, `struct Pool<T, I = uint32_t>`, which a use that leaves it out takes. So `Pool<int>` is `Pool<int, uint32_t>`, one type with one C name, and only a use that needs another width writes it. Rules: [spec 8.2](../spec/8-generics.md#82-generic-structs).

```cove
// pool.cove
import std::types;

struct Pool<T, I = uint32_t> {
    T *items;
    I count;
}

size_t total(const Pool<int> *small, const Pool<int, uint64_t> *large) {
    return small.count + large.count;
}
```
```c
// generated C, abridged
struct pool__Pool__int__unsigned_int {
    int *items;
    unsigned int count;
};
struct pool__Pool__int__unsigned_long {
    int *items;
    unsigned long count;
};
size_t pool__total(const struct pool__Pool__int__unsigned_int *small,
                   const struct pool__Pool__int__unsigned_long *large) {
    return small->count + large->count;
}
```

A generic function's defaults work alike, so `arena.ref<Item>(p)` gives the 32-bit link and `arena.ref<Item, uint64_t>(p)` the 64-bit one. The common case keeps its short name, and each type still has one name.

The two widths are two types, and a default makes it easy to name the other one by mistake: inside `impl<T, I> Pool<T, I>`, `Pool<T>` is the 32-bit pool, not `Self`. C only warns when a pointer to one is converted to a pointer to the other, so Cove reports that conversion as an error at the value, naming both instances.

A call infers the type arguments it leaves out from its arguments: `max(a, b)` for two `long`s is `max<long>(a, b)`, one copy with one C name ([spec 8.3](../spec/8-generics.md#83-type-arguments)).

```cove
// infer.cove
import std::ops;

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

long larger(long a, int b) {
    return max(a, 2) + max<long>(a, b);
}
```
```c
// generated C, abridged
long infer__larger(long a, int b) {
    return infer__max__long(a, 2) + infer__max__long(a, b);
}
[[maybe_unused]] static long infer__max__long(long a, long b) {
    return a < b ? b : a;
}
```

So generic code reads like the C it replaces, `max(a, b)`, and `arena.at(r)` needs no width. A constant decides only what nothing else decides, so `2` above takes `long` from `a`. It must then keep its value in that type, as the argument of an `[[exact]]` parameter must. Nothing written at `max(u, -1)` says which type `-1` goes to, so a silent `UINT_MAX` for an `unsigned int u` would surprise its reader. The call `max<unsigned int>(u, -1)` names the type, and keeps C's conversion. A type parameter that only a bound's trait arguments name, `T` of `T total<X: Matrix<T>, T>(const X *m)`, is read from the impl of the type the call decided, since a type implements a trait once ([Traits](traits.md)).

A text in quotes is an address to C, so `ops::compare("b", "a")` would infer `char *` and order two addresses, which say nothing about the texts. Cove reports the call and shows the one that compares the texts, `ops::compare<Str>("b", "a")`. C strings in variables still compare by address, as in C, and so does a call that writes `<const char *>`.

**Cost.** None at run time beyond the copies themselves. An inferred call makes the same copy as the call with its type arguments written. Each list of type arguments is one more function or struct in the C, as if written by hand. Defaults are filled in while compiling, so `Pool<int>` costs what `Pool<int, uint32_t>` costs. A function's copy is compiled once in each module that uses it. A new instance struct is defined in the files that spell it, so only the modules that use it compile again. The address of a copy can differ between modules.

A function passed to an `inline` parameter adds, in each module that passes it, a copy of the generic and a copy of each generic that the copy passes it on to. A variable passed there calls the shared copy, through the pointer. The check of what bodies need adds nothing at run time. After every body is checked, Cove walks each use whose arguments are concrete once through the copies it makes. The conversion of an operator's result to `T` is in the copies for small integer types and enums only, and costs at most one instruction that narrows the value. A bound's `compare` in the copy for a built-in type reads its two values into temporaries, which the C compiler removes.

**Not chosen.**

- C's promoted type for an operator on two `T`s: the type of `a + b` would then differ between copies, and a body is checked once.
- Type erasure, one `void *` version for all types: it costs an indirection per element and a call per operation, which a caller pays whether it needs them or not.
- One copy for the whole program: it needs link-time optimization to inline, and every new use would compile the module that defines the generic.
- Checking each copy, as C++ does: errors would appear at uses, and a body would mean whatever its arguments allow. Bounds keep the body checked once, as in Rust.
- A written bound for writable arguments: every generic that writes would have to spell it, std's `List::push` and the sort's helpers among them, for what the body already shows.
- Reporting the C compiler's errors in a copy with the use's line attached: the message would still be C's, about the generated code. And `cove check` and the editor, which run no C compiler, would see nothing.
- Operator traits built into the language, visible with no import: they would need declarations without source, and a rule for a user trait of the same name. A module in `std` is ordinary Cove, which costs nothing to a program that does not import it.
- Inferring type arguments from the type a result goes to, as in `long m = max(1, 2);` (the user's choice, 2026-12-17): the call alone says which copy it makes.
- Completing a written list, as C++'s `f<int>(x, y)` deduces the rest: a list is written whole or not at all, so a reader never has to work out half of one.
- Constants deciding as other arguments do, as in C++: `test::equal(n, 3)` with a `size_t n` would then be a conflict between `unsigned long` and `int`, and 624 of std's test calls look like it.
- Converting a constant that decides nothing as C does (the user's choice, 2026-12-17): `max(u, -1)` would quietly be `UINT_MAX`.
- Holding every constant to the exact rules, including `0` for a `T *` parameter: the user's rule names the type chosen for a parameter, and there `0` is a null pointer of the chosen type.
- Converting the texts to `Str` where a function compares them (the user's choice, 2026-12-29): the call would quietly mean another type than its arguments have. The error shows the type to write.
- An error for every `char *` that a generic function compares: C code orders and compares pointers on purpose, and a list of `const char *` can be sorted by address.
- Rust's associated types, `K::Elem` (the user's choice, 2026-12-20): a trait's type parameter already acts as one, since a type implements a trait once.
- Inferring an impl's decided parameter from a call's arguments: the struct's arguments already decide it, through the bound, and two answers could disagree.
- Leaving a decided parameter out of the copy's C name: a generic function's copy spells its decided parameters, and the C name would no longer list the copy's arguments.
- Inferring the struct's arguments before `::`, `Stack::from(a, 3, f)`: they choose the impls searched, so lookup would have to wait for the arguments' types.
- Inference across statements, as Rust's: a call's type would then depend on code after it.
- A separate name per width, `Pool64<T>`, or the width always written: the first doubles every name and its impls, the second makes every common use spell what is nearly always the same type.
- A default that names an earlier parameter, `struct Map<K, H = Hash<K>>`, as C++ and Rust allow: each use would have to put its arguments into the default, during collection too, and no std type needs it yet. It can be added later without changing what existing code means.
- Defaults on an impl's parameters, or on the functions of traits and trait impls: an impl repeats its struct's parameters, and a trait impl's function follows the trait's declaration, so a default there would only add a second rule to keep in step.
- `Pool<>`, or a bare `Pool`, for a struct whose every parameter has a default: both would be new rules, since a generic is always named with at least one type argument. So the first parameter takes no default.
- Making it an error when a function of an impl on one instance has the name of a function of the generic impl: an instance could then never get its own version. Giving it one is the reason for an impl on one instance.
- Leaving a copy per function to the C compiler: the function specialization of LLVM 20 did not clone a copy per function passed, at `-O2` or `-O3`, with LTO. And `[[inline]]` at a call forces only the callee's copy, not the recursive steps it calls.
- A comparator as a type argument, a struct with a static `compare`: it needs a trait with a type parameter, `trait Compare<T>`, or calls of a bound's static functions. Cove has neither, and it would also need a struct per order.
- Making an argument that names no function, such as a variable, an error at an `inline` parameter: a function chosen at run time is legitimate. The shared copy gives the same result, only through the pointer.
- A `<=>` operator or a separate trait for a three-way result: `Ord` already declares `compare`, so a bounded body calls it as any bound's method (the user's choice, 2026-12-08).
- Calling `equals`, `add`, `sub`, `mul` and `div` on a `T`: their operators say the same. And the copy of `add` for a built-in type would have to convert the promoted result of `+` back to `T`.

## Operators between two types

`impl ops::Mul<long> for Money` defines `Money * long`, and `impl ops::Sub<Instant, Duration> for Instant` a difference whose type is neither operand's. Rules: [spec 8.8](../spec/8-generics.md#88-operator-traits).

```cove
// price.cove
import std::ops;

struct Money {
    long cents;
}

impl ops::Mul<long> for Money {
    [[commutative]] Self mul(const long *count) const {
        return (Self){ self.cents * *count };
    }
}

Money both(Money price) {
    Money three = price * 3;

    return 2 * three;
}
```
```c
// generated C, abridged
struct price__Money price__Money__std__ops__Mul__mul__long(const struct price__Money *self, const long *count) {
    return (struct price__Money){ self->cents * *count };
}
struct price__Money price__both(struct price__Money price) {
    struct price__Money three = price__Money__std__ops__Mul__mul__long(&price, (long[1]){ 3 });

    return price__Money__std__ops__Mul__mul__long(&three, (long[1]){ 2 });
}
```

**Why.** Many quantities meet a value of another type: an amount and a count, a rotation and a vector, two moments whose difference is a duration. In C each is a function with a name to remember, `money_scale(price, 3)`, and nesting them hides the formula.

A type may have several such impls of one trait, one per other type. An impl of any other trait is the type's only one, and inference relies on that. So these impls serve the operator and nothing else: no bound, no call by name.

The user chose what follows (2026-12-29). `3 * price` works only if the impl says `[[commutative]]`, since a product may depend on its order, as that of two rotations does. A number converts to the impl's type only without loss, so `price * 2.5` does not silently become `price * 2`.

**Cost.** None beyond the call, which is the one a named function would be. A number is passed by the address of a one-element array, which the C compiler removes when it inlines the function.

**Not chosen.**

- Both orders always: `rotation * vector` would then allow `vector * rotation`, which reads as another operation.
- An impl per order, as in Rust: two functions with one meaning, which can come to differ.
- C's conversions for the operands: `price * 2.5` would drop the half, and with two impls C has no rule to pick one.
- Calls by name, `price.mul(3)`: two impls give two functions of one name, and Cove has no overloading.
- `price *= 3`, bounds such as `T: ops::Mul<long>`, and generic impls, `impl<T> ops::Add<T> for Pair<T>`: left for later. Each is an error today, so adding one changes no program.

## The bound `ops::Float`

A type parameter bounded by `ops::Float` stands for `float` or `double`, and its body uses it as a real floating type: C's arithmetic, comparisons and casts, number literals beside it, and vectors and matrices of it. Rules: [spec 8.4](../spec/8-generics.md#84-checking-generic-bodies), [8.8](../spec/8-generics.md#88-operator-traits).

```cove
// mix.cove
import std::ops;

T half_way<T: ops::Float>(T a, T b) {
    return a + (b - a) * 0.5;
}

float f(float a, float b) {
    return half_way<float>(a, b);
}
```
```c
// generated C, abridged
static float mix__half_way__float(float a, float b) {
    return a + (b - a) * 0.5f;    // the literal is a float in the float copy
}

static double mix__half_way__double(double a, double b) {
    return a + (b - a) * 0.5;
}
```

**Why.** C writes numeric code twice, `sqrtf` beside `sqrt`, a `float` function beside a `double` one, and keeps the two in step by hand. The operator traits cannot say "a floating type": `T: ops::Add + ops::Mul` lets `a * b` through, but not `a * 0.5`, not `-a`, not a cast and not `T<4>`, which a vector needs to know its lane's bytes. A closed bound that only `float` and `double` satisfy lets the checker treat `T` as a real floating type, so every rule that holds for both, C's operators, the conversions, a vector's lanes and a matrix's elements, holds for `T`. A literal becomes a `T` because `0.5` is how numeric code is written; `float` must hold it, since the copy for `float` would otherwise round `16777217` or make `1e300` infinite without a word.

**Cost.** None: each copy is the function one would write by hand for its type, with `0.5f` in the `float` copy so that it computes in `float`.

**Not chosen.**

- Operator bounds plus a trait for literals: a body would need five bounds for what one says, and still no vectors of `T`, since their size depends on the lane.
- Named constants and constant expressions becoming a `T`, as literals do: `k` with `constexpr double k = 0.1;` is a `double`, and in the `float` copy it narrows; `(T)k` says so.
- Lane masks of `T<N>`: the mask has `int` lanes in the copy for `float` and `long` lanes in the copy for `double`, and a body cannot name a type that differs between its copies, so comparing two `T<N>` is an error, and a body compares lanes one by one.
- `long double` satisfying `Float`: its size, precision and vector support differ by target, and no copy of std needs it.

## Impls on vector and matrix families

`impl<T: ops::Float> T<3>` gives its functions to `float<3>` and `double<3>`, and `impl<T: ops::Float> T<4,4>` to both 4×4 matrices. An impl on one of them, `impl double<3>`, hides the family's functions one by one, and an own trait impl may leave out the functions the family's trait impl gives it. Rules: [spec 8.6](../spec/8-generics.md#86-generic-impls).

```cove
// grid.cove
import std::ops;

impl<T: ops::Float> T<3> {
    T dot(const Self *o) const {
        Self p = *self * *o;

        return p[0] + p[1] + p[2];
    }

    T length_squared() const { return self.dot(self); }
}

impl double<3> {
    double dot(const Self *o) const {
        return (*self)[0] * (*o)[0] + (*self)[1] * (*o)[1] + (*self)[2] * (*o)[2];
    }
}

float f(float<3> v) {
    return v.length_squared();
}

double d(double<3> v) {
    return v.length_squared();
}
```
```c
// generated C, abridged
static float grid__T_x3__length_squared__float(const typeof(float __attribute__((vector_size(4 * sizeof(float))))) *self) {
    return grid__T_x3__dot__float(self, self);
}

static double grid__T_x3__length_squared__double(const typeof(double __attribute__((vector_size(4 * sizeof(double))))) *self) {
    return grid__double_x3__dot(self, self);    // the double<3> impl's dot
}
```

**Why.** Vector and matrix code is the place where C writes everything twice, `vec3f_dot` beside `vec3d_dot`; the bound `ops::Float` gives one body for both, and the family impl gives that body to the types themselves, so `v.dot(w)` works on either. Hiding one function at a time keeps the one body while a member with a faster way, a SIMD path for `float<4>` or a fused one for `double<3>`, writes just that function; the family's other functions, and their copies for that member, call it.

**Cost.** One copy per member and function used, as for any generic function (8.5), and none for a function a member hides.

**Not chosen.**

- An own trait impl replacing the family's whole: a member that wants a faster `size` would copy every other function of the trait.
- A family per lane type, `impl<T: ops::Float> T<N>` for every count at once: Cove has no integer parameters, and each count has its own layout and its own fast paths.
