# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The C names question (docs/build/commands.md, Checking): a name no header declares is asked of libclang after the
# module's C file, and the answers, with the lines `#if` keeps, are kept, so a second check asks nothing again but the
# header note's recheck, which is not kept, and gives the same diagnostics, the note naming a C library function's
# header too, until a header changes.

# The header cache of this script's runs alone, as the checks of a run write the run's at once.
export XDG_CACHE_HOME=$PWD/xdg

printf '#ifndef LOCAL_H\n#define LOCAL_H\nint local_get(int n);\n#define FIELD(x) 0\ntypedef int local_t;\n#define LOCAL_INT int\n#endif\n' \
    >source/local.h
printf '#define LIMIT 3\n' >source/limit.h
cat >source/main.cove <<'COVE'
import c "local.h"; import c "limit.h";

int early(void) {
    return LIMIT;
}

void copy(char *to) { memcpy(to, "a", 1); }

int main() {
#if 0
    local_get(1, 2);
#endif
    int k = local_t + LOCAL_INT;
    return local_get(LIMIT) + twise(2) + __builtin_expect(1, 1) + local_get(1, 2) + FIELD(member) + k;
}
COVE
check() {
    "$COVE" check 2>&1 | grep -E ': (error|warning|note):' || true
}
caches() {
    { stamps build/debug/c | grep '^cove-c-kept\.cache'; stamps "$(header_cache)" | grep '\.answers '; } | sort
}
expected="source/main.cove:14:80: error: 'local_get' takes 1 argument, but 2 were given
source/main.cove:7:23: error: 'memcpy' is not declared (spec 2.4)
source/main.cove:7:23: note: 'memcpy' is declared in modules 'std::libc', 'std::libc::string', which this file does not import (spec 2.5)
source/main.cove:7:23: note: the C compiler knows 'memcpy' as a function of the C library that \"string.h\" declares: write 'import c \"string.h\";' (spec 2.4)
source/main.cove:13:13: error: 'local_t' is a type, not a value (spec 2.4)
source/main.cove:13:23: error: 'LOCAL_INT' is a type, not a value (spec 2.4)
source/main.cove:14:31: error: 'twise' is not declared (spec 2.4)"
[ "$(check)" == "$expected" ]
[ "$(caches | wc -l)" -eq 2 ]

# The second check reads the caches and writes neither: the `#if 0` is still decided, the function-like macro still
# exempts its argument, and the type names are still types.
before=$(caches)
[ "$(check)" == "$expected" ]
[ "$(caches)" == "$before" ]

# Moving the lines keeps the caches; a header's edit asks again, both questions.
sed -i '1i\\' source/main.cove
[ "$(check)" == "source/main.cove:15:80: error: 'local_get' takes 1 argument, but 2 were given
source/main.cove:8:23: error: 'memcpy' is not declared (spec 2.4)
source/main.cove:8:23: note: 'memcpy' is declared in modules 'std::libc', 'std::libc::string', which this file does not import (spec 2.5)
source/main.cove:8:23: note: the C compiler knows 'memcpy' as a function of the C library that \"string.h\" declares: write 'import c \"string.h\";' (spec 2.4)
source/main.cove:14:13: error: 'local_t' is a type, not a value (spec 2.4)
source/main.cove:14:23: error: 'LOCAL_INT' is a type, not a value (spec 2.4)
source/main.cove:15:31: error: 'twise' is not declared (spec 2.4)" ]
[ "$(caches)" == "$before" ]
printf 'int extra(void);\n' >>source/local.h
check >/dev/null
[ "$(comm -13 <(echo "$before") <(caches) | wc -l)" -eq 2 ]

# libclang's errors on the lines it preprocesses are reported at their places.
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
fails "source/main.cove:6:2: error: boom" "$COVE" check
[[ $stderr != *"cannot parse"* ]]

# The header note's recheck is asked again at each check, never read from the cache: a `stdlib.h` of the project's own
# that declares nothing, found first, leaves the note out, and deleting it brings the note back; so with the note
# naming std's modules, which read the same header.
printf 'int main() {\n    return abs(-1);\n}\n' >source/main.cove
echo '// declares nothing' >source/stdlib.h
abs_error="source/main.cove:2:12: error: 'abs' is not declared (spec 2.4)"
[ "$(check)" == "$abs_error" ]
rm source/stdlib.h
[ "$(check)" == "$abs_error
source/main.cove:2:12: note: 'abs' is declared in modules 'std::libc', 'std::libc::stdlib', which this file does not import (spec 2.5)
source/main.cove:2:12: note: the C compiler knows 'abs' as a function of the C library that \"stdlib.h\" declares: write 'import c \"stdlib.h\";' (spec 2.4)" ]

# A question's answer does not depend on whether libclang kept a precompiled preamble of the C file's headers, which
# needs the C directory, nor on a working directory reached through a symbolic link: with a header the project names by
# a relative directory, the method on its struct is found and libclang's reason names the header as the C file's parse
# does, with the C directory writable, read-only, or reached through a link (plans/implemented/cold-header-reading.md).
cat >source/pair.h <<'C'
#ifndef PAIR_H
#define PAIR_H
struct cpair { int a; int b; };
[[maybe_unused]] static struct cpair g_pairs[2] = { { 3, 4 }, { 5, 6 } };
#define PAIR_AT(i) (g_pairs[i])
struct { int a; } anon_global;
#define BADF(x) (anon_global + (x))
#endif
C
cat >source/main.cove <<'COVE'
import c "pair.h";

impl struct cpair {
    void swap() {
        int t = self.a;
        self.a = self.b;
        self.b = t;
    }
}

int main() {
    PAIR_AT(1).swap();
    auto b = BADF(1);
    return g_pairs[1].a + b.q;
}
COVE
index() {
    rm -rf "$XDG_CACHE_HOME"
    "$COVE" check --index 2>&1
}
written=$(index)
[[ $written == *"(unnamed struct at source/pair.h:6:1)"* ]]
[[ $written != *"no member named 'swap'"* ]]
chmod a-w build/debug/c
read_only=$(index)
chmod u+w build/debug/c
[ "$read_only" == "$written" ]
ln -s "$PWD" linked
[ "$(cd linked && index)" == "$written" ]
