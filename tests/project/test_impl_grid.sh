# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")

# Every way a type reaches the functions of its impls (spec 2.4, 3.4, 8.6), against every kind of impl: C1 an inherent
# impl on a struct, C2 a trait impl on it, C3 generic impls on a generic struct, C4 an instance's own impls beside them,
# C5 a typedef of an instance as an impl head, C6 impls another module writes on a declaration of a C struct's tag.
# C7 to C11 are C2 to C6's kinds of trait impl, of a trait with a type parameter (spec 3.3).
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

/**
 * A type with a measure of type `T`.
 *
 * Example:
 * ```cove
 * long n = Point::Measure::unit();
 * ```
 */
trait Measure<T> {
    /** DOC -> T */
    T size() const;

    /** DOC */
    static int unit();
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

impl Measure<long> for Point {
    long size() const { return 26; }
    static int unit() { return 27; }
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

    /** DOC -> T */
    T calls_size() const { return self.size(); }
}

impl<T> Named for Box<T> {
    int name() const { return 33; }
    static int kind() { return 34; }
}

impl<T> Measure<T> for Box<T> {
    T size() const { return self.v; }
    static int unit() { return 37; }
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

impl Measure<char> for Box<char> {
    char size() const { return 46; }
    static int unit() { return 47; }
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

impl Measure<int> for IntBox {
    int size() const { return 56; }
    static int unit() { return 57; }
}

/** DOC x */
int named_of<T: Named>(const T *x) { return x.name(); }

/** DOC x -> T */
T measure_of<X: Measure<T>, T>(const X *x) { return x.size(); }

/** DOC x -> long */
long long_measure<X: Measure<long>>(const X *x) { return x.size(); }
COVE

# Each function's doc comment in the layout the API reference checks: `DOC x` for one that takes `x`, `-> T` for one
# that returns a `T`, else an `int`.
returns='\1 * Returns:\n\1 * - `\2`: it\n\1 *\n\1 * Cost:\n\1 * O(1).\n\1 */'
sed -i -e 's|/\*\* DOC\( x\)\? \*/$|/** DOC\1 -> int */|' \
    -e "s|^\( *\)/\*\* DOC -> \([a-zA-Z]*\) \*/$|\1/**\n\1 * A value.\n\1 *\n$returns|" \
    -e "s|^\( *\)/\*\* DOC x -> \([a-zA-Z]*\) \*/$|\1/**\n\1 * A value.\n\1 *\n\1 * Parameters:\n\1 * - \`x\`: anything\n\1 *\n$returns|" "$grid"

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

impl grid::Measure<int> for struct node {
    int size() const { return 66; }
    static int unit() { return 67; }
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
    grid::Box<long> bl = { .v = 36 };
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
    io::printf("R1 C7 %d\nR1 C8 %d\nR1 C9 %d\n", (int)p.size(), (int)bl.size(), (int)bc.size());
    io::printf("R1 C10 %d\nR1 C11 %d\n", bi.size(), n.size());
    io::printf("R2 C7 %d\nR2 C8 %d\n", (int)grid::Measure::size(&p), (int)grid::Measure::size(&bl));
    io::printf("R2 C9 %d\nR2 C10 %d\n", (int)grid::Measure::size(&bc), grid::Measure::size(&bi));
    io::printf("R2 C11 %d\n", grid::Measure::size(&n));
    io::printf("R2a C7 %d\nR2a C8 %d\n", (int)grid::Measure<long>::size(&p), (int)grid::Measure<long>::size(&bl));
    io::printf("R2a C9 %d\nR2a C10 %d\n", (int)grid::Measure<char>::size(&bc), grid::Measure<int>::size(&bi));
    io::printf("R2a C11 %d\n", grid::Measure<int>::size(&n));
    io::printf("R3 C7 %d\nR3 C8 %d\nR3 C9 %d\n", grid::Point::unit(), grid::Box<long>::unit(), grid::Box<char>::unit());
    io::printf("R3 C10 %d\nR3 C11 %d\n", grid::IntBox::unit(), CNode::unit());
    io::printf("R4 C7 %d\nR4 C8 %d\n", grid::Point::grid::Measure::unit(), grid::Box<long>::grid::Measure::unit());
    io::printf("R4 C9 %d\nR4 C10 %d\n", grid::Box<char>::grid::Measure::unit(), grid::IntBox::grid::Measure::unit());
    io::printf("R4 C11 %d\n", CNode::grid::Measure::unit());
    io::printf("R5 C7 %d\nR5 C8 %d\n", (int)grid::measure_of(&p), (int)grid::measure_of(&bl));
    io::printf("R5 C9 %d\nR5 C10 %d\n", (int)grid::measure_of(&bc), grid::measure_of(&bi));
    io::printf("R5 C11 %d\n", grid::measure_of(&n));
    io::printf("R5a C7 %d\nR5a C8 %d\n", (int)grid::long_measure(&p), (int)grid::long_measure(&bl));
    io::printf("R7 C8 %d\nR7 C9 %d\nR7 C10 %d\n", (int)bl.calls_size(), (int)bc.calls_size(), bi.calls_size());

    return 0;
}

static T local_measure<X: grid::Measure<T>, T>(const X *x) {
    return x.size();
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
static long point_size([[maybe_unused]] const grid::Point *p) { return 99; }
static long box_long_size([[maybe_unused]] const grid::Box<long> *b) { return 99; }
static char box_char_size([[maybe_unused]] const grid::Box<char> *b) { return 99; }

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

[[test]] void r8_c7() {
    grid::Point p = { .x = 1 };
    test::mock(grid::Point::grid::Measure::size, point_size);
    test::equal<long>(p.size(), 99);
    test::equal<int>(p.name(), 21);
}

[[test]] void r8_c8() {
    grid::Box<long> bl = { .v = 36 };
    grid::Box<char> bc = { .v = 'c' };
    test::mock(grid::Box<long>::grid::Measure::size, box_long_size);
    test::equal<long>(bl.size(), 99);
    test::equal<char>(bc.size(), 46);
}

[[test]] void r8_c9() {
    grid::Box<long> bl = { .v = 36 };
    grid::Box<char> bc = { .v = 'c' };
    test::mock(grid::Box<char>::grid::Measure::size, box_char_size);
    test::equal<char>(bc.size(), 99);
    test::equal<char>(bc.calls_size(), 99);
    test::equal<long>(bl.size(), 36);
}

[[test]] void r8_c10() {
    grid::Box<long> bl = { .v = 36 };
    grid::IntBox bi = { .v = 1 };
    test::mock(grid::IntBox::grid::Measure::size, box_int);
    test::equal<int>(bi.size(), 99);
    test::equal<long>(bl.size(), 36);
}

[[test]] void r8_c11() {
    CNode n = { .x = 1 };
    test::mock(CNode::grid::Measure::size, node);
    test::equal<int>(n.size(), 99);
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
R9 C1 index member|17:61|f|method|GRID|94|9|int (const struct Point *)|0|1|
R9 C1 index static|source/main.cove|22|46|s|GRID|108|16|int (int)
R9 C2 index member|17:61|name|method|GRID|112|9|int (const struct Point *)|0|1|
R9 C2 index static|source/main.cove|22|65|kind|GRID|113|16|int (void)
R9 C3 index static|source/main.cove|23|46|s|GRID|155|16|int (const long *)
R9 C3 index member|17:69|f|method|GRID|141|9|int (const struct Box<long> *)|0|1|
R9 C4 index static|source/main.cove|23|73|s|GRID|232|16|int (const char *)
R9 C4 noindex static|source/main.cove|23|73|s|GRID|155|
R9 C4 index member|17:77|f|method|GRID|218|9|int (const struct Box<char> *)|0|1|
R9 C4 index member|17:77|name|method|GRID|236|9|int (const struct Box<char> *)|0|1|
R9 C4 index member|17:77|calls|method|GRID|166|9|int (const struct Box<char> *)|0|1|
R9 C5 index static|source/main.cove|24|46|s|GRID|155|16|int (const int *)
R9 C5 index member|17:85|g|method|GRID|262|9|int (const struct Box<int> *)|0|1|
R9 C5 index member|17:85|f|method|GRID|141|9|int (const struct Box<int> *)|0|1|
R9 C6 index member|18:59|own|method|source/main.cove|7|9|int (const struct node *)|0|1|
R9 C6 index member|18:59|f|method|source/opaque.cove|5|9|int (const struct node *)|0|1|
R9 C6 index member|18:59|name|method|source/opaque.cove|10|9|int (const struct node *)|0|1|
R9 C6 index static|source/main.cove|24|64|s|source/opaque.cove|6|16|int (int)
R9 C6 index static|source/main.cove|24|64|kind|source/opaque.cove|11|16|int (void)
R9 C6 query CNode::s source/opaque.cove:6:16: function struct node::s: static int s(int x) { return x + 62; }
R10 C1 api Impls: [`impl Point`](#impl-Point), [`impl Named for Point`](#impl-Named-for-Point), [`impl Measure<long> for Point`](#impl-Measure-long-for-Point), [`impl ops::Add for Point`](#impl-ops.Add-for-Point).
R10 C2 none the same entry as C1's
R10 C3 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> Measure<T> for Box<T>`](#impl-T-Measure-T-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox).
R10 C4 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char).
R10 C4 api One box of char, with [`CharBox::f`](#Box.f-2) and [`CharBox::calls`](#Box.calls).
R10 C5 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox).
R10 C6 none the API reference documents only lib/
R1 C7 run R1 C7 26
R1 C8 run R1 C8 36
R1 C9 run R1 C9 46
R1 C10 run R1 C10 56
R1 C11 run R1 C11 66
R2 C7 run R2 C7 26
R2 C8 run R2 C8 36
R2 C9 run R2 C9 46
R2 C10 run R2 C10 56
R2 C11 run R2 C11 66
R2a C7 run R2a C7 26
R2a C8 run R2a C8 36
R2a C9 run R2a C9 46
R2a C10 run R2a C10 56
R2a C11 run R2a C11 66
R3 C7 run R3 C7 27
R3 C8 run R3 C8 37
R3 C9 run R3 C9 47
R3 C10 run R3 C10 57
R3 C11 run R3 C11 67
R4 C7 run R4 C7 27
R4 C8 run R4 C8 37
R4 C9 run R4 C9 47
R4 C10 run R4 C10 57
R4 C11 run R4 C11 67
R5 C7 run R5 C7 26
R5 C8 run R5 C8 36
R5 C9 run R5 C9 46
R5 C10 run R5 C10 56
R5 C11 run R5 C11 66
R5a C7 run R5a C7 26
R5a C8 run R5a C8 36
R5a C9 none the bound fails, which tests/diagnostics/trait_type_parameters pins
R5a C10 none the bound fails, likewise
R5a C11 none the bound fails, likewise
R6 C7 none std::ops' traits take no type arguments
R6 C8 none likewise
R6 C9 none likewise
R6 C10 none likewise
R6 C11 none likewise
R7 C7 none no generic impl
R7 C8 run R7 C8 36
R7 C9 run R7 C9 46
R7 C10 run R7 C10 56
R7 C11 none no generic impl
R8 C7 test main_test::r8_c7
R8 C8 test main_test::r8_c8
R8 C9 test main_test::r8_c9
R8 C10 test main_test::r8_c10
R8 C11 test main_test::r8_c11
R9 C7 index member|17:61|size|method|GRID|117|10|long (const struct Point *)|0|1|
R9 C7 index static|source/main.cove|22|46|unit|GRID|118|16|int (void)
R9 C8 index member|17:69|size|method|GRID|197|7|long (const struct Box<long> *)|0|1|
R9 C8 index static|source/main.cove|23|46|unit|GRID|198|16|int (void)
R9 C9 index member|17:77|size|method|GRID|241|10|char (const struct Box<char> *)|0|1|
R9 C9 index static|source/main.cove|23|73|unit|GRID|242|16|int (void)
R9 C10 index member|17:85|size|method|GRID|266|9|int (const struct Box<int> *)|0|1|
R9 C10 index static|source/main.cove|24|46|unit|GRID|267|16|int (void)
R9 C11 index member|18:59|size|method|source/opaque.cove|15|9|int (const struct node *)|0|1|
R9 C11 index static|source/main.cove|24|64|unit|source/opaque.cove|16|16|int (void)
R9b C7 index decl|GRID|60|15|1|typeParameter|GRID|60|15|||
R9b C7 index span|GRID|60|7|60|60|82|1|17
R9b C7 index block|GRID|60|1|82|1|generic
R9b C7 index member|59:13|size|method|GRID|70|7|T (const X *)|1|0|
R10 C7 api Impls: [`impl Point`](#impl-Point), [`impl Named for Point`](#impl-Named-for-Point), [`impl Measure<long> for Point`](#impl-Measure-long-for-Point), [`impl ops::Add for Point`](#impl-ops.Add-for-Point).
R10 C7 api trait Measure<T>
R10 C8 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> Measure<T> for Box<T>`](#impl-T-Measure-T-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox).
R10 C9 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char).
R10 C10 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox).
R10 C11 none the API reference documents only lib/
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

# A trait with type parameters is named with all its arguments, in a bound once (spec 3.3, 3.4, 8.3, 8.7); these errors
# stop the build, so each is checked alone.
measure() {
    printf 'typedef float<2,2> Mat2f;\n\nstruct P {\n    int x;\n}\n\n' >other/main.cove
    printf 'trait Matrix<T> {\n    T determinant() const;\n}\n\ntrait Named {\n    int name() const;\n}\n\n' >>other/main.cove
    printf 'impl Matrix<float> for Mat2f {\n    float determinant() const { return 1; }\n}\n\n' >>other/main.cove
    printf 'impl Named for P {\n    int name() const { return 1; }\n}\n\n%s\n' "$1" >>other/main.cove
}
measure 'impl Matrix for P { int determinant() const { return 1; } }'
fails "'Matrix' takes 1 type argument, but 0 were given (spec 8.3)" "$COVE" check other/main.cove
measure $'trait Show {\n    int show() const;\n}\n\nimpl Show<int> for P { int show() const { return 1; } }'
fails "'Show' is not generic, so it takes no type arguments (spec 8.3)" "$COVE" check other/main.cove
measure 'bool f<X: Matrix>(const X *m) { return m.determinant() > 0; }'
fails "'Matrix' takes 1 type argument, but 0 were given (spec 8.3)" "$COVE" check other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
measure 'float g(const Mat2f *m) { return Matrix<float, int>::determinant(m); }'
fails "'Matrix' takes 1 type argument, but 2 were given (spec 8.3)" "$COVE" check other/main.cove
measure 'int h(const P *p) { return Named<int>::name(p); }'
fails "'Named' is not generic, so it takes no type arguments (spec 8.3)" "$COVE" check other/main.cove
measure 'bool g<X: Matrix<float> + Matrix<double>>([[maybe_unused]] const X *m) { return true; }'
fails "type parameter 'X' names trait 'Matrix' in two bounds (spec 8.7)" "$COVE" check other/main.cove
measure $'trait Tr<T, U = int> {\n    T get() const;\n}'
fails "an impl's, a trait's, a trait's function's" "$COVE" check other/main.cove
measure $'trait Tr<T> {\n    T get<T>() const;\n}'
fails "type parameter 'T' already names a type parameter of the trait (spec 3.3)" "$COVE" check other/main.cove
measure 'impl Matrix<double> for Mat2f { double determinant() const { return 1; } }'
fails "already implements trait 'Matrix' (spec 3.3)" "$COVE" check other/main.cove
