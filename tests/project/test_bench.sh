# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Benchmarks: [[bench]] in test files, run by cove test --bench with std::bench (spec 7.8, docs/build.md,
# docs/std/bench.md). The numbers vary, so the lines are matched by their form, in the order the runner prints them.
cat >source/sum.cove <<'COVE'
import std::types;

uint64_t sum(const uint8_t *p, size_t n) {
    uint64_t total = 0;

    for (size_t i = 0; i < n; i++) {
        total += p[i];
    }

    return total;
}
COVE

cat >source/sum_test.cove <<'COVE'
import std::bench;
import std::test;
import std::types;
import sum;

static uint8_t data[64];

static uint64_t fake(const uint8_t *p, size_t n) {
    (void)p;
    (void)n;

    return 0;
}

[[test]] void sums() { test::equal<uint64_t>(sum::sum(data, 0), 0); }

[[bench]] void sum_64() {
    bench::Bench b = bench::start("sum 64");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(data);
            uint64_t total = sum::sum(data, sizeof(data));
            bench::keep(&total);
        }
    }
}

[[bench]] void sum_against_xor() {
    bench::Bench b = bench::compare("sum", "xor");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        if (b.variant() == 0) {
            for (size_t i = 0; i < n; i++) {
                bench::keep(data);
                uint64_t total = sum::sum(data, sizeof(data));
                bench::keep(&total);
            }
        } else {
            for (size_t i = 0; i < n; i++) {
                bench::keep(data);
                uint8_t bits = 0;

                for (size_t j = 0; j < sizeof(data); j++) {
                    bits ^= data[j];
                }

                bench::keep(&bits);
            }
        }
    }
}

[[bench]] void removed() {
    bench::Bench b = bench::start("removed");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
        }
    }
}

[[bench]] void mocks() { test::mock(sum::sum, fake); }
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'
measured='+[0-9]+\.[0-9]{2} ns/op  ±[0-9]+\.[0-9]%'

# What cove test --bench prints, line by line: each benchmark in source order, then what it printed.
lines=(
    '^ok   sum_test::sum_64 \([0-9]+ ms\)$'
    "^sum 64 $measured\$"
    '^ok   sum_test::sum_against_xor \([0-9]+ ms\)$'
    "^sum $measured\$"
    "^xor $measured  [0-9.e+-]+x sum\$"
    '^ok   sum_test::removed \([0-9]+ ms\)$'
    '^removed +no time: 2\^40 iterations took under 10 ms, so the compiler removed the work or the loop ignores n; pass its inputs and results to bench::keep$'
    '^skip sum_test::mocks \([0-9]+ ms\)$'
    '^skipped: mocks are off under --release$'
    '^3 passed, 0 failed, 1 skipped$'
)

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.4000s\n' "$1" "$out" >&2; return 1; }
}

# R1: the release build, one benchmark at a time, the output of each shown.
for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    out=$("$COVE" test --bench --cc "$cc" "${STRICT[@]}" </dev/null)
    mapfile -t got <<<"$out"
    [ "${#got[@]}" = "${#lines[@]}" ] || { printf 'expected %s lines, got:\n%s\n' "${#lines[@]}" "$out" >&2; exit 1; }

    for i in "${!lines[@]}"; do
        [[ ${got[i]} =~ ${lines[i]} ]] || { printf 'line %s does not match %s:\n%s\n' "$i" "${lines[i]}" "$out" >&2; exit 1; }
    done

    test -d build/release-test
done

# R2: plain cove test builds the benchmarks but runs only the tests.
out=$("$COVE" test)
expect "1 passed, 0 failed, 0 skipped"
[[ $out != *"ns/op"* ]]

# R3, R4: --filter selects among the benchmarks, an exact name alone; --release adds nothing to --bench.
out=$("$COVE" test --bench --filter xor)
expect "ok   sum_test::sum_against_xor"
expect "1 passed, 0 failed, 0 skipped"
out=$("$COVE" test --release --bench --filter sum_test::sum_64)
expect "1 passed, 0 failed, 0 skipped"

# R5: the debug executable runs a benchmark by name, as under gdb.
out=$(build/debug-test/app sum_test::sum_64)
expect "sum 64 "

# R6, R7: nothing selected, and --bench outside cove test.
fails "no bench matches 'nothing'" "$COVE" test --bench --filter nothing
fails "'--filter', '--timeout' and '--bench' belong to 'cove test'" "$COVE" build --bench

# in_case FILE CONTENT: a project of its own whose only test file is source/FILE, holding CONTENT; prints its directory.
in_case() {
    rm -rf case
    mkdir -p case/source
    printf '[project]\nname = "case"\n' >case/cove.project
    printf '%b' "$2" >"case/source/$1"
    echo case
}

# R8: a test alone is no benchmark.
(cd "$(in_case a_test.cove '[[test]] void t() {}\n')" && fails "no [[bench]] functions found" "$COVE" test --bench)

# R9: a function marked both is a benchmark only, and its file is no test file without a test.
(cd "$(in_case a_test.cove '[[test]] [[bench]] void both() {}\n')" &&
    fails "no [[test]] functions found" "$COVE" test -Werror && [[ $stderr != *"has no [[test]] function"* ]] &&
    "$COVE" test --bench | grep -q '^1 passed, 0 failed, 0 skipped$')

# R10: a benchmark has a test's shape and place.
(cd "$(in_case a_test.cove '[[bench]] void b(int x) { (void)x; }\n')" && fails "[[bench]] marks an exported function" "$COVE" test)
printf '[[bench]] void b() {}\n' >stray.cove
fails "[[bench]] marks an exported function" "$COVE" emit stray.cove -d c
(cd "$(in_case a_test.cove '[[test]] [[bench(1)]] void both() {}\n')" &&
    fails "[[bench]] marks an exported function" "$COVE" test)

# R11: --timeout still stops a benchmark.
cat >source/slow_test.cove <<'COVE'
import std::bench;

[[bench]] void forever() {
    for (size_t i = 0;; i++) {
        bench::keep(&i);
    }
}
COVE
status=0
out=$("$COVE" test --bench --filter slow_test --timeout 1) || status=$?
test "$status" != 0
expect "timed out after 1 s"

# R12: in a comparison, a variant whose work the compiler removed prints "no time", and the other no multiple of it.
in_case a_test.cove '' >/dev/null
cat >case/source/a_test.cove <<'COVE'
import std::bench;

static unsigned char data[64];

[[bench]] void half_removed() {
    bench::Bench b = bench::compare("none", "work");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        if (b.variant() == 1) {
            for (size_t i = 0; i < n; i++) {
                bench::keep(data);
                unsigned sum = 0;

                for (size_t j = 0; j < sizeof(data); j++) {
                    sum += data[j];
                }

                bench::keep(&sum);
            }
        } else {
            for (size_t i = 0; i < n; i++) {
            }
        }
    }
}
COVE
out=$(cd case && "$COVE" test --bench)
none=$'\n''none +no time: 2\^40 iterations took under 10 ms, so the compiler removed the work'
work=$'\n''work '"$measured"$'\n'
[[ $out =~ $none && $out =~ $work ]] || { printf 'no match in:\n%s\n' "$out" >&2; exit 1; }

# spin_case NAME BODY: a project whose one benchmark, NAME, holds BODY, with spin(ns), which busy-waits ns on the clock.
spin_case() {
    in_case a_test.cove '' >/dev/null
    cat >case/source/a_test.cove <<COVE
import std::bench;
import std::libc::time;
import std::types;

static int64_t now_ns() {
    struct timespec t = {};
    (void)timespec_get(&t, TIME_UTC);

    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static void spin(int64_t ns) {
    int64_t end = now_ns() + ns;

    while (now_ns() < end) {
    }
}

[[bench]] void $1() {
$2
}
COVE
}

# R13: a first iteration of 20 ms fixes the count at 1, whose median sample is too short to time; no "no time".
spin_case cold '    static bool warm = false;
    bench::Bench b = bench::start("cold");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            if (!warm) {
                spin(20000000);
                warm = true;
            }

            bench::keep(&i);
        }
    }'
out=$(cd case && "$COVE" test --bench)
cold=$'\n''cold +too short to time: a median sample of count 1 took [0-9]+ ns, though a calibration sample of that count took 10 ms or more'$'\n'
[[ $out =~ $cold ]] || { printf 'no match in:\n%s\n' "$out" >&2; exit 1; }

# R14: each variant of a comparison calibrates its own count, so one 10^6 times faster than the other is measured too.
spin_case slow_against_fast '    bench::Bench b = bench::compare("slow", "fast");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            if (b.variant() == 0) {
                spin(1000000);
            }

            bench::keep(&i);
        }
    }'
out=$(cd case && "$COVE" test --bench)
slow=$'\n''slow '"$measured"$'\n'
fast=$'\n''fast '"$measured"'  [0-9.e+-]+x slow'$'\n'
[[ $out =~ $slow && $out =~ $fast ]] || { printf 'no match in:\n%s\n' "$out" >&2; exit 1; }
