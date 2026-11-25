# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 3.8): impls on built-in and pointer types and their C names, the receivers each call
# passes, a C struct's operator trait impl outside std::ops (spec 3.7), and a pointer type's trait impl reached by a
# bound in a copy (spec 8.7).
run=$(dirname "$0")/../run/builtin_impls
cp "$run/main.cove" "$run/box.cove" "$run/hash.cove" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run
main=build/debug/c/main.c
grep -q 'main__int__squared(\[\[maybe_unused\]\] int \*self)' $main
grep -q 'main__unsigned_long__doubled(\[\[maybe_unused\]\] unsigned long \*self)' $main
grep -q 'main__char_ptr__len(\[\[maybe_unused\]\] typeof(char \*) \*self)' $main
grep -q 'main__int__squared((int\[1\]){ (2 + 3) })' $main
grep -q 'main__char_ptr__len(&s)' $main
grep -q 'main__char__is_digit(s)' $main
grep -q 'main__char_ptr__len(pp)' $main
grep -q 'main__div_t__std__ops__Eq__equals(&a, &b)' $main
grep -q 'main__div_t__std__ops__Eq__equals(&a, (div_t\[1\]){ div(7, 2) })' $main
grep -q 'box__const_char_ptr__hash__Hash__hash(' $main

# An impl on a pointer type wins over auto-deref for calls only (spec 3.8), and a static function is `Self::f()`.
grep -q 'main__main__Point_ptr__which(&p), main__Point__which(&pt), main__Point__doubled_y(p), p->x, main__main__Point_ptr__x(&p)' $main
grep -q 'main__char_ptr__len((typeof(char \*)\[1\]){ (s + 1) })' $main
grep -q 'return \*self + main__int__zero();' $main
grep -q 'main__unsigned_long__tripled(&z)' $main
grep -q 'struct main__Box__double {' build/debug/c/cove_types.h
