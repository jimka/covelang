# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's module (spec 7.11): a vector typedef in each form, a swizzle as a compound literal of lane reads, an
# impl on a 3-lane vector, a generic copy that a typedef and a header's vector type share, and `==` reduced over the
# lanes Cove reads.
run=$(dirname "$0")/../run/vector_types
cp "$run/main.cove" "$run/simd.h" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run
main=build/debug/c/main.c
types=build/debug/c/cove_types.h
grep -qF 'typedef float main__Vec3 [[gnu::vector_size(4 * sizeof(float))]];' $types
grep -qF 'typedef float main__Vec8 [[gnu::vector_size(32)]];' $types
grep -qF '(typeof(float __attribute__((vector_size(2 * sizeof(float)))))){ v[1], v[0] }' $main
grep -qF 'main__float_x3__dot(&p, p)' $main
grep -qF 'main__twice__float_x4(s)' $main
grep -qF 'main__twice__float_x4(k)' $main
[ "$(grep -cF 'main__twice__float(' $main)" -eq 0 ]
grep -qE '\(\(cove_n[0-9]+_[0-9]+_0__ = \(a == c\)\), \(bool\)\(\(cove_n[0-9]+_[0-9]+_0__\[0\] & cove_n[0-9]+_[0-9]+_0__\[1\] & cove_n[0-9]+_[0-9]+_0__\[2\]\) != 0\)\)' $main

# A lane has no address, so a method on one gets a copy, and a volatile vector is read once into a temporary (7.11).
grep -qF 'main__float__doubled((float[1]){ v[1] })' $main
grep -qE 'cove_n[0-9]+_[0-9]+_0__ = vv, ' $main
grep -qE 'cove_n[0-9]+_[0-9]+_2__ = vv, ' $main
