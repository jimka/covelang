# Inlining, vectors and math

These features are for the code where a program spends its time.

- **Inlining across modules:** each module compiles to its own C file, so a call into another module is a real call unless the C compiler sees the body. Mark a small function `inline` to let every caller's C compiler see it, or put `[[inline]]` before a statement to inline every Cove call in it, marked or not:

```cove
// twice.cove
import std::io;

inline int twice(int x) {
    return 2 * x;
}

int main() {
    int n = 0;
    [[inline]] n = twice(twice(3));      // both calls inlined
    stdout.write_line("done");           // std::io's methods are inline
    io::printf("%d\n", n);

    return 0;
}
```

`[[inline]]` reports a call it cannot inline, such as one of the variadic `stdout.printf`. It forces a generic's call too, as in `[[inline]] list::Error e = v.push(x);`; [From C to Cove](../from-c/inlining-where-it-pays.md) shows where that pays.

- **Instruction sets chosen at run time:** `[[cpu("avx2")]]` before a function compiles it once more for AVX2, and each call runs that copy where the processor has AVX2, the copy for the build's flags elsewhere. Mark the function that holds the hot loop; the functions it calls inline into its copies. A release build warns where a copy gains nothing ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)).

- **Vector types:** a lane type with a lane count, `float<4>`, gives the C compiler's SIMD vectors, also without a typedef, which a header's `__m128` already is once its import lists it (`import c "immintrin.h" { __m128 };`), with C's operators lane by lane, swizzles, and methods and static functions through `impl Vec3` as for `int`, such as `Vec3::zero()`. `std::types` names the common ones, `types::Vec3f` and `types::Vec16u8` among them. A 3-lane vector takes 16 bytes, so keep packed data in `float[3]`. A cast such as `(float<4>)n` keeps an `int<4>`'s bits, and `__builtin_convertvector(n, float<4>)` converts its values; without either, mixing lane types is an error. The rules are in [spec 7.11](../spec/7-11-vector-types.md).

```cove
typedef float<2> Vec2;
typedef float<3> Vec3;
typedef float<4> Vec4;

Vec4 v = { 1, 2, 3, 4 };
Vec3 p = v.xyz;              // a swizzle: 1, 2, 3
v.zx = (Vec2){ 9, 8 };       // writes v.z and v.x
Vec4 h = { p, 1 };           // a spread: 1, 2, 3, 1
Vec4 s = v * 2 + h;          // lane by lane; the 2 applies to each lane
bool same = h == v;          // one bool: every lane equal
```

- **Matrix types:** `float<4,4>` is four columns of `float<4>`, as GLSL's `mat4`. `*` multiplies matrices and a matrix by a vector, and `v * m` is GLSL's row-vector product. `m[3]` is a column, with its swizzles, and `m[3][0]` an element; `std::types` names every shape, `types::Mat4f` and `types::Mat3x4f` among them. Static functions of `impl Mat4` are called as `Mat4::identity()`; the rules are in [spec 7.17](../spec/7-17-matrix-types.md).

```cove
typedef float<4,4> Mat4;
Mat4 model = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };   // columns, in order
model[3].xyz = (float<3>){ 4, 5, 6 };    // the translation column
float<4> p = model * v;
float<4> q = v * model;                  // lane c is dot(v, model[c])
```

- **Math:** `import std::math;` gives `v.dot(w)`, `v.normalize()`, `a.cross(b)`, `m.inverse()`, `Mat4f::perspective(…)`, `Mat4f::look_at(…)` and `math::Quatf` with `*`, `rotate` and `slerp`, each also for `double`; [std::math](../std/math.md) has the rest.

Next: [Generics](generics.md)
