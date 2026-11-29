# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# defer (spec 7.12) in a test build: the renamed `main` ends with `return 0;`, which comes after its deferred statements.
cat >source/main.cove <<'COVE'
int done;

int main() {
    defer done = 1;
}
COVE

cat >source/main_test.cove <<'COVE'
import main as app;
import std::test;

[[test]] void defers_before_the_added_return() {
    test::equal<int>(app::main(), 0);
    test::equal<int>(app::done, 1);
}
COVE

"$COVE" test | grep -q '^1 passed, 0 failed, 0 skipped$'

# Each copy of a deferred statement keeps its own line: two copies here, none at the `}` after a `return`.
cat >lines.cove <<'COVE'
import std::io;

int f(int x) {
    defer io::write_line("left");

    if (x) {
        return 1;
    }

    return 2;
}
COVE

"$COVE" emit -d lines-c lines.cove
test "$(grep -c '^#line 4 ' lines-c/lines.c)" = 2
