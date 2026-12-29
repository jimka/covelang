# Vector types

`float<4>` is a SIMD vector of 4 `float` lanes, with C's operators lane by lane, swizzles and a `bool` from `==`. Rules: [spec 7.11](../spec/7-11-vector-types.md).

```cove
// vectors.cove
typedef float<3> Vec3;
typedef float<4> Vec4;

impl Vec3 {
    static Vec3 splat(float x) {
        return (Vec3){ x, x, x };
    }

    float dot(Vec3 other) const {
        Vec3 m = *self * other;

        return m.x + m.y + m.z;
    }
}

Vec4 point(Vec3 p) {
    return (Vec4){ p, 1 };
}

Vec3 ones() {
    return Vec3::splat(1);
}

bool same_xy(Vec4 a, Vec4 b) {
    return a.xy == b.xy;
}

bool same(Vec4 a, Vec4 b) {
    return a == b;
}
```
```c
// generated C, abridged; V2 is typeof(float __attribute__((vector_size(2 * sizeof(float)))))
typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) vectors__Vec3;    // in vectors.types.cove.h
typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) vectors__Vec4;
vectors__Vec3 vectors__float_x3__splat(float x) {
    return (vectors__Vec3){x, x, x};
}
float vectors__float_x3__dot(const typeof(float __attribute__((vector_size(4 * sizeof(float))))) *self, vectors__Vec3 other) {
    vectors__Vec3 m = *self * other;
    return m[0] + m[1] + m[2];
}
vectors__Vec4 vectors__point(vectors__Vec3 p) {
    return (vectors__Vec4){p[0], p[1], p[2], 1};
}
vectors__Vec3 vectors__ones(void) {
    return vectors__float_x3__splat(1);
}
bool vectors__same_xy(vectors__Vec4 a, vectors__Vec4 b) {
    { [[maybe_unused]] typeof(int __attribute__((vector_size(2 * sizeof(int))))) t;
      return ((t = ((V2){ a[0], a[1] } == (V2){ b[0], b[1] })), (bool)((t[0] & t[1]) != 0)); }
}
bool vectors__same(vectors__Vec4 a, vectors__Vec4 b) {
    { [[maybe_unused]] typeof(int __attribute__((vector_size(4 * sizeof(int))))) t;
      return ((t = (a == b)), (bool)((t[0] & t[1] & t[2] & t[3]) != 0)); }
}
```

**Why.** Game math wants `a + b` on 2, 3 and 4 lanes, and SIMD code wants it on 16 or 32. Since clang already compiles the `vector_size` extension to SSE, AVX or NEON, Cove types that extension rather than wrapping a library. A swizzle, as a compound literal of lane reads, compiles to the same single shuffle as `__builtin_shufflevector`, with no power-of-two limit.

`==` gives one `bool` because `if (pos == target)` is what game code means. The ordering comparisons keep SIMD's masks. A 3-lane vector takes 16 bytes because a register holds 4 lanes, and packed storage measured no slower.

Two vectors of different lane types do not mix: `v + n` with a `float<4> v` and an `int<4> n` is an error. C would read the bits of `n` as floats, without a warning, so an `n` of 1 would add 1.4e-45. The code has to say which of two things it means:

- `(float<4>)n` keeps the bits, as C's cast does;
- `__builtin_convertvector(n, float<4>)` converts each lane's value, 1 to 1.0f.

`int` and `unsigned` lanes do not mix either. C gives the result the type of the left operand. So whether it then divides as signed or unsigned would depend on the order, `n + u` or `u + n`.

A number beside a vector converts only where a lane holds it exactly, so `v * 0.5` stays and `v * share` with a `double share` needs `(float)share`. The C compiler refuses the same, but only when the program is built, and it lets a `double` beside a `float<2>` through, whose bytes it reads as two floats.

The lane count follows the type, so a vector needs no typedef. It reads like the generic types beside it (`Stack<int>`, `Pair<float<2>>`). And `<` followed by a number was free after a type: no type argument starts with a number, and no C expression puts a type before `<`.

**Cost.** None at run time beyond C's: the operators are the C compiler's. A value that a lowering reads more than once costs a local, which the compiler keeps in a register. A cast between lane types costs nothing, and `__builtin_convertvector` from `int` to `float` lanes is one instruction. `==` costs a reduction over the mask. For a mask of up to 16 bytes, clang turns that reduction into one mask move.

**Not chosen.**

- `[[vector(n)]]` on a typedef, Cove's first spelling: every vector type needed a typedef, so a parameter, cast or type argument could not name one directly.
- `float[<3>]` or built-in names such as `float3`: `[<` is new punctuation, and names do not scale to SIMD widths.
- `rgba` swizzles: two spellings of one thing.
- Converting unlike lanes by value, as C converts an `int` beside a `float`: the same line means something else in C, and the conversion would be an instruction that the source does not show.
- `==` as C's mask: `if (a == b)` would not compile.
- A statement expression `({ … })` for values read twice: not C23, as for `??`.
- A generated typedef per vector type without one: a registry, like the one for struct instances, for something `typeof` already spells.
- Reading the mask whole as one integer: it costs clang up to three instructions, where clang already turns the lane test into one mask move, as for `(b & 0x80) == 0`.
