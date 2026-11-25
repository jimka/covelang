# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 8.6), built by each compiler present that has C23's auto (gcc 13, clang 18).
run=$(dirname "$0")/../run/generic_impls
cp "$run/main.cove" "$run/box.cove" "$run/wrap.cove" "$run/user.cove" source/
rm -rf source/net
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue
    rm -rf build
    prints "$(cat "$run/expected.txt")" "$COVE" run --cc "$cc" --cflag -pedantic-errors --cflag -Werror
done

# Calls of generic impl functions name their copies, the impl's arguments first (spec 8.6); an impl on one instance
# has functions of its own, also called from inside a generic copy, where they hide the generic's.
"$COVE" build
main=build/debug/c/main.c
grep -q 'box__Stack__push__int(&s, 4)' $main
grep -q 'box__Stack__map__int__double(&s, main__half)' $main
grep -q 'box__Stack__from__double__int(ints, 3, main__to_double)' $main
grep -q 'main__box__Stack__int__total(\[\[maybe_unused\]\] struct box__Stack__int \*self)' $main
grep -q '(struct box__Stack__int\[1\]){ box__Stack__of__int(6) }' $main
sed -n '/box__Stack__of__char(char x) {/,/^}/p' $main | grep -q 'main__box__Stack__char__push(&s, x)'

# A copy that calls the hiding function of a module its own module does not import includes that module's header.
sed -n '/box__Stack__of__char(char x) {/,/^}/p' build/debug/c/user.c | grep -q 'main__box__Stack__char__push(&s, x)'
grep -q '^#include "main.cove.h"$' build/debug/c/user.c

# A header whose inline copy calls a generic copy holds that copy too, guarded so a .c file that includes the header
# and uses the copy itself defines it once; a module of only generics has no .c.
grep -q '^#ifndef box__Stack__push__int__copy__$' build/debug/c/wrap.cove.h
grep -q '^#ifndef box__Stack__push__int__copy__$' $main
test ! -e build/debug/c/box.c

# Editing a generic impl's body compiles again every module whose code or header copies use it; user's copy of
# of<char> calls main's push, so user.o stays.
sed -i 's/void push(T x) { self.items\[self.count++\] = x; }/void push(T x) { self.items[self.count] = x; self.count++; }/' \
    source/box.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'main.o\nwrap.o')"
