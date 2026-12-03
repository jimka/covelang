# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# libclang finds a quoted header where the C compiler does, beside cove_types.h and then on the -I list, so a header
# of the same name in the project directory is not read instead (ARCHITECTURE.md, step 6).
printf 'struct Cfg { int real; };\n' >source/cfg.h
printf 'struct Cfg { int other; };\n' >cfg.h
printf 'import c "cfg.h";\nint main() { struct Cfg c = { .real = 1 }; return c.real - 1; }\n' >source/main.cove
"$COVE" build

# A header the editor holds unsaved (docs/build.md, Checking): libclang reads its text, and the header cache, which
# records what each header read, is read again once the text is gone; the index lists each header the checks read.
printf 'int twice(int);\n' >source/calc.h
printf 'import c "calc.h";\n\nint main() {\n    return thrice(1) - 3;\n}\n' >source/main.cove
printf 'int twice(int);\nint thrice(int);\n' >calc.buffer
unsaved() {
    printf '%s source/calc.h\n' "$(wc -c <calc.buffer)"
    cat calc.buffer
}
out=$("$COVE" check --index --unsaved < <(unsaved) 2>&1 >index.txt)
[ -z "$out" ]
grep -q $'^use\tsource/main.cove\t4\t12\t6\tfunction\tsource/calc.h\t2\t5\t' index.txt
grep -qx $'header\tsource/calc.h' index.txt
[ "$(grep '^header' index.txt)" == "$(grep '^header' index.txt | sort -u)" ]
fails "source/main.cove:4:12: error: 'thrice' is not declared" "$COVE" check
"$COVE" check --index --unsaved < <(unsaved) >index.txt
# A cache hit lists the same headers.
[ "$(grep '^header' index.txt)" == "$("$COVE" check --index --unsaved < <(unsaved) | grep '^header')" ]

# Where Cove takes the C compiler's answers for a module that reads it, about a name no header declares or about its
# '#if' lines, the compiler reads the header as saved, which a warning at the header says, once when both are asked.
warning="source/calc.h:1:1: warning: Cove reads this header's unsaved text, but the C compiler, which Cove asks about \
'#if' lines, enum types and names it cannot find, reads it as saved; save it to have those answers follow (spec 2.4)"
printf 'import c "calc.h";\n\nint main() {\n    return thrice((int)__builtin_popcount(7u)) - 9;\n}\n' >source/main.cove
[ "$("$COVE" check --unsaved < <(unsaved) 2>&1)" == "$warning" ]
printf 'import c "calc.h";\n\nint main() {\n#ifdef NEVER\n    return 1;\n#endif\n    return thrice(1) - 3;\n}\n' \
    >source/main.cove
[ "$("$COVE" check --unsaved < <(unsaved) 2>&1)" == "$warning" ]
printf 'import c "calc.h";\n\nint main() {\n#ifdef NEVER\n    return 1;\n#endif\n' >source/main.cove
printf '    return thrice((int)__builtin_popcount(7u)) - 9;\n}\n' >>source/main.cove
[ "$("$COVE" check --unsaved < <(unsaved) 2>&1)" == "$warning" ]

# A header whose include spells it through `..`, which no -I directory names it by: libclang reads the unsaved text
# under its own path, and its declarations still belong to the header that brought them, with no visibility warning.
mkdir inc
printf 'int fourfold(int);\n' >inc/four.h
printf 'int fourfold(int);\nint fivefold(int);\n' >four.buffer
printf 'import c "../inc/four.h";\n\nint main() {\n    return fivefold(0);\n}\n' >source/main.cove
out=$("$COVE" check --unsaved < <(printf '%s %s\n' "$(wc -c <four.buffer)" "$PWD/inc/four.h"; cat four.buffer) 2>&1)
[ -z "$out" ]
