# 3. Impl blocks and traits

Impl blocks attach functions to struct types, either directly (inherent impls) or as an implementation of a trait. All calls lower to direct calls of ordinary C functions; there is no dispatch at runtime.

```cove
struct Counter {
    int n;
}

impl Counter {                          // inherent impl
    static Counter new() {
        return (Counter){ 0 };
    }

    int get() {
        return self->n;
    }
}

trait Incrementable {
    void inc(int by);
    static Self zero();
}

impl Incrementable for Counter {        // trait impl
    void inc(int by) {
        self->n += by;
    }

    static Self zero() {
        return Counter::new();
    }
}

Counter c = Counter::new();    // Counter__new()
c.inc(2);                      // Counter__Incrementable__inc(&c, 2)
int n = c.get();               // Counter__get(&c)
```

## 3.1 Methods and static functions

- A function in an impl block is a **method** and receives an implicit first parameter `self` of type `T *`, where `T` is the impl's struct type. The generated C marks it `[[maybe_unused]]`, so a method that never reads `self` draws no unused-parameter warning from the C compiler.
- A method declared with `const` after its parameter list, `int len() const`, is a **const method**: its `self` has type `const T *`, so the method can be called on a `const` value (3.4). A trait declares a const method alike. `const` on a static function is an error. Inside a const method, `self` is a pointer to `const` as in C, so writing through it is reported by the C compiler.
- A function marked `static` inside an impl block or trait is a **static function** and has no `self`. Inside impls and traits, `static` means only this; it does not mean module-private.
- Inside a trait or impl, `Self` names the implementing struct type.

## 3.2 Inherent impls

`impl T { <function definitions> }`

- A type may have several inherent impl blocks, in any modules (see 3.5).
- Each function name may be defined only once across all inherent impls of a type in the whole program.

## 3.3 Traits

`trait Tr { <function declarations> }` declares a set of required methods and static functions.

- `impl Tr for T { ... }` must define every function the trait declares, with matching signatures (`Self` replaced by `T`; an array's length may be left out on one side, but two lengths must agree) and constness, and nothing else. Each impl function also marks the same parameters `[[exact]]` as the trait's declaration (7.13). An impl on one instance or one member of a family may leave out a function that the generic impl of the trait gives the type, when that impl applies to it (8.6).
- Each type may implement a given trait at most once in the whole program, whatever the trait's type arguments.
- A trait function may have type parameters of its own, `U apply<U>(U (*f)(int));`; the impl's function must have as many, with the same bounds at each position (8.7). They may not be named like one of the trait's type parameters.
- Traits are checked at compile time only, and also serve as bounds on type parameters (8.7). v0 has no default method bodies or trait objects.

**Type parameters.** `trait Tr<T, U> { … }` declares type parameters after the trait's name, type names in its function declarations, so that one trait can name a type that differs between its impls, such as a matrix's element type:

```cove
trait Matrix<T> {
    T determinant() const;
}

typedef float<2,2> Mat2f;
typedef double<2,2> Mat2d;

impl Matrix<float> for Mat2f {
    float determinant() const {
        Mat2f m = *self;

        return m[0].x * m[1].y - m[1].x * m[0].y;
    }
}

impl Matrix<double> for Mat2d {
    double determinant() const {
        Mat2d m = *self;

        return m[0].x * m[1].y - m[1].x * m[0].y;
    }
}
```

- `impl Tr<A, B> for T` gives one type argument per parameter, any that 8.3 allows, a generic impl's own parameters included: `impl<T> Holder<T> for Stack<T>`, the parameters its bounds decide too: `impl<K: Elem<E>, E> Measure<E> for Keyed<K>` (8.6). The impl's functions match the trait's declarations with the arguments in place of the parameters, as with `Self`. An impl that gives another number is an error at the trait's name, `'Matrix' takes 1 type argument, but 0 were given (spec 8.3)`, as is one that gives arguments to a trait without parameters, `'Show' is not generic, so it takes no type arguments (spec 8.3)`.
- Since a type implements a trait once, `impl Matrix<double> for Mat2f` beside `impl Matrix<float> for Mat2f` is the error of implementing it twice, and a type's trait arguments are a function of the type, which inference reads (8.3). Impls of an operator trait of `std::ops` for two types are the one exception: a type may have one for each other type, and none of them makes the type implement the trait (8.8).
- The parameters may have bounds, `trait Ordered<T: ops::Ord>`, checked at each impl head and at each bound that names the trait (8.7). They take no defaults, but for those of the operator traits of `std::ops` (8.2).
- A bound names the trait with its arguments, `X: Matrix<float>` (8.7). Symbol names do not spell them, and calls need not: `m.determinant()` and `Matrix::determinant(&m)` find the type's one impl (3.4, 3.6). `Matrix<double>::determinant(&m)` states them, as many as the trait's parameters, and they must be the impl's: on a `Mat2f` it is the error `'float<2,2>' implements 'Matrix<float>', not 'Matrix<double>' (spec 3.4)`. `T::Tr::f` takes no trait arguments, since `T` picks the impl.

## 3.4 Calls

Member calls `expr.m(args)` are resolved during type checking:

1. Apply auto-deref (section 4) until `expr` has struct, vector or matrix type `T` (7.11, 7.17). First, while `expr` is a pointer, a method of an impl in scope on that pointer type wins (3.8).
2. If `T` has a field named `m`, or `T` is a vector and `m` a swizzle (7.11), it is a field access (existing C behaviour).
3. Otherwise, if an inherent impl of `T` in scope defines method `m`, call it.
4. Otherwise, look among trait impls for `T` in scope. Exactly one must define `m`.
5. Otherwise, repeat steps 2 to 4 for the structs `T` composes, one depth at a time (section 5).
6. `self` receives `&expr`, or the address of the composed field the member was found in. A C variable is an lvalue, and so is a macro, or a call of a function-like macro, whose expansion C can take the address of (C23 6.5.4.2), as libclang answers: with `#define FIRST (g_pairs[0])`, `FIRST.swap()` passes `&FIRST`. If `expr` is not an lvalue, or has no address, as a bit-field (C23 6.5.4.2) and a vector's lanes (7.11), it is stored in a temporary that lives until the end of the full expression; for a promoted method only the composed field the method was found in is stored. If the object `self` points to is `const` (a `const` lvalue, a member or element of one, or after auto-deref the target of a `const T *`), the method must be const (3.1), else it is an error. A copy of a receiver that is not an lvalue is not `const`, so any method may be called on it. On a bit-field or a vector's lanes, `v.x`, `v[0]` or `v.xy`, the method must be const too, as what it wrote would be lost with the copy. `Tr::m(p)` follows the same rule for the object `p` points to.

Qualified forms:

| Form | Meaning |
| --- | --- |
| `T::f(args)` | Static function `f` of `T`, inherent first, then traits |
| `T::Tr::f(args)` | Static function `f` from trait `Tr`'s impl for `T` |
| `Tr::m(p, args)` | Method `m` from trait `Tr`'s impl for the type `p` points to, with `p` passed as `self` |
| `Tr<A>::m(p, args)` | The same, where that impl gives `Tr` the arguments `A` (3.3) |

When a module is bound as `T` or `Tr` in the file, the module wins (2.5): `T::f` names the module's `f`. `T` may be a typedef, Cove's or a header's, of any type an impl can be on (3.7, 3.8), whatever its qualifiers, also through a module (`m::Index::zero`): `T::f` and `T::Tr::f` then name the static functions of the impls on the type it names, however their heads name that type. With `typedef float<4,4> Mat4;` and `impl float<4,4> { static Mat4 identity() … }` in module `geo`, `Mat4::identity()` is `geo__float_x4x4__identity()`. Typedefs are transparent, so every typedef of one type names the same functions: on LP64, `size_t` and `uint64_t` are both `unsigned long`, and `uint64_t::make()` calls `impl size_t`'s `make`, as `x.make()` would find it for a `uint64_t x`. A type written without a typedef is no name: `int::zero()` and `float<4,4>::identity()` are syntax errors. A typedef whose type has no such static function is an error: `'size_t' has no static function named 'make'`. A typedef takes no type arguments (8.3). A typedef of an instance of a generic struct passes the instance's type arguments, defaults filled in, as `Self` passes its impl's (8.6): with `typedef Box<int> IntBox;`, `IntBox::make(1)` calls `Box<int>::make(1)` of `impl<T> Box<T>`, and `IntBox::zero()` the `zero` of `impl Box<int>`, which hides a generic `zero` (8.6). A first segment that names another C name is an error that says so.

`T` and its type arguments name what they name anywhere else at that place. A typedef declared in a block works before `::`, and the innermost block that declares `T` as a type wins over the file: with `typedef char L;` in a block and `typedef long L;` in the file, `L::size()` and `Box<L>::size()` in the block are the functions for `char`. A module still wins over both, and a variable or parameter named `T` hides nothing here. A type parameter is an error before `::` (8.7), and so is a struct, union or enum defined in a block, which no impl can be on. Where the type of `T` or an argument cannot be read, the error names the cause. That holds for `typeof` of an expression, whose type Cove knows only once the names are resolved: with `typedef typeof(p->y) Y;`, `Y::size()` is an error. In `Box<typeof(x)>::make()` and `Box<typeof(x)>::Tr::make()`, a function that `impl<T> Box<T>`, or its impl of `Tr`, gives every instance is still called.

A method defined in both an inherent impl and a trait impl resolves to the inherent one; the trait version is reachable through `Tr::m`. A method defined by two trait impls for one type must be called in qualified form. A method with the same name as one of its struct's own fields, composed fields included, is an error. So is a method of an inherent impl on a vector type, written out, through a typedef or on a family (8.6), with the same name as a swizzle, 1 to 4 of the letters `x`, `y`, `z` and `w` whatever the lane count, since `.` reads that name as a swizzle first (7.11): `float<2> zy() const` in `impl Vec3` is an error, `method 'zy' has the same name as a swizzle, which '.zy' on 'float<3>' reads before any method (spec 3.4, 7.11)`. A trait impl's method of such a name is allowed, reached as `Tr::zy(p)`, and so are a static function, reached as `T::zy()`, and a method of an impl on a pointer to a vector, which step 1 reaches first. A method may share its name with a promoted field, which it then shadows (5.2).

A callee's name may be in parentheses, as C allows: `(f)(x)`, `(x.m)()`, `(Tr::m)(p)` and `(max)(1, 2)` call what `f(x)`, `x.m()`, `Tr::m(p)` and `max(1, 2)` call, the type arguments of a generic inferred alike (8.3), while a function-like macro's name in parentheses is not expanded, as in C: `(isalpha)(c)` calls the function the macro hides, and `(TWICE)(3)` is an error when the macro hides none (2.4). A method's type arguments cannot stand inside the parentheses: `(x.m<int>)(3)` is a syntax error. A callee whose type Cove knows is a function or a pointer to one. Calling another value is an error that names the callee and its type: `n()` with an `int n` gives `a call needs a function or a pointer to one, but 'n' has type 'int' (spec 3.4)`, and so do `c.n()` for an `int` field `n` and `p.zy()` on a vector `p`, whose `.zy` is a swizzle. A callee whose type is a type parameter gets 8.4's error. A call passes as many arguments as the callee's prototype has parameters, `self` aside, or fewer, the parameters it leaves out having a default ([7.15](7-15-default-arguments.md)), and at least as many when the prototype ends in `...`; anything else is an error, at the first argument too many or at the callee. An argument may name its parameter ([7.16](7-16-named-arguments.md)). A function-like macro takes the arguments C23 counts for it (2.4). A callee of no Cove type, such as a name passed to the C compiler (2.4), takes any arguments, and so does a C function without a prototype, which only a `-std` before C23 gives. A call on a line the preprocessor skips is not checked.

As the first argument of `std::test`'s `mock` and `unmock`, `T::m` and `T::Tr::m` may name a method (7.9).

With an impl of one of `std::ops`'s operator traits, `==`, `!=`, `<`, `<=`, `>`, `>=`, `+`, `-`, `*` and `/` with a struct operand call the impl's function (8.8).

## 3.5 Impls across modules

Impls may appear in modules other than the one declaring the type.

- **Orphan rule:** `impl Tr for T` must appear in the module that declares `T` or the module that declares `Tr`. This keeps unrelated modules from writing conflicting implementations. A C struct, built-in or pointer type belongs to no module, so any module may implement a trait for one; each has at most one impl of a trait in the whole program (3.3, 3.7, 3.8). So does a family of vector or matrix types, `impl Tr for T<3>` (8.6). For an instance of a generic struct, `impl Tr for Stack<int>`, the module that declares the generic stands in for `T`'s (8.6). An impl for an operator between two types, `impl ops::Mul<Rate> for Money`, must appear in the module that declares one of the two; in any other it is an error, `impl of trait 'Mul<struct Rate>' for 'struct Money' must be in the module that declares one of the two types (spec 3.5)`.
- **Inherent impls** may appear in any module, which allows extension methods. Name uniqueness (3.2) is checked across the whole program.
- **Scope:** An impl's functions can be called only where the module containing the impl is the current module, is imported directly, or is passed on by an export line (2.2), whole or for a listed name, by a module imported directly. Impls in the type's own module are therefore available wherever the type is named directly (`T` or `m::T`), since naming it requires importing its module. Code that only receives a `T` value, or names the type through another module's typedef, must import `T`'s module to call them. An error for a method `x.m` or a static function `T::f` that is not in scope names the module to import for it: `'m' is defined in an impl in module 'ext', which this file does not import`. If a module of the program defines the function, the error names that one. Otherwise it names every module that defines it and that the file could import. A function whose name starts with `_`, or whose module Cove cannot read, is named only if the program imports its module.

## 3.6 Symbol names

| Declaration | Symbol |
| --- | --- |
| Function, type or global `n` in module `a::b` | `a__b__n` |
| `m` in `impl T` | `<path of T>__m` |
| `m` in `impl Tr for T` | `<path of T>__<path of Tr>__m` |
| `m` in `impl T` or `impl Tr for T`, `T` a C struct (3.7) | `<impl module>__<T>__m` or `<impl module>__<T>__<path of Tr>__m` |
| `m` in `impl T` or `impl Tr for T`, `T` a built-in or pointer type (3.8) | `<impl module>__<T's C-name form>__m` or `<impl module>__<T's C-name form>__<path of Tr>__m`, such as `unsigned_long` or `const_char_ptr` |
| Copy of generic function `f` in module `a::b` (8.5) | `a__b__f__<arguments>` |
| Copy of `m` in `impl<T> S<T>`, `S` in module `a::b` (8.6) | `a__b__S__m__<arguments>`, the impl's arguments first |
| `m` in `impl S<A>` or `impl Tr for S<A>`, an impl on one instance (8.6) | `<impl module>__<instance>__m` or `<impl module>__<instance>__<path of Tr>__m` |
| `m` in `impl Tr<U> for T`, for an operator between two types (8.8) | the symbol of `m` in `impl Tr for T`, then `__` and the mangled form of `U` (8.5): `main__Money__std__ops__Mul__mul__long` |
| Instance of generic struct `S` in module `a::b` (8.5) | `a__b__S__<arguments>` |

For example, `new` in `impl Request` in module `net::http` becomes `net__http__Request__new`, and `write` in `impl io::Writer for Request` becomes `net__http__Request__io__Writer__write`. A trait's type arguments are not spelled (3.3), since a type implements a trait once, but for an operator between two types, of which a type may have several. Struct tags in the generated C use the same names. Examples elsewhere in this spec omit the module path for brevity. `main` is never mangled, except outside a test file in a test build (7.8).

A name declared in Cove may not contain `__`, so mangled symbols cannot collide with user code. The rare remaining collisions, such as identifiers with leading or trailing underscores joining into the same string, are detected by a whole-program check and reported as errors. It covers every C name the generated C defines at file scope: the symbols, the results struct of each function with several results (7.4), and the copies and instances of generics (8.5), and the tag a struct, union or enum without one takes from its typedef (7.4), tags apart from other names, as C keeps them apart. So `Box<int *>` and `Box<struct int_ptr>`, with `int_ptr` a C struct, which both print `main__Box__int_ptr`, are an error, `the C symbol name 'main__Box__int_ptr' of the instance 'struct Box<struct int_ptr>' collides with the instance 'struct Box<int *>' in module 'main'`, and so are a function `f` of module `a` with several results and a struct `ret` of module `a::f`, which both print `a__f__ret`; `struct [[export("shape")]] Circle` beside `[[export("shape")]] typedef struct { int side; } Square;`, which both print the tag `shape`, are an error; `struct [[export("thing")]] Thing` beside `[[export("thing")]] int thing;` is not.

A C name is also checked against the C files of the program. A Cove declaration whose C name a C file of the program declares or defines as a macro is checked in the C file of each module whose generated C declares it: its own module, the modules whose `.c` includes its module's header for an exported function or variable, and those whose types header includes its module's for a type, an enumerator or a file-scope `constexpr` object its types header defines (7.4). A function or variable with external linkage is also checked in every other module whose C file declares the name as a function or variable with external linkage, as the linker joins the two (C23 6.2.7); a `static` one there is another entity (C23 6.2.2). In a C file that holds Cove's declaration, a `static` declaration of the name is an error, as Cove's declaration after it would take its internal linkage there (C23 6.2.2): `static int on_tick(int code);` beside `[[export("on_tick")]] int tick(int code)`. A macro of the name is the error of 2.4. Otherwise libclang reads, after the C file, a declaration that stands for the one Cove prints, and an error it reports there is Cove's: `[[export("puts")]] double shout(double x)` beside `stdio.h` is `the C name 'puts' of function 'shout' clashes with the C of module 'main': libclang reports "conflicting types for 'puts'"`, `struct [[export("tm")]] Moment { int a; }` beside `time.h` gets `"redefinition of 'tm'"`, and lib's `[[export("labs")]] int my_abs(int x)` gets `"conflicting types for 'labs'"` once for each module whose C file has `stdlib.h`, whether it imports `lib` or not. A compatible declaration passes, such as `[[export("on_event")]] void handle(int code)` beside `void on_event(int);`, or a struct Cove defines beside a C file that only declares its tag; a module whose `import c` headers declare a function or variable's name so leaves its declaration to C's, which its header would only repeat for its importers, who read those headers too, except a function's that carries an attribute or `_Noreturn`, which C's may lack. Cove spells an array of a length it does not compute as one of unknown length, so the C compiler compares that length where both declarations meet, as it does a declaration whose type Cove cannot spell: a return type list, or a C type Cove does not model and has no spelling for. Names from C may contain `__` and are used as written, never mangled: a header's declarations, predefined identifiers such as `__LINE__`, and compiler built-ins such as `__builtin_expect`. `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` written in a Cove function give its name as declared, `"at"` in `impl Box { int at(int i) … }` and `"id"` in every copy of `T id<T>(T x)`, rather than its symbol, as C23 6.4.2.2 names the enclosing function (7.4). The attribute `[[export("c_name")]]` overrides a declaration's symbol, for use from C, and Cove code may use that name too (2.4); its name may not contain `__`, as a name declared in Cove may not, so it never takes a name Cove generates. A struct takes it after `struct`, where C places a struct's attributes: `struct [[export("vec")]] Vec<T>`; before `struct`, in a declaration with no declarator, it belongs to no declaration, as in C23, and is ignored with a warning. On a generic function or struct it sets the prefix of the C names of its copies and instances (8.5), `ident__int` for `[[export("ident")]] T id<T>(T x)` and `struct vec__int` for `Vec<int>`, so C code can use the instance structs; the copies stay `static` in each module.

## 3.7 Impls on C structs

An impl block may attach to a struct that an `import c` header declares (2.4), and then works as on a Cove struct: methods, static functions, traits, `Self`, auto-deref and promotion through `compose` (5).

```cove
import c "stdio.h";
import c "time.h";

impl FILE {
    void line(const char *text) {
        fputs(text, self);
        fputc('\n', self);
    }
}

impl struct tm {
    int year() {
        return self.tm_year + 1900;
    }
}

stdout.line("hi");       // main__FILE__line(stdout, "hi") in module main
```

- The struct is named by a C typedef the module sees (2.2, 2.4), possibly as `m::name` (2.5), that denotes an unqualified struct: `impl FILE`, `impl div_t`. `impl struct tm` names it by its tag, which a header of the module's C file must declare (2.4). Inside its impls `Self` prints as the header names the struct, `struct tm` or `div_t`, however the impls name it. A Cove declaration of the same name wins, as for any C name. A Cove typedef names the C struct its chain of plain typedefs ends at: with `typedef struct tm Tm;`, `impl Tm` and `Tm::f()` work. A header's macro that names a type is no head, `impl MYINT` being an error that says so, but a typedef of it is: `typedef MYINT M;`, then `impl M`. `typeof`, written in a head or behind its typedef, is an error too, since Cove reads heads before it knows the types of names. The struct may be incomplete, as an opaque handle is (`typedef struct sqlite3 sqlite3;`), because methods receive a pointer.
- Static functions are called through a C or Cove typedef of the struct (`csize::square(3)`, `Tm::f()`) (3.4), or as `Self::f()` inside its impls.
- Inherent impls may be in any module, and each function name is defined once per struct program-wide (3.2), however the impls name the struct: with glibc, `FILE` and `struct _IO_FILE` are the same struct. The scope rule of 3.5 applies unchanged.
- Any module may hold `impl Tr for T`, `std::ops` traits included; a C struct has at most one impl of each trait in the whole program (3.3), but for operators between two types (8.8).
- Symbol names (3.6) take the impl's module in place of `T`'s path, and `T` as the impl names it, without `struct` or a module: `line` in `impl FILE` in module `io::ext` is `io__ext__FILE__line`, and `show` in `impl fmt::Show for struct tm` in module `app` is `app__tm__fmt__Show__show`.

## 3.8 Impls on built-in and pointer types

An impl block may also attach to a built-in arithmetic type or a pointer type, which then has methods and may implement traits, so it meets user bounds (8.7):

```cove
impl int {
    int squared() {
        return *self * *self;
    }
}

impl size_t {
    size_t doubled() {
        return *self * 2;
    }
}

impl char * {
    size_t len() {
        return strlen(*self);
    }
}

trait Hash {
    size_t hash();
}

impl Hash for const char * {
    size_t hash() {
        …
    }
}

int n = 6;
n.squared();    // main__int__squared(&n)
char *s = …;
s.len();        // main__char_ptr__len(&s)
```

- **Allowed types:** an unqualified built-in arithmetic type (`bool`, the `char` types, the integer types, `int128_t` and `uint128_t` included (7.10), `float`, `double`, `long double`), a vector type (7.11), a matrix type (7.17), or an unqualified pointer to one, or an unqualified pointer to a built-in type, qualified or not, `void` included, to a struct or instance, or to another such pointer. Pointers to unions, functions, arrays and enums, `bitint` and `complex` are left out. Any other type is an error: `impl const int`, `impl char *const`, `impl void`, `impl int (*)(int)`, `impl bitint(8)`, and `impl U *` for a union `U`.
- **Naming:** keywords and declarators as in a type name, `impl unsigned long`, `impl const char *`, `impl char **`, `impl FILE *`, `impl struct tm *`, `impl Point *`, `impl Stack<int> *`, or a C or Cove typedef that names an allowed type: `impl size_t` attaches to the type `size_t` names (`unsigned long` on LP64), and with `typedef int Index;`, `impl Index` to `int`. A macro and `typeof` are errors here as in 3.7. Impls that name one type alike share it: `impl size_t` and `impl unsigned long` may not both define `f` (3.2).
- `Self` is the type and `self` a pointer to it: in `impl char *`, `self` is a `char **`, or a `char *const *` in a const method.
- **Calls:** `x.m()` passes `&x`, or a copy in a one-element array when `x` is not an lvalue (3.4 step 6). With `impl int { int squared() }`, `impl char * { size_t len() }` and `impl char { bool is_digit() }` in module `main`:

    | Call | Lowers to |
    | --- | --- |
    | `n.squared()` with `int n` | `main__int__squared(&n)` |
    | `(2 + 3).squared()` | `main__int__squared((int[1]){ (2 + 3) })` |
    | `s.len()` with `char *s` | `main__char_ptr__len(&s)` |
    | `s.is_digit()` | `main__char__is_digit(s)` |
    | `(s + 1).is_digit()` | `main__char__is_digit((s + 1))` |
    | `pp.len()` with `char **pp` | `main__char_ptr__len(pp)` |

    `Tr::m(&x)` calls a trait's method too: with `impl Hash for int` and `impl Digest for int` both defining `hash`, `n.hash()` is ambiguous (3.4) and `Hash::hash(&n)` calls `Hash`'s.

- **Pointer levels:** for a method call `x.m(…)`, the receiver's pointer levels are visited from the outside in before auto-deref goes past them (4.1). The shallowest level whose type has an impl in scope that defines the method `m` decides; otherwise lookup goes on at the last, non-pointer level as before. `self` follows the depth: `&x` at depth 0, `x` at depth 1, `*x` at depth 2. Only calls look at pointer levels: `p.x` without a call keeps its meaning, whatever `impl Point *` defines.

    | Receiver `x` | Impls in scope | `x.m()` calls | `self` gets |
    | --- | --- | --- | --- |
    | `char *s` | `impl char *` defines `m` | the `char *` impl | `&s` |
    | `char *s` | `impl char *` lacks `m`; `impl char` defines it | the `char` impl | `s` |
    | `char **pp` | `impl char *` defines `m` | the `char *` impl | `pp` |
    | `Point *p` | `impl Point *` and `impl Point` both define `m` | the `Point *` impl | `&p` |
    | `Point *p` | only `impl Point` defines `m` | the `Point` impl | `p` |
    | `const char *c` | only `impl char *` | not found | — |

- **Exact types:** the receiver must have the impl's type, apart from its own top-level qualifiers; `.` converts nothing, so `impl const char *` does not apply to a `char *`.
- **Static functions** are called as `Self::f()` inside the type's impls, or through a typedef of the type, `Index::zero()` with `typedef int Index;` or `size_t::max()` (3.4); the type itself is no name before `::`, so `int::zero()` is a syntax error.
- **Trait impls** may be in any module, since these types belong to no module (3.5), with at most one impl per trait and type in the whole program: `impl Show for size_t` and `impl Show for unsigned long` in two modules are an error on LP64. An impl of a `std::ops` trait is an error, since C defines the operators of arithmetic, vector and pointer types, unless it is for an operator between the type and a struct, `impl ops::Mul<Money, Money> for double` (8.8).
- **Symbol names** (3.6) take the impl's module and the type's C-name form of 8.5: `squared` in `impl int` in module `main` is `main__int__squared`, `doubled` in `impl size_t` is `main__unsigned_long__doubled` on LP64, `len` in `impl char *` is `main__char_ptr__len`, `dot` in `impl Vec3` is `main__float_x3__dot` (7.11), `trace` in `impl float<4,4>` is `main__float_x4x4__trace` (7.17), and `hash` in `impl hash::Hash for const char *` in module `box` is `box__const_char_ptr__hash__Hash__hash`. A family impl's function takes the family's form, `T_x3`: `f` in `impl<T: ops::Float> T<3>` in module `main` is `main__T_x3__f`, and its copy for `float` `main__T_x3__f__float` (8.6). `Self` prints as C spells the type, `typeof(char *)` for a pointer, so `len`'s head is `size_t main__char_ptr__len(typeof(char *) *self)`.
