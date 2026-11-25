# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 8.7, 8.8), built by each compiler present that has C23's auto (gcc 13, clang 18).
run=$(dirname "$0")/../run/generic_bounds
cp "$run/main.cove" "$run/box.cove" "$run/geo.cove" "$run/show.cove" source/
rm -rf source/net
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue
    rm -rf build
    prints "$(cat "$run/expected.txt")" "$COVE" run --cc "$cc" --cflag -pedantic-errors --cflag -Werror
done

# An operator on a bounded T keeps C's operator in a built-in type's copy and calls the impl's function, here its
# inline copy, in a struct's; ordinary code calls it too (spec 8.8). std::ops has no code, so no C file.
rm -f source/*.cove
cat > source/box.cove <<'COVE'
import std::ops;

T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }
COVE
cat > source/geo.cove <<'COVE'
import std::ops;

struct Point { int x; int y; }

impl ops::Ord for Point {
    inline int compare(const Self *other) const { return self.x < other.x ? -1 : self.x > other.x ? 1 : 0; }
}

impl ops::Add for Point {
    Self add(const Self *other) const {
        Self sum = { self.x + other.x, self.y + other.y };

        return sum;
    }
}
COVE
cat > source/main.cove <<'COVE'
import box;
import geo;
import c "stdio.h";

int main(void) {
    geo::Point p = { 1, 2 };
    geo::Point q = { 3, 4 };
    geo::Point r = p + q;
    printf("%d %d %d %d\n", box::max<int>(1, 2), box::max<geo::Point>(p, q).x, p < q, r.y);

    return 0;
}
COVE
prints "2 3 1 6" "$COVE" run
main=build/debug/c/main.c
grep -q 'return a < b ? b : a;' $main
grep -q 'geo__Point__std__ops__Ord__compare__inline__(&a, &b) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare__inline__(&p, &q) < 0' $main
grep -q 'geo__Point__std__ops__Add__add(&p, &q)' $main
test ! -e build/debug/c/std__ops.c
