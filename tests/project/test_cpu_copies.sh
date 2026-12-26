# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Copies per instruction set (spec 7.18): the chooser and the copies a `[[cpu]]` function prints, the calls that go
# straight to a copy, the builds that compile no copy, and mocks.
rm -rf source/net

# The condition of an `avx2` copy, under which its copy, its prototype and its test in the chooser are compiled.
avx2='#if defined(__x86_64__) \&\& !defined(COVE_STD_NO_RUNTIME_SIMD) \&\& !(defined(__AVX2__))'

# body NAME FILE: the definition of the C function NAME in FILE, without its #line directives.
body() {
    grep -v '^#line' "$2" | sed -n "/^[^#].* $1(.*) {\$/,/^}/p"
}

# under FILE LINE: LINE follows $avx2 in FILE, #line directives apart.
under() {
    grep -v '^#line' "$1" | grep -A1 -x "${avx2//\\/}" | grep -qxF -- "$2"
}

cat >source/geo.cove <<'COVE'
import std::libc::stddef { size_t };

[[cpu("avx2")]] void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
COVE

cat >source/main.cove <<'COVE'
import std::io;
import std::libc::stddef { size_t };
import geo;

[[cpu("avx2")]] void loop(float *v, size_t n) {
    for (int r = 0; r < 2; r++) {
        geo::scale(v, n, 2.0f);
    }
}

int main() {
    float v[4] = {1, 2, 3, 4};
    loop(v, 4);
    geo::scale(v, 4, 0.5f);
    io::printf("%g\n", (double)v[3]);

    return 0;
}
COVE

# 1. The chooser tests the processor under the condition, and the header declares the copy under it too.
"$COVE" build
c=build/debug/c
under $c/geo.c 'if (__builtin_cpu_supports("avx2")) { geo__scale__cpu_avx2__(v, n, k); return; }'
under $c/geo.cove.h '[[gnu::target("avx2")]] void geo__scale__cpu_avx2__(float *v, size_t n, float k);'
grep -q '^void geo__scale__cpu__(float \*v, size_t n, float k);$' $c/geo.cove.h

# 2. A copy of a marked caller with the same set calls the callee's copy for it, and its flags' copy the callee's.
body main__loop__cpu_avx2__ $c/main.c | grep -q 'geo__scale__cpu_avx2__('
body main__loop__cpu__ $c/main.c | grep -q 'geo__scale__cpu__('

# 3. An unmarked caller calls the chooser.
body main $c/main.c | grep -q 'geo__scale('
prints 8 "$COVE" run

# 4. A caller listing a set before the callee's: its avx512f copy does not know whether the processor has avx2, so it
# calls the chooser; its avx2 copy knows the processor has avx2, and its flags' copy that it lacks it.
sed -i 's/\[\[cpu("avx2")\]\] void loop/[[cpu("avx512f", "avx2")]] void loop/' source/main.cove
"$COVE" build
body main__loop__cpu_avx512f__ $c/main.c | grep -q 'geo__scale('
body main__loop__cpu_avx2__ $c/main.c | grep -q 'geo__scale__cpu_avx2__('
body main__loop__cpu__ $c/main.c | grep -q 'geo__scale__cpu__('

# 5. An `inline` function's header holds a copy of its chooser and of each copy, which calls go to.
sed -i 's/\[\[cpu("avx512f", "avx2")\]\] void loop/[[cpu("avx2")]] void loop/' source/main.cove
sed -i 's/\[\[cpu("avx2")\]\] void scale/[[cpu("avx2")]] inline void scale/' source/geo.cove
"$COVE" build
grep -q '^\[\[maybe_unused\]\] static inline void geo__scale__inline__(float \*v, size_t n, float k) {$' $c/geo.cove.h
under $c/geo.cove.h '[[gnu::target("avx2")]] [[maybe_unused]] static inline void geo__scale__cpu_avx2__inline__(float *v, size_t n, float k) {'
grep -q '^\[\[maybe_unused\]\] static inline void geo__scale__cpu__inline__(float \*v, size_t n, float k) {$' $c/geo.cove.h
body main__loop__cpu_avx2__ $c/main.c | grep -q 'geo__scale__cpu_avx2__inline__('
body main $c/main.c | grep -q 'geo__scale__inline__('
prints 8 "$COVE" run

# 6. A program asks the processor only where the flags leave a set's copy open and run-time choice is on.
if [ "$(uname -m)" = x86_64 ]; then
    "$COVE" build --release
    nm build/release/app >symbols
    grep -q ' geo__scale__cpu_avx2__' symbols
    grep -q ' __cpu_model$' symbols
    prints 8 build/release/app

    for flag in -march=x86-64-v3 -DCOVE_STD_NO_RUNTIME_SIMD; do
        rm -rf build
        "$COVE" build --release --cflag "$flag"
        nm build/release/app >symbols
        lacks -q ' geo__scale__cpu_avx2__' symbols
        lacks -q ' __cpu_model$' symbols
        prints 8 build/release/app
    done
fi

# 7. A mock replaces the function in every copy's calls, as in an unmarked function's.
cat >>source/geo.cove <<'COVE'

[[cpu("avx2")]] void doubled(float *v, size_t n) {
    scale(v, n, 2.0f);
}

void tripled(float *v, size_t n) {
    scale(v, n, 3.0f);
}
COVE

cat >source/geo_test.cove <<'COVE'
import std::test;
import std::libc::stddef { size_t };
import geo;

void fake(float *v, size_t n, float k) {
    (void)n;
    (void)k;
    v[0] = 42;
}

[[test]] void from_copy() {
    float v[1] = {1};
    test::mock(geo::scale, fake);
    geo::doubled(v, 1);
    test::equal<int>((int)v[0], 42);
}

[[test]] void from_unmarked() {
    float v[1] = {1};
    test::mock(geo::scale, fake);
    geo::tripled(v, 1);
    test::equal<int>((int)v[0], 42);
}
COVE
"$COVE" test

# 8. An operator on a struct calls what a call of its impl's function by name does (spec 8.8): the copy for the caller's
# set, or the flags' copy, and in an unmarked function the chooser.
rm source/geo_test.cove
cat >source/main.cove <<'COVE'
import std::ops;

struct V { int x; }
struct W { int x; }

impl ops::Add for V {
    [[cpu("avx2")]] V add(const V *other) const { return (V){ self.x + other.x }; }
}

impl ops::Eq for V {
    [[cpu("avx2")]] bool equals(const V *other) const { return self.x == other.x; }
}

impl ops::Ord for V {
    [[cpu("avx2")]] int compare(const V *other) const { return self.x - other.x; }
}

impl ops::Add for W {
    [[cpu("avx2")]] inline W add(const W *other) const { return (W){ self.x + other.x }; }
}

[[cpu("avx2")]] int both(V a, V b, W w) {
    V sum = a + b;
    V named = ops::Add::add(&a, &b);
    W twice = w + w;

    return sum.x + named.x + twice.x + (a != b) + (a < b);
}

int neither(V a, V b) {
    return (a + b).x;
}

int main() {
    return both((V){ 1 }, (V){ 2 }, (W){ 3 }) + neither((V){ 1 }, (V){ 2 }) == 17 ? 0 : 1;
}
COVE
"$COVE" build
"$COVE" run

for copy in cpu_avx2 cpu; do
    body main__both__${copy}__ $c/main.c >both

    for call in "V sum = main__V__std__ops__Add__add__${copy}__(&a, &b);" \
        "V named = main__V__std__ops__Add__add__${copy}__(&a, &b);" \
        "W twice = main__W__std__ops__Add__add__${copy}__inline__(&w, &w);" \
        "(!main__V__std__ops__Eq__equals__${copy}__(&a, &b))" \
        "((main__V__std__ops__Ord__compare__${copy}__(&a, &b) < 0))"; do
        grep -qF -- "$call" both
    done
done

body main__neither $c/main.c | grep -qF 'main__V__std__ops__Add__add(&a, &b)'
