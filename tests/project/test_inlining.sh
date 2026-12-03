# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Copies of calc's bodies live in calc's header, so editing a copied body compiles main again.
printf 'inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\nint other() { return 1; }\n' >source/calc.cove
printf 'import std::io;\nimport calc;\n\nint main() {\n    int n = 0;\n    [[inline]] n = calc::add(calc::twice(2), 1);\n    io::printf("%%d\\n", n);\n\n    return 0;\n}\n' >source/main.cove
prints 5 "$COVE" run
grep -q 'calc__add__always_inline__(calc__twice__always_inline__(2), 1)' build/debug/c/main.c
grep -q '^\[\[maybe_unused\]\] static inline int calc__twice__inline__(int x) {' build/debug/c/calc.cove.h
grep -q '^int calc__twice(int x) {' build/debug/c/calc.c

sed -i 's/2 \* x/3 * x/' source/calc.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'calc.o\nmain.o')"
prints 7 "$COVE" run

sed -i 's/a + b/b + a/' source/calc.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'calc.o\nmain.o')"

# other has no copy, so its body stays in calc.c and only calc compiles.
sed -i 's/return 1;/return 2;/' source/calc.cove
test "$(rebuilt "$COVE" build)" = calc.o

# The original keeps every specifier it was written with, so the C compiler still rejects one that C forbids on a
# function definition, inline or not; Cove rejects `alignas` on a function itself (spec 7.1).
printf 'alignas(16) inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\n' >source/calc.cove
fails "'alignas' cannot apply to a function" "$COVE" build --cc cc
for specifier in constexpr thread_local; do
    printf '%s inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\n' "$specifier" >source/calc.cove
    fails "source/calc.cove:1:" "$COVE" build --cc cc
    [[ $stderr == *"C compiler 'cc' failed"* ]]
done

# [[inline]] forces a generic's call through an always-inline copy of its own, which gcc and clang leave no function of
# at any level, beside the ordinary copy, which an unmarked call still calls at -O0 (spec 7.5). The run test's modules.
run=$(dirname "$0")/../run/inlining
cp "$run/main.cove" "$run/calc.cove" "$run/ring.cove" source/
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    for level in -O0 -O2; do
        rm -rf build
        prints "$(cat "$run/expected.txt")" "$COVE" run --cc "$cc" --cflag "$level" --cflag -pedantic-errors \
            --cflag -Werror --cflag -Wall --cflag -Wextra
        nm build/debug/obj/*.o >symbols
        # Only text symbols: a forced function's static const local is data with the function's name in it.
        test "$(grep -c ' [tT] .*__always_inline__' symbols)" = 0

        if [ "$level" = -O0 ]; then
            grep -q ' calc__picked__int$' symbols
            grep -q ' calc__Cell__put__int$' symbols
        fi
    done
done

# The C, which needs no C compiler: magnitude's inline copy forces picked, so calc's header holds that copy, guarded.
"$COVE" emit
c=build/debug/c
grep -q '^\[\[maybe_unused\]\] static int calc__picked__int(.*) {' $c/main.c
grep -q '^\[\[gnu::always_inline, maybe_unused\]\] static inline int calc__picked__int__always_inline__(.*) {' $c/calc.cove.h
grep -q '^#ifndef calc__picked__int__always_inline____copy__$' $c/calc.cove.h
grep -q '^struct calc__read__int__always_inline____ret {' $c/main.c
sed -n '/calc__Cell__put_twice__int(.*) {/,/^}/p' $c/main.c >body
grep -q 'calc__Cell__put__int__always_inline__(self, a)' body
grep -q 'calc__Cell__put__int(self, b)' body
sed -n '/calc__Cell__count_twice__char__short(.*) {/,/^}/p' $c/main.c >body
test "$(grep -c 'calc__calc__Cell__char__count_size__short__always_inline__(self, x)' body)" = 2
grep -q 'int first = calc__picked__int__always_inline__(5, 6, true);' $c/main.c
sed -n '/calc__Cell__made__int(.*) {/,/^}/p' $c/main.c | grep -q 'return calc__Cell__make__int__always_inline__(value);'
test "$(grep -c 'calc__Cell__calc__Puts__puts_of__int__always_inline__(&other)' $c/main.c)" = 2
