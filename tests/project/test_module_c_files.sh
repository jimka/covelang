# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Each module's generated C holds the headers of its own C file only (spec 2.4): a header that only a test file
# imports does not reach the code under test, whose local `quiet` its macro would otherwise replace.
cat >source/calm.cove <<'COVE'
int level() {
    int quiet = 0;

    return quiet;
}
COVE
printf '#define quiet 1\n' >source/testcfg.h
cat >source/calm_test.cove <<'COVE'
import std::test;
import c "testcfg.h";
import calm;

[[test]] void level_is_zero() { test::equal<int>(calm::level(), quiet - 1); }
COVE
"$COVE" test >/dev/null

# A type is defined in the types header of its own module's import cycle, which only the modules whose C reaches it
# include: editing a struct of solo, which only main imports, compiles main again, not net::greet.
rm source/calm.cove source/calm_test.cove source/testcfg.h
printf 'struct Point { int x; }\n\nint origin() { struct Point p = { 0 }; return p.x; }\n' >source/solo.cove
sed -i 's/^import net::greet;/import net::greet;\nimport solo;/' source/main.cove
"$COVE" build
test -e build/debug/c/solo.types.cove.h
test "$(grep -c '#include "' build/debug/c/cove_types.h)" = 0
sed -i 's/int x;/int x; int y;/' source/solo.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'main.o\nsolo.o')"

# A module's header leaves a Cove declaration to its C file's only where an `import c` header declares it, which its
# importers read too; an own `#include` reaches the module alone, so the header still declares the name (spec 3.6).
printf 'int on_own(int code);\n' >source/own_events.h
printf '#include "own_events.h"\n\n[[export("on_own")]] int own_handle(int code) { return code; }\n' >source/own.cove
sed -i 's/^import solo;/import solo;\nimport own;/' source/main.cove
"$COVE" build
grep -q '^int on_own(int code);$' build/debug/c/own.cove.h

# A prototype with an attribute stays in the header beside a compatible `import c` declaration, which may lack it, so
# importers' calls see it; a variable's declaration carries none, and C's stands for it (spec 3.6).
printf 'void on_stop(int code);\nextern int stop_count;\n' >source/stops.h
cat >source/stopper.cove <<'COVE'
import c "stdlib.h";
import c "stops.h";

[[export("stop_count")]] [[maybe_unused]] int stops = 0;

[[noreturn]] [[export("on_stop")]] void stop(int code) {
    exit(code);
}
COVE
sed -i 's/^import own;/import own;\nimport stopper;/' source/main.cove
"$COVE" build
grep -q 'void on_stop(int code);$' build/debug/c/stopper.cove.h
test "$(grep -c 'stop_count' build/debug/c/stopper.cove.h)" = 0
