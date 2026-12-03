# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The C names probe (docs/build.md, Checking): a name no header declares is asked of the configured C compiler, once
# per check, and the answers and the header cache's new fields are kept, so a second check runs no compiler and gives
# the same diagnostics, until a header changes.

# A C compiler that records each run, so the test can count them; the target it gives is kept in a cache of this test's
# own.
export XDG_CACHE_HOME=$PWD/cache
cat >counting-cc <<'SH'
#!/bin/sh
echo run >>"$(dirname "$0")/cc-runs"
exec cc "$@"
SH
chmod +x counting-cc
runs() {
    wc -l <cc-runs 2>/dev/null || echo 0
}

printf '#ifndef LOCAL_H\n#define LOCAL_H\nint local_get(int n);\n#define FIELD(x) 0\ntypedef int local_t;\n#define LOCAL_INT int\n#endif\n' \
    >source/local.h
printf '#define LIMIT 3\n' >source/limit.h
cat >source/main.cove <<'COVE'
#include "local.h"

int early(void) {
    return LIMIT;
}

#include "limit.h"

int main() {
#if 0
    local_get(1, 2);
#endif
    int k = local_t + LOCAL_INT;
    return local_get(LIMIT) + twise(2) + __builtin_expect(1, 1) + local_get(1, 2) + FIELD(member) + k;
}
COVE
check() {
    "$COVE" check --cc "$PWD/counting-cc" 2>&1 | grep -E ': (error|warning):' || true
}
expected="source/main.cove:14:80: error: 'local_get' takes 1 argument, but 2 were given
source/main.cove:4:12: error: 'LIMIT' is used before the preprocessor line on line 7 that brings it (spec 2.4)
source/main.cove:13:13: error: 'local_t' is a type, not a value (spec 2.4)
source/main.cove:13:23: error: 'LOCAL_INT' is a type, not a value (spec 2.4)
source/main.cove:14:31: error: 'twise' is not declared (spec 2.4)"
# One run names the target, one decides the `#if 0`, which drops its call, and one asks about the names.
[ "$(check)" == "$expected" ]
[ "$(runs)" -eq 3 ]
[ -f build/debug/c/cove-c-probe.cache ]
[ -z "$(find build -name 'cove-probe-*')" ]

# The second check reads the caches, and runs no compiler: the `#if 0` is still decided, the function-like macro still
# exempts its argument, and the type names are still types.
[ "$(check)" == "$expected" ]
[ "$(runs)" -eq 3 ]

# Moving the preprocessor lines keeps the caches; a header's edit asks the compiler again, both questions.
sed -i '1i\\' source/main.cove
[ "$(check)" == "source/main.cove:15:80: error: 'local_get' takes 1 argument, but 2 were given
source/main.cove:5:12: error: 'LIMIT' is used before the preprocessor line on line 8 that brings it (spec 2.4)
source/main.cove:14:13: error: 'local_t' is a type, not a value (spec 2.4)
source/main.cove:14:23: error: 'LOCAL_INT' is a type, not a value (spec 2.4)
source/main.cove:15:31: error: 'twise' is not declared (spec 2.4)" ]
[ "$(runs)" -eq 3 ]
printf 'int extra(void);\n' >>source/local.h
check >/dev/null
[ "$(runs)" -eq 5 ]

# New flags ask again too, the target among them.
"$COVE" check --cc "$PWD/counting-cc" --cflag -DCOVE_PROBE_TEST >/dev/null 2>&1 || true
[ "$(runs)" -eq 8 ]

# The C compiler's own preprocessor decides what a use sees: with gcc, a branch for clang is skipped, though libclang
# reads it, and a builtin only clang has is no error there.
if command -v gcc >/dev/null; then
    printf 'int main() {\n#ifdef __clang__\n    __builtin_assume(1);\n#endif\n    return 0;\n}\n' >source/main.cove
    [ -z "$("$COVE" check --cc gcc 2>&1)" ]
fi

# The compiler's errors on the lines it preprocesses are reported at their places, apart from its output.
cat >source/main.cove <<'COVE'
import c "stdio.h";
import c "stdlib.h";
import c "string.h";

#if 1
#error boom
#endif

int main() {
    return 0;
}
COVE
fails "source/main.cove:6:2: error: #error boom" "$COVE" check
[[ $stderr != *"failed"* ]]
