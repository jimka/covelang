# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# libclang finds a quoted header where the C compiler does, beside cove_types.h and then on the -I list, so a header
# of the same name in the project directory is not read instead (CLAUDE.md, architecture step 6).
printf 'struct Cfg { int real; };\n' >source/cfg.h
printf 'struct Cfg { int other; };\n' >cfg.h
printf 'import c "cfg.h";\nint main() { struct Cfg c = { .real = 1 }; return c.real - 1; }\n' >source/main.cove
"$COVE" build
