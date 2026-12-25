# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")

# Every way a type reaches the functions of its impls (spec 2.4, 3.4, 8.6), against every kind of impl: C1 an inherent
# impl on a struct, C2 a trait impl on it, C3 generic impls on a generic struct, C4 an instance's own impls beside them,
# C5 a typedef of an instance as an impl head, C6 impls another module writes on a declaration of a C struct's tag.
# C7 to C11 are C2 to C6's kinds of trait impl, of a trait with a type parameter (spec 3.3). C12 impls on the family of
# three-lane vectors, C13 an inherent impl on one member beside them, C14 partial trait impls on it, C15 the family of
# 2x2 matrices, C16 a partial trait impl on an instance (spec 8.6), C17 an inherent generic impl with a parameter a
# bound decides, C18 a generic trait impl with one, whose trait argument is that parameter.
# Module grid lives in $root/lib, which the API reference documents, beside a copy of std::ops it imports there.
root=$PWD/api
mkdir -p "$root/tools/docs" "$root/lib/std"
cp "$repo/tools/docs/gen_api.py" "$root/tools/docs/"
# The fixture's declarations have no examples, which its cases are not about.
sed -i 's/ if required and not blocks else/ if False else/' "$root/tools/docs/gen_api.py"
grep -qF ' if False else' "$root/tools/docs/gen_api.py"
# The small lib/ has none of the declarations that NO_EXAMPLE lists.
sed -i '/^NO_EXAMPLE/,/^}/{/^    /d}' "$root/tools/docs/gen_api.py"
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
 * Type parameters:
 * - `T`: the type of a size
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

/**
 * A box.
 *
 * Type parameters:
 * - `T`: the type of the value inside
 */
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

/** DOC <T> x */
int named_of<T: Named>(const T *x) { return x.name(); }

/** DOC <X, T> x -> T */
T measure_of<X: Measure<T>, T>(const X *x) { return x.size(); }

/** DOC <X> x -> long */
long long_measure<X: Measure<long>>(const X *x) { return x.size(); }

/** Three floats. */
typedef float<3> Vec3f;

/** Three doubles. */
typedef double<3> Vec3d;

/** Two by two doubles. */
typedef double<2,2> Mat2d;

/**
 * Three lanes.
 *
 * Type parameters:
 * - `T`: `float` or `double`
 */
impl<T: ops::Float> T<3> {
    /** DOC */
    int f() const { return 71; }

    /** DOC x */
    static int s([[maybe_unused]] const T *x) { return 72; }

    /** DOC */
    int calls() const {
        Self copy = *self;

        return copy.f();
    }

    /** DOC */
    int calls_name() const { return self.name(); }

    /** DOC */
    int calls_s() const { return Self::s(nullptr); }
}

/**
 * The name of three lanes.
 *
 * Type parameters:
 * - `T`: `float` or `double`
 */
impl<T: ops::Float> Named for T<3> {
    int name() const { return 73; }
    static int kind() { return 74; }
}

impl<T: ops::Float> Measure<T> for T<3> {
    T size() const { return (*self)[0]; }
    static int unit() { return 77; }
}

impl double<3> {
    /** DOC */
    int f() const { return 81; }

    /** DOC */
    int g() const { return Self::s(nullptr) + 10; }
}

impl Named for double<3> {
    int name() const { return 83; }
}

impl Measure<double> for double<3> {
    double size() const { return 86; }
}

/**
 * Two by two.
 *
 * Type parameters:
 * - `T`: `float` or `double`
 */
impl<T: ops::Float> T<2,2> {
    /** DOC */
    int f() const { return 91; }

    /** DOC x */
    static int s([[maybe_unused]] const T *x) { return 92; }

    /** DOC */
    int calls() const { return self.f(); }
}

/**
 * The name of two by two.
 *
 * Type parameters:
 * - `T`: `float` or `double`
 */
impl<T: ops::Float> Named for T<2,2> {
    int name() const { return 93; }
    static int kind() { return 94; }
}

impl Named for Box<short> {
    int name() const { return 103; }
}

/** DOC <T> x */
int vec_f<T: ops::Float>(const T<3> *x) { return x.f(); }

/** DOC <T> x */
int vec_name<T: ops::Float>(const T<3> *x) { return x.name(); }

/** DOC <T> x */
int mat_f<T: ops::Float>(const T<2,2> *x) { return x.f(); }

/**
 * A type with elements of type `E`.
 *
 * Type parameters:
 * - `E`: the type of an element
 *
 * Example:
 * ```cove
 * impl Elem<int> for Bag {}
 * ```
 */
trait Elem<E> {
    /** DOC x -> E */
    E first(int x) const;
}

/** A bag. */
struct Bag {
    int n;
}

impl Elem<int> for Bag {
    int first(int x) const { return self.n + x; }
}

/**
 * A keyed value.
 *
 * Type parameters:
 * - `K`: the key's type
 */
struct Keyed<K> {
    K key;
}

/** One keyed bag, with `BagKeyed::s`. */
typedef Keyed<Bag> BagKeyed;

impl<K: Elem<E>, E> Keyed<K> {
    /** DOC -> E */
    E f() const { return self.key.first(1); }

    /** DOC x -> E */
    static E s(const K *x) { return x.first(2); }

    /** DOC -> E */
    E calls() const { return self.f(); }

    /** DOC -> E */
    E calls_size() const { return self.size(); }
}

impl<K: Elem<E>, E> Measure<E> for Keyed<K> {
    E size() const { return self.key.first(6); }
    static int unit() { return 177; }
}

/** DOC <K, E> x -> E */
E keyed_f<K: Elem<E>, E>(const Keyed<K> *x) { return x.f(); }

/** DOC <K, E> x -> E */
E keyed_size<K: Elem<E>, E>(const Keyed<K> *x) { return x.size(); }
COVE

# Each function's doc comment in the layout the API reference checks: `DOC x` for one that takes `x`, `-> T` for one
# that returns a `T`, else an `int`, and `DOC <T>` for one with a type parameter `T`.
returns='\1 * Returns:\n\1 * - `\2`: it\n\1 *\n\1 * Cost:\n\1 * O(1).\n\1 */'
sed -i -e 's|/\*\* DOC\( <.*>\)\?\( x\)\? \*/$|/** DOC\1\2 -> int */|' \
    -e "s|^\( *\)/\*\* DOC -> \([a-zA-Z]*\) \*/$|\1/**\n\1 * A value.\n\1 *\n$returns|" \
    -e "s|^\( *\)/\*\* DOC\( <.*>\)\? x -> \([a-zA-Z]*\) \*/$|\1/**\n\1 * A value.\2\n\1 *\n\1 * Parameters:\n\1 * - \`x\`: anything\n\1 *\n${returns/'\2'/'\3'}|" "$grid"
types=' * A value.\n *\n * Type parameters:\n * - `\1`: any type'
sed -i -e "s|^ \* A value\. <\([^,]*\)>$|$types|" -e "s|^ \* A value\. <\(.*\), \(.*\)>$|$types\n * - \`\2\`: any type|" "$grid"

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
    grid::Vec3f vf = { 76, 0, 0 };
    grid::Vec3d vd = {};
    grid::Mat2d md = {};
    grid::Box<short> bs = { .v = 1 };
    io::printf("R1 C12 %d\nR1 C12 %d\nR1 C12 %d\n", vf.f(), vf.name(), (int)vf.size());
    io::printf("R1 C13 %d\nR1 C13 %d\nR1 C14 %d\nR1 C14 %d\n", vd.f(), vd.g(), vd.name(), (int)vd.size());
    io::printf("R1 C15 %d\nR1 C15 %d\nR1 C16 %d\nR1 C16 %d\n", md.f(), md.name(), bs.name(), bs.f());
    io::printf("R2 C12 %d\nR2 C14 %d\n", grid::Named::name(&vf), grid::Named::name(&vd));
    io::printf("R2 C15 %d\nR2 C16 %d\n", grid::Named::name(&md), grid::Named::name(&bs));
    io::printf("R2a C12 %d\n", (int)grid::Measure<float>::size(&vf));
    io::printf("R2a C14 %d\n", (int)grid::Measure<double>::size(&vd));
    io::printf("R3 C12 %d\nR3 C12 %d\n", grid::Vec3f::s(nullptr), grid::Vec3f::kind());
    io::printf("R3 C13 %d\nR3 C14 %d\nR3 C14 %d\n", grid::Vec3d::s(nullptr), grid::Vec3d::kind(), grid::Vec3d::unit());
    io::printf("R3 C15 %d\nR3 C15 %d\n", grid::Mat2d::s(nullptr), grid::Mat2d::kind());
    io::printf("R3 C16 %d\n", grid::Box<short>::kind());
    io::printf("R4 C12 %d\nR4 C14 %d\n", grid::Vec3f::grid::Named::kind(), grid::Vec3d::grid::Named::kind());
    io::printf("R4 C14 %d\nR4 C15 %d\n", grid::Vec3d::grid::Measure::unit(), grid::Mat2d::grid::Named::kind());
    io::printf("R4 C16 %d\n", grid::Box<short>::grid::Named::kind());
    io::printf("R5 C12 %d\nR5 C12 %d\n", grid::named_of(&vf), (int)grid::measure_of(&vf));
    io::printf("R5 C14 %d\nR5 C14 %d\n", grid::named_of(&vd), (int)grid::measure_of(&vd));
    io::printf("R5 C15 %d\nR5 C16 %d\nR6 C16 %d\n", grid::named_of(&md), grid::named_of(&bs), (bs + bs).tag);
    io::printf("R7 C12 %d\nR7 C12 %d\nR7 C12 %d\n", vf.calls(), vf.calls_name(), vf.calls_s());
    io::printf("R7 C13 %d\nR7 C13 %d\nR7 C14 %d\n", vd.calls(), vd.calls_s(), vd.calls_name());
    io::printf("R7 C15 %d\nR7 C16 %d\n", md.calls(), bs.calls_name());
    io::printf("R11 C12 %d\nR11 C13 %d\n", grid::vec_f(&vf), grid::vec_f(&vd));
    io::printf("R11 C14 %d\nR11 C15 %d\n", grid::vec_name(&vd), grid::mat_f(&md));
    grid::Keyed<grid::Bag> bk = {.key = {.n = 170}};
    io::printf("R1 C17 %d\nR1 C18 %d\n", bk.f(), bk.size());
    io::printf("R2 C18 %d\nR2a C18 %d\n", grid::Measure::size(&bk), grid::Measure<int>::size(&bk));
    io::printf("R3 C17 %d\nR3 C17 %d\n", grid::Keyed<grid::Bag>::s(&bk.key), grid::BagKeyed::s(&bk.key));
    io::printf("R3 C18 %d\nR4 C18 %d\n", grid::Keyed<grid::Bag>::unit(), grid::Keyed<grid::Bag>::grid::Measure::unit());
    io::printf("R5 C18 %d\nR7 C17 %d\nR7 C18 %d\n", grid::measure_of(&bk), bk.calls(), bk.calls_size());
    io::printf("R11 C17 %d\nR11 C18 %d\n", grid::keyed_f(&bk), grid::keyed_size(&bk));
    io::printf("R1 C4 %d\n", bc.local());

    return 0;
}

static T local_measure<X: grid::Measure<T>, T>(const X *x) {
    return x.size();
}

trait Local {
    int local() const;
}

impl Local for grid::CharBox {
    int local() const { return 111; }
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

static int vec3f([[maybe_unused]] const grid::Vec3f *v) { return 99; }
static int vec3d([[maybe_unused]] const grid::Vec3d *v) { return 99; }
static int mat2d([[maybe_unused]] const grid::Mat2d *m) { return 99; }
static int box_short([[maybe_unused]] const grid::Box<short> *b) { return 99; }
static int kind99(void) { return 99; }

[[test]] void r8_c12() {
    grid::Vec3f vf = {};
    test::mock(grid::Vec3f::f, vec3f);
    test::equal<int>(vf.f(), 99);
    test::equal<int>(vf.calls(), 99);
    test::equal<int>(vf.name(), 73);
}

[[test]] void r8_c13() {
    grid::Vec3f vf = {};
    grid::Vec3d vd = {};
    test::mock(grid::Vec3d::f, vec3d);
    test::equal<int>(vd.f(), 99);
    test::equal<int>(vd.calls(), 99);
    test::equal<int>(vf.f(), 71);
}

[[test]] void r8_c14() {
    grid::Vec3d vd = {};
    test::mock(grid::Vec3d::grid::Named::kind, kind99);
    test::equal<int>(grid::Vec3d::kind(), 99);
    test::equal<int>(grid::Vec3f::kind(), 74);
    test::mock(grid::Vec3d::grid::Named::name, vec3d);
    test::equal<int>(vd.name(), 99);
    test::equal<int>(vd.calls_name(), 99);
}

[[test]] void r8_c15() {
    grid::Mat2d md = {};
    test::mock(grid::Mat2d::f, mat2d);
    test::equal<int>(md.f(), 99);
    test::equal<int>(md.calls(), 99);
}

[[test]] void r8_c16() {
    grid::Box<short> bs = { .v = 1 };
    test::mock(grid::Box<short>::grid::Named::kind, kind99);
    test::equal<int>(grid::Box<short>::kind(), 99);
    test::equal<int>(grid::Box<long>::kind(), 34);
    test::mock(grid::Box<short>::grid::Named::name, box_short);
    test::equal<int>(bs.calls_name(), 99);
}

static int keyed_bag([[maybe_unused]] const grid::Keyed<grid::Bag> *k) { return 99; }

[[test]] void r8_c17() {
    grid::Keyed<grid::Bag> bk = {.key = {.n = 170}};
    test::mock(grid::Keyed<grid::Bag>::f, keyed_bag);
    test::equal<int>(bk.calls(), 99);
    test::equal<int>(bk.size(), 176);
}

[[test]] void r8_c18() {
    grid::Keyed<grid::Bag> bk = {.key = {.n = 170}};
    test::mock(grid::Keyed<grid::Bag>::grid::Measure::size, keyed_bag);
    test::equal<int>(bk.calls_size(), 99);
    test::equal<int>(bk.f(), 171);
}
COVE

# The grid, one line per cell: row, column, kind of check and the expected text. R1 to R7 are calls whose value
# main.cove prints, R8 mocks, R9 the editor index, R10 the API reference. `run` is a line of `cove run`; `test` a test
# `cove test` passes; `index` a line of `cove check --index`, tabs as `|`, GRID for grid.cove's path, and for a
# `member` line the place of its `dot` in main.cove for its type number; `noindex` the start of a line that must be absent;
# `query` an answer of `cove query def`, the subject first, GRID for grid.cove's path; `api` a line of the API
# reference's page of grid; `names` a line of the names file, its first three fields, tabs as `|`, and `nonames` the
# start of a line that must be absent; `none` why a cell is empty. R11 calls a family's function, or a bound-decided
# impl's, from a generic function, R12 the names file.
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
R9 C1 index member|17:61|f|method|GRID|97|9|int (const struct Point *)|0|1||1|
R9 C1 index static|source/main.cove|22|46|s|GRID|111|16|int (int)|1
R9 C2 index member|17:61|name|method|GRID|115|9|int (const struct Point *)|0|1||1|
R9 C2 index static|source/main.cove|22|65|kind|GRID|116|16|int (void)|1
R9 C3 index static|source/main.cove|23|46|s|GRID|163|16|int (const long *)|1
R9 C3 index member|17:69|f|method|GRID|149|9|int (const struct Box<long> *)|0|1||1|
R9 C4 index static|source/main.cove|23|73|s|GRID|240|16|int (const char *)|1
R9 C4 noindex static|source/main.cove|23|73|s|GRID|163|
R9 C4 index member|17:77|f|method|GRID|226|9|int (const struct Box<char> *)|0|1||1|
R9 C4 index member|17:77|name|method|GRID|244|9|int (const struct Box<char> *)|0|1||1|
R9 C4 index member|17:77|calls|method|GRID|174|9|int (const struct Box<char> *)|0|1||1|
R9 C5 index static|source/main.cove|24|46|s|GRID|163|16|int (const int *)|1
R9 C5 index member|17:85|g|method|GRID|270|9|int (const struct Box<int> *)|0|1||1|
R9 C5 index member|17:85|f|method|GRID|149|9|int (const struct Box<int> *)|0|1||1|
R9 C6 index member|18:59|own|method|source/main.cove|7|9|int (const struct node *)|0|1||1|
R9 C6 index member|18:59|f|method|source/opaque.cove|5|9|int (const struct node *)|0|1||1|
R9 C6 index member|18:59|name|method|source/opaque.cove|10|9|int (const struct node *)|0|1||1|
R9 C6 index static|source/main.cove|24|64|s|source/opaque.cove|6|16|int (int)|1
R9 C6 index static|source/main.cove|24|64|kind|source/opaque.cove|11|16|int (void)|1
R9 C6 query CNode::s source/opaque.cove:6:16: function struct node::s: static int s(int x) { return x + 62; }
R10 C1 api Impls: [`impl Point`](#impl-Point), [`impl Named for Point`](#impl-Named-for-Point), [`impl Measure<long> for Point`](#impl-Measure-long-for-Point), [`impl ops::Add for Point`](#impl-ops.Add-for-Point).
R10 C2 none the same entry as C1's
R10 C3 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> Measure<T> for Box<T>`](#impl-T-Measure-T-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox), [`impl Named for Box<short>`](#impl-Named-for-Box-short).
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
R9 C7 index member|17:61|size|method|GRID|120|10|long (const struct Point *)|0|1||1|
R9 C7 index static|source/main.cove|22|46|unit|GRID|121|16|int (void)|1
R9 C8 index member|17:69|size|method|GRID|205|7|long (const struct Box<long> *)|0|1||1|
R9 C8 index static|source/main.cove|23|46|unit|GRID|206|16|int (void)|1
R9 C9 index member|17:77|size|method|GRID|249|10|char (const struct Box<char> *)|0|1||1|
R9 C9 index static|source/main.cove|23|73|unit|GRID|250|16|int (void)|1
R9 C10 index member|17:85|size|method|GRID|274|9|int (const struct Box<int> *)|0|1||1|
R9 C10 index static|source/main.cove|24|46|unit|GRID|275|16|int (void)|1
R9 C11 index member|18:59|size|method|source/opaque.cove|15|9|int (const struct node *)|0|1||1|
R9 C11 index static|source/main.cove|24|64|unit|source/opaque.cove|16|16|int (void)|1
R9b C7 index decl|GRID|63|15|1|typeParameter|GRID|63|15|||
R9b C7 index span|GRID|63|7|63|63|85|1|17
R9b C7 index block|GRID|63|1|85|1|generic
R9b C7 index member|93:13|size|method|GRID|73|7|T (const X *)|1|0||1|
R10 C7 api Impls: [`impl Point`](#impl-Point), [`impl Named for Point`](#impl-Named-for-Point), [`impl Measure<long> for Point`](#impl-Measure-long-for-Point), [`impl ops::Add for Point`](#impl-ops.Add-for-Point).
R10 C7 api trait Measure<T>
R10 C8 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> Measure<T> for Box<T>`](#impl-T-Measure-T-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox), [`impl Named for Box<short>`](#impl-Named-for-Box-short).
R10 C9 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl Box<char>`](#impl-Box-char), [`impl Named for Box<char>`](#impl-Named-for-Box-char), [`impl Measure<char> for Box<char>`](#impl-Measure-char-for-Box-char), [`impl ops::Add for Box<char>`](#impl-ops.Add-for-Box-char).
R10 C10 api Impls: [`impl<T> Box<T>`](#impl-T-Box-T), [`impl<T> Named for Box<T>`](#impl-T-Named-for-Box-T), [`impl<T> ops::Add for Box<T>`](#impl-T-ops.Add-for-Box-T), [`impl IntBox`](#impl-IntBox), [`impl Measure<int> for IntBox`](#impl-Measure-int-for-IntBox).
R10 C11 none the API reference documents only lib/
R1 C4 run R1 C4 111
R1 C12 run R1 C12 71
R1 C12 run R1 C12 73
R1 C12 run R1 C12 76
R1 C13 run R1 C13 81
R1 C13 run R1 C13 82
R1 C14 run R1 C14 83
R1 C14 run R1 C14 86
R1 C15 run R1 C15 91
R1 C15 run R1 C15 93
R1 C16 run R1 C16 103
R1 C16 run R1 C16 31
R2 C12 run R2 C12 73
R2 C13 none an inherent impl has no trait
R2 C14 run R2 C14 83
R2 C15 run R2 C15 93
R2 C16 run R2 C16 103
R2a C12 run R2a C12 76
R2a C13 none an inherent impl has no trait
R2a C14 run R2a C14 86
R2a C15 none no trait with arguments
R2a C16 none no trait with arguments
R3 C12 run R3 C12 72
R3 C12 run R3 C12 74
R3 C13 run R3 C13 72
R3 C14 run R3 C14 74
R3 C14 run R3 C14 77
R3 C15 run R3 C15 92
R3 C15 run R3 C15 94
R3 C16 run R3 C16 34
R4 C12 run R4 C12 74
R4 C13 none an inherent impl has no trait
R4 C14 run R4 C14 74
R4 C14 run R4 C14 77
R4 C15 run R4 C15 94
R4 C16 run R4 C16 34
R5 C12 run R5 C12 73
R5 C12 run R5 C12 76
R5 C13 none an inherent impl has no trait
R5 C14 run R5 C14 83
R5 C14 run R5 C14 86
R5 C15 run R5 C15 93
R5 C16 run R5 C16 103
R6 C12 none C defines a vector's operators
R6 C13 none likewise
R6 C14 none likewise
R6 C15 none C defines a matrix's operators
R6 C16 run R6 C16 35
R7 C12 run R7 C12 71
R7 C12 run R7 C12 73
R7 C12 run R7 C12 72
R7 C13 run R7 C13 81
R7 C13 run R7 C13 72
R7 C14 run R7 C14 83
R7 C15 run R7 C15 91
R7 C16 run R7 C16 103
R8 C12 test main_test::r8_c12
R8 C13 test main_test::r8_c13
R8 C14 test main_test::r8_c14
R8 C15 test main_test::r8_c15
R8 C16 test main_test::r8_c16
R11 C12 run R11 C12 71
R11 C13 run R11 C13 81
R11 C14 run R11 C14 83
R11 C15 run R11 C15 91
R11 C16 none no family
R9 C12 index member|58:55|f|method|GRID|355|9|int (const float<3> *)|0|1||1|
R9 C12 index static|source/main.cove|65|48|s|GRID|369|16|int (const float *)|1
R9 C12 index alias|GRID|355|9|GRID|331|18|Vec3f|1
R9 C13 index member|59:66|f|method|GRID|435|9|int (const double<3> *)|0|1||1|
R9 C13 index static|source/main.cove|66|59|s|GRID|369|16|int (const double *)|1
R9 C13 noindex alias|GRID|355|9|GRID|334|
R9 C14 index member|59:82|name|method|GRID|450|9|int (const double<3> *)|0|1||1|
R9 C14 index static|source/main.cove|66|84|kind|GRID|417|16|int (void)|1
R9 C14 index alias|GRID|417|16||0|0|double<3>::Named|1
R9 C14 query grid::double<3>::Named::kind GRID:417:16: function T<3>::Named::kind: static int kind() { return 74; }
R9 C15 index member|60:66|f|method|GRID|473|9|int (const double<2,2> *)|0|1||1|
R9 C16 index static|source/main.cove|68|37|kind|GRID|201|16|int (void)|1
R10 C12 api Impls: [`impl<T: ops::Float> T<3>`](#impl-T-ops.Float-T-3), [`impl<T: ops::Float> Named for T<3>`](#impl-T-ops.Float-Named-for-T-3), [`impl<T: ops::Float> Measure<T> for T<3>`](#impl-T-ops.Float-Measure-T-for-T-3).
R10 C13 api Impls: [`impl<T: ops::Float> T<3>`](#impl-T-ops.Float-T-3), [`impl<T: ops::Float> Named for T<3>`](#impl-T-ops.Float-Named-for-T-3), [`impl<T: ops::Float> Measure<T> for T<3>`](#impl-T-ops.Float-Measure-T-for-T-3), [`impl double<3>`](#impl-double-3), [`impl Named for double<3>`](#impl-Named-for-double-3), [`impl Measure<double> for double<3>`](#impl-Measure-double-for-double-3).
R10 C14 none the same line as C13's
R10 C15 api Impls: [`impl<T: ops::Float> T<2,2>`](#impl-T-ops.Float-T-2-2), [`impl<T: ops::Float> Named for T<2,2>`](#impl-T-ops.Float-Named-for-T-2-2).
R10 C16 none R10 C3 and C8 list it
R12 C12 names function|grid__T_x3__f__float|grid::float<3>::f
R12 C12 names function|grid__T_x3__grid__Named__name__float|grid::float<3>::Named::name
R12 C13 names function|grid__double_x3__f|grid::double<3>::f
R12 C13 nonames function|grid__T_x3__f__double|
R12 C14 names function|grid__T_x3__grid__Named__kind__double|grid::double<3>::Named::kind
R12 C15 names function|grid__T_x2x2__f__double|grid::double<2,2>::f
R12 C16 names function|grid__Box__grid__Named__kind__short|grid::Box<short>::Named::kind
R1 C17 run R1 C17 171
R1 C18 run R1 C18 176
R2 C17 none an inherent impl has no trait
R2 C18 run R2 C18 176
R2a C17 none an inherent impl has no trait
R2a C18 run R2a C18 176
R3 C17 run R3 C17 172
R3 C18 run R3 C18 177
R4 C17 none an inherent impl has no trait
R4 C18 run R4 C18 177
R5 C17 none an inherent impl has no trait
R5 C18 run R5 C18 176
R6 C17 none no operator trait
R6 C18 none std::ops' traits take no type arguments
R7 C17 run R7 C17 171
R7 C18 run R7 C18 176
R8 C17 test main_test::r8_c17
R8 C18 test main_test::r8_c18
R9 C17 index member|81:44|f|method|GRID|626|7|int (const struct Keyed<struct Bag> *)|0|1||1|
R9 C17 index static|source/main.cove|83|48|s|GRID|640|14|int (const struct Bag *)|1
R9 C17 index static|source/main.cove|83|84|s|GRID|640|14|int (const struct Bag *)|1
R9 C18 index member|81:52|size|method|GRID|666|7|int (const struct Keyed<struct Bag> *)|0|1||1|
R10 C17 api Impls: [`impl<K: Elem<E>, E> Keyed<K>`](#impl-K-Elem-E-E-Keyed-K), [`impl<K: Elem<E>, E> Measure<E> for Keyed<K>`](#impl-K-Elem-E-E-Measure-E-for-Keyed-K).
R10 C18 none the same line as C17's
R11 C17 run R11 C17 171
R11 C18 run R11 C18 176
R12 C17 names function|grid__Keyed__f__grid__Bag__int|grid::Keyed<struct Bag>::f
R12 C18 names function|grid__Keyed__grid__Measure__size__grid__Bag__int|grid::Keyed<struct Bag>::Measure::size
CELLS
)

export COVE_PATH=$root/lib
ran=$("$COVE" run)
names=$(cut -f1-3 build/debug/app.cove-names | tr '\t' '|')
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
        query) prints "$(sed "s|^GRID|$grid|" <<<"${text#* }")" "$COVE" query def "${text%% *}" source/main.cove ;;
        api) grep -qxF "$text" "$page" ;;
        names) grep -qxF "$text" <<<"$names" ;;
        nonames) ! grep -qF "$text" <<<"$names" ;;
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

# An impl on a family of vector or matrix types and an own impl that hides its functions one by one (spec 8.6); these
# errors stop the build, so each is checked alone.
family() {
    printf 'import std::io;\nimport std::ops;\n\ntrait Named {\n    int name() const;\n}\n\n' >other/main.cove
    printf 'trait Measure<T> {\n    T size() const;\n    static int unit();\n}\n\nstruct Box<T> {\n    T v;\n}\n\n%s\n' "$1" >>other/main.cove
}
form="an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or 'impl<T: ops::Float> T<3,3>'"
form+=": one type parameter, as the unqualified lane type, and no pointer (spec 8.6)"
family 'impl<T: ops::Float, U> T<3> {}'
fails "$form" "$COVE" check other/main.cove
family 'impl<T: ops::Float> const T<3> {}'
fails "$form" "$COVE" check other/main.cove
family 'impl<T: ops::Float> T<3> * {}'
fails "$form" "$COVE" check other/main.cove
family 'impl<T> T<4> {}'
fails "not 'T'; a type parameter is one only with the bound 'ops::Float' (spec 7.11)" "$COVE" check other/main.cove
family 'impl<T: ops::Float> T<5> {}'
fails "so 'T<5>' does not fit; a 'T' bounded by 'ops::Float' counts as 'double', 8 bytes (spec 7.11)" "$COVE" check \
    other/main.cove
family $'impl<T: ops::Float> T<3> {\n    int f() const { return 1; }\n}\n\nimpl<U: ops::Float> U<3> {\n    int f() const { return 2; }\n}'
fails "'T<3>' already has a function named 'f' (spec 3.2)" "$COVE" check other/main.cove
family $'impl<T: ops::Float> Named for T<3> {\n    int name() const { return 1; }\n}\n\nimpl<T: ops::Float> Named for T<3> {\n    int name() const { return 1; }\n}'
fails "'T<3>' already implements trait 'Named' (spec 3.3)" "$COVE" check other/main.cove
family $'impl<T: ops::Float> T<3> {\n    int f() const { return 1; }\n}\n\nimpl double<3> {\n    long f() const { return 2; }\n}'
fails "'f' for 'double<3>' must have the signature of the generic impl's 'f': 'int (const double<3> *)' (spec 8.6)" \
    "$COVE" check other/main.cove
measure_fn=$'    T size() const { return 1; }\n    static int unit() { return 1; }\n}'
family $'impl<T: ops::Float> Measure<T> for T<3> {\n'"$measure_fn"$'\n\nimpl Measure<int> for double<3> {\n    int size() const { return 2; }\n    static int unit() { return 2; }\n}'
fails "'double<3>' implements 'Measure<int>', but the generic impl whose functions it hides gives 'Measure<double>'" \
    "$COVE" check other/main.cove
family $'trait Extra {}\n\nimpl<T: ops::Float + Extra> Measure<T> for T<3> {\n'"$measure_fn"$'\n\nimpl Measure<float> for float<3> {\n    float size() const { return 2; }\n}'
fails "impl of trait 'Measure' for 'float<3>' is missing 'unit', which the generic impl of 'Measure' would give, but its \
bounds do not hold for 'float<3>' (spec 3.3, 8.6)" "$COVE" check other/main.cove
family $'impl<T: ops::Float> ops::Add for T<3> {\n    Self add([[maybe_unused]] const Self *o) const { return *self; }\n}'
fails "'T<3>' takes no impl of 'Add' from std::ops: C defines its operators (spec 3.8, 8.8)" "$COVE" check other/main.cove
family $'impl<T: ops::Float> T<4> {\n    int f() const { return 1; }\n}\n\nint main() {\n    int<4> i = {};\n\n    return i.f();\n}'
fails "'int<4>' has no method named 'f' (spec 3.8)" "$COVE" check other/main.cove
family $'impl<T> Named for Box<T> {\n    int name() const { return 1; }\n}\n\nimpl Named for Box<int> {}\n\nint main() {\n    Box<int> b = {};\n    io::printf("%d\\n", b.name());\n\n    return 0;\n}'
prints 1 "$COVE" run other/main.cove

# An impl's parameters after its struct's, which its bounds decide (spec 8.6): at the head, and at each use whose type
# does not decide them; these errors stop the build, so each is checked alone.
decided() {
    printf 'import std::io;\nimport std::ops;\n\ntrait Elem<E> {\n    E first() const;\n}\n\n' >other/main.cove
    printf 'struct Bag {\n    int n;\n}\n\nimpl Elem<int> for Bag {\n    int first() const { return self.n; }\n}\n\n' \
        >>other/main.cove
    printf 'struct Word {\n    char c;\n}\n\nimpl Elem<char> for Word {\n    char first() const { return self.c; }\n}\n\n' \
        >>other/main.cove
    printf 'struct Plain {\n    int x;\n}\n\nstruct Keyed<K> {\n    K key;\n}\n\nstruct Pair<A, B> {\n    A a;\n    B b;\n}\n\n' \
        >>other/main.cove
    printf '%s\n' "$1" >>other/main.cove
}
head_error="of the impl is not a parameter of 'Keyed', and no bound decides it from them (spec 8.6)"
decided 'impl<K, E> Keyed<K> {}'
fails "main.cove:37:9: error: type parameter 'E' $head_error" "$COVE" check other/main.cove
decided 'impl<K: Elem<E>, E, F> Keyed<K> {}'
fails "main.cove:37:21: error: type parameter 'F' $head_error" "$COVE" check other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
decided 'impl<K, A: Elem<B>, B: Elem<A>> Keyed<K> {}'
fails "main.cove:37:9: error: type parameter 'A' $head_error" "$COVE" check other/main.cove
[[ $stderr == *"main.cove:37:21: error: type parameter 'B' $head_error"* ]]
decided 'impl<E, K: Elem<E>> Keyed<K> {}'
fails "is written 'impl<K> Keyed<K>', with the struct's type parameters in order and after them only parameters their \
bounds decide, or names one instance, as in 'impl Keyed<int>' (spec 8.6)" "$COVE" check other/main.cove
static_fn=$'impl<K: Elem<E>, E> Keyed<K> {\n    static E s(const K *k) { return k.first(); }\n}'
decided "$static_fn"$'\n\nint main() {\n    Plain q = {};\n\n    return Keyed<Plain>::s(&q);\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::s' for 'struct Keyed<struct Plain>': 'struct Plain', \
the type of 'K', does not implement trait 'Elem' (spec 8.6)" "$COVE" check other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
decided $'impl<K: Elem<E *>, E> Keyed<K> {\n    int f() const { return 1; }\n}\n\nint main() {\n    Keyed<Bag> k = {};\n\n    return k.f();\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Bag>': 'struct Bag', the \
type of 'K', implements 'Elem<int>', which does not match 'Elem<E *>' (spec 8.6)" "$COVE" check other/main.cove
decided $'impl<A: Elem<E>, B: Elem<E>, E> Pair<A, B> {\n    int f() const { return 1; }\n}\n\nint main() {\n    Pair<Bag, Word> x = {};\n\n    return x.f();\n}'
fails "'struct Word' does not satisfy the bound 'Elem<int>' of type parameter 'B' of 'Pair::f': it implements \
'Elem<char>' (spec 8.7)" "$COVE" check other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
point=$'struct Point {\n    int x;\n}\n\nstruct Pt {\n    int x;\n}\n\nimpl Elem<Point> for Pt {\n    Point first() const { return (Point){}; }\n}'
decided "$point"$'\n\nimpl<K: Elem<E>, E: ops::Ord> Keyed<K> {\n    int f() const { return 1; }\n}\n\nint main() {\n    Keyed<Pt> x = {};\n\n    return x.f();\n}'
fails "'struct Point' does not satisfy the bound 'Ord' of type parameter 'E' of 'Keyed::f' (spec 8.7)" "$COVE" check \
    other/main.cove
add_fn=$'impl<K: Elem<E>, E> ops::Add for Keyed<K> {\n    Self add([[maybe_unused]] const Self *o) const { return *self; }\n}'
decided "$add_fn"$'\n\nint main() {\n    Keyed<Plain> a = {};\n    Keyed<Plain> b = (a + a);\n\n    return b.key.x;\n}'
fails "'+' on 'struct Keyed<struct Plain>' needs an impl of 'Add' from std::ops that applies to it (spec 8.8)" "$COVE" \
    check other/main.cove
generic_f=$'impl<K: Elem<E>, E> Keyed<K> {\n    E f() const { return self.key.first(); }\n}'
decided "$generic_f"$'\n\nimpl Keyed<Plain> {\n    int f() const { return 9; }\n}\n\nint main() {\n    Keyed<Plain> k = {};\n    io::printf("%d\\n", k.f());\n\n    return 0;\n}'
prints 9 "$COVE" run other/main.cove
decided "$generic_f"$'\n\nimpl Keyed<Bag> {\n    long f() const { return 9; }\n}'
fails "'f' for 'struct Keyed<struct Bag>' must have the signature of the generic impl's 'f': 'int (const struct \
Keyed<struct Bag> *)' (spec 8.6)" "$COVE" check other/main.cove

# Completion offers no function of an impl that does not decide its parameters for the type (spec 8.6).
decided "$generic_f"$'\n\nint main() {\n    Keyed<Plain> p = {};\n\n    return p.key.x;\n}'
(cd other && "$COVE" check --index main.cove) | tr '\t' '|' >other/index.txt
number=$(grep -oP '^dot\|[^|]*main.cove\|44\|13\|\K\d+$' other/index.txt)
grep -q "^member|$number|key|" other/index.txt
! grep -q "^member|$number|f|" other/index.txt

# A decided type whose impl's bounds ask that same impl again, or ask ever larger types, decides nothing and the impl
# does not apply, for the reason given (spec 8.6); a type parameter decides only through a bound naming the trait.
cycle=$'impl Elem<Keyed<Plain>> for Plain {\n    Keyed<Plain> first() const { return (Keyed<Plain>){}; }\n}'
decided "$cycle"$'\n\ntrait Measure<M> {\n    M size() const;\n}\n\nimpl<K: Elem<E>, E: Measure<M>, M> Measure<M> for Keyed<K> {\n    M size() const { return self.key.first().size(); }\n}\n\nint main() {\n    Keyed<Plain> k = {};\n\n    return (int)k.size();\n}'
fails "cannot decide type parameter 'M' of the impl of 'Keyed::Measure::size' for 'struct Keyed<struct Plain>': whether \
'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.6)" "$COVE" check other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
named=$'trait Named {\n    int name() const;\n}\n\nimpl<K: Elem<E>, E: Named> Named for Keyed<K> {\n    int name() const { return 1; }\n}'
decided "$cycle"$'\n\n'"$named"$'\n\nint main() {\n    Keyed<Plain> k = {};\n\n    return k.name();\n}'
fails "'struct Keyed<struct Plain>' does not satisfy the bound 'Named' of type parameter 'E' of 'Keyed::Named::name': \
whether 'struct Keyed<struct Plain>' implements trait 'Named' depends on itself (spec 8.7)" "$COVE" check other/main.cove
grow=$'impl<K> Elem<Keyed<Keyed<Keyed<K>>>> for Keyed<K> {\n    Keyed<Keyed<Keyed<K>>> first() const { return (Keyed<Keyed<Keyed<K>>>){}; }\n}'
decided "$grow"$'\n\n'"$named"$'\n\nint main() {\n    Keyed<Keyed<int>> k = {};\n\n    return k.name();\n}'
fails "'struct Keyed<struct Keyed<struct Keyed<int>>>' does not satisfy the bound 'Named' of type parameter 'E' of \
'Keyed::Named::name': an impl's parameter 'E', which trait 'Elem' decides, would nest more than 32 levels deep (spec \
8.7)" "$COVE" check other/main.cove
decided "$generic_f"$'\n\nint g<K>(const Keyed<K> *k) {\n    k.f();\n\n    return 0;\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<K>': 'K', the type of 'K', has no \
bound naming trait 'Elem' (spec 8.6)" "$COVE" check other/main.cove
# A type its bounds would decide that nests too deep for a type argument is left open, for the reason given (spec 8.5,
# 8.6); a type too deep for spec 8.5 that decides an impl's parameters gets spec 8.5's error, as one with none.
deep=int
for _ in $(seq 33); do deep="Keyed<$deep>"; done
decided $'impl<K> Elem<'"$deep"$'> for Keyed<K> {\n    '"$deep"$' first() const { return ('"$deep"$'){}; }\n}\n\n'"$generic_f"$'\n\nint main() {\n    Keyed<Keyed<int>> k = {};\n    k.f();\n\n    return 0;\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Keyed<int>>': an impl's \
parameter 'E', which trait 'Elem' decides, would nest more than 32 levels deep (spec 8.6)" "$COVE" check other/main.cove
size=$'trait Size {\n    int size() const;\n}\n\nimpl<T> Size for Keyed<T> {\n    int size() const { return 1; }\n}'
use_size=$'int use<T: Size>(const T *t) {\n    return t.size();\n}'
decided "$size"$'\n\n'"$use_size"$'\n\nint main() {\n    '"$deep"$' k = {};\n\n    return use(&k);\n}'
fails "instantiating 'use' does not end: its type arguments nest more than 32 levels deep (spec 8.5)" "$COVE" check \
    other/main.cove
[ "$(grep -c 'error:' <<<"$stderr")" = 1 ]
elem_int=$'impl<K> Elem<int> for Keyed<K> {\n    int first() const { return 1; }\n}'
decided_size=$'trait Size {\n    int size() const;\n}\n\nimpl<K: Elem<E>, E> Size for Keyed<K> {\n    int size() const { return 1; }\n}'
decided "$elem_int"$'\n\n'"$decided_size"$'\n\n'"$use_size"$'\n\nint main() {\n    Keyed<'"$deep"$'> k = {};\n\n    return use(&k);\n}'
fails "instantiating 'use' does not end: its type arguments nest more than 32 levels deep (spec 8.5)" "$COVE" check \
    other/main.cove
decided "$elem_int"$'\n\n'"$decided_size"$'\n\nint main() {\n    Keyed<'"$deep"$'> k = {};\n\n    return k.size();\n}'
fails "instantiating 'size' does not end: its type arguments nest more than 32 levels deep (spec 8.5)" "$COVE" check \
    other/main.cove
# A cut-off is the reason only of the parameter it leaves open: 'Alt' decides 'E' below, though 'Elem' would give it a
# type too deep, and 'F' stays open with no cut-off; then a mismatch leaves 'E' open where a cut-off leaves 'F'. A
# function's own parameters take no cut-off, and spec 8.5 reports a type too deep (spec 8.3, 8.6).
alt=$'trait Alt<A> {\n    A alt() const;\n}'
deep_elem=$'struct Deep {\n    int n;\n}\n\nimpl Elem<'"$deep"$'> for Deep {\n    '"$deep"$' first() const { return ('"$deep"$'){}; }\n}'
deep_named=$'trait Named {\n    int name() const;\n}\n\nimpl<K: Elem<E> + Alt<E> + Ffor<F>, E, F> Named for Keyed<K> {\n    int name() const { return 1; }\n}'
decided "$alt"$'\n\ntrait Ffor<F> {\n    F ff() const;\n}\n\n'"$deep_elem"$'\n\nimpl Alt<int> for Deep {\n    int alt() const { return 1; }\n}\n\n'"$deep_named"$'\n\nint use<T: Named>(const T *t) {\n    return t.name();\n}\n\nint main() {\n    Keyed<Deep> k = {};\n\n    return use(&k);\n}'
fails "main.cove:72:12: error: 'struct Keyed<struct Deep>' does not satisfy the bound 'Named' of type parameter 'T' of \
'use' (spec 8.7)" "$COVE" check other/main.cove
spelled=int
for _ in $(seq 33); do spelled="struct Keyed<$spelled>"; done
decided $'trait Pick<A, B> {\n    A pick() const;\n}\n\nimpl Pick<int, '"$deep"$'> for Bag {\n    int pick() const { return 1; }\n}\n\nimpl<K: Pick<E *, F>, E, F> Keyed<K> {\n    int f() const { return 1; }\n}\n\nint main() {\n    Keyed<Bag> k = {};\n\n    return k.f();\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Bag>': 'struct Bag', the type \
of 'K', implements 'Pick<int, $spelled>', which does not match 'Pick<E *, F>' (spec 8.6)" "$COVE" check other/main.cove
decided "$deep_elem"$'\n\nint pick<K: Elem<E>, E>([[maybe_unused]] const K *k) {\n    return 1;\n}\n\nint main() {\n    Deep d = {};\n\n    return pick(&d);\n}'
fails "instantiating 'pick' does not end: its type arguments nest more than 32 levels deep (spec 8.5)" "$COVE" check \
    other/main.cove
# The use error names the parameter where deciding stopped, one a decided parameter's bound names, not one left open
# only because a parameter after it is (spec 8.6).
transitive=$'impl<K: Elem<E>, F, E: Alt<F>> Keyed<K> {\n    int f() const { return 1; }\n}'
decided "$alt"$'\n\n'"$deep_elem"$'\n\n'"$transitive"$'\n\nint main() {\n    Keyed<Deep> k = {};\n\n    return k.f();\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Deep>': an impl's parameter \
'E', which trait 'Elem' decides, would nest more than 32 levels deep (spec 8.6)" "$COVE" check other/main.cove
decided "$alt"$'\n\n'"${transitive/Elem<E>/Elem<E *>}"$'\n\nint main() {\n    Keyed<Bag> k = {};\n\n    return k.f();\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Bag>': 'struct Bag', the type \
of 'K', implements 'Elem<int>', which does not match 'Elem<E *>' (spec 8.6)" "$COVE" check other/main.cove
# A decided type whose impl's own bounds do not hold for it has an impl that does not apply (spec 8.6).
decided "$alt"$'\n\nstruct Box<T> {\n    T t;\n}\n\nimpl<T: Alt<A>, A> Elem<A> for Box<T> {\n    A first() const { return self.t.alt(); }\n}\n\n'"$generic_f"$'\n\nint main() {\n    Keyed<Box<Plain>> k = {};\n\n    return k.f();\n}'
fails "cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Box<struct Plain>>': 'struct \
Box<struct Plain>', the type of 'K', has an impl of trait 'Elem' that does not apply to it (spec 8.6)" "$COVE" check \
    other/main.cove
# A chain of decided types that fails at its end asks each of its levels once, so 24 levels take no time.
chain=End
for _ in $(seq 24); do chain="S<$chain>"; done
inc=$'trait Inc<R> {\n    int inc() const;\n}\n\ntrait Next<T> {\n    int next() const;\n}\n\nstruct End {\n    int x;\n}\n\nstruct S<K> {\n    K k;\n}\n\nstruct W<C> {\n    C c;\n}\n\nimpl<K> Inc<W<K>> for S<K> {\n    int inc() const { return 0; }\n}'
decided "$inc"$'\n\nimpl<K: Inc<R>, R: Next<T>, T> Next<T> for W<K> {\n    int next() const { return 0; }\n}\n\nint main() {\n    W<'"$chain"$'> w = {};\n\n    return w.next();\n}'
fails "the type of 'R', has an impl of trait 'Next' that does not apply to it (spec 8.6)" timeout 20 "$COVE" check \
    other/main.cove
# A chain of decided types that stays within spec 8.5's nesting but is too long to follow, as a counter's, ends at 256
# questions in progress (spec 8.6).
counter=$'trait Inc<R> {\n    int inc() const;\n}\n\ntrait Wrapped<W> {\n    int wrapped() const;\n}\n\ntrait Next<S> {\n    int next() const;\n}\n\nstruct End {\n    int x;\n}\n\nstruct Bit0<K> {\n    K k;\n}\n\nstruct Bit1<K> {\n    K k;\n}\n\nstruct Wrap<C> {\n    C c;\n}\n\nimpl<K> Inc<Bit1<K>> for Bit0<K> {\n    int inc() const { return 0; }\n}\n\nimpl<K: Inc<R>, R> Inc<Bit0<R>> for Bit1<K> {\n    int inc() const { return 0; }\n}\n\nimpl<K> Wrapped<Wrap<Bit0<K>>> for Bit0<K> {\n    int wrapped() const { return 0; }\n}\n\nimpl<K> Wrapped<Wrap<Bit1<K>>> for Bit1<K> {\n    int wrapped() const { return 0; }\n}\n\nimpl<C: Inc<R>, R: Wrapped<W>, W: Next<S>, S> Next<S> for Wrap<C> {\n    int next() const { return 0; }\n}'
bits=End
for _ in $(seq 13); do bits="Bit0<$bits>"; done
decided "$counter"$'\n\nint main() {\n    Wrap<'"$bits"$'> w = {};\n\n    return w.next();\n}'
fails "implements trait 'Inc' needs more than 256 such questions at once (spec 8.6)" timeout 20 "$COVE" check \
    other/main.cove
# Each finished answer no cut-off touched is remembered, so a chain asking two questions per link, as a counter whose
# impls of 'Next' and 'Other' both ask the next value's, takes no time: to the counter's overflow at 5 and 7 bits, the
# most within 256 questions at once, and to spec 8.5's depth (spec 8.6).
other=$'trait Other<T> {\n    int other() const;\n}'
twin_bounds='impl<C: Inc<R>, R: Wrapped<W>, W: Next<S> + Other<T>, S, T>'
twin="${counter/'impl<C: Inc<R>, R: Wrapped<W>, W: Next<S>, S>'/$twin_bounds}"$'\n\n'"$twin_bounds"$' Other<T> for Wrap<C> {\n    int other() const { return 0; }\n}'
for width in 5 7; do
    bits=End
    zeros='struct End'
    rest=$zeros
    for _ in $(seq "$width"); do bits="Bit0<$bits>"; rest=$zeros; zeros="struct Bit0<$zeros>"; done
    decided "$other"$'\n\n'"$twin"$'\n\nint main() {\n    Wrap<'"$bits"$'> w = {};\n\n    return w.next();\n}'
    fails "cannot decide type parameter 'S' of the impl of 'Wrap::Next::next' for 'struct Wrap<$zeros>': 'struct \
Wrap<struct Bit1<$rest>>', the type of 'W', has an impl of trait 'Next' that does not apply to it (spec 8.6)" \
        timeout 20 "$COVE" check other/main.cove
done
twin_chain=$'trait Inc<R> {\n    int inc() const;\n}\n\ntrait Next<T> {\n    int next() const;\n}\n\ntrait Other<U> {\n    int other() const;\n}\n\nstruct End {\n    int x;\n}\n\nstruct S<K> {\n    K k;\n}\n\nstruct W<C> {\n    C c;\n}\n\nimpl<K> Inc<W<S<S<K>>>> for S<K> {\n    int inc() const { return 0; }\n}'
chain_bounds='impl<K: Inc<R>, R: Next<T> + Other<U>, T, U>'
decided "$twin_chain"$'\n\n'"$chain_bounds"$' Next<T> for W<K> {\n    int next() const { return 0; }\n}\n\n'"$chain_bounds"$' Other<U> for W<K> {\n    int other() const { return 0; }\n}\n\nint main() {\n    W<S<End>> w = {};\n\n    return w.next();\n}'
fails "cannot decide type parameter 'T' of the impl of 'W::Next::next' for 'struct W<struct S<struct End>>': an impl's \
parameter 'R', which trait 'Inc' decides, would nest more than 32 levels deep (spec 8.6)" timeout 20 "$COVE" check \
    other/main.cove
# A remembered answer is used only where asking afresh would not be cut off, so the answer of a use does not depend on
# what was asked before: the 9-bit counter's value 362 finishes within 256 questions, but value 212 reaches it at about
# 150 in progress and is cut off, as when asked alone (spec 8.6). Values are spelled least significant bit outermost,
# in 9 bits unless a second argument gives the width.
value() {
    local spelled=End bit
    for bit in $(seq $((${2:-9} - 1)) -1 0); do spelled="Bit$((($1 >> bit) & 1))<$spelled>"; done
    echo "$spelled"
}
decided "$counter"$'\n\nint main() {\n    Wrap<'"$(value 362)"$'> late = {};\n    Wrap<'"$(value 212)"$'> early = {};\n\n    return late.next() + early.next();\n}'
fails "has an impl of trait 'Next' that does not apply to it (spec 8.6)" timeout 20 "$COVE" check other/main.cove
early=$(grep 'error:' <<<"$stderr" | sed -n 2p)
[[ $early == *"main.cove:89:32: error: "*"implements trait 'Inc' needs more than 256 such questions at once (spec 8.6)" ]]
decided "$counter"$'\n\nint main() {\n    Wrap<'"$(value 212)"$'> early = {};\n\n    return early.next();\n}'
fails "implements trait 'Inc' needs more than 256 such questions at once (spec 8.6)" timeout 20 "$COVE" check \
    other/main.cove
[ "${early#*error: }" = "$(grep 'error:' <<<"$stderr" | sed 's/^[^ ]* error: //')" ]
# A remembered no gives its reason again: two uses of an unsatisfied bound get one error each, the same (spec 8.7).
named_fetch=$'int fetch<T: Named>(const T *t) {\n    return t.name();\n}'
decided "$named"$'\n\n'"$named_fetch"$'\n\nint main() {\n    Keyed<Plain> q = {};\n    fetch(&q);\n    fetch(&q);\n\n    return 0;\n}'
fails "'struct Keyed<struct Plain>' does not satisfy the bound 'Named' of type parameter 'T' of 'fetch' (spec 8.7)" \
    "$COVE" check other/main.cove
[ "$(grep 'error:' <<<"$stderr" | sed 's/^[^ ]* error: //' | uniq -c | awk '{ print $1 }')" = 2 ]
decided "$grow"$'\n\n'"$named"$'\n\n'"$named_fetch"$'\n\nint main() {\n    Keyed<Keyed<int>> k = {};\n    fetch(&k);\n    fetch(&k);\n\n    return 0;\n}'
fails "of 'fetch': an impl's parameter 'E', which trait 'Elem' decides, would nest more than 32 levels deep (spec 8.7)" \
    "$COVE" check other/main.cove
[ "$(grep 'error:' <<<"$stderr" | sed 's/^[^ ]* error: //' | uniq -c | awk '{ print $1 }')" = 2 ]
# A cut-off fails every question of whether a type implements a trait in progress, for its reason, so a chain is
# followed once: a wrapping counter whose impls of 'Next' and 'Other' both ask the next value's takes no time, at 4
# and 5 bits, and at 8 bits, wrapping or not, it ends at 256 questions in progress, as the one-question counter does
# (spec 8.6).
wrap=$'impl Inc<End> for End {\n    int inc() const { return 0; }\n}'
for width in 4 5 8; do
    zeros=End
    spelled='struct End'
    for _ in $(seq "$width"); do zeros="Bit0<$zeros>"; spelled="struct Bit0<$spelled>"; done
    one="${spelled/Bit0/Bit1}"
    reason="whether 'struct Wrap<$one>' implements trait 'Next' depends on itself"
    ones='struct End'
    for _ in $(seq $((width - 1))); do ones="struct Bit1<$ones>"; done
    [ "$width" != 8 ] || reason="answering whether '$ones' implements trait 'Inc' needs more than 256 such questions \
at once"
    error="cannot decide type parameter 'S' of the impl of 'Wrap::Next::next' for 'struct Wrap<$spelled>': $reason"
    use=$'int main() {\n    Wrap<'"$zeros"$'> w = {};\n\n    return w.next();\n}'
    decided "$other"$'\n\n'"$twin"$'\n\n'"$wrap"$'\n\n'"$use"
    fails "$error (spec 8.6)" timeout 20 "$COVE" check other/main.cove
    decided "$counter"$'\n\n'"$wrap"$'\n\n'"$use"
    fails "$error (spec 8.6)" timeout 20 "$COVE" check other/main.cove

    if [ "$width" = 8 ]; then
        decided "$other"$'\n\n'"$twin"$'\n\n'"$use"
        fails "$error (spec 8.6)" timeout 20 "$COVE" check other/main.cove
    fi
done
# No answer a cut-off failed is remembered, so each use of the twin wrapping counter gets the same error in every order.
uses() {
    local body='' value
    for value in "$@"; do body+=$'\n    Wrap<'"$(value "$value" 4)"$'> w'"$value"$' = {};\n    w'"$value"$'.next();'; done
    decided "$other"$'\n\n'"$twin"$'\n\n'"$wrap"$'\n\nint main() {'"$body"$'\n\n    return 0;\n}'
    fails "depends on itself (spec 8.6)" timeout 20 "$COVE" check other/main.cove || return 1
    grep 'error:' <<<"$stderr" | sed 's/^[^ ]* error: //'
}
zero=$(uses 0)
five=$(uses 5)
zero_five=$(uses 0 5)
five_zero=$(uses 5 0)
[[ $zero == *"whether 'struct Wrap<struct Bit1<struct Bit0<struct Bit0<struct Bit0<struct End>>>>>' implements trait \
'Next' depends on itself (spec 8.6)" ]]
[[ $five == *"whether 'struct Wrap<struct Bit0<struct Bit1<struct Bit1<struct Bit0<struct End>>>>>' implements trait \
'Next' depends on itself (spec 8.6)" ]]
[ "$zero_five" = "$zero"$'\n'"$five" ]
[ "$five_zero" = "$five"$'\n'"$zero" ]
# A type whose question of whether its impl of 'ops::Key' applies is cut off is not its own key (spec 8.8), and the
# inference error gives the question's reason (spec 8.3).
pair_cycle=$'impl Elem<Pair<Plain, int>> for Plain {\n    Pair<Plain, int> first() const { return (Pair<Plain, int>){}; }\n}'
pair_key=$'impl<A: Elem<E>, B, E: ops::Key<L>, L> ops::Key<L> for Pair<A, B> {\n    L key() const { return self.a.first().key(); }\n\n    int compare_key([[maybe_unused]] const L *form) const { return 0; }\n}'
form_size=$'int form_size<K: ops::Key<L>, L>([[maybe_unused]] const K *k) {\n    return (int)sizeof(L);\n}'
decided "$pair_cycle"$'\n\n'"$pair_key"$'\n\n'"$form_size"$'\n\nint main() {\n    Pair<Plain, int> p = {};\n\n    return form_size(&p);\n}'
fails "cannot infer type parameter 'L' of 'form_size': no argument decides it, and whether 'struct Pair<struct Plain, \
int>' implements trait 'Key' depends on itself; write the type arguments after its name, as in 'form_size<struct \
Pair<struct Plain, int>, int>(…)' (spec 8.3)" "$COVE" check other/main.cove
# So is a type whose question fails with a cut-off within it that comes back to another question (spec 8.6, 8.8).
plain_measure=$'trait Measure<M> {\n    M size() const;\n}\n\nimpl<K: Elem<E>, E: Measure<M>, M> Measure<M> for Keyed<K> {\n    M size() const { return self.key.first().size(); }\n}'
measure_key=$'impl<A: Measure<L>, B, L> ops::Key<L> for Pair<A, B> {\n    L key() const { return self.a.size(); }\n\n    int compare_key([[maybe_unused]] const L *form) const { return 0; }\n}'
decided "$cycle"$'\n\n'"$plain_measure"$'\n\n'"$measure_key"$'\n\n'"$form_size"$'\n\nint main() {\n    Pair<Keyed<Plain>, int> p = {};\n\n    return form_size(&p);\n}'
fails "cannot infer type parameter 'L' of 'form_size': no argument decides it, and whether 'struct Keyed<struct \
Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'form_size<struct \
Pair<struct Keyed<struct Plain>, int>, int>(…)' (spec 8.3)" "$COVE" check other/main.cove
# A use's own deciding is not a question, so it tries its next bound after a cut-off, but a bound's question fails
# whole, its other bounds with it (spec 8.6, 8.7).
measure_alt=$'trait Measure<M> {\n    M size() const;\n}\n\nimpl Alt<int> for Keyed<Plain> {\n    int alt() const { return 1; }\n}\n\nimpl<K: Elem<E>, E: Measure<M> + Alt<M>, M> Measure<M> for Keyed<K> {\n    M size() const { return self.key.first().alt(); }\n}'
keyed=$'Keyed<Plain> k = {};\n\n    return'
decided "$cycle"$'\n\n'"$alt"$'\n\n'"$measure_alt"$'\n\nint main() {\n    '"$keyed"$' (int)k.size();\n}'
fails "'struct Keyed<struct Plain>' does not satisfy the bound 'Measure<int>' of type parameter 'E' of \
'Keyed::Measure::size': whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)" \
    "$COVE" check other/main.cove
infer_f=$'int f<T: Measure<M>, M>([[maybe_unused]] const T *t) {\n    return 1;\n}'
decided "$cycle"$'\n\n'"$alt"$'\n\n'"$measure_alt"$'\n\n'"$infer_f"$'\n\nint main() {\n    '"$keyed"$' f(&k);\n}'
fails "cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' \
implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct \
Plain>, int>(…)' (spec 8.3)" "$COVE" check other/main.cove
decided "$cycle"$'\n\n'"$plain_measure"$'\n\n'"$infer_f"$'\n\nint main() {\n    '"$keyed"$' f(&k);\n}'
fails "cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' \
implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct \
Plain>, int>(…)' (spec 8.3)" "$COVE" check other/main.cove
long_f=$'int f<T: Measure<long>>(const T *t) {\n    return (int)t.size();\n}'
decided "$cycle"$'\n\n'"$alt"$'\n\n'"$measure_alt"$'\n\n'"$long_f"$'\n\nint main() {\n    '"$keyed"$' f(&k);\n}'
fails "'struct Keyed<struct Plain>' does not satisfy the bound 'Measure<long>' of type parameter 'T' of 'f': whether \
'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)" "$COVE" check other/main.cove
# Of two cut-offs, the error gives the first one's reason (spec 8.6).
two_one=$'trait Measure<M> {\n    M size() const;\n}\n\ntrait Two<T> {\n    T two() const;\n}\n\ntrait One<T> {\n    T one() const;\n}\n\nimpl<K: Elem<E>, E: Measure<M>, M> Two<M> for Keyed<K> {\n    M two() const { return self.key.first().size(); }\n}\n\nimpl<K: Elem<E>, E: One<M>, M> One<M> for Keyed<K> {\n    M one() const { return self.key.first().one(); }\n}\n\nimpl<K: Elem<E>, E: Two<G> + One<F>, F, G> Measure<F> for Keyed<K> {\n    F size() const { return self.key.first().one(); }\n}'
box_f=$'struct Box<T> {\n    T t;\n}\n\nimpl<T: Measure<M>, M> Box<T> {\n    int f() const { return 1; }\n}'
decided "$cycle"$'\n\n'"$two_one"$'\n\n'"$box_f"$'\n\nint main() {\n    Box<Keyed<Plain>> b = {};\n\n    return b.f();\n}'
fails "cannot decide type parameter 'M' of the impl of 'Box::f' for 'struct Box<struct Keyed<struct Plain>>': whether \
'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.6)" "$COVE" check other/main.cove
decided "$cycle"$'\n\n'"$two_one"$'\n\nint main() {\n    '"$keyed"$' (int)k.size();\n}'
fails "cannot decide type parameter 'F' of the impl of 'Keyed::Measure::size' for 'struct Keyed<struct Plain>': \
whether 'struct Keyed<struct Plain>' implements trait 'One' depends on itself (spec 8.6)" "$COVE" check other/main.cove
