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
# keyword, importable, word, worddoc, call, number and limits lines, which their own parts check.
index() {
    index_rows --index "$@" | sed '/^keyword|/d; /^importable|/d; /^word|/d; /^worddoc|/d; /^call|/d; /^number|/d; /^limits|/d'
}

# capped_cove ARGS...: cove ARGS under the tests' memory cap (capped) for at most 20 s, as COVE for index_rows.
cove=$COVE
capped_cove() {
    capped timeout 20 "$cove" "$@"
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
importstmt|source/main.cove|1|1|1|8|1|11|1|11|1|21|geo|geo|1|19|, *
importentry|source/main.cove|1|1|1|14|1|19|Point|1|11|1|21
importstmt|source/main.cove|2|1|0|0|0|0|0|0|2|18|||0|0|
list|source/main.cove|6|19|6|22|6|23|0|0
list|source/main.cove|6|27|6|32|6|36|0|0
item|source/main.cove|6|27|0|6|33|6|36|none|0|0
list|source/main.cove|6|51|6|55|6|58|1|0
item|source/main.cove|6|51|0|6|56|6|58|none|0|0
list|source/main.cove|4|5|4|9|4|10|0|0
module|source/main.cove|main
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
dot|source/main.cove|6|18|source/geo.cove|struct Point
dot|source/main.cove|6|34|source/geo.cove|struct Point
binding|source/main.cove|geo|source/geo.cove
import|source/main.cove|Point|struct|source/geo.cove|2|8|0
tag|source/main.cove|struct|Point|source/geo.cove|2|8
cprivate|source/main.cove|LIMIT|macro|source/calc.h|2|9
cprivate|source/main.cove|twice|function|source/calc.h|1|5
export|source/main.cove|main|function|source/main.cove|4|5|0
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/geo.cove
rewrite|source/main.cove|46|50|Add a doc comment\t42\t42\t/**\\n *\\n *\\n * Returns:\\n * - `int`:\\n */\\n
span|source/main.cove|4|5|4|1|4|11|9
takes|source/main.cove|4|5|0|
type|source/main.cove|5|11|source/geo.cove|2|8
span|source/main.cove|5|11|5|5|5|12|5
span|source/main.cove|6|9|6|5|6|14|6
qualifier|source/main.cove|6|40
qualifier|source/main.cove|6|45
list|source/geo.cove|8|9|8|13|8|14|0|0
list|source/geo.cove|12|9|12|12|12|13|0|0
list|source/geo.cove|18|9|18|13|18|14|0|0
module|source/geo.cove|geo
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
dot|source/geo.cove|13|20|source/geo.cove|const struct Point *
dot|source/geo.cove|13|29|source/geo.cove|const struct Point *
dot|source/geo.cove|19|20|source/geo.cove|const struct Point *
dot|source/geo.cove|19|29|source/geo.cove|const struct Point *
tag|source/geo.cove|struct|Point|source/geo.cove|2|8
export|source/geo.cove|Area|interface|source/geo.cove|7|7|0
export|source/geo.cove|Point|struct|source/geo.cove|2|8|0
doc|source/geo.cove|2|8|1|1|1|29|
impl|source/geo.cove|11|6||0|0|source/geo.cove|2|8
impl|source/geo.cove|17|15|source/geo.cove|7|7|source/geo.cove|2|8
implements|source/geo.cove|18|9|source/geo.cove|8|9
member|source/geo.cove|const struct Point *|area|method|source/geo.cove|18|9|int (const struct Point *)|1|1||1|
member|source/geo.cove|const struct Point *|sum|method|source/geo.cove|12|9|int (const struct Point *)|1|1||1|
member|source/geo.cove|const struct Point *|x|property|source/geo.cove|3|9|int|1|0||1|
member|source/geo.cove|const struct Point *|y|property|source/geo.cove|4|9|int|1|0||1|
member|source/geo.cove|struct Point|area|method|source/geo.cove|18|9|int (const struct Point *)|0|1||1|
member|source/geo.cove|struct Point|sum|method|source/geo.cove|12|9|int (const struct Point *)|0|1||1|
member|source/geo.cove|struct Point|x|property|source/geo.cove|3|9|int|0|0||1|
member|source/geo.cove|struct Point|y|property|source/geo.cove|4|9|int|0|0||1|
scope|source/geo.cove|source/geo.cove
rewrite|source/geo.cove|75|79|Add a doc comment\t69\t69\t/**\\n *\\n */\\n
rewrite|source/geo.cove|90|94|Add a doc comment\t82\t82\t    /**\\n     *\\n     *\\n     * Returns:\\n     * - `int`:\\n     */\\n
rewrite|source/geo.cove|128|131|Add a doc comment\t120\t120\t    /**\\n     *\\n     *\\n     * Returns:\\n     * - `int`:\\n     */\\n
span|source/geo.cove|2|8|2|1|2|13|5
span|source/geo.cove|3|9|3|5|3|10|3
span|source/geo.cove|4|9|4|5|4|10|4
span|source/geo.cove|7|7|7|1|7|11|9
span|source/geo.cove|8|9|8|5|8|21|8
takes|source/geo.cove|8|9|0|
type|source/geo.cove|8|13|source/geo.cove|7|7
span|source/geo.cove|11|6|11|1|11|11|15
span|source/geo.cove|12|9|12|5|12|20|14
takes|source/geo.cove|12|9|0|
type|source/geo.cove|12|12|source/geo.cove|2|8
span|source/geo.cove|17|15|17|1|17|20|21
span|source/geo.cove|18|9|18|5|18|21|20
takes|source/geo.cove|18|9|0|
type|source/geo.cove|18|13|source/geo.cove|2|8
header|source/calc.h
cdecl|source/calc.h|1|5
span|source/calc.h|1|5|1|0|1|0|1
takes|source/calc.h|1|5|1|
cdecl|source/calc.h|2|9
span|source/calc.h|2|9|2|0|2|0|2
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

# A type a header declares one way or another by a macro of a header that another module imports privately: the use
# goes to the declaration that the using file's own C reads, not to the one of the module that passes it on (spec 2.4).
printf '#define WIDE\n' >source/wide.h
printf '#ifdef WIDE\ntypedef long W;\n#else\ntypedef int W;\n#endif\n' >source/w.h
printf 'import c "wide.h";\n' >source/wide.cove
printf 'import c "w.h";\nexport c "w.h";\n' >source/word.cove
printf 'import wide;\nimport word;\n\nW width;\n' >source/widths.cove
index source/widths.cove | grep -qE '^use\|source/widths\.cove\|4\|1\|1\|type\|[^|]*w\.h\|2\|14\|'
rm source/wide.h source/w.h source/wide.cove source/word.cove source/widths.cove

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
    'return (int)(a + );' 'return a ? (1 + ) : 2;' 'return (a ? );' 'return v[(a + )];'
    'int w[2] = { 1, (a + ) };' 'return ((struct Pair){ .x = }).x;'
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
out=$(index_rows --index forms/forms.cove 2>/dev/null) || true
[ "$(grep -c '^partial|' <<<"$out")" -eq $((${#forms[@]} + 1)) ]
[[ $out == *"use|forms/forms.cove|22|21|5|function|forms/forms.cove|3|5|"* ]]
# The bodies start after column 30 of lines 4 to 21; `word` and `number` lines are the text's keywords.
[ -z "$(awk -F'|' '$1 != "word" && $1 != "number" && $3 >= 4 && $3 <= 21 && $4 > 30' <<<"$out")" ]
grep -qxF 'number|forms/forms.cove|14|32|int|' <<<"$out"

# An argument unfinished, as while a call is typed: an operand missing before `)`, `,`, `]` or `;`, or a `)` before `;`.
# Each body gives its errors, in order, and parses on; one whose list goes on into the next line, one with its operand
# missing outside a call, one that lacks a bracket inside the list, and one in a macro's own arguments give a partial
# line, as does a `?:` without its `:`.
mkdir typing
# typing BODY PARTIAL ERROR...: the errors of `int typed(int a, int *v) { BODY }`, and whether a partial line names it.
typing() {
    local body=$1 partial=$2 errors
    shift 2
    printf '#define ID(x) (x)\n#define STR(x) #x\n#define offsetof(t, m) __builtin_offsetof(t, m)\n' >typing/id.h
    printf 'import c "id.h";\nint two(int a, int b = 2) { return a + b; }\nT pick<T>(T a, T b) { return a; }\n' >typing/t.cove
    printf 'int typed(int a, int *v) { %s }\nint main() { return two(1); }\nint none() { return 0; }\n' "$body" >>typing/t.cove
    printf 'struct P { int x; };\ntrait Tr { int m() const; }\nimpl Tr for P { int m() const { return self->x; } }\n' >>typing/t.cove
    printf 'int exact_byte([[exact]] unsigned char b) { return b; }\n' >>typing/t.cove
    errors=$(COVE=capped_cove index_rows --index typing/t.cove 2>&1 >typing/out | sed -n 's/^[^:]*:[0-9]*:[0-9]*: error: //p')
    [ "$errors" = "$(printf '%s\n' "$@")" ] || { printf 'typing %s:\n%s\n' "$body" "$errors" >&2; return 1; }
    [ "$(grep -c '^partial' typing/out)" -eq "$partial" ]
    grep -q '^use.*t.cove.[56].21.3.function' typing/out
}
none="expected an expression, found"
typing 'return two(1 + );' 0 "$none ')'"
typing 'return two(, 2);' 0 "$none ','"
typing 'return two(1, .b = );' 0 "$none ')'"
typing 'return two(1, v[]);' 0 "$none ']'"
typing 'return two((a + ));' 0 "$none ')'"
typing 'return pick<int>((a + ), 1);' 0 "$none ')'"
typing 'return two(two(1 + ), );' 0 "$none ')'" "expected an argument after ',', found ')'"
typing 'return two(1, );' 0 "expected an argument after ',', found ')'"
typing 'return ID(two(1, ));' 0 "expected an argument after ',', found ')'"
typing 'return ID(two(1 + ));' 0 "$none ')'"
typing 'two(; return 1;' 0 "$none ';'"
typing 'two(1, ; return 1;' 0 "$none ';'"
typing 'two(1; return 1;' 0 "expected ')' to close the argument list, found ';'"
typing 'two(two(1; return 1;' 0 "expected ')' to close the argument list, found ';'"
# What is missing is the only error of a statement: its counts and types may be wrong for that alone, a macro's
# arguments are the preprocessor's, and the C compiler or a pass after the parser finds nothing else to say.
close="expected ')' to close the argument list, found ';'"
typing 'two(1, 2, 3; return 1;' 0 "$close"
typing 'return two(1, two(1, 2, 3;' 0 "$close"
typing 'none(; return 1;' 0 "$none ';'"
typing 'return offsetof(struct P, x;' 0 "$close"
typing 'return STR(whatever;' 0 "$close"
typing 'Tr::m(; return 1;' 0 "$none ';'"
typing 'return Tr::m(1 + );' 0 "$none ')'"
typing 'return exact_byte(&);' 0 "$none ')'"
typing 'int g[two(1 + )]; return 1;' 0 "$none ')'"
typing 'return two(v[;' 1 "$none ';'"
# Another statement's errors, and those after the missing operand, are reported.
typing 'two(1 + , nosuch); return other;' 0 "$none ','" "'nosuch' is not declared (spec 2.4)" "'other' is not declared (spec 2.4)"
typing $'two(\nint x = 1; return x;' 1 "expected ')' to close the argument list, found 'x'"
typing 'return (1 + );' 1 "$none ')'"
typing 'return ID(1 + );' 1 "$none ')'"
typing 'return two(a ? 1);' 1 "expected ':' in conditional expression, found ')'"

# cove query counts the errors it shows.
typing 'return two(two(nosuch, 1, 2;' 0 "$close"
[[ $("$COVE" query def typed typing/t.cove 2>&1) == *"found 1 error, shown"* ]]

# A reading of a macro's argument that the parser tries and drops, `-` as an operand, leaves its statement finished.
cat >typing/t.h <<'C'
struct pt { int x; int y; };
#define OPERATE(op, a, b) { .x = (a) op (b), .y = 0 }
C
cat >typing/t.cove <<'COVE'
import c "t.h";

static int sum(int k, struct pt p) { return k + p.x; }

int main() {
    int local = 9;
    sum(1, (struct pt)OPERATE(-, local, 3));

    return sum(nosuch, (struct pt)OPERATE(-, local, 3));
}
COVE
fails "'nosuch' is not declared" "$COVE" check typing/t.cove
sed -i 's/nosuch/1/' typing/t.cove
fails "t.cove:7:" "$COVE" check -Werror typing/t.cove
rm -r typing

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

# --entry: a file that is only on stdin is checked in the program's place, in a project with the project's modules and
# flags, also a library's, which has no source/main.cove, and in a file's directory; the lines are of its own names and
# blocks alone. A syntax error at file scope, unfinished arguments among them, prints no index, so that the editor
# tries an example's other form.
mkdir -p entry/library/source entry/files
cp source/geo.cove source/calc.h entry/library/source
cp source/geo.cove entry/files
printf '[project]\nname = "library"\n\n[build]\ncflags = ["-DFROM_PROJECT=3"]\n' >entry/library/cove.project
printf 'int main() {\n    return 0;\n}\n' >entry/files/main.cove

# entry FILE TEXT ARGS...: the index, as index prints it, of TEXT as FILE, with --entry FILE and ARGS.
entry() {
    printf '%s %s\n%s' "${#2}" "$1" "$2" | index --entry "$1" --unsaved "${@:3}"
}

# entry_lines FILE TEXT ARGS...: entry succeeds and prints TEXT's `Point` and `p.x` with their targets in the geo.cove
# beside FILE, and no line of another file or of the whole program.
entry_lines() {
    local lines target
    target=$(dirname "$1")/geo.cove
    lines=$(set -o pipefail; entry "$@")
    grep -qxF "use|$1|4|5|5|struct|${target#./}|2|8|||" <<<"$lines"
    grep -qxF "use|$1|5|14|1|property|${target#./}|3|9|int|read|" <<<"$lines"
    [ "$(grep -E '^(use|decl|top|block)\|' <<<"$lines" | cut -d'|' -f2 | sort -u)" = "$1" ]
    lacks -E '^(scope|header|unused|skip|member|impl)\|' <<<"$lines"
}

example=$'import geo { Point };\n\nint f() {\n    Point p = {};\n    return p.x;\n}\n'
entry_lines source/x.cove "$example"
[ ! -e source/x.cove ]
lacks -P '^(keyword|worddoc|importable)\t' <(printf '%s source/x.cove\n%s' "${#example}" "$example" |
    "$COVE" check --index --entry source/x.cove --unsaved)
(cd entry/library && entry_lines source/x.cove "$example")
(cd entry/library && entry source/x.cove $'int three = FROM_PROJECT;\n' | grep -qxF 'use|source/x.cove|1|13|12|macro||0|0|int|read|')
(cd entry/files && entry_lines x.cove "$example" main.cove)

for broken in 'assert(1 == 1);' 'geo::f(1' 'f(1, 2' 'return 1;' 'int x = f(1, ;'; do
    fails "error:" "$COVE" check --index --entry source/x.cove --unsaved < <(printf '%s source/x.cove\n%s\n' $((${#broken} + 1)) "$broken")
    [ -z "$(entry source/x.cove "$broken"$'\n' 2>/dev/null)" ]
done

fails "'--entry' needs '--index'" "$COVE" check --entry source/x.cove
[ "$status" -eq 2 ]
fails "'--entry' replaces the program that '--tests' checks" "$COVE" check --index --tests --entry source/x.cove
[ "$status" -eq 2 ]
rm -r entry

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
(cd loose && XDG_CACHE_HOME="$PWD/../cache" index_rows --index one.cove >../one.idx)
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

# type_at FILE LINE COL: the type of the dot line at LINE:COL of source/FILE, `<file>|<name>`; members FILE LINE COL: the
# member lines of that type, each without it.
type_at() {
    grep -F "dot|source/$1|$2|$3|" <<<"$out" | cut -d'|' -f5-
}
members() {
    awk -v start="member|$(type_at "$@")|" 'index($0, start) == 1 { print substr($0, length(start) + 1) }' <<<"$out"
}

[ "$(members main.cove 6 14)" = 'base|composed|source/shapes.cove|12|18|struct Base|1|0||1|
r|property|source/shapes.cove|13|9|int|1|0||1|
hidden|method|source/hidden.cove|4|9|int (const struct Base *)|2|1||1|base
id|property|source/shapes.cove|2|9|int|2|0||1|base
ident|method|source/shapes.cove|6|9|int (const struct Base *)|2|1||1|base
passed|method|source/passed.cove|4|9|int (const struct Base *)|2|1||1|base' ]
[ "$(members main.cove 6 23)" = 'first|property|source/shapes.cove|17|7|int|0|0||1|
left|method|source/shapes.cove|22|8|int * (struct Pair<int> *)|0|1||1|
second|property|source/shapes.cove|18|7|int|0|0||1|' ]
[ "$(members main.cove 6 36)" = 'head|method|source/shapes.cove|28|10|char (char *const *)|0|1||1|' ]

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

# What a declaration takes: a function's parameters, `self` left out and variable arguments counted as one, whatever its
# default or a macro writes, and a generic function's, type's, trait's and impl's type parameters.
mkdir takes
printf '#define NOARGS (void)\nint none NOARGS;\nint print(const char *format, ...);\n' >takes/t.h
cat >takes/main.cove <<'COVE'
import c "t.h";

struct Pair<K, V> {
    K k;
    V v;
}

impl<K, V> Pair<K, V> {
    int with<U>(U other, int n = 1 << 3) const {
        (void)other;
        return n;
    }
}

trait Key<L> {
    static int of(L from);
}

int sum(int count, ...args) {
    return count;
}

int main(/* none */) {
    return none() + print("") + sum(0);
}
COVE
prints 'takes|main.cove|3|8|0|K,V
takes|main.cove|8|12|0|K,V
takes|main.cove|9|9|2|U
takes|main.cove|15|7|0|L
takes|main.cove|16|16|1|
takes|main.cove|19|5|2|
takes|main.cove|23|5|0|
takes|t.h|2|5|0|
takes|t.h|3|5|2|' bash -c '"$COVE" check --index takes/main.cove | python3 "$0" | tr "\t" "|" | grep "^takes" | sed "s:takes/::" | sort -t"|" -k2,2 -k3,3n' \
    "$repo/tools/docs/cove_index.py"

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

for line in "unused|source/main.cove|2|20|2|23|'two' is listed but never used|Remove 'two' from the import|2|18|2|23|2|18|2|23" \
    "unused|source/main.cove|6|1|6|24|'math' is imported but never used|Remove unused import 'math'|6|1|7|1|6|1|7|1" \
    "unused|source/main.cove|7|15|7|16|no name that '*' brings from 'text' is used|Remove '{ * }'|7|12|7|18|7|12|7|18"; do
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
grep -qxF 'paused|1' <<<"$out"
[[ $(grep -c '^unused' <<<"$out") == 0 ]]
[[ $(<unused/warnings.txt) != *warn_unused_imports* ]]

# The deletion of a whole import takes its comments: the `//` lines directly above it and the one after its `;`.
mkdir -p unused3/source
printf '[project]\nname = "unused3"\n' >unused3/cove.project
printf 'int one(void) { return 1; }\n' | tee unused3/source/a.cove >unused3/source/b.cove
printf 'import a;\n// for b\n// more\nimport b; /* e */\n\nint main() { return a::one(); }\n' >unused3/source/main.cove
out=$(cd unused3 && index)
grep -qxF "unused|source/main.cove|4|1|4|10|'b' is imported but never used|Remove unused import 'b'|2|1|5|1|2|1|5|1" <<<"$out"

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
    # The place and the message of each; the edits are the table's of tests/project/test_vscode.sh.
    grep '^unused' <<<"$out" | cut -d'|' -f3-7 || true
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
[[ $(unused_lines) == "1|1|1|16|'intshow' is imported but never used" ]]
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
[[ $(unused_lines) == "2|21|2|25|'Size' is listed but never used"$'\n'"3|1|3|13|'more' is imported but never used" ]]
cat >unused3/source/main.cove <<'COVE'
import more;
import std::libc::io;

int main() {
    puts(__func__);

    return 0;
}
COVE
[[ $(unused_lines) == "1|1|1|13|'more' is imported but never used" ]]
printf 'import geo { Point as P, Size as S };\n\nint main() {\n    P p = { 1 };\n\n    return p.x - 1;\n}\n' \
    >unused3/source/main.cove
[[ $(unused_lines) == "1|26|1|35|'Size' is listed but never used" ]]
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
[[ $(unused_lines --tests) == "1|1|1|18|'test' is imported but never used" ]]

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
words=$(cd words && index_rows --index)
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
[[ $(cd names && index_rows --index names.cove | awk -F'|' '$1 == "word" { print $6 }' | tr '\n' ' ') == 'int void int int return ' ]]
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
rejected=$(cd names && index_rows --index rejected.cove 2>/dev/null || true)
attributes=$(awk -F'|' '$1 == "word" && $6 ~ /^\[\[/ { print $3 ":" $4 " " $6 }' <<<"$rejected" | tr '\n' ' ')
[[ $attributes == '6:7 [[gnu::cleanup]] 6:12 [[gnu::cleanup]] ' ]]
[[ $(awk -F'|' '$1 == "worddoc" && $2 == "[[gnu::cleanup]]"' <<<"$rejected" | cut -d'|' -f3-) == "$shared" ]]
grep -q 'Cove rejects .*`gnu::cleanup`' <<<"$shared"
# A prefix with no name after its `::`, the parser's error, has no word line, and the keyword after the list keeps its.
printf 'int main() {\n    [[gnu::]] int z = 3;\n\n    return z;\n}\n' >names/prefix.cove
prefix=$(cd names && index_rows --index prefix.cove 2>/dev/null || true)
[[ $(awk -F'|' '$1 == "word" { print $3 ":" $4 " " $6 }' <<<"$prefix" | tr '\n' ' ') == '1:1 int 2:15 int 4:5 return ' ]]
# A list closed by one `]` skips nothing after it; a token its grammar does not allow ends it, and a name that no `(`,
# `,` or `]` follows is no attribute's.
printf 'int one() {\n    [[maybe_unused] int a = 1;\n\n    return a;\n}\n\nint two() {\n    [[::maybe_unused]] int b = 2;\n\n    return b;\n}\n\nint three() {\n    [[gnu:: int c = 3;\n\n    return c;\n}\n' >names/forms.cove
forms=$(cd names && index_rows --index forms.cove 2>/dev/null || true)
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
builtins=$(cd builtins && index_rows --index)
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
        'span|source/box.h|5|20|5|0|5|0|5' \
        'type|source/box.h|5|20|source/box.h|1|8'; do
        grep -qxF "$line" <<<"$out" || { echo "$run: missing $line" >&2; false; }
    done

    grep -q '^use|source/main.cove|37|5|2|namespace|.*std/libc/io.cove|1|1|||$' <<<"$out"
    grep -qxF "member|$(type_at main.cove 37 25)|w|property|source/box.h|2|9|int|0|0|struct box|1|" \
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
    'span|source/main.cove|11|1|10|1|11|13|13' \
    'span|source/shapes.cove|60|6|60|1|60|10|60' \
    'span|source/shapes.cove|60|13|60|13|60|14|60' \
    'span|source/shapes.cove|60|16|60|16|60|21|60' \
    'span|source/shapes.cove|7|9|7|1|7|15|11' \
    'span|source/shapes.cove|42|1|42|1|42|13|46' \
    'span|source/shapes.cove|32|19|32|5|32|23|32' \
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
grep -qxF 'span|source/shapes.cove|13|7|13|1|13|11|15' <<<"$out"
# An object-like macro's use has the type of its own, which its declaration cannot give.
grep -qxP 'type\|source/main.cove\|35\|12\|/.+/bits/types/struct_tm\.h\|7\|8' <<<"$out"
[ "$(type_at main.cove 27 10)" != "$(type_at main.cove 27 16)" ]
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
    'importstmt|source/main.cove|1|1|1|8|1|17|1|17|1|41|geometrie|geometrie|1|39|, *'
    'importentry|source/main.cove|1|1|1|20|1|32|Flaeche|1|20|1|34'
    'importentry|source/main.cove|1|1|1|34|1|39|Punkt|1|32|1|39'
    'importstmt|source/main.cove|2|1|2|8|2|9|2|9|2|9|a|a|2|9| { * }'
    'importstmt|source/main.cove|2|11|2|18|2|19|2|19|2|19|b|b|2|19| { * }'
    'importstmt|source/main.cove|3|1|0|0|0|0|0|0|3|18|||0|0|'
    'exported|source/main.cove|17|35|area'
    'doc|source/main.cove|8|5|6|1|7|10|'
    'doc|source/main.cove|9|5|9|16|9|27|'
    'doc|source/main.cove|10|5|10|8|10|15|'
    'doc|source/calc.h|2|5|2|19|2|31|twice'
    'doc|source/calc.h|5|8|4|1|4|15|struct node'
    'doc|source/calc.h|6|9|6|13|6|22|struct node.id'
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
    'importstmt|source/main.cove|4|17|0|0|0|0|0|0|4|34|||0|0|'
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

# The declarations of every module have `list` and `item` lines, std's too, and a named variadic parameter its name's
# place, a plain `...` none; the calls only in the source root, std's functions' too, so no line of std has an effect.
mkdir -p stdlists/source
printf '[project]\nname = "stdlists"\n' >stdlists/cove.project
cat >stdlists/source/main.cove <<'COVE'
import std::io;

int last(int n, ...) {
    return n;
}

int main() {
    io::printf("%d\n", last(1, 2));
    return 0;
}
COVE
out=$(cd stdlists && index)
io=$(sed -n 's/^module|\(.*\)|std::io$/\1/p' <<<"$out")
found=$(grep -n '\]\] Error printf(' "$io")
at=${found%%:*}
text=${found#*:}
# column TEXT: the column of TEXT in the line that declares printf.
column() {
    local before=${text%%"$1"*}
    echo $((${#before} + 1))
}
printf="$io\|$at\|$(column 'printf(const')"
grep -qE "^list\|$printf\|" <<<"$out"
grep -qE "^item\|$printf\|0\|.*\|\|$at\|$(column 'format, ')$" <<<"$out"
grep -qE "^item\|$printf\|1\|.*\|\|$at\|$(column 'args)')$" <<<"$out"
[ -z "$(awk -F'|' '$1 == "item" && $2 !~ /^source\// && $10 != ""' <<<"$out")" ]
grep -qE '^item\|source/main.cove\|3\|5\|1\|3\|16\|3\|20\|\|0\|0$' <<<"$out"
grep -qxF 'item|source/main.cove|8|9|1|8|23|8|34|effect|0|0' <<<"$out"

# The effect of an argument whose call is not written as one: an operator of a trait, in a generic body too, and an
# atomic operation or `va_arg`, which libclang does not show as such, also in macros and those that they name, and a jump
# out of a macro's statement expression, not one inside it.
mkdir hidden
cat >hidden/hidden.h <<'C'
#include <stdarg.h>
#include <stdatomic.h>
static _Atomic int tickets;
#define TICKET atomic_fetch_add(&tickets, 1)
#define DRAWN TICKET
#define NEXT_INT(ap) va_arg(ap, int)
#define SEVEN 7
#define TWICE(n) ((n) * 2)
#define NEXT_SIZE(ap) ((int)sizeof(va_arg(ap, int)))
#define PASTED(op) __c11_atomic_##op(&tickets, 5)
static int shared;
#define SCOPED __scoped_atomic_load_n(&shared, __ATOMIC_SEQ_CST, __MEMORY_SCOPE_SYSTEM)
#define GIVE_UP ({ return; 1; })
#define OR_RETURN(n) ({ if (n) return; (n); })
#define OR_STOP(n) ({ if (n) goto stop; (n); })
#define SKIPS(n) ({ if (n) goto end; end: (n); })
#define LOOPS(n) ({ while (1) { if (n) break; } (n); })
#define JOIN(a, b) a##b
#define JOINED(a, b) JOIN(a, b)
#define PASTED_LABEL(n) ({ if (n) goto JOINED(end, 1); JOINED(end, 1): (n); })
#define COMPUTED(n) ({ void *to = &&stop; goto *to; (n); })
#define BREAKS(n) ({ if (n) break; (n); })
C
cat >hidden/main.cove <<'COVE'
import std::ops;
import c "hidden.h";
import c "stdarg.h";

struct Money {
    int cents;
}

impl ops::Add for Money {
    Self add(const Self *other) const {
        Self total = { self.cents + other.cents };

        return total;
    }
}

void show(Money m) { (void)m; }
void take(int n) { (void)n; }
void both<T: ops::Add>(T a, T b) { (void)a; (void)b; }
void twice<T: ops::Add>(T a, T b) { both(a + b, b); }

void rest(int n, ...) {
    va_list ap;
    va_start(ap, n);
    take(va_arg(ap, int));    // effect
    take(NEXT_INT(ap));       // effect
    take(NEXT_SIZE(ap));      // none
    va_end(ap);
    take(SCOPED);             // effect
    take(GIVE_UP);            // effect
    take(OR_RETURN(n));       // effect
    take(OR_STOP(n));         // effect
    take(SKIPS(n));           // none
    take(LOOPS(n));           // none
    take(PASTED_LABEL(n));    // none
    take(COMPUTED(n));        // effect

    while (n != 0) {
        take(BREAKS(n));      // macro
    }

stop:
    return;
}

int main() {
    Money a = { 1 };
    int n = 1;
    show(a + a);              // effect
    take(TICKET);             // effect
    take(DRAWN);              // effect
    take(PASTED(load));       // effect
    take(SEVEN);              // none
    take(TWICE(n));           // none
    take(n + 1);              // none
    twice(a, a);
    rest(1, 2);
    return 0;
}
COVE
out=$(cd hidden && index_rows --index main.cove)
prints "$(sed -n 's|.*(\(.*\));  *// \(.*\)|\2|p' hidden/main.cove)" awk -F'|' 'NR == FNR { noted[FNR] = / \/\/ (effect|none|macro)$/; next }
    $1 == "item" && $2 == "main.cove" && noted[$3] { found[$3] = $10 }
    END { for (line = 1; line <= length(noted); line++) if (line in found) print found[line] }' hidden/main.cove - <<<"$out"
grep -qxE 'item\|main.cove\|20\|37\|0\|.*\|effect\|0\|0' <<<"$out"

# The argument of a call through an object-like macro: `macro` where a function-like macro takes the call, also through
# another macro or beside a function of its name, as Cove does not follow it; else read by the function
# or the clang builtin called.
mkdir taken
cat >taken/taken.h <<'C'
int real(int n);
int both(int n);
#define REAL(a) ((a)++)
#define both(a) ((a) = 3)
#define TAKEN REAL
#define TWICE_TAKEN TAKEN
#define HIDES both
#define CALLS real
#define BUILTIN __builtin_abs
C
printf 'import c "taken.h";\n\nvoid f(int n) {\n    TAKEN(n);\n    TWICE_TAKEN(n);\n    HIDES(n);\n    CALLS(n);\n    BUILTIN(n);\n}\n' >taken/main.cove
prints $'macro\nmacro\nmacro\nread\nread' awk -F'|' '$1 == "use" && $6 == "parameter" { print $11 }' <(cd taken && index_rows --index main.cove 2>/dev/null)

# The `call` line of each call written in the source root that has a `list` line, at the same place: the parameter each
# argument gives, counted without `self`, `-` for none, one more after a `,` that no argument follows; and for a callee
# no Cove function declares its signature, from its type, with each parameter's place in it.
mkdir calls
cat >calls/calls.h <<'COVE'
int plain(int alpha, char *beta);
#define MAC(a, b) ((a) + (b))
#define ALIAS plain
int nothing(void);
static inline int hidden(int x) { return x; }
#define hidden(x) ((x) + 1)
#define ID(x) x
struct ops {
    int (*run)(int, float);
};
COVE
cat >calls/calls.cove <<'COVE'
import std::string { String };
import std::io;
import std::libc::string as cstr;
import c "calls.h";
trait Tr {
    int m(int a, int b);
    int none();
}
struct P {
    int x;
}
impl P {
    static P make(int a, int b = 2) { return (P){ .x = a + b }; }
    [[export("p_scale")]] int scale(int by, int plus) const { return self.x * by + plus; }
}
impl Tr for P {
    int m(int a, int b) { return a + b; }
    int none() { return 0; }
}
int f(int a, int b = 2) { return a + b; }
int g(int a) { return a; }
int wide(int a, ...args) { return a; }
int forward(int a, ...args) { return wide(a, ...args); }
T id<T>(T v, int n) { return v; }
int bound<T: Tr>(T t) { return t.m(1, 2); }
void calls(P p, char *buf, int (*fp)(int, int), int (*fps[2])(char), struct ops o) {
COVE
# Each statement, then after `=>` the fields of its calls' lines from the numbers on, `&` between two calls.
calls=(
    'f();=>0' 'f(1,);=>0,1' 'f(1, 2);=>0,1' 'f(.b = );=>1' 'f(1, .b = );=>0,1' 'f(1, .);=>0,-' 'f(.a = 1,);=>0,-'
    'f(1, 2, );=>0,1,-' 'f(g(1), );=>0,1&0' 'f(g());=>0&0' 'f(1 + );=>0' 'f(1;=>0' 'f(, 2);=>0,1' 'p.m(1, );=>0,1'
    'Tr::m(&p, );=>-,0' 'Tr::m(&p, .b = 1);=>-,1' 'Tr::none(&p);=>-' 'wide(1, 2, 3);=>0,1,1' 'wide(1,);=>0,1' 'P::make(1, .b = 3);=>0,1'
    'id(1, 2);=>0,1' 'id<int>(1, 2);=>0,1' '(f)(1);=>0' 'nothing(1);=>-|int nothing()|' 'buf[0];=>' 'MAC(1, 2);=>'
    'MAC(g(1), 2);=>0' '__builtin_abs(1);=>' 'p.nosuch(1);=>' 'nosuch(1);=>' 'Tr::m();=>'
    'memcpy(buf, buf, 4);=>0,1,2|void * memcpy(void *, const void *, unsigned long)|14-20,22-34,36-49'
    'fp(1, 2);=>0,1|int fp(int, int)|7-10,12-15' '(*fp)(1, 2);=>0,1|int fp(int, int)|7-10,12-15'
    'fps[1](2);=>0|int fps(char)|8-12' 'o.run(1, 2);=>0,1|int run(int, float)|8-11,13-18'
    'p_scale(&p, 3, 4);=>-,0,1' '(*p_scale)(&p, 3, 4);=>-,0,1' 'ID((hidden)(3));=>'
    'ALIAS(1, buf);=>0,1|int ALIAS(int, char *)|10-13,15-21' 'String s = {}; s.append("(");=>0'
)
line=$(wc -l <calls/calls.cove)
printf '    %s
' "${calls[@]%%=>*}" >>calls/calls.cove
printf '}
' >>calls/calls.cove
index_rows --index calls/calls.cove 2>/dev/null >calls/out || true

for call in "${calls[@]}"; do
    line=$((line + 1))
    got=$(awk -F'|' -v line="$line" '$1 == "call" && $3 == line' calls/out | cut -d'|' -f5- | sed 's/||$//' | paste -sd '&')
    [ "$got" = "${call#*=>}" ] || { echo "$call: got $got" >&2; false; }
done

# In a body no `list` line is a declaration's, so each is a call's.
in_body() {
    awk -F'|' -v kind="$1" '$1 == kind && $2 == "calls/calls.cove" && $3 > 26 { print $3, $4 }' calls/out
}
[ "$(in_body call)" = "$(in_body list)" ]
grep -q '^call|calls/calls.cove|23|38|0,1||$' calls/out  # `...e` gives all of `...`
grep -q '^call|calls/calls.cove|25|34|0,1||$' calls/out  # a bound's trait function
[ -z "$(awk -F'|' '$1 == "call" && $2 != "calls/calls.cove"' calls/out)" ]
rm -r calls

# Each type parameter has a `typeparam` line to its own declaration, and one to the declaration that describes it too: an
# impl's to the struct's at its position, a later one's or one of a family's impl to the parameter of the trait it is
# the type argument for, the impl's trait before the bounds, and none where it is only a part of one (`E *`); a trait
# impl's function's to the trait function's. The comment above a generic impl is the impl's, not its parameters'.
mkdir -p typeparams/source
printf '[project]\nname = "typeparams"\n' >typeparams/cove.project
cat >typeparams/source/main.cove <<'COVE'
import std::ops;

struct Pair<A, B> {
    A a;
    B b;
}

struct Ptr<K> {
    K k;
}

trait Scale<U> {
    U by(U factor);
    V scaled<V>(V factor);
}

trait Elem<E> {
    E elem();
}

trait Mark<M> {
    M mark();
}

/** Its own comment. */
impl<X, Y> Pair<X, Y> {
    X first() { return self.a; }
}

impl<Q, R> Scale<Q> for Pair<Q, R> {
    Q by(Q factor) { return factor; }
    W scaled<W>(W factor) { return factor; }
}

impl<K: Elem<E *> + Mark<F>, E, F> Ptr<K> {
    E *of() { return self.k.elem(); }
}

impl<T: ops::Float> Mark<T> for T<3> {
    T mark() { return self.x; }
}

impl<T: ops::Float> T<3> {
    T twice() { return self.x * 2; }
}

impl Mark<int> for Pair<int, int> {
    int mark() { return self.a; }
}

int main() {
    return 0;
}
COVE
out=$(cd typeparams && index | grep '^\(typeparam\|doc\)|source/')
diff - <(sed -n 's/source\/main.cove|//g; s/^typeparam|//p' <<<"$out" | awk -F'|' '$1 FS $2 != $5 FS $6' | sort -V) <<'LINES'
26|6|3|8|3|13
26|9|3|8|3|16
30|6|3|8|3|13
30|9|3|8|3|16
32|14|14|7|14|14
35|6|8|8|8|12
35|33|21|7|21|12
39|6|21|7|21|12
LINES
diff - <(sed -n 's/source\/main.cove|//g; s/^typeparam|//p' <<<"$out" | awk -F'|' '$1 FS $2 == $5 FS $6 { print $1 FS $2 FS $3 FS $4 }' |
    sort -V) <<'LINES'
3|13|3|8
3|16|3|8
8|12|8|8
12|13|12|7
14|14|14|7
17|12|17|7
21|12|21|7
26|6|26|12
26|9|26|12
30|6|30|25
30|9|30|25
32|14|32|7
35|6|35|36
35|30|35|36
35|33|35|36
39|6|39|1
43|6|43|1
LINES
[ "$(grep '^doc|' <<<"$out")" = 'doc|source/main.cove|26|12|25|1|25|24|' ]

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
grep -qxF 'doc|source/main.cove|1|1|4|1|6|4|' <<<"$out"
grep -qxF 'doc|source/tally.cove|2|8|1|1|1|30|' <<<"$out"
[[ $out != *'doc|source/notes.cove|1|1|'* && $out != *'doc|source/tally.cove|1|1|'* ]]

# A value line per Cove enumerator: its place, its enum's, and its value (spec 7.13), a C macro's as the headers give
# it, or as libclang tells it, or `-` and why Cove cannot tell it; an anonymous enum's enumerator has no enum place.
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

struct Two { int a; int b; }
enum Held { HELD = sizeof(struct Two) }
struct Hidden { typeof(BOUND) hidden; }
enum Lost { LOST = sizeof(struct Hidden) }
void in_block(int n) { enum { NOWHERE = &n == nullptr }; }
void slot<T>(T v) { struct Slot { char c; T item; }; enum { SLOT = sizeof(struct Slot) }; (void)v; }
static const int LIMIT = 5;
enum { KNOWN = __builtin_constant_p(LIMIT), PLAIN = __builtin_constant_p(5) };
static int row[4] = {};
enum { SPAN = &row[3] - &row[1], SAME = &row[1] == &row[1] };
COVE
out=$(cd values && index)
grep -qxF 'value|source/main.cove|4|5|source/main.cove|3|6|0|' <<<"$out"
grep -qxF 'value|source/main.cove|5|5|source/main.cove|3|6|2|' <<<"$out"
grep -qxF 'value|source/main.cove|6|5|source/main.cove|3|6|5|' <<<"$out"
grep -qxF 'value|source/main.cove|10|5|source/main.cove|9|6|4|' <<<"$out"
grep -qxF 'value|source/main.cove|11|5|source/main.cove|9|6|5|' <<<"$out"
grep -qxF 'value|source/main.cove|23|13|source/main.cove|23|6|8|' <<<"$out"
grep -qxF "value|source/main.cove|25|13|source/main.cove|25|6|-|Cove does not evaluate the value of 'LOST'" <<<"$out"
grep -qxF 'value|source/main.cove|26|31||0|0|0|' <<<"$out"
grep -qxF "value|source/main.cove|27|61||0|0|-|Cove does not evaluate the value of 'SLOT'" <<<"$out"
grep -qxF "value|source/main.cove|29|8||0|0|-|Cove does not evaluate the value of 'KNOWN'" <<<"$out"
grep -qxF 'value|source/main.cove|29|45||0|0|1|' <<<"$out"
grep -qxF 'value|source/main.cove|31|8||0|0|2|' <<<"$out"
grep -qxF 'value|source/main.cove|31|34||0|0|1|' <<<"$out"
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
grep -qxF 'doc|source/main.cove|18|6|18|26|18|40|' <<<"$out"
[[ $out != *'doc|source/main.cove|18|12|'* && $out != *'doc|source/main.cove|18|16|'* ]]
grep -qxF 'doc|source/main.cove|21|34|20|1|20|15|' <<<"$out"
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
    (cd imp && COVE_PATH=../path:extra_path COVE_HOME=../home index_rows --index "$@") |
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
# A file of std checked alone has std's directory as its source root, whose other files import by their std names only.
printf 'int g(void);\n' >home/std/line.cove
std_lines=$(cd home/std && COVE_HOME=.. index_rows --index line.cove | sed -n 's/^importable|//p')
[ "$std_lines" = "line.cove|line|0
$P/home/std/line.cove|std::line|0
$P/home/std/text.cove|std::text|0" ]
rm home/std/line.cove
# With flags libclang cannot parse, the C file the modules share fails to parse, as Cove passes -D_DEFAULT_SOURCE, so
# the check writes no index.
(cd imp && fails "cove: note: no index: libclang cannot parse C with the build's C flags" \
    "$COVE" check --index --cflag --target=nonsense)
# The test build: the entry module of the program is importable, and the source root's test files, loaded, are marked.
tests_lines=$(cd imp && index_rows --tests --index 2>/dev/null | sed -n 's/^importable|//p')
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

impl Box<P> {
    static int only(void) {
        return 5;
    }
}

int block_type(void) {
    typedef Box<P> B;

    return B::only() + Box<P>::only();
}
COVE
out=$(cd bounded && index)
for line in 'alias|source/main.cove|41|18|source/main.cove|17|19|IntBox|1' \
    'alias|source/main.cove|41|18|source/main.cove|18|9|IntBox|1' \
    'alias|source/main.cove|41|18|source/main.cove|31|29|IntBox::Named|1' \
    'alias|source/main.cove|42|16|source/main.cove|7|9|PBox|1' \
    'alias|source/main.cove|42|16|source/main.cove|12|16|PBox|1' \
    'alias|source/main.cove|42|16|source/main.cove|17|19|PBox|0' \
    'alias|source/main.cove|42|16|source/main.cove|18|9|PBox|0' \
    'alias|source/main.cove|42|16|source/main.cove|22|16|PBox|0' \
    'alias|source/main.cove|42|16|source/main.cove|31|29|PBox::Named|0' \
    'alias|source/main.cove|42|16|source/main.cove|32|9|PBox::Named|0' \
    'alias|source/main.cove|3|8|source/main.cove|7|9|struct main::Box<struct main::P>|1' \
    'alias|source/main.cove|3|8|source/main.cove|18|9|struct main::Box<struct main::P>|0' \
    'static|source/main.cove|56|34|ordered|source/main.cove|22|16|int (void)|1' \
    'static|source/main.cove|56|53|make|source/main.cove|12|16|int (void)|1'; do
    grep -qxF "$line" <<<"$out"
done
grep -qxF 'static|source/main.cove|56|53|ordered|source/main.cove|22|16|int (void)|0' <<<"$out"

# Before `::`, a block's typedef is a use of it, with the static functions of its type, and a type argument is a use of
# what it names, also where only an impl on that instance has the function.
for line in 'use|source/main.cove|82|12|1|type|source/main.cove|80|20|||' \
    'static|source/main.cove|82|12|only|source/main.cove|74|16|int (void)|1' \
    'use|source/main.cove|82|28|1|struct|source/main.cove|37|8|||'; do
    grep -qxF "$line" <<<"$out"
done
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
for line in 'member|source/shapes.cove|struct shapes::Box<struct shapes::P>|measure|method|source/shapes.cove|50|9|int (const struct Box<struct P> *)|0|1||0|' \
    'member|source/shapes.cove|struct shapes::Box<int>|measure|method|source/shapes.cove|36|9|int (const struct Box<int> *)|0|1||1|' \
    'member|source/shapes.cove|struct shapes::Box<int>|measure|method|source/shapes.cove|50|9|int (const struct Box<int> *)|0|1||1|' \
    'member|source/shapes.cove|struct Point|measure|method|source/shapes.cove|22|9|int (const struct Point *)|0|1||1|' \
    'member|source/shapes.cove|struct Point|measure|method|source/size.cove|9|9|int (const struct Point *)|0|1||1|' \
    'member|source/outer.cove|struct outer::Outer<struct shapes::P>|size|method|source/outer.cove|19|9|int (const struct Outer<struct P> *)|0|1||0|' \
    'member|source/outer.cove|struct outer::Outer<struct shapes::P>|size|method|source/outer.cove|8|9|int (const struct Inner *)|1|1||1|in' \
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
[ "$(grep '^shadowed|' <<<"$out" | LC_ALL=C sort)" = "$(printf 'shadowed|source/shapes.cove|%s|9\n' \
    'struct shapes::Box<int>|source/'{main,one,shapes,size}'.cove||source/shapes.cove|36' \
    'struct shapes::Box<struct shapes::P>|source/'{main,one,shapes,size}'.cove||source/shapes.cove|36' \
    'struct Point|source/'{main,size}'.cove||source/shapes.cove|26' | LC_ALL=C sort)" ]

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
for line in "member|$(type_at main.cove 66 27)|count|property|source/main.cove|9|9|int|1|0||1|bd" \
    "member|$(type_at main.cove 66 27)|count|property|source/main.cove|9|9|int|1|0||1|bi" \
    "member|$(type_at main.cove 66 48)|n|property|source/main.cove|44|9|int|2|0||1|a.c" \
    "member|$(type_at main.cove 66 48)|n|property|source/main.cove|44|9|int|2|0||1|b.c" \
    "member|$(type_at main.cove 86 13)|m|function|source/main.cove|78|16|int (void)|0|0||0|" \
    "member|$(type_at main.cove 86 13)|m|method|source/main.cove|70|9|int (const T *)|0|0||1|"; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done
[ "$(grep '^shadowed|' <<<"$out" | LC_ALL=C sort)" = "$(printf 'shadowed|%s|source/main.cove|%s|source/main.cove|13|9\n' \
    "$(type_at main.cove 66 13)" mid.bi "$(type_at main.cove 66 27)" bi | LC_ALL=C sort)" ]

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
    'alias|source/box.cove|3|8|source/box.cove|8|9|struct box::Box<struct a::P>|1' \
    'alias|source/box.cove|3|8|source/box.cove|8|9|struct box::Box<struct b::P>|0' \
    'alias|source/box.cove|3|8|source/box.cove|8|9|struct box::Box<struct b::Q>|0' \
    'alias|source/box.cove|3|8|source/box.cove|8|9|struct box::Box<struct box::Box<struct a::P>>|0' \
    'alias|source/box.cove|3|8|source/a.cove|27|9|struct box::Box<struct a::P>|1' \
    'alias|source/a.cove|14|8|source/a.cove|19|16|struct a::Wrap<int>|1' \
    'alias|source/b.cove|11|8|source/b.cove|16|16|struct b::Wrap<int>|1' \
    'spelling|struct Box<struct a::P>|struct box::Box<struct a::P>' \
    'spelling|struct Box<struct b::P>|struct box::Box<struct b::P>' \
    'spelling|struct Box<struct Q>|struct box::Box<struct b::Q>' \
    'spelling|struct a::Wrap<int>|struct a::Wrap<int>' \
    'spelling|struct b::Wrap<int>|struct b::Wrap<int>' \
    'spelling|struct Box<struct Box<struct a::P>>|struct box::Box<struct box::Box<struct a::P>>'; do
    grep -qxF "$line" <<<"$out" || { echo "missing $line" >&2; false; }
done
grep -qP '^member\|[^|]+\|[^|]+\|first\|method\|source/a\.cove\|27\|9\|int \(const struct Box<struct a::P> \*\)\|' <<<"$out"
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
    out=$(COVE=capped_cove index_rows --index deep/$name.cove 2>/dev/null) || true
    lacks -q '^spelling|' <<<"$out"
done
fails "cannot decide type parameter 'T' of the impl of 'W::Next::next' for 'struct W<struct S<struct End>>': an impl's \
parameter 'R', which trait 'Inc' decides, would nest more than 32 levels deep (spec 8.6)" \
    capped timeout 20 "$COVE" check --index deep/decided.cove
[ "$status" -eq 1 ]
out=$(COVE=capped_cove index_rows --index deep/decided.cove 2>/dev/null) || true
grep -q '^spelling|struct S<struct End>|' <<<"$out"
grep -q '^spelling|struct W<struct S<struct End>>|' <<<"$out"
lacks -q 'Pair<struct Pair' <<<"$out"
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" check --index deep/field.cove
[ "$status" -eq 1 ]
out=$(COVE=capped_cove index_rows --index deep/field.cove 2>/dev/null) || true
grep -q '^spelling|struct G<int>|' <<<"$out"
lacks -q '^spelling|struct G<struct Pair' <<<"$out"
lacks -q 'Pair<struct Pair' <<<"$out"
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" build deep/field.cove
[ "$status" -eq 1 ]
# An instance only a copy names is named where the generated C defines it, so cove query finds its impl's function;
# beside an error too, except for an instance that leads to one without end.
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
out=$(COVE=capped_cove index_rows --index deep/copied.cove)
grep -q '^spelling|struct Box<int>|' <<<"$out"
grep -q '^alias|deep/copied.cove|1|8|deep/copied.cove|6|7|struct copied::Box<int>|1$' <<<"$out"
answer=$(capped timeout 20 "$COVE" query def 'Box<int>::get' deep/copied.cove)
grep -q '^deep/copied.cove:6:7: method Box::get' <<<"$answer"
{ sed '/^int main/,$d' deep/copied.cove; sed '/^int main/,$d' deep/field.cove; } >deep/copied_field.cove
printf 'int main() {\n    G<int> *g = nullptr;\n    return f<int>(1);\n}\n' >>deep/copied_field.cove
fails "instantiating 'G' $endless" capped timeout 20 "$COVE" check --index deep/copied_field.cove
[ "$status" -eq 1 ]
out=$(COVE=capped_cove index_rows --index deep/copied_field.cove 2>/dev/null) || true
grep -q '^spelling|struct G<int>|' <<<"$out"
# The instances that do end are named beside such an error.
grep -q '^spelling|struct Box<int>|' <<<"$out"
# A subject such a check names nothing for is an error, and the note that the check found errors still follows.
status=0
answer=$(capped timeout 20 "$COVE" query def 'Box<long>::get' deep/copied_field.cove 2>/dev/null) || status=$?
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
grep -qxF 'argument|source/main.cove|40|21|other|const struct Box *|source/main.cove|26|28' <<<"$out"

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
[ "$out" == 'argument|source/main.cove|25|9|a|int|source/main.cove|12|22' ]
# A static function called with `.`, an error, is offered its own first parameter: it has no `self` to skip.
printf '\nimpl Box {\n    static Box made(int w, int h = 1) {\n        return (Box){ .w = w + h };\n    }\n}\n' \
    >>named/source/main.cove
printf '\nBox statically(Box *a) {\n    return a.made(.);\n}\n' >>named/source/main.cove
out=$(cd named && index 2>/dev/null)
[ "$(grep -c '^argument|source/main.cove|50|19|' <<<"$out")" = 1 ]
grep -qxF 'argument|source/main.cove|50|19|w|int|source/main.cove|44|25' <<<"$out"

# A header whose lines end in `\r\n` has the doc comments that it has with `\n`, whatever their form: above, of several
# lines, `//` lines and at the line's end, on a function, a member, an enumerator and a macro; and no other.
mkdir -p crlf/source
printf '[project]\nname = "crlf"\n' >crlf/cove.project
cat >crlf/source/win.h <<'C'
/* Above. */
int above(int);
/*
 * Several
 * lines.
 */
int several(int);
// Two
// lines.
int slashes(int);
int after(int); /* At the end. */
int after_too(int); // At the end.
struct item {
    int len; /* A member. */
};
enum colour {
    RED /* An enumerator. */
};
/* A macro. */
#define LIMIT 4
/* Too far. */

int apart(int); /* Not the last. */ int beside(int);
C
cat >crlf/source/main.cove <<'COVE'
import c "win.h";

int main() {
    struct item i = { .len = RED };
    return above(1) + several(1) + slashes(1) + after(1) + after_too(1) + apart(1) + beside(1) + i.len + LIMIT;
}
COVE
unix=$(cd crlf && index | grep '^doc|source/win.h|')
[ "$(cut -d'|' -f9 <<<"$unix" | tr '\n' ' ')" = 'above several slashes after after_too struct item.len RED LIMIT ' ] ||
    { printf 'got:\n%s\n' "$unix" >&2; false; }
sed -i 's/$/\r/' crlf/source/win.h
diff <(echo "$unix") <(cd crlf && index | grep '^doc|source/win.h|') >&2

# A cdocentry line's last field tells what a name is where its `use` record does not: `number` for a typedef of an
# arithmetic type, also through another typedef or for a type only clang knows, `type` for any other, both also for a
# macro that names a type, and `variable` for a variable and a macro that stands for one, an array's and an incomplete type's too; none for a
# string, number or literal macro, one that names a function, an enumeration constant, a function, a tag, a member or an
# unknown name.
mkdir -p ckinds/source
printf '[project]\nname = "ckinds"\n' >ckinds/cove.project
cat >ckinds/source/dk.h <<'C'
enum colour { RED };
typedef unsigned long count_t;
typedef count_t total_t;
typedef double real_t;
typedef enum colour colour_t;
typedef struct { long q; } box_t;
typedef char *text_t;
typedef int trio_t[3];
typedef int (*call_t)(int);
typedef _Float16 half_t;
typedef struct pair { int a; } pair_t;
extern int shared;
extern int row[3];
extern struct later unmade;
int *place(void);
#define current (*place())
#define shared shared
#define row row
#define unmade unmade
#define place place
#define ONCE ((int){1})
#define pair_t pair_t
#define TITLE "a"
#define LIMIT 4
C
cat >ckinds/source/main.cove <<'COVE'
import c "dk.h";

/** All. */
[[doc(count_t, total_t, real_t, colour_t, box_t, text_t, trio_t, call_t, half_t, pair_t, current, shared, row, unmade, TITLE, LIMIT, ONCE, RED, place, enum colour, box_t.q, gone), optional]];

int main() {
    return 0;
}
COVE
out=$(cd ckinds && index | grep '^cdocentry|' | cut -d'|' -f9 | tr '\n' ' ')
[ "$out" = 'number number number number type type type type number type variable variable variable variable         ' ] ||
    { printf 'got: "%s"\n' "$out" >&2; false; }

# Doc statements (spec 2.8): at a statement's first entry, a span line from its `[` to after its `;` and a doc line of
# its comment; per entry a cdocentry line with its length, its parameters and results, `?` for what the build does not
# declare, and a use record at a found entry's name, at the member for a member; and a cdoc line at each place the
# header declares a documented name, tag or member, with the name, the comment's place and a function's prototype, each
# parameter in braces with `@` for its name, none for what is not found.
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
span|source/main.cove|4|7|4|1|4|31|4
doc|source/main.cove|4|7|3|1|3|16|
cdocentry|source/main.cove|4|7|5|1|1||
cdocentry|source/main.cove|4|14|6|1...|1||
cdocentry|source/main.cove|4|22|5|0|0||
use|source/main.cove|4|7|5|function|source/dt.h|1|5|||
use|source/main.cove|4|14|6|function|source/dt.h|2|5|||
use|source/main.cove|4|22|5|function|source/dt.h|3|6|||
span|source/main.cove|6|7|6|1|6|20|6
doc|source/main.cove|6|7|6|22|6|32|
cdocentry|source/main.cove|6|7|2|1|-||
cdocentry|source/main.cove|6|11|5|-|-||
use|source/main.cove|6|7|2|macro|source/dt.h|6|9|||
use|source/main.cove|6|11|5|macro|source/dt.h|7|9|||
span|source/main.cove|9|7|9|1|9|46|9
doc|source/main.cove|9|7|8|1|8|30|
cdocentry|source/main.cove|9|7|11|-|-||
cdocentry|source/main.cove|9|20|13|-|-||
cdocentry|source/main.cove|9|35|7|-|-||
use|source/main.cove|9|14|4|struct|source/dt.h|4|8|||
use|source/main.cove|9|32|1|property|source/dt.h|4|26|||struct pair
use|source/main.cove|9|41|1|property|source/dt.h|5|23|||box_t
span|source/main.cove|12|7|12|1|12|53|12
doc|source/main.cove|12|7|11|1|11|31|
cdocentry|source/main.cove|12|7|8|?|?||
cdocentry|source/main.cove|12|17|13|?|?||
cdocentry|source/main.cove|12|32|7|?|?||
INDEX
cdocs=$(grep '^cdoc|' <<<"$out" | LC_ALL=C sort)
[ "$cdocs" == "$(cat <<'INDEX'
cdoc|source/dt.h|1|5|twice|source/main.cove|3|1|3|16|int twice({int @})|
cdoc|source/dt.h|2|5|log_to|source/main.cove|3|1|3|16|int log_to({const char *@}, {...})|
cdoc|source/dt.h|3|6|reset|source/main.cove|3|1|3|16|void reset(void)|
cdoc|source/dt.h|4|26|struct pair.b|source/main.cove|8|1|8|30||
cdoc|source/dt.h|4|8|struct pair|source/main.cove|8|1|8|30||
cdoc|source/dt.h|5|23|box_t.q|source/main.cove|8|1|8|30||
cdoc|source/dt.h|6|9|SQ|source/main.cove|6|22|6|32||
cdoc|source/dt.h|7|9|LIMIT|source/main.cove|6|22|6|32||
INDEX
)" ]
# No record at the statements' entries that the build does not declare.
[ -z "$(grep '^use|source/main.cove|12|' <<<"$out")" ]
# A group's statement (spec 2.8): a cdoc line's last field is the lines of the comment that belong only to other names,
# none for a name without a paragraph of its own, and a cdocentry line's last is `1` for a name with one. A paragraph
# belongs to the names whose code spans, one or several, start it before a `:`, each by its key or its last name; any
# other is for all, as a list item, a name without a `:`, and a paragraph on a name the statement lacks. An `Example:`
# and a fence, blank lines and all, go with the paragraph above them. A fence is Markdown's: of backticks or tildes,
# three or more, closed by as many or more.
mkdir -p groups/source
printf '[project]\nname = "groups"\n' >groups/cove.project
{
    printf '#define %s 1\n' A1 B1 C1 A2 B2 A3 B3 A4 B4 A5 B5 A6 B6 A7 B7 A8 B8 ONE A9 B9 AT BT AC BC
    printf 'struct s { int len; };\nunion t { int n; };\n'
} >groups/source/g.h
cat >groups/source/main.cove <<'COVE'
import c "g.h";

/**
 * Opening.
 *
 * `A1`: the first,
 * on two lines.
 *
 * `B1`: the second.
 *
 * A note on `A1`.
 *
 * - `A1`: an item.
 *
 * `other`: no entry.
 *
 * `A1` is a name.
 *
 * See: g.h.
 */
[[doc(A1, B1, C1)]];

/**
 * `A2` and
 * `B2`: both.
 *
 * `len`, `union t`: the members.
 */
[[doc(A2, B2, struct s.len, union t)]];

/**
 * `A3`: the first.
 *
 * Example:
 * ```cove
 * int a = A3;
 *
 * `B3`: no paragraph.
 *
 * Example:
 * ```c
 * ```
 *
 * `B3`: the second.
 *
 * Example (not run):
 *
 * ```cove
 * int b = B3;
 * ```
 *
 * See: g.h.
 */
[[doc(A3, B3)]];

/**
 * Opening.
 *
 * Example:
 * ```cove
 * int a = A4;
 *
 * int b = B4;
 * ```
 *
 * `A4`: the first.
 *
 * `B4`: the second. */
[[doc(A4, B4)]];

/** `other`: no entry. */
[[doc(A5, B5)]];

// Opening.
//
// `A6`: the first.
//
// `B6`: the second.
[[doc(A6, B6)]];

/** `A7`: the first.
 *
 * * `B7`: an item, whose marker is no comment's.
 *
 * **`B7`**: no code span.
 *
 * `B7`: the second. */
[[doc(A7, B7)]];

/** The first line.

    `A8`, `B8`: both, without a `*`.

    `B8`: the second. */
[[doc(A8, B8)]];

/** `ONE`: a name alone. */
[[doc(ONE)]];

/** `B9`: a fence of four, which three do not close.
 *
 * `A9`: the first.
 *
 * ````text
 * ```
 *
 * `B9`: code.
 * ````
 *
 * See: g.h. */
[[doc(A9, B9)]];

/** `AT`: a fence of tildes.
 *
 * ~~~
 * ```
 *
 * `BT`: code.
 * ~~~~
 *
 * `BT`: the second. */
[[doc(AT, BT)]];

/** `AC`: a line of code.
 *
 * ```x``` is code, no fence.
 *
 * `BC`: the second. */
[[doc(AC, BC)]];

int main() {
    return 0;
}
COVE
out=$(cd groups && index)
[ "$(grep '^cdoc|' <<<"$out" | cut -d'|' -f5,12 | LC_ALL=C sort)" == "$(cat <<'INDEX'
A1|9-10
A2|27-28
A3|44-51
A4|68-68
A5|
A6|78-78
A7|87-87
A8|94-94
A9|100-101
AC|128-128
AT|121-121
B1|6-8
B2|27-28
B3|32-43
B4|66-67
B5|
B6|76-77
B7|81-82
B8|
B9|102-109
BC|124-125
BT|113-120
C1|
ONE|
struct s.len|24-26
union t|24-26
INDEX
)" ]
[ "$(grep '^cdocentry|' <<<"$out" | cut -d'|' -f3,4,8)" == "$(printf '%s\n' '21|7|1' '21|11|1' '21|15|' \
    '29|7|1' '29|11|1' '29|15|1' '29|29|1' '54|7|1' '54|11|1' '69|7|1' '69|11|1' '72|7|' '72|11|' '79|7|1' \
    '79|11|1' '88|7|1' '88|11|1' '95|7|1' '95|11|1' '98|7|1' \
    '111|7|1' '111|11|1' '122|7|1' '122|11|1' '129|7|1' '129|11|1')" ]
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
cdoc|source/lens.h|2|1|len|source/main.cove|5|30|5|42|int len({const struct sized *@})|
cdoc|source/lens.h|2|1|struct other.len|source/main.cove|4|29|4|47||
cdoc|source/lens.h|2|1|struct sized|source/main.cove|5|30|5|42||
cdoc|source/lens.h|2|1|struct sized.len|source/main.cove|3|29|3|41||
INDEX
)" ]
# A prototype comes from the types as clang spells them, whatever declares the function: a declarator's name inside its
# parentheses, an array's size kept, a parameter declared as a function its own way; it is empty where a type may name a
# parameter, in an array's size or `typeof`, or has `_Atomic`'s parentheses, while a tag or typedef of a parameter's
# name is no such type.
mkdir -p prototypes/source
printf '[project]\nname = "prototypes"\n' >prototypes/cove.project
cat >prototypes/source/pt.h <<'C'
#define DECL(r, n, a) extern r n a
typedef int F(int);
struct foo { int x; };
extern const int limit;
int any(...);
void arrays(int [4], char *const argv[], int (*m)[4], void (*fns[])(int));
int (*pick(int (*cmp)(const void *), int (*(*f)(int))(char)))(char);
int (*grid(void))[4];
DECL(double, wave, (double __x));
F named;
void functions(F f, int g(void (*)(int)), int *h(int), int (*i(int))(char));
void same_name(struct foo *foo, int sizes[limit]);
void vla(int n, int a[n]);
void vlap(int n, int (*a)[n]);
int same(int x, __typeof__(x) y);
extern int count;
void globals(int a[(*(&count))]);
int atom(_Atomic(int (*)(void)) f);
C
cat >prototypes/source/main.cove <<'COVE'
import c "pt.h";

/** All. */
[[doc(any, arrays, pick, grid, wave, named, functions, same_name, vla, vlap, same, globals, atom)]];

int main() {
    return 0;
}
COVE
[ "$(cd prototypes && index | grep '^cdoc|' | cut -d'|' -f5,11 | LC_ALL=C sort)" == "$(cat <<'INDEX'
any|int any({...})
arrays|void arrays({int @[4]}, {char *const @[]}, {int (*@)[4]}, {void (*@[])(int)})
atom|
functions|void functions({F @}, {int @ (void (*)(int))}, {int *@(int)}, {int (*@(int))(char)})
globals|void globals({int @[(*(&count))]})
grid|int (*grid(void))[4]
named|int named({int @})
pick|int (*pick({int (*@)(const void *)}, {int (*(*@)(int))(char)}))(char)
same_name|void same_name({struct foo *@}, {int @[limit]})
same|
vlap|
vla|
wave|double wave({double @})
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
grep -qxF 'cdoc|source/mm.h|2|9|stamp|source/main.cove|3|20|3|46||' <<<"$out"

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
[ "$(grep -E '^(callable|designates|macrocall)\|' <<<"$out" | LC_ALL=C sort)" == "$(cat <<'INDEX'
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

# An argument that does not parse as an expression is kept as C text (spec 2.4), and has no line of what Cove tried to
# parse it as: here a member `a` and its `int`.
mkdir -p trial
printf '#define RANGE(x) { [x] = 7 }\n' >trial/range.h
cat >trial/main.cove <<'COVE'
import c "range.h";

int main() {
    int w[4] = RANGE(sizeof(struct { int a; }) - 4 ... 2);

    return w[1] - 7;
}
COVE
out=$(cd trial && index_rows --index main.cove)
grep -qxF 'number|main.cove|4|5|int|' <<<"$out"
grep -qxF 'macrocall|main.cove|4|16|' <<<"$out"
if grep -qE '^(decl|span)\|main.cove\|4\|42\||^number\|main.cove\|4\|38\|' <<<"$out"; then exit 1; fi

# A call Cove makes where no name is written (docs/build/editor-index.md, The editor index): a `made` line at the token
# that stands for it, the call's `(` for an argument's view or key form, the operator for a comparison's view and for
# an operator of std::ops on a struct or a `T`, the `[` of `s[i]` and `x[a:b]`, to the function it calls, or on a `K`
# or `T` its trait's; two calls at one `==`, or at the `[` of a list's `x[a:b]`, are two lines; and no `use` record at the `[`. A target in std is written
# `std/<file>`, its place left out; std's own lines are left out.
mkdir -p made
cat >made/made.cove <<'COVE'
import std::string { Str, String };
import std::map { Map };
import std::list { List, Slice };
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

int views(Str s) {
    Str part = s[1:2];
    Str rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int lists(const List<int> *constant) {
    List<int> list = *constant;
    Slice<int> rest = list[1:];

    return list[0] + (*constant)[0] + (int)rest.len;
}
COVE
out=$(cd made && index_rows --index made.cove)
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
made|made.cove|76|13|1|std/string|at
made|made.cove|73|17|1|std/string|slice
made|made.cove|74|17|1|std/string|slice_from
made|made.cove|81|27|1|std/list|as_slice_mut
made|made.cove|81|27|1|std/slice|slice_from
made|made.cove|83|16|1|std/list|at_mut
made|made.cove|83|33|1|std/list|at
made|made.cove|61|17|1|made.cove|24|11|add
made|made.cove|63|15|2|made.cove|12|10|equals
made|made.cove|63|26|1|made.cove|18|9|compare
made|made.cove|38|15|2|std/ops|equals
INDEX
)" ]
lacks -q '^use|made.cove|56|13|' <<<"$out"
lacks -q '^use|made.cove|76|13|' <<<"$out"
lacks -q '^use|made.cove|\(81|27\|83|16\|83|33\)|' <<<"$out"

# Number types, for hover (docs/build/editor-index.md, Number types): a `number` line at each keyword of a number
# type, with the whole type however its keywords are ordered, and at each typedef of one, at file scope or in a
# function; none for a qualifier, a complex or bit-precise type, a pointer, a vector or an enum.
mkdir -p number/source
cat >number/one.cove <<'COVE'
typedef const unsigned int Id;
typedef Id Id2;
typedef Id *IdPointer;
typedef float<4> V;
enum E : unsigned char { A }
typedef enum E Kind;
static const unsigned long k = 3;
atomic long shared;
static double complex z;
static unsigned bitint(24) b;

int sum(long const unsigned int n, unsigned u, signed s, void *p) {
    typedef short Local;
    alignas(long) int a = (unsigned char)n;
    Local l = 1;

    return a + l + s + (int)u + (int)sizeof(long double) + (p != nullptr);
}
COVE
# Each number line as its line, the word at its place and its type.
[ "$(index_rows --index number/one.cove | awk -F'|' '
    FNR == NR { text[FNR] = $0; next }
    $1 == "number" && $2 == "number/one.cove" {
        match(substr(text[$3], $4), /^[A-Za-z0-9_]+/)
        print $3 "|" substr(text[$3], $4, RLENGTH) "|" $6 "|" $5
    }' number/one.cove - | sort -t'|' -k1,1n -k2,2)" == "$(sort -t'|' -k1,1n -k2,2 <<'NUMBERS'
1|unsigned||unsigned int
1|int||unsigned int
1|Id||unsigned int
2|Id2||unsigned int
4|float||float
5|unsigned||unsigned char
5|char||unsigned char
7|unsigned||unsigned long
7|long||unsigned long
8|long||long
12|int||int
12|long||unsigned long
12|unsigned||unsigned long
12|int||unsigned long
12|unsigned||unsigned int
12|signed||int
13|short||short
13|Local||short
14|long||long
14|int||int
14|unsigned||unsigned char
14|char||unsigned char
17|int||int
17|int||int
17|long||long double
17|double||long double
NUMBERS
)" ]

# The `limits` lines: clang's sizes and limits with the build's flags and target.
limits() {
    "$COVE" check --index "$@" | sed -n 's/^limits\t\([^\t]*\)\t/\1: /p'
}
[ "$(limits number/one.cove --cflag --target=x86_64-linux-gnu)" == "$(sed 's/$/ on x86_64-unknown-linux-gnu/' <<'LIMITS'
bool: 1 byte, 0 to 1
char: 1 byte, -128 to 127
signed char: 1 byte, -128 to 127
unsigned char: 1 byte, 0 to 255
short: 2 bytes, -32,768 to 32,767
unsigned short: 2 bytes, 0 to 65,535
int: 4 bytes, -2,147,483,648 to 2,147,483,647
unsigned int: 4 bytes, 0 to 4,294,967,295
long: 8 bytes, -9,223,372,036,854,775,808 to 9,223,372,036,854,775,807
unsigned long: 8 bytes, 0 to 18,446,744,073,709,551,615
long long: 8 bytes, -9,223,372,036,854,775,808 to 9,223,372,036,854,775,807
unsigned long long: 8 bytes, 0 to 18,446,744,073,709,551,615
int128_t: 16 bytes, -170,141,183,460,469,231,731,687,303,715,884,105,728 to 170,141,183,460,469,231,731,687,303,715,884,105,727
uint128_t: 16 bytes, 0 to 340,282,366,920,938,463,463,374,607,431,768,211,455
float: 4 bytes, largest value 3.40282347e+38, smallest normal value 1.17549435e-38, 6 reliable decimal digits
double: 8 bytes, largest value 1.7976931348623157e+308, smallest normal value 2.2250738585072014e-308, 15 reliable decimal digits
long double: 16 bytes, largest value 1.18973149535723176502e+4932, smallest normal value 3.36210314311209350626e-4932, 18 reliable decimal digits
LIMITS
)" ]
out=$(limits number/one.cove --cflag --target=aarch64-linux-gnu)
grep -qx 'char: 1 byte, 0 to 255 on aarch64-unknown-linux-gnu' <<<"$out"
grep -q '^long double: 16 bytes, .*, 33 reliable decimal digits on aarch64-unknown-linux-gnu$' <<<"$out"
out=$(limits number/one.cove --cflag --target=x86_64-linux-gnu --cflag -funsigned-char)
grep -q '^char: 1 byte, 0 to 255 on' <<<"$out"
grep -q '^signed char: 1 byte, -128 to 127 on' <<<"$out"
limits number/one.cove --cflag --target=x86_64-linux-gnu --cflag -mlong-double-64 |
    grep -q '^long double: 8 bytes, .*, 15 reliable decimal digits on'
# `bool` is C's `_Bool` also before C23, where it is no keyword.
limits number/one.cove --cflag -std=gnu17 | grep -q '^bool: 1 byte, 0 to 1 on'

# The index in its sections: two runs print the same text, and an edit changes the section of its file alone, also one
# in a comment, after which no line is another; the first use of a type changes also the section of the type's file.
mkdir sections
cat >sections/kept.cove <<'COVE'
struct K {
    int k;
};

K make(int k) {
    return (K){.k = k};
}
COVE
echo '/* Declares nothing. */' >sections/none.h
cat >sections/c.h <<'C'
#include "none.h"
/** A pair. */
struct pair {
    int first; /**< The first one. */
};
C
cat >sections/main.cove <<'COVE'
import c "c.h";
import kept { K, make };

int main() {
    K one = make(1); // één
    /* é */ int two = one.k;

    return two - 1;
}
COVE
sections_of() { (cd sections && "$COVE" check --index main.cove 2>/dev/null); }
# changed BEFORE: the files whose section is another in the index now, which the next call compares with.
changed() { comm -13 <(grep '^section' <<<"$1" | sort) <(sections_of | grep '^section' | sort) | cut -f2; }
printed=$(sections_of)
[ "$(head -1 <<<"$printed")" == $'index\t4' ]
[ "$(sections_of)" == "$printed" ]
prints '' changed "$printed"
# A header the check read has a section, also when the index states nothing of it.
grep -A1 $'^section\t./none.h\t' <<<"$printed" | grep -qx header
sed -i 's|^    return two|    struct pair p = {.first = 0};\n    typeof(p.first) z = p.first;\n&|' sections/main.cove
prints $'./c.h\nmain.cove' changed "$printed"
printed=$(sections_of)
sed -i 's|één|èén|' sections/main.cove
prints main.cove changed "$printed"
# A header's digest covers its text, so that a reader keeps no other text of it.
printed=$(sections_of)
sed -i 's|A pair|A trio|' sections/c.h
prints ./c.h changed "$printed"
# A section line ends in the hash of its file's text, 32-bit FNV-1a, here as another program computed it; in none for a
# header that is another text each time it is read, as a pipe gives, so that a reader does not take the last one for what
# libclang read.
mkdir changing
printf 'import c "p.h";\n\nint main() {\n    return two;\n}\n' >changing/main.cove
header_section() { (cd changing && timeout 60 "$COVE" check --index main.cove 2>/dev/null) | grep $'^section\t./p.h\t'; }
printf '#define two 2\n' >changing/p.h
[ "$(header_section | cut -f4)" == 3232653893 ]
rm changing/p.h
mkfifo changing/p.h
(
    trap '' PIPE # a reader that only opens the pipe does not end the writer

    for ((n = 0; ; n++)); do
        printf '#define two 2 // %d\n' $n 2>/dev/null >changing/p.h
        sleep 0.05 # so that the reader has met the end of this text before the next
    done
) &
writer=$!
trap 'kill $writer' EXIT # also when the check fails
line=$(header_section)
kill $writer
trap - EXIT
[[ $line =~ ^section$'\t'./p.h$'\t'[0-9]+$'\t'$ ]]
# A column is in bytes, with its count in UTF-16 units where that is another.
sections_of | grep -qxF $'decl\t6\t18/17\t3\tvariable\t1\t6\t18/17\tint'
sections_of | grep -qxF $'dot\t6\t27/26\t2\tstruct K'
# A C struct's member that only a `.` could name is a C declaration as a used one is, with its doc comment.
sed -i 's|^    typeof.*|    p.;|; s|\.first = 0||' sections/main.cove
out=$(cd sections && index_rows --index main.cove 2>/dev/null) || true
grep -qx 'member|.*|first|property|.*c.h|4|9|int|.*' <<<"$out"
grep -qx 'cdecl|.*c.h|4|9' <<<"$out"
grep -qx 'doc|.*c.h|4|9|4|16|4|38|struct pair.first' <<<"$out"

# The index is one build's: the debug profile's flags, or with --release the release profile's.
cat >number/cove.project <<'TOML'
[project]
name = "number"

[build]
cflags = ["--target=x86_64-linux-gnu"]

[profile.debug]
cflags = ["-O0", "-funsigned-char"]
TOML
printf 'int main() {\n    return 0;\n}\n' >number/source/main.cove
[ "$(cd number && limits | grep '^char:')" == 'char: 1 byte, 0 to 255 on x86_64-unknown-linux-gnu' ]
[ "$(cd number && limits --release | grep '^char:')" == 'char: 1 byte, -128 to 127 on x86_64-unknown-linux-gnu' ]

# An object-like macro that is a whole statement, a deferred one too, keeps the type of its value.
printf '#define UP step++\n#define VOIDED ((void)0)\n' >steps.h
printf 'import c "steps.h";\n\nint main() {\n    int step = -1;\n    defer VOIDED;\n    UP;\n' >steps.cove
printf '    return step;\n}\n' >>steps.cove
out=$(index_rows --index steps.cove)
grep -qxF 'use|steps.cove|5|11|6|macro|./steps.h|2|9|void|read|' <<<"$out"
grep -qxF 'use|steps.cove|6|5|2|macro|./steps.h|1|9|int|read|' <<<"$out"
