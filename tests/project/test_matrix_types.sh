# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's module (spec 7.17): the prelude's matrix structs, a matrix times a vector and a vector times a matrix
# as vector arithmetic on the columns, an impl and a generic instance named by the mangled form, a designated brace
# list in the struct's braces, a column subscript through the member `c`, both operands held before the literal, the
# prelude's choice of a product's form, the paired and halved forms, constant products without the paired form, and the
# same output from the forms optimized x86-64 builds choose, with SSE2 and with AVX2.
run=$(dirname "$0")/../run/matrix_types
cp "$run/main.cove" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run --cflag -pedantic-errors --cflag -Werror

main=build/debug/c/main.c
types=build/debug/c/cove_types.h
grep -qF 'typedef struct cove_float_x3x4__ { typeof(float __attribute__((vector_size(4 * sizeof(float))))) c[3]; } cove_float_x3x4__;' $types
grep -qF 'typedef struct cove_double_x2x2__ {' $types
grep -qF '(r.c[0] * x[0] + r.c[1] * x[1])' $main
grep -qF '){ r.c[0][0], r.c[1][0] } * x[0] + (' $main
grep -qF 'main__float_x2x2__trace(&r)' $main
grep -qF 'main__Mat4 m = {{[3] = {5, 6, 7, 1}}};' $main
grep -qF 'm.c[1][1] = 1' $main
grep -qF 'main__Pair__float_x2x2' $main
grep -qE '\(cove_n[0-9]+_[0-9]+_0__ = main__counted\(r\), cove_n[0-9]+_[0-9]+_1__ = main__counted\(r\), cove_x86__\(\(\(\(union \{ ' $main
grep -qF '#if defined(__OPTIMIZE__) && defined(__AVX__)' $types
grep -qF '#define cove_x86__(fast, other) other' $types
grep -qF 'main__Mat4 pm = (cove_avx__((((union { typeof(float __attribute__((vector_size(8 * sizeof(float))))) h[2]; cove_float_x4x4__ m; }){ .h = { (__builtin_shufflevector(p.c[0], p.c[0], 0, 1, 2, 3, 0, 1, 2, 3) * ' $main
grep -qF '}).m), ((cove_float_x4x4__){ { cove_x86__((((p.c[0] * m.c[0][0] + p.c[2] * m.c[0][2]) + (p.c[1] * m.c[0][1] + p.c[3] * m.c[0][3]))), (p.c[0] * m.c[0][0] + p.c[1] * m.c[0][1] + ' $main
grep -qF 'cove_double_x2x2__ dd = (cove_avx__((((union { typeof(double __attribute__((vector_size(4 * sizeof(double))))) h[1]; cove_double_x2x2__ m; }){ .h = { ' $main
grep -qF '(cove_x86__((__builtin_shufflevector((__builtin_shufflevector(r.c[0], r.c[1], 0, 1, 2, 3) * __builtin_shufflevector(x, x, 0, 0, 1, 1)), ' $main
grep -qE 'dv = \(cove_n[0-9]+_[0-9]+_1__ = .*, cove_avx__\(\(__builtin_shufflevector\(' $main
grep -qF 'main__Mat4 main__two_steps = ((cove_float_x4x4__){ { cove_x86__((((main__STEP.c[0] * main__STEP.c[0][0] + main__STEP.c[2] * main__STEP.c[0][2]) + (' $main
grep -qF 'static main__Mat4 squared = ((cove_float_x4x4__){ { cove_x86__((((' $main
grep -qF 'constexpr main__Mat4 folded = ((cove_float_x4x4__){ { cove_x86__((((' $main
[ "$(grep -o 'cove_avx__((' $main | wc -l)" = 9 ]

# Optimized x86-64 builds take the paired and halved forms, the first only 16-byte pairs, the second with AVX also
# 32-byte ones; each must print the same numbers as the columns. An Arm host keeps the columns, as the debug run does.
if [ "$(uname -m)" = x86_64 ]; then
    prints "$(cat "$run/expected.txt")" "$COVE" run --release --cflag -pedantic-errors --cflag -Werror \
        --cflag -Wall --cflag -Wextra
    if grep -qw avx2 /proc/cpuinfo && grep -qw fma /proc/cpuinfo; then
        prints "$(cat "$run/expected.txt")" "$COVE" run --release --cflag -march=x86-64-v3 \
            --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra
    fi
fi
