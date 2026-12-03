# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# main's C includes base's header because mid passes base on, so a change to base's declarations compiles main again.
printf 'int value = 1;\n' >source/base.cove
printf 'import base;\nimport other;\nexport base;\nexport other;\n' >source/mid.cove
printf 'import base;\nexport base;\n' >source/other.cove
printf 'import std::io;\nimport mid;\n\nint main() { io::printf("%%d\\n", mid::value); return 0; }\n' >source/main.cove
prints 1 "$COVE" run
echo 'int extra = 2;' >>source/base.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'base.o\nmain.o')"

# base is reached through mid and through other, but its header is included once.
test "$(grep -c '#include "base.cove.h"' build/debug/c/main.c)" = 1
