# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# What the frontend reads of C it cannot see on its own (docs/build.md, Checking): the C compiler decides which lines
# `#if` keeps, once per change, and the generated C holds the kept lines without the conditionals.

# The fixture's net/greet.cove declares `loud` under `#ifndef QUIET_GREET`, and its greeting.h defines GREETING under
# `#ifndef GREETING`.
"$COVE" build
prints "hello from greet" build/debug/app
grep -q 'loud' build/debug/c/net__greet.c
! grep -q '^#if' build/debug/c/net__greet.c
[ -f build/debug/c/cove-c-kept.cache ]

# An unchanged program is decided from the cache: no `-E` run rewrites it.
touch -d '2001-01-01' build/debug/c/cove-c-kept.cache
"$COVE" check
[ "$(stat -c %Y build/debug/c/cove-c-kept.cache)" = "$(date -d '2001-01-01' +%s)" ]

# The build's flags decide: with QUIET_GREET defined, the line goes, and GREETING's definition by the flag stays.
"$COVE" build --cflag '-DGREETING="hi"' --cflag -DQUIET_GREET
prints "hi from greet" build/debug/app
! grep -q 'loud' build/debug/c/net__greet.c

# A header's edit that flips an `#if` decides it again, also with clang, whose `-E` output names pseudo-files.
cp source/main.cove main.cove.saved
cat >source/main.cove <<'COVE'
import c "flags.h";
import c "stdio.h";

int main() {
#ifdef FAST
    printf("fast\n");
#else
    printf("slow\n");
#endif
    return 0;
}
COVE
for cc in cc $(command -v clang); do
    printf '#define FAST 1\n' >source/flags.h
    "$COVE" build --cc "$cc"
    prints "fast" build/debug/app
    : >source/flags.h
    "$COVE" build --cc "$cc"
    prints "slow" build/debug/app
done

# `-P` among the flags leaves out no line marker the `-E` run reads, which tell its two modules' answers apart, and a
# compiler that writes none cannot tell, each time: its answer is not kept.
cat >source/main.cove <<'COVE'
import c "flags.h";
import c "stdio.h";
import net::greet;

int main() {
#ifdef FAST
    printf("fast\n");
#endif
    greet::hello();
    return 0;
}
COVE
printf '#define FAST 1\n' >source/flags.h
"$COVE" build --cflag -P
prints $'fast\nhello from greet' build/debug/app
printf '#!/bin/sh\nexec cc -P "$@"\n' >nomarks
chmod +x nomarks
for run in 1 2; do
    fails "Cove needs the C compiler to tell which lines '#if' keeps, and './nomarks' writes no line marker that names" \
        "$COVE" build --cc ./nomarks
done
mv main.cove.saved source/main.cove

# The editor index names each run of lines the build skips by its first and last line.
cat >source/net/greet.cove <<'COVE'
import c "stdio.h";

#ifdef NEVER
int unused_one(void);
int unused_two(void);
#endif

void hello() {
    printf("hello from greet\n");
}
COVE
"$COVE" check --index | grep -qx $'skip\tsource/net/greet.cove\t4\t5'

# libclang's answers about macro calls are kept: a second check gives the same diagnostics and rewrites no cache.
printf 'struct vec_int { int n; };\n#define VEC(T) struct vec_##T\n#define DECLARE_INIT(name, v) int name = (v)\n' \
    >source/shapes.h
cat >source/main.cove <<'COVE'
import c "shapes.h";

int main() {
    VEC(int) v = { 1 };
    VEC(int) *p = &v;
    p.nope;
    DECLARE_INIT(started, strat());
    return started;
}
COVE
out=$("$COVE" check 2>&1 || true)
[[ $out == *"'struct vec_int' has no member named 'nope'"* ]]
[[ $out == *"'strat' is not declared"* ]]
touch -d '2001-01-01' build/debug/c/cove-c-macros.cache
[ "$("$COVE" check 2>&1 || true)" == "$out" ]
[ "$(stat -c %Y build/debug/c/cove-c-macros.cache)" = "$(date -d '2001-01-01' +%s)" ]

# A macro that names a type is a name the index records, to its definition.
"$COVE" check --index 2>/dev/null | grep -q $'^use\tsource/main.cove\t4\t5\t3\t'
