# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Every way a generic body reaches a type parameter bounded by ops::Float (spec 7.11, 7.13, 7.17, 8.4, 8.8), against
# the three kinds of the construct: C1 a `T`, C2 a vector `T<N>`, C3 a matrix `T<C,R>`. main.cove holds one function
# per run cell, called for `float` and for `double`; errors.cove one per error cell, every error a line of one check.
cat >source/main.cove <<'COVE'
import std::io;
import std::ops;

T r1c1<T: ops::Float>(T a, T x, T y) { return a * x + y; }
T r1c2<T: ops::Float>() { T<4> x = { 1, 2, 3, 4 }; T<4> y = { 2, 2, 2, 2 }; return (x * y + x).y; }
T r1c3<T: ops::Float>() { T<2,2> m = { { 1, 0 }, { 2, 1 } }; return (m + m * m)[1][0]; }
T r2c2<T: ops::Float>(T k) { T<4> v = { 1, 2, 3, 4 }; return (k * v / k + v).z; }
T r2c3<T: ops::Float>(T k) { T<2,2> m = { { 1, 0 }, { 2, 1 } }; return (m * k)[1][0]; }
T r3c1<T: ops::Float>(T x) { return x * 2 + 0.5; }
T r3c2<T: ops::Float>() { T<4> v = { 1, 2, 3, 3 }; return (v * 2).w; }
T r3c3<T: ops::Float>() { T<2,2> m = { { 1, 0 }, { 12, 1 } }; return (m * 0.5)[1][0]; }
T r4c1<T: ops::Float>(T a, T b) { return a < b ? b : a; }
T r5c1<T: ops::Float>(T x) { return -(+x); }
T r5c2<T: ops::Float>() { T<4> v = { -6, 0, 0, 0 }; return (-v).x; }
T r5c3<T: ops::Float>() { T<2,2> m = { { -6, 0 }, { 0, 1 } }; return (-m)[0][0]; }
T r6c1<T: ops::Float>(T x) { x += 1; x *= 2; return x; }
T r6c2<T: ops::Float>(T k) { T<4> v = { 1.5, 1.5, 1.5, 1.5 }; v *= k; v += v; return v.x; }
T r7c1<T: ops::Float>() { T z = 6; return z; }
int r8c1<T: ops::Float>(int n) { return (int)((T)n * 1.5); }
T r8c2<T: ops::Float>() { T<3> v3 = { 1, 2, 6 }; return ((T<4>)v3).z; }
T r9c1<T: ops::Float>(int c, T x) { return c ? x : 6; }
T r10c1<T: ops::Float>(T x) { T a[3] = { 1, 0.5, x }; return a[0] + a[1] + a[2]; }
T r10c2<T: ops::Float>() { T<3> v3 = { 3, 0, 0 }; T<4> w = { v3, 3 }; return w.x + w.w; }
T r10c3<T: ops::Float>() { T<2,2> m = { { 1, 6 }, { 0, 1 } }; return m[0][1]; }
T r11c2<T: ops::Float>() { T<4> v = { 1, 2, 0, 3 }; return v.x + v[1] + v.zw.y; }
T r11c3<T: ops::Float>() { T<2,2> m = { { 0, 1 }, { 5, 0 } }; return m[1][0] + m[0].y; }
unsigned long r12c1<T: ops::Float>() { return sizeof(T); }
unsigned long r12c2<T: ops::Float>() { return sizeof(T<3>); }
unsigned long r12c3<T: ops::Float>() { return sizeof(T<2,2>); }
T r13c1<T: ops::Float>(T x) { return x * 0.5; }
T<4> r13c2<T: ops::Float>(T<4> v) { return v * 0.5; }
T r13c3<T: ops::Float>(T k) { T<2,2> m = { { k, 0 }, { 0, k } }; return m[0][0]; }
T lerp<T: ops::Float>(T a, T b, [[exact]] T t = 0.5) { return a + (b - a) * t; }
U sum<U: ops::Add>(U a, U b) { return a + b; }
T r15c1<T: ops::Float>(T x) { return sum<T>(x, x); }
T r15c2<T: ops::Float>() { T<4> v = { 3, 0, 0, 0 }; return sum<T<4>>(v, v).x; }
T r16c1<T: ops::Float>(T x) { typedef T Real; Real r = x; return r; }
T r16c2<T: ops::Float>() { typedef T Real; Real<4> v = { 6, 0, 0, 0 }; return v.x; }

T r17<T: ops::Float>(T x) {
    T y = x;
    T<4> v = { y, 0, 0, 0 };
    T<2,2> m = { { v.x, 0 }, { 0, 1 } };
    return m[0][0];
}

void show(const char *cell, double f, double d) {
    io::printf("%s f %g\n", cell, f);
    io::printf("%s d %g\n", cell, d);
}

int main() {
    show("R1 C1", r1c1<float>(2, 3, 0.5), r1c1<double>(2, 3, 0.5));
    show("R1 C2", r1c2<float>(), r1c2<double>());
    show("R1 C3", r1c3<float>(), r1c3<double>());
    show("R2 C2", r2c2<float>(2), r2c2<double>(2));
    show("R2 C3", r2c3<float>(3), r2c3<double>(3));
    show("R3 C1", r3c1<float>(3), r3c1<double>(3));
    show("R3 C2", r3c2<float>(), r3c2<double>());
    show("R3 C3", r3c3<float>(), r3c3<double>());
    show("R4 C1", r4c1<float>(2, 6), r4c1<double>(2, 6));
    show("R5 C1", r5c1<float>(-6), r5c1<double>(-6));
    show("R5 C2", r5c2<float>(), r5c2<double>());
    show("R5 C3", r5c3<float>(), r5c3<double>());
    show("R6 C1", r6c1<float>(2), r6c1<double>(2));
    show("R6 C2", r6c2<float>(2), r6c2<double>(2));
    show("R7 C1", r7c1<float>(), r7c1<double>());
    show("R8 C1", r8c1<float>(4), r8c1<double>(4));
    show("R8 C2", r8c2<float>(), r8c2<double>());
    show("R9 C1", r9c1<float>(0, 1), r9c1<double>(0, 1));
    show("R10 C1", r10c1<float>(4.5), r10c1<double>(4.5));
    show("R10 C2", r10c2<float>(), r10c2<double>());
    show("R10 C3", r10c3<float>(), r10c3<double>());
    show("R11 C2", r11c2<float>(), r11c2<double>());
    show("R11 C3", r11c3<float>(), r11c3<double>());
    show("R12 C1", (double)r12c1<float>(), (double)r12c1<double>());
    show("R12 C2", (double)r12c2<float>(), (double)r12c2<double>());
    show("R12 C3", (double)r12c3<float>(), (double)r12c3<double>());
    float<4> fv = { 1, 2, 3, 4 };
    double<4> dv = { 1, 2, 3, 4 };
    show("R13 C1", r13c1<float>(12), r13c1<double>(12));
    show("R13 C2", r13c2<float>(fv * 4).y, r13c2<double>(dv * 4).y);
    show("R13 C3", r13c3<float>(6), r13c3<double>(6));
    show("R14 C1", lerp<float>(2, 10, 0.5), lerp<double>(2, 10));
    show("R15 C1", r15c1<float>(3), r15c1<double>(3));
    show("R15 C2", r15c2<float>(), r15c2<double>());
    show("R16 C1", r16c1<float>(6), r16c1<double>(6));
    show("R16 C2", r16c2<float>(), r16c2<double>());
    show("R17", r17<float>(6), r17<double>(6));

    return 0;
}
COVE

cat >errors.cove <<'COVE'
import std::ops;

T r4c2<T: ops::Float>(T<4> v, T<4> w) { return (v < w).x; }
T r4c3<T: ops::Float>(T<2,2> m, T<2,2> n) { return m < n; }
void r6c3<T: ops::Float>(T<2,2> m) { m += m; }
T r7c1<T: ops::Float>(double d) { T z = d; return z; }
void r7c2<T: ops::Float>(float<4> fv) { T<4> v = fv; }
void r7c3<T: ops::Float>(float<2,2> fm) { T<2,2> m = fm; }
void r8c2<T: ops::Float>(T<4> v) { float<4> f = (float<4>)v; }
T exact<T: ops::Float>(T a, [[exact]] T t = 0.1) { return a * t; }
U half<U: ops::Float>(U x) { return x / 2; }
int r15c1() { return half<int>(1); }
void r16c3<T: ops::Float>() { typedef T Real; Real<2,2> m; }
T r18c1<T: ops::Float>(T x, T y) { return x % y; }
int r18c1b<T: ops::Float>(T x) { return !x; }
int r18c1c<T: ops::Float>(T x) { if (x) { return 1; } return 0; }
T r19c1<T: ops::Float>() { T z = 16777217; return z; }
T r19c1b<T: ops::Float>() { T z = 1e300; return z; }
T<4> r19c2<T: ops::Float>(T<4> v) { return v * 1e300; }
double r6c1b<T: ops::Float>(T x) { double sum = 0; sum += x; return sum; }
T r19c1c<T: ops::Float>(T x) { return x * -2u; }
COVE

# ROW COL kind text: run, a line of `cove run`; error, a line of errors.cove and a text of an error there; emit, a
# line of main.cove's C, leading spaces aside; index, a line of `cove check --index`; none, why the cell is empty.
cells=$(cat <<'CELLS'
R1 C1 run R1 C1 f 6.5
R1 C1 run R1 C1 d 6.5
R1 C2 run R1 C2 f 6
R1 C2 run R1 C2 d 6
R1 C3 run R1 C3 f 6
R1 C3 run R1 C3 d 6
R2 C1 none R1 is a `T` with a `T`
R2 C2 run R2 C2 f 6
R2 C2 run R2 C2 d 6
R2 C3 run R2 C3 f 6
R2 C3 run R2 C3 d 6
R3 C1 run R3 C1 f 6.5
R3 C1 run R3 C1 d 6.5
R3 C2 run R3 C2 f 6
R3 C2 run R3 C2 d 6
R3 C3 run R3 C3 f 6
R3 C3 run R3 C3 d 6
R4 C1 run R4 C1 f 6
R4 C1 run R4 C1 d 6
R4 C2 error 3 '<' on 'T<4>' needs a lane mask
R4 C3 error 4 '<' does not take 'T<2,2>' and 'T<2,2>'
R5 C1 run R5 C1 f 6
R5 C1 run R5 C1 d 6
R5 C2 run R5 C2 f 6
R5 C2 run R5 C2 d 6
R5 C3 run R5 C3 f 6
R5 C3 run R5 C3 d 6
R6 C1 run R6 C1 f 6
R6 C1 run R6 C1 d 6
R6 C1 error 20 cannot convert 'T' to 'double': a type parameter converts only to and from itself; a cast converts it
R6 C2 run R6 C2 f 6
R6 C2 run R6 C2 d 6
R6 C3 error 5 '+=' does not take a matrix
R7 C1 run R7 C1 f 6
R7 C1 run R7 C1 d 6
R7 C1 error 6 cannot convert 'double' to 'T': a type parameter converts only to and from itself; a number literal becomes
R7 C2 error 7 cannot convert 'float<4>' to 'T<4>': a type parameter converts only to and from itself
R7 C3 error 8 cannot convert 'float<2,2>' to 'T<2,2>': a matrix converts only to and from its own type
R8 C1 run R8 C1 f 6
R8 C1 run R8 C1 d 6
R8 C2 run R8 C2 f 6
R8 C2 run R8 C2 d 6
R8 C2 error 9 a cast between a vector and another type keeps its bytes
R8 C3 none a matrix is a C struct, whose casts are today's error
R9 C1 run R9 C1 f 6
R9 C1 run R9 C1 d 6
R9 C2 none a vector beside a scalar in `?:` is an error, as for `float<4>`
R9 C3 none as C2
R10 C1 run R10 C1 f 6
R10 C1 run R10 C1 d 6
R10 C2 run R10 C2 f 6
R10 C2 run R10 C2 d 6
R10 C3 run R10 C3 f 6
R10 C3 run R10 C3 d 6
R11 C1 none a `T` has no members
R11 C2 run R11 C2 f 6
R11 C2 run R11 C2 d 6
R11 C3 run R11 C3 f 6
R11 C3 run R11 C3 d 6
R12 C1 run R12 C1 f 4
R12 C1 run R12 C1 d 8
R12 C2 run R12 C2 f 16
R12 C2 run R12 C2 d 32
R12 C3 run R12 C3 f 16
R12 C3 run R12 C3 d 32
R13 C1 run R13 C1 f 6
R13 C1 emit return x * 0.5f;
R13 C1 emit return x * 0.5;
R13 C2 run R13 C2 f 4
R13 C2 emit return v * 0.5f;
R13 C3 run R13 C3 f 6
R13 C3 emit cove_float_x2x2__ m = {{{k, 0}, {0, k}}};
R13 C3 emit cove_double_x2x2__ m = {{{k, 0}, {0, k}}};
R14 C1 run R14 C1 f 6
R14 C1 run R14 C1 d 6
R14 C1 error 10 is the constant 0.1, which 'float' does not hold exactly
R14 C2 none no `[[exact]]` vector parameter in spec 7.13
R14 C3 none as C2
R15 C1 run R15 C1 f 6
R15 C1 run R15 C1 d 6
R15 C1 error 12 only 'float' and 'double', unqualified, satisfy it
R15 C2 run R15 C2 f 6
R15 C2 run R15 C2 d 6
R15 C3 none a matrix satisfies no operator trait (spec 8.8)
R16 C1 run R16 C1 f 6
R16 C1 run R16 C1 d 6
R16 C2 run R16 C2 f 6
R16 C2 run R16 C2 d 6
R16 C3 error 13 a matrix's elements are written 'float' or 'double', or as a type parameter
R17 C1 index decl|source/main.cove|41|7|1|variable|source/main.cove|41|7|T||
R17 C2 index decl|source/main.cove|42|10|1|variable|source/main.cove|42|10|T<4>||
R17 C3 index decl|source/main.cove|43|12|1|variable|source/main.cove|43|12|T<2,2>||
R18 C1 error 14 '%' is not available for type parameter 'T'; its bound 'ops::Float' adds
R18 C1 error 15 '!' is not available for type parameter 'T'; its bound 'ops::Float' adds
R18 C1 error 16 a condition is not available for type parameter 'T'; its bound 'ops::Float' adds
R18 C2 none `%` on vectors of floating lanes is C's (vector-types gap)
R18 C3 none `%` on a matrix is today's matrix error
R19 C1 error 17 the literal '16777217' cannot be a 'T'
R19 C1 error 18 the literal '1e300' cannot be a 'T': 'T' may be 'float', where it would be infinite or zero
R19 C1 error 21 cannot convert 'unsigned int' to 'T': a type parameter converts only to and from itself
R19 C2 error 19 the literal '1e300' cannot be a 'T': 'T' may be 'float', where it would be infinite or zero
R19 C3 none the scalar of C3 converts as C2's
CELLS
)

ran=$("$COVE" run)
"$COVE" emit >/dev/null
emitted=$(cat build/debug/c/*.c | sed 's/^ *//')
index=$("$COVE" check --index source/main.cove | tr '\t' '|')
checked=$("$COVE" check errors.cove 2>&1 >/dev/null || true)

while read -r row column kind text; do
    case $kind in
        run) grep -qxF "$text" <<<"$ran" ;;
        error) grep -F "errors.cove:${text%% *}:" <<<"$checked" | grep -qF "${text#* }" ;;
        emit) grep -qxF "$text" <<<"$emitted" ;;
        index) grep -qxF "$text" <<<"$index" ;;
        none) ;;
    esac || { echo "cell $row $column failed: $kind $text" >&2; false; }
done <<<"$cells"

# These errors stop the build, so each is checked alone.
printf 'import std::ops;\n\nstruct P {\n    int x;\n}\n\nimpl ops::Float for P {}\n' >other.cove
fails "'P' takes no impl of 'Float' from std::ops: only 'float' and 'double' satisfy it (spec 8.8)" "$COVE" check other.cove
printf 'import std::ops;\n\nvoid f<T: ops::Float>() {\n    T<16> v;\n}\n' >other.cove
fails "so 'T<16>' does not fit; a 'T' bounded by 'ops::Float' counts as 'double', 8 bytes (spec 7.11)" "$COVE" check other.cove
printf 'import std::ops;\n\nvoid f<T: ops::Float>() {\n    typedef T V [[gnu::vector_size(16)]];\n}\n' >other.cove
fails "'gnu::vector_size' counts bytes, which differ between 'float' and 'double'" "$COVE" check other.cove
printf 'import std::ops;\n\nU half<U: ops::Float>(U x) { return x / 2; }\n\nfloat f(const float x) { return half<const float>(x); }\n' >other.cove
fails "'const float' does not satisfy the bound 'Float'" "$COVE" check other.cove
