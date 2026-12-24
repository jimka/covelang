# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")

# cove check --index (docs/build/editor-index.md, The editor index): a line per name, with what it is, where it is
# declared and how it is used; the type of each declaration, its lines and its type's declaration, the receiver of each
# `.` and the members of each receiver, where each impl's head is, its trait and its type, whose impls each module can
# call, and what m::name reaches through each module; each file's blocks, module names and imported names, and the
# keywords; the same lines when the C names come from the header cache; an index after a type error or a broken body,
# which a partial line marks, none after an error that stops name resolution; unsaved text with --unsaved; the test
# build's files with --tests.

# index ARGS...: cove check --index ARGS, with `|` for each tab, as the expected lines below are written, without the
# keyword, importable, word and worddoc lines, which their own parts check.
index() {
    "$COVE" check --index "$@" | tr '\t' '|' | sed '/^keyword|/d; /^importable|/d; /^word|/d; /^worddoc|/d'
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
use|source/main.cove|1|8|3|namespace|source/geo.cove|1|1|||
use|source/main.cove|1|14|5|struct|source/geo.cove|2|8|||
top|source/main.cove|4|5|4|function|source/main.cove|4|5|int (void)||
use|source/main.cove|5|5|5|struct|source/geo.cove|2|8|||
decl|source/main.cove|5|11|1|variable|source/main.cove|5|11|struct Point||
use|source/main.cove|5|18|1|property|source/geo.cove|3|9|int|write|
use|source/main.cove|5|26|1|property|source/geo.cove|4|9|int|write|
use|source/main.cove|5|30|5|macro|source/calc.h|2|9|int|read|
decl|source/main.cove|6|9|5|variable|source/main.cove|6|9|int||
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point|read|
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|int (const struct Point *)|call|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)|call|
use|source/main.cove|6|33|1|variable|source/main.cove|5|11|struct Point|read|
use|source/main.cove|6|35|1|property|source/geo.cove|3|9|int|read|
use|source/main.cove|6|40|3|namespace|source/geo.cove|1|1|||
use|source/main.cove|6|45|4|interface|source/geo.cove|7|7|||
use|source/main.cove|6|51|4|method|source/geo.cove|18|9|int (const struct Point *)|call|
use|source/main.cove|6|57|1|variable|source/main.cove|5|11|struct Point|address|
use|source/main.cove|8|12|5|variable|source/main.cove|6|9|int|read|
block|source/main.cove|4|5|9|1|function
block|source/main.cove|4|12|9|1|block
dot|source/main.cove|6|18|0
dot|source/main.cove|6|34|0
top|source/geo.cove|2|8|5|struct|source/geo.cove|2|8|||
decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|int||Point
decl|source/geo.cove|4|9|1|property|source/geo.cove|4|9|int||Point
top|source/geo.cove|7|7|4|interface|source/geo.cove|7|7|||
decl|source/geo.cove|8|9|4|method|source/geo.cove|8|9|int (const Self *)||Area
use|source/geo.cove|11|6|5|struct|source/geo.cove|2|8|||
top|source/geo.cove|12|9|3|method|source/geo.cove|12|9|int (const struct Point *)||Point
use|source/geo.cove|13|16|4|parameter|source/geo.cove|12|12|const struct Point *|read|
use|source/geo.cove|13|21|1|property|source/geo.cove|3|9|int|read|
use|source/geo.cove|13|25|4|parameter|source/geo.cove|12|12|const struct Point *|read|
use|source/geo.cove|13|30|1|property|source/geo.cove|4|9|int|read|
use|source/geo.cove|17|6|4|interface|source/geo.cove|7|7|||
use|source/geo.cove|17|15|5|struct|source/geo.cove|2|8|||
top|source/geo.cove|18|9|4|method|source/geo.cove|18|9|int (const struct Point *)||Point::Area
use|source/geo.cove|19|16|4|parameter|source/geo.cove|18|13|const struct Point *|read|
use|source/geo.cove|19|21|1|property|source/geo.cove|3|9|int|read|
use|source/geo.cove|19|25|4|parameter|source/geo.cove|18|13|const struct Point *|read|
use|source/geo.cove|19|30|1|property|source/geo.cove|4|9|int|read|
block|source/geo.cove|12|9|14|5|method
block|source/geo.cove|18|9|20|5|method
block|source/geo.cove|12|21|14|5|block
block|source/geo.cove|18|22|20|5|block
block|source/geo.cove|8|13|8|14|prototype
dot|source/geo.cove|13|20|1
dot|source/geo.cove|13|29|1
dot|source/geo.cove|19|20|1
dot|source/geo.cove|19|29|1
binding|source/main.cove|geo|source/geo.cove
cdecl|source/calc.h|1|5
cdecl|source/calc.h|2|9
cprivate|source/main.cove|LIMIT|macro|source/calc.h|2|9
cprivate|source/main.cove|twice|function|source/calc.h|1|5
doc|source/geo.cove|2|8|1|1|1|29
export|source/geo.cove|Area|interface|source/geo.cove|7|7|0
export|source/geo.cove|Point|struct|source/geo.cove|2|8|0
export|source/main.cove|main|function|source/main.cove|4|5|0
impl|source/geo.cove|11|6||0|0|source/geo.cove|2|8
impl|source/geo.cove|17|15|source/geo.cove|7|7|source/geo.cove|2|8
implements|source/geo.cove|18|9|source/geo.cove|8|9
import|source/main.cove|Point|struct|source/geo.cove|2|8|0
importentry|source/main.cove|1|1|1|14|1|19|Point
importstmt|source/main.cove|1|1|1|8|1|11|1|11|1|12|1|20|1|21|geo|geo
importstmt|source/main.cove|2|1|0|0|0|0|0|0|0|0|0|0|2|18||
item|source/main.cove|6|51|0|6|56|6|58|none|0|0
list|source/geo.cove|12|9|12|12|12|13|0|0
list|source/geo.cove|18|9|18|13|18|14|0|0
list|source/geo.cove|8|9|8|13|8|14|0|0
list|source/main.cove|4|5|4|9|4|10|0|0
list|source/main.cove|6|19|6|22|6|23|0|0
list|source/main.cove|6|51|6|55|6|58|1|0
module|source/geo.cove|geo
module|source/main.cove|main
qualifier|source/main.cove|6|40
qualifier|source/main.cove|6|45
span|source/calc.h|1|5|1|1|1|0|0
span|source/calc.h|2|9|2|2|2|0|0
span|source/geo.cove|11|6|11|11|15|1|11
span|source/geo.cove|12|9|12|12|14|5|20
span|source/geo.cove|17|15|17|17|21|1|20
span|source/geo.cove|18|9|18|18|20|5|21
span|source/geo.cove|2|8|2|2|5|1|13
span|source/geo.cove|3|9|3|3|3|5|10
span|source/geo.cove|4|9|4|4|4|5|10
span|source/geo.cove|7|7|7|7|9|1|11
span|source/geo.cove|8|9|8|8|8|5|21
span|source/main.cove|4|5|4|4|9|1|11
span|source/main.cove|5|11|5|5|5|5|12
span|source/main.cove|6|9|6|6|6|5|14
tag|source/geo.cove|struct|Point|source/geo.cove|2|8
tag|source/main.cove|struct|Point|source/geo.cove|2|8
type|source/geo.cove|12|12|source/geo.cove|2|8
type|source/geo.cove|18|13|source/geo.cove|2|8
type|source/geo.cove|8|13|source/geo.cove|7|7
type|source/main.cove|5|11|source/geo.cove|2|8
member|0|area|method|source/geo.cove|18|9|int (const struct Point *)|0|1||1|
member|0|sum|method|source/geo.cove|12|9|int (const struct Point *)|0|1||1|
member|0|x|property|source/geo.cove|3|9|int|0|0||1|
member|0|y|property|source/geo.cove|4|9|int|0|0||1|
member|1|area|method|source/geo.cove|18|9|int (const struct Point *)|1|1||1|
member|1|sum|method|source/geo.cove|12|9|int (const struct Point *)|1|1||1|
member|1|x|property|source/geo.cove|3|9|int|1|0||1|
member|1|y|property|source/geo.cove|4|9|int|1|0||1|
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/geo.cove
scope|source/geo.cove|source/geo.cove
header|source/calc.h
rewrite|source/main.cove|46|50|Add a doc comment\t42\t42\t/**\\n *\\n *\\n * Returns:\\n * - `int`:\\n */\\n
rewrite|source/geo.cove|75|79|Add a doc comment\t69\t69\t/**\\n *\\n */\\n
rewrite|source/geo.cove|90|94|Add a doc comment\t82\t82\t    /**\\n     *\\n     *\\n     * Returns:\\n     * - `int`:\\n     */\\n
rewrite|source/geo.cove|128|131|Add a doc comment\t120\t120\t    /**\\n     *\\n     *\\n     * Returns:\\n     * - `int`:\\n     */\\n
INDEX
)

# The first check reads calc.h through libclang and writes the header cache; the second reads the cache.
prints "$expected" index
ls "$(header_cache)"/*.section >/dev/null
prints "$expected" index

# A struct named in a type parameter's default, in another module, is a use of it (spec 8.2).
printf 'import geo;\n\nstruct Holder<T, P = geo::Point *> { T v; P p; }\n' >source/holder.cove
index source/holder.cove | grep -qxF 'use|source/holder.cove|3|27|5|struct|source/geo.cove|2|8|||'
rm source/holder.cove

# A call that infers its type arguments records the callee's type with them put in, as the call that writes them (8.3).
printf 'T max<T>(T a, T b) { return a; }\n' >source/gen.cove
printf 'import gen;\n\nint larger(void) { return gen::max(1, 2) + gen::max<int>(3, 4); }\n' >source/infer.cove
out=$(index source/infer.cove)
grep -qxF 'use|source/infer.cove|3|32|3|function|source/gen.cove|1|3|int (int, int)|call|' <<<"$out"
grep -qxF 'use|source/infer.cove|3|49|3|function|source/gen.cove|1|3|int (int, int)|call|' <<<"$out"
rm source/gen.cove source/infer.cove

# A type error: status 1, and the index is still printed.
sed -i 's/    return total - 36;/    return total - 36 + p.nosuch;/' source/main.cove
fails "has no member named 'nosuch'" "$COVE" check --index
[ "$status" -eq 1 ]
[[ $(index 2>/dev/null) == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
sed -i 's/ + p.nosuch;/;/' source/main.cove

# Syntax errors in two other functions' bodies (cove check's recovery): the other bodies keep their records, and a
# partial line names each broken body at its function's name.
printf '\nint broken() { return 1 +; }\nint broken_too() {\n    int x = 1 y = 2;\n}\n' >>source/geo.cove
out=$(index 2>/dev/null)
[[ $out == *"top|source/geo.cove|23|5|6|function|source/geo.cove|23|5|"* ]]
[[ $out == *"use|source/main.cove|6|19|3|method|source/geo.cove|12|9|"* ]]
[ "$(grep -c '^partial|' <<<"$out")" -eq 2 ]
[[ $out == *"partial|source/geo.cove|23|5"* && $out == *"partial|source/geo.cove|24|5"* ]]
sed -i '22,$d' source/geo.cove

# An expression unfinished inside parentheses, as while it is typed, in each place that holds one, and in a body whose
# earlier statements are whole: every such body gives its error and its partial line, and no line for what it holds.
forms=(
    'return (a < );' 'return sizeof(a + );' 'return ( );' 'return ((a + ));' 'return (a, );' 'return (-);'
    'return (int)(a + );' 'return a ? (1 + ) : 2;' 'return (a ? );' 'return v[(a + )];' 'return twice((a + ));'
    'return pick<int>((a + ), 1);' 'int w[2] = { 1, (a + ) };' 'return ((struct Pair){ .x = }).x;'
    'struct Local { int z : (1 + ); };' 'enum Local { A = (1 + ) };' 'for (int i = (0 + ); ; ) { }'
    '{ int whole = a; whole++; } defer (a + );' 'static_assert((1 + ));' 'void (*made)(int) = (;'
)
mkdir forms
{
    printf 'struct Pair { int x; int y; };\nT pick<T>(T a, T b) { return a; }\nint twice(int a) { return a * 2; }\n'
    for i in "${!forms[@]}"; do
        printf 'int broken_%d(int a, int *v) { %s }\n' "$i" "${forms[i]}"
    done
    printf 'int main() { return twice(1); }\nimpl Pair { int broken_method() const { return (self.x + ); } }\n'
} >forms/forms.cove
fails "expected an expression, found ')'" "$COVE" check --index forms/forms.cove
[ "$status" -eq 1 ]
[ "$(grep -c ': error: ' <<<"$stderr")" -eq $((${#forms[@]} + 1)) ]  # and the method's
out=$("$COVE" check --index forms/forms.cove 2>/dev/null | tr '\t' '|') || true
[ "$(grep -c '^partial|' <<<"$out")" -eq $((${#forms[@]} + 1)) ]
[[ $out == *"use|forms/forms.cove|24|21|5|function|forms/forms.cove|3|5|"* ]]
# The bodies start after column 30 of lines 4 to 23; `word` lines are the text's keywords.
[ -z "$(awk -F'|' '$1 != "word" && $3 >= 4 && $3 <= 23 && $4 > 30' <<<"$out")" ]

# The syntax errors of a statement being typed are reported, and the body parses on, with no partial line: a member
# name missing after `.`, a `;` missing at a line's end, and a name missing after `::`.
cp source/main.cove main.saved
cat >source/main.cove <<'COVE'
import geo { Point };
import c "calc.h";

int main() {
    Point p = { .x = 2, .y = LIMIT };
    p.
    int total = twice(p.x)
    total = total + 1;
    Point::
}
COVE
fails "expected a member name, found 'int'" "$COVE" check --index
[[ $stderr == *"expected ';' after declaration, found 'total'"* && $stderr == *"expected a name after '::', found '}'"* ]]
[ "$(grep -c ': error: ' <<<"$stderr")" -eq 3 ]
out=$(index 2>/dev/null)
[[ $out != *"partial|"* ]]
[[ $out == *"use|source/main.cove|6|5|1|variable|source/main.cove|5|11|struct Point"* ]]
[[ $out == *"use|source/main.cove|8|13|5|variable|source/main.cove|7|9|int"* ]]
[[ $out == *"use|source/main.cove|9|5|5|struct|source/geo.cove|2|8|"* ]]

# A `;` missing at a file-scope initializer's line end, before a declaration that starts with a type's name, is
# reported once, and the declaration and the bodies after it keep their records.
cat >source/main.cove <<'COVE'
import geo { Point };

int start = 2
Point *last;

int main() {
    Point p = { .x = start, .y = 3 };

    return p.sum() + (last == nullptr);
}
COVE
fails "expected ';' after declaration, found 'Point'" "$COVE" check --index
[ "$(grep -c ': error: ' <<<"$stderr")" -eq 1 ]
[[ $(index 2>/dev/null) == *"use|source/main.cove|9|23|4|variable|source/main.cove|4|8|struct Point *|read|"* ]]
mv main.saved source/main.cove

# --unsaved: the index describes stdin's text of geo.cove, a line lower than the saved file, which stays as it was.
cp source/geo.cove geo.saved
(echo; cat source/geo.cove) >geo.buffer
(printf '%s source/geo.cove\n' "$(wc -c <geo.buffer)"; cat geo.buffer) | index --unsaved >unsaved.idx
grep -qF 'top|source/geo.cove|3|8|5|struct|source/geo.cove|3|8|' unsaved.idx
cmp source/geo.cove geo.saved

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
printf 'int f12(void);\n' >loose/two.cove
printf 'int f13(void);\n' >loose/three_test.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check --index one.cove | tr '\t' '|' >../one.idx)
grep -qx 'use|one.cove|4|12|1|variable|one.cove|2|9|int|read|' one.idx
# A single file's source root is its directory, so its other files are modules an import could name; only a project
# has test files, so none is marked (spec 7.8).
grep -qx 'importable|one.cove|one|0' one.idx
grep -qx 'importable|two.cove|two|0' one.idx
grep -qx 'importable|three_test.cove|three_test|0' one.idx
fails "'--index' belongs to 'cove check'" "$COVE" build --index
[ "$status" -eq 2 ]

# Member and scope lines: the members of each `.`'s receiver, by rank: a pointer's level, then a struct's fields and
# methods, then those its composed fields hold; an instance's fields and its generic impl's method with the
# instance's types, an impl on a pointer type, and two extension methods behind a hub: `hidden`, whose module the hub
# imports, is out of main's scope; `passed`, re-exported, is in it. Tag lines for the structs main names; impl lines for
# the generic impl, at the generic, the impl on a pointer type, at its `impl` keyword, with no type's declaration, and
# an extension impl.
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
printf 'import hidden;\nimport passed;\nexport passed;\n' >source/hub.cove
cat >source/main.cove <<'COVE'
import shapes { Circle, Pair };
import hub;

int area(const Circle *c, char *text) {
    Pair<int> pair = {};
    int n = c.r + pair.first + text.head();

    return n;
}

int main() {
    return 0;
}
COVE
out=$(index)

# members LINE COL: the member lines, without their number, of the type of the dot line at LINE:COL of main.cove.
members() {
    grep "^member|$(grep -oP "^dot\|source/main.cove\|$1\|$2\|\K\d+$" <<<"$out")|" <<<"$out" | cut -d'|' -f3-
}

[ "$(members 6 14)" = 'base|composed|source/shapes.cove|12|18|struct Base|1|0||1|
r|property|source/shapes.cove|13|9|int|1|0||1|
hidden|method|source/hidden.cove|4|9|int (const struct Base *)|2|1||1|base
id|property|source/shapes.cove|2|9|int|2|0||1|base
ident|method|source/shapes.cove|6|9|int (const struct Base *)|2|1||1|base
passed|method|source/passed.cove|4|9|int (const struct Base *)|2|1||1|base' ]
[ "$(members 6 23)" = 'first|property|source/shapes.cove|17|7|int|0|0||1|
left|method|source/shapes.cove|22|8|int * (struct Pair<int> *)|0|1||1|
second|property|source/shapes.cove|18|7|int|0|0||1|' ]
[ "$(members 6 36)" = 'head|method|source/shapes.cove|28|10|char (char *const *)|0|1||1|' ]

for line in 'decl|source/main.cove|4|24|1|parameter|source/main.cove|4|24|const struct Circle *||' \
    'decl|source/main.cove|4|33|4|parameter|source/main.cove|4|33|char *||' \
    'decl|source/main.cove|5|15|4|variable|source/main.cove|5|15|struct Pair<int>||' \
    'scope|source/main.cove|source/main.cove' \
    'scope|source/main.cove|source/shapes.cove' \
    'scope|source/main.cove|source/hub.cove' \
    'scope|source/main.cove|source/passed.cove' \
    'scope|source/hub.cove|source/hidden.cove' \
    'tag|source/main.cove|struct|Circle|source/shapes.cove|11|8' \
    'tag|source/main.cove|struct|Pair|source/shapes.cove|16|8' \
    'impl|source/shapes.cove|21|9||0|0|source/shapes.cove|16|8' \
    'impl|source/shapes.cove|27|1||0|0||0|0' \
    'impl|source/hidden.cove|3|6||0|0|source/shapes.cove|1|8'; do
    grep -qxF "$line" <<<"$out"
done

[[ $out != *"scope|source/main.cove|source/hidden.cove"* ]]

# Export lines: what `lib::name` reaches. `lib` passes on `whole` whole, which passes on `deeper`, so `lib` writes a
# passes line and only what differs: its own names, the listed `kept` of `part` (not `dropped`), its own header's C
# names, which its `export c` line passes on, with the listed `__listed` (not `__secret`), its static `helper` marked, its
# `_helper`, which completion hides outside lib.cove, and `none` for `whole`'s static. `deeper` keeps deep.h to itself:
# a `cprivate` line. Each export line of lib has an `exportstmt` line, and its path and entries `use` records.
# `other`, which it imports without passing it on, gives it nothing.
printf 'int lib_c(int x);\nint __secret(void);\nint __listed(void);\n#define LIB_LIMIT 3\n' >source/lib.h
printf 'int deep_c(void);\n' >source/deep.h
cat >source/lib.cove <<'COVE'
import whole;
import part { kept };
import other;
import c "lib.h" { __listed };
export { kept };
export whole;
export c "lib.h";

int own(void) {
    return other::other_fn();
}

static int helper(void) {
    return 0;
}

int _helper(void) {
    return 6;
}
COVE
printf 'import deeper;\nexport deeper;\n\nint whole_fn(void) {\n    return 1;\n}\n\nstatic int whole_helper(void) {\n    return 0;\n}\n' >source/whole.cove
printf 'import c "deep.h";\n\nint deeper_fn(void) {\n    return 2;\n}\n' >source/deeper.cove
printf 'int kept(void) {\n    return 3;\n}\n\nint dropped(void) {\n    return 4;\n}\n' >source/part.cove
printf 'int other_fn(void) {\n    return 5;\n}\n' >source/other.cove
printf 'import lib;\n\nint main() {\n    return lib::own() + lib::kept() + lib::LIB_LIMIT - 6;\n}\n' >source/main.cove
out=$(index)

for line in 'passes|source/lib.cove|source/whole.cove' \
    'passes|source/whole.cove|source/deeper.cove' \
    'export|source/lib.cove|LIB_LIMIT|macro|source/lib.h|4|9|0' \
    'export|source/lib.cove|__listed|function|source/lib.h|3|5|0' \
    'export|source/lib.cove|helper|function|source/lib.cove|13|12|1' \
    'export|source/lib.cove|kept|function|source/part.cove|1|5|0' \
    'export|source/lib.cove|lib_c|function|source/lib.h|1|5|0' \
    'export|source/lib.cove|own|function|source/lib.cove|9|5|0' \
    'export|source/lib.cove|_helper|function|source/lib.cove|17|5|0' \
    'export|source/lib.cove|whole_helper|none||0|0|0' \
    'export|source/whole.cove|whole_fn|function|source/whole.cove|4|5|0' \
    'cprivate|source/deeper.cove|deep_c|function|source/deep.h|1|5' \
    'exportstmt|source/lib.cove|5|1|5|16|0|0|0|0|' \
    'exportstmt|source/lib.cove|6|1|6|13|6|8|6|13|whole' \
    'exportstmt|source/lib.cove|7|1|7|17|0|0|0|0|' \
    'use|source/lib.cove|5|10|4|function|source/part.cove|1|5|||' \
    'use|source/lib.cove|6|8|5|namespace|source/whole.cove|1|1|||' \
    'export|source/deeper.cove|deeper_fn|function|source/deeper.cove|3|5|0'; do
    grep -qxF "$line" <<<"$out"
done

for name in dropped other_fn __secret whole_fn deeper_fn deep_c; do
    [[ $out != *"export|source/lib.cove|$name|"* ]]
done

grep -qxF 'export|source/main.cove|main|function|source/main.cove|3|5|0' <<<"$out"
[[ $out != *"export|source/main.cove|own|"* ]]

# Scope completion's lines: a block per function definition (`method` for one with `self`, `impl` for a static
# function of an impl), compound statement and
# `for`, a braceless `for` ending at its last token; a binding line per module name; an import line per name a list
# binds, renamed or not, `_` names included, and per name `*` binds, but none for `dup`, which two `*` imports give;
# the export lines of main, which nothing imports, with its static marked, and the cprivate lines of its own header's C
# names; the keywords.
printf 'int kit_c(int x);\n' >source/kit.h
cat >source/kit.cove <<'COVE'
import c "kit.h";
export c "kit.h";

struct Item {
    int weight;
}

int other_fn(void) {
    return 2;
}

int _kit_private(void) {
    return 3;
}
COVE
printf 'int dup(void) {\n    return 1;\n}\n\nint wa_only(void) {\n    return 2;\n}\n' >source/wa.cove
printf 'int dup(void) {\n    return 3;\n}\n' >source/wb.cove
printf '#define MAIN_LIMIT 4\n' >source/main.h
cat >source/main.cove <<'COVE'
import kit { Item, other_fn as renamed, _kit_private };
import wa { * };
import wb { * };
import c "main.h";

static int counter;

struct Box {
    int v;
}

impl Box {
    int get() const {
        return self.v;
    }
}

int sum(int n) {
    int total = 0;

    for (int i = 0; i < n; i++) {
        total += i;
    }

    for (int k = 0; k < n; k++) total += k;

    return total;
}

int main() {
    return sum(1) + renamed() + wa_only() + MAIN_LIMIT + kit_c(counter) - 10;
}

impl Box {
    static int zero() {
        return 0;
    }
}
COVE
out=$(index)

for line in 'block|source/main.cove|13|9|15|5|method' \
    'block|source/main.cove|18|5|28|1|function' \
    'block|source/main.cove|18|16|28|1|block' \
    'block|source/main.cove|21|5|23|5|block' \
    'block|source/main.cove|21|33|23|5|block' \
    'block|source/main.cove|25|5|25|43|block' \
    'block|source/main.cove|35|16|37|5|impl' \
    'binding|source/main.cove|kit|source/kit.cove' \
    'binding|source/main.cove|wa|source/wa.cove' \
    'binding|source/main.cove|wb|source/wb.cove' \
    'import|source/main.cove|Item|struct|source/kit.cove|4|8|0' \
    'import|source/main.cove|_kit_private|function|source/kit.cove|12|5|0' \
    'import|source/main.cove|renamed|function|source/kit.cove|8|5|0' \
    'import|source/main.cove|wa_only|function|source/wa.cove|5|5|0' \
    'cprivate|source/main.cove|MAIN_LIMIT|macro|source/main.h|1|9' \
    'export|source/main.cove|counter|variable|source/main.cove|6|12|1' \
    'export|source/kit.cove|kit_c|function|source/kit.h|1|5|0'; do
    grep -qxF "$line" <<<"$out"
done

[[ $out != *"import|source/main.cove|dup|"* ]]
[[ $out != *"import|source/main.cove|other_fn|"* ]]

# Unused imports: an `unused` line for an unused entry of a used import's list, for an unused `{ * }`, and for
# `std::libc::math`, which nothing names and which the file's own `import c` header `calc.h` does not rely on; none for
# an import used through `m::`, an impl in its module or one it re-exports, a C name a header's macro expands, or a C
# name through `m::`, nor for one an export line names (in shapes.cove); never for `import c`. With warn_unused_imports the same
# findings as warnings; after a type error one `unused` line with the error count, and no warning.
mkdir -p unused/source/shapes
printf '[project]\nname = "unused"\n' >unused/cove.project
printf 'int twice(int x);\n' >unused/source/calc.h
printf '#define SAY(s) puts(s)\n' >unused/source/say.h
printf 'import shapes::circle;\nexport shapes::circle;\n\nstruct Rect {\n    int w;\n}\n' >unused/source/shapes.cove
printf 'struct Circle {\n    int r;\n}\n\nimpl Circle {\n    int area() const {\n        return self.r;\n    }\n}\n' \
    >unused/source/shapes/circle.cove
printf 'import shapes::circle;\n\nimpl circle::Circle {\n    int twice() const {\n        return 2 * self.r;\n    }\n}\n' \
    >unused/source/ext.cove
printf 'int one(void) {\n    return 1;\n}\n\nint two(void) {\n    return 2;\n}\n' >unused/source/util.cove
printf 'int size(void) {\n    return 2;\n}\n\nint width(void) {\n    return 3;\n}\n' >unused/source/text.cove
cat >unused/source/main.cove <<'COVE'
import shapes;
import util { one, two };
import ext;
import std::libc::io;
import std::libc::stdlib as cstd;
import std::libc::math;
import text { * };
import c "calc.h";
import c "say.h";

int main() {
    shapes::Circle c = { 2 };
    int a = cstd::abs(-1);

    SAY("hi");

    return c.area() + c.twice() + one() + text::size() + a - 20;
}
COVE
out=$(cd unused && index)

for line in 'unused|source/main.cove|2|1|two|2|20' 'unused|source/main.cove|6|1||0|0' \
    'unused|source/main.cove|7|1|*|7|15'; do
    grep -qxF "$line" <<<"$out"
done

[[ $(grep -c '^unused' <<<"$out") == 3 ]]
printf '\n[build]\nwarn_unused_imports = true\n' >>unused/cove.project
(cd unused && "$COVE" check) 2>unused/warnings.txt
grep -qxF "source/main.cove:2:20: warning: 'two' is listed but never used (warn_unused_imports)" unused/warnings.txt
grep -qxF "source/main.cove:7:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)" \
    unused/warnings.txt
grep -qxF "source/main.cove:6:1: warning: 'math' is imported but never used (warn_unused_imports)" unused/warnings.txt
[[ $(grep -c 'warn_unused_imports' unused/warnings.txt) == 3 ]]
fails "'two' is listed but never used (warn_unused_imports) [-Werror]" bash -c 'cd unused && "$COVE" check -Werror'
out=$( (cd unused && index -Werror) 2>/dev/null) || true
[[ $(grep -c '^unused|source/main.cove|' <<<"$out") == 3 ]]
printf '\nint bad(shapes::Circle c) {\n    return c.nothing();\n}\n' >>unused/source/main.cove
out=$( (cd unused && index) 2>unused/warnings.txt) || true
grep -qxF 'unused|1' <<<"$out"
[[ $(grep -c '^unused' <<<"$out") == 1 ]]
[[ $(<unused/warnings.txt) != *warn_unused_imports* ]]

# A type a list names, used only before `::` to call its static function, keeps its entry.
mkdir -p unused2/source
printf '[project]\nname = "unused2"\n' >unused2/cove.project
printf 'struct Box {\n    int v;\n}\n\nimpl Box {\n    static int make() {\n        return 1;\n    }\n}\n' \
    >unused2/source/boxes.cove
printf 'import boxes { Box };\n\nint main() {\n    return Box::make() - 1;\n}\n' >unused2/source/main.cove
out=$(cd unused2 && index)
[[ $out == *scope\|* && $out != *unused\|* ]]

# What keeps an import, and what does not, each main.cove of the project unused3 by its exact unused lines, from an
# index that was printed: a trait impl on a built-in type that a bound of main needs, from a module only main imports,
# directly or through one or two other modules, whose imports of it each count as used though no bound of theirs
# needs it, as redundant imports do, and an import of that module unused when no bound needs the impl; a module import
# whose header the file's own
# `import c` header may rely on; a C struct tag, which keeps the import that brings it and no other, and a name no
# C file declares, `__func__`, which keeps none; an entry renamed by `as`, used by its alias;
# a name in an attribute's arguments, which counts by its C name, the [[export]]
# name of a function; a test file's `import std::test;` whose only mention is `[[test]]`; a
# listed trait named in the middle of `T::Tr::f`, and a listed generic and typedef named only as an impl's head.
mkdir -p unused3/source
printf '[project]\nname = "unused3"\n' >unused3/cove.project
printf 'trait Show {\n    int show() const;\n}\n' >unused3/source/show.cove
printf 'import show;\n\nint show_it<T: show::Show>(T x) {\n    return x.show();\n}\n' >unused3/source/gen.cove
printf 'import show;\n\nimpl show::Show for int {\n    int show() const {\n        return *self;\n    }\n}\n' \
    >unused3/source/intshow.cove
printf 'struct Point {\n    int x;\n}\n\nstruct Size {\n    int w;\n}\n' >unused3/source/geo.cove
printf 'int other(void) {\n    return 0;\n}\n' >unused3/source/more.cove
printf '[[export("util_one")]] void one(int *p) {\n    (void)p;\n}\n' >unused3/source/util.cove
printf 'int needs_file(FILE *f);\n#define NEEDS_OK 0\n' >unused3/source/needs.h
printf 'import intshow;\n\nint wrapped(void) {\n    return 0;\n}\n' >unused3/source/wrap.cove
unused_lines() {
    local out
    out=$(cd unused3 && index "$@")
    grep -q '^scope|' <<<"$out" || echo 'no index'
    grep '^unused' <<<"$out" || true
}
printf 'import gen;\nimport intshow;\n\nint main() {\n    return gen::show_it<int>(0);\n}\n' >unused3/source/main.cove
[[ $(unused_lines) == '' ]]
printf 'import gen;\nimport wrap;\n\nint main() {\n    return gen::show_it<int>(0);\n}\n' >unused3/source/main.cove
[[ $(unused_lines) == '' ]]
cp unused3/source/wrap.cove unused3/source/wrap2.cove
printf 'import gen;\nimport wrap;\nimport wrap2;\n\nint main() {\n    return gen::show_it<int>(0);\n}\n' >unused3/source/main.cove
[[ $(unused_lines) == '' ]]
rm unused3/source/wrap2.cove
printf 'import intshow;\n\nint main() {\n    return 0;\n}\n' >unused3/source/main.cove
[[ $(unused_lines) == 'unused|source/main.cove|1|1||0|0' ]]
printf 'import std::libc::io;\nimport c "needs.h";\n\nint main() {\n    return NEEDS_OK;\n}\n' >unused3/source/main.cove
[[ $(unused_lines) == '' ]]
cat >unused3/source/main.cove <<'COVE'
import std::libc::time;
import geo { Point, Size };
import more;

int main() {
    struct tm t = {};
    Point p = { 1 };

    return p.x + t.tm_sec - 1;
}
COVE
[[ $(unused_lines) == $'unused|source/main.cove|2|1|Size|2|21\nunused|source/main.cove|3|1||0|0' ]]
cat >unused3/source/main.cove <<'COVE'
import more;
import std::libc::io;

int main() {
    puts(__func__);

    return 0;
}
COVE
[[ $(unused_lines) == 'unused|source/main.cove|1|1||0|0' ]]
printf 'import geo { Point as P, Size as S };\n\nint main() {\n    P p = { 1 };\n\n    return p.x - 1;\n}\n' \
    >unused3/source/main.cove
[[ $(unused_lines) == 'unused|source/main.cove|1|1|Size|1|26' ]]
printf 'trait Make {\n    static int make();\n}\n' >unused3/source/traits.cove
printf 'import traits;\n\nstruct Spot {\n    int x;\n}\n\nimpl traits::Make for Spot {\n    static int make() {\n        return 7;\n    }\n}\n' \
    >unused3/source/spot.cove
printf 'struct Stack<T> {\n    T v;\n}\n\nstruct Cell {\n    int x;\n}\n\ntypedef struct Cell Pt;\n' >unused3/source/stack.cove
printf 'import spot { Spot };\nimport traits { Make };\n\nint main() {\n    return Spot::Make::make() - 7;\n}\n' \
    >unused3/source/main.cove
[[ $(unused_lines) == '' ]]
printf 'import stack { Stack };\n\nimpl Stack<int> {\n    int get() const {\n        return self.v;\n    }\n}\n' \
    >unused3/source/main.cove
printf '\nint main() {\n    return 0;\n}\n' >>unused3/source/main.cove
[[ $(unused_lines) == '' ]]
printf 'import stack { Pt };\n\nimpl Pt {\n    int get() const {\n        return self.x;\n    }\n}\n' >unused3/source/main.cove
printf '\nint main() {\n    return 0;\n}\n' >>unused3/source/main.cove
[[ $(unused_lines) == '' ]]
printf 'int main() {\n    return 0;\n}\n' >unused3/source/main.cove
printf 'import std::test;\n\n[[test]] void passes() {\n}\n' >unused3/source/main_test.cove
[[ $(unused_lines --tests) == 'unused|source/main_test.cove|1|1||0|0' ]]

keywords=$("$COVE" check --index | grep '^keyword' | tr '\t' '|')
grep -qx 'keyword|return' <<<"$keywords"
grep -qx 'keyword|int128_t' <<<"$keywords"
grep -qx 'keyword|self' <<<"$keywords"
grep -qx 'keyword|defer' <<<"$keywords"

# A word line at each keyword token, attribute name and word of an import or export line, in order, none in a comment,
# a literal or a skipped line; an attribute's key canonical, its arguments' keywords their own; a worddoc line for each
# line of every key's text, the shared text for a prefixed attribute without an entry; no word line at a name `c`
# or `as`.
mkdir -p words/source
printf '[project]\nname = "words"\n' >words/cove.project
cat >words/source/main.cove <<'COVE'
import std::io as out;
import c "math.h" link "m";
export c "math.h"; // struct in a comment
[[__nodiscard__, gnu::cold]] static int count(void) {
    return (int)sizeof("int");
}

[[gnu::const]] int twice(int x) {
    return x * 2;
}

[[gnu::aligned(alignof(long))]] static int slot = 0;

int main() {
#if 0
    int skipped = 0;
#endif
    return count() + twice(slot) - 4;
}
COVE
words=$(cd words && "$COVE" check --index | tr '\t' '|')
[[ $(grep '^word|source/main.cove|' <<<"$words") == 'word|source/main.cove|1|1|6|import
word|source/main.cove|1|16|2|as
word|source/main.cove|2|1|6|import
word|source/main.cove|2|8|1|c
word|source/main.cove|2|19|4|link
word|source/main.cove|3|1|6|export
word|source/main.cove|3|8|1|c
word|source/main.cove|4|3|13|[[nodiscard]]
word|source/main.cove|4|18|3|[[gnu::cold]]
word|source/main.cove|4|23|4|[[gnu::cold]]
word|source/main.cove|4|30|6|static
word|source/main.cove|4|37|3|int
word|source/main.cove|4|47|4|void
word|source/main.cove|5|5|6|return
word|source/main.cove|5|13|3|int
word|source/main.cove|5|17|6|sizeof
word|source/main.cove|8|3|3|[[gnu::const]]
word|source/main.cove|8|8|5|[[gnu::const]]
word|source/main.cove|8|16|3|int
word|source/main.cove|8|26|3|int
word|source/main.cove|9|5|6|return
word|source/main.cove|12|3|3|[[gnu::aligned]]
word|source/main.cove|12|8|7|[[gnu::aligned]]
word|source/main.cove|12|16|7|alignof
word|source/main.cove|12|24|4|long
word|source/main.cove|12|33|6|static
word|source/main.cove|12|40|3|int
word|source/main.cove|14|1|3|int
word|source/main.cove|18|5|6|return' ]]
# `c` and `as` as names, outside an import line, are no words.
mkdir names
printf 'int names(void) {\n    int c = 0;\n    int as = 1;\n\n    return c + as;\n}\n' >names/names.cove
[[ $(cd names && "$COVE" check --index names.cove | awk -F'\t' '$1 == "word" { print $6 }' | tr '\n' ' ') == 'int void int int return ' ]]
# Every key a word or keyword line names, and each import line word, has its text, whose last paragraph is its See:.
texts() {
    awk -F'|' -v key="$1" '$1 == "worddoc" && $2 == key' <<<"$words" | cut -d'|' -f3-
}
while read -r key; do
    texts "$key" | tail -n 1 | grep -q '^See: '
done < <(grep -E '^(word|keyword)\|' <<<"$words" | awk -F'|' '{ print $NF }' | sort -u; printf 'c\nas\npkg\nlink\n')
shared=$(texts '[[gnu::cold]]')
[[ $(texts '[[gnu::const]]') == "$shared" && $(texts '[[gnu::aligned]]') == "$shared" ]]
[[ $(texts '[[nodiscard]]') != "$shared" && $(texts '[[gnu::format]]') != "$shared" ]]
# Every entry has an example, in a fence before its See:, but the two attributes that clang ignores (words.h,
# NO_EXAMPLE); a shared text has none.
[[ $(cd names && "$COVE" check --index names.cove | awk -F'\t' '$1 == "worddoc" { keys[$2]; if ($3 ~ /^Example/) has[$2] }
    END { for (key in keys) if (!(key in has)) print key }' | sort | tr '\n' ' ') == '[[reproducible]] [[unsequenced]] ' ]]
[[ $shared != *Example* ]]
for key in while c '[[nodiscard]]' '[[gnu::format]]' '[[bench]]'; do
    label='Example:'
    [ "$key" != '[[bench]]' ] || label='Example (not run):'
    [[ $(texts "$key" | grep -A 1 '^Example') == "$label"$'\n```cove' ]]
    [[ $(texts "$key" | tail -n 3 | head -n 2) == '```' && $(texts "$key" | grep -c '^```') == 2 ]]
done
# An index written beside errors: a prefixed attribute Cove rejects has the shared text, which says so; an unknown one
# without a prefix, which has no text, has no word line.
printf 'void done(int *p) {\n    *p = 0;\n}\n\nint main() {\n    [[gnu::cleanup(done)]] int x = 1;\n    [[fallthrugh]] int y = 2;\n\n    return x + y;\n}\n' >names/rejected.cove
rejected=$(cd names && "$COVE" check --index rejected.cove 2>/dev/null | tr '\t' '|' || true)
attributes=$(awk -F'|' '$1 == "word" && $6 ~ /^\[\[/ { print $3 ":" $4 " " $6 }' <<<"$rejected" | tr '\n' ' ')
[[ $attributes == '6:7 [[gnu::cleanup]] 6:12 [[gnu::cleanup]] ' ]]
[[ $(awk -F'|' '$1 == "worddoc" && $2 == "[[gnu::cleanup]]"' <<<"$rejected" | cut -d'|' -f3-) == "$shared" ]]
grep -q 'Cove rejects .*`gnu::cleanup`' <<<"$shared"
# A prefix with no name after its `::`, the parser's error, has no word line, and the keyword after the list keeps its.
printf 'int main() {\n    [[gnu::]] int z = 3;\n\n    return z;\n}\n' >names/prefix.cove
prefix=$(cd names && "$COVE" check --index prefix.cove 2>/dev/null | tr '\t' '|' || true)
[[ $(awk -F'|' '$1 == "word" { print $3 ":" $4 " " $6 }' <<<"$prefix" | tr '\n' ' ') == '1:1 int 2:15 int 4:5 return ' ]]
# A list closed by one `]` skips nothing after it; a token its grammar does not allow ends it, and a name that no `(`,
# `,` or `]` follows is no attribute's.
printf 'int one() {\n    [[maybe_unused] int a = 1;\n\n    return a;\n}\n\nint two() {\n    [[::maybe_unused]] int b = 2;\n\n    return b;\n}\n\nint three() {\n    [[gnu:: int c = 3;\n\n    return c;\n}\n' >names/forms.cove
forms=$(cd names && "$COVE" check --index forms.cove 2>/dev/null | tr '\t' '|' || true)
[[ $(awk -F'|' '$1 == "word" { print $3 ":" $4 " " $6 }' <<<"$forms" | tr '\n' ' ') == '1:1 int 2:7 [[maybe_unused]] 2:21 int 4:5 return 7:1 int 8:24 int 10:5 return 13:1 int 14:13 int 16:5 return ' ]]
# A clang builtin, a name only the C compiler knows, has a word line at each use, keyed by its name, called, in a
# condition or a keyword clang knows as one, and none in a comment, a literal or a skipped line. One without an entry of
# its own, as `__builtin_offsetof`, has the shared text, which says that only the C compiler knows it; one with an entry
# has that text's first paragraph before its own See:, after its cost and its example.
mkdir -p builtins/source
printf '[project]\nname = "builtins"\n' >builtins/cove.project
cat >builtins/source/main.cove <<'COVE'
typedef float Vec4 [[gnu::vector_size(16)]];

struct Pair {
    int a;
    int b;
}

int main() {
    Vec4 v = { 1, 2, 3, 4 };
    Vec4 w = __builtin_shufflevector(v, v, 3, 2, 1, 0); // __builtin_expect
    const char *text = "__builtin_expect";
#if 0
    __builtin_unreachable();
#endif

    if (__builtin_expect(w[0] > 5, 0)) {
        __builtin_trap();
    }

    return (int)__builtin_offsetof(struct Pair, b) - 4 + (int)sizeof(text) - 8;
}
COVE
builtins=$(cd builtins && "$COVE" check --index | tr '\t' '|')
[[ $(awk -F'|' '$1 == "word" && $6 ~ /^__/ { print $3 ":" $4 ":" $5 " " $6 }' <<<"$builtins" | tr '\n' ' ') == \
    '10:14:23 __builtin_shufflevector 16:9:16 __builtin_expect 17:9:14 __builtin_trap 20:17:18 __builtin_offsetof ' ]]
builtin_text() {
    awk -F'|' -v key="$1" '$1 == "worddoc" && $2 == key' <<<"$builtins" | cut -d'|' -f3-
}
unlisted=$(builtin_text __builtin_trap)
[[ $(builtin_text __builtin_offsetof) == "$unlisted" && $(wc -l <<<"$unlisted") == 3 ]]
grep -q 'only the C compiler knows' <<<"$unlisted"
for key in __builtin_shufflevector __builtin_expect; do
    [[ $(builtin_text "$key" | tail -n 3 | head -n 1) == "$(head -n 1 <<<"$unlisted")" ]]
    builtin_text "$key" | tail -n 1 | grep -q '^See: '
    [[ $(builtin_text "$key" | grep -E '^(Cost:|Example|```|A clang|See:)' | cut -c1-7 | tr '\n' ' ') == \
        'Cost: Example ```cove ``` A clang See: [s ' ]]
done

# The names the first index left without a record or a target: import path segments, before a module that was not
# loaded too, and a module renamed by `as`; a C name in a module import's list and in a C header's; an enum's underlying
# Cove typedef; the heads of impls on a C struct tag, a C typedef's pointer, an instance and a C typedef through `m::`;
# `self`, at its method's `(`; a C struct's member and tag and a C enum's tag, at their places in the header; `io` before
# a C name; a label and its `goto`; a C struct's tag line; a C typedef's lines and its type's declaration; `Self`,
# `Self::`, `self`'s type and a written `box_t::` to what the impl's head names, the typedef or the tag; the same lines
# again from the header cache.
mkdir -p g/source g/source/util
printf '[project]\nname = "g"\n' >g/cove.project
printf 'struct box {\n    int w;\n};\n\ntypedef struct box box_t;\n\nint util_c(void);\nint __box_secret(void);\nenum shade { LIGHT };\n' >g/source/box.h
printf 'import c "box.h";\nexport c "box.h";\n\nint one(void) {\n    return 1;\n}\n' >g/source/util.cove
printf 'int size(void) {\n    return 2;\n}\n' >g/source/util/text.cove
cat >g/source/main.cove <<'COVE'
import std::libc::io;
import util::text as words;
import util { util_c };
import c "box.h" { __box_secret };
import std::types;

typedef uint8_t Byte;

enum Tone : Byte {
    DARK,
}

impl struct box {
    int width() const {
        return self.w;
    }
}

impl box_t * {
    int twice() const {
        return 2 * (*self).w;
    }
}

struct Pair<T> {
    T a;
}

impl Pair<int> {
    int first() const {
        return self.a;
    }
}

int main() {
    struct box b = { .w = 2 };
    io::printf("%d\n", b.w);
    goto done;
done:
    return words::size() + util_c() - 2;
}

impl util::box_t {
    int height() const {
        return self.w;
    }
}

enum shade fallback = LIGHT;

impl box_t {
    static int unit() {
        return 1;
    }

    int scaled() const {
        Self copy = *self;

        return Self::unit() * copy.w;
    }
}

int use_unit(void) {
    return box_t::unit();
}

impl struct box {
    static int zero() {
        return 0;
    }

    int plain() const {
        Self same = *self;

        return Self::zero() + same.w;
    }
}

impl struct box * {
    static int none() {
        return 0;
    }

    int deep() const {
        Self same = *self;

        return Self::none() + same->w;
    }
}
COVE

for run in libclang cache; do
    out=$(cd g && index)

    for line in 'use|source/main.cove|1|8|3|namespace||0|0|||' \
        'use|source/main.cove|2|8|4|namespace|source/util.cove|1|1|||' \
        'use|source/main.cove|2|14|4|namespace|source/util/text.cove|1|1|||' \
        'use|source/main.cove|3|15|6|function|source/box.h|7|5|||' \
        'use|source/main.cove|4|20|12|function|source/box.h|8|5|||' \
        'use|source/main.cove|9|13|4|type|source/main.cove|7|17|||' \
        'use|source/main.cove|13|13|3|struct|source/box.h|1|8|||' \
        'use|source/main.cove|15|16|4|parameter|source/main.cove|14|14|const struct box *|read|' \
        'use|source/main.cove|15|21|1|property|source/box.h|2|9|int|read|struct box' \
        'use|source/main.cove|19|6|5|type|source/box.h|5|20|||' \
        'use|source/main.cove|29|6|4|struct|source/main.cove|25|8|||' \
        'use|source/main.cove|36|12|3|struct|source/box.h|1|8|||' \
        'use|source/main.cove|38|10|4|label|source/main.cove|39|1|||' \
        'decl|source/main.cove|39|1|4|label|source/main.cove|39|1|||' \
        'use|source/main.cove|43|6|4|namespace|source/util.cove|1|1|||' \
        'use|source/main.cove|43|12|5|type|source/box.h|5|20|||' \
        'use|source/main.cove|49|6|5|enum|source/box.h|9|6|||' \
        'type|source/main.cove|14|14|source/box.h|1|8' \
        'type|source/main.cove|20|14|source/box.h|5|20' \
        'use|source/main.cove|57|9|4|type|source/box.h|5|20|||' \
        'type|source/main.cove|56|15|source/box.h|5|20' \
        'use|source/main.cove|59|16|4|type|source/box.h|5|20|||' \
        'use|source/main.cove|64|12|5|type|source/box.h|5|20|||' \
        'use|source/main.cove|73|9|4|struct|source/box.h|1|8|||' \
        'use|source/main.cove|75|16|4|struct|source/box.h|1|8|||' \
        'use|source/main.cove|85|9|4|type|source/box.h|1|8|||' \
        'use|source/main.cove|87|16|4|type|source/box.h|1|8|||' \
        'type|source/main.cove|84|13|source/box.h|1|8' \
        'tag|source/main.cove|struct|box|source/box.h|1|8' \
        'span|source/box.h|5|20|5|5|5|0|0' \
        'type|source/box.h|5|20|source/box.h|1|8'; do
        grep -qxF "$line" <<<"$out" || { echo "$run: missing $line" >&2; false; }
    done

    grep -q '^use|source/main.cove|37|5|2|namespace|.*std/libc/io.cove|1|1|||$' <<<"$out"
    grep -qxF "member|$(grep -oP '^dot\|source/main.cove\|37\|25\|\K\d+$' <<<"$out")|w|property|source/box.h|2|9|int|0|0|struct box|1|" \
        <<<"$out"
    ls "$(header_cache)"/*.section >/dev/null
done

# What the compiler knows, for the editor: how each use is used; members by type number, each `.`'s receiver, the
# instance's types of a generic impl's methods, a bound's methods and composed members by rank; a declaration's lines
# and columns, an enumerator's and an impl block's too, and its type's declaration; the type an impl is on, its static
# functions; a macro of a header; a macro call Cove cannot type; the tags after `struct`; a generic's and a parameter
# list's blocks.
mkdir -p acc/source
printf '[project]\nname = "acc"\n' >acc/cove.project
printf 'struct Point {\n    int x;\n}\n' >acc/source/a.cove
printf 'struct Point {\n    int y;\n}\n' >acc/source/b.cove
printf 'int low_value(void);\n' >acc/source/low.h
printf '#define LIMIT 3\n#define CAT(x, y) x##y\n#define NO_TIME ((struct tm *)0)\n' >acc/source/acc.h
printf 'import c "low.h";\nexport c "low.h";\n' >acc/source/low.cove
printf 'import low;\n' >acc/source/mid.cove
printf 'import mid;\n\nint far_value(void) {\n    return low_value();\n}\n' >acc/source/far.cove
cat >acc/source/shapes.cove <<'COVE'
import std::types { size_t };

struct Vec<T> {
    T *data;
}

impl<T> Vec<T> {
    T at(size_t i) const {
        return self.data[i];
    }
}

trait Area {
    double area() const;
}

struct Shape {
    int id;
}

impl Shape {
    int ident() const {
        return self.id;
    }

    static Shape make(int id) {
        return (Shape){ id };
    }
}

struct Circle {
    compose Shape base;
    int r;
}

typedef struct box box_t;

struct box {
    int w;
}

impl box_t * {
    int width() const {
        return (*self)->w;
    }
}

double total<T: Area>(T x) {
    return x.area();
}

struct Pair<K, V> {
    K k;
}

int apply(int (*cb)(int n), int v) {
    return cb(v);
}

enum Mode { A, B = 2 }
COVE
cat >acc/source/main.cove <<'COVE'
import a;
import b;
import far;
import shapes { Vec, Circle, Shape };
import std::libc::time;
import c "acc.h";

// LIMIT, CAT and NO_TIME are acc.h's.

static int
twice(int x) {
    return 2 * x;
}

int main() {
    a::Point p = {};
    b::Point q = {};
    Vec<int> v = {};
    Circle c = {};
    struct tm *t = nullptr;
    int x = 0;
    int (*fp)(int) = twice;
    int (*g)(int) = &twice;
    x = 1;
    x++;
    c.r += 2;
    x = p.x + q.y + v.at(0) + c.id + twice(3) + fp(1) + g(0) + LIMIT + CAT(a, b).x;

    return x + (t ? 1 : 0);
}

// An object-like macro of a type.

struct tm *no_time(void) {
    return NO_TIME;
}

impl struct tm {
    int sec() const {
        return self.tm_sec;
    }
}

int made() {
    return Shape::make(1).id;
}
COVE
out=$(cd acc && index 2>warnings.txt)
[[ $(<acc/warnings.txt) == *"'low_value' is not visible here; module 'low' exposes it"* ]]
[ "$(grep -c ': error: ' acc/warnings.txt)" -eq 0 ]

# number FILE LINE COL: the type number of the dot line at LINE:COL of source/FILE; members FILE LINE COL: the member
# lines of that type, each without its number.
number() {
    grep -oP "^dot\|source/$1\|$2\|$3\|\K\d+$" <<<"$out"
}
members() {
    grep "^member|$(number "$@")|" <<<"$out" | cut -d'|' -f3-
}

for line in 'use|source/main.cove|24|5|1|variable|source/main.cove|21|9|int|write|' \
    'use|source/main.cove|25|5|1|variable|source/main.cove|21|9|int|write|' \
    'use|source/main.cove|26|5|1|variable|source/main.cove|19|12|struct Circle|read|' \
    'use|source/main.cove|26|7|1|property|source/shapes.cove|33|9|int|write|' \
    'use|source/main.cove|27|38|5|function|source/main.cove|11|1|int (int)|call|' \
    'use|source/main.cove|22|22|5|function|source/main.cove|11|1|int (int)|address|' \
    'use|source/main.cove|23|22|5|function|source/main.cove|11|1|int (int)|address|' \
    'use|source/main.cove|27|49|2|variable|source/main.cove|22|11|int (int) *|call|' \
    'callable|source/main.cove|22|11' \
    'callable|source/main.cove|23|11' \
    'use|source/main.cove|29|12|1|variable|source/main.cove|21|9|int|read|' \
    'use|source/main.cove|16|5|1|namespace|source/a.cove|1|1|||' \
    'use|source/main.cove|27|64|5|macro|source/acc.h|1|9|int|read|' \
    'use|source/main.cove|27|72|3|macro|source/acc.h|2|9||call|' \
    'span|source/main.cove|11|1|10|11|13|1|13' \
    'span|source/shapes.cove|60|6|60|60|60|1|10' \
    'span|source/shapes.cove|60|13|60|60|60|13|14' \
    'span|source/shapes.cove|60|16|60|60|60|16|21' \
    'span|source/shapes.cove|7|9|7|7|11|1|15' \
    'span|source/shapes.cove|42|1|42|42|46|1|13' \
    'span|source/shapes.cove|32|19|32|32|32|5|23' \
    'type|source/main.cove|19|12|source/shapes.cove|31|8' \
    'impl|source/shapes.cove|42|1||0|0|source/shapes.cove|38|8' \
    'impl|source/shapes.cove|7|9||0|0|source/shapes.cove|3|8' \
    'static|source/main.cove|45|12|make|source/shapes.cove|26|18|struct Shape (int)|1' \
    'block|source/shapes.cove|52|8|54|1|generic' \
    'block|source/shapes.cove|7|1|11|1|generic' \
    'block|source/shapes.cove|56|20|56|26|prototype'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done

# The header's place, wherever the system keeps it.
grep -qxP 'type\|source/main.cove\|20\|16\|/.+/bits/types/struct_tm\.h\|7\|8' <<<"$out"
grep -qxP 'tag\|source/main.cove\|struct\|tm\|/.+/bits/types/struct_tm\.h\|7\|8' <<<"$out"
# `self`, at its method's `(`, has its type's declaration, of an impl on a C struct too; a trait has its lines.
grep -qxP 'type\|source/main.cove\|39\|12\|/.+/bits/types/struct_tm\.h\|7\|8' <<<"$out"
grep -qxF 'type|source/shapes.cove|22|14|source/shapes.cove|17|8' <<<"$out"
grep -qxF 'span|source/shapes.cove|13|7|13|13|15|1|11' <<<"$out"
# An object-like macro's use has the type of its own, which its declaration cannot give.
grep -qxP 'type\|source/main.cove\|35\|12\|/.+/bits/types/struct_tm\.h\|7\|8' <<<"$out"
[ "$(number main.cove 27 10)" != "$(number main.cove 27 16)" ]
[ "$(members main.cove 27 10)" = 'x|property|source/a.cove|2|9|int|0|0||1|' ]
[ "$(members main.cove 27 16)" = 'y|property|source/b.cove|2|9|int|0|0||1|' ]
[ "$(members main.cove 27 22)" = 'at|method|source/shapes.cove|8|7|int (const struct Vec<int> *, unsigned long)|0|1||1|
data|property|source/shapes.cove|4|8|int *|0|0||1|' ]
[ "$(members main.cove 27 32)" = 'base|composed|source/shapes.cove|32|19|struct Shape|0|0||1|
r|property|source/shapes.cove|33|9|int|0|0||1|
id|property|source/shapes.cove|18|9|int|1|0||1|base
ident|method|source/shapes.cove|22|9|int (const struct Shape *)|1|1||1|base' ]
[ "$(members shapes.cove 49 13)" = 'area|method|source/shapes.cove|14|12|double (const T *)|0|0||1|' ]
grep -qxF 'untyped|source/main.cove|27|72|libclang reports "use of undeclared identifier '\''ab'\''" for this call of '\''CAT'\'' with stand-ins for its arguments' \
    <<<"$out"

# What resolution records is what the index writes: an [[export]] name used in Cove is bound to its function, so its
# use targets that function's declaration (spec 2.4 rule 4); a trait renamed by a list, as a qualifier, targets the
# trait; an impl's head and a qualifier written as a typedef target the typedef; a typedef's `top` line has the type it
# names as its detail.
mkdir -p eb/source
printf '[project]\nname = "eb"\n' >eb/cove.project
cat >eb/source/shapes.cove <<'COVE'
[[export("plus")]] int add(int a, int b) {
    return a + b;
}

struct Vec2 {
    float x;
    float y;
}

impl Vec2 {
    [[export("vec2_norm1")]] float norm1() const {
        return self.x + self.y;
    }
}

struct Point {
    int x;
}

trait Area {
    static int unit();
}

impl Area for Point {
    static int unit() {
        return 1;
    }
}
COVE
cat >eb/source/main.cove <<'COVE'
import shapes { Vec2, Point, Area as Measure };

typedef Point PointT;

impl PointT {
    static int one() {
        return 1;
    }
}

int main() {
    Vec2 v = { 1, 2 };

    return plus(2, 3) + (int)vec2_norm1(&v) + Point::Measure::unit() + PointT::one() - 10;
}
COVE
out=$(cd eb && index)

for line in 'top|source/main.cove|3|15|6|type|source/main.cove|3|15|struct Point||' \
    'use|source/main.cove|14|12|4|function|source/shapes.cove|1|24|int (int, int)|call|' \
    'use|source/main.cove|14|30|10|method|source/shapes.cove|11|36|float (const struct Vec2 *)|call|' \
    'use|source/main.cove|14|54|7|interface|source/shapes.cove|20|7|||' \
    'use|source/main.cove|5|6|6|type|source/main.cove|3|15|||' \
    'use|source/main.cove|14|72|6|type|source/main.cove|3|15|||'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done

# A macro that is a piece of a string literal is a name of its own, with its declaration (spec 2.4).
printf '#define TAG "t"\n' >source/tag.h
cat >source/main.cove <<'COVE'
import c "tag.h";

int main() {
    const char *s = "x" TAG;

    return s[0] - 'x';
}
COVE
out=$(index)
grep -qxP 'use\|source/main.cove\|4\|25\|3\|macro\|source/tag.h\|1\|9\|[^|]*\|read\|' <<<"$out"

# The facts an editor reads in place of the text (docs/build/editor-index.md, The editor index): each import statement's
# places, `import a; import b;` two on one line, and its entries'; an `[[export]]` C name in an attribute list; doc
# comments by the one rule, a trailing one after a digit separator, none for a comment that does not stand alone or
# follows another, a C declaration's, member's and tag's, marked C by `cdecl` lines; each module's name; argument lists
# with each argument's effect: a macro's as libclang reads its expansion, where it is used for one naming a local,
# `effect` for one that calls, stores or takes `sizeof` of a variable-length array in a macro's expansion, `none` for a
# constant, a null pointer, a read and `sizeof` or `alignof` of a fixed type, `macro` for one C cannot read; none for
# `sizeof` of a fixed type and a cast; `effect` for a call and a volatile read; and parameter lists with each
# parameter's name place, not a function pointer parameter's own parameter's, none for an unnamed one; what can be
# called through an array or a pointer, called through a subscript and `*`; how each macro argument is used, as libclang
# reads the expansion, `macro` for a C name written as written and for an expansion C rejects; the same lines again from
# the header and answer caches.
mkdir -p facts/source
printf '[project]\nname = "facts"\n' >facts/cove.project
printf 'struct Flaeche {\n    int a;\n}\n\nstruct Punkt {\n    int x;\n}\n' >facts/source/geometrie.cove
printf 'int a_value(void) {\n    return 1;\n}\n' >facts/source/a.cove
printf 'int b_value(void) {\n    return 2;\n}\n' >facts/source/b.cove
printf '/* Doubles x. */\nint twice(int x); // the twice\n\n/** A node. */\nstruct node {\n    int id; // its id\n};\n' \
    >facts/source/calc.h
printf '#define WIDE 3\n#define NARROW 1\n' >facts/source/wide.h
cat >facts/source/m.h <<'H'
#define SET(a, v) ((a) = (v))
#define CALL(f) (f)(1)
#define ADDR(x) (&(x))
#define READ(x) ((x) + 1)
#define BAD(x) (x)->nope
#define NEXT_ID next_id()
int abs(int);
#define TICK (abs(-1), 1)
#define NULL_PTR ((void *)0)
#define BUMP (n++)
#define SZ(x) sizeof(x)
#define VSZ(m) sizeof(int[abs(m)])
#define AL(m) alignof(int[abs(m)])
H
cat >facts/source/main.cove <<'COVE'
import geometrie { Flaeche as F, Punkt };
import a; import b;
import c "calc.h";
import c "m.h"; import c "wide.h";

// Counts.
// Twice.
int count = 0;
int n = 1'000; // thousand
int x; /* c */
int y;
/** a */ /** b */
int z;

// WIDE and NARROW are wide.h's.

[[nodiscard, export("area")]] int area_of(int side) {
    return side * side;
}

int next_id(void) {
    return 1;
}

int triple(int v) {
    return 3 * v;
}

void take(int p, int q) {}

volatile int v;

int main() {
    int k = 0;
    take(NEXT_ID, (int)k);
    take(sizeof(k), next_id());
    take(v, 1);
    SET(k, 2);
    CALL(triple);
    int *q = ADDR(k);
    int m = READ(k);
    CALL(abs);
    int (*fps[2])(int) = { triple, triple };
    int (**pp)(int) = &fps[0];
    struct node nd = { twice(WIDE + NARROW) };
    F f = { BAD(k) };
    Punkt pt = { a::a_value() + b::b_value() };

    return fps[0](k) + (*pp)(1) + *q + m + area_of(count + n + x + y + z) + nd.id + f.a + pt.x;
}
void reg(int (*cb)(int x), int n) {}
void reg2(int (*)(int y), int n) {}
int calls(int n) {


    take(sizeof(int), WIDE);
    take(TICK, BAD(0));


    take(NULL_PTR == 0, 0);
    take(READ(n), SET(n, 2));
    take(SZ(n), VSZ(1));
    take(AL(1), BUMP);
    return 0;
}
COVE
facts_lines=(
    'importstmt|source/main.cove|1|1|1|8|1|17|1|17|1|18|1|40|1|41|geometrie|geometrie'
    'importentry|source/main.cove|1|1|1|20|1|32|Flaeche'
    'importentry|source/main.cove|1|1|1|34|1|39|Punkt'
    'importstmt|source/main.cove|2|1|2|8|2|9|2|9|0|0|0|0|2|9|a|a'
    'importstmt|source/main.cove|2|11|2|18|2|19|2|19|0|0|0|0|2|19|b|b'
    'importstmt|source/main.cove|3|1|0|0|0|0|0|0|0|0|0|0|3|18||'
    'exported|source/main.cove|17|35|area'
    'doc|source/main.cove|8|5|6|1|7|10'
    'doc|source/main.cove|9|5|9|16|9|27'
    'doc|source/main.cove|10|5|10|8|10|15'
    'doc|source/calc.h|2|5|2|19|2|31'
    'doc|source/calc.h|5|8|4|1|4|15'
    'doc|source/calc.h|6|9|6|13|6|22'
    'cdecl|source/calc.h|2|5'
    'cdecl|source/calc.h|5|8'
    'cdecl|source/calc.h|6|9'
    'cdecl|source/wide.h|1|9'
    'module|source/geometrie.cove|geometrie'
    'module|source/main.cove|main'
    'list|source/main.cove|29|6|29|10|29|23|0|0'
    'item|source/main.cove|29|6|0|29|11|29|16||29|15'
    'item|source/main.cove|29|6|1|29|17|29|23||29|22'
    'list|source/main.cove|35|5|35|9|35|25|0|0'
    'item|source/main.cove|35|5|0|35|10|35|17|macro|0|0'
    'item|source/main.cove|35|5|1|35|18|35|25|none|0|0'
    'item|source/main.cove|36|5|0|36|10|36|19|none|0|0'
    'item|source/main.cove|36|5|1|36|20|36|30|effect|0|0'
    'item|source/main.cove|37|5|0|37|10|37|11|effect|0|0'
    'item|source/main.cove|37|5|1|37|12|37|14|none|0|0'
    'list|source/main.cove|36|21|36|28|36|29|0|0'
    'item|source/main.cove|51|6|0|51|10|51|26||51|16'
    'item|source/main.cove|51|6|1|51|27|51|33||51|32'
    'item|source/main.cove|52|6|0|52|11|52|25||0|0'
    'item|source/main.cove|52|6|1|52|26|52|32||52|31'
    'item|source/main.cove|56|5|0|56|10|56|21|none|0|0'
    'item|source/main.cove|56|5|1|56|22|56|27|none|0|0'
    'item|source/main.cove|57|5|0|57|10|57|14|effect|0|0'
    'item|source/main.cove|57|5|1|57|15|57|22|macro|0|0'
    'item|source/main.cove|60|5|0|60|10|60|23|none|0|0'
    'item|source/main.cove|61|5|0|61|10|61|17|none|0|0'
    'item|source/main.cove|61|5|1|61|18|61|28|effect|0|0'
    'item|source/main.cove|62|5|0|62|10|62|15|none|0|0'
    'item|source/main.cove|62|5|1|62|16|62|23|effect|0|0'
    'item|source/main.cove|63|5|0|63|10|63|15|none|0|0'
    'item|source/main.cove|63|5|1|63|16|63|21|effect|0|0'
    'callable|source/main.cove|43|11'
    'callable|source/main.cove|44|12'
    'use|source/main.cove|49|12|3|variable|source/main.cove|43|11|int (int) *[2]|call|'
    'use|source/main.cove|49|26|2|variable|source/main.cove|44|12|int (int) * *|call|'
    'use|source/main.cove|38|9|1|variable|source/main.cove|34|9|int|write|'
    'use|source/main.cove|39|10|6|function|source/main.cove|25|5|int (int)|call|'
    'use|source/main.cove|40|19|1|variable|source/main.cove|34|9|int|address|'
    'use|source/main.cove|41|18|1|variable|source/main.cove|34|9|int|read|'
    'use|source/main.cove|42|10|3|function|source/m.h|7|5|int (int)|macro|'
    'use|source/main.cove|46|17|1|variable|source/main.cove|34|9|int|macro|'
    'use|source/main.cove|45|30|4|macro|source/wide.h|1|9|int|read|'
    'use|source/main.cove|45|37|6|macro|source/wide.h|2|9|int|read|'
    'importstmt|source/main.cove|4|17|0|0|0|0|0|0|0|0|0|0|4|34||'
)
# caches: the header cache's files of these runs alone, with their times, which a warm run that reads them leaves alone.
caches() {
    stamps facts-xdg/cove/c-headers
}
for run in cold warm; do
    before=$(caches)
    out=$(cd facts && XDG_CACHE_HOME=$PWD/../facts-xdg index)
    [ -n "$(caches)" ]
    [ "$run" = cold ] || [ "$(caches)" = "$before" ]

    for line in "${facts_lines[@]}"; do
        grep -qxF "$line" <<<"$out" || { echo "$run: missing $line" >&2; false; }
    done

    [[ $out != *'doc|source/main.cove|11|5|'* && $out != *'doc|source/main.cove|13|5|'* ]]
done

# A module doc comment, keyed at its file's line 1, column 1: the first `/**` comment alone on its lines before the
# file's first import, export line or declaration, after the license header and before `//` notes; none in a file of
# `//` comments only, and none when the comment stands directly above the file's first declaration, whose it is.
mkdir -p moddoc/source
printf '[project]\nname = "moddoc"\n' >moddoc/cove.project
cat >moddoc/source/main.cove <<'COVE'
// Part of a library.
// SPDX-License-Identifier: Apache-2.0

/**
 * Counts things.
 */

// A note for maintainers.
import notes;
import tally;

int main() {
    return notes::note + tally::count;
}
COVE
printf '// notes: no module doc comment.\nimport tally;\n\nint note = 0;\n' >moddoc/source/notes.cove
printf '/** Counts of byte values. */\nstruct Tally {\n    int n;\n}\n\nint count = 0;\n' >moddoc/source/tally.cove
out=$(cd moddoc && index)
grep -qxF 'doc|source/main.cove|1|1|4|1|6|4' <<<"$out"
grep -qxF 'doc|source/tally.cove|2|8|1|1|1|30' <<<"$out"
[[ $out != *'doc|source/notes.cove|1|1|'* && $out != *'doc|source/tally.cove|1|1|'* ]]

# A value line per Cove enumerator: its place, its enum's, and its value (spec 7.13), a C macro's as the headers give
# it, or `-` and why Cove cannot tell it; an anonymous enum's enumerator has no enum place.
mkdir -p values/source
printf '[project]\nname = "values"\n' >values/cove.project
cat >values/source/main.cove <<'COVE'
import c "stdio.h";

enum Origin {
    FIRST,
    LAST = SEEK_END,
    AFTER = LAST + 3,
}

enum Sized {
    WORD = sizeof(int),
    NEXT,
}

enum : int {
    BOUND = 256,
};

int main() {
    return FIRST + AFTER - 5;
}
COVE
out=$(cd values && index)
grep -qxF 'value|source/main.cove|4|5|source/main.cove|3|6|0|' <<<"$out"
grep -qxF 'value|source/main.cove|5|5|source/main.cove|3|6|2|' <<<"$out"
grep -qxF 'value|source/main.cove|6|5|source/main.cove|3|6|5|' <<<"$out"
grep -qxF "value|source/main.cove|10|5|source/main.cove|9|6|-|Cove does not evaluate the value of 'WORD'" <<<"$out"
grep -qxF "value|source/main.cove|11|5|source/main.cove|9|6|-|Cove does not evaluate the value of 'WORD'" <<<"$out"
grep -qxF 'value|source/main.cove|15|5||0|0|256|' <<<"$out"

# A field's container is the name it is reached by: its struct's; for an anonymous struct or union without a
# declarator, whose fields are its enclosing one's (C23 6.7.3.2), the enclosing one's; for an anonymous struct a
# typedef names, the typedef's; none for one with a declarator. A comment documents one declaration, the one that
# starts first, so a one-line enum's, struct's or typedef's comment is not its members'.
mkdir -p owners/source
printf '[project]\nname = "owners"\n' >owners/cove.project
cat >owners/source/main.cove <<'COVE'
struct Shape {
    int kind;
    union {
        int radius;
        struct {
            int side;
        };
    };
    struct {
        int a;
    } pair;
}

typedef struct {
    int x;
} Duo;

enum Way { UP, DOWN }    // where to go

/** A pair. */
typedef struct { int p; int q; } Pair;

int main() {
    struct Shape s = {};
    Duo d = {};
    Pair two = {};

    return s.radius + s.side + s.pair.a + d.x + two.p + UP;
}
COVE
out=$(cd owners && index)
for field in '4|13|6|property|source/main.cove|4|13|int||Shape' '6|17|4|property|source/main.cove|6|17|int||Shape' \
    '10|13|1|property|source/main.cove|10|13|int||' '15|9|1|property|source/main.cove|15|9|int||Duo'; do
    grep -qxF "decl|source/main.cove|$field" <<<"$out"
done
grep -qxF 'doc|source/main.cove|18|6|18|26|18|40' <<<"$out"
[[ $out != *'doc|source/main.cove|18|12|'* && $out != *'doc|source/main.cove|18|16|'* ]]
grep -qxF 'doc|source/main.cove|21|34|20|1|20|15' <<<"$out"
[[ $out != *'doc|source/main.cove|21|22|'* && $out != *'doc|source/main.cove|21|29|'* ]]

# Importable lines: each module an import could name in the build, by module search (spec 2.6, 2.7), sorted by module
# path. The source root shadows COVE_PATH, std comes only from the system directory, a target file of the build's
# architecture is its module's file and another architecture's is none, a test file of the source root is marked, for
# test files only (spec 7.8), but not one of COVE_PATH, no module is under a directory that cannot be a module segment, a linked directory is walked
# under each path that reaches it, as module search follows links, a link back to a directory it is in ends, an unsaved
# file counts, and while the target is unknown a module with a target file is not listed, as its import reports.
host=$(uname -m)
other=$([ "$host" = x86_64 ] && echo aarch64 || echo x86_64)
P=$(pwd -P)
mkdir -p imp/source/net imp/source/.hidden imp/source/bad-name imp/source/int imp/extra_path imp/linked
printf '[project]\nname = "imp"\n' >imp/cove.project
printf 'int main() {\n    return 0;\n}\n' >imp/source/main.cove
n=0
for file in source/net/greet.cove source/group.cove "source/group.$host.cove" "source/only.$other.cove" \
    source/main_test.cove source/net/greet_test.cove extra_path/tool_test.cove source/.hidden/x.cove \
    source/bad-name/y.cove source/int/z.cove linked/thing.cove; do
    n=$((n + 1))
    printf 'int f%s(void);\n' "$n" >"imp/$file"
done
ln -s ../linked imp/source/far
ln -s .. imp/source/net/up
ln -s net imp/source/alias
# importable ARGS...: the importable lines of cove check --index ARGS in imp/, with `|` for each tab.
importable() {
    (cd imp && COVE_PATH=../path:extra_path COVE_HOME=../home "$COVE" check --index "$@") | tr '\t' '|' |
        sed -n 's/^importable|//p'
}
prints "$P/path/ab.cove|ab|0
source/alias/greet.cove|alias::greet|0
source/alias/greet_test.cove|alias::greet_test|1
$P/path/extra.cove|extra|0
source/far/thing.cove|far::thing|0
source/group.$host.cove|group|0
source/main.cove|main|0
source/main_test.cove|main_test|1
source/net/greet.cove|net::greet|0
source/net/greet_test.cove|net::greet_test|1
$P/home/std/text.cove|std::text|0
$P/imp/extra_path/tool_test.cove|tool_test|0" importable
printf '0 source/fresh.cove\n' | importable --unsaved | grep -qx 'source/fresh.cove|fresh|0'
# Unsaved files under linked directories, under each path the walk reaches them by, as saved files are.
unsaved_lines=$(printf '0 source/net/new.cove\n0 linked/fresh.cove\n' | importable --unsaved)
for line in 'source/net/new.cove|net::new|0' 'source/alias/new.cove|alias::new|0' 'source/far/fresh.cove|far::fresh|0'; do
    grep -qxF "$line" <<<"$unsaved_lines" || { echo "missing $line" >&2; false; }
done
# With flags libclang cannot parse, the C file the modules share fails to parse, as Cove passes -D_DEFAULT_SOURCE, so
# the check writes no index.
(cd imp && fails "cove: note: no index: libclang cannot parse C with the build's C flags" \
    "$COVE" check --index --cflag --target=nonsense)
# The test build: the entry module of the program is importable, and the source root's test files, loaded, are marked.
tests_lines=$(cd imp && "$COVE" check --tests --index 2>/dev/null | tr '\t' '|' | sed -n 's/^importable|//p')
[[ $tests_lines == *'source/main.cove|main|0'* && $tests_lines == *'source/main_test.cove|main_test|1'* ]]

# A check that prints no index ends stderr with the error that stopped it, which is not an error before it that stops
# nothing, as a name holding `__`, an unknown attribute or a misplaced mark; one that prints an index has no such line.
mkdir -p stop/source
cd stop
printf '[project]\nname = "stop"\n' >cove.project
printf 'int a__b;\n[[bogus]] int q;\n[[test]] void t() {}\nint x = ;\n\nint main() {\n    return 0;\n}\n' \
    >source/main.cove
fails "expected an expression" "$COVE" check --index
[ "$(tail -n 1 <<<"$stderr")" = "cove: note: no index: source/main.cove:4:9: expected an expression, found ';'" ]
# The stage after the declarations stops at any error, which a `__` name in a declaration before it does not.
printf 'int a__b;\nint f(void) {\n    return 0;\n}\nint f(void) {\n    return 1;\n}\n' >source/main.cove
fails "redefinition of 'f'" "$COVE" check --index
[ "$(tail -n 1 <<<"$stderr")" = "cove: note: no index: source/main.cove:5:5: redefinition of 'f'" ]
# The import pre-pass stops at any error, its first: a `__` name in an import section, before a module it cannot find,
# or an import list's error alone.
printf 'import a__b;\nimport nothing;\n\nint main() {\n    return 0;\n}\n' >source/main.cove
fails "cannot find module 'nothing'" "$COVE" check --index
want="cove: note: no index: source/main.cove:1:8: identifier 'a__b' contains '__', which Cove reserves for mangled"
[ "$(tail -n 1 <<<"$stderr")" = "$want symbol names (spec 3.6)" ]
printf 'import std::io { *, printf };\n\nint main() {\n    return 0;\n}\n' >source/main.cove
fails "'*' must be the only name" "$COVE" check --index
want="cove: note: no index: source/main.cove:1:"
[[ $(tail -n 1 <<<"$stderr") == "$want"*": '*' must be the only name in an import list"* ]]
# Its first also before a fatal error after it, a syntax error in the import section of a module it then reads.
printf 'import nothing;\nimport other;\n\nint main() {\n    return 0;\n}\n' >source/main.cove
printf 'import ;\n' >source/other.cove
fails "expected module name" "$COVE" check --index
[[ $(tail -n 1 <<<"$stderr") == "cove: note: no index: source/main.cove:1:1: cannot find module 'nothing'"* ]]
rm source/other.cove
# A token the supported C leaves out stops the check once every file is lexed, before a syntax error after it.
printf "int s = 'ab';\\nint x = ;\\n\\nint main() {\\n    return 0;\\n}\\n" >source/main.cove
fails "''ab'' holds several characters" "$COVE" check --index
[[ $(tail -n 1 <<<"$stderr") == "cove: note: no index: source/main.cove:1:9: ''ab'' holds several characters"* ]]
# A body's syntax error, which `cove check` goes on past, before a name resolution error, which stops it.
printf 'int main() {\n    int y = ;\n    return 0;\n}\n\nint f(void) {\n    return nope::x;\n}\n' >source/main.cove
fails "unknown module 'nope'" "$COVE" check --index
[[ $stderr == *"expected an expression"* ]]
[[ $(tail -n 1 <<<"$stderr") == "cove: note: no index: source/main.cove:7:12: unknown module 'nope' in 'nope::x'"* ]]
printf 'int a__b;\n\nint main() {\n    return 0;\n}\n' >source/main.cove
fails "contains '__'" "$COVE" check --index
[[ $stderr != *"no index"* ]]
cd ..

# A bound's functions after `.` on a T each say whether a generic body may call it: Ord's compare, not Eq's equals,
# which is reached through `==` (spec 8.7, 8.8). A module no file imports is not checked, so main calls it.
mkdir -p ord/source
printf '[project]\nname = "ord"\n' >ord/cove.project
printf 'import std::ops;\n\nint order<T: ops::Ord + ops::Eq>(T a, T b) {\n    return a.compare(&b);\n}\n' \
    >ord/source/order.cove
printf 'import order;\n\nint main() {\n    return order::order<int>(1, 2) + 1;\n}\n' >ord/source/main.cove
out=$(cd ord && index)
[ "$(members order.cove 4 13 | cut -d'|' -f1,10 | tr '\n' ' ')" = "compare|1 equals|0 " ]

# A generic impl's functions are a type's only where the impl applies to it, its type arguments satisfying the impl's
# bounds, a type parameter's by its own bounds (spec 8.6, 8.7): member lines after `.`, static lines after `T::` and
# alias lines at a typedef end in whether the impl applies, by the rule a call is checked by.
mkdir -p bounded/source
printf '[project]\nname = "bounded"\n' >bounded/cove.project
cat >bounded/source/main.cove <<'COVE'
import std::ops;

struct Box<T> {
    T value;
}

impl<T> Box<T> {
    int size() const {
        return 1;
    }

    static int make(void) {
        return 2;
    }
}

impl<T: ops::Ord> Box<T> {
    int least() const {
        return 3;
    }

    static int ordered(void) {
        return 4;
    }
}

trait Named {
    int name() const;
}

impl<T: ops::Ord> Named for Box<T> {
    int name() const {
        return 5;
    }
}

struct P {
    int x;
}

typedef Box<int> IntBox;
typedef Box<P> PBox;

int bounded<T: ops::Ord>(Box<T> b) {
    return b.size();
}

int unbounded<T>(Box<T> b) {
    return b.size();
}

int main() {
    Box<int> i = {};
    Box<P> p = {};

    return i.size() + p.size() + Box<int>::make() + Box<P>::make() + bounded(i) + unbounded(p);
}

struct Q {
    int x;
}

impl ops::Ord for Q {
    int compare(const Q *other) const {
        return self.x - other.x;
    }
}

int q_size(Box<Q> q) {
    return q.least();
}
COVE
out=$(cd bounded && index)
for line in 'alias|source/main.cove|17|19|source/main.cove|41|18|IntBox|1' \
    'alias|source/main.cove|18|9|source/main.cove|41|18|IntBox|1' \
    'alias|source/main.cove|31|29|source/main.cove|41|18|IntBox::Named|1' \
    'alias|source/main.cove|7|9|source/main.cove|42|16|PBox|1' \
    'alias|source/main.cove|12|16|source/main.cove|42|16|PBox|1' \
    'alias|source/main.cove|17|19|source/main.cove|42|16|PBox|0' \
    'alias|source/main.cove|18|9|source/main.cove|42|16|PBox|0' \
    'alias|source/main.cove|22|16|source/main.cove|42|16|PBox|0' \
    'alias|source/main.cove|31|29|source/main.cove|42|16|PBox::Named|0' \
    'alias|source/main.cove|32|9|source/main.cove|42|16|PBox::Named|0' \
    'alias|source/main.cove|7|9|source/main.cove|3|8|struct main::Box<struct main::P>|1' \
    'alias|source/main.cove|18|9|source/main.cove|3|8|struct main::Box<struct main::P>|0' \
    'static|source/main.cove|56|34|ordered|source/main.cove|22|16|int (void)|1' \
    'static|source/main.cove|56|53|make|source/main.cove|12|16|int (void)|1'; do
    grep -qxF "$line" <<<"$out"
done
grep -qxF 'static|source/main.cove|56|53|ordered|source/main.cove|22|16|int (void)|0' <<<"$out"
# An instance over a type parameter is no one type, so its spelling, `struct Box<T>`, has no alias lines.
[[ $out != *'|source/main.cove|3|8|struct Box<T>|'* ]]
for place in '56 24' '49 13'; do
    [ "$(members main.cove $place | cut -d'|' -f1,10 | tr '\n' ' ')" = "least|0 name|0 size|1 value|1 " ]
done
for place in '56 13' '70 13' '45 13'; do
    [ "$(members main.cove $place | cut -d'|' -f1,10 | tr '\n' ' ')" = "least|1 name|1 size|1 value|1 " ]
done

# Of the functions of one name and kind a type's impls give it, the index writes what lookup decides per module (spec
# 3.4, 3.5): member lines list each one lookup can reach, ending in whether its impl applies (spec 8.7), so a function
# whose impl does not apply still hides the others, as for the call; a shadowed line names, per module, each one that
# module's call does not reach, by its path and place, an inherent function in scope coming before a trait's, and none
# for two traits' that make the call ambiguous; static lines at a place hold what `T::name` reaches from its module, or
# each candidate.
mkdir -p samename/source
printf '[project]\nname = "samename"\n' >samename/cove.project
cat >samename/source/shapes.cove <<'COVE'
import std::ops;

trait Area {
    int measure() const;
    int label() const;
    static int make();
}

struct Point {
    int x;
}

struct Box<T> {
    T value;
}

struct P {
    int q;
}

impl Area for Point {
    int measure() const {
        return 1;
    }

    int label() const {
        return 2;
    }

    static int make() {
        return 3;
    }
}

impl<T> Area for Box<T> {
    int measure() const {
        return 4;
    }

    int label() const {
        return 5;
    }

    static int make() {
        return 6;
    }
}

impl<T: ops::Ord> Box<T> {
    int measure() const {
        return 7;
    }

    static int make() {
        return 8;
    }
}
COVE
cat >samename/source/size.cove <<'COVE'
import shapes { Point };

trait Size {
    int measure() const;
    static int make();
}

impl Size for Point {
    int measure() const {
        return 9;
    }

    static int make() {
        return 10;
    }
}

impl Point {
    int label() const {
        return 11;
    }
}
COVE
cat >samename/source/one.cove <<'COVE'
import shapes { Point };

int one(Point p) {
    return p.x + Point::make();
}
COVE
cat >samename/source/outer.cove <<'COVE'
import std::ops;

struct Inner {
    int n;
}

impl Inner {
    int size() const {
        return 1;
    }
}

struct Outer<T> {
    compose Inner in;
    T extra;
}

impl<T: ops::Ord> Outer<T> {
    int size() const {
        return 2;
    }
}
COVE
cat >samename/source/main.cove <<'COVE'
import shapes { Point, Box, P, Area };
import size;
import one;
import outer { Outer };

int main() {
    Point p = {};
    Box<int> i = {};
    Box<P> b = {};
    Outer<P> o = {};

    return p.x + i.value + b.value.q + o.n + Point::Area::make() + Box<int>::make() + Box<P>::Area::make() +
           one::one(p);
}
COVE
out=$(cd samename && index)
for line in 'member|2|measure|method|source/shapes.cove|50|9|int (const struct Box<struct P> *)|0|1||0|' \
    'member|1|measure|method|source/shapes.cove|36|9|int (const struct Box<int> *)|0|1||1|' \
    'member|1|measure|method|source/shapes.cove|50|9|int (const struct Box<int> *)|0|1||1|' \
    'member|0|measure|method|source/shapes.cove|22|9|int (const struct Point *)|0|1||1|' \
    'member|0|measure|method|source/size.cove|9|9|int (const struct Point *)|0|1||1|' \
    'member|4|size|method|source/outer.cove|19|9|int (const struct Outer<struct P> *)|0|1||0|' \
    'member|4|size|method|source/outer.cove|8|9|int (const struct Inner *)|1|1||1|in' \
    'static|source/main.cove|12|46|make|source/shapes.cove|30|16|int (void)|1' \
    'static|source/main.cove|12|46|make|source/size.cove|13|16|int (void)|1' \
    'static|source/main.cove|12|68|make|source/shapes.cove|54|16|int (void)|1' \
    'static|source/main.cove|12|87|make|source/shapes.cove|54|16|int (void)|0' \
    'static|source/one.cove|4|18|make|source/shapes.cove|30|16|int (void)|1'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done
for prefix in 'static|source/main.cove|12|68|make|source/shapes.cove|44|' \
    'static|source/main.cove|12|87|make|source/shapes.cove|44|' 'static|source/one.cove|4|18|make|source/size.cove|'; do
    [[ $out != *"$prefix"* ]] || { echo "unexpected $prefix" >&2; false; }
done
[ "$(grep '^shadowed|' <<<"$out" | LC_ALL=C sort)" = "$(printf 'shadowed|source/%s\n' \
    main.cove\|0\|\|source/shapes.cove\|26\|9 main.cove\|1\|\|source/shapes.cove\|36\|9 \
    main.cove\|2\|\|source/shapes.cove\|36\|9 one.cove\|1\|\|source/shapes.cove\|36\|9 \
    one.cove\|2\|\|source/shapes.cove\|36\|9 shapes.cove\|1\|\|source/shapes.cove\|36\|9 \
    shapes.cove\|2\|\|source/shapes.cove\|36\|9 size.cove\|0\|\|source/shapes.cove\|26\|9 \
    size.cove\|1\|\|source/shapes.cove\|36\|9 size.cove\|2\|\|source/shapes.cove\|36\|9)" ]

# Member lines carry the path of composed fields that reaches their struct, walked as the checker walks depths, so two
# instances of one generic struct, whose members have one place, keep their own lines and shadowed lines: in Far,
# Box<int>'s Area `measure` at depth 2, which its inherent one hides, does not hide Box<double>'s at depth 1; in Near,
# both at one depth, even their `count` lines, alike but for the path, stay two; a struct composed through two paths at
# one depth, as C in D, is listed by each. A type parameter's lines are every function its bounds declare, ending in
# whether a body may call it, so a static one too, which `x.m` still finds (spec 8.7).
mkdir -p twin/source
printf '[project]\nname = "twin"\n' >twin/cove.project
cat >twin/source/pair.h <<'HEADER'
struct box { int w; };
struct crate { int w; };
HEADER
cat >twin/source/main.cove <<'COVE'
import c "pair.h";

trait Area {
    int measure() const;
}

struct Box<T> {
    T value;
    int count;
}

impl<T> Area for Box<T> {
    int measure() const {
        return 4;
    }
}

impl Box<int> {
    int measure() const {
        return 7;
    }
}

struct Mid {
    compose Box<int> bi;
}

struct Far {
    compose Box<double> bd;
    compose Mid mid;
}

struct Near {
    compose Box<double> bd;
    compose Box<int> bi;
}

struct Held {
    compose struct box b;
    compose struct crate c;
}

struct C {
    int n;
}

struct A {
    compose C c;
}

struct B {
    compose C c;
}

struct D {
    compose A a;
    compose B b;
}

int main() {
    Far f = {};
    Near n = {};
    Held h = {};
    D d = {};

    return f.measure() + n.bd.value + h.b.w + d.a.c.n;
}

trait Get {
    int m() const;
}

trait Put {
    int m() const;
}

trait Make {
    static int m();
}

int both<T: Get + Put>(T t) {
    return t.m();
}

int made<T: Get + Make>(T t) {
    return t.m();
}
COVE
out=$(cd twin && index)
twin_dot() {
    grep -oP "^dot\|source/main.cove\|$1\|$2\|\K\d+$" <<<"$out"
}
for line in "member|$(twin_dot 66 27)|count|property|source/main.cove|9|9|int|1|0||1|bd" \
    "member|$(twin_dot 66 27)|count|property|source/main.cove|9|9|int|1|0||1|bi" \
    "member|$(twin_dot 66 48)|n|property|source/main.cove|44|9|int|2|0||1|a.c" \
    "member|$(twin_dot 66 48)|n|property|source/main.cove|44|9|int|2|0||1|b.c" \
    "member|$(twin_dot 86 13)|m|function|source/main.cove|78|16|int (void)|0|0||0|" \
    "member|$(twin_dot 86 13)|m|method|source/main.cove|70|9|int (const T *)|0|0||1|"; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done
[ "$(grep '^shadowed|' <<<"$out" | LC_ALL=C sort)" = "shadowed|source/main.cove|$(twin_dot 66 13)|mid.bi|source/main.cove|13|9
shadowed|source/main.cove|$(twin_dot 66 27)|bi|source/main.cove|13|9" ]

# An instance's spelling gives a struct its module where another struct, union or enum of the program has its keyword
# and name: the generic's and each argument's, through nested instances, so `Box<a::P>` and `Box<b::P>` get their own
# lines, while `Box<b::Q>`, a struct outside an instance and diagnostics keep the short spelling; a spelling line holds
# each instance's spelling with every module path beside it, which its alias lines and cove query read.
mkdir -p spellings/source
printf '[project]\nname = "spell"\n' >spellings/cove.project
cat >spellings/source/box.cove <<'COVE'
import std::ops;

struct Box<T> {
    T value;
}

impl<T: ops::Ord> Box<T> {
    int least() const {
        return 3;
    }
}
COVE
cat >spellings/source/a.cove <<'COVE'
import box;
import std::ops;

struct P {
    int x;
}

impl ops::Ord for P {
    int compare(const P *other) const {
        return self.x - other.x;
    }
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 1;
    }
}

typedef box::Box<P> ABox;

impl box::Box<P> {
    int first() const {
        return self.value.x;
    }
}
COVE
cat >spellings/source/b.cove <<'COVE'
import box;

struct P {
    int x;
}

struct Q {
    int y;
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 2;
    }
}

typedef box::Box<P> BBox;
typedef box::Box<Q> QBox;
COVE
cat >spellings/source/main.cove <<'COVE'
import a;
import b;
import box;

int main() {
    a::Wrap<int> x = {};
    b::Wrap<int> y = {};
    box::Box<box::Box<a::P>> n = {};

    return x.w + y.w + n.value.value.x;
}
COVE
out=$(cd spellings && index)
for line in 'top|source/a.cove|24|21|4|type|source/a.cove|24|21|struct Box<struct a::P>||' \
    'top|source/b.cove|21|21|4|type|source/b.cove|21|21|struct Box<struct b::P>||' \
    'top|source/b.cove|22|21|4|type|source/b.cove|22|21|struct Box<struct Q>||' \
    'top|source/a.cove|27|9|5|method|source/a.cove|27|9|int (const struct Box<struct a::P> *)||'\
'struct box::Box<struct a::P>' \
    'top|source/a.cove|9|9|7|method|source/a.cove|9|9|int (const struct P *, const struct P *)||P::Ord' \
    'top|source/a.cove|19|16|4|function|source/a.cove|19|16|int (void)||Wrap' \
    'decl|source/main.cove|6|18|1|variable|source/main.cove|6|18|struct a::Wrap<int>||' \
    'decl|source/main.cove|7|18|1|variable|source/main.cove|7|18|struct b::Wrap<int>||' \
    'decl|source/main.cove|8|30|1|variable|source/main.cove|8|30|struct Box<struct Box<struct a::P>>||' \
    'use|source/main.cove|10|26|5|property|source/box.cove|4|7|struct Box<struct a::P>|read|' \
    'use|source/main.cove|10|32|5|property|source/box.cove|4|7|struct P|read|' \
    'alias|source/box.cove|8|9|source/box.cove|3|8|struct box::Box<struct a::P>|1' \
    'alias|source/box.cove|8|9|source/box.cove|3|8|struct box::Box<struct b::P>|0' \
    'alias|source/box.cove|8|9|source/box.cove|3|8|struct box::Box<struct b::Q>|0' \
    'alias|source/box.cove|8|9|source/box.cove|3|8|struct box::Box<struct box::Box<struct a::P>>|0' \
    'alias|source/a.cove|27|9|source/box.cove|3|8|struct box::Box<struct a::P>|1' \
    'alias|source/a.cove|19|16|source/a.cove|14|8|struct a::Wrap<int>|1' \
    'alias|source/b.cove|16|16|source/b.cove|11|8|struct b::Wrap<int>|1' \
    'spelling|struct Box<struct a::P>|struct box::Box<struct a::P>' \
    'spelling|struct Box<struct b::P>|struct box::Box<struct b::P>' \
    'spelling|struct Box<struct Q>|struct box::Box<struct b::Q>' \
    'spelling|struct a::Wrap<int>|struct a::Wrap<int>' \
    'spelling|struct b::Wrap<int>|struct b::Wrap<int>' \
    'spelling|struct Box<struct Box<struct a::P>>|struct box::Box<struct box::Box<struct a::P>>'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done
grep -qP '^member\|\d+\|first\|method\|source/a\.cove\|27\|9\|int \(const struct Box<struct a::P> \*\)\|' <<<"$out"
for text in 'struct Box<struct P>' 'struct Wrap<int>' 'struct Box<struct Box<struct P>>' 'spelling|struct Box<T>'; do
    [[ $out != *"$text"* ]] || { echo "unexpected $text" >&2; false; }
done
# A program that breaks spec 8.5's limit reports it at once with bounded memory, as an instance the walk of copies, a
# bound's decided chain (spec 8.6) or the check of an instance's fields made on the way has no C and no line that spells
# it, so the index names none of them; an instance a record spells keeps its lines.
mkdir -p deep
cat >deep/doubling.cove <<'COVE'
struct Pair<A, B> {
    A a;
    B b;
}

void grow<T>(T x, int n) {
    if (n > 0) {
        Pair<T, T> p = { x, x };
        grow<Pair<T, T>>(p, n - 1);
    }
}

int main() {
    grow<int>(1, 3);
    return 0;
}
COVE
cat >deep/bound.cove <<'COVE'
trait Tr {
    int tr() const;
}

struct Leaf {
    int v;
}

struct Pair<A, B> {
    A a;
    B b;
}

impl Tr for Leaf {
    int tr() const {
        return self.v;
    }
}

impl<A: Tr, B: Tr> Tr for Pair<A, B> {
    int tr() const {
        return self.a.tr() + self.b.tr();
    }
}

int grow<T: Tr>(T t, int n) {
    if (n > 0) {
        Pair<T, T> p = { t, t };
        return grow<Pair<T, T>>(p, n - 1);
    }

    return t.tr();
}

int main() {
    Leaf leaf = { 1 };
    return grow<Leaf>(leaf, 3);
}
COVE
cat >deep/decided.cove <<'COVE'
struct End {
    int e;
}

struct Pair<A, B> {
    A a;
}

struct S<K> {
    K k;
}

struct W<C> {
    C c;
}

trait Inc<R> {
    int inc() const;
}

trait Next<T> {
    int next() const;
}

impl<K> Inc<W<S<Pair<K, K>>>> for S<K> {
    int inc() const {
        return 1;
    }
}

impl<K: Inc<R>, R: Next<T>, T> Next<T> for W<K> {
    int next() const {
        return 2;
    }
}

int main() {
    W<S<End>> w = {};
    return w.next();
}
COVE
cat >deep/field.cove <<'COVE'
struct Pair<A, B> {
    A a;
    B b;
}

struct G<T> {
    T v;
    G<Pair<T, T>> *next;
}

int main() {
    G<int> g = { 1, nullptr };
    return g.v;
}
COVE
endless="does not end: its type arguments nest more than 32 levels deep (spec 8.5)"
for name in doubling bound; do
    fails "instantiating 'grow' $endless" capped timeout 20 "$COVE" check --index deep/$name.cove
    [ "$status" -eq 1 ]
    out=$(capped timeout 20 "$COVE" check --index deep/$name.cove 2>/dev/null | tr '\t' '|')
    lacks -q '^spelling|' <<<"$out"
done
fails "cannot decide type parameter 'T' of the impl of 'W::Next::next' for 'struct W<struct S<struct End>>': an impl's \
parameter 'R', which trait 'Inc' decides, would nest more than 32 levels deep (spec 8.6)" \
    capped timeout 20 "$COVE" check --index deep/decided.cove
[ "$status" -eq 1 ]
out=$(capped timeout 20 "$COVE" check --index deep/decided.cove 2>/dev/null | tr '\t' '|')
grep -q '^spelling|struct S<struct End>|' <<<"$out"
grep -q '^spelling|struct W<struct S<struct End>>|' <<<"$out"
lacks -q 'Pair<struct Pair' <<<"$out"
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" check --index deep/field.cove
[ "$status" -eq 1 ]
out=$(capped timeout 20 "$COVE" check --index deep/field.cove 2>/dev/null | tr '\t' '|')
grep -q '^spelling|struct G<int>|' <<<"$out"
lacks -q '^spelling|struct G<struct Pair' <<<"$out"
lacks -q 'Pair<struct Pair' <<<"$out"
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" build deep/field.cove
[ "$status" -eq 1 ]
# An instance only a copy names is named where the generated C defines it, so cove query finds its impl's function;
# where printing reports an error, the C is not generated, and only the instances the other lines spell are named.
cat >deep/copied.cove <<'COVE'
struct Box<T> {
    T v;
}

impl<T> Box<T> {
    T get() const {
        return self.v;
    }
}

T f<T>(T x) {
    Box<T> b = { x };
    return b.get();
}

int main() {
    return f<int>(1);
}
COVE
out=$(capped timeout 20 "$COVE" check --index deep/copied.cove | tr '\t' '|')
grep -q '^spelling|struct Box<int>|' <<<"$out"
grep -q '^alias|deep/copied.cove|6|7|deep/copied.cove|1|8|struct copied::Box<int>|1$' <<<"$out"
answer=$(capped timeout 20 "$COVE" query def 'Box<int>::get' deep/copied.cove)
grep -q '^deep/copied.cove:6:7: method Box::get' <<<"$answer"
{ sed '/^int main/,$d' deep/copied.cove; sed '/^int main/,$d' deep/field.cove; } >deep/copied_field.cove
printf 'int main() {\n    G<int> *g = nullptr;\n    return f<int>(1);\n}\n' >>deep/copied_field.cove
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" check --index deep/copied_field.cove
[ "$status" -eq 1 ]
out=$(capped timeout 20 "$COVE" check --index deep/copied_field.cove 2>/dev/null | tr '\t' '|')
grep -q '^spelling|struct G<int>|' <<<"$out"
lacks -q '^spelling|struct Box<int>|' <<<"$out"
# A subject such a check names nothing for is an error, and the note that the check found errors still follows.
status=0
answer=$(capped timeout 20 "$COVE" query def 'Box<int>::get' deep/copied_field.cove 2>/dev/null) || status=$?
[ "$status" -eq 1 ]
grep -q "^note: 'cove check deep/copied_field.cove' found 1 error, shown on stderr, so answers may be incomplete$" \
    <<<"$answer"
# A C tag of a header counts among the program's tags, so a module's struct of its name gets its module and the C tag
# keeps its own spelling; a struct a module only declares counts once.
mkdir -p ctags/source
printf '[project]\nname = "ctags"\n' >ctags/cove.project
printf 'struct W {\n    int w;\n};\n' >ctags/source/w.h
printf 'struct Box<T> {\n    T value;\n}\n' >ctags/source/box.cove
printf 'import box;\nimport c "w.h";\n\ntypedef box::Box<struct W> CBox;\n' >ctags/source/c.cove
printf 'import box;\n\nstruct W {\n    int z;\n}\n\nstruct H;\n\ntypedef box::Box<W> DBox;
typedef box::Box<H *> HBox;\n' >ctags/source/d.cove
printf 'import c;\nimport d;\n\nint main() {\n    return 0;\n}\n' >ctags/source/main.cove
out=$(cd ctags && index)
for line in 'top|source/c.cove|4|28|4|type|source/c.cove|4|28|struct Box<struct W>||' \
    'top|source/d.cove|9|21|4|type|source/d.cove|9|21|struct Box<struct d::W>||' \
    'top|source/d.cove|10|23|4|type|source/d.cove|10|23|struct Box<struct H *>||' \
    'spelling|struct Box<struct W>|struct box::Box<struct W>' \
    'spelling|struct Box<struct d::W>|struct box::Box<struct d::W>' \
    'spelling|struct Box<struct H *>|struct box::Box<struct d::H *>'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done

# A typed discard `T _` declares nothing (spec 6.3), so it has no decl line, and a later `_` is the variable before it.
mkdir -p discards/source
printf '[project]\nname = "discards"\n' >discards/cove.project
cat >discards/source/main.cove <<'COVE'
(int, bool) halve(int v) { return v / 2, v % 2 == 0; }

int main() {
    int _ = 4;
    int half, bool _ = halve(_);

    return half + _ - 6;
}
COVE
out=$(cd discards && index)
[ "$(grep -c '^decl|source/main.cove|[0-9]*|[0-9]*|1|variable|' <<<"$out")" = 1 ]
grep -qxF 'decl|source/main.cove|4|9|1|variable|source/main.cove|4|9|int||' <<<"$out"
grep -qxF 'use|source/main.cove|7|19|1|variable|source/main.cove|4|9|int|read|' <<<"$out"

# A named argument is a use of the parameter it names, which it writes; a trait impl's function is called by its
# trait's parameter names (spec 7.16).
mkdir -p named/source
printf '[project]\nname = "named"\n' >named/cove.project
cat >named/source/main.cove <<'COVE'
trait Scale {
    int scaled(int factor) const;
}

struct Box {
    int w;
}

impl Scale for Box {
    int scaled(int k) const {
        return self.w * k;
    }
}

int twice(int v) {
    return 2 * v;
}

int main() {
    Box b = { .w = 2 };

    return twice(.v = 3) + b.scaled(.factor = 2) - 10;
}

trait Join {
    int joined(const Self *other) const;
}

impl Join for Box {
    int joined(const Box *o) const {
        return self.w + o.w;
    }
}

int joins(Box *a) {
    return a.joined(.other = a);
}
COVE
out=$(cd named && index)
grep -qxF 'use|source/main.cove|22|19|1|parameter|source/main.cove|15|15|int|write|' <<<"$out"
grep -qxF 'use|source/main.cove|22|38|6|parameter|source/main.cove|2|20|int|write|' <<<"$out"
# Its type is the one the parameter has at the call, `Self` being the impl's type.
grep -qxF 'use|source/main.cove|36|22|5|parameter|source/main.cove|26|28|const struct Box *|write|' <<<"$out"
# A name being typed is offered the parameter with its type at the call too.
printf '\nint unfinished(Box *a) {\n    return a.joined(.);\n}\n' >>named/source/main.cove
out=$(cd named && index 2>/dev/null)
grep -qxF 'argument|source/main.cove|40|21|other|const struct Box *' <<<"$out"

# A trait impl's function with `self` where its trait's has none, or the reverse, or with another number of parameters,
# which trait conformance reports, is named by its own parameters: `m` offers `a`, not `self`, `s` takes `.a`, and `k`
# offers nothing past its one parameter, read without running past the function's (spec 7.16). A `.` call whose type
# arguments are wrong offers none either, as its parameters would have the type parameters' types (spec 8.6).
mkdir -p shapes/source
printf '[project]\nname = "shapes"\n' >shapes/cove.project
cat >shapes/source/main.cove <<'COVE'
trait Tr {
    int m(int a);
    static int s(int a);
    int k(int a, int b);
}

struct Box {
    int w;
}

impl Tr for Box {
    static int m(int a) {
        return a;
    }
    int s(int a) {
        return a;
    }
    int k(int a) {
        return a;
    }
}

int main() {
    Box b = { .w = 2 };
    b.m(.);
    b.s(.a = 1);

    return b.k(1, .);
}

impl Box {
    static Box conv<U>(U u, int n = 1) {
        return (Box){ .w = n };
    }
}

void typed(Box b) {
    (void)b.conv<char, int>(.);
}
COVE
cd shapes
fails "expected a parameter's name" "$COVE" check
cd ..
[[ $stderr != *"has no parameter"* && $stderr != *"leaves out"* ]]
out=$(cd shapes && index 2>/dev/null | grep '^argument|')
[ "$out" == 'argument|source/main.cove|25|9|a|int' ]
# A static function called with `.`, an error, is offered its own first parameter: it has no `self` to skip.
printf '\nimpl Box {\n    static Box made(int w, int h = 1) {\n        return (Box){ .w = w + h };\n    }\n}\n' \
    >>named/source/main.cove
printf '\nBox statically(Box *a) {\n    return a.made(.);\n}\n' >>named/source/main.cove
out=$(cd named && index 2>/dev/null)
[ "$(grep -c '^argument|source/main.cove|50|19|' <<<"$out")" = 1 ]
grep -qxF 'argument|source/main.cove|50|19|w|int' <<<"$out"

# Doc statements (spec 2.8): at a statement's first entry, a span line from its `[` to after its `;` and a doc line of
# its comment; per entry a cdocentry line with its length, its parameters and results, `?` for what the build does not
# declare, and a use record at a found entry's name, at the member for a member; and a cdoc line at each place the
# header declares a documented name, tag or member, with the name and the comment's place, none for what is not found.
mkdir -p cdocs/source
printf '[project]\nname = "cdocs"\n' >cdocs/cove.project
cat >cdocs/source/dt.h <<'C'
int twice(int x);
int log_to(const char *format, ...);
void reset(void);
struct pair { int a; int b; };
typedef struct { long q; } box_t;
#define SQ(x) ((x) * (x))
#define LIMIT 4
C
cat >cdocs/source/main.cove <<'COVE'
import c "dt.h";

/** Doubles. */
[[doc(twice, log_to, reset)]];

[[doc(SQ, LIMIT)]];  // Macros.

/** A pair and its second. */
[[doc(struct pair, struct pair.b, box_t.q)]];

/** What another build has. */
[[doc(NOT_HERE, struct pair.c, box_t.c), optional]];

int main() {
    return 0;
}
COVE
out=$(cd cdocs && index)
while read -r line; do
    grep -qxF "$line" <<<"$out" || { echo "missing: $line" >&2; false; }
done <<'INDEX'
span|source/main.cove|4|7|4|4|4|1|31
doc|source/main.cove|4|7|3|1|3|16
cdocentry|source/main.cove|4|7|5|1|1
cdocentry|source/main.cove|4|14|6|1...|1
cdocentry|source/main.cove|4|22|5|0|0
use|source/main.cove|4|7|5|function|source/dt.h|1|5|||
use|source/main.cove|4|14|6|function|source/dt.h|2|5|||
use|source/main.cove|4|22|5|function|source/dt.h|3|6|||
span|source/main.cove|6|7|6|6|6|1|20
doc|source/main.cove|6|7|6|22|6|32
cdocentry|source/main.cove|6|7|2|1|-
cdocentry|source/main.cove|6|11|5|-|-
use|source/main.cove|6|7|2|macro|source/dt.h|6|9|||
use|source/main.cove|6|11|5|macro|source/dt.h|7|9|||
span|source/main.cove|9|7|9|9|9|1|46
doc|source/main.cove|9|7|8|1|8|30
cdocentry|source/main.cove|9|7|11|-|-
cdocentry|source/main.cove|9|20|13|-|-
cdocentry|source/main.cove|9|35|7|-|-
use|source/main.cove|9|14|4|struct|source/dt.h|4|8|||
use|source/main.cove|9|32|1|property|source/dt.h|4|26|||struct pair
use|source/main.cove|9|41|1|property|source/dt.h|5|23|||box_t
span|source/main.cove|12|7|12|12|12|1|53
doc|source/main.cove|12|7|11|1|11|31
cdocentry|source/main.cove|12|7|8|?|?
cdocentry|source/main.cove|12|17|13|?|?
cdocentry|source/main.cove|12|32|7|?|?
INDEX
cdocs=$(grep '^cdoc|' <<<"$out")
[ "$cdocs" == "$(cat <<'INDEX'
cdoc|source/dt.h|1|5|twice|source/main.cove|3|1|3|16
cdoc|source/dt.h|2|5|log_to|source/main.cove|3|1|3|16
cdoc|source/dt.h|3|6|reset|source/main.cove|3|1|3|16
cdoc|source/dt.h|4|26|struct pair.b|source/main.cove|8|1|8|30
cdoc|source/dt.h|4|8|struct pair|source/main.cove|8|1|8|30
cdoc|source/dt.h|5|23|box_t.q|source/main.cove|8|1|8|30
cdoc|source/dt.h|6|9|SQ|source/main.cove|6|22|6|32
cdoc|source/dt.h|7|9|LIMIT|source/main.cove|6|22|6|32
INDEX
)" ]
# No record at the statements' entries that the build does not declare.
[ -z "$(grep '^use|source/main.cove|12|' <<<"$out")" ]
# One macro call declares two structs' `len` members, a function `len` and a tag at one place: each documented one
# has a cdoc line of its own, its key in its name space of C (C23 6.2.3), a member's after its struct's name, which a
# C member's use record carries as its container.
mkdir -p cdoclens/source
printf '[project]\nname = "cdoclens"\n' >cdoclens/cove.project
printf '#define LENS struct sized { int len; }; struct other { int len; }; int len(const struct sized *s);\nLENS\n' \
    >cdoclens/source/lens.h
cat >cdoclens/source/main.cove <<'COVE'
import c "lens.h";

[[doc(struct sized.len)]];  // The size.
[[doc(struct other.len)]];  // The other size.
[[doc(len, struct sized)]];  // Measures.

int main() {
    struct sized s = { 1 };
    return s.len;
}
COVE
out=$(cd cdoclens && index)
[ "$(grep '^cdoc|' <<<"$out")" == "$(cat <<'INDEX'
cdoc|source/lens.h|2|1|len|source/main.cove|5|30|5|42
cdoc|source/lens.h|2|1|struct other.len|source/main.cove|4|29|4|47
cdoc|source/lens.h|2|1|struct sized|source/main.cove|5|30|5|42
cdoc|source/lens.h|2|1|struct sized.len|source/main.cove|3|29|3|41
INDEX
)" ]
grep -qxF 'use|source/main.cove|9|14|3|property|source/lens.h|2|1|int|read|struct sized' <<<"$out"

# A member that an object-like macro replaces, as glibc's `st_mtime`, is the macro's: its use is a macro's use, which
# targets the `#define`, so hover shows the macro's doc statement there, by the macro's bare name.
mkdir -p mdocs/source
printf '[project]\nname = "mdocs"\n' >mdocs/cove.project
printf 'struct when { struct { long sec; } at; };\n#define stamp at.sec\n' >mdocs/source/mm.h
cat >mdocs/source/main.cove <<'COVE'
import c "mm.h";

[[doc(stamp)]];    // The seconds. See: mm.h.

long seconds(struct when *w) {
    return w.stamp;
}
COVE
out=$(cd mdocs && index)
grep -qxF 'use|source/main.cove|6|14|5|macro|source/mm.h|2|9|long|read|' <<<"$out"
grep -qxF 'cdoc|source/mm.h|2|9|stamp|source/main.cove|3|20|3|46' <<<"$out"

# A use of an object-like macro whose value designates a function, a lone name in its replacement list, as `cb` and
# `PAREN`, through another macro, as `CHAIN`, or a macro that names itself, as `same`, has a `designates` line to that
# function, with its name, so that a call of the macro is a call of the function; a macro whose value is a pointer, as
# `GP` and the member macro `handler`, has a `callable` line. `(*hook)`, a function reached through a pointer,
# designates none, nor does `OFF`, an address computed from a function's, nor `co`, whose `other` a function-like macro
# replaces when the expansion is rescanned. Every call of a macro, function-like, object-like or a member macro, its
# name in parentheses or not, has a `macrocall` line with the call's type, and an `untyped` line where Cove cannot tell
# that type, as for `CO2(a, b)`.
mkdir -p alias/source
printf '[project]\nname = "alias"\n' >alias/cove.project
cat >alias/source/alias.h <<'C'
int real(int x);
#define cb real
extern int (*hook)(int);
#define GP hook
#define DEREF (*hook)
#define PAREN (real)
int other(int x);
#define other(x) real(x)
#define co other
#define OFF (*(int (*)(int))((char *)other + 16))
#define CHAIN cb
int same(int x);
#define same same
#define SAME same
struct act { union { int (*fn)(int); } u; };
#define handler u.fn
#define CAT(x, y) x##y
#define CO2 CAT
C
cat >alias/source/main.cove <<'COVE'
import c "alias.h";

int use(void) {
    return cb(1) + GP(2) + DEREF(3) + PAREN(4) + co(5) + other(6);
}

int more(struct act *a) {
    return OFF(7) + CHAIN(8) + SAME(9) + a.handler(10);
}

int paren(void) {
    int a = 1;
    int b = 2;
    return (cb)(11) + (GP)(12) + CO2(a, b);
}
COVE
out=$(cd alias && index)
grep -qxF 'use|source/main.cove|4|12|2|macro|source/alias.h|2|9|int (int)|call|' <<<"$out"
[ "$(grep -E '^(callable|designates|macrocall)\|' <<<"$out")" == "$(cat <<'INDEX'
callable|source/alias.h|16|9
callable|source/alias.h|4|9
designates|source/main.cove|14|13|source/alias.h|1|5|real
designates|source/main.cove|4|12|source/alias.h|1|5|real
designates|source/main.cove|4|39|source/alias.h|1|5|real
designates|source/main.cove|8|21|source/alias.h|1|5|real
designates|source/main.cove|8|32|source/alias.h|12|5|same
macrocall|source/main.cove|14|13|int
macrocall|source/main.cove|14|24|int
macrocall|source/main.cove|14|34|
macrocall|source/main.cove|4|12|int
macrocall|source/main.cove|4|20|int
macrocall|source/main.cove|4|28|int
macrocall|source/main.cove|4|39|int
macrocall|source/main.cove|4|50|int
macrocall|source/main.cove|4|58|int
macrocall|source/main.cove|8|12|int
macrocall|source/main.cove|8|21|int
macrocall|source/main.cove|8|32|int
macrocall|source/main.cove|8|44|int
INDEX
)" ]
grep -qxF 'untyped|source/main.cove|14|34|libclang reports "use of undeclared identifier '\''CAT'\''" for the expansion of '\''CO2'\'' here' \
    <<<"$out"

# A function-like macro's name in another macro's argument names what printing settles (spec 2.4): the function the
# macro hides where C leaves the name a name, the macro where C calls it, and nothing where the expansion does not tell
# or where an error elsewhere stops printing, except a name whose macro hides nothing, which can name only the macro.
cp -r "$(dirname "$0")/../diagnostics/macro_argument_names" settled
out=$(cd settled && index main.cove 2>/dev/null || true)
grep -qxF 'use|main.cove|178|24|5|function|./names.h|11|19||macro|' <<<"$out"
grep -qxF 'use|main.cove|160|11|5|macro|./names.h|15|9||macro|' <<<"$out"
grep -qxF 'use|main.cove|162|10|5|function|./names.h|11|19||macro|' <<<"$out"
grep -qxF 'use|main.cove|145|11|5|macro|./names.h|3|9||macro|' <<<"$out"
if grep -qE '^use\|main.cove\|163\|9\|' <<<"$out"; then exit 1; fi
printf '\nint broken() {\n    return nosuchthing;\n}\n' >>settled/main.cove
out=$(cd settled && index main.cove 2>/dev/null || true)
if grep -qE '^use\|main.cove\|(178\|24|160\|11|162\|10)\|' <<<"$out"; then exit 1; fi
grep -qxF 'use|main.cove|145|11|5|macro|./names.h|3|9||macro|' <<<"$out"

# A call Cove makes where no name is written (docs/build/editor-index.md, The editor index): a `made` line at the token
# that stands for it, the call's `(` for an argument's view or key form, the operator for a comparison's view and for
# an operator of std::ops on a struct or a `T`, the `[` of `s[i]` and `x[a:b]`, to the function it calls, or on a `K`
# or `T` its trait's; two calls at one `==` are two lines; and no `use` record at the `[`. A target in std is written
# `std/<file>`, its place left out; std's own lines are left out.
mkdir -p made
cat >made/made.cove <<'COVE'
import std::string { Str, String };
import std::map { Map };
import std::slice { Slice };
import std::ops;
import std::hash;

struct Money {
    int cents;
}

impl ops::Eq for Money {
    bool equals(const Money *other) const {
        return self.cents == other.cents;
    }
}

impl ops::Ord for Money {
    int compare(const Money *other) const {
        return self.cents - other.cents;
    }
}

impl ops::Add for Money {
    Money add(const Money *other) const {
        return (Money){ self.cents + other.cents };
    }
}

size_t count(Str s) {
    return s.len;
}

bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k) {
    return m.get(*k) != nullptr;
}

int same<T: ops::Eq>(const T *a, const T *b) {
    return *a == *b;
}

int strings(const String *name) {
    size_t n = count(*name);
    int eq = *name == "x";
    Map<String, int> m = {};
    const int *got = m.get(*name);

    return (int)n + eq + (got != nullptr) + has(&m, name);
}

int slices() {
    int a[3] = { 1, 2, 3 };
    Slice<int> s = a;
    Slice<int> part = s[1:2];
    Slice<int> rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int money() {
    Money x = { 1 };
    Money y = x + x;

    return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);
}

int main() {
    String name = {};

    return strings(&name) + slices() + money();
}
COVE
out=$(cd made && "$COVE" check --index made.cove | tr '\t' '|')
[ "$(grep '^made|made.cove|' <<<"$out" | sed -E 's#\|[^|]*/std/([a-z_/]+)\.cove\|[0-9]+\|[0-9]+\|#|std/\1|#' | LC_ALL=C sort)" == \
    "$(LC_ALL=C sort <<'INDEX'
made|made.cove|42|21|1|std/string|as_str
made|made.cove|43|20|2|std/string|as_str
made|made.cove|43|20|2|std/string|equals
made|made.cove|45|27|1|std/string|key
made|made.cove|34|17|1|std/ops|key
made|made.cove|56|13|1|std/slice|at
made|made.cove|53|24|1|std/slice|slice
made|made.cove|54|24|1|std/slice|slice_from
made|made.cove|61|17|1|made.cove|24|11|add
made|made.cove|63|15|2|made.cove|12|10|equals
made|made.cove|63|26|1|made.cove|18|9|compare
made|made.cove|38|15|2|std/ops|equals
INDEX
)" ]
lacks -q '^use|made.cove|56|13|' <<<"$out"

# The `fix` lines on stderr (docs/build/editor-index.md, Fixes): for each file, the titles of a diagnostic's fixes in
# order, and for each fix that the file with its edits applied has neither the diagnostic nor, but for those the row
# names, another; the same for the edits of the `rewrite` lines on stdout, after which the switch has none; a build of the
# files the fixes and rewrites wrote code to prints no warning.
mkdir -p fixes/x fixes/lib
cat >fixes/fixes.py <<'PY'
import os
import re
import shutil
import subprocess
import sys

COVE = sys.argv[1]
UNESCAPED = {"\\\\": "\\", "\\n": "\n", "\\t": "\t"}
SUPPORT = {
    "low.h": "int low_value(void);\n",
    "low.cove": 'import c "low.h";\nexport c "low.h";\n',
    "mid.cove": "import low;\n",
    "shape.cove": "struct P {\n    int x;\n}\n",
    "tr.cove": "trait Tr {\n    int m() const;\n    static int s();\n}\n",
    "area.cove": """import shape { P };

impl P {
    int area() const {
        return self.x;
    }

    static P unit() {
        return (P){ 1 };
    }
}
""",
    "own.cove": """import std::slice { Slice };
import std::string { AsStr, Str };
import tr;

struct O {
    int x;
}

Slice<int> slice(int *at) {
    return (Slice<int>){ at, 1 };
}

impl AsStr for O {
    Str as_str() const {
        return "o";
    }
}

impl int {
    int twice() const {
        return 2 * *self;
    }
}

impl tr::Tr for O {
    int m() const {
        return self.x;
    }

    static int s() {
        return 1;
    }
}
""",
    "hub.cove": "import area;\nimport own;\n\ntypedef own::O O;\n",
    "macros.h": "#define area(x) x\n#define TWICE(x) ((x) + (x))\n",
    "sum.cove": """import std::types { size_t };

struct Unit {
    int n;
}

trait Area {
    static Unit unit(size_t n, const Self *like);
    (int, Unit) split<U: Area>(U (*f)(int a), int k) const;
    int log(const char *format, ...args) const;
    int name() const;
}
""",
    "unlisted.cove": """trait Tr {
    int m() const;
}

T twice<T>(T x) {
    return x;
}
""",
    "lib/bad.cove": "int bad() {\n    return io::printf(\"\");\n}\n",
}


def check(text, *options, **env):
    """The diagnostics of `text` as main.cove, each `(line, fixes)`, a fix `(title, edits)`, and the whole stderr."""
    with open("main.cove", "w") as out:
        out.write(text)

    run = subprocess.run([COVE, "check", *options, "main.cove"], capture_output=True, text=True,
                         env={**os.environ, **env})
    found = []

    for line in run.stderr.splitlines():
        if line.startswith("fix\t"):
            title, *rest = [re.sub(r"\\[\\nt]", lambda m: UNESCAPED[m[0]], each) for each in line.split("\t")[1:]]
            found[-1][1].append((title, [(int(a), int(b), new) for a, b, new in zip(*[iter(rest)] * 3)]))
        elif re.match(r"[^\s:][^:]*:\d+:\d+: (error|warning): ", line):
            found.append((line, []))

    return found, run.stderr


def apply(text, edits):
    """`text` with a fix's edits, whose offsets count bytes; insertions at one offset stand in the order given."""
    data, at, out = text.encode(), 0, b""

    for start, end, new in sorted(edits, key=lambda edit: edit[0]):
        assert at <= start <= end <= len(data), edits
        out += data[at:start] + new.encode()
        at = end

    return (out + data[at:]).decode()


def row(text, message, *titles, expect=None, leaves=()):
    """
    Check one file.

    Args:
        text: the file.
        message: a part of the diagnostic's line, which the last such diagnostic is taken by.
        titles: the titles of its fixes, in order.
        expect: by title, text the fixed file holds.
        leaves: parts of the lines of other diagnostics the fixed file may have.

    Returns:
        The fixed files, by title.
    """
    found, stderr = check(text, "--index")
    fixes = [each for line, each in found if message in line]
    assert fixes, (message, stderr)
    assert [title for title, _ in fixes[-1]] == list(titles), (titles, stderr)
    assert not re.search("^fix\t", check(text)[1], re.M), text
    fixed = {title: apply(text, edits) for title, edits in fixes[-1]}

    for title, after in fixed.items():
        found, stderr = check(after, "--index")
        lines = [line for line, _ in found if not any(known in line for known in leaves)]
        assert not lines and all(message not in line for line, _ in found), (title, after, stderr)
        assert (expect or {}).get(title, "") in after, (title, after)

    return fixed


for name, content in SUPPORT.items():
    with open(name, "w") as out:
        out.write(content)

# Modules whose path ends as the name's; the note on the missing index stays the last line.
MAIN = 'int main() {\n    (void)io::printf("é\\n");\n\n    return 0;\n}\n'
NO_IO = "unknown module 'io' in 'io::printf'"
NO_STD = "unknown module 'std' in "
IO = ["Import 'std::io'", "Import 'std::libc::io'"]
row(MAIN, NO_IO, *IO, expect={IO[0]: "import std::io;\n\n" + MAIN})
assert check(MAIN, "--index")[1].splitlines()[-1].startswith("cove: note: no index: main.cove:2:11: unknown module")
row("import std::io as sio;\n\n" + MAIN, NO_IO, "Write 'sio::'", IO[1], expect={"Write 'sio::'": "(void)sio::printf("},
    leaves=["imported but never used"])
STR = 'int main() {\n    std::string::Str s = "a";\n\n    return (int)s.len;\n}\n'
row(STR, NO_STD, "Import 'std::string'",
    expect={"Import 'std::string'": "import std::string;\n\nint main() {\n    string::Str s"})
row("import std::string;\n\n" + STR, NO_STD, "Write 'string::'")
row("int main() {\n    return std::nope::x;\n}\n", NO_STD)

# The place of an added import: above the last one, else above the first token or the comment on it.
for before, after in [
        ("#!/usr/bin/env -S cove run\n// A licence.\n\n", ""),
        ("/**\n * The module.\n */\n\n", "/** Its main. */\n"),
        ("// A licence.\n\n", "#if 1\n#endif\n\n"),
        ("", "import std::types; /* its\n types */\n\ntypes::size_t n = 1;\n\n"),
        ("import std::types;\n", "import low;\nexport low;\n\ntypes::size_t n = 1;\n\n")]:
    row(before + after + MAIN, NO_IO, *IO, expect={IO[0]: before + "import std::io;\n"})

# A name taken by another module's import, beside which the added one binds the last two segments, and a module of a
# COVE_PATH directory, which is not the user's to edit.
with open("x/io.cove", "w") as out:
    out.write("int other() {\n    return 1;\n}\n")

row('import x::io;\n\nint main() {\n    (void)std::io::printf("");\n\n    return io::other();\n}\n', NO_STD,
    "Import 'std::io'", expect={"Import 'std::io'": "import std::io as std_io;\nimport x::io;"})
os.remove("x/io.cove")
lines, stderr = check("import bad;\n\nint main() {\n    return bad::bad();\n}\n", "--index", COVE_PATH="lib")
assert len(lines) == 1 and NO_IO in lines[0][0] and not lines[0][1], stderr

# A name each of two imports declares, in each form of an import list.
NO_STR = "'Str' is not a declared type"
ADD = "Add 'Str' to the import of 'std::string'"
WRITE = "Write 'string::Str'"
USE_STR = '\nint main() {\n    Str s = "a";\n\n    return (int)s.len;\n}\n'
LISTED = {ADD: "import std::string { Str };"}
row("import std::string;\n" + USE_STR, NO_STR, ADD, WRITE, expect={**LISTED, WRITE: "    string::Str s"})
row("import std::string { };\n" + USE_STR, NO_STR, ADD, WRITE, expect=LISTED)
row("import std::string as s;\n" + USE_STR, NO_STR, ADD, "Write 's::Str'",
    expect={ADD: "import std::string as s { Str };"})
with open("again.cove", "w") as out:
    out.write("import std::string;\nexport std::string;\n")
row("import std::string { String as Text, };\nimport again;\n" + USE_STR + "\nvoid f(const Text *t) {\n}\n", NO_STR,
    ADD, WRITE, "Add 'Str' to the import of 'again'", "Write 'again::Str'",
    expect={ADD: "import std::string { String as Text, Str, };"}, leaves=["imported but never used"])

# A slice without its module.
row("int main() {\n    int a[3] = { 1, 2, 3 };\n\n    return a[0:2][1];\n}\n", "'[a:b]' needs", "Import 'std::slice'")
row("import own;\n\nint main() {\n    int a = 1;\n\n    return own::slice(&a)[0];\n}\n",
    "'[]' on 'struct Slice<int>' needs", "Import 'std::slice'", leaves=["imported but never used"])

# Braces put around the items, whose comments and line breaks stay.
BRACES = "struct Q {\n    P a;\n    P b;\n}\n\nstruct P {\n    int x;\n    int y;\n}\n\nint main() {\n" \
    "    Q q = { %s };\n\n    return q.a.x + q.b.y;\n}\n"
ITEMS = ["1, 2, /* c */ 3,\n        4", "{ 1, 2 }, /* c */ 3,\n        4", "{ 1, 2 }, /* c */ { 3,\n        4 }"]
for items, braced, left in zip(ITEMS, ITEMS[1:], (["needs braces of its own"], [])):
    found, stderr = check(BRACES % items, "--index")
    assert [title for title, _ in found[0][1]] == ["Add the braces"], stderr
    assert apply(BRACES % items, found[0][1][0][1]) == BRACES % braced, stderr
assert not check(BRACES % ITEMS[2], "--index")[0]

# The functions an impl lacks, as its trait declares them, with the names the impl's file must write for them.
TRAP = " {\n        __builtin_trap();\n    }\n"
AREA = "Add the missing functions of 'Area'"
NAME = "    int name() const {\n        return self.x;\n    }\n"
STRUCT = "struct P {\n    int x;\n}\n\n"
MISSING = "\n    static sum::Unit unit(size_t n, const Self *like)" + TRAP + \
    "\n    (int, sum::Unit) split<U: sum::Area>(U (*f)(int a), int k) const" + TRAP + \
    "\n    int log(const char *format, ...args) const" + TRAP
MAIN_P = "\nint main() {\n    P p = { 1 };\n\n    return p.name();\n}\n"
fixed = row("import std::types { size_t };\nimport sum;\n\n" + STRUCT + "impl sum::Area for P {\n" + NAME + "}\n" +
            MAIN_P, "is missing 'log'", AREA, expect={AREA: NAME + MISSING + "}\n"})
with open("filled.cove", "w") as out:
    out.write(fixed[AREA])
KEY = "Add the missing functions of 'Key'"
OPS = "import std::io;\nimport std::ops;\nimport std::types;\nimport std::string%s;\n\n" + STRUCT + "impl ops::Key<%s> for P {%s}\n\nint main() {\n" \
    "    return 0;\n}\n"
for listed, form, body, start in [("", "string::Str", "\n", "\n"), (" { Str }", "Str", " ", " \n"),
                                  (" { Str }", "string::Str", "", "\n"), ("", "float<4>", "\n", "\n"),
                                  ("", "io::FILE", "\n", "\n"), ("", "types::int64_t", "\n", "\n")]:
    row(OPS % (listed, form, body), "is missing 'compare_key'", KEY, expect={
        KEY: "for P {" + start + "    " + form + " key() const" + TRAP + "\n    int compare_key(const " + form +
             " *form) const" + TRAP + "}\n"}, leaves=["imported but never used"])
for form in ("int *", "const int"):
    row(OPS % ("", form, "\n"), "is missing 'compare_key'")

# A result thrown away, cast only where the call is the whole statement.
CALLS = "import std::ops;\nimport shape;\nimport area;\n\nint g() {\n    return 1;\n}\n\n(int, int) two() {\n" \
    "    return 1, 2;\n}\n\nstruct V {\n    int x;\n}\n\nimpl ops::Add for V {\n    V add(const V *b) const {\n" \
    "        return (V){ self.x + b.x };\n    }\n}\n\nvoid f(shape::P *p, int c, V a) {\n    %s\n}\n\nint main() {\n" \
    "    return 0;\n}\n"
UNUSED = "is unused; cast it"
CAST = "Cast to (void)"
for call, cast in [("g();", "(void)g();"), ("two();", "(void)two();"), ("p?.area();", "(void)p?.area();"),
                   ("(g());", "(void)(g());"), ("[[inline]] g();", "[[inline]] (void)g();"),
                   ("defer g();", "defer (void)g();"), ("if (c) { g(); }", "if (c) { (void)g(); }")]:
    row(CALLS % call, UNUSED, CAST, expect={CAST: "    " + cast + "\n"})
for call in ("c ? g() : g();", "1, g();", "for (; c > 0; g()) { c--; }", "a + a;"):
    row(CALLS % call, UNUSED)

# An impl whose module only a hub imports.
HUB = "import shape { P };\nimport hub;\nimport std::string { Str };\nimport tr;\n\nint length(Str s) {\n" \
    "    return (int)s.len;\n}\n\nint main() {\n    P p = { 1 };\n    hub::O o = { 2 };\n\n" \
    "    return p.x + o.x + %s;\n}\n"
for use, owner in [("p.area()", "area"), ("P::unit().x", "area"), ("tr::Tr::m(&o)", "own"),
                   ("hub::O::tr::Tr::s()", "own"), ("p.x.twice()", "own"), ("length(o)", "own")]:
    row(HUB % use, f"is defined in an impl in module '{owner}'", f"Import '{owner}'",
        leaves=["imported but never used"])

# A postponed error, which a macro's expansion settles twice, and its fix are reported once.
lines, stderr = check('import shape { P };\nimport hub;\nimport c "macros.h";\n\nint main() {\n    P p = { 1 };\n\n'
                      "    return TWICE(p.area);\n}\n", "--index")
assert [title for line, fixes in lines if "'area'" in line for title, _ in fixes] == ["Import 'area'"], stderr

# A C name another module exposes.
row("import mid;\n\nint main() {\n    return low_value();\n}\n", "'low_value' is not visible here", "Import 'low'")

# Names nothing imports: the modules that declare them, by the number of segments, then by path (docs/build/
# editor-index.md, Names).
BODY = "int main() {\n    %s\n\n    return 0;\n}\n"
NO = "'%s' is not declared"
NO_TYPE = "'%s' is not a declared type"
FROM = "Import '%s' from '%s'"
UNUSED_IMPORT = "imported but never used"
row(BODY % '(void)open_file("a", "r");', NO % "open_file", FROM % ("open_file", "std::io"),
    expect={FROM % ("open_file", "std::io"): "import std::io { open_file };\n\nint main() {\n    (void)open_file("},
    leaves=["'open_file'", "argument"])
CREATE = "Create the function '%s'"
CREATE_METHOD = "Create the method '%s'"
row(BODY % "spawn();", NO % "spawn", FROM % ("spawn", "std::os"), FROM % ("spawn", "std::thread"), CREATE % "spawn",
    leaves=["argument", "unused", "'spawn'"])
PRINTS = BODY % '(void)fprintf(nullptr, "x");'
LIBC_IO = FROM % ("fprintf", "std::libc::io")
row(PRINTS, NO % "fprintf", FROM % ("fprintf", "std::libc"), LIBC_IO)
row("import std::types as io;\n\n" + PRINTS, NO % "fprintf", FROM % ("fprintf", "std::libc"), LIBC_IO,
    expect={LIBC_IO: "import std::libc::io as libc_io { fprintf };\n"}, leaves=[UNUSED_IMPORT])
row("import std::io;\n\n" + PRINTS, "'fprintf' is not visible here", "Import 'std::libc::io'",
    expect={"Import 'std::libc::io'": "import std::libc::io as libc_io;\n"}, leaves=[UNUSED_IMPORT])
os.remove("again.cove")  # it passes on all of std::string
STR_FROM = FROM % ("Str", "std::string")
for text in (BODY % "Str s = {};\n    (void)s;", "void f(Str s) {\n}\n\n" + BODY % ";",
             "struct Q {\n    Str s;\n}\n\n" + BODY % ";"):
    row(text, NO_STR, STR_FROM, expect={STR_FROM: "import std::string { Str };\n"})
NO_STRING = "unknown module 'String' in 'String::from'"
MADE = BODY % 'String s = {};\n    (void)String::from("a");\n    (void)s;'
row("import std::string { };\n\n" + BODY % '(void)String::from("a");', NO_STRING,
    "Add 'String' to the import of 'std::string'", "Write 'string::String'", leaves=["must"])
row(BODY % '(void)String::from("a");', NO_STRING, FROM % ("String", "std::string"), leaves=["must"])
row(BODY % "int n = EOF;\n    (void)n;", NO % "EOF", FROM % ("EOF", "std::libc"), FROM % ("EOF", "std::libc::io"))
LIST = FROM % ("List", "std::list")
for use in ("List<int> xs = {};\n    (void)xs;", "(void)sizeof(List<int>);", "const List<int> *p = nullptr;\n    (void)p;",
            "const List<int> xs = {};\n    (void)xs;"):
    row(BODY % use, NO_TYPE % "List", LIST, expect={LIST: "import std::list { List };\n"})
row(BODY % "int files = 1;\n    FILE *file = nullptr;\n    (void)file;\n    (void)files;", NO_TYPE % "FILE",
    FROM % ("FILE", "std::libc"), FROM % ("FILE", "std::libc::io"))
row("import std::string { Str };\n\n" + BODY % "List<Str> xs = {};\n    (void)xs;", NO_TYPE % "List", LIST)
row(BODY % "List<Str> xs = {};\n    (void)xs;", NO_TYPE % "List", LIST, leaves=[NO_STR])
row(BODY % "(void)twice<int>(2);", NO % "twice", FROM % ("twice", "unlisted"))
ADDS = STRUCT + "impl %s for P {\n    P add(const P *b) const {\n        return (P){ self.x + b.x };\n    }\n}\n\n" + BODY % ";"
row(ADDS % "Add", "unknown trait 'Add'", FROM % ("Add", "std::ops"))
row(ADDS % "ops::Add", "unknown module 'ops' in 'ops::Add'", "Import 'std::ops'")
row("T id<T: Tr>(T x) {\n    return x;\n}\n\n" + BODY % ";", "unknown trait 'Tr'", FROM % ("Tr", "tr"),
    FROM % ("Tr", "unlisted"))
lines, stderr = check(BODY % "if (x < n && y > n) {\n    }", "--index")
assert [line.split("error: ")[1].split(" (")[0] for line, _ in lines][:2] == [NO % "x", NO % "n"], stderr


def spelled(text, message, *names, place=None, others=(), create=(), leaves=()):
    """
    Check one misspelled name, as row does.

    Args:
        text: the file.
        message: a part of the error's line.
        names: the names suggested, in order; none for no suggestion.
        place: the note's line and column, where they are not the error's.
        others: the titles of the fixes before those that change the name.
        create: the titles of those after them.
        leaves: parts of the lines of other diagnostics the fixed file may have.
    """
    row(text, message, *others, *(f"Change to '{name}'" for name in names), *create, leaves=leaves)
    found, stderr = check(text, "--index")
    line = [line for line, _ in found if message in line][-1]
    at = place or ":".join(line.split(":")[1:3])
    expected = [f"main.cove:{at}: note: did you mean {' or '.join(map(repr, names))}?"] if names else []
    assert [each for each in stderr.splitlines() if "did you mean" in each] == expected, stderr


# A misspelled name: the names one letter away that the same lookup finds.
SPELLING = {
    "statics.cove": "static int hidden() {\n    return 1;\n}\n\nint shown() {\n    return hidden() + _inner();\n}\n\nint _inner() {\n    return 1;\n}\n",
    "places.cove": "int line = 3;\n\nint point() {\n    return 1;\n}\n\nint shapes() {\n    return 1;\n}\n\n"
                   "struct Point {\n    int x;\n}\n\nimpl Point {\n    static int make() {\n        return 1;\n    }\n}\n\n"
                   "trait Shape {\n    int area() const;\n}\n\nint apply(int x) {\n    return x;\n}\n\n"
                   "int (*handler)(int) = apply;\n",
    "late.cove": "typedef int (*Callback)(int x);\n\nint apply(int x) {\n    return x;\n}\n\nCallback handler = apply;\n",
    "times.cove": 'import c "time.h";\n\nint now() {\n    return (int)time(nullptr);\n}\n',
}
for name, content in SPELLING.items():
    with open(name, "w") as out:
        out.write(content)
IO_IMPORT, LIST_IMPORT = "import std::io;\n\n", "import std::list { List };\n\n"
NO_MEMBER = "'struct %s' has no member named '%s'"
NO_DECLARATION = "module 'std::io' has no declaration named 'prinft'"
WIDE = "struct P {\n    int width;\n}\n\n"
POINT = "struct Point {\n    int x;\n}\n\nimpl %s {\n    static Point make(int x) {\n        return (Point){ x };\n    }\n}\n\n"
SHAPE = "trait Shape {\n    int area() const;\n}\n\n" + STRUCT + \
    "impl %s for P {\n    int %s() const {\n        return self.x;\n    }\n}\n\n"
SHAPED = SHAPE % ("Shape", "area")
ONE_X = "P p = { 1 };\n\n    return %s;"
XS = LIST_IMPORT + BODY % "List<int> xs = {};\n    defer xs.free();\n    %s"
USE_LIST = LIST_IMPORT + "void f(List<int> *p) {\n    %s\n}\n\n" + BODY % ";"
TIME = 'import c "time.h";\n\n'
PLACES = "import places;\n\n"
IMPL_FOR = PLACES + STRUCT + "impl places::%s for P {\n    int area() const {\n        return self.x;\n    }\n}\n\n" + BODY % ";"
IMPL_ON = PLACES + "impl places::%s {\n    static int zero() {\n        return 0;\n    }\n}\n\n" + BODY % ";"
BOUND = PLACES + "int size<T: places::%s>(const T *x) {\n    return x.area();\n}\n\n" + BODY % ";"
NODES = "struct Node {\n    int x;\n}\n\n" + BODY % "Node nodes[2] = {};\n    %s"
APPLY = "int apply(int x) {\n    return x;\n}\n\n"
CALLBACK = "typedef int (*Callback)(int x);\n\n"
NO_PLACE = "module 'places' has no declaration named '%s'"
COLOR = "enum Color { RED_COLOR };\n\n"
SCALE = "int f(int factor, int shift = 1) {\n    return factor + shift;\n}\n\n"

for text, message, name, options in [
        (IO_IMPORT + BODY % '(void)io::prinft("a");', NO_DECLARATION, "printf", {}),
        ("import std::io { prinft };\n\n" + BODY % '(void)printf("a");', NO_DECLARATION, "printf", {}),
        (IO_IMPORT + BODY % '(void)ioo::printf("a");', "unknown module 'ioo' in 'ioo::printf'; is it imported?", "io", {}),
        ((POINT % "Point").replace("Point", "Pint") + BODY % "return Pnit::make(1).x;",
         "unknown module 'Pnit' in 'Pnit::make'; is it imported?", "Pint", {}),
        (BODY % "int count = 1;\n\n    return cuont;", NO % "cuont", "count", {}),
        ("int total(int count) {\n    return count;\n}\n\n" + BODY % "return totl(1);", NO % "totl", "total",
         {"create": [CREATE % "totl"]}),
        (COLOR + BODY % "return RED_COLR;", NO % "RED_COLR", "RED_COLOR", {}),
        ("T twice<T>(T xvalue) {\n    return xvlaue;\n}\n\n" + BODY % "return twice<int>(0);", NO % "xvlaue", "xvalue",
         {}),
        ("int *f() {\n    return nulptr;\n}\n\n" + BODY % "(void)f();", NO % "nulptr", "nullptr", {}),
        (LIST_IMPORT + BODY % "Lisst<int> xs = {};\n    xs.free();", NO_TYPE % "Lisst", "List", {}),
        ("flaot f = 1;\n\n" + BODY % "return (int)f;", NO_TYPE % "flaot", "float", {}),
        (TIME + BODY % "return (int)clokc();", NO % "clokc", "clock", {}),
        (TIME + BODY % "struct tm t = {};\n\n    return t.tm_yera;", NO_MEMBER % ("tm", "tm_yera"), "tm_year", {}),
        (XS % "(void)xs.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (USE_LIST % "(void)p.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (USE_LIST % "(void)p?.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (WIDE + BODY % (ONE_X % "p.widht"), NO_MEMBER % ("P", "widht"), "width", {}),
        (WIDE + "struct Q {\n    compose P base;\n}\n\n" + BODY % "Q q = {};\n\n    return q.widht;",
         NO_MEMBER % ("Q", "widht"), "width", {}),
        (WIDE + BODY % "P p = { .widht = 1 };\n\n    return p.width;", NO_MEMBER % ("P", "widht"), "width", {}),
        ("import own;\n\n" + BODY % "int x = 1;\n\n    return x.twcie();", "'int' has no method named 'twcie' (spec 3.8)",
         "twice", {}),
        (POINT % "Point" + BODY % "return Point::mkae(1).x;", "'Point' has no static function named 'mkae'", "make",
         {"place": "12:19"}),
        ("int f(int factor = 1) {\n    return factor;\n}\n\n" + BODY % "return f(.facotr = 3);",
         "'f' has no parameter 'facotr' (spec 7.16)", "factor", {}),
        (SHAPE % ("Shpe", "area") + BODY % (ONE_X % "p.area()"), "unknown trait 'Shpe'", "Shape", {}),
        (POINT % "Pont" + BODY % "return Point::make(1).x;", "unknown struct 'Pont' in impl; ", "Point", {}),
        (SHAPED + BODY % (ONE_X % "Shape::aera(&p)"), "trait 'Shape' has no function named 'aera'", "area",
         {"place": "18:19"}),
        (SHAPED + "int size<T: Shape>(const T *x) {\n    return x.aera();\n}\n\n" + BODY % (ONE_X % "size(&p)"),
         "'T' has no method 'aera': no bound of type parameter 'T' declares it (spec 8.7)", "area", {}),
        (SHAPE % ("Shape", "aera") + BODY % ";", "'aera' is not a function of trait 'Shape' (spec 3.3)",
         "area", {}),
        ("import std::list;\n\n" + BODY % "list::Lsit<int> xs = {};\n    xs.free();",
         "module 'std::list' has no declaration named 'Lsit'", "List", {}),
        ("import std::list { Lsit };\n\n" + BODY % "list::List<int> xs = {};\n    xs.free();",
         "module 'std::list' has no declaration named 'Lsit'", "List", {"leaves": ["never used"]}),
        ("struct Hook {\n    int (*call)(int x);\n}\n\nint run(Hook *hook) {\n    return hook.clal(1);\n}\n\n" + BODY % ";",
         NO_MEMBER % ("Hook", "clal"), "call", {"create": [CREATE_METHOD % "clal"]}),
        # In each place, what can stand there.
        (PLACES + BODY % "return places::poit();", NO_PLACE % "poit", "point", {}),
        (PLACES + BODY % "return places::handlr(1);", NO_PLACE % "handlr", "handler", {}),
        (PLACES + BODY % "return places::lines;", NO_PLACE % "lines", "line", {}),
        (PLACES + BODY % "return places::Pont::make();", NO_PLACE % "Pont", "Point", {}),
        (IMPL_ON % "Pont", NO_PLACE % "Pont", "Point", {}),
        (IMPL_FOR % "Shpe", NO_PLACE % "Shpe", "Shape", {}),
        (BOUND % "Shpe", NO_PLACE % "Shpe", "Shape", {}),
        ("static int base = 1;\nstatic int limit = bsae + 1;\n\n" + BODY % "return limit;", NO % "bsae", "base", {}),
        ("struct Node {\n    int x;\n}\n\n" + BODY % "return (int)sizeof(Ndoe);", NO % "Ndoe", "Node", {}),
        # The type of a pointer declaration, of which nothing else is reported.
        *((NODES % line, NO_TYPE % "Ndoe", "Node", {}) for line in (
            "Ndoe *node = nodes;\n\n    return node->x;", "Ndoe *node;\n    node = nodes;\n\n    return node->x;",
            "Ndoe *node[2] = {};\n\n    return node[0]->x;", "const Ndoe *node = nodes;\n\n    return node->x;",
            "static Ndoe *node = nullptr;\n\n    return node->x;",
            "for (Ndoe *node = nodes; node != nullptr; node = nullptr) {\n    }",
            "Ndoe *(*node)(int) = nullptr;\n\n    return node(1)->x;")),
        (PLACES + BODY % "int pont = 1;\n    places::Pont *point = nullptr;\n\n    return point->x + pont;",
         NO_PLACE % "Pont", "Point", {}),
        (BODY % "int count = 1;\n    int size = 2;\n    cuont * size;", NO % "cuont", "count", {}),
        (CALLBACK + "int run(Callback handler) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("import late;\n\n" + BODY % "return late::handlr(1);", "module 'late' has no declaration named 'handlr'", "handler", {}),
        (APPLY + BODY % "auto handler = apply;\n\n    return hander(1);", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        (APPLY + "static auto handler = apply;\n\n" + BODY % "return hander(1);", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("typedef int Fn(int x);\n\nint run(Fn *handler) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("int run(int handler(int x)) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ('import c "stdlib.h";\n\n' + STRUCT + BODY % "P *node = (P *)malloc(sizeof(*ndoe));\n    free(node);", NO % "ndoe",
         "node", {}),
        ("int run(int (*handler)(int x)) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        # Beside a module that declares the written name.
        (BODY % "int state = 1;\n\n    return stat;", NO % "stat", "state",
         {"others": [FROM % ("stat", "std::posix::stat")]})]:
    spelled(text, message, name, **options)

SWAPS = "#define TWICE(x) ((x) + (x))\n"
with open("twice.h", "w") as out:
    out.write(SWAPS)
TWICE = 'import c "twice.h";\n\n'
spelled(TWICE + BODY % "int count = 1;\n\n    return TWICE(cuont);", NO % "cuont", "count")
spelled(TWICE + WIDE + BODY % (ONE_X % "TWICE(p.widht)"), NO_MEMBER % ("P", "widht"), "width")
spelled(BODY % "int rowa = 1;\n    int rowb = 2;\n\n    return rowa + rowb + rowc;", NO % "rowc", "rowa", "rowb")

# No suggestion: no name is near or right in its place, or more than three are.
for text, message, options in [
        (BODY % "int i = 1;\n    i = j;", NO % "j", {}),
        (BODY % "int row1 = 1;\n\n    return row1 + row2;", NO % "row2", {}),
        ("enum { abcx, abcy, abcz, abcw };\n\n" + BODY % "return abc;", NO % "abc", {}),
        (XS % "return (int)xs.lenght;", NO_MEMBER % ("List<int>", "lenght"), {}),
        (BODY % "{\n        int inner = 1;\n        (void)inner;\n    }\n\n    return inenr;", NO % "inenr", {}),
        ("struct Shape {\n    int x;\n}\n\n" + BODY % "return Shap;", NO % "Shap", {}),
        ("import statics;\n\n" + BODY % "return statics::hiden();", "module 'statics' has no declaration named 'hiden'", {}),
        ("import statics;\n\n" + BODY % "return sttaics::hidden();", "unknown module 'sttaics'", {}),
        (BODY % "int count = cuont;\n\n    return count;", NO % "cuont", {}),
        # A name internal to its library, a value that cannot be called, and the program's own main.
        (XS % "return (int)xs.cap;", NO_MEMBER % ("List<int>", "cap"), {}),
        ("import std::string { String };\n\n" + BODY % "String s = {};\n    defer s.free();\n    (void)s.bytes();",
         NO_MEMBER % ("String", "bytes"), {}),
        ("import statics;\n\n" + BODY % "return statics::inner();", "module 'statics' has no declaration named 'inner'", {}),
        (BODY % "int line = 1;\n\n    return line + lines(3);", NO % "lines", {}),
        ("static int line = 1;\n\n" + BODY % "return line + lines(3);", NO % "lines", {}),
        (TWICE + BODY % "int line = 1;\n\n    return line + TWICE(lines(3));", NO % "lines", {}),
        (TWICE + BODY % "return TWIC;", NO % "TWIC", {}),
        (WIDE + BODY % (ONE_X % "p.widht()"), NO_MEMBER % ("P", "widht"), {"create": [CREATE_METHOD % "widht"]}),
        (BODY % "return min(1, 2);", NO % "min", {"create": [CREATE % "min"]}),
        # A parameter that already has an argument, by position or by name.
        (SCALE + BODY % "return f(1, .facotr = 3);", "'f' has no parameter 'facotr' (spec 7.16)", {}),
        (SCALE + BODY % "return f(.facotr = 3, .factor = 1);", "'f' has no parameter 'facotr' (spec 7.16)", {}),
        # A variable in its own initializer, and a name that a local hides.
        ("static int limit = limt + 1;\n\n" + BODY % "return limit;", NO % "limt", {}),
        ("static int count = 1;\n\n" + BODY % "int count = cuont + 1;\n\n    return count;", NO % "cuont", {}),
        ("static int total() {\n    return 1;\n}\n\n" + BODY % "int total = totl();\n\n    return total;", NO % "totl",
         {"create": [CREATE % "totl"]}),
        # A type inside the operand of `sizeof`, which only a value can be a part of.
        ("struct node {\n    int y;\n}\n\n" + BODY % "return (int)sizeof(*nod);", NO % "nod", {}),
        # `m::name` in a place where the near name cannot stand.
        (PLACES + BODY % "return places::lines(3);", NO_PLACE % "lines", {}),
        (PLACES + BODY % "return places::pointt::make();", NO_PLACE % "pointt", {}),
        (IMPL_ON % "pointt", NO_PLACE % "pointt", {}),
        (IMPL_FOR % "shapess", NO_PLACE % "shapess", {}),
        (BOUND % "shapess", NO_PLACE % "shapess", {}),
        ("import std::error;\n\n" + BODY % '(void)error::error("a");', "module 'std::error' has no declaration named 'error'", {}),
        ("import std::string;\n\n" + BODY % '(void)string::str("a");', "module 'std::string' has no declaration named 'str'", {}),
        ("import std::hash;\n\n" + BODY % "return (int)hash::hash(1);", "module 'std::hash' has no declaration named 'hash'",
         {}),
        ("import statics;\n\n" + BODY % "statics::shwn x = 1;", "module 'statics' has no declaration named 'shwn'", {}),
        (BODY % '(void)prinft("a");', NO % "prinft", {})]:
    spelled(text, message, **options)

assert "did you mean" not in check("import std::string;\n\n" + BODY % '(void)String::from("a");', "--index")[1]
stderr = check("import shape { P };\nimport hub;\n\n" + BODY % (ONE_X % "p.area()"), "--index")[1]
assert "'area'" in stderr and "did you mean" not in stderr, stderr

# A C name that is not visible, which an imported module declares as a variable: nothing to call.
with open("clock.cove", "w") as out:
    out.write("int abs = 3;\n")
stderr = check("import clock;\nimport std::io;\n\n" + BODY % "return abs(-1) + clock::abs;", "--index")[1]
assert "'abs' is not visible here" in stderr and "is declared in module 'clock'" not in stderr, stderr

# A C name that is not visible, which an imported module declares a function of its own for.
UNSEEN = IO_IMPORT + BODY % '%s;'
row(UNSEEN % 'printf("hi\\n")', "'printf' is not visible here; module 'std::libc::io' exposes it",
    "Add 'printf' to the import of 'std::io'", "Write 'io::printf'", "Import 'std::libc::io'", leaves=[UNUSED_IMPORT])
assert "main.cove:4:5: note: 'printf' is declared in module 'std::io': write 'io::printf', or list it, as in 'import " \
    "std::io { printf };' (spec 2.5)" in check(UNSEEN % 'printf("hi\\n")')[1].splitlines()
row(UNSEEN % 'fprintf(nullptr, "hi\\n")', "'fprintf' is not visible here", "Import 'std::libc::io'",
    leaves=[UNUSED_IMPORT])
assert "note:" not in check(UNSEEN % 'fprintf(nullptr, "hi\\n")')[1]
for name in (*SPELLING, "twice.h"):
    os.remove(name)


def notes(text, *options, **env):
    """The notes about names of a check of `text` with `options`, without their places."""
    stderr = check(text, *options, **env)[1]

    return [line.split(": note: ")[1] for line in stderr.splitlines() if re.search(r": note: '\w+' (is|may be) decl", line)]


def names(*options, **env):
    """The lines of `cove check --names main.cove`, as lists of fields."""
    run = subprocess.run([COVE, "check", "--names", "main.cove", *options, "main.cove"], capture_output=True, text=True,
                         env={**os.environ, **env})
    assert run.returncode == 0 and not run.stderr, run.stderr

    return [line.split("\t") for line in run.stdout.splitlines()]


def write(path, text):
    """Write `text` as the file `path`."""
    with open(path, "w") as out:
        out.write(text)


# A module that cannot be read costs only itself, and is named where its text may declare the name.
OPEN, TOTL, CUONT, AREA_OF = "open_file();", "totl();", "cuont();", "surface();"
IN_IO = "'open_file' is declared in module 'std::io', which this file does not import (spec 2.5)"
IN_UNLISTED = "'twice' is declared in module 'unlisted', which this file does not import (spec 2.5)"
BROKEN = "int totl() {\n    return 1;\n}\n\nint surface(\n"
MAY = "'%s' may be declared in module 'shapes', which Cove cannot read: "
WHY = "shapes.cove:6:1: expected a type"


def told(text, *expected):
    """The notes of `text` start as `expected`, from a list read now and from the kept one."""
    for _ in range(2):
        found = notes(text)
        assert len(found) == len(expected) and all(map(str.startswith, found, expected)), (found, expected)


write("shapes.cove", BROKEN + "int open_file();\n")
told(BODY % OPEN, IN_IO)
told(BODY % "twice(1);", IN_UNLISTED)
write("shapes.cove", "// totl\nint f() {\n    int totl = 1;\n\n    return totl;\n}\n\nint area {\n}\n")
told(BODY % TOTL)
write("shapes.cove", BROKEN)
told(BODY % (TOTL + "\n    " + AREA_OF), MAY % "totl" + WHY, MAY % "surface" + WHY)
unread = [line for line in names() if line[0] == "unread" and line[1] == "shapes"]
assert len(unread) == 1 and unread[0][2:4] == ["shapes.cove", "surface totl"] and unread[0][4].startswith(WHY), unread
write("shapes2.cove", BROKEN)
found, = notes(BODY % TOTL)
assert found.endswith("; 1 more such module, see 'cove check --names'"), found
os.remove("shapes2.cove")

# The module is repaired.
write("shapes.cove", "int totl() {\n    return 1;\n}\n")
row(BODY % "(void)totl();", NO % "totl", FROM % ("totl", "shapes"))
write("shapes.cove", "import ;\n")
told(BODY % (TOTL + "\n    " + CUONT), MAY % "totl")
os.remove("shapes.cove")

# A package that is missing, whatever this machine has.
UTF16, NOPKG = "to_utf16_length();", {"PKG_CONFIG": "false"}
assert not notes(BODY % TOTL, **NOPKG)
found, = notes(BODY % UTF16, **NOPKG)
assert found.startswith("'to_utf16_length' may be declared in module 'std::text::simdutf', which Cove cannot read: "
                        "cannot get the flags of package 'simdutf' "), found
assert ";" not in found, found
raw, = [line for line in names(**NOPKG) if line[0] == "unread" and line[1] == "std::text::simdutf::raw"]
assert raw[3] == "" and raw[4].startswith("cannot get the flags of package 'simdutf' "), raw

# An installed package, a small one of this test's own, whose header a module passes on whole.
os.mkdir("pkg")
write("pkg/simdutf_c.h", "int simdutf_of_this_test(void);\n")
write("pkg/simdutf.pc", f"Name: simdutf\nDescription: a test's\nVersion: 99\nCflags: -I{os.path.abspath('pkg')}\n")
RAW = "std::text::simdutf::raw"
if shutil.which("pkg-config"):
    found, = notes(BODY % "simdutf_of_this_test();", PKG_CONFIG_PATH="pkg", PKG_CONFIG="pkg-config")
    assert f"is declared in module '{RAW}', which" in found, found

# What `cove check --names FILE` says of how FILE writes a name of a module: with an import added, its list extended,
# by the module's name, or not at all for a module whose names it has already.
write("main.cove", "import std::io { File };\nimport std::fs;\nimport std::list { * };\n\n" + BODY % ";")
printed = names()
declares = {line[1]: line[2] for line in printed if line[0] == "module"}
reaches = {declares[line[1]]: line[2:] for line in printed if line[0] == "reach"}
assert reaches["std::io"] == ["", "21", ", *"] and reaches["std::fs"] == ["fs::", "0", ""], reaches
assert reaches["std::os"] == ["", "41", "import std::os { * };\\n"], reaches["std::os"]
assert "std::list" in declares.values() and "std::list" not in reaches and "main" not in reaches
run = subprocess.run([COVE, "check", "--names", "absent.cove", "main.cove"], capture_output=True, text=True)
assert run.returncode == 1 and not run.stdout and "'absent.cove'" in run.stderr, run

# A module file added, changed, changed in the editor alone and removed, and a kept list that is read as it is.
TRIPLE = "(void)triple(1);"
KEPT = os.path.join(os.environ["XDG_CACHE_HOME"], "cove", "c-headers")


def kept():
    """The kept lists' names and modification times."""
    return {each.name: each.stat().st_mtime_ns for each in os.scandir(KEPT) if each.name.endswith(".names")}


told(BODY % TRIPLE)
write("added.cove", "int triple(int x) {\n    return 3 * x;\n}\n")
row(BODY % TRIPLE, NO % "triple", FROM % ("triple", "added"))
before = kept()
assert before and notes(BODY % TRIPLE) and kept() == before
write("added.cove", "int quadruple(int x) {\n    return 4 * x;\n}\n")
told(BODY % TRIPLE)
edited = "int triple(int x) {\n    return 3 * x;\n}\n"
run = subprocess.run([COVE, "check", "--unsaved", "main.cove"], capture_output=True, text=True,
                     input=f"{len(edited)} {os.path.abspath('added.cove')}\n{edited}")
assert "'triple' is declared in module 'added'" in run.stderr, run.stderr
told(BODY % TRIPLE)
os.remove("added.cove")
told(BODY % "(void)quadruple(1);")

# C headers found elsewhere than when the list was kept: an inner header, by each way to name a directory.
os.makedirs("first")
os.makedirs("second")
write("second/outer.h", '#include <_inner.h>\n')
write("second/_inner.h", "int inner_two(void);\n")
write("wrapped.cove", 'import c "outer.h";\n\nexport c "outer.h";\n')
INNER = [f"'inner_{n}' is declared in module 'wrapped', which this file does not import (spec 2.5)" for n in ("one", "two")]
for flags, env in ((["-Ifirst", "-Isecond"], {}), (["-I", "first", "-I", "second"], {}), ([], {"CPATH": "first:second"})):
    options = [part for flag in flags for part in ("--cflag", flag)]
    assert notes(BODY % "inner_two();", *options, **env) == [INNER[1]], flags
    write("first/_inner.h", "int inner_one(void);\n")
    assert notes(BODY % "inner_one();", *options, **env) == [INNER[0]], flags
    os.remove("first/_inner.h")
    assert notes(BODY % "inner_two();", *options, **env) == [INNER[1]], flags

# A header made later for a test whose name the header's text does not tell.
write("outer.h", '#define OPTIONAL "_optional.h"\n#if __has_include(OPTIONAL)\n#include OPTIONAL\n#endif\n')
for _ in range(2):  # a file written right before a reading counts as changed, so the next check reads again
    assert "is declared" not in "".join(notes(BODY % "optional_one();"))
before = kept()
assert "is declared" not in "".join(notes(BODY % "optional_one();")) and kept() == before
write("unrelated.tmp", BODY % "optional_one();")  # as an editor saves: no header is made
os.replace("unrelated.tmp", "main.cove")
notes(BODY % "optional_one();")
assert kept() == before
write("_optional.h", "int optional_one(void);\n")
assert "'optional_one' is declared in module 'wrapped'" in notes(BODY % "optional_one();")[0]
os.remove("outer.h")
os.remove("_optional.h")

# A header that is missing, broken and repaired.
write("wrapped.cove", 'import c "late.h";\n\nexport c "late.h";\n')
assert "is declared" not in "".join(notes(BODY % "late_one();"))
write("late.h", "int late_one(\n")
assert "is declared" not in "".join(notes(BODY % "late_one();"))
write("late.h", "int late_one(void);\n")
assert "'late_one' is declared in module 'wrapped'" in notes(BODY % "late_one();")[0]

# Type arguments after a function of a declared type say nothing of a module.
GENERIC = "struct S {\n    int v;\n}\n\nimpl S {\n    static T make<T>(T v) {\n        return v;\n    }\n}\n\n"
stderr = check(GENERIC + BODY % "(void)(S::make<int>)(2);")[1]
assert "expected an expression, found 'int'" in stderr and "unknown module" not in stderr, stderr

# A C name with `__`, which no import can list, and a macro that names a type.
write("late.h", "int my__val(void);\n#define U8 unsigned char\n")
row(BODY % "(void)my__val();", NO % "my__val")
assert "'my__val' is declared in module 'wrapped'" in notes(BODY % "(void)my__val();")[0]
row(BODY % "U8 u = 1;", NO_TYPE % "U8", FROM % ("U8", "wrapped"), leaves=["never used"])
assert ["export", "wrapped.cove", "U8", "type"] in [line[:4] for line in names()]
os.remove("wrapped.cove")

# In a project, every module under the source root is listed, in directories too, and a test file only for test files.
# Beside a single file, a module in a directory is not.
os.makedirs("whole/source/deep")
write("whole/cove.project", '[project]\nname = "whole"\n')
write("whole/source/deep/hidden.cove", "int hidden_one() {\n    return 1;\n}\n")
write("whole/source/help_test.cove", "int help_one() {\n    return 1;\n}\n")
write("whole/source/main.cove", BODY % "return hidden_one() + help_one();")
write("whole/source/use_test.cove", "import std::test;\n\n[[test]] void uses() {\n    test::check(help_one() == 1);\n}\n")
run = subprocess.run([COVE, "check"], cwd="whole", capture_output=True, text=True)
assert "'hidden_one' is declared in module 'deep::hidden'" in run.stderr and "help_test" not in run.stderr, run.stderr
run = subprocess.run([COVE, "check", "--tests"], cwd="whole", capture_output=True, text=True)
assert "'help_one' is declared in module 'help_test'" in run.stderr, run.stderr
run = subprocess.run([COVE, "check", "--names", "source/deep/hidden.cove"], cwd="whole", capture_output=True, text=True)
assert run.returncode == 1 and run.stderr.rstrip().endswith("no module of this run is in it"), run.stderr
run = subprocess.run([COVE, "check", "main.cove"], cwd="whole/source", capture_output=True, text=True)
assert "is not declared" in run.stderr and "hidden'" not in run.stderr, run.stderr

# The code the actions write: the cases a switch lacks, the impl a bound needs, and a function or method that is called.
COLOR_FILE = """enum Color { RED, BLUE }

struct Box<T> {
    T item;
}

struct Q {
    int n;
}

trait Show {
    int show(Color c) const;
}

trait Into<T> {
    T into(const Box<T> *b) const;
}

int need<T: Show>(const T *t) {
    return t.show(RED);
}

int need_into<T: Into<long>>(const T *t) {
    Box<long> b = {};

    return (int)t.into(&b);
}
"""
write("color.cove", COLOR_FILE)


def formatted(text):
    """`text` as cove fmt lays it out."""
    write("main.cove", text)

    return subprocess.run([COVE, "fmt", "--print", "main.cove", "main.cove"], capture_output=True, text=True, check=True).stdout


def written(text, message, title, *codes, leaves=()):
    """As row, for a lone fix `title` that writes `codes`, laid out as cove fmt does."""
    fixed = row(text, message, title, leaves=leaves)[title]
    assert all(code in fixed for code in codes), (codes, fixed)
    assert formatted(fixed) == fixed, fixed

    return fixed


# An impl for a struct of this file, with what it imports.
ENUM = "enum Color { RED, BLUE }\n\n"
IMPORT_COLOR = "import color;\n\n"
SHOW_P = "impl color::Show for P {\n    int show(color::Color c) const {\n        __builtin_trap();\n    }\n}\n\n"
NEEDS = "/** Its use. */\nint f(P *p) {\n    return %s;\n}\n\n" + BODY % ";"
BOUND_ERROR = "does not satisfy the bound '%s'"
IMPLEMENT = "Implement '%s' for '%s'"
SHOWN = written(IMPORT_COLOR + STRUCT + NEEDS % "color::need(p)", BOUND_ERROR % "Show", IMPLEMENT % ("Show", "P"),
                "}\n\n" + SHOW_P + "/** Its use. */\nint f(")
written(IMPORT_COLOR + STRUCT + NEEDS % "color::need_into(p)", BOUND_ERROR % "Into<long>",
        IMPLEMENT % ("Into", "P"),
        "impl color::Into<long> for P {\n    long into(const color::Box<long> *b) const {\n")
MAP = "import std::map;\n\n" + STRUCT + BODY % "map::Map<P, int> m = {};\n    m.free();"
written(MAP, BOUND_ERROR % "Hash", IMPLEMENT % ("Hash", "P"), "import std::hash;\n", "impl hash::Hash for P {\n",
        leaves=[BOUND_ERROR % "Eq"])
written(MAP, BOUND_ERROR % "Eq", IMPLEMENT % ("Eq", "P"), "import std::ops;\n", "impl ops::Eq for P {\n",
        leaves=[BOUND_ERROR % "Hash"])
written('import color;\nimport c "time.h";\n\n' + BODY % "struct tm when = {};\n    (void)color::need(&when);",
        BOUND_ERROR % "Show", IMPLEMENT % ("Show", "struct tm"), "impl color::Show for struct tm {\n")
written("trait Area {\n    int area() const;\n    static int sides(int n);\n}\n\n" + STRUCT + NEEDS % "Area::area(p)",
        "'struct P' does not implement trait 'Area'", IMPLEMENT % ("Area", "P"),
        "impl Area for P {\n    int area() const" + TRAP + "\n    static int sides(int n)" + TRAP + "}\n\n/** Its use. */")
written("trait Marker {\n}\n\nint mark<T: Marker>(const T *t) {\n    return t != nullptr;\n}\n\n" + STRUCT + NEEDS % "mark(p)",
        BOUND_ERROR % "Marker", IMPLEMENT % ("Marker", "P"), "impl Marker for P {}\n")
for text in ("color::Box<color::Q> b = {};\n    (void)color::need(&b);", "int n = 1;\n    (void)color::need(&n);"):
    row(IMPORT_COLOR + BODY % text, BOUND_ERROR % "Show")
FIELD = STRUCT.replace("x", "show") + "%s" + BODY % ";"
row("import std::map { Map };\n\nstruct M {\n    Map<P, int> m;\n}\n\n" + STRUCT.replace("x", "hash") + BODY % ";",
    BOUND_ERROR % "Hash", leaves=[BOUND_ERROR % "Eq"])
row(IMPORT_COLOR + FIELD % "int f(P *p) {\n    return color::need(p);\n}\n\n", BOUND_ERROR % "Show")  # a method and a field share no name
row("import std::map { Map };\n\n" + STRUCT.replace("x", "hash") + "int f(Map<P, int> *m) {\n    return m != nullptr;\n}\n\n" + BODY % ";",
    BOUND_ERROR % "Hash", leaves=[BOUND_ERROR % "Eq"])
row(IMPORT_COLOR + "int f<T>(const T *t) {\n    return color::need(t);\n}\n\n" + BODY % ";", "'Show'")
row(IMPORT_COLOR + ENUM + "int f(Color *c) {\n    return color::need(c);\n}\n\n" + BODY % ";", BOUND_ERROR % "Show")

# A function that is called and declared nowhere, above the comment on the one around the call.
CALLER = STRUCT + "void g(double d) {\n    (void)d;\n}\n\n/** Its use. */\n" \
    "int f(P *p, const P *q, int *a, int n, void (*done)(int)) {\n    %s\n\n    return n;\n}\n\n" + BODY % ";"
CREATED = "}\n\nstatic %s {\n    __builtin_trap();\n}\n\n/** Its use. */\nint f("
for call, name, function in [
        ('int sum = area(p, q, 1, "x", a);\n    n = sum;', "area",
         "int area(P *p, const P *q, int value, const char *value2, int *a)"),
        ("helper(*p, 1.5f, p.x);", "helper", "void helper(P value, float value2, int x)"),
        ("five();", "five", "void five()"),
        ("g(ratio(n));", "ratio", "double ratio(int n)"),
        ("if (test(n)) {\n        n = 1;\n    }", "test", "bool test(int n)"),
        ("while (!done_with(n)) {\n        n++;\n    }", "done_with", "bool done_with(int n)"),
        ("for (; more(n); n++) {\n    }", "more", "bool more(int n)"),
        ("helper(&q.x);", "helper", "void helper(const int *value)"),
        ("n = count_of(p);", "count_of", "int count_of(P *p)"),
        ("P z = P_of(n);\n    n = z.x;", "P_of", "P P_of(int n)"),
        ("P *z = find(&n, a);\n    n = z.x;", "find", "P *find(int *value, int *a)"),
        ("helper(done);", "helper", "void helper(void (*done)(int))"),
        ("int i, P z = both(n);\n    n = i + z.x;", "both", "(int, P) both(int n)"),
        ("for (int i = first(n); i < n; i++) {\n    }", "first", "int first(int n)")]:
    written(CALLER % call, NO % name, CREATE % name, CREATED % function, leaves=["destructuring"])
written("enum Kind { ROUND, FLAT }\n\n/** Its name. */\nstatic inline const char *kind_name(Kind k) {\n"
        "    return look_up(k, ROUND);\n}\n\n" + BODY % "(void)kind_name(FLAT);", NO % "look_up", CREATE % "look_up",
        "}\n\nstatic const char *look_up(Kind k, Kind value) {\n", "\n\n/** Its name. */")
TEXTS = "import std::error { Error };\nimport std::list { List };\nimport std::string { Str };\n" \
    "import std::types { size_t };\n\nstruct S {\n    List<Str> xs;\n}\n\nint f(S *s, Str text) {\n    %s\n\n    return 0;\n}\n\n" + \
    BODY % ";"
written(TEXTS % "size_t n = total(s.xs.len(), text);\n    (void)n;", NO % "total", CREATE % "total",
        "static size_t total(unsigned long len, Str text) {\n", leaves=["never used"])
written(TEXTS % 'int n, Error e = read_all("x");\n    (void)n;\n    (void)e;', NO % "read_all", CREATE % "read_all",
        "static (int, Error) read_all(const char *value) {\n", leaves=["never used", "destructuring"])

written("struct node {\n    int value;\n    node *next;\n}\n\nint count(node *node) {\n    return walk(node, node.next);\n}\n\n" + BODY % ";",
        NO % "walk", CREATE % "walk", "static int walk(node *node2, node *next) {\n")

# One that code of another module gets a copy of cannot be static (spec 7.5, 8.4).
written("T same<T>(T x, int n) {\n    helper(n);\n\n    return x;\n}\n\n" + BODY % "return same(1, 2);", NO % "helper",
        CREATE % "helper", "void helper(int n) {\n")
assert "static" not in row("T same<T>(T x) {\n    helper();\n\n    return x;\n}\n\n" + BODY % "return same(1);",
                           NO % "helper", CREATE % "helper")[CREATE % "helper"]

# A method, at the end of the first impl of the struct in this file, or in one of its own.
METHOD = "    %s {\n        __builtin_trap();\n    }\n}\n\n"
NO_METHOD = "struct P' has no member named '%s'"
for call, name, method in [("p.grow(2);", "grow", "void grow(int value)"), ("n = q.size();", "size", "int size() const")]:
    written(CALLER % call, NO_METHOD % name, CREATE_METHOD % name,
            "}\n\nimpl P {\n" + METHOD % method + "/** Its use. */")
    HAS_IMPL = "impl P {\n    int one() const {\n        return self.x;\n    }\n"
    written((CALLER % call).replace("void g(", HAS_IMPL + "}\n\nvoid g(", 1), NO_METHOD % name, CREATE_METHOD % name,
            HAS_IMPL + "\n" + METHOD % method + "void g(")
written("trait Area {\n    int area() const;\n}\n\n" + STRUCT + "impl Area for P {\n    int area() const {\n"
        "        return self.helper(self.x);\n    }\n}\n\n" + BODY % ";", NO_METHOD % "helper", CREATE_METHOD % "helper",
        "}\n\nimpl P {\n" + METHOD % "int helper(int x) const" + "impl Area for P {")

# None, where the call does not tell the types, where it names what cannot be created, or where C would declare it.
for call, message in [
        ("auto k = what(1);\n    (void)k;", NO % "what"), ("n = last(n) + 1;", NO % "last"), ("(void)drop(1);", NO % "drop"),
        ("helper(nullptr);", NO % "helper"), ("helper(__func__);", NO % "helper"), ("helper(.a = 1);", NO % "helper"),
        ("helper<int>(n);", NO % "helper"), ("int (*fp)(int) = cb;\n    (void)fp;", NO % "cb"),
        ("int m[2][3] = {};\n    helper(m);", NO % "helper"), ('n = strlen("a");', NO % "strlen"),
        ("a__b(1);", NO % "a__b"), ("p->grow(1);", "'->'"), ("p?.grow(1);", NO_METHOD % "grow"),
        ("n, p.x = both(n);", NO % "both"), ("static bool seen = saw(1);\n    (void)seen;", NO % "saw"),
        ("constexpr int size = room(1);\n    (void)size;", NO % "room")]:
    titles = [title for line, each in check(CALLER % call, "--index")[0] if message in line for title, _ in each]
    assert not [title for title in titles if title.startswith("Create")], (call, titles)

# `Self` and a type the function declares, written as the type they are; a function pointer over one gets no fix.
OTHER = "struct A {\n    int a;\n}\n\n" + STRUCT + "impl A {\n    void f(P *p, %s) const {\n        %s\n        (void)self;\n    }\n}\n\n" + \
    BODY % ";"
written(OTHER % ("const Self *other", "p.take(other);"), NO_METHOD % "take", CREATE_METHOD % "take", "void take(const A *other) {\n")
written(OTHER % ("Self other", "same(self, other);"), NO % "same", CREATE % "same", "static void same(const A *value, A other) {\n")
row(OTHER % ("void (*back)(const Self *a)", "p.x = 1;\n        helper(back);"), NO % "helper")
written("import std::list { List };\n\n" + STRUCT + BODY % "typedef P R;\n    List<R> rs = {};\n    defer rs.free();\n    helper(&rs, rs);",
        NO % "helper", CREATE % "helper", "static void helper(List<P> *value, List<P> rs) {\n")

# A method is const where its object is a part of a const one.
PARTS = STRUCT + "struct Line {\n    P from;\n    P ends[2];\n}\n\nimpl Line {\n    int m(P *p) const {\n        return %s;\n    }\n}\n\n" + \
    BODY % ";"
for call, quals in [("self.from.dist()", " const"), ("self.ends[1].dist()", " const"), ("p.dist()", "")]:
    written(PARTS % call, NO_METHOD % "dist", CREATE_METHOD % "dist", "int dist()" + quals + " {\n")

# What `constexpr` and `const auto` make const, which the variable's type leaves out.
CONSTANTS = STRUCT + "constexpr int PRIMES[] = { 2, 3 };\nconstexpr P ORIGIN = { 1 };\n\nint f(P p) {\n    const auto q = p;\n" \
    "    %s\n\n    return q.x + PRIMES[0] + ORIGIN.x;\n}\n\n" + BODY % ";"
written(CONSTANTS % "helper(PRIMES, &ORIGIN, &q);", NO % "helper", CREATE % "helper",
        "static void helper(const int *value, const P *value2, const P *value3) {\n")
for call in ("ORIGIN.size();", "q.size();"):
    written(CONSTANTS % call, NO_METHOD % "size", CREATE_METHOD % "size", "    void size() const {\n")

# A member that a macro replaces, which can name no parameter (spec 2.4).
written('import c "sys/stat.h";\n\nint f(const struct stat *st) {\n    show(st.st_mtime, st.st_mode);\n\n    return 0;\n}\n\n' + BODY % ";",
        NO % "show", CREATE % "show", "static void show(long value, unsigned int st_mode) {\n")
row("static int limit = compute(1);\n\n" + BODY % "return limit;", NO % "compute")
row("void same<T>(T x) {\n    helper(x);\n}\n\n" + BODY % "same(1);", NO % "helper")
row(IMPORT_COLOR + BODY % "color::Q q = {};\n    q.grow(1);", "has no member named 'grow'")
row(IMPORT_COLOR + BODY % "color::Box<color::Q> b = {};\n    b.grow(1);", "has no member named 'grow'")
row(TIME + BODY % "struct tm when = {};\n    when.grow(1);", "has no member named 'grow'")

# The arguments of a call that names no function: their names are in the index and their own errors reported, except
# those about a name, which the call would bind.
ARGUMENT = STRUCT + "int f(P *p, int n) {\n    helper(%s);\n\n    return n;\n}\n\n" + BODY % ";"
for argument, errors in [("n", []), ("nomod::a", []), ("P", []), ("zz", []), ("p.nope", [NO_METHOD % "nope"])]:
    lines, stderr = check(ARGUMENT % argument, "--index")
    assert len(lines) == len(errors) + 1 and all(any(each in line for line, _ in lines) for each in
                                                 [NO % "helper", *errors]), stderr
write("main.cove", ARGUMENT % "n")
run = subprocess.run([COVE, "check", "--index", "main.cove"], capture_output=True, text=True)
assert "use\tmain.cove\t6\t12\t1\tparameter\tmain.cove\t5\t17\tint\tread\t" in run.stdout.splitlines(), run.stdout

# The cases a switch over an enum lacks, by the `rewrite` lines.
CASES, DOC = "Add the missing cases", "Add a doc comment"
write("kinds.h", "enum kind { KIND_A, KIND_B };\n")


def unescaped(field):
    """A field of a line, as it was before `\\`, line breaks and tabs were written with a `\\`."""
    return re.sub(r"\\[\\nt]", lambda m: UNESCAPED[m[0]], field)


def rewrites(text, wanted=CASES, name=None):
    """The edits of each `rewrite` line of `text` titled `wanted` and offered at `name`, if given."""
    write("main.cove", text)
    run = subprocess.run([COVE, "check", "--index", "main.cove"], capture_output=True, text=True, check=True)
    assert not run.stderr, run.stderr
    found = []

    for line in run.stdout.splitlines():
        if line.startswith("rewrite\tmain.cove\t"):
            _, start, end, change = line.split("\t")[1:]
            title, *edit = map(unescaped, unescaped(change).split("\t"))
            place = text.encode()[int(start):int(end)].decode()
            assert title in (CASES, DOC), line
            assert title == DOC or place.startswith("switch ("), line

            if title == wanted and name in (None, place):
                found.append([(int(a), int(b), new) for a, b, new in zip(*[iter(edit)] * 3)])

    return found


KIND = "enum Kind {\n    ROUND,\n    FLAT = 4,\n    OLD = 4,\n    LAST,\n}\n\n"
SWITCH = "int f(%s) {\n    %s\n\n    return 0;\n}\n\nint main() {\n    return 0;\n}\n"
OF_RED = "switch (c) {\n    case RED:\n        break;\n    }"
CASE = "    case %s:\n        break;\n"
BLUE = CASE % "BLUE"
for before, parameters, switch, after in [
        ("/* é */\n" + ENUM, "Color c", OF_RED, OF_RED[:-5] + BLUE + "    }"),
        ("import color;\n\n", "color::Color c", OF_RED.replace("RED", "color::RED"),
         OF_RED.replace("RED", "color::RED")[:-5] + CASE % "color::BLUE" + "    }"),
        ("import color { Color };\n\n", "Color c", "switch (c) {\n    }",
         "switch (c) {\n" + CASE % "color::RED" + CASE % "color::BLUE" + "    }"),
        (KIND, "Kind k", "switch (k) {\n    }",
         "switch (k) {\n" + CASE % "ROUND" + CASE % "FLAT" + CASE % "LAST" + "    }"),
        (ENUM, "Color c, int n", "switch (c) { case RED: n++; }", "switch (c) { case RED: n++;\n" + BLUE + "    }"),
        ("", "", "enum Side { LEFT, RIGHT };\n    enum Side c = LEFT;\n    switch (c) {\n    case LEFT:\n        break;\n    }",
         CASE % "LEFT" + CASE % "RIGHT" + "    }"),
        (ENUM, "Color c, int n", "switch (c) {\n    case RED:\n        switch (n) {\n        case 1:\n            break;\n        }\n    }",
         "            break;\n        }\n" + BLUE + "    }")]:
    text = before + SWITCH % (parameters, switch)
    edits, = rewrites(text)
    fixed = apply(text, edits)
    assert after in fixed and not rewrites(fixed), fixed
    assert "{ case" in text or formatted(fixed) == fixed, fixed

# No case is missing, or Cove cannot tell which, or an added one would name a local or jump past a `defer`.
for before, parameters, switch in [
        (ENUM, "Color c", OF_RED[:-5] + BLUE + "    }"),
        (KIND, "Kind k", "switch (k) {\n" + CASE % "ROUND" + CASE % "OLD" + CASE % "LAST" + "    }"),
        (ENUM, "Color c", "switch (c) {\n    case RED:\n    default:\n        break;\n    }"),
        (ENUM, "int c", "switch (c) {\n    case 0:\n        break;\n    }"),
        ('import c "kinds.h";\n\n', "enum kind c", "switch (c) {\n    case KIND_A:\n        break;\n    }"),
        (ENUM, "Color c", "switch (c) {\n    case (Color)1:\n        break;\n    }"),
        (ENUM, "Color c, int BLUE", OF_RED),
        (ENUM, "Color c", OF_RED[:-5] + "#ifdef OTHER\n" + BLUE + "#endif\n    }"),
        (ENUM + "void g() {\n}\n\n", "Color c", "switch (c) {\n    case RED:\n        g();\n        defer g();\n    }")]:
    assert not rewrites(before + SWITCH % (parameters, switch)), switch


def layout(parameters=(), returns=(), indent=""):
    """The doc comment of a declaration, without its texts (docs/conventions.md, A function's doc comment)."""
    lines = ["/**", " *"]

    for label, items in (("Parameters:", parameters), ("Returns:", returns)):
        lines += [" *", " * " + label, *(f" * - `{item}`:" for item in items)] if items else []

    return "".join(indent + line + "\n" for line in [*lines, " */"])


# The doc comment a declaration lacks: `before`, then the comment at the start of the line `declared` begins, for its
# name `wanted`; it leaves no diagnostic, no second offer and nothing for cove fmt to change.
PAIR = "struct Pair<A, B> {\n    A a;\n    B b;\n}\n\n"
IMPORT_STR = "import std::string { Str };\n\n"
SPLIT = "[[nodiscard]] static inline const unsigned\n    long *wanted(const long /* c */ *p, int xs[3], int (*fn)(int q)) {\n" \
    "    return *p + xs[0] + fn(1) > 0 ? nullptr : nullptr;\n}\n"
MAIN = "\nint main() {\n    return 0;\n}\n"
RETURNS = " {\n    __builtin_trap();\n}\n"
for before, declared, comment in [
        ("", "int wanted(int a)" + RETURNS, layout(["a"], ["int"])),
        ("", "static const int wanted()" + RETURNS, layout(returns=["const int"])),
        ("", "int const *const wanted()" + RETURNS, layout(returns=["int const *const"])),
        ("", "void wanted()" + RETURNS, layout()),
        ("", "void wanted(void);\n", layout()),
        ("", SPLIT, layout(["p", "xs", "fn"], ["const unsigned long *"])),
        (IMPORT_STR, "(int, const Str *) wanted(const Str *s)" + RETURNS, layout(["s"], ["int", "const Str *"])),
        (PAIR, "(Pair<int, Pair<int, long>>, bool, int *) wanted()" + RETURNS,
         layout(returns=["Pair<int, Pair<int, long>>", "bool", "int *"])),
        (PAIR, "Pair<int, long> wanted()" + RETURNS, layout(returns=["Pair<int, long>"])),
        ("", "int wanted(const char *format, ...args)" + RETURNS, layout(["format", "...args"], ["int"])),
        ("", "int wanted(const char *format, ...);\n", layout(["format", "..."], ["int"])),
        ("", "T *wanted<T>(T *each, int n = 1)" + RETURNS, layout(["each", "n"], ["T *"])),
        ("struct Box<T> {\n    T v;\n}\n\nimpl<T> Box<T> {\n", "    const T *wanted(size_t n) const {\n        return n > 0 ? &self.v : nullptr;\n    }\n}\n",
         layout(["n"], ["const T *"], "    ")),
        ("trait Tr {\n", "    int wanted(int a) const;\n}\n", layout(["a"], ["int"], "    ")),
        ("", "trait wanted {\n    int m(int a) const;\n}\n", layout()),
        ("", "struct wanted {\n    int a;\n}\n", layout()),
        ("", "union wanted {\n    int a;\n    float b;\n}\n", layout()),
        ("", "enum wanted {\n    ONE,\n}\n", layout()),
        ("", "typedef struct {\n    int a;\n} wanted;\n", layout()),
        ("", "int wanted[3] = {};\n", layout()),
        ("", "constexpr int wanted = 3;\n", layout()),
        ("/* é */\nint other;    // Its note.\n", "int wanted();\n", layout(returns=["int"])),
        ("/** Not directly above. */\n\n", "int wanted();\n", layout(returns=["int"]))]:
    text = ("import std::types;\n\n" if "size_t" in declared else "") + before + declared + MAIN
    (edits, ), fixed = rewrites(text, DOC, "wanted"), text.replace(declared, comment + declared)
    assert apply(text, edits) == fixed, apply(text, edits)
    assert not rewrites(fixed, DOC, "wanted") and formatted(fixed) == fixed, fixed

# None where the comment has no such layout, where one stands, or where it could not stand alone.
for text in ["int wanted(int);\n", "int wanted(int a, char *);\n", "int (*wanted(int a))(int b);\n", "int (*wanted(int a))[3];\n",
             "typedef int (*wanted)(int a);\n", "typedef int wanted(int a);\n", "int (*wanted[2])(int a);\n",
             "struct S {\n    int wanted;\n}\n", "enum E {\n    wanted,\n}\n", "int a; int wanted;\n", "struct wanted;\n",
             "/** Its use. */\nint wanted(int a);\n", "// Its use.\nint wanted(int a);\n", "int wanted(int a); // Its use.\n",
             "int wanted(int a) { // Its use.\n    return a;\n}\n",
             "trait Tr {\n    int wanted() const;\n}\n\nstruct S {\n    int a;\n}\n\nimpl Tr for S {\n    int wanted() const {\n"
             "        return self.a;\n    }\n}\n"]:
    offered = rewrites(text + MAIN, DOC, "wanted")
    assert len(offered) == text.startswith("trait"), text  # the trait's own function has no comment

os.makedirs("tested/source")
write("tested/cove.project", '[project]\nname = "tested"\n')
write("tested/source/a_test.cove", "import std::bench;\nimport std::test;\n\n[[test]] void adds() {\n    test::check(true);\n}\n\n"
      "[[bench]] void runs(bench::Bench *b) {\n    b.run(1);\n}\n\nstatic int helps() {\n    return 1;\n}\n")
run = subprocess.run([COVE, "check", "--tests", "--index"], capture_output=True, text=True, cwd="tested")
# Its helper alone has a line, and std, outside the source root, none.
offered = [line.split("\t")[1] for line in run.stdout.splitlines() if line.startswith("rewrite\t")]
assert offered == ["source/a_test.cove"], (offered, run.stderr)

# The layout is the one the API reference's generator checks, once it has its texts and a cost.
sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[2])
import gen_api  # noqa: E402

lines = [line[2:].strip() for line in layout(["s", "...args"], ["int", "const Str *"]).splitlines()[1:-1]]
filled = ["What it does.", *(line + " a value" if line.startswith("- ") else line for line in lines[1:]), "", "Cost:", "A load."]
assert not gen_api.layout_faults("\n".join(filled), ["s", "...args"], ["int", "const Str *"], False)

# A file that each action wrote to, which test_index.sh builds.
WHOLE = IMPORT_COLOR + STRUCT + "enum Way { UP, DOWN }\n\nint f(P *p, Way way) {\n    switch (way) {\n    case UP:\n" \
    "        break;\n    }\n\n    return color::need(p);\n}\n\nint main() {\n    P p = { 1 };\n    helper(&p);\n    p.grow(2);\n\n" \
    "    return f(&p, DOWN);\n}\n"
ERRORS = [(NO % "helper", CREATE % "helper"), (NO_METHOD % "grow", CREATE_METHOD % "grow"),
          (BOUND_ERROR % "Show", IMPLEMENT % ("Show", "P"))]
for count, (message, title) in enumerate(ERRORS):
    WHOLE = written(WHOLE, message, title, leaves=[later for later, _ in ERRORS[count + 1:]])
edits, = rewrites(WHOLE)
write("written.cove", apply(WHOLE, edits))
PY
(cd fixes && python3 fixes.py "$COVE" "$repo/tools/docs" && "$COVE" build filled.cove -o filled 2>filled.txt && [ ! -s filled.txt ] &&
    "$COVE" build written.cove -o written --cflag -Wall --cflag -Werror)
