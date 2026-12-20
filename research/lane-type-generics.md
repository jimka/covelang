# One trait for float and double: generics over the lane type

Date: 2026-12-20. Scope: why `std::math` has two traits per concept, `FloatVector` and `DoubleVector`, `FloatMatrix`
and `DoubleMatrix`, and what Cove would need so that one trait, and one body per function, serves both element
types. Section 1 measures the twins in `lib/std/math.cove`. Section 2 shows what Cove accepts and rejects today.
Section 3 surveys other languages. Section 4 splits the problem into layers, and section 5 goes through the design of
each. Section 6 sketches `std::math` with the features, section 7 lists the alternatives not chosen, section 8 the
cost, section 9 the recommendation, and section 10 the questions for the user. The probe files were in the session's
scratchpad and were not kept; the code they ran is quoted. The probes ran on the debug compiler built on 2026-12-19.

## Summary

- **The twins are text copies.** `math.cove` has 3,595 lines. After renaming `float` to `double` and every `f` name
  to its `d` name, 1,465 of the 1,567 lines of the `double` traits, impls and quaternions match the `float` ones line
  for line: 93%. Of their 589 code lines, 46 differ, each on purpose: a faster or more accurate form measured for one
  element type.
- **The common cases already work.** A program that picks one precision with `typedef double Real;` calls
  `v.dot(w)` and `m.determinant()` on either, since both traits name their functions alike. A generic function over
  the shape for one precision, `float total<V: math::FloatVector>(V a, V b)`, compiles and runs. What fails is one
  function or impl for both precisions.
- **Three missing features block it**, at three layers:
    1. A trait cannot name its implementer's element type. Spec 3.3 gives traits no type parameters and spec 8 no
       associated types, so `float determinant()` and `double determinant()` cannot share a trait.
    2. A generic body cannot name a vector of a type parameter. Spec 7.11 rejects `T<3>`.
    3. An impl cannot cover a family of built-in types. Spec 8.6 has generic impls only for generic structs.
- **One trait is a small feature on its own.** With trait type parameters, `FloatMatrix` becomes `Matrix<float>`
  and `DoubleMatrix` `Matrix<double>`, and a bound `<X: math::Matrix<float>>` needs nothing else. It merges the two
  trait declarations, 338 lines, mostly doc comments. The six impls per family stay. The rest of the duplication,
  about 900 lines more, goes only with layers 2 and 3.
- **Prior art splits by when bodies are checked.** C++ and Zig check each instantiation and branch per type freely.
  Rust checks generic bodies once, as Cove does; it names element types by associated types (`std::simd`'s
  `SimdFloat` has `Scalar`, `Mask` and `Bits`). Rust's widely used math library glam generates concrete `f32` and
  `f64` types from templates instead of using generics. Odin writes `core:math/linalg` generically, with `where`
  clauses on the element type.
- **Recommended form, if Cove does it:**

    - a closed built-in bound `ops::Float`, satisfied by `float` and `double` only;
    - `T<N>` and `T<C,R>` for a `T` so bounded, and constants that convert to `T`;
    - trait type parameters, `trait Matrix<T>` with `impl Matrix<float> for Mat2f`, where a call that leaves `T` out
      reads it from the one impl the type has;
    - generic impls on vector and matrix families, `impl<T: ops::Float> Vector<T> for T<3>`;
    - per-function hiding, so that one element type keeps its measured form of a function.
- **Cost, estimated:** about 500 to 850 code lines in `src/`, against about 1,250 lines removed from `std::math` on
  `main`, and about 1,650 once `feature/std-math-array-functions` is merged, whose twelve functions come in both types.
  Every later addition would be written once. Spec 3.3, 7.11, 7.17, 8.4, 8.6 and 8.7 change. Nothing changes at run
  time: the copies are the twins' code.
- **Recommendation:** three plans: trait type parameters, then the bound and lane-type vectors, then family impls
  with hiding, followed by the `std::math` merge. `feature/std-math-array-functions` will not be merged for a while,
  so the work branches from it (user decision, 2026-12-20), and the merge covers its twins too.

## 1. The twins in `std::math`

`math.cove` holds a `float` half and a `double` half. Each half has the same parts:

| Part | `float` lines | `double` lines |
| --- | --- | --- |
| Constants and sine kernels (`_sincos_f`, `_sincos_d`, …) | 72–272 | 1848–2028 |
| Vector trait with its doc comments | 257–545 | 2012–2296 |
| Vector impls for 2, 3 and 4 lanes, and `cross` | 546–861 | 2297–2619 |
| Matrix trait with its doc comments | 862–914 | 2620–2672 |
| Matrix impls, constructors and camera matrices | 915–1542 | 2673–3304 |
| Quaternion struct and impls | 1543–1846 | 3305–3595 |

The constants and kernels differ by algorithm, not only by type. `_sincos_d` ports fdlibm after a three-part
Cody–Waite reduction, while the `float` kernels are Cephes'. They stay two functions in any design.

The rest compares line by line once the names are made alike. The comparison renamed `Vec3f` and `Vec3d` to one
name, `FloatVector` and `DoubleVector` to one, `float` and `double` to one, every `_f` and `_d` suffix, and dropped
the `f` of `float` literals:

| From the vector trait to the end | `float` | `double` | Differ |
| --- | --- | --- | --- |
| All lines | 1,574 | 1,567 | 109 and 102 |
| Code lines (no comment, no blank) | 586 | 589 | 43 and 46 |

The 46 differing code lines in the `double` half are these:

- **`sin`, `cos` and `sincos` on 2 lanes:** `float` has a 2-lane kernel, `_sincos2_f`; `double` spreads into 4 lanes.
- **The same on 3 lanes:** `float` reinterprets the `Vec3f` as a `Vec4f`, while `double` builds one with a brace
  list.
- **`Mat3`'s inverse:** `float` goes through `inverse_affine` of a 4×4; `double` uses three cross products (decision
  32 of `.agents/ssot/std-math.md`: the other form took about 4% longer).
- **`Mat4`'s determinant:** different pairings of the products.
- **`_cot_half`'s polynomial:** different degrees and coefficients.
- **`inverse_rigid`:** `float` transposes 4×4, `double` 3×3.
- **The quaternion's sign masks:** `INT32_MIN` in a `Vec4i` against `SIGN_BIT_D` in a `Vec4i64`.
- **`slerp`:** `float` has its own arc cosine; `double` calls libm's `acos`.
- **The quaternion product:** a different shuffle order, since `Quatd` has no AVX form.
- **Per-type constants:** `SLERP_NEAR_F` is 1e-3, `SLERP_NEAR_D` 1e-6.

So a merge must keep a per-type form for about one function in twelve. Section 5.4 covers how.

The doc comments differ in about 60 lines, mostly stated errors: 3.5e-7 in `float` against 1e-15 in `double`. A
merged doc comment states both.

The plan `std-math-array-functions` is implemented on `feature/std-math-array-functions`, not merged. It adds twelve
functions, "each in `float` and in `double`", in `math.cove` and in a new module, `std::math::arrays`. The same
comparison on the branch:

| Branch file | `double` half | Code lines differing |
| --- | --- | --- |
| `math.cove`, from the vector trait to the end | 1,815 lines (2248 to 4062), 230 more than on `main` | 46 of 639: the same 46 |
| `arrays.x86_64.cove`, the AVX2 copies of the loops | about 137 lines | 2 of 42 |
| `arrays/portable.cove`, the loops | 92 code lines, against 137 for `float` | 44: different by design |

The new functions in `math.cove` are pure twins, and so are the AVX2 copies. The portable loops are not: the
`float` ones work on 8 lanes at a time, `Vec8f32`, and the `double` ones on 4, `Vec4d`. Those stay two functions in
any design, as the sine kernels do.

## 2. Cove today

Each probe was a whole file run with `cove run`:

| Probe | Result |
| --- | --- |
| `trait Matrix<E> { E determinant() const; }` | `expected '{' to open the trait, found '<'` |
| `trait Matrix { typedef Elem; Elem determinant() const; }` | `only 'static' is allowed on a function in an impl or trait (spec 3.1)` |
| `T dot<T>(T<3> a, T<3> b)` | `a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T' (spec 7.11)` |
| `struct Arr<T, N> { T items[N]; }` | `'N' is a type, not a value` |
| `float first<V>(V a) { return a[0]; }` | `'[]' is not available for type parameter 'V'; …(spec 8.4)` |
| `T sum<T: Scalar + ops::Add>(…) { T s = T::zero(); … }` | `'T' in 'T::zero' is not a struct, trait or module` |
| `T twice<T: ops::Add>(T a) { return a + a; }` called with a `float<4>` | compiles and runs |
| `float total<V: math::FloatVector>(V a, V b) { return a.dot(b) + b.length(); }` with `Vec3f` and `Vec4f` | compiles and runs |
| `typedef double Real; typedef Real<3> Vec3; typedef double<4,4> Mat4;`, then `Mat4::translation(a)`, `moved.normalize().dot(a)`, `m.determinant()` | compiles and prints `1.707` |

The last three rows are the cases that work. A program that picks its precision once, as C programs do with a
`Real` typedef, needs nothing new. A generic over the shape works too, for one precision.

The `T::zero()` row matters for numeric generics: spec 8.7 says "a bound's static functions cannot be called yet".
A generic body therefore has no way to get a constant of its `T`, not even zero.

One more fact shapes the design. Cove leaves a call of a C builtin, such as `__builtin_elementwise_sqrt`, to the C
compiler: `int x = __builtin_elementwise_sqrt(a);` with a `float<4> a` is reported by clang, not by Cove. In a
generic body such a call passes Cove's check and is checked by clang in each copy. `std::math` calls these builtins
throughout.

## 3. Prior art

- **Rust** checks a generic body once, against its bounds, as Cove does (spec 8.4). It has both generic traits,
  `trait Add<Rhs>`, which a type may implement several times, and associated types, `Iterator::Item`, which an impl
  chooses once. The Rust Book contrasts the two: with a generic parameter a trait "can be implemented multiple times"
  for a type, while for `Iterator` "we can choose what the type of `Item` will be only once".
- **Rust's `std::simd`** (nightly) declares `struct Simd<T, const N: usize> where T: SimdElement`. Its trait
  `SimdFloat` has the associated types `Scalar`, `Mask`, `Bits` and `Cast<T>`, and is implemented for `Simd` of
  `f16`, `f32` and `f64`. So generic code over a float vector names its lane type as `V::Scalar` and its mask type
  as `V::Mask`.
- **Rust's glam**, a widely used graphics math library, does not use generics for this. Its README says "most code
  in `glam` is generated": templates in the repository, run by a separate generator, glam-codegen, write concrete
  types for each element type.
- **C++** checks each template instantiation separately, so a body may branch on its type and specialise freely.
  The price is errors reported at the instantiation, inside the library.
- **Zig** builds vector types with `@Vector(len, T)` and passes types as `comptime` parameters. It analyses each
  instantiation separately, as C++ does.
- **Odin** writes `core:math/linalg` generically over an array's length and element type:
  `vector_dot :: proc "contextless" (a, b: $T/[$N]$E) -> (c: E) where IS_NUMERIC(E)`, and `vector_normalize` with
  `where IS_FLOAT(E)`. `IS_FLOAT` is `intrinsics.type_is_float`: a built-in, closed test on the element type.

Three lessons for Cove:

1. A language that checks bodies once needs a way to name the element type. Rust has two: generic traits and
   associated types.
2. Odin's `where IS_FLOAT(E)` shows a closed, built-in test on the element type as the bound. It is enough for
   linear algebra.
3. Per-type forms are the hard part. Languages that check per instantiation branch inside the body. Rust's glam
   avoided the question by generating code.

## 4. The layers

Each layer removes a different part of the duplication:

| Layer | Feature | What it merges in `std::math` | Lines it saves |
| --- | --- | --- | --- |
| 1 | A trait names its implementer's element type | the two vector traits and the two matrix traits | about 338 |
| 2 | `T<N>` and `T<C,R>` in generic code, for a `T` bounded to `float` and `double` | nothing alone; makes 3 possible | 0 |
| 3 | Generic impls on a family of built-in types, with per-function hiding | the six impls per family, the inherent impls, the quaternions | about 900 more |

Layer 1 alone answers the literal question, one trait, but leaves six impls per family. Layer 3 needs layer 2,
since its bodies speak of `T<3>`. Layer 3 also needs layer 1, since one impl `impl<T: ops::Float> Vector<T> for T<3>`
must declare `T dot(Self other)` in one trait.

Layer 1 works alone for code that fixes its precision: `<V: math::Vector<float>>` is today's
`<V: math::FloatVector>`. Code generic over both precisions, `<V: math::Vector<T>, T: ops::Float>`, adds the results
of `dot` and compares them with constants. That needs arithmetic on `T` and constants of it, which is layer 2's
bound.

## 5. Design

### 5.1 Naming the element type in a trait: trait type parameters

A trait can speak of "the element type" in two ways. They differ in who names it, and where:

- **A trait type parameter** makes the element type an argument of the trait. Each impl writes it, and so does each
  bound.
- **An associated typedef** makes the element type a member that each impl defines once. A generic reads it from the
  type, `X::Element`, and its bound is just `X: Matrix`.

With a trait type parameter, `std::math`'s matrix trait reads:

```cove
trait Matrix<T> {
    Self transpose() const;
    T determinant() const;
    Self inverse() const;
}

impl Matrix<float> for Mat2f {
    inline Mat2f transpose() const { … }
    inline float determinant() const { … }
    inline Mat2f inverse() const { … }
}
```

Today's two traits map one for one: `FloatMatrix` is `Matrix<float>` and `DoubleMatrix` is `Matrix<double>`. Code
that fixes its precision, the common case, needs nothing beyond this feature:

```cove
bool invertible<X: math::Matrix<float>>(const X *m) {
    float d = m.determinant();

    return d > 1e-6f || d < -1e-6f;
}
```

With an associated typedef, the same function needs a way to say "whose `Element` is `float`". Rust writes that
`X: M<Element = f32>`, and Cove would need a rule for it too.

Code generic over both precisions carries the element type as an extra parameter, which only the bound mentions:

```cove
T total<X: math::Matrix<T>, T: ops::Float>(const X *m) {
    return m.determinant();
}
```

`total(&m)` with a `Mat3d m` cannot infer `T` under today's rules (spec 8.3), since no argument decides it. One new
rule closes that: spec 3.3 allows one impl of a trait per type, so `Mat3d` has exactly one `Matrix<…>` impl, and `T`
is read from it. With an associated typedef, `X::Element total<X: math::Matrix>(const X *m)` needs no new inference rule
but does need the rest of the associated-typedef machinery.

In Rust, a trait type parameter lets one type implement a trait several times: glam has `impl Mul<f32> for Vec3`
for `v * 2.0` beside `impl Mul<Vec3> for Vec3` for `v * w`. Spec 3.3 keeps one impl of a trait per type, whatever
its arguments, so in Cove the arguments are a function of the type. That is what lets inference read them.

The two forms side by side:

| | Trait type parameter | Associated typedef |
| --- | --- | --- |
| Trait | `trait Matrix<T> { T determinant() const; }` | `trait Matrix { typedef Element; Element determinant() const; }` |
| Impl | `impl Matrix<float> for Mat2f { … }` | `impl Matrix for Mat2f { typedef float Element; … }` |
| Bound, one precision | `<X: Matrix<float>>` | needs a new rule, as Rust's `Element = f32` |
| Bound, both precisions | `<X: Matrix<T>, T: ops::Float>` | `<X: Matrix>` |
| The element type in a body | `T` | `X::Element` |
| Inference of `total(&m)` | `T` read from `X`'s one impl, a new rule in 8.3 | nothing new |

Chosen: **trait type parameters** (user decision, 2026-12-20, section 10). They match today's two traits, they are
useful without layers 2 and 3, and the common case, code that fixes its precision, reads best with them.

The rules, in short:

- **In the trait:** `trait Name<T, U>` declares type parameters, which are type names in its functions. They may
  have bounds, `trait Vector<T: ops::Float>`, checked at each impl and each bound.
- **In each impl:** `impl Name<float> for Mat2f` gives the arguments, types an impl on one instance can name (spec
  8.2's list). The impl's functions conform with the arguments in place of the parameters, as they do with the type
  in place of `Self` today.
- **One impl per type:** a type has at most one impl of a trait, whatever its arguments, as spec 3.3 says today. So
  `impl Matrix<double> for Mat2f` beside `impl Matrix<float> for Mat2f` is an error.
- **In a bound:** `X: Matrix<float>`, or `X: Matrix<T>` with `T` a type parameter of the generic. `X` satisfies it
  when its impl of `Matrix` has those arguments. `X: Matrix` without arguments is an error, so every use states them.
- **Inference:** a type parameter that only a bound's trait arguments mention is read from the impl of the type the
  call decided: `total(&m)` with a `Mat3d m` decides `X = Mat3d`, and `Mat3d`'s impl gives `T = double`.
- **Names and qualified calls stay as they are:** an impl function is `<type>__<trait path>__m` (spec 3.6), since one
  impl per type needs no arguments in the name. `Matrix::determinant(&m)` finds `Mat3d`'s impl (spec 3.4).

### 5.2 Lane-type generics: the closed bound `ops::Float`

`T<4>` is an error today because a body checked once cannot know that `T` is a lane type. A bound can tell it.

`ops::Float` would be a trait of `std::ops` that the compiler knows by name, as it knows the operator traits (spec
8.8). `float` and `double` satisfy it, with no impl, and nothing else can: an impl of it is an error. Spec 8.8's
operator traits already work this way for built-in types. The set is closed, so the checker knows every type `T` can
be.

With `T: ops::Float`, a body may do these things with a `T`:

- **Arithmetic and comparisons, as C defines them on a floating type:** `+`, `-`, `*`, `/`, unary `-`, `<`, `==` and
  the others. No `%` and no bitwise operators, as for `float` itself.
- **Constants:** an arithmetic constant in an operation with a `T`, or initializing or assigned to one, converts to
  `T`, with no promotion to `double`. So `x * 0.5` stays `float` arithmetic in the `float` copy, as `x * 0.5f` does in
  the twin today. The copy for `float` prints a floating constant with an `f` suffix, so the literal rounds straight
  to `float`. A cast from the `double` constant would round twice, which differs in rare cases.
- **Vectors and matrices:** `T<N>` and `T<C,R>` are types, with spec 7.11's and 7.17's lane counts, operators,
  swizzles, subscripts and brace lists. The checker reads them as vectors and matrices whose lane type it does not
  know yet. Spec 7.17's rule that a matrix's element is the keyword `float` or `double` gains this one case.
- **Other types:** a `T` still converts to and from other types only by a cast, as spec 8.4 says.

This is checking once, with the closed set as the bound, not checking once per member. That fits the compiler: the
checker gives each expression one type (`Expr::sem`), and the backend substitutes each copy's arguments while it
prints, through its `Instances` registry. A vector whose lane type is a type parameter substitutes into
`float<4>`, which every existing lowering, the matrix products' forms included, prints as it does today.

Open in this design is the lane mask: `a < b` on two `T<4>` gives `int<4>` for `float` and `long<4>` for `double`.
The checker can give it a mask type of `T`, substituted per copy, which `&`, `|`, `^` and a cast back to `T<4>`
accept. `std::math`'s uses of masks are all among the per-type forms, so a first version could leave the mask to
those.

`ops::Float` is narrower than Odin's `IS_NUMERIC`. An integer bound, `ops::Integer`, could follow the same pattern
later; nothing in `std` needs it now.

### 5.3 Generic impls on vector and matrix families

`impl<T: ops::Float> T<3> { … }` and `impl<T: ops::Float> Vector<T> for T<3> { … }` attach to `float<3>` and
`double<3>`, as `impl<T> Stack<T>` attaches to each instance of a generic struct (spec 8.6). The rules carry over:

- **Satisfaction:** `double<3>` satisfies `Vector<double>` through the generic impl, because `double` satisfies its
  bound (spec 8.7).
- **Orphan rule:** a vector type belongs to no module, so any module may write such an impl, and each type has at
  most one impl of a trait in the program (spec 3.5).
- **Names:** a copy is named after the impl's argument, as spec 8.5 names copies today: `std__math__float_x3__Vector__dot`.
- **Static functions:** `Mat4d::perspective(…)` passes `double` as the impl's argument, as a typedef of an instance
  does today (spec 3.4).
- **Lane counts:** written as literals in the head. `impl<T: ops::Float, N> T<N>` would need integer parameters,
  which spec 8 defers. `std::math` would not gain from them anyway, since `dot` sums three lanes for `Vec3` and four
  for `Vec4` without reading the padding lane (spec 7.11).

### 5.4 Per-type forms: hiding one function

46 code lines keep a form measured for one element type. There are four ways to keep them:

1. **Hide one function.** An impl on one type, `impl Matrix<double> for double<3,3> { Self inverse() const { … } }`, defines
   only the functions it changes. Each hides the generic impl's function for that type, everywhere, generic copies
   included. Spec 8.6 already does this for an inherent function of an impl on one instance of a generic struct, with
   the same signature rule. The extension covers trait impl functions and families of built-in types.
2. **Hide the whole impl.** Spec 8.6's rule for trait impls today: an instance's own impl wins whole. `Vector` has
   21 functions, and `Vec2`'s `double` form differs in 6, so its whole impl would come back.
3. **Branch in the body**, as C++ and Zig do. Checking once rules it out: a branch that names `INT32_MIN` in a
   `Vec4i` does not check for a `T<4>` of unknown width, and `_Generic` on a `T` is an error (spec 8.4) for the same
   reason.
4. **Call a per-type kernel through the bound.** Only by a bound's static function, which spec 8.7 does not allow
   yet. It would put each kernel behind a trait implemented for `float` and for `double`: more declarations than the
   46 lines it serves.

`Mat3`'s inverse shows the difference between the first two. The generic impl, written once:

```cove
impl<T: ops::Float> math::Matrix<T> for T<3,3> {
    inline Self transpose() const { … }
    inline T determinant() const { … }

    // Through inverse_affine: the fastest form for float.
    inline Self inverse() const { … }
}
```

With option 1, the `double` form is one function:

```cove
// Three cross products: inverse_affine's form takes about 4% longer in double (ssot std-math, decision 32).
impl math::Matrix<double> for double<3,3> {
    inline Mat3d inverse() const {
        Vec3d r0 = self[1].cross(self[2]);
        Mat3d rows = { r0, self[2].cross(self[0]), self[0].cross(self[1]) };

        return rows.transpose() * (1 / self[0].dot(r0));
    }
}
```

`transpose` and `determinant` of a `Mat3d` still come from the generic impl. Every call of `inverse` on a `Mat3d`
calls the function above: `m.inverse()`, and also `m.inverse()` in the copy of a generic
`<X: math::Matrix<T>, T: ops::Float>` for `Mat3d`. So a direct call and a generic call always agree. The hiding function must have the generic one's signature
with `double` for `T`; `Mat3d inverse(bool fast) const` would be an error. Today such a partial impl is an error,
since an impl must define every function of its trait (spec 3.3). The new rule allows it only for a type that a
generic impl of the same trait covers, which supplies the rest.

With option 2, the `double` impl defines all three functions, copying `transpose` and `determinant` from the generic
impl:

```cove
impl math::Matrix<double> for double<3,3> {
    inline Mat3d transpose() const { … the generic body, copied … }
    inline double determinant() const { … the generic body, copied … }
    inline Mat3d inverse() const { … three cross products … }
}
```

For `Matrix` that costs two copied functions. For `Vec2`, where 6 of `Vector`'s 21 functions differ in `double`, it
brings back 15 copies. The twins would return in part.

Chosen: **hiding one function** (user decision, 2026-12-20, section 10). It is a small step from what spec 8.6 has, and the code reads as it does
today: the `double` form sits in an impl of its own, with the measurement that chose it. Its cost is that a reader
looks in two places to see what `Mat3d`'s functions do, though hover and go-to-definition would point to the hiding
function. It is specialisation restricted to whole functions with the same signature, where a generic impl of the
same trait covers the type. Spec 8 defers specialisation in general; this restricted form is the one the merge
needs.

## 6. `std::math` with the features

```cove
trait Vector<T: ops::Float> {
    T dot(Self other) const;
    Self normalize() const;
    Self lerp(Self other, T t) const;
    // …
}

impl<T: ops::Float> Vector<T> for T<3> {
    inline T dot(Self other) const {
        Self p = *self * other;

        return p.x + p.y + p.z;
    }

    inline Self lerp(Self other, T t) const {
        return *self + (other - *self) * t;
    }
    // …
}

trait Matrix<T: ops::Float> {
    Self transpose() const;
    T determinant() const;
    Self inverse() const;
}

impl<T: ops::Float> Matrix<T> for T<3,3> {
    // transpose, determinant, and inverse through inverse_affine, as Mat3f's today
}

impl Matrix<double> for double<3,3> {
    // Three cross products: inverse_affine's form takes about 4% longer in double (ssot std-math, decision 32).
    inline Mat3d inverse() const {
        Vec3d r0 = self[1].cross(self[2]);
        Mat3d rows = { r0, self[2].cross(self[0]), self[0].cross(self[1]) };

        return rows.transpose() * (1 / self[0].dot(r0));
    }
}

// Any square shape, float only: needs layer 1 alone.
bool invertible<X: math::Matrix<float>>(const X *m) {
    float d = m.determinant();

    return d > 1e-6f || d < -1e-6f;
}

// Any square shape, either precision: needs layer 2's bound for the constants.
bool invertible_any<X: math::Matrix<T>, T: ops::Float>(const X *m) {
    T d = m.determinant();

    return d > 1e-6 || d < -1e-6;
}
```

The quaternions become `struct Quat<T: ops::Float> { T<4> v; }` with `typedef Quat<float> Quatf;`. A generic struct
whose member is `T<4>` needs layer 2 only. Its per-type forms are `conjugate`, `slerp` and the product. They
would use spec 8.6's hiding as it stands: an impl on the instance `Quat<double>` hides the generic impl's function of the same
name, and its own `ops::Mul` impl wins over a generic one.

Callers change nothing: `Vec3f`, `Mat4d::perspective(…)`, `v.dot(w)` and `q.rotate(p)` keep their spelling. Code
that names a trait changes from `math::FloatVector` and `math::DoubleVector` to `math::Vector<float>` and
`math::Vector<double>`, and from `math::FloatMatrix` and `math::DoubleMatrix` to `math::Matrix<float>` and
`math::Matrix<double>`. Outside `std::math` and its tests, only documents,
plans and `.agents/ssot/` name the traits.

## 7. Alternatives not chosen

- **Associated typedefs**, `trait Matrix { typedef Element; … }` with `X::Element` in a body. Shorter in code generic
  over both precisions, `<X: Matrix>`, but code that fixes its precision needs a further rule, as Rust's
  `X: M<Element = f32>`. Under spec 3.3's one impl per type, trait type parameters give the same power (section 5.1).
- **Splitting each trait**: the element-free functions (`normalize`, `min`, `abs`, …) in one trait for all six
  vector types, the element-typed ones (`dot`, `length`, `lerp`, …) in one trait per type. The plan `std-math`
  rejected it: about 150 doc lines saved, one concept in two traits, and two bounds in generic code.
- **Generating the `double` half**, as glam does. A `.cove` file has no macros of its own (spec 7.1), and a generator
  under `tools/` would make `lib/std` partly generated: a second source of truth.
- **Vectors as generic structs**, `struct Vec<T, N>`. A struct has no vector operators and no SIMD lowering, and `N`
  needs integer parameters.
- **A built-in type operator**, such as `lanetype(V)` for any vector type `V`. It would name the lane type without
  layer 1, but only for built-in vectors. A user's trait over its own types could not use it, and it would still
  need layer 2 for arithmetic on the result.
- **Checking each copy**, as C++ and Zig do. It would allow branches per type, but it gives up spec 8.4's rule that
  a use never finds an error inside the generic. It also conflicts with the checker's one type per expression.

## 8. Cost

`src/`, estimated from the sizes of earlier generics plans: type-argument inference took 231 code lines, and
type-parameter defaults 366 against a budget of 140. These ranges are estimates, not measurements:

| Feature | Code lines in `src/` |
| --- | --- |
| `ops::Float`, constants that convert to `T`, `T<N>` and `T<C,R>` in generic bodies | 200 to 350 |
| Trait type parameters: parsing, conformance with the arguments, bounds `Tr<A>`, inference from a type's impl | 150 to 250 |
| Generic impls on vector and matrix families, per-function hiding of trait impl functions | 150 to 250 |
| Total | about 500 to 850, so roughly 800 to 1,300 lines in all |

`lib/std/math.cove` on `main`: about 1,250 lines fewer, a third of the file. The `double` traits, impls and
quaternions take 1,584 lines (2012 to 3595), 338 of them the two traits. About 300 would stay: the hidden functions of
section 5.4 with their doc comments, and the impl heads around them. That count is an estimate from the 46 differing
code lines and the functions that hold them.

With `feature/std-math-array-functions` merged, the `double` half of `math.cove` takes 1,815 lines with the same 46
differing code lines, so about 1,500 lines go. The AVX2 copies in `arrays.x86_64.cove` give about 130 more, about
1,650 in all. Every later function written once instead of twice adds to the saving.

Other costs:

- **Documents:** spec 3.3, 7.11, 7.17, 8.4, 8.6 and 8.7; a rationale page; `docs/std/math.md`; the API reference,
  which would show one trait per concept.
- **Editor:** `cove check --index` must list a family impl's functions under each type it covers, so that hover and
  completion on a `Vec3d` find them. The debugger is unaffected, since the types stay `float<3>` and `double<3>`.
- **Tests:** `math_test.cove` (1,593 lines) keeps running every case on both element types. It is what catches a
  per-type form that goes wrong.
- **Profiles:** the names file gives every copy of a generic one Cove name (ssot generics, known gaps). A profile
  would show `std::math::…::dot` where it shows `Vec3f`'s and `Vec3d`'s functions apart today.
- **Run time and code size:** none. The twins are `inline` functions in each translation unit, and the copies would
  be `static inline` copies in each module that uses them (spec 8.5). The C is the same.

## 9. Recommendation

On lines alone, the features gain a little: about 800 to 1,300 lines of compiler for about 1,650 lines of
`std::math` once the whole-array functions are merged. The twins cost nothing at run time, the tests catch one left
behind, and the common cases work: one precision per program by typedef, and generics over the shape.

`feature/std-math-array-functions` will not be merged for a while. When implementation starts, the work branches
from it (user decision, 2026-12-20), so the `std::math` merge also covers the twelve whole-array functions and the
AVX2 copies in `arrays.x86_64.cove`, and the saving is the 1,650 lines of section 8.

Three plans in this order, each usable alone:

1. **Trait type parameters.** One `Vector<T>` and one `Matrix<T>` trait in `std::math`, with today's impls, and
   bounds such as `<V: math::Vector<float>>`. This needs neither of the other plans.
2. **`ops::Float`, constants and `T<N>`, `T<C,R>` in generic functions and structs.** This merges the quaternions as
   `Quat<T>`, and gives users generic code over both precisions, `<V: math::Vector<T>, T: ops::Float>`.
3. **Generic impls on vector and matrix families, with per-function hiding.** Then the `std::math` merge.

## 10. Questions for the user

1. ~~**Whether and when.**~~ Decided: the work branches from `feature/std-math-array-functions` (see Decisions).
2. ~~**The element type in a trait.**~~ Decided: trait type parameters (see Decisions).
3. ~~**Per-type forms.**~~ Decided: hiding one function (see Decisions).
4. ~~**The bound's name.**~~ Decided: `ops::Float` (see Decisions).

## Decisions

- **The bound's name is `ops::Float`** (user decision, 2026-12-20), over `ops::Real`.
- **A trait names its element type by a type parameter**, `trait Matrix<T>` with `impl Matrix<float> for Mat2f`
  (user decision, 2026-12-20), over associated typedefs. A type keeps one impl of a trait, whatever its arguments,
  and a call that leaves a bound's trait argument out reads it from that impl (section 5.1).
- **Per-type forms hide one function** (user decision, 2026-12-20), over whole impls only. An impl of a trait on one
  type, such as `impl Matrix<double> for double<3,3>`, may define only some of the trait's functions. It may do so
  only where a generic impl of the trait covers the type. Each hides the generic function for that type everywhere, generic copies
  included, and must have its signature with the type's arguments in place (section 5.4). It is the one form of
  specialisation the merge needs; spec 8 defers the general case.
- **The work branches from `feature/std-math-array-functions`** (user decision, 2026-12-20), which will not be merged
  for a while. The `std::math` merge covers its whole-array functions too.

## Sources

- [The Rust Programming Language, Advanced Traits](https://doc.rust-lang.org/book/ch20-02-advanced-traits.html):
  associated types against generic parameters.
- [Rust `std::simd::Simd`](https://doc.rust-lang.org/std/simd/struct.Simd.html) and
  [`std::simd::num::SimdFloat`](https://doc.rust-lang.org/std/simd/num/trait.SimdFloat.html), nightly.
- [glam](https://github.com/bitshifter/glam-rs), README, and
  [glam-codegen](https://github.com/bitshifter/glam-codegen/blob/main/README.md).
- [Odin `core:math/linalg`, `general.odin`](https://github.com/odin-lang/Odin/blob/master/core/math/linalg/general.odin).
- [Zig documentation, Vectors](https://ziglang.org/documentation/master/#Vectors).
- Cove: `docs/spec/3-impl-blocks-and-traits.md` 3.3 to 3.5, `docs/spec/7-11-vector-types.md`,
  `docs/spec/7-17-matrix-types.md`, `docs/spec/8-generics.md`; `plans/implemented/std-math.md`, section on `double`,
  footnotes `traits` and `double`; `plans/std-math-array-functions.md`; `.agents/ssot/std-math.md`,
  `.agents/ssot/generics.md`; `lib/std/math.cove`.
