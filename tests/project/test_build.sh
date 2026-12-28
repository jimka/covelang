# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

"$COVE"
prints "hello from greet" build/debug/app

rm -r build
(cd source/net && "$COVE")
prints "hello from greet" build/debug/app

prints "$(printf 'hello from greet\narg a\narg b')" "$COVE" run -- a b

# A single file named like a generated directory: its executable must not clash with the generated C.
cp source/main.cove source/c.cove
prints "hello from greet" "$COVE" run source/c.cove

# A single file named like a directory beside it: build names the clash instead of leaving it to the linker.
cp source/main.cove source/source.cove
fails "the executable 'source' would replace a directory; name it with -o" "$COVE" build source/source.cove
test ! -e cove-out

"$COVE" clean
test ! -e build
"$COVE" clean

"$COVE" emit
test -f build/debug/c/main.c
test -f build/debug/c/net__greet.c
test ! -e build/debug/app
"$COVE" deps | grep -qF source/net/greet.cove

# Diagnostics name files relative to the project directory, wherever cove starts.
printf 'int a__b;\n' >>source/net/greet.cove
(cd source/net && fails "source/net/greet.cove:10:5: error: identifier 'a__b'" "$COVE")

# A typed discard's value is converted to its type, as a named element's is (spec 6.3), so a wrong type is Cove's
# error at the element (spec 7.1).
printf 'struct Job {\n    int id;\n}\n\n(int, bool) halve(int v) { return v / 2, v %% 2 == 0; }\n\nint main() {\n    int n, Job _ = halve(4);\n\n    return n;\n}\n' >discard.cove
fails "discard.cove:8:16: error: cannot convert 'bool' to 'struct Job'" "$COVE" build discard.cove -o discard

# Constants that clang folds from elements of an array, which it does only below the array's initializer: an array whose
# length only the initializer gives is defined before what reads it, wherever it stands (spec 7.4).
rm -rf case
mkdir -p case
cat >case/main.cove <<'EOF'
enum Kind { A, B }

static_assert(widths[B] == 4);
static int first = widths[A];

int main() {
    switch (first + 3) {
    case widths[B]:
        return 0;
    default:
        return 1;
    }
}

const int widths[] = { 1, 4 };
EOF
"$COVE" run case/main.cove
