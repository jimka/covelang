# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# util holds only generics, so it has no C file; every module that uses a copy has a static copy of its own (spec 8.5).
rm -rf source/net
printf 'T max<T>(T a, T b, bool (*less)(T, T)) { return less(a, b) ? b : a; }\nstruct Box<T> { T value; }\n' >source/util.cove
printf 'import util;\n\nstatic bool less(int a, int b) { return a < b; }\n\nint other() {\n    util::Box<int> b = { 1 };\n    return util::max<int>(b.value, 2, less);\n}\n' >source/other.cove
printf '#define SEVEN 7\n' >source/seven.h
printf 'import std::io;\nimport util;\nimport other;\nimport c "seven.h";\n\nstatic bool less(int a, int b) { return a < b; }\n\nint main() {\n#pragma GCC diagnostic warning "-Wformat"\n    util::Box<int> b = { 7 };\n    io::printf("%%d\\n", util::max<int>(b.value, other::other(), less));\n\n    return 0;\n}\n' >source/main.cove
prints 7 "$COVE" run

test "$(grep -c '^\[\[maybe_unused\]\] static int util__max__int(.*) {' build/debug/c/main.c)" = 1
test "$(grep -c '^\[\[maybe_unused\]\] static int util__max__int(.*) {' build/debug/c/other.c)" = 1
# An instance is defined, guarded, in each file that spells it (spec 8.5).
test "$(grep -c '^struct util__Box__int {' build/debug/c/main.c)" = 1
test "$(grep -c '^struct util__Box__int {' build/debug/c/other.c)" = 1
test "$(grep -c 'struct util__Box__int {' build/debug/c/cove_types.h build/debug/c/util.cove.h | grep -vc ':0$')" = 0
test ! -e build/debug/c/util.c
# A copy's prototype maps to its generic's line, as its definition does, and a directive in a body to its own line,
# the one after the function's head on line 8.
grep -B1 '^\[\[maybe_unused\]\] static int util__max__int(.*);$' build/debug/c/main.c | grep -q '^#line 1 ".*util.cove"$'
grep -B2 '^#pragma GCC diagnostic warning "-Wformat"$' build/debug/c/main.c | grep -q '^#line 8 ".*main.cove"$'

# Editing a generic body compiles every module that uses a copy of it again.
sed -i 's/return less(a, b) ? b : a;/return less(b, a) ? a : b;/' source/util.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'main.o\nother.o')"

# A new copy is only in the module that uses it.
sed -i 's/util::max<int>(b.value, 2, less)/util::max<int>(b.value, 2, less) + util::max<long>(1, 2, less_long)/; s/^int other/static bool less_long(long a, long b) { return a < b; }\n\nint other/' source/other.cove
test "$(rebuilt "$COVE" build)" = other.o

# The C names and spellings of type arguments (spec 8.5), including function pointer types that differ only in where
# a pointer applies or how parameters split, ones that C takes as one type (the own qualifiers of parameters and of
# the result do not count, also where a type parameter puts them in), and a C struct an impl names, which is still
# spelled by its tag, and an instance inside another form, which ends in `_end`, so `Box<Vec2> *` and `Box<Vec2 *>`
# differ as arguments.
printf 'import c "stddef.h";\nimport c "stdio.h";\nimport c "time.h";\n\nstruct Box<T> { T v; }\nstruct Pair<A, B> { A a; B b; }\nstruct Vec2 { float x; }\ntypedef struct tm Tm;\nimpl Tm { int year() { return self.tm_year; } }\n\nBox<int> b1;\nBox<size_t> b2;\nBox<const char *> b3;\nBox<char *const> b4;\nBox<Vec2> b5;\nPair<int, Pair<int, double>> b6;\nBox<FILE *> b7;\nBox<int (*)(int)> b8;\nBox<int *(*)(int)> b9;\nBox<int (**)(int)> b10;\nBox<struct tm> b11;\nBox<int (*)(long, long)> b12;\nBox<int (*)(long long)> b13;\nBox<void (*)(int *const, int)> b14;\nBox<void (*)(int *, const int)> b15;\nstruct Holder<T> { Box<void (*)(T)> b; }\nHolder<char *const> b16;\nBox<void (*)(char *)> b17;\nBox<const int (*)(void)> b18;\nBox<int (*)(void)> b19;\nBox<Box<Vec2> *> b20;\nBox<Box<Vec2 *>> b21;\n' >source/names.cove
printf 'import std::io;\nimport names;\n\nint main() {\n    io::printf("%%d\\n", (int)sizeof(names::b11));\n\n    return 0;\n}\n' >source/main.cove
rm source/other.cove
"$COVE" build
types=build/debug/c/names.cove.h
for name in names__Box__int names__Box__unsigned_long names__Box__const_char_ptr names__Box__char_ptr_const \
    names__Box__names__Vec2 names__Pair__int__names__Pair__int__double_end names__Box___IO_FILE_ptr \
    names__Box__fn_int_to_int_end_ptr names__Box__fn_int_to_int_ptr_end_ptr names__Box__fn_int_to_int_end_ptr_ptr \
    names__Box__tm names__Box__fn_long_and_long_to_int_end_ptr names__Box__fn_long_long_to_int_end_ptr \
    names__Box__fn_int_ptr_and_int_to_void_end_ptr names__Box__names__Box__names__Vec2_end_ptr \
    names__Box__names__Box__names__Vec2_ptr_end; do
    test "$(grep -c "^struct $name {" $types)" = 1
done
grep -q '^    typeof(const char \*) v;$' $types
grep -q '^    typeof(int (\*)(int)) v;$' $types
grep -q '^    struct tm v;$' $types
test "$(grep -c 'fn_int_ptr_and_const_int\|fn_int_ptr_const_and_int\|fn_char_ptr_const_to\|to_const_int_end' $types)" = 0

# A use that stops before a type parameter's default names the instance or copy with every argument (spec 8.2, 8.5).
printf 'import c "stddef.h";\n\nstruct Pool<T, I = unsigned int> { T v; I n; }\nPool<int> p1;\nPool<int, unsigned int> p2;\n\nsize_t w<T, I = unsigned int>() { return sizeof(T) + sizeof(I); }\nsize_t widths() { return w<int>() + w<int, unsigned int>(); }\n' >source/names.cove
printf 'import std::io;\nimport names;\n\nint main() {\n    io::printf("%%zu\\n", names::widths());\n\n    return 0;\n}\n' >source/main.cove
prints 16 "$COVE" run
test "$(grep -c '^struct names__Pool__int__unsigned_int {' $types)" = 1
test "$(grep -c 'names__Pool__int {' $types)" = 0
test "$(grep -c 'names__w__int__unsigned_int(.*) {$' build/debug/c/names.c)" = 1
test "$(grep -c 'names__w__int(' build/debug/c/names.c)" = 0

# [[export]] on a generic sets the prefix of its copies' and instances' C names; the copies stay static (spec 3.6, 8.5).
printf 'struct [[export("vec")]] Vec<T> { T x; }\n[[export("ident")]] T id<T>(T x) { return x; }\n' >source/names.cove
printf 'import std::io;\nimport names;\n\nint main() {\n    names::Vec<int> v = { names::id<int>(3) };\n    io::printf("%%d\\n", v.x);\n\n    return 0;\n}\n' >source/main.cove
prints 3 "$COVE" run
test "$(grep -c '^struct vec__int {' build/debug/c/main.c)" = 1
grep -q '^\[\[maybe_unused\]\] static int ident__int(int x) {' build/debug/c/main.c

# A generic function or method written `inline` keeps it on each copy, as a hint, also in a copy with a qualified type
# argument as its result and in one a header holds (spec 8.5); one written without it stays `static` alone.
printf 'inline T id<T>(T x) { return x; }\nT same<T>(T x) { return x; }\nstruct Vec<T> { T x; }\nimpl<T> Vec<T> { inline T first() { return self.x; } }\ninline int twice(int x) { return 2 * id<int>(x); }\n' >source/names.cove
printf 'import std::io;\nimport names;\n\nint main() {\n    names::Vec<int> v = { 3 };\n    const int k = 4;\n    io::printf("%%d\\n", v.first() + names::same<int>(2) + names::id<const int>(k) + names::twice(1));\n\n    return 0;\n}\n' >source/main.cove
prints 11 "$COVE" run --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra
grep -q '^\[\[maybe_unused\]\] static inline int names__Vec__first__int(.*) {' build/debug/c/main.c
grep -q '^\[\[maybe_unused\]\] static inline typeof_unqual(.*) names__id__const_int(.*) {' build/debug/c/main.c
grep -q '^\[\[maybe_unused\]\] static inline int names__id__int(.*) {' build/debug/c/names.cove.h
grep -q '^\[\[maybe_unused\]\] static int names__same__int(.*) {' build/debug/c/main.c

# Each function an `inline` parameter receives gets its own copy, whose call passing the parameter on calls the inner
# generic's copy for the same function; a copy for a variable is the shared one, without the suffix (spec 8.5).
printf 'int twice_apply<T>(T x, inline int (*f)(T)) { return 2 * f(x); }\nint apply<T>(T x, inline int (*f)(T)) { return f(x) + twice_apply<T>(x, f); }\n' >source/util.cove
printf 'import std::io;\nimport util;\n\nstatic int twice(int x) { return 2 * x; }\nstatic int thrice(int x) { return 3 * x; }\n\nint main() {\n    io::printf("%%d %%d\\n", util::apply<int>(1, twice), util::apply<int>(1, thrice));\n\n    return 0;\n}\n' >source/main.cove
prints '6 9' "$COVE" run
for name in util__apply__int__fn__main__twice util__apply__int__fn__main__thrice util__twice_apply__int__fn__main__twice \
    util__twice_apply__int__fn__main__thrice; do
    test "$(grep -c "^\[\[maybe_unused\]\] static int $name(.*) {" build/debug/c/main.c)" = 1
done
test "$(grep -c '^\[\[maybe_unused\]\] static int util__\(twice_\)\?apply__int(.*) {' build/debug/c/main.c)" = 0
sed -i 's/^int main() {$/int main() {\n    int (*pick)(int) = thrice;/; s/util::apply<int>(1, thrice)/util::apply<int>(1, pick)/' source/main.cove
prints '6 9' "$COVE" run
test "$(grep -c '^\[\[maybe_unused\]\] static int util__apply__int(.*) {' build/debug/c/main.c)" = 1
test "$(grep -c '^\[\[maybe_unused\]\] static int util__twice_apply__int(.*) {' build/debug/c/main.c)" = 1
test "$(grep -c '__fn__main__thrice' build/debug/c/main.c)" = 0

# Every argument form that names a function gets its own copy, named as spec 8.5 says: `&f`, a copy of a generic, a C
# function, a method's argument after `self`, each `inline` parameter in order with a bare `__fn__` for one that names
# none, and a forced call's copy, its suffix after the functions'.
printf 'T id<T>(T x) { return x; }\nint apply<T>(T x, inline int (*f)(T)) { return f(x); }\nint both<T>(T x, inline int (*f)(T), inline int (*g)(T)) { return f(x) + g(x); }\nstruct Counter { int n; }\nimpl Counter { int plus<T>(T x, inline int (*f)(T)) const { return self.n + f(x); } }\n' >source/util.cove
printf 'import std::io;\nimport util;\nimport c "stdlib.h";\n\nstatic int twice(int x) { return 2 * x; }\n\nint main() {\n    int (*pick)(int) = twice;\n    util::Counter c = { 100 };\n    [[inline]] int forced = util::apply<int>(1, twice);\n    io::printf("%%d %%d %%d %%d %%d %%d %%d\\n", util::apply<int>(1, &twice), util::apply<int>(1, util::id<int>),\n               util::apply<int>(-3, abs), c.plus<int>(1, twice), util::both<int>(1, pick, twice),\n               util::both<int>(1, twice, pick), forced);\n\n    return 0;\n}\n' >source/main.cove
prints '2 1 3 102 4 4 2' "$COVE" run
for name in util__apply__int__fn__main__twice util__apply__int__fn__util__id__int util__apply__int__fn__abs \
    util__Counter__plus__int__fn__main__twice util__both__int__fn____fn__main__twice \
    util__both__int__fn__main__twice__fn__ util__apply__int__fn__main__twice__always_inline__; do
    test "$(grep -c " $name(.*) {$" build/debug/c/main.c)" = 1
done
test "$(grep -c ' util__\(apply\|both\|Counter__plus\)__int(.*) {$' build/debug/c/main.c)" = 0

# A call that leaves out its type arguments makes the copies, C names and #line lines of the call that writes them (spec
# 8.3); only the statement text a test report quotes differs.
cat >source/box.cove <<'COVE'
import std::ops;
import std::types;

trait Index {
    size_t to_size() const;
    void set_size(size_t n);
}

impl Index for uint32_t {
    size_t to_size() const { return *self; }

    void set_size(size_t n) { *self = (uint32_t)n; }
}

struct Ref<T, I: Index = uint32_t> { I offset; }
struct Item { int key; }
struct Store { Item items[4]; }

impl Store {
    const T *at<T, I: Index>(Ref<T, I> r) const { return &((const T *)self.items)[r.offset.to_size()]; }

    Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const {
        Ref<T, I> r = {};
        r.offset.set_size((size_t)(p - (const T *)self.items));

        return r;
    }
}

struct Box<T> { T v; }

impl<T> Box<T> {
    U map<U>(U (*f)(T)) const { return f(self.v); }

    static U echo<U>(U x) { return x; }
}

T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }

int twice_of<T>(T x, inline int (*f)(T)) { return 2 * f(x); }
COVE
cat >source/inferred.cove <<'COVE'
import box;
import std::sort;
import std::test;
import std::types;

static int plus_one(int x) { return x + 1; }
static double half(int x) { return x / 2.0; }

int run(box::Store *s) {
    long l = 7;
    box::Ref<box::Item> r = s.ref(&s.items[0]);
    box::Box<int> b = { 5 };
    int data[4] = { 3, 1, 4, 2 };
    sort::sort(data, 4);
    test::equal(l, 7);

    return box::max(1, 2) + (int)box::max(l, 2) + s.at(r).key + (int)b.map(half) + box::Box<int>::echo(3) +
           box::twice_of(3, plus_one) + data[0];
}
COVE
sed 's/s\.ref(/s.ref<box::Item>(/; s/sort::sort(/sort::sort<int>(/; s/test::equal(/test::equal<long>(/;
     s/box::max(1/box::max<int>(1/; s/box::max(l/box::max<long>(l/; s/s\.at(/s.at<box::Item, uint32_t>(/;
     s/b\.map(/b.map<double>(/; s/::echo(/::echo<int>(/; s/box::twice_of(/box::twice_of<int>(/' \
    source/inferred.cove >source/explicit.cove
printf 'import std::io;\nimport inferred;\nimport explicit;\nimport box;\n\nint main() {\n    box::Store s = {};\n    io::printf("%%d %%d\\n", inferred::run(&s), explicit::run(&s));\n\n    return 0;\n}\n' >source/main.cove
prints '23 23' "$COVE" run
diff <(sed 's/inferred/explicit/g' build/debug/c/inferred.c) <(sed 's/test::equal<long>(/test::equal(/' build/debug/c/explicit.c)

# Spec 8.5's error names its generic without trying every stretch of the chain of copies: a `Node` of 16 parameters
# that rotates them, a pointer more on one per copy, reaches the instance whose impl hides `grow` after about 500
# copies, none of which recurs, and the error names `g` at once (spec 8.5).
mkdir -p other
params=$(printf 'P%s, ' $(seq 0 15))
params=${params%, }
deep=$(printf 'int *******************************, %.0s' $(seq 15))'int ********************************'
{
    printf 'struct Node<%s> {\n    int v;\n}\n\nvoid g<T>(T x) {\n}\n\nimpl<%s> Node<%s> {\n' "$params" "$params" "$params"
    printf '    void grow(int n) {\n        if (n > 0) {\n            Node<%s, P0 *> next = { 0 };\n' "${params#P0, }"
    printf '            next.grow(n - 1);\n            P0 **q = nullptr;\n            g<P0 **>(q);\n        }\n    }\n}\n\n'
    printf 'impl Node<%s> {\n    void grow(int n) {\n    }\n}\n\n' "$deep"
    printf 'int main() {\n    Node<%sint> node = { 0 };\n    node.grow(3);\n\n    return 0;\n}\n' "$(printf 'int, %.0s' $(seq 15))"
} >other/main.cove
fails "other/main.cove:5:6: error: instantiating 'g' does not end: its type arguments nest more than 32 levels deep \
(spec 8.5)" timeout 20 "$COVE" check other/main.cove

# Nor by making the steps of the chain again for each earlier copy of the generic: a `Node` of 48 parameters whose
# `grow` first nests 16 pointers more through `h`, so the chain leaves `Node` long before its hiding impl, which hides
# `grow` after 1488 copies, makes each step once and names `g` within the limit (spec 8.5).
params=$(printf 'P%s, ' $(seq 0 47))
params=${params%, }
stars=()
for i in $(seq 0 47); do stars[i]=$(( (1488 - 1 - (47 - i)) / 48 + 1 )); done
hidden=$(for s in "${stars[@]}"; do printf 'int %s, ' "$(printf '%*s' "$s" '' | tr ' ' '*')"; done)
{
    printf 'struct Node<%s> {\n    int v;\n}\n\nvoid g<T>(T x) {\n}\n\n' "$params"
    printf 'void h<T>() {\n    T **************** p = nullptr;\n    g<T ****************>(p);\n}\n\n'
    printf 'impl<%s> Node<%s> {\n    void grow(int n) {\n        if (n > 0) {\n            h<P0>();\n' "$params" "$params"
    printf '            Node<%s, P0 *> next = { 0 };\n            next.grow(n - 1);\n        }\n    }\n}\n\n' "${params#P0, }"
    printf 'impl Node<%s> {\n    void grow(int n) {\n    }\n}\n\n' "${hidden%, }"
    printf 'int main() {\n    Node<%sint> node = { 0 };\n    node.grow(3);\n\n    return 0;\n}\n' "$(printf 'int, %.0s' $(seq 47))"
} >other/main.cove
fails "other/main.cove:5:6: error: instantiating 'g' does not end: its type arguments nest more than 32 levels deep \
(spec 8.5)" timeout 10 "$COVE" check other/main.cove
