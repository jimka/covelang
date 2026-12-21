# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A module with nothing to compile gets a header, but no C file and no object.
printf 'import c "stdio.h";\n' >source/empty.cove
sed -i '1i import empty;' source/main.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'main.o\nnet__greet.o')"
test -f build/debug/c/empty.cove.h
test ! -e build/debug/c/empty.c
prints "hello from greet" "$COVE" run

# Its first definition gives it a C file and an object, which the executable links.
printf '[[gnu::constructor]] static void init(void) {\n    printf("init\\n");\n}\n' >>source/empty.cove
test "$(rebuilt "$COVE" build)" = empty.o
prints "$(printf 'init\nhello from greet')" "$COVE" run

# Losing it compiles nothing, since the header is unchanged, but links again without the old object.
printf 'import c "stdio.h";\n' >source/empty.cove
test -z "$(rebuilt "$COVE" build)"
test ! -e build/debug/c/empty.c
prints "hello from greet" "$COVE" run
before=$(stamps build/debug)
"$COVE" build
test "$(stamps build/debug)" = "$before"

# Without the record of its last link, a build links once, then not again.
rm build/debug/obj/objects
linked=$(stamps build/debug | grep '^app ')
"$COVE" build
test "$(stamps build/debug | grep '^app ')" != "$linked"
before=$(stamps build/debug)
"$COVE" build
test "$(stamps build/debug)" = "$before"

# A static_assert or a preprocessor line keeps the C file, so the C compiler still sees it.
printf 'static_assert(sizeof(int) == 0);\n' >source/empty.cove
fails "static assertion failed" "$COVE" build
printf '#error stop\n' >source/empty.cove
fails "source/empty.cove:1:2: error: " "$COVE" build
[[ $stderr == *stop* ]]
fails "source/empty.cove:1:2: error: " "$COVE" check
[[ $stderr == *stop* ]]

# A single file follows the same rule, and a C file an earlier run wrote is removed.
printf 'import c "stdio.h";\n\n[[gnu::constructor]] static void init(void) {\n    printf("init\\n");\n}\n' >source/empty.cove
"$COVE" emit source/main.cove -d out
test -f out/empty.c
printf 'import c "stdio.h";\n' >source/empty.cove
"$COVE" build source/main.cove -d out -o single
test ! -e out/empty.c
test -f out/empty.cove.h
prints "hello from greet" ./single

# A project with no C file at all links again when only its link flags change.
for n in one two; do
    printf '#include <stdio.h>\nint main(void) { puts("%s"); }\n' $n >clib/$n.c
    cc -c clib/$n.c -o clib/$n.o
done
printf 'import c "stdio.h";\n' >source/main.cove
printf '[build]\nldflags = ["clib/one.o"]\n' >>cove.project
prints one "$COVE" run
sed -i 's/one\.o/two.o/' cove.project
prints two "$COVE" run
