# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 3.1): a const method's `self` is a pointer to const in its prototype, its header's
# inline copy and its impls on built-in and pointer types; const receivers pass their address, a receiver that is not
# an lvalue its copy, and operators pass a const left operand by address, in ordinary code and in a copy, and copy a
# volatile one (spec 8.8).
run=$(dirname "$0")/../run/const_methods
cp "$run/main.cove" "$run/geo.cove" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run
main=build/debug/c/main.c
grep -q 'int main__Vec__len(\[\[maybe_unused\]\] const struct main__Vec \*self)' $main
grep -q 'int main__int__doubled(\[\[maybe_unused\]\] const int \*self)' $main
grep -q 'int main__char_ptr__first(\[\[maybe_unused\]\] const typeof(char \*) \*self)' $main
grep -q 'int main__Box__get__int(\[\[maybe_unused\]\] const struct main__Box__int \*self)' $main
grep -q 'main__Vec__len(&c), main__Vec__len(p), main__Vec__len(\*pp), main__Vec__len(&h.v), main__Vec__len(&s.base)' $main
grep -q 'main__Vec__grow((struct main__Vec\[1\]){ main__make(4) })' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &z) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &b) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare((struct geo__Point\[1\]){ w }, &z) < 0' $main
grep -q 'int geo__Point__sum__inline__(\[\[maybe_unused\]\] const struct geo__Point \*self) {' build/debug/c/geo.cove.h
