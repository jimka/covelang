# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

cache=build/debug/c/cove-c-headers.cache

# A program whose modules import no header writes the cache too: Cove's -D_DEFAULT_SOURCE is a C name of every module,
# so they share a C file (spec 2.4).
printf 'int main() { return 0; }\n' >source/main.cove
"$COVE" emit
test -s "$cache"

# cfg.h includes its private _cfg.h, whose function's result must be used (spec 6.1), and the public other.h.
printf '#include "_cfg.h"\n#include "other.h"\n' >source/cfg.h
printf '[[nodiscard]] int cfg_get(void);\n' >source/_cfg.h
printf '[[nodiscard]] int other_get(void);\n' >source/other.h
printf 'import c "cfg.h";\nint main() { cfg_get(); other_get(); return 0; }\n' >source/main.cove

# stamp: the cache file's modification time; a run that rewrites the cache changes it.
stamp() {
    find "$cache" -printf '%T@\n'
}

# The first run reads the headers and writes the cache; the next ones read it and leave it alone.
test "$(warns cfg_get "$COVE" emit)" = yes
test -s "$cache"
before=$(stamp)
test "$(warns cfg_get "$COVE" emit)" = yes
sed -i 's/return 0;/return 1;/' source/main.cove
test "$(warns cfg_get "$COVE" emit)" = yes
test "$(stamp)" = "$before"

# A header that fails leaves the cache as it was, and undoing the edit reuses it.
echo '#error broken' >>source/_cfg.h
fails "broken" "$COVE" emit
test "$(stamp)" = "$before"
sed -i '/#error/d' source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = yes
test "$(stamp)" = "$before"

# A prefixed string literal in a macro's replacement list is no name it uses, so the cache's macro line, which writes
# those names as a word, holds no literal (CName::uses).
mkdir wide
printf '#define WIDE L"a, b"\n#define PAIR(x) L"x y" x\n' >wide/wide.h
printf 'import c "wide.h";\nint main(void) { return 0; }\n' >wide/main.cove
"$COVE" emit wide/main.cove -d wide/c
test "$(grep '^macro ' wide/c/cove-c-headers.cache | grep -c 'L"')" = 0

# An edit of a header the imported one includes is seen.
printf 'int cfg_get(void);\n' >source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = no

# So is a flag that changes what the headers declare, in both directions.
printf '#ifdef KEEP\n[[nodiscard]]\n#endif\nint cfg_get(void);\n' >source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = no
test "$(warns cfg_get "$COVE" emit --cflag -DKEEP)" = yes
test "$(warns cfg_get "$COVE" emit)" = no

# Strict and transitive readings are kept apart: only transitive visibility makes other.h's names visible, so only a
# strict reading warns that other_get is not (spec 2.4).
hidden() {
    "$@" 2>&1 >/dev/null | grep -q "'other_get' is not visible here" && echo yes || echo no
}
test "$(hidden "$COVE" emit)" = yes
test "$(hidden "$COVE" emit --c-visibility transitive)" = no
test "$(hidden "$COVE" emit)" = yes

# A second module with a header of its own adds a context: read once, then from the cache.
before=$(stamp)
printf '[[nodiscard]] int more_get(void);\n' >source/more.h
printf 'import c "more.h";\nexport c "more.h";\n' >source/more.cove
printf 'import c "cfg.h";\nimport more;\nint main() { more::more_get(); return 0; }\n' >source/main.cove
test "$(warns more_get "$COVE" emit)" = yes
test "$(stamp)" != "$before"
before=$(stamp)
test "$(warns more_get "$COVE" emit)" = yes
test "$(stamp)" = "$before"

# A run that reads the cache writes the same C as the run that read the headers: the macro CP has the type of its
# expansion (spec 2.4) and a member that points to a struct is auto-derefed (spec 4.1), a member named like a
# command-line macro is left to C, and `<assert.h>`'s assert prints its Cove text (spec 7.4).
printf 'struct cnode { int v; };\nstruct cpair { int a; struct cnode *next; };\n' >source/pair.h
printf 'extern struct cpair cp;\n#define CP (&cp)\n' >>source/pair.h
printf 'import c "assert.h";\nimport c "pair.h";\n' >source/main.cove
printf 'int main() { assert(cp.a == 0);\nreturn CP.a + cp.next.v + cp.memb; }\n' >>source/main.cove
"$COVE" emit --cflag -Dmemb=a
grep -q 'CP->a + cp.next->v + cp.memb' build/debug/c/main.c
grep -q 'cove_assert__("cp.a == 0"' build/debug/c/main.c
cp -r build/debug/c fresh
before=$(stamp)
"$COVE" emit --cflag -Dmemb=a
test "$(stamp)" = "$before"
diff -r -x cove-c-headers.cache fresh build/debug/c

# A cache that was edited or cut short is not read: the run reads the headers again and writes the same cache.
cp "$cache" saved
sed -i 's/^context [0-9]*/context 0/' "$cache"
"$COVE" emit --cflag -Dmemb=a
cmp saved "$cache"
head -c 100 saved >"$cache"
"$COVE" emit --cflag -Dmemb=a
cmp saved "$cache"
diff -r -x cove-c-headers.cache fresh build/debug/c

# The files that tell `<assert.h>`'s assert are listed too, also those no module's header reaches: sys/assert.h first
# takes its assert from vendor/assert.h, which the module imports, then defines one of its own (spec 7.4).
mkdir -p sys/vendor
printf '#define assert(e) ((void)(e))\n' >sys/vendor/assert.h
printf '#include "vendor/assert.h"\n' >sys/assert.h
printf 'import c "vendor/assert.h";\nint main() { assert(1 == 1);\nreturn 0; }\n' >source/main.cove
"$COVE" emit --cflag "-isystem$PWD/sys"
grep -q cove_assert__ build/debug/c/main.c
printf '#define assert(e) ((void)(e))\n' >sys/assert.h
"$COVE" emit --cflag "-isystem$PWD/sys"
test "$(grep -c cove_assert__ build/debug/c/main.c)" = 0

# Runs that read the same headers write the same cache, wherever its tags are in memory: with sixteen structs, a
# writer that followed their addresses would write another order in most runs, so five runs nearly always catch it.
for i in $(seq 16); do printf 'struct s%d { int v; };\n' "$i"; done >source/many.h
printf 'import c "many.h";\nint main() { return 0; }\n' >source/main.cove
"$COVE" emit
cp "$cache" saved

for _ in 1 2 3 4 5; do
    rm "$cache"
    "$COVE" emit
    cmp saved "$cache"
done

# `cove run` on a file keeps its cache in its build directory under $XDG_CACHE_HOME/cove/run, one per source file:
# the second run reads it and leaves it alone.
mkdir solo solo2
printf '[[nodiscard]] static inline int solo_get(void) { return 0; }\n' >solo/solo.h
printf 'import c "solo.h";\nint main() { solo_get(); return 0; }\n' >solo/main.cove
cp solo/solo.h solo/main.cove solo2/
export XDG_CACHE_HOME=$PWD/xdg
test "$(warns solo_get "$COVE" run solo/main.cove)" = yes
test "$(find xdg/cove/run -name '*.cache' | wc -l)" = 1
cache=$(find xdg/cove/run -name '*.cache')
before=$(stamp)
test "$(warns solo_get "$COVE" run solo/main.cove)" = yes
test "$(stamp)" = "$before"

# An edit of the header is seen and rewrites the cache, and another file gets a cache of its own.
printf 'static inline int solo_get(void) { return 0; }\n' >solo/solo.h
test "$(warns solo_get "$COVE" run solo/main.cove)" = no
test "$(stamp)" != "$before"
test "$(warns solo_get "$COVE" run solo2/main.cove)" = yes
test "$(find xdg/cove/run -name '*.cache' | wc -l)" = 2

# A relative XDG_CACHE_HOME is ignored for $HOME/.cache, and so is a relative HOME, which leaves no lasting cache.
XDG_CACHE_HOME=rel HOME=$PWD/home "$COVE" run solo/main.cove
test ! -e rel
test "$(find home/.cache/cove/run -name '*.cache' | wc -l)" = 1
env -u XDG_CACHE_HOME HOME=rel "$COVE" run solo/main.cove
test ! -e rel

# A home where no directory can be made turns the cache off: the run succeeds and says nothing, as solo.h has no
# nodiscard function.
printf 'static inline int solo_get(void) { return 0; }\n' >solo/solo.h
err=$(env -u XDG_CACHE_HOME HOME=/dev/null "$COVE" run solo/main.cove 2>&1 >/dev/null)
test -z "$err"

# A macro's value and an enumeration constant's enum (spec 7.13) are read back from the cache as they were written: a
# warm run reports what a cold one does.
mkdir -p exact
printf '#define LIMIT 256\nenum c_color { C_RED, C_GREEN };\n' >exact/exact.h
printf '%s\n' 'import c "exact.h";' 'static void paint([[exact]] enum c_color c) { (void)c; }' \
    'static void byte([[exact]] unsigned char b) { (void)b; }' \
    'int main() { paint(C_RED); byte(LIMIT); return 0; }' >exact/main.cove
cold=$("$COVE" emit exact/main.cove -d exact/c 2>&1 >/dev/null || true)
test -s exact/c/cove-c-headers.cache
warm=$("$COVE" emit exact/main.cove -d exact/c 2>&1 >/dev/null || true)
test "$cold" = "$warm"
grep -q "argument 1 of 'byte' is the constant 256" <<<"$warm"
test "$(grep -c 'error' <<<"$warm")" = 1

# A tag of each definition, and the tag of a C file that only declares it with the definitions it names, are read
# back from the cache as they were written, as is the answer whether a mocked C function returns, for one whose
# parameter has a type Cove does not model too (spec 2.4, 7.9).
cp -r "$(dirname "$0")/../run/c_tag_definitions" tags
cp -r "$(dirname "$0")/../diagnostics/c_tag_definitions" tags_bad
cold=$("$COVE" run tags/main.cove)
cache=$(ls -t $(find xdg/cove/run -name cove-c-headers.cache) | head -1)  # the run's just written
before=$(stamp)
warm=$("$COVE" run tags/main.cove)
test "$cold" = "$(cat tags/expected.txt)"
test "$warm" = "$cold"
test "$(stamp)" = "$before"
cold=$("$COVE" emit tags_bad/main.cove -d tags_bad/c 2>&1 >/dev/null || true)
warm=$("$COVE" emit tags_bad/main.cove -d tags_bad/c 2>&1 >/dev/null || true)
test "$cold" = "$warm"
test "$(grep -c "'a.h' and 'b.h' define it" <<<"$warm")" = 2
mkdir -p returns/source
printf '[project]\nname = "returns"\n' >returns/cove.project
printf '[[gnu::noreturn]] void park(void);\nstatic inline void take_half(_Float16 h) { (void)h; }\n' \
    >returns/source/park.h
printf 'import std::test;\nimport c "park.h";\n\n[[test]] void t() {\n    test::unmock(park);\n    test::unmock(take_half);\n}\n' \
    >returns/source/park_test.cove
cold=$(cd returns && "$COVE" test 2>&1 || true)
test -s returns/build/debug-test/c/cove-c-macros.cache
warm=$(cd returns && "$COVE" test 2>&1 || true)
test "$cold" = "$warm"
grep -q "cannot mock 'park': it does not return" <<<"$warm"
[[ $warm != *"take_half"* ]]

# The records of each macro by the place it takes effect from, own lines' and their removals, the macro calls and
# declared names asked at their places, the members macros replace, which macros are null pointer constants, and the
# reasons of the types Cove cannot tell, and what a header line's header declares read alone or that it does not
# compile alone, are read back from the caches as they were written: a warm run prints, and reports, what a cold one
# does (spec 2.4, 4.1).
for test in macro_places macro_calls c_expression_types; do
    cp -r "$(dirname "$0")/../run/$test" "run_$test"
    cold=$("$COVE" run "run_$test/main.cove")
    warm=$("$COVE" run "run_$test/main.cove")
    test "$cold" = "$(cat "run_$test/expected.txt")"
    test "$warm" = "$cold"
done
cp -r "$(dirname "$0")/../diagnostics/macro_places" places
cp -r "$(dirname "$0")/../diagnostics/macro_collisions" collisions
cp -r "$(dirname "$0")/../diagnostics/unknown_reasons" reasons
cp -r "$(dirname "$0")/../diagnostics/c_header_guarded" guarded
cp -r "$(dirname "$0")/../diagnostics/c_header_tested_reliance" tested
for dir in places collisions reasons guarded tested; do
    cold=$("$COVE" emit "$dir/main.cove" -d "$dir/c" $(cat "$dir/flags" 2>/dev/null) 2>&1 >/dev/null || true)
    test -s "$dir/c/cove-c-headers.cache"
    warm=$("$COVE" emit "$dir/main.cove" -d "$dir/c" $(cat "$dir/flags" 2>/dev/null) 2>&1 >/dev/null || true)
    test "$cold" = "$warm"
    test "$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' <<<"$warm")" = "$(sed "s|^|$dir/|" "$dir/expected.txt")"
done

# What a macro's expansion and a module's own headers reference is read back from the caches as it was written: a warm
# run finds the unused imports a cold one does (docs/build/projects.md, warn_unused_imports).
cp -r "$(dirname "$0")/../diagnostics/unused_imports" unused
cold=$("$COVE" emit unused/main.cove -d unused/c --warn-unused-imports 2>&1 >/dev/null)
test -s unused/c/cove-c-headers.cache
test -s unused/c/cove-c-macros.cache
warm=$("$COVE" emit unused/main.cove -d unused/c --warn-unused-imports 2>&1 >/dev/null)
test "$cold" = "$warm"
test "$(grep -E '^[^ ]+: warning: ' <<<"$warm")" = "$(sed 's|^|unused/|' unused/expected.txt)"

# (The user's decision, 2026-12-03: this case relies on the search-path gap of c-headers.md, the only outside sign of a
# C file read from its section; closing that gap rewrites it.)
# Each module's C file has a section of its own, read while the files its parse read have the same text: an edit of a.h
# reads a's and main's C files again and b's from its section. A parse of b's would find inc1/_dup.h, first on the
# search path, which the cache does not notice (docs/build/compiling.md, The C header cache), so b's call of dup_get
# warns only once b.h itself changes, and libclang's answer that dup_new is not declared, kept under b's C file, holds
# as long.
mkdir -p split/inc1 split/inc2
printf 'int a_get(void);\n' >split/a.h
printf '#include "_dup.h"\n' >split/b.h
printf 'int dup_get(void);\n' >split/inc2/_dup.h
printf 'import c "a.h";\n' >split/a.cove
printf 'import c "b.h";\nint b_use(void) { dup_get(); return dup_new(); }\n' >split/b.cove
printf 'import a;\nimport b;\nint main() { return b::b_use(); }\n' >split/main.cove
emit_split() {
    "$COVE" emit split/main.cove -d split/c --cflag "-I$PWD/split/inc1" --cflag "-I$PWD/split/inc2" 2>&1 >/dev/null ||
        true
}
out=$(emit_split)
[[ $out == *"'dup_new' is not declared"* ]]
[[ $out != *"result of 'dup_get()' is unused"* ]]
printf '[[nodiscard]] int dup_get(void);\nint dup_new(void);\n' >split/inc1/_dup.h
printf '// edited\n' >>split/a.h
out=$(emit_split)
[[ $out != *"result of 'dup_get()' is unused"* ]]  # fails before the change: b's C file is parsed again
[[ $out == *"'dup_new' is not declared"* ]]        # fails before the change: the question is asked again
printf '// edited\n' >>split/b.h
out=$(emit_split)
[[ $out == *"result of 'dup_get()' is unused"* ]]
[[ $out != *"'dup_new' is not declared"* ]]

# A run that reads some C files from their sections and parses the others registers the tags as a run that parses
# them all: a and b each read a struct node of their own, c only declares it, and main reads a's (spec 2.4).
cp -r "$(dirname "$0")/../run/c_tag_definitions" mixed
"$COVE" emit mixed/main.cove -d mixed/c
same_as_cold() {
    "$COVE" emit mixed/main.cove -d mixed/c 2>warm.err
    rm -rf warm_c
    cp -r mixed/c warm_c
    rm mixed/c/*.cache
    "$COVE" emit mixed/main.cove -d mixed/c 2>cold.err
    diff -r -x '*.cache' warm_c mixed/c
    cmp warm.err cold.err
}
printf '// edited\n' >>mixed/b.h
same_as_cold
sed -i '1i // edited' mixed/a.h
same_as_cold

# clang's own typedefs come back from the cache typed: a listed one and a named variadic parameter's (spec 2.4, 7.6).
mkdir va
printf 'import c "stdarg.h" { __builtin_va_list };\n' >va/main.cove
printf 'void f(int n, ...args) { __builtin_va_list ap; (void)ap.x; (void)args.x; }\nint main(void) { return 0; }\n' \
    >>va/main.cove

for run in read cached; do
    fails "'struct __va_list_tag' has no member named 'x'" \
        "$COVE" emit va/main.cove -d va/c --cflag --target=x86_64-linux-gnu
    [[ $stderr == *"operand has type 'struct __va_list_tag[1]'"* ]]
    test -s va/c/cove-c-headers.cache
done
