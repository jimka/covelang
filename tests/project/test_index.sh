# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --index (docs/build.md, The editor index): a line per name, with what it is and where it is declared; the
# type of each declaration, the members of each type the lines name, whose impls each module can call, and what m::name
# reaches through each imported module; the same lines when the C names come from the header cache; an index after a type error or a broken body, none after an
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
decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|struct Point
use|source/main.cove|5|18|1|property|source/geo.cove|3|9|int
use|source/main.cove|5|26|1|property|source/geo.cove|4|9|int
use|source/main.cove|5|30|5|macro|source/calc.h|2|9|int
decl|source/main.cove|6|9|5|variable|source/main.cove|6|9|int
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
decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|int
decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|int
top|source/geo.cove|7|7|4|interface|source/geo.cove|7|7|
decl|source/geo.cove|8|9|4|method|source/geo.cove|8|9|int (const Self *)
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
export|source/geo.cove|Area|interface|source/geo.cove|7|7|0
export|source/geo.cove|Point|struct|source/geo.cove|2|8|0
member|struct Point|area|method|source/geo.cove|18|9|int (const struct Point *)
member|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)
member|struct Point|x|property|source/geo.cove|3|9|int
member|struct Point|y|property|source/geo.cove|4|9|int
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/geo.cove
scope|source/geo.cove|source/geo.cove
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

# Member and scope lines: composed fields, a struct no code reads a field of, an instance's fields and its generic
# impl's method, an impl on a pointer type, the declared types of parameters and a local, and two extension methods
# behind a hub: `hidden`, whose module the hub imports, is out of main's scope; `passed`, re-exported, is in it.
cat >source/shapes.cove <<'COVE'
struct Base {
    int id;
}

impl Base {
    int ident() const {
        return self.id;
    }
}

struct Circle {
    compose Base base;
    int r;
}

struct Pair<T> {
    T first;
    T second;
}

impl<T> Pair<T> {
    T *left() {
        return &self.first;
    }
}

impl char * {
    char head() const {
        return **self;
    }
}
COVE
printf 'import shapes { Base };\n\nimpl Base {\n    int hidden() const {\n        return 0;\n    }\n}\n' >source/hidden.cove
printf 'import shapes { Base };\n\nimpl Base {\n    int passed() const {\n        return 1;\n    }\n}\n' >source/passed.cove
printf 'import hidden;\nexport import passed;\n' >source/hub.cove
cat >source/main.cove <<'COVE'
import shapes { Circle, Pair };
import hub;

int area(const Circle *c, char *text) {
    Pair<int> pair = {};

    return 0;
}

int main() {
    return 0;
}
COVE
out=$(index)

for line in 'decl|source/main.cove|4|24|1|parameter|source/main.cove|4|24|const struct Circle *' \
    'decl|source/main.cove|4|33|4|parameter|source/main.cove|4|33|char *' \
    'decl|source/main.cove|5|15|4|variable|source/main.cove|5|15|struct Pair<int>' \
    'member|char *|head|method|source/shapes.cove|28|10|char (char *const *)' \
    'member|struct Base|hidden|method|source/hidden.cove|4|9|int (const struct Base *)' \
    'member|struct Base|id|property|source/shapes.cove|2|9|int' \
    'member|struct Base|ident|method|source/shapes.cove|6|9|int (const struct Base *)' \
    'member|struct Base|passed|method|source/passed.cove|4|9|int (const struct Base *)' \
    'member|struct Circle|base|composed|source/shapes.cove|12|18|struct Base' \
    'member|struct Circle|r|property|source/shapes.cove|13|9|int' \
    'member|struct Pair<int>|first|property|source/shapes.cove|17|7|int' \
    'member|struct Pair<int>|left|method|source/shapes.cove|22|8|T * (struct Pair<T> *)' \
    'member|struct Pair<int>|second|property|source/shapes.cove|18|7|int' \
    'scope|source/main.cove|source/main.cove' \
    'scope|source/main.cove|source/shapes.cove' \
    'scope|source/main.cove|source/hub.cove' \
    'scope|source/main.cove|source/passed.cove' \
    'scope|source/hub.cove|source/hidden.cove'; do
    grep -qxF "$line" <<<"$out"
done

[[ $out != *"scope|source/main.cove|source/hidden.cove"* ]]

# Export lines: what `lib::name` reaches. `lib` passes on `whole` whole, which passes on `deeper`, so `lib` writes a
# passes line and only what differs: its own names, the listed `kept` of `part` (not `dropped`), its own header's C
# names with the listed `__listed` (not `__secret`), its static `helper` marked, its `_helper`, which completion hides
# outside lib.cove, and `none` for `whole`'s static.
# `other`, which it imports without passing it on, gives it nothing.
printf 'int lib_c(int x);\nint __secret(void);\nint __listed(void);\n#define LIB_LIMIT 3\n' >source/lib.h
printf 'int deep_c(void);\n' >source/deep.h
cat >source/lib.cove <<'COVE'
export import whole;
export import part { kept };
import other;
import c "lib.h" { __listed };

int own(void) {
    return other_fn();
}

static int helper(void) {
    return 0;
}

int _helper(void) {
    return 6;
}
COVE
printf 'export import deeper;\n\nint whole_fn(void) {\n    return 1;\n}\n\nstatic int whole_helper(void) {\n    return 0;\n}\n' >source/whole.cove
printf 'import c "deep.h";\n\nint deeper_fn(void) {\n    return 2;\n}\n' >source/deeper.cove
printf 'int kept(void) {\n    return 3;\n}\n\nint dropped(void) {\n    return 4;\n}\n' >source/part.cove
printf 'int other_fn(void) {\n    return 5;\n}\n' >source/other.cove
printf 'import lib;\n\nint main() {\n    return lib::own() + lib::kept() + lib::LIB_LIMIT - 6;\n}\n' >source/main.cove
out=$(index)

for line in 'passes|source/lib.cove|source/whole.cove' \
    'passes|source/whole.cove|source/deeper.cove' \
    'export|source/lib.cove|LIB_LIMIT|macro|source/lib.h|4|9|0' \
    'export|source/lib.cove|__listed|function|source/lib.h|3|5|0' \
    'export|source/lib.cove|helper|function|source/lib.cove|10|12|1' \
    'export|source/lib.cove|kept|function|source/part.cove|1|5|0' \
    'export|source/lib.cove|lib_c|function|source/lib.h|1|5|0' \
    'export|source/lib.cove|own|function|source/lib.cove|6|5|0' \
    'export|source/lib.cove|_helper|function|source/lib.cove|14|5|0' \
    'export|source/lib.cove|whole_helper|none||0|0|0' \
    'export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0' \
    'export|source/deeper.cove|deep_c|function|source/deep.h|1|5|0' \
    'export|source/deeper.cove|deeper_fn|function|source/deeper.cove|3|5|0'; do
    grep -qxF "$line" <<<"$out"
done

for name in dropped other_fn __secret whole_fn deeper_fn deep_c; do
    [[ $out != *"export|source/lib.cove|$name|"* ]]
done

[[ $out != *"export|source/main.cove|"* ]]
