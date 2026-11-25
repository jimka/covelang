# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 8.5): each copy of a function with a return type list returns a struct named after the
# copy, defined in the copy's prototype guard, also in a header whose inline copy calls it.
run=$(dirname "$0")/../run/generic_results
cp "$run/main.cove" "$run/vec.cove" "$run/user.cove" source/
rm -rf source/net
"$COVE" build
c=build/debug/c
sed -n '/^#ifndef vec__first__int__copy__$/,/^#endif$/p' $c/vec.cove.h | grep -q '^struct vec__first__int__ret { int _0; bool _1; };$'
sed -n '/^#ifndef vec__Vec__pop__int__copy__$/,/^#endif$/p' $c/main.c | grep -q '^struct vec__Vec__pop__int__ret {'
grep -q '^struct vec__Vec__paired__int__double__ret { double _0; int _1; };$' $c/main.c
grep -q '^\[\[maybe_unused\]\] static struct vec__Vec__pop__int__ret vec__Vec__pop__int(' $c/user.c
