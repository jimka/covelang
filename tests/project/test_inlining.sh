source "$(dirname "$0")/lib.sh"

# Copies of calc's bodies live in calc's header, so editing a copied body compiles main again.
printf 'inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\nint other() { return 1; }\n' >source/calc.cove
printf 'import calc;\nimport c "stdio.h";\n\nint main() {\n    int n = 0;\n    [[inline]] n = calc::add(calc::twice(2), 1);\n    printf("%%d\\n", n);\n\n    return 0;\n}\n' >source/main.cove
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
# function definition, inline or not.
for specifier in constexpr thread_local 'alignas(16)'; do
    printf '%s inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\n' "$specifier" >source/calc.cove
    fails "source/calc.cove:1:" "$COVE" build --cc cc
    [[ $stderr == *"C compiler 'cc' failed"* ]]
done
