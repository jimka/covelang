# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 7.6), built with the warnings its lowering must keep quiet: -Wall wants
# [[maybe_unused]] on the wrapper of twice_sum, which only forwarding calls reach, -Wformat=2 the variants' rewritten
# format, and -Wextra [[maybe_unused]] on the va_list of ignore, which never reads it.
run=$(dirname "$0")/../run/named_varargs
cp "$run/main.cove" "$run/lib.cove" source/
prints "$(cat "$run/expected.txt")" "$COVE" run --cflag -pedantic-errors --cflag -Werror \
    --cflag -Wall --cflag -Wextra --cflag -Wformat=2

# An inline function with a named variadic parameter gets no copy, a static one's wrapper is maybe_unused, and the
# header, which declares many such functions, and the .c each include stdarg.h once.
test -z "$(grep -rl sum__inline__ build/debug/c)"
grep -q '^\[\[maybe_unused\]\] static int lib__twice_sum(int count, \.\.\.);$' build/debug/c/lib.c
test "$(grep -c '#include <stdarg.h>' build/debug/c/lib.cove.h)" = 1
test "$(grep -c '#include <stdarg.h>' build/debug/c/lib.c)" = 1
