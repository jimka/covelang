# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's module (spec 7.17): the prelude's matrix structs, a matrix times a vector and a vector times a matrix
# as vector arithmetic on the columns, an impl and a generic instance named by the mangled form, a designated brace
# list in the struct's braces, a column subscript through the member `c`, and both operands held before the literal.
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
grep -qE '\(cove_n[0-9]+_[0-9]+_0__ = main__counted\(r\), cove_n[0-9]+_[0-9]+_1__ = main__counted\(r\), \(cove_float_x2x2__\)\{ \{ ' $main
