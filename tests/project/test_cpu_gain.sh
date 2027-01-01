# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The gain warning of `[[cpu]]` (spec 7.18): a release build for x86-64 reads each set's copy from the program it links
# and warns where the copy uses nothing the flags' copy lacks. Cove reads the copies and runs none of them, so every
# case runs on any x86-64 host, whatever its processor has; the check is for x86-64 only.
if [ "$(uname -m)" != x86_64 ]; then
    exit 0
fi

rm -rf source/net

cat >source/geo.cove <<'COVE'
import std::libc::stddef { size_t };
import std::libc::stdint { uint64_t };

[[cpu("avx2")]]
void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}

[[cpu("avx2")]]
float half(float x) {
    return x * 0.5f + 1;
}

[[cpu("avx2")]]
uint64_t fnv(const unsigned char *p, size_t n) {
    uint64_t h = 1469598103934665603u;

    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211u;
    }

    return h;
}

[[cpu("avx2")]]
float sum(const float *v, size_t n) {
    float s = 0;

    for (size_t i = 0; i < n; i++) {
        s += v[i];
    }

    return s;
}

[[cpu("bmi2")]]
uint64_t shift(uint64_t x, unsigned n) {
    return x << n;
}
COVE

cat >source/main.cove <<'COVE'
import std::io;
import std::libc::stddef { size_t };
import geo;

int main(int argc, char **argv) {
    float v[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    size_t n = (size_t)argc + 6;
    geo::scale(v, n, (float)argc);
    io::printf("%g %g %g\n", (double)geo::half((float)argc), (double)geo::sum(v, n), (double)v[0]);
    io::printf("%llu %llu\n", (unsigned long long)geo::fnv((const unsigned char *)argv[0], 3),
               (unsigned long long)geo::shift((unsigned long long)argc, (unsigned)argc));

    return 0;
}
COVE

# gains CMD...: CMD must succeed; print its warnings, each as its place's file and line, or `-` for none, then its text.
gains() {
    local err
    err=$("$@" 2>&1 >/dev/null) || { echo "$* failed:" >&2; echo "$err" >&2; return 1; }
    grep -E 'warning: ' <<<"$err" | sed -E 's/^([^:]+:[0-9]+):[0-9]+: warning: /\1 /; s/^cove: warning: /- /'
}

# The three warnings of a release build: `half`, `fnv` and `sum` gain nothing from AVX2, `scale` and `shift` gain.
no_gain() {
    echo "source/geo.cove:$1 '$2': the \"avx2\" copy uses no instruction or register that the copy for the build's flags lacks (VEX re-encoding apart); the marking gains nothing for \"avx2\" (spec 7.18)"
}
three=$(no_gain 11 half; no_gain 16 fnv; no_gain 28 sum)
cp cove.project fixture.project

# 1. Gain and no gain.
[ "$(gains "$COVE" build --release)" = "$three" ]

# 2. Every build, also one that compiles and links nothing.
[ "$(gains "$COVE" build --release)" = "$three" ]

# 3. Without LTO.
printf '[profile.release]\nlto = false\n' >>cove.project
[ "$(gains "$COVE" build --release)" = "$three" ]
cp fixture.project cove.project

# 4. -Werror makes the warnings errors, after the link.
fails "error: 'half': the \"avx2\" copy uses no instruction" "$COVE" build --release -Werror
[ -x build/release/app ]

# 5. No copy, no check: the flags enable the set, or run-time choice is off.
[ -z "$(gains "$COVE" build --release --cflag -march=x86-64-v3)" ]
[ -z "$(gains "$COVE" build --release --cflag -DCOVE_STD_NO_RUNTIME_SIMD)" ]

# 6. Debug builds and `cove check` check nothing and keep no copy; a release build keeps each of the ten copies.
[ -z "$(gains "$COVE" build)" ]
[ -z "$(gains "$COVE" check --no-warn-missing-docs)" ]
[ "$(grep -c 'gnu::used' build/debug/c/geo.c || true)" -eq 0 ]
[ "$(grep -c 'gnu::used' build/release/c/geo.c)" -eq 10 ]

# 7. A form the flags' copy lacks is a gain, though its mnemonic is not: the SSE4.1 copy stores a lane with pextrw's
# memory form, which SSE4.1 added, where the flags' copy moves it through a general register. Both copies are kept,
# called or not.
cp source/main.cove main.saved
cat >source/vec.cove <<'COVE'
[[cpu("sse4.1")]]
int lanes(const short<8> *p, short *out) {
    short<8> v = *p + *p;
    out[0] = v[1];

    return v[2];
}
COVE
sed -i 's/^import geo;$/import geo;\nimport vec;/' source/main.cove
[ "$(gains "$COVE" build --release)" = "$three" ]
rm source/vec.cove
mv main.saved source/main.cove

# 8. The linker's removal of unused sections keeps the copies too.
printf '[profile.release]\ncflags = ["-O2", "-ffunction-sections"]\nldflags = ["-Wl,--gc-sections"]\n' >>cove.project
[ "$(gains "$COVE" build --release)" = "$three" ]
cp fixture.project cove.project

# 9. Copies the linker folds into one, as gold's identical-code folding does with fnv's, are read as one function.
if command -v ld.gold >/dev/null; then
    printf '[profile.release]\nlto = false\ncflags = ["-O2", "-ffunction-sections"]\n' >>cove.project
    printf 'ldflags = ["-fuse-ld=gold", "-Wl,--icf=all"]\n' >>cove.project
    [ "$(gains "$COVE" build --release)" = "$three" ]
    cp fixture.project cove.project
fi

# 10. A release test build checks its program as well.
cat >source/geo_test.cove <<'COVE'
import std::test;
import geo;

[[test]] void halves() {
    test::equal<int>((int)geo::half(2), 2);
}
COVE
[ "$(gains "$COVE" test --release)" = "$three" ]
rm source/geo_test.cove

# 11. Cannot tell: a stripped program lists no copy, which Cove says once.
printf '[profile.release]\nldflags = ["-s"]\n' >>cove.project
[ "$(gains "$COVE" build --release)" = "- cannot tell whether the copies of '[[cpu]]' functions gain anything: 'build/release/app' lists no symbol 'geo__scale__cpu__', which Cove had the C compiler keep (spec 7.18)" ]
cp fixture.project cove.project

# 12. The standard library's copies are neither kept nor checked: a program that imports std::math and calls no sine
# links none of its sine kernels' copies.
cp source/main.cove main.saved
mv source/geo.cove geo.saved
cat >source/main.cove <<'COVE'
import std::io;
import std::math { Vec3f };

int main(int argc, char **argv) {
    Vec3f v = {(float)argc, 2, 3};
    io::printf("%g\n", (double)v.dot(v));

    return 0;
}
COVE
[ -z "$(gains "$COVE" build --release)" ]
[ "$(grep -c 'gnu::used' build/release/c/std__math.c || true)" -eq 0 ]
[ "$(nm build/release/app | grep -c '__cpu_avx2_fma__' || true)" -eq 0 ]
mv main.saved source/main.cove
mv geo.saved source/geo.cove
