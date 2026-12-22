# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")

# Every way a type reaches the functions of its impls (spec 2.4, 3.4, 8.6), against every kind of impl: C1 an inherent
# impl on a struct, C2 a trait impl on it, C3 generic impls on a generic struct, C4 an instance's own impls beside them,
# C5 a typedef of an instance as an impl head, C6 impls another module writes on a declaration of a C struct's tag.
# Module grid lives in $root/lib, which the API reference documents, beside a copy of std::ops it imports there.
root=$PWD/api
mkdir -p "$root/tools/docs" "$root/lib/std"
cp "$repo/tools/docs/gen_api.py" "$root/tools/docs/"
cp "$repo/lib/std/ops.cove" "$root/lib/std/"
mkdir -p "$root/docs/std"
touch "$root/docs/std/ops.md"    # the guide its doc comment links
grid=$root/lib/grid.cove

cat >"$grid" <<'COVE'
/**
 * Every way a type reaches the functions of its impls.
 *
 * Example:
 * ```cove
 * import grid;
 * ```
 *
 * See: spec 3.4, 8.6.
 */

import std::ops;

/** A point. */
struct Point {
    int x;
    int tag;
}

/**
 * A type with a name.
 *
 * Example:
 * ```cove
 * int n = Named::kind();
 * ```
 */
trait Named {
    /** DOC */
    int name() const;

    /** DOC */
    static int kind();
}

impl Point {
    /** DOC */
    int f() const { return 11; }

    /** DOC x */
    static int s(int x) { return x + 12; }
}

impl Named for Point {
    int name() const { return 21; }
    static int kind() { return 22; }
}

impl ops::Add for Point {
    Self add([[maybe_unused]] const Self *other) const { return (Self){ .tag = 25 }; }
}

/** A box. */
struct Box<T> {
    T v;
    int tag;
}

impl<T> Box<T> {
    /** DOC */
    int f() const { return 31; }

    /** DOC x */
    static int s(const T *x) { return x != nullptr ? 32 : 0; }

    /** DOC */
    int calls() const { return self.f(); }

    /** DOC */
    int calls_name() const { return self.name(); }
}

impl<T> Named for Box<T> {
    int name() const { return 33; }
    static int kind() { return 34; }
}

impl<T> ops::Add for Box<T> {
    Self add([[maybe_unused]] const Self *other) const { return (Self){ .tag = 35 }; }
}

/** One box of char, with `CharBox::f` and `CharBox::calls`. */
typedef Box<char> CharBox;

impl Box<char> {
    /** DOC */
    int f() const { return 41; }

    /** DOC x */
    static int s(const char *x) { return x != nullptr ? 42 : 0; }
}

impl Named for Box<char> {
    int name() const { return 43; }
    static int kind() { return 44; }
}

impl ops::Add for Box<char> {
    Self add([[maybe_unused]] const Self *other) const { return (Self){ .tag = 45 }; }
}

/** One box of int. */
typedef Box<int> IntBox;

impl IntBox {
    /** DOC */
    int g() const { return 51; }
}

/** DOC x */
int named_of<T: Named>(const T *x) { return x.name(); }
COVE

# Each function's doc comment in the layout the API reference checks: `DOC x` for one that takes `x`.
returns='\1 * Returns:\n\1 * - `int`: it\n\1 *\n\1 * Cost:\n\1 * O(1).\n\1 */'
sed -i -e "s|^\( *\)/\*\* DOC \*/$|\1/**\n\1 * A value.\n\1 *\n$returns|" \
    -e "s|^\( *\)/\*\* DOC x \*/$|\1/**\n\1 * A value.\n\1 *\n\1 * Parameters:\n\1 * - \`x\`: anything\n\1 *\n$returns|" "$grid"

# The project: module opaque writes impls on a declaration of `struct node`, main on its definition.
rm -rf source/net
printf 'struct node;\n' >source/decl.h
printf 'struct node {\n    int x;\n};\n\ntypedef struct node CNode;\n' >source/def.h
cat >source/opaque.cove <<'COVE'
import c "decl.h";
import grid;

impl struct node {
    int f() const { return 61; }
    static int s(int x) { return x + 62; }
}

impl grid::Named for struct node {
    int name() const { return 63; }
    static int kind() { return 64; }
}
COVE
cat >source/main.cove <<'COVE'
import c "def.h";
import std::io;
import grid;
import opaque;

impl struct node {
    int own() const { return 65; }
}

int main() {
    grid::Point p = { .x = 1 };
    grid::Box<long> bl = { .v = 1 };
    grid::Box<char> bc = { .v = 'c' };
    grid::IntBox bi = { .v = 1 };
    CNode n = { .x = 1 };

    io::printf("R1 C1 %d\nR1 C3 %d\nR1 C4 %d\nR1 C5 %d\n", p.f(), bl.f(), bc.f(), bi.f());
    io::printf("R1 C5 %d\nR1 C6 %d\nR1 C6 %d\n", bi.g(), n.f(), n.own());
    io::printf("R2 C2 %d\nR2 C3 %d\n", grid::Named::name(&p), grid::Named::name(&bl));
    io::printf("R2 C4 %d\nR2 C5 %d\n", grid::Named::name(&bc), grid::Named::name(&bi));
    io::printf("R2 C6 %d\n", grid::Named::name(&n));
    io::printf("R3 C1 %d\nR3 C2 %d\n", grid::Point::s(0), grid::Point::kind());
    io::printf("R3 C3 %d\nR3 C4 %d\n", grid::Box<long>::s(&bl.v), grid::Box<char>::s(&bc.v));
    io::printf("R3 C5 %d\nR3 C6 %d\n", grid::IntBox::s(&bi.v), CNode::s(0));
    io::printf("R4 C2 %d\nR4 C3 %d\n", grid::Point::grid::Named::kind(), grid::Box<long>::grid::Named::kind());
    io::printf("R4 C4 %d\nR4 C5 %d\n", grid::Box<char>::grid::Named::kind(), grid::IntBox::grid::Named::kind());
    io::printf("R4 C6 %d\n", CNode::grid::Named::kind());
    io::printf("R5 C2 %d\nR5 C3 %d\n", grid::named_of(&p), grid::named_of(&bl));
    io::printf("R5 C4 %d\nR5 C5 %d\nR5 C6 %d\n", grid::named_of(&bc), grid::named_of(&bi), grid::named_of(&n));
    io::printf("R6 C2 %d\nR6 C3 %d\n", (p + p).tag, (bl + bl).tag);
    io::printf("R6 C4 %d\nR6 C5 %d\n", (bc + bc).tag, (bi + bi).tag);
    io::printf("R7 C3 %d\nR7 C3 %d\n", bl.calls(), bl.calls_name());
    io::printf("R7 C4 %d\nR7 C4 %d\n", bc.calls(), bc.calls_name());
    io::printf("R7 C5 %d\nR7 C5 %d\n", bi.calls(), bi.calls_name());
    io::printf("R1 C2 %d\n", p.name());

    return 0;
}
COVE
cat >source/main_test.cove <<'COVE'
import c "def.h";
import std::test;
import grid;
import opaque;

static int point([[maybe_unused]] const grid::Point *p) { return 99; }
static int box_long([[maybe_unused]] const grid::Box<long> *b) { return 99; }
static int box_char([[maybe_unused]] const grid::Box<char> *b) { return 99; }
static int box_int([[maybe_unused]] const grid::Box<int> *b) { return 99; }
static int node([[maybe_unused]] const CNode *n) { return 99; }

[[test]] void r8_c1() {
    grid::Point p = { .x = 1 };
    test::mock(grid::Point::f, point);
    test::equal<int>(p.f(), 99);
    test::equal<int>(p.name(), 21);
}

[[test]] void r8_c2() {
    grid::Point p = { .x = 1 };
    test::mock(grid::Point::grid::Named::name, point);
    test::equal<int>(p.name(), 99);
    test::equal<int>(p.f(), 11);
}

[[test]] void r8_c3() {
    grid::Box<long> bl = { .v = 1 };
    grid::Box<char> bc = { .v = 'c' };
    test::mock(grid::Box<long>::f, box_long);
    test::equal<int>(bl.f(), 99);
    test::equal<int>(bc.f(), 41);
}

[[test]] void r8_c4() {
    grid::Box<long> bl = { .v = 1 };
    grid::Box<char> bc = { .v = 'c' };
    test::mock(grid::Box<char>::f, box_char);
    test::equal<int>(bc.f(), 99);
    test::equal<int>(bc.calls(), 99);
    test::equal<int>(bl.f(), 31);
}

[[test]] void r8_c5() {
    grid::Box<long> bl = { .v = 1 };
    grid::IntBox bi = { .v = 1 };
    test::mock(grid::IntBox::f, box_int);
    test::equal<int>(bi.f(), 99);
    test::equal<int>(bl.f(), 31);
}

[[test]] void r8_c6() {
    CNode n = { .x = 1 };
    test::mock(CNode::f, node);
    test::equal<int>(n.f(), 99);
    test::equal<int>(n.name(), 63);
}
COVE

# The grid, one line per cell: row, column, kind of check and the expected text. R1 to R7 are calls whose value
# main.cove prints, R8 mocks, R9 the editor index, R10 the API reference. `run` is a line of `cove run`; `test` a test
# `cove test` passes; `index` a line of `cove check --index`, tabs as `|`, GRID for grid.cove's path, and for a
# `member` line the place of its `dot` in main.cove for its type number; `noindex` the start of a line that must be absent;
# `query` an answer of `cove query def`, the subject first; `api` a line of the API reference's page of grid; `none`
# why a cell is empty.
cells=$(cat <<'CELLS'
R1 C1 run R1 C1 11
R1 C2 run R1 C2 21
R1 C3 run R1 C3 31
R1 C4 run R1 C4 41
R1 C5 run R1 C5 31
R1 C5 run R1 C5 51
R1 C6 run R1 C6 61
R1 C6 run R1 C6 65
R2 C1 none an inherent impl has no trait
R2 C2 run R2 C2 21
R2 C3 run R2 C3 33
R2 C4 run R2 C4 43
R2 C5 run R2 C5 33
R2 C6 run R2 C6 63
R3 C1 run R3 C1 12
R3 C2 run R3 C2 22
R3 C3 run R3 C3 32
R3 C4 run R3 C4 42
R3 C5 run R3 C5 32
R3 C6 run R3 C6 62
R4 C1 none an inherent impl has no trait
R4 C2 run R4 C2 22
R4 C3 run R4 C3 34
R4 C4 run R4 C4 44
R4 C5 run R4 C5 34
R4 C6 run R4 C6 64
R5 C1 none an inherent impl has no trait
R5 C2 run R5 C2 21
R5 C3 run R5 C3 33
R5 C4 run R5 C4 43
R5 C5 run R5 C5 33
R5 C6 run R5 C6 63
R6 C1 none an inherent impl has no trait
R6 C2 run R6 C2 25
R6 C3 run R6 C3 35
R6 C4 run R6 C4 45
R6 C5 run R6 C5 35
R6 C6 none a module that only declares struct node cannot return one by value
R7 C1 none no generic impl
R7 C2 none no generic impl
R7 C3 run R7 C3 31
R7 C3 run R7 C3 33
R7 C4 run R7 C4 41
R7 C4 run R7 C4 43
R7 C5 run R7 C5 31
R7 C5 run R7 C5 33
R7 C6 none no generic impl
R8 C1 test main_test::r8_c1
R8 C2 test main_test::r8_c2
R8 C3 test main_test::r8_c3
R8 C4 test main_test::r8_c4
R8 C5 test main_test::r8_c5
R8 C6 test main_test::r8_c6
R9 C1 index member|17:61|f|method|GRID|62|9|int (const struct Point *)|0|1|
R9 C1 index static|source/main.cove|22|46|s|GRID|76|16|int (int)
R9 C2 index member|17:61|name|method|GRID|80|9|int (const struct Point *)|0|1|
R9 C2 index static|source/main.cove|22|65|kind|GRID|81|16|int (void)
R9 C3 index static|source/main.cove|23|46|s|GRID|118|16|int (const long *)
R9 C3 index member|17:69|f|method|GRID|104|9|int (const struct Box<long> *)|0|1|
R9 C4 index static|source/main.cove|23|73|s|GRID|179|16|int (const char *)
R9 C4 noindex static|source/main.cove|23|73|s|GRID|118|
R9 C4 index member|17:77|f|method|GRID|165|9|int (const struct Box<char> *)|0|1|
R9 C4 index member|17:77|name|method|GRID|183|9|int (const struct Box<char> *)|0|1|
R9 C4 index member|17:77|calls|method|GRID|129|9|int (const struct Box<char> *)|0|1|
R9 C5 index static|source/main.cove|24|46|s|GRID|118|16|int (const int *)
R9 C5 index member|17:85|g|method|GRID|204|9|int (const struct Box<int> *)|0|1|
R9 C5 index member|17:85|f|method|GRID|104|9|int (const struct Box<int> *)|0|1|
R9 C6 index member|18:59|own|method|source/main.cove|7|9|int (const struct node *)|0|1|
R9 C6 index member|18:59|f|method|source/opaque.cove|5|9|int (const struct node *)|0|1|
R9 C6 index member|18:59|name|method|source/opaque.cove|10|9|int (const struct node *)|0|1|
R9 C6 index static|source/main.cove|24|64|s|source/opaque.cove|6|16|int (int)
R9 C6 index static|source/main.cove|24|64|kind|source/opaque.cove|11|16|int (void)
R9 C6 query CNode::s source/opaque.cove:6:16: function struct node::s: static int s(int x) { return x + 62; }
R10 C1 api Impls: [`impl Point`](#impl-Point), [`impl Named for Point`](#impl-Named-for-Point), [`impl ops::Add for Point`](#impl-ops.Add-for-Point).
R10 C2 none the same entry as C1's
R10 C3 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char), [`impl IntBox`](#impl-IntBox).
R10 C4 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char).
R10 C4 api One box of char, with [`CharBox::f`](#Box.f-2) and [`CharBox::calls`](#Box.calls).
R10 C5 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl IntBox`](#impl-IntBox).
R10 C6 none the API reference documents only lib/
CELLS
)

export COVE_PATH=$root/lib
ran=$("$COVE" run)
tested=$("$COVE" test)
index=$("$COVE" check --index | tr '\t' '|' | sed "s|$grid|GRID|g")
python3 -B "$root/tools/docs/gen_api.py" "$COVE"
page=$root/docs/api/grid.md

# member LINE:COL REST: the member line REST of the type of the `dot` line at LINE:COL of main.cove.
member() {
    local number
    number=$(grep -oP "^dot\|source/main.cove\|${1%:*}\|${1#*:}\|\K\d+$" <<<"$index")
    grep -qxF "member|$number|$2" <<<"$index"
}

while read -r row column kind text; do
    case $kind in
        run) grep -qxF "$text" <<<"$ran" ;;
        test) grep -q "^ok   $text " <<<"$tested" ;;
        index) [[ $text == member\|* ]] && member "$(cut -d'|' -f2 <<<"$text")" "$(cut -d'|' -f3- <<<"$text")" ||
            grep -qxF "$text" <<<"$index" ;;
        noindex) ! grep -qF "$text" <<<"$index" ;;
        query) prints "${text#* }" "$COVE" query def "${text%% *}" source/main.cove ;;
        api) grep -qxF "$text" "$page" ;;
        none) ;;
    esac || { echo "cell $row $column failed: $kind $text" >&2; false; }
done <<<"$cells"

# A typedef of an instance as an impl head is that instance (spec 8.6): one symbol with `impl Box<int>`'s, so the same
# clashes, and `Self` is the instance.
mkdir other
other() {
    printf 'import std::io;\n\nstruct Box<T> {\n    T v;\n}\n\ntypedef Box<int> IntBox;\n\n' >other/main.cove
    printf 'trait Named {\n    int name() const;\n}\n\n%s\n' "$1" >>other/main.cove
}
other $'impl Box<int> {\n    int f() const { return 1; }\n}\n\nimpl IntBox {\n    int f() const { return 2; }\n}'
fails "'struct Box<int>' already has a function named 'f' (spec 3.2)" "$COVE" check other/main.cove
other $'impl Named for Box<int> {\n    int name() const { return 1; }\n}\n\nimpl Named for IntBox {\n    int name() const { return 2; }\n}'
fails "already implements trait 'Named' (spec 3.3)" "$COVE" check other/main.cove
other 'impl<T> IntBox {}'
fails "is not generic, so its impl takes no type parameters (spec 8.6)" "$COVE" check other/main.cove
other $'impl<T> Box<T> {\n    int f() const { return 1; }\n}\n\nimpl IntBox {\n    long f() const { return 2; }\n}'
fails "must have the signature of the generic impl's 'f'" "$COVE" check other/main.cove
other $'impl IntBox {\n    static int g() { return 51; }\n\n    int h() const {\n        Self b = { .v = 1 };\n\n        return Self::g() + b.v;\n    }\n}\n\nint main() {\n    IntBox b = {};\n    io::printf("%d\\n", b.h());\n\n    return 0;\n}'
prints 52 "$COVE" run other/main.cove
