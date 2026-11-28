# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --index (docs/build.md, The editor index): a line per name, with what it is and where it is declared; the
# same lines when the C names come from the header cache; an index after a type error or a broken body, none after an
# error that stops name resolution; the test build's files with --tests.

# index ARGS...: cove check --index ARGS, with `|` for each tab, as the expected lines below are written.
index() {
    "$COVE" check --index "$@" | tr '\t' '|'
}

printf 'int twice(int x);\n#define LIMIT 10\n' >source/calc.h
cat >source/geo.cove <<'COVE'
/** A point on the plane. */
struct Point {
    int x;
    int y;
}

trait Area {
    int area() const;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

impl Area for Point {
    int area() const {
        return self.x * self.y;
    }
}
COVE
cat >source/main.cove <<'COVE'
import geo { Point };
import c "calc.h";

int main() {
    Point p = { .x = 2, .y = LIMIT };
    int total = p.sum() + twice(p.x) + geo::Area::area(&p);

    return total - 36;
}
COVE

expected=$(cat <<'INDEX'
use|source/main.cove|1|8|3|namespace|source/geo.cove|1|1|
use|source/main.cove|1|14|5|struct|source/geo.cove|2|8|
top|source/main.cove|4|5|4|function|source/main.cove|4|5|
use|source/main.cove|5|5|5|struct|source/geo.cove|2|8|
decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|
use|source/main.cove|5|18|1|property|source/geo.cove|3|9|int
use|source/main.cove|5|26|1|property|source/geo.cove|4|9|int
use|source/main.cove|5|30|5|macro|source/calc.h|2|9|int
decl|source/main.cove|6|9|5|variable|source/main.cove|6|9|
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)
use|source/main.cove|6|33|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|6|35|1|property|source/geo.cove|3|9|int
use|source/main.cove|6|40|3|namespace|source/geo.cove|1|1|
use|source/main.cove|6|45|4|interface|source/geo.cove|7|7|
use|source/main.cove|6|51|4|method|source/geo.cove|18|9|
use|source/main.cove|6|57|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|8|12|5|variable|source/main.cove|6|9|int
top|source/geo.cove|2|8|5|struct|source/geo.cove|2|8|
decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|
decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|
top|source/geo.cove|7|7|4|interface|source/geo.cove|7|7|
decl|source/geo.cove|8|9|4|method|source/geo.cove|8|9|
use|source/geo.cove|11|6|5|struct|source/geo.cove|2|8|
top|source/geo.cove|12|9|3|method|source/geo.cove|12|9|Point
use|source/geo.cove|13|16|4|parameter|source/geo.cove|12|9|const struct Point *
use|source/geo.cove|13|21|1|property|source/geo.cove|3|9|int
use|source/geo.cove|13|25|4|parameter|source/geo.cove|12|9|const struct Point *
use|source/geo.cove|13|30|1|property|source/geo.cove|4|9|int
use|source/geo.cove|17|6|4|interface|source/geo.cove|7|7|
use|source/geo.cove|17|15|5|struct|source/geo.cove|2|8|
top|source/geo.cove|18|9|4|method|source/geo.cove|18|9|Point::Area
use|source/geo.cove|19|16|4|parameter|source/geo.cove|18|9|const struct Point *
use|source/geo.cove|19|21|1|property|source/geo.cove|3|9|int
use|source/geo.cove|19|25|4|parameter|source/geo.cove|18|9|const struct Point *
use|source/geo.cove|19|30|1|property|source/geo.cove|4|9|int
INDEX
)

# The first check reads calc.h through libclang and writes the header cache; the second reads the cache.
prints "$expected" index
test -s build/debug/c/cove-c-headers.cache
prints "$expected" index

# A type error: status 1, and the index is still printed.
sed -i 's/    return total - 36;/    return total - 36 + p.nosuch;/' source/main.cove
fails "has no member named 'nosuch'" "$COVE" check --index
[ "$status" -eq 1 ]
[[ $(index 2>/dev/null) == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
sed -i 's/ + p.nosuch;/;/' source/main.cove

# A syntax error in another function's body (cove check's recovery): the other bodies keep their records.
printf '\nint broken() { return 1 +; }\n' >>source/geo.cove
out=$(index 2>/dev/null)
[[ $out == *"top|source/geo.cove|23|5|6|function|source/geo.cove|23|5|"* ]]
[[ $out == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
sed -i '$d' source/geo.cove
sed -i '$d' source/geo.cove

# An error that stops name resolution: status 1 and no index at all.
sed -i 's/    return total - 36;/    return total - zz::f();/' source/main.cove
fails "unknown module 'zz'" "$COVE" check --index
[ -z "$("$COVE" check --index 2>/dev/null)" ]
sed -i 's/    return total - zz::f();/    return total - 36;/' source/main.cove
prints "$expected" index

# The test build: its test file and what it imports, not main.cove.
cat >source/geo_test.cove <<'COVE'
import std::test;
import geo { Point };

[[test]] void sums() {
    Point p = { 1, 2 };
    test::check(p.sum() == 3);
}
COVE
out=$(index --tests)
[[ $out == *"use|source/geo_test.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
[[ $out != *"source/main.cove|"* ]]

# A single file, and --index outside check.
mkdir loose
printf 'int main() {\n    int n = 0;\n\n    return n;\n}\n' >loose/one.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check --index one.cove | tr '\t' '|' >../one.idx)
grep -qx 'use|one.cove|4|12|1|variable|one.cove|2|9|int' one.idx
fails "'--index' belongs to 'cove check'" "$COVE" build --index
[ "$status" -eq 2 ]
