# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The header cache of this script's runs alone, as the checks of a run write the run's at once.
export XDG_CACHE_HOME=$PWD/xdg

# What the frontend reads of C it cannot see on its own (docs/build/commands.md, Checking): libclang decides which lines
# `#if` keeps, once per change, and the generated C holds the kept lines without the conditionals.

# The fixture's net/greet.cove declares `loud` under `#ifndef QUIET_GREET`, and its greeting.h defines GREETING under
# `#ifndef GREETING`.
"$COVE" build
prints "hello from greet" build/debug/app
grep -q 'loud' build/debug/c/net__greet.c
lacks -q '^#if' build/debug/c/net__greet.c
grep -q '^kept [01]*1' "$(header_cache)"/*.answers

# An unchanged program is decided from the cache: no question rewrites it.
touch -d '2001-01-01' "$(header_cache)"/*.answers
"$COVE" check
[ "$(stat -c %Y "$(header_cache)"/*.answers | sort -u)" = "$(date -d '2001-01-01' +%s)" ]

# The build's flags decide: with QUIET_GREET defined, the line goes, and GREETING's definition by the flag stays.
"$COVE" build --cflag '-DGREETING="hi"' --cflag -DQUIET_GREET
prints "hi from greet" build/debug/app
lacks -q 'loud' build/debug/c/net__greet.c

# A header's edit that flips an `#if` decides it again.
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
printf '#define FAST 1\n' >source/flags.h
"$COVE" build
prints "fast" build/debug/app
: >source/flags.h
"$COVE" build
prints "slow" build/debug/app

# Each module's conditionals are decided after its own headers, with `-P` among the flags too.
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
(
    export XDG_CACHE_HOME=$PWD/answers  # its own, so that every answers file is this program's
    out=$("$COVE" check 2>&1 || true)
    [[ $out == *"'struct vec_int' has no member named 'nope'"* ]]
    [[ $out == *"'strat' is not declared"* ]]
    touch -d '2001-01-01' "$(header_cache)"/*.answers
    [ "$("$COVE" check 2>&1 || true)" == "$out" ]
    [ "$(stat -c %Y "$(header_cache)"/*.answers | sort -u)" = "$(date -d '2001-01-01' +%s)" ]
)

# A macro that names a type is a name the index records, to its definition.
"$COVE" check --index 2>/dev/null | grep -q $'^use\tsource/main.cove\t4\t5\t3\t'

# A function body's '#pragma' decides no line, so the '#if' question leaves it out, which at file scope clang would
# reject, as a loop hint or, under -fopenmp, an OpenMP directive.
printf 'int main(void) {\n#ifdef NEVER\n    return 1;\n#endif\n    int s = 0;\n#pragma omp parallel for\n' >source/main.cove
printf '    for (int i = 0; i < 4; i++) {\n        s += i;\n    }\n#pragma clang loop unroll(disable)\n' >>source/main.cove
printf '    for (int i = 0; i < 4; i++) {\n        s += i;\n    }\n    return s - 12;\n}\n' >>source/main.cove
"$COVE" check --cflag -fopenmp
"$COVE" run

# The C compiler judges a length a header macro gives where `cove check` cannot (spec 7.1): one that is no constant there
# is an error of the build, whatever is written around the macro, and never a variable-length array or a wrong length.
# The deferred copy at `return` stands where the locals hide the header's names. That the last length divides by 0 is told
# by the packed struct's layout, so `cove check` reports it itself.
cat >rooms.h <<'H'
static const int k = 5;
#define K k
enum { kind = 5 };
#define KIND kind
#define DIVIDED(T) (8 / (sizeof(T) - 9) + k)
H

for room in 'K + 8' 'KIND + 8' 'DIVIDED(Packed) + 20'; do
    cat >rooms.cove <<COVE
import c "rooms.h";

struct [[gnu::packed]] Packed { long a; char c; }

int main() {
    int x = 1;
    defer { char room[$room]; (void)room; }

    if (x) {
        int k = 2;
        int kind = 2;
        return k - kind;
    }

    return 0;
}
COVE

    fails "rooms.cove:7:" "$COVE" build rooms.cove

    if [[ $room == DIVIDED* ]]; then
        [[ $stderr == *"'DIVIDED(Packed)' keeps this array's length from being a constant"* ]]
        fails "rooms.cove:7:" "$COVE" check rooms.cove
    else
        [[ $stderr == *"fields must have a constant size"* ]]
    fi
done

# A file that a module's own directive tests for is looked for in every run, so making or deleting it, without cleaning,
# decides the lines anew. Each row: the flags, the lines before main, the `#if`, the change, and what is printed before
# and after it.
mkdir -p inc inc1 inc2
printf '#define EXTRA "extra.h"\n' >inc2/names.h
: >inc2/flags.h
rows=(
    "-I inc||#if __has_include(\"extra.h\")|: >inc/extra.h|no|has"
    "-I inc||#if __has_include(\"extra.h\")|rm inc/extra.h|has|no"
    "-I inc -I inc2|import c \"names.h\";|#if __has_include(EXTRA)|: >inc/extra.h|no|has"
    "--embed-dir=$PWD/inc||#if __has_embed(\"extra.bin\")|printf x >inc/extra.bin|no|has"
    "-I inc1 -I inc2|import c \"flags.h\";|#ifdef FAST|echo '#define FAST' >inc1/flags.h|no|has"
)

for row in "${rows[@]}"; do
    IFS='|' read -r flags lines condition change before after <<<"$row"
    printf '%s\nimport c "stdio.h";\n\nint main() {\n%s\n    printf("has");\n#else\n    printf("no");\n#endif\n    return 0;\n}\n' \
        "$lines" "$condition" >late.cove
    cflags=()
    for flag in $flags; do cflags+=(--cflag "$flag"); done
    prints "$before" "$COVE" run "${cflags[@]}" late.cove
    eval "$change"
    prints "$after" "$COVE" run "${cflags[@]}" late.cove
done

# An error in one module's directives does not hide another's, nor another's declaration errors.
printf 'import one;\nimport two;\nimport three;\n\nint main() {\n    return 0;\n}\n' >source/main.cove
printf '#error first\n' >source/one.cove
printf '\n#error second\n' >source/two.cove
printf 'int third(;\n' >source/three.cove
fails "source/one.cove:1:2: error: first" "$COVE" check
[[ $stderr == *"source/two.cove:2:2: error: second"* ]]
[[ $stderr == *"source/three.cove:1:"*": error: "* ]]
rm source/one.cove source/two.cove source/three.cove

# A tested file is looked for anew also for a module the check lists the names of, and around a mark no test loads.
printf 'int main() {\n    return 0;\n}\n' >source/main.cove
printf '#if __has_include("later.h")\nint later_only() {\n    return 1;\n}\n#endif\n' >source/listed.cove
names() {
    "$COVE" check --names source/main.cove --cflag -I --cflag inc
}
names >names.txt
grep -q $'^module\tsource/listed.cove' names.txt
lacks -q 'later_only' names.txt
: >inc/later.h
names >names.txt
grep -q 'later_only' names.txt
rm inc/later.h source/listed.cove

printf 'import std::test;\n\n[[test]] void passes() {}\n' >source/some_test.cove
printf '#if __has_include("later.h")\n[[test]] void marked() {}\n#endif\n' >source/unloaded.cove
"$COVE" test --cflag -I --cflag inc
: >inc/later.h
fails "'source/unloaded.cove' is not a test file" "$COVE" test --cflag -I --cflag inc
