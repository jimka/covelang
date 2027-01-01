# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The cache every cove of this script shares; the checks of a run share the run's.
export XDG_CACHE_HOME=$PWD/xdg

# stamp: the cache's files with their modification times; a run that writes one changes it.
stamp() {
    stamps "$(header_cache)"
}

# sections: the cache's section files, which must exist.
sections() {
    ls "$(header_cache)"/*.section
}

# parts [NAME]: the cache's part files, or those that declare NAME.
parts() {
    grep -lE "^(typedef|value|macro) .* ${1-.*} " "$(header_cache)"/*.part || true
}

# A program whose modules import no header writes the cache too: Cove's -D_DEFAULT_SOURCE is a C name of every module,
# so they share a C file (spec 2.4).
printf 'int main() { return 0; }\n' >source/main.cove
"$COVE" emit
sections >/dev/null

# cfg.h includes its private _cfg.h, whose function's result must be used (spec 6.1), and the public other.h.
printf '#include "_cfg.h"\n#include "other.h"\n' >source/cfg.h
printf '[[nodiscard]] int cfg_get(void);\n' >source/_cfg.h
printf '[[nodiscard]] int other_get(void);\n' >source/other.h
printf 'import c "cfg.h";\nint main() { cfg_get(); other_get(); return 0; }\n' >source/main.cove

# The first run reads the headers and writes the cache; the next ones read it and leave it alone.
test "$(warns cfg_get "$COVE" emit)" = yes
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
test "$(grep -h '^macro ' $(parts) | grep -c 'L"')" = 0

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
diff -r fresh build/debug/c

# A section or part file that was edited or cut short is not read: the run reads the headers again and writes the same file.
rm -rf "$(header_cache)"
"$COVE" emit --cflag -Dmemb=a
cp -r "$(header_cache)" saved

for file in $(sections) $(parts); do
    printf 'x' >>"$file"
done

"$COVE" emit --cflag -Dmemb=a
diff -r saved "$(header_cache)"

for file in $(sections) $(parts); do
    truncate -s 100 "$file"
done

"$COVE" emit --cflag -Dmemb=a
diff -r saved "$(header_cache)"
diff -r fresh build/debug/c
rm -r saved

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
rm -rf "$(header_cache)"
"$COVE" emit
cp -r "$(header_cache)" saved

for _ in 1 2 3 4 5; do
    rm -r "$(header_cache)"
    "$COVE" emit
    diff -r saved "$(header_cache)"
done

# Programs share the cache: a program that imports the headers another one read reads them from its sections, as the
# names they include and test find no file in either's own -I directories (docs/build/compiling.md, The C header
# cache). clang's stddef.h and glibc's unistd.h test names with __has_include, plainly, so they are kept.
mkdir p1 p2
printf 'import c "stdio.h";\nimport c "unistd.h";\nint main() { return 0; }\n' >p1/main.cove
cp p1/main.cove p2/
"$COVE" emit p1/main.cove -d p1/c
grep -rq /stddef.h "$(header_cache)"
grep -rq bits/unistd_ext.h "$(header_cache)"
before=$(stamp)
"$COVE" emit p2/main.cove -d p2/c
test "$(stamp)" = "$before"

# A program whose own stdio.h comes first reads it, and the program without one then reads the system's again.
mkdir p3
printf '[[nodiscard]] int own_get(void);\n' >p3/stdio.h
printf 'import c "stdio.h";\nint main() { own_get(); return 0; }\n' >p3/main.cove
test "$(warns own_get "$COVE" emit p3/main.cove -d p3/c)" = yes
test -z "$("$COVE" emit p1/main.cove -d p1/c 2>&1)"

# A header added beside the file that includes another, which a quoted `#include` searches first, is seen.
mkdir -p p4/sub
printf '#include "_b.h"\n' >p4/sub/a.h
printf 'int b_get(void);\n' >p4/_b.h
printf 'import c "sub/a.h";\nint main() { b_get(); return 0; }\n' >p4/main.cove
test "$(warns b_get "$COVE" emit p4/main.cove -d p4/c)" = no
printf '[[nodiscard]] int b_get(void);\n' >p4/sub/_b.h
test "$(warns b_get "$COVE" emit p4/main.cove -d p4/c)" = yes

# So is a file that a header tests with __has_include, once it exists.
mkdir p5
printf '#if __has_include("extra.h")\n[[nodiscard]]\n#endif\nint base(void);\n' >p5/h.h
printf 'import c "h.h";\nint main() { base(); return 0; }\n' >p5/main.cove
test "$(warns base "$COVE" emit p5/main.cove -d p5/c)" = no
: >p5/extra.h
test "$(warns base "$COVE" emit p5/main.cove -d p5/c)" = yes

# A header that tests a name through a macro, which Cove cannot tell without the preprocessor, keeps its C file out of
# the cache: each run reads it again.
mkdir p6
printf '#define EXTRA "extra.h"\n#if __has_include(EXTRA)\n[[nodiscard]]\n#endif\nint base(void);\n' >p6/h.h
cp p5/main.cove p6/
test "$(warns base "$COVE" emit p6/main.cove -d p6/c)" = no
test -z "$(grep -rl p6/h.h "$(header_cache)")"
: >p6/extra.h
test "$(warns base "$COVE" emit p6/main.cove -d p6/c)" = yes

# Programs that write the cache at once each get their own warnings, and leave no file half written.
emit_all() {
    local dir pids=()

    for dir in p1 p2 p3 p4; do
        "$COVE" emit "$dir/main.cove" -d "$dir/c" 2>"$dir.err" &
        pids+=($!)
    done

    for pid in "${pids[@]}"; do
        wait "$pid"
    done

    test ! -s p1.err
    test ! -s p2.err
    grep -q "result of 'own_get()' is unused" p3.err
    grep -q "result of 'b_get()' is unused" p4.err
    test -z "$(find "$(header_cache)" -name '*.tmp')"
}
emit_all
emit_all

# The value of CPATH, which adds a directory to the -I ones, is part of the key: each run reads its own cp.h.
mkdir -p cp/a cp/b
printf '[[nodiscard]] int cp_get(void);\n' >cp/a/cp.h
printf 'int cp_get(void);\n' >cp/b/cp.h
printf 'import c "cp.h";\nint main() { cp_get(); return 0; }\n' >cp/main.cove
test "$(warns cp_get env CPATH="$PWD/cp/a" "$COVE" emit cp/main.cove -d cp/c)" = yes
test "$(warns cp_get env CPATH="$PWD/cp/b" "$COVE" emit cp/main.cove -d cp/c)" = no

# A header found in a CPATH directory is looked up there too: one added ahead of the system's stdio.h is seen.
mkdir -p q/dir
printf 'import c "stdio.h";\nint main() { own_get(); return 0; }\n' >q/main.cove
fails "'own_get' is not declared" env CPATH="$PWD/q/dir" "$COVE" emit q/main.cove -d q/c
printf '[[nodiscard]] int own_get(void);\n' >q/dir/stdio.h
test "$(warns own_get env CPATH="$PWD/q/dir" "$COVE" emit q/main.cove -d q/c)" = yes

# C_INCLUDE_PATH's directories are system ones, whose headers' errors clang drops, so a section read with them is not
# one read with the same directory from CPATH.
mkdir -p r/dir
printf 'static int *r_pointer = 1;\n' >r/dir/r.h
printf 'import c "r.h";\nint main() { return 0; }\n' >r/main.cove
env C_INCLUDE_PATH="$PWD/r/dir" "$COVE" check r/main.cove
fails "incompatible integer to pointer conversion" env CPATH="$PWD/r/dir" "$COVE" check r/main.cove

# A header is kept only where its text tells every file it makes clang look up besides its #include lines: each
# __has_include a plain test of a name on an #if or #elif line, after no macro call, which the cache looks up from the
# header's directory, and none of the words `??/`, embed, __has_embed, dependency and include_alias, nor a
# part of a test's word that one `##` completes (docs/build/compiling.md, The C header cache). The first two rows are such tests, once their `\` line breaks are removed, and
# the cache keeps their C file; any other row is read again by each run, a comment's words included, as is one whose
# test follows a comment that continues an #if from the line before, a macro call through a comment or one whose name
# holds a `$`, or names an absolute path, or follows a `defined` inside a call, or whose flags name a configuration
# file or MSVC's rules, which look a quoted name up from every file of the include stack. Every run sees extra.h once
# it exists.
splits=(
    '#if __has_include \\\n    ("extra.h")'
    '#if __has_\\\ninclude("extra.h")'
    '#if __has_include /* c */ ("extra.h")'
    '#if HAS_EXTRA'
    '#define HAVE_EXTRA __has_include("extra.h")\n#if HAVE_EXTRA'
    '#define HAS_INC __has_include\n#if HAS_INC("extra.h")'
    '#define HAS_INC \\\n    __has_include\n#if HAS_INC("extra.h")'
    '#define ID(x) x\n#if ID(__has_include(<extra.h>))'
    '#define ID(x) x\n#define extrax extra\n#if ID/**/(__has_include(<extrax.h>))'
    '#if /*\n#ifdef */ __has_include("extra.h")'
    '#define extrax extra\n#define F$(a) a\n#if F$(__has_include(<extrax.h>))'
    '#if __has_include("'"$PWD"'/s%d/extra.h")'
    '#if HAS_CFG'
    '#define Q_defined\n#define P(a) Q_##a\n#define F(a) P(a)\n#if F(defined __has_include("extra.h"))'
    '#if __has_include("extra.h") // under -fms-compatibility'
    '#if __has_include("extra.h") /* embed */'
    '#if __has_embed("extra.h")'
    '#embed "h.h" limit(0)\n#if __has_include("extra.h")'
    '#if __has_??/\ninclude("extra.h")'
    '#define CAT(a, b) a ## b\n#if CAT(__has_, include)("extra.h")'
    '#define TEST(b) _ ## b\n#if TEST(_has_include)("extra.h")'
    '#if HAS_WP'
    '#if HAS_DM'
)
flag=$(printf '%s\\\n%s' '-DHAS_EXTRA=__has_' 'include("extra.h")')

for i in "${!splits[@]}"; do
    mkdir -p "s$i"
    printf "${splits[$i]}"'\n[[nodiscard]]\n#endif\nint split_get(void);\n' "$i" >"s$i/h.h"
    printf 'import c "h.h";\nint main() { split_get(); return 0; }\n' >"s$i/main.cove"
    args=(--cflag "-I$PWD/s$i")
    [[ ${splits[$i]} != *HAS_EXTRA* ]] || args+=(--cflag "$flag")  # where used, as it tests extra.h
    [[ ${splits[$i]} != *HAS_WP* ]] || args+=(--cflag '-Wp,-DHAS_WP=__has_include("extra.h")')
    [[ ${splits[$i]} != *HAS_DM* ]] || args+=(--cflag '--define-macro=HAS_DM=__has_include("extra.h")')
    if [[ ${splits[$i]} == *HAS_CFG* ]]; then  # a configuration file's flags, which only clang reads
        printf '%s\n' "'-DHAS_CFG=__has_include(\"extra.h\")'" >"s$i/my.cfg"
        args+=(--cflag "--config=$PWD/s$i/my.cfg")
    fi
    [[ ${splits[$i]} != *'??/'* ]] || args+=(--cflag -std=c17)
    [[ ${splits[$i]} != *ms-compat* ]] || args+=(--cflag -fms-compatibility)
    test "$(warns split_get "$COVE" check "s$i/main.cove" "${args[@]}")" = no
    kept=$(grep -rl "s$i/h.h" "$(header_cache)" || true)
    if ((i < 2)); then test -n "$kept"; else test -z "$kept"; fi
    : >"s$i/extra.h"
    test "$(warns split_get "$COVE" check "s$i/main.cove" "${args[@]}")" = yes
done

# `#pragma GCC dependency` looks up a file, which Cove cannot tell either: a run sees it removed.
mkdir dep
printf '#pragma GCC dependency "extra.h"\nint dep_get(void);\n' >dep/h.h
: >dep/extra.h
printf 'import c "h.h";\nint main() { return dep_get(); }\n' >dep/main.cove
"$COVE" check dep/main.cove
rm dep/extra.h
fails "'extra.h' file not found" "$COVE" check dep/main.cove

# A pragma's word in a module's path or a header's name is no pragma: the C file is kept.
mkdir dependency
printf 'int dep_name(void);\n' >dependency/dependency.h
printf 'import c "dependency.h";\nint main() { return dep_name(); }\n' >dependency/main.cove
"$COVE" check dependency/main.cove
test -n "$(grep -rl dependency/dependency.h "$(header_cache)")"

# Past 1 GiB the cache loses its oldest written files until it holds at most 768 MiB; other files stay.
mkdir p8
printf 'int p8_get(void);\n' >p8/p8.h
printf 'import c "p8.h";\nint main() { return p8_get(); }\n' >p8/main.cove
truncate -s 2G "$(header_cache)/0.section"
touch -d 2000-01-01 "$(header_cache)/0.section"
head -c 1000 /dev/zero >"$(header_cache)/1.section"
touch -d 2001-01-01 "$(header_cache)/1.section"
touch -d 2000-01-01 "$(header_cache)/keep.txt"
"$COVE" emit p8/main.cove -d p8/c
test ! -e "$(header_cache)/0.section"
test -e "$(header_cache)/1.section"
test -e "$(header_cache)/keep.txt"
grep -ql p8/p8.h $(sections)

# `cove run` on a file shares the cache too: the same file run from its own directory reads it, as stdio.h's names
# find no file in `solo` or `.`.
mkdir solo
printf 'import c "stdio.h";\nint main() { return 0; }\n' >solo/main.cove
"$COVE" run solo/main.cove
before=$(stamp)
(cd solo && "$COVE" run main.cove)
test "$(stamp)" = "$before"

# A relative XDG_CACHE_HOME is ignored for $HOME/.cache, and so is a relative HOME, which leaves the cache with the
# generated C.
XDG_CACHE_HOME=rel HOME=$PWD/home "$COVE" run solo/main.cove
test ! -e rel
test -d home/.cache/cove/c-headers
env -u XDG_CACHE_HOME HOME=rel "$COVE" run solo/main.cove
test ! -e rel
mkdir x
cp solo/main.cove x/
env -u XDG_CACHE_HOME HOME=rel "$COVE" emit x/main.cove -d x/c
test ! -e rel
ls x/c/*.section >/dev/null

# A home where no directory can be made puts the cache in the run's own directory: the run succeeds and says nothing.
err=$(env -u XDG_CACHE_HOME HOME=/dev/null "$COVE" run solo/main.cove 2>&1 >/dev/null)
test -z "$err"

# A macro's value and an enumeration constant's enum (spec 7.13) are read back from the cache as they were written: a
# warm run reports what a cold one does.
mkdir -p exact
printf '#define LIMIT 256\nenum c_color { C_RED, C_GREEN };\n' >exact/exact.h
printf '%s\n' 'import c "exact.h";' 'static void paint([[exact]] enum c_color c) { (void)c; }' \
    'static void byte([[exact]] unsigned char b) { (void)b; }' \
    'int main() { paint(C_RED); byte(LIMIT); return 0; }' >exact/main.cove
rm -rf "$(header_cache)"
cold=$("$COVE" emit exact/main.cove -d exact/c 2>&1 >/dev/null || true)
sections >/dev/null
warm=$("$COVE" emit exact/main.cove -d exact/c 2>&1 >/dev/null || true)
test "$cold" = "$warm"
grep -q "argument 1 of 'byte' is the constant 256" <<<"$warm"
test "$(grep -c 'error' <<<"$warm")" = 1

# A tag of each definition, and the tag of a C file that only declares it with the definitions it names, are read
# back from the cache as they were written, as is the answer whether a mocked C function returns, for one whose
# parameter has a type Cove does not model too (spec 2.4, 7.9).
cp -r "$(dirname "$0")/../run/c_tag_definitions" tags
cp -r "$(dirname "$0")/../diagnostics/c_tag_definitions" tags_bad
rm -rf "$(header_cache)"
cold=$("$COVE" run tags/main.cove)
before=$(stamp)
warm=$("$COVE" run tags/main.cove)
test "$cold" = "$(cat tags/expected.txt)"
test "$warm" = "$cold"
test "$(stamp)" = "$before"
rm -rf "$(header_cache)"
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
rm -rf "$(header_cache)"
cold=$(cd returns && "$COVE" test 2>&1 || true)
ls "$(header_cache)"/*.answers >/dev/null
warm=$(cd returns && "$COVE" test 2>&1 || true)
test "$cold" = "$warm"
grep -q "cannot mock 'park': it does not return" <<<"$warm"
[[ $warm != *"take_half"* ]]

# The records of each macro by the place it takes effect from, own lines' and their removals, the macro calls and
# declared names asked at their places, the members macros replace, which macros are null pointer constants, and the
# reasons of the types Cove cannot tell, what a header line's header declares read alone or that it does not compile
# alone, and the expansions of macro calls with macro names in their arguments, are read back from the caches as they
# were written: a warm run prints, and reports, what a cold one does (spec 2.4, 4.1).
for test in macro_places macro_calls c_expression_types; do
    cp -r "$(dirname "$0")/../run/$test" "run_$test"
    rm -rf "$(header_cache)"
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
cp -r "$(dirname "$0")/../diagnostics/macro_argument_names" callees
for dir in places collisions reasons guarded tested callees; do
    rm -rf "$(header_cache)"
    cold=$("$COVE" emit "$dir/main.cove" -d "$dir/c" $(cat "$dir/flags" 2>/dev/null) 2>&1 >/dev/null || true)
    sections >/dev/null
    warm=$("$COVE" emit "$dir/main.cove" -d "$dir/c" $(cat "$dir/flags" 2>/dev/null) 2>&1 >/dev/null || true)
    test "$cold" = "$warm"
    test "$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' <<<"$warm")" = "$(sed "s|^|$dir/|" "$dir/expected.txt")"
done

# What a macro's expansion and a module's own headers reference is read back from the caches as it was written: a warm
# run finds the unused imports a cold one does (docs/build/projects.md, warn_unused_imports).
cp -r "$(dirname "$0")/../diagnostics/unused_imports" unused
rm -rf "$(header_cache)"
cold=$("$COVE" emit unused/main.cove -d unused/c --warn-unused-imports 2>&1 >/dev/null)
sections >/dev/null
ls "$(header_cache)"/*.answers >/dev/null
warm=$("$COVE" emit unused/main.cove -d unused/c --warn-unused-imports 2>&1 >/dev/null)
test "$cold" = "$warm"
test "$(grep -E '^[^ ]+: warning: ' <<<"$warm")" = "$(sed 's|^|unused/|' unused/expected.txt)"

# Each module's C file has a section of its own, read while the files its parse read have the same text: an edit of a.h
# reads a's and main's C files again, and b's from its section. A file added first on the search path, inc1/_dup.h,
# is seen at once: b's call of dup_get warns, and libclang's answer that dup_new is not declared, kept under b's C
# file and what its names find, is asked again.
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
before=$(stamp)
printf '// edited\n' >>split/a.h
emit_split >/dev/null
test "$(comm -13 <(echo "$before") <(stamp) | grep -c '\.section ')" = 2
printf '[[nodiscard]] int dup_get(void);\nint dup_new(void);\n' >split/inc1/_dup.h
out=$(emit_split)
[[ $out == *"result of 'dup_get()' is unused"* ]]
[[ $out != *"'dup_new' is not declared"* ]]

# What a header declares is kept once, as a part, for every C file that reads the header alike: a and b import other
# headers before shared.h and write one part of it, which a run of either reads.
mkdir shared
printf 'typedef int shared_t;\nint shared_get(void);\n#define SHARED_LIMIT 4\n' >shared/shared.h
printf 'int one_get(void);\n' >shared/one.h
printf 'int two_get(void);\n' >shared/two.h
printf 'import c "one.h";\nimport c "shared.h";\nint a_use(void) { return shared_get() + one_get(); }\n' >shared/a.cove
printf 'import c "two.h";\nimport c "shared.h";\nint b_use(void) { return shared_get() + two_get(); }\n' >shared/b.cove
printf 'import a;\nimport b;\nint main() { return a::a_use() + b::b_use(); }\n' >shared/main.cove
rm -rf "$(header_cache)"
"$COVE" emit shared/main.cove -d shared/c
cp -r shared/c shared_fresh
test "$(parts shared_get | wc -l)" = 1
part=$(parts shared_get)
before=$(stamp)
"$COVE" emit shared/main.cove -d shared/c
test "$(stamp)" = "$before"

# An edit of another header adds no part of shared.h.
printf 'int two_more(void);\n' >>shared/two.h
"$COVE" emit shared/main.cove -d shared/c
test "$(parts shared_get)" = "$part"
test "$(parts two_get | wc -l)" = 2

# A part or a section that is gone or damaged is written again as it was, and the run gives the same C.
cp "$part" part_before

for damage in 'rm "$part"' 'printf x >>"$part"' 'truncate -s 0 "$part"' 'rm $(sections)' \
    'rm $(sections | head -n 1) "$part"'; do
    eval "$damage"
    "$COVE" emit shared/main.cove -d shared/c
    diff -r -x '*.cache' shared_fresh shared/c
    cmp part_before "$part"
done

# Where a header means something else, as by a macro before it or by the tag another header defines, it has a part for
# each meaning, and each module gets its own, from the headers and from the cache.
mkdir forms
printf '#define WIDE 1\nstruct S { int v; };\n' >forms/first.h
printf '#ifdef WIDE\ntypedef long *W;\n#else\ntypedef int *W;\n#endif\nstruct S;\nextern struct S *forms_s;\n' >forms/forms.h
printf 'import c "first.h";\nimport c "forms.h";\nint broad(W w) { return forms_s.v + w.x; }\n' >forms/broad.cove
printf 'import c "forms.h";\nint narrow(W w) { return w.y + forms_s.v; }\n' >forms/narrow.cove
printf 'import broad;\nimport narrow;\nint main() { return 0; }\n' >forms/main.cove
rm -rf "$(header_cache)"

for run in read cached; do
    fails "operand has type 'long *'" "$COVE" emit forms/main.cove -d forms/c
    [[ $stderr == *"operand has type 'int *'"* ]]
    test "$(grep "'struct S' is incomplete" <<<"$stderr" | cut -d : -f 1)" = forms/narrow.cove
    test "$(parts forms_s | wc -l)" = 2
done

# Two headers that define a macro alike each have it, and a use has the place its module's header lines give it, the
# place of the one C reads last where one line reaches both.
mkdir -p alike/bits
printf '#define SEEK_X 1\nint first_get(void);\n' >alike/first.h
printf '#include "first.h"\n#define SEEK_X 1\nint later_get(void);\n' >alike/later.h
printf '#define SEEK_Y 1\n#include "bits/arch.h"\n' >alike/generic.h
printf '#define SEEK_Y 1\n' >alike/bits/arch.h
printf 'import c "first.h";\nint low(void) { return SEEK_X; }\n' >alike/low.cove
printf 'import low;\nimport c "later.h";\nimport c "generic.h";\nint main() { return SEEK_X + SEEK_Y + low::low(); }\n' >alike/main.cove
rm -rf "$(header_cache)"
cold=$(index_rows alike/main.cove --index)
warm=$(index_rows alike/main.cove --index)
test "$cold" = "$warm"
grep -qE 'alike/low.cove\|2\|24\|.*alike/first.h\|1\|9' <<<"$warm"
grep -qE 'alike/main.cove\|4\|21\|.*alike/later.h\|2\|9' <<<"$warm"
grep -qE 'alike/main.cove\|4\|30\|.*alike/bits/arch.h\|1\|9' <<<"$warm"

# With the cache off, as by a flag that spells __has_include, C files share their parts in memory and write none.
rm -rf "$(header_cache)"
"$COVE" emit shared/main.cove -d shared/c --cflag '-DPROBE=__has_include("x.h")'
diff -r -x '*.cache' shared_fresh shared/c
test -z "$(find "$(header_cache)" -type f)"

# A run that reads some C files from their sections and parses the others registers the tags as a run that parses
# them all: a and b each read a struct node of their own, c only declares it, and main reads a's (spec 2.4).
cp -r "$(dirname "$0")/../run/c_tag_definitions" mixed
"$COVE" emit mixed/main.cove -d mixed/c
same_as_cold() {
    "$COVE" emit mixed/main.cove -d mixed/c 2>warm.err
    rm -rf warm_c
    cp -r mixed/c warm_c
    rm -rf "$(header_cache)" mixed/c/*.cache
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
    sections >/dev/null
done

# So does an array whose length only the C compiler knows: `buf`'s alignment is part of no type (spec 7.13).
mkdir untold
printf '#define LIKE(x) __typeof__(x)\n' >untold/like.h
cat >untold/main.cove <<'COVE'
import std::io;
import std::slice;
import c "like.h";
int main() {
    alignas(32) int buf[4] = {};
    LIKE(buf) copy = {};
    slice::Slice<int> all = copy;
    io::printf("%zu %zu %d\n", all.len, copy[1:].len, buf[0]);
    return 0;
}
COVE

for run in read cached; do
    out=$("$COVE" run untold/main.cove)
    [[ $out == "4 3 0" ]]
done

# A question that no header can change, as those about a clang built-in's name and a call of it, is asked once for all
# C files. One about __builtin_fprintf, which clang declares only after a header's FILE, is asked of the module's own,
# and so is one about a name that a -D flag defines.
mkdir builtin
printf 'typedef int number;\n' >builtin/other.h
printf 'import c "other.h";\nnumber low(unsigned long long n) { return __builtin_ctzll(n); }\n' >builtin/other.cove
cat >builtin/main.cove <<'COVE'
import other;
import c "stdio.h";
int main() {
    (void)__builtin_fprintf(stdout, "%d %d\n", other::low(8), __builtin_ctzll(2));
    return 0;
}
COVE

for run in asked cached; do
    prints "3 1" env XDG_CACHE_HOME="$PWD/builtin/xdg" "$COVE" run builtin/main.cove
    [ "$(cat builtin/xdg/cove/c-headers/*.answers | grep -c '^answer ')" = 4 ]
done

prints "7 7" "$COVE" run --cflag '-D__builtin_ctzll(n)=7' builtin/main.cove

# What a header leaves behind without a name of its own decides a module's conditionals too: a poisoned name, however
# the pragma is written, and the count of __COUNTER__. A call of a poisoned built-in is the C compiler's error, a known gap of
# cove check. A macro takes the place of an attribute's name.
mkdir left
printf 'enum { counted = __COUNTER__ };\n' >left/count.h
printf '#pragma GCC poison OLD __builtin_ctzll\n' >left/plain.h
printf '#define DO(x) _Pragma(#x)\n#define POISON(n) DO(GCC poison n)\nPOISON(OLD)\n' >left/macro.h
printf '/* c\n*/ #pragma GCC poison OLD\n' >left/comment.h
printf '#define packed aligned(4)\n' >left/packed.h
printf 'import c "count.h";\n#if __COUNTER__ == 0\n#error wrong count\n#endif\nint main() { return 0; }\n' >left/count.cove

for name in plain macro comment; do
    printf 'import c "%s.h";\n#ifdef OLD\n#endif\nint main() { return 0; }\n' $name >left/$name.cove
done

printf 'import c "plain.h";\nint main() { return __builtin_ctzll(1); }\n' >left/call.cove
cat >left/packed.cove <<'COVE'
import c "stdio.h";
import c "packed.h";
enum [[gnu::packed]] Small { One };
impl int { const char *name() const { return "int"; } }
impl unsigned int { const char *name() const { return "unsigned int"; } }
int main() {
    Small s = One;
    auto next = s + 1;
    printf("%s\n", next.name());
    return 0;
}
COVE

for run in asked cached; do
    "$COVE" check left/count.cove

    for name in plain macro comment; do
        fails "attempt to use a poisoned identifier" "$COVE" check left/$name.cove
    done

    fails "attempt to use a poisoned identifier" "$COVE" run left/call.cove
    prints "unsigned int" "$COVE" run left/packed.cove
done

# A struct that two C files read with other members gives one warning, whether the run parses both C files, reads one of
# them from the cache or reads both.
mkdir layouts
printf 'struct arr {\n#ifdef BIG\n    int pre;\n#endif\n    int a;\n};\n' >layouts/arr.h
printf '#define BIG 1\n' >layouts/big.h
printf 'import c "big.h";\n' >layouts/low.cove
printf 'import c "arr.h";\nstruct arr make() { struct arr r = { 7 }; return r; }\n' >layouts/y.cove
printf 'import low;\nimport y { make };\nint main() { return make().a; }\n' >layouts/main.cove
"$COVE" check layouts/y.cove

for cache in "$XDG_CACHE_HOME" "$XDG_CACHE_HOME" "$PWD/layouts/xdg"; do
    XDG_CACHE_HOME=$cache "$COVE" check layouts/main.cove 2>&1 |
        grep "with 'a' as int at bit 0, but this module's C reads it with 'a' as int at bit 32" >/dev/null
done

# loads COMMAND…: which libclang files the command loads, by the dynamic linker's log.
loads() {
    LD_DEBUG=files "$@" 2>&1 | grep -oE "calling init: .*libclang.*" || true
}

# A run whose every answer the cache holds does not load libclang, and one that the cache cannot answer does.
printf 'import c "stdio.h";\nint main() { return puts("") < 0; }\n' >left/warm.cove
"$COVE" check --index left/warm.cove >warm.index
test -z "$(loads "$COVE" check left/warm.cove)"
test -z "$(loads "$COVE" fmt --check left/warm.cove)"
test -z "$(loads "$COVE" help)"
"$COVE" check --index left/warm.cove | cmp - warm.index
test -z "$(loads "$COVE" check --index left/warm.cove)"
test -n "$(loads "$COVE" check --cflag -DNEW left/warm.cove)"

# Another program with the same headers and flags, whose generated C has a directory, and so an -I flag, of its own.
cp left/warm.cove left/other.cove
test -z "$(loads "$COVE" check --index left/other.cove)"

# Under a flag that brings a file into each C file, however it is spelled, the file's text decides the limits of the
# number types and whether a built-in is poisoned, in each run anew.
printf 'int main() { return __builtin_ctzll(1); }\n' >left/builtin.cove

for flag in -include --include= --include -imacros --imacros= -Wp,-include,; do
    printf '#undef __FLT_DIG__\n#define __FLT_DIG__ 1\n' >left/brought.h
    flags=(--cflag "$flag$PWD/left/brought.h")
    [[ $flag == *[,=] ]] || flags=(--cflag "$flag" --cflag "$PWD/left/brought.h")
    "$COVE" check --index "${flags[@]}" left/warm.cove | grep "^limits.float.* 1 reliable" >/dev/null
    "$COVE" check "${flags[@]}" left/builtin.cove
    printf '#undef __FLT_DIG__\n#define __FLT_DIG__ 2\n#pragma GCC poison __builtin_ctzll\n' >left/brought.h
    "$COVE" check --index "${flags[@]}" left/warm.cove | grep "^limits.float.* 2 reliable" >/dev/null
    fails "'__builtin_ctzll' is not declared" "$COVE" check "${flags[@]}" left/builtin.cove
done

# A cove whose libclang is gone, here a copy that names another file, says so once; what needs no C still works.
LC_ALL=C sed -E 's/(libclang[-.0-9a-z]*\.s)o/\1x/g' "$COVE" >gone
chmod +x gone
./gone help >/dev/null
fails "cannot load libclang" ./gone check left/warm.cove
test "$(./gone check left/warm.cove 2>&1 | grep -c "")" = 1
fails "cannot load libclang" ./gone query def main left/warm.cove

# cove query prints what its checks found before they needed libclang, then the error that it cannot be loaded, once for
# both. The cache has the headers and not the value of `ONE(3)`: a copy of cove reads libclang from the directory it runs
# in, where a file of the same size and time, which tell the cache one libclang from another, takes its place.
library=$(grep -aoE '/[-./0-9A-Za-z_]*/libclang[-.0-9a-z]*\.so[.0-9]*' "$COVE" | head -1)
padded=$(printf './%*s' $((${#library} - 2)) "/${library##*/}" | tr ' ' /)
LC_ALL=C sed "s|$library|$padded|g" "$COVE" >own
chmod +x own
mkdir -p query/source
ln -s "$library" "query/${library##*/}"
printf '[project]\nname = "query"\n' >query/cove.project
printf '#define ONE(x) ((x) + 1)\n' >query/source/one.h
printf 'import c "one.h";\nint main() { return ONE(2); }\n' >query/source/main.cove
printf 'import c "one.h";\n[[test]] void adds() { (void)ONE(2); }\n' >query/source/main_test.cove
export COVE_HOME=${COVE%/*}/../lib/cove
(cd query && ../own check && ../own check --tests)
rm "query/${library##*/}"
truncate -r "$library" "query/${library##*/}"
touch -r "$library" "query/${library##*/}"
printf 'import c "one.h";\nint main() { int *p = nullptr; p * 2; return ONE(3); }\n' >query/source/main.cove
printf 'import c "one.h";\n[[test]] void adds() { double d = 1; (void)(d %% 2); (void)ONE(3); }\n' >query/source/main_test.cove
(cd query && fails "cannot load libclang" ../own query def main && printf '%s\n' "$stderr") >query.out
test "$(grep -c "cannot load libclang" query.out)" = 1
grep -q "main.cove:2:34: error: '\*' takes two numbers" query.out
grep -q "main_test.cove:2:47: error: '%' takes two integers" query.out
tail -1 query.out | grep -q "cannot load libclang"

# No text of the cache shifts the fields after it: an error's line breaks, backslashes and tabs, and a pasted operand
# with a space. Every run is like the first, which reads the header.
mkdir texts
cat >texts/texts.h <<'EOF'
#define COUNT(a) ({ _Static_assert(__builtin_types_compatible_p(__typeof__(a), int), \
                                   "an int;\n\tcast \\n it"); (a); })
#define WIDE L ## "a b"
typedef struct Pair { int a; int b; } Pair;
EOF
cat >texts/main.cove <<'EOF'
import c "texts.h";
int main() {
    int n = 0;
    Pair pair = { .a = COUNT(n), .b = (int)sizeof(WIDE) };
    return pair.a + (int)sizeof(WIDE) - pair.b;
}
EOF
printf 'import c "texts.h";\nint main() { double d = 1; return (int)COUNT(d); }\n' >texts/wrong.cove

# The same where the header's directory has line breaks, a tab and a backslash in its name, which a depfile cannot hold,
# so only checks read it.
odd=$'odd\n\n\tdir\\n'
mkdir "$odd"
mv texts/texts.h "$odd"

for run in 1 2 3; do
    cp "$odd/texts.h" texts
    (cd texts && "$COVE" run main.cove)
    (cd texts && fails "an int;" "$COVE" run wrong.cove && printf '%s\n' "$stderr") >wrong.$run
    rm texts/texts.h
    "$COVE" check --index --cflag "-I$odd" texts/main.cove >texts.$run
    "$COVE" check --names texts/main.cove --cflag "-I$odd" texts/main.cove >names.$run
    cmp wrong.1 wrong.$run
    cmp texts.1 texts.$run
    cmp names.1 names.$run
done
