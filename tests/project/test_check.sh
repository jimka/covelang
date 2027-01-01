# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check (docs/build/commands.md, Checking): what cove emit reports, every function body's errors, the test build
# with --tests, and nothing written but the caches of libclang's answers.

# The header cache of this script's runs alone, as the checks of a run write the run's at once.
export XDG_CACHE_HOME=$PWD/xdg

# Its programs have no doc comments, whose warnings test_missing_docs.sh checks.
printf '\n[build]\nwarn_missing_docs = false\n' >>cove.project

# outputs: each file under build/ with its time.
outputs() {
    stamps build
}

# No error: no output, status 0, and the header cache is all that is written.
out=$("$COVE" check 2>&1)
[ -z "$out" ]
ls "$(header_cache)"/*.section >/dev/null
[ -z "$(find build -type f 2>/dev/null)" ]

# After a build, a check leaves the build's files as they were, whatever it reports, and reuses the header cache.
"$COVE" build >/dev/null
before=$(outputs)
cache=$(stamps "$(header_cache)")
"$COVE" check
[ "$(outputs)" == "$before" ]
[ "$(stamps "$(header_cache)")" == "$cache" ]

# A warning does not fail a check, unless -Werror makes it an error.
sed -i '1i import extra;' source/main.cove
cat >source/extra.cove <<'COVE'
int f() {
    return 1;
}

void g() {
    f();
}
COVE
[ "$(warns f "$COVE" check)" == yes ]
fails "source/extra.cove:6:5: error: result of 'f()' is unused" "$COVE" check -Werror
[ "$status" -eq 1 ]

# A syntax error in a body: check goes on to the other bodies and to type checking; emit stops at the first.
cat >source/extra.cove <<'COVE'
struct P { int x; }

int first() { return 1 +; }

int second() { return 2 +; }

int typed() {
    P p = {};

    return p.zz;
}
COVE
fails "source/extra.cove:3:25: error: expected an expression, found ';'" "$COVE" check
[ "$status" -eq 1 ]
[[ $stderr == *"source/extra.cove:5:26: error: expected an expression, found ';'"* ]]
[[ $stderr == *"source/extra.cove:10:14: error: 'struct P' has no member named 'zz'"* ]]
fails "source/extra.cove:3:25: error: expected an expression, found ';'" "$COVE" emit
[[ $stderr != *"5:26"* && $stderr != *"no member"* ]]
[ "$(outputs)" == "$before" ]

# Without a syntax error, check prints what emit prints.
sed -i '3,5d' source/extra.cove
checked=$("$COVE" check 2>&1) || true
emitted=$("$COVE" emit 2>&1) || true
[[ $checked == *"source/extra.cove:7:14: error: 'struct P' has no member named 'zz'"* ]]
[ "$checked" == "$emitted" ]
[ "$(outputs)" == "$before" ]

# `int b, e = f();` declares two names (spec 7.3). Where `e` is a variable and the value may be a call's, the message also
# shows the destructuring assignment, which compiles; where that could not, it does not.
mkdir -p names
cat >names/main.cove <<'COVE'
(int, bool) f() { return 1, true; }

void called(bool e) {
    int b, e = f();
}

void pointer(bool e) {
    int *b, e = lib::f(1);
}

void undeclared() {
    int b, e = f();
}

void initialized(bool e) {
    int b = 2, e = f();
}

void constant(bool e) {
    const int b, e = f();
}

void array(bool e) {
    int b[2], e = f();
}

void number(bool e) {
    int b, e = 2;
}

void looped(bool e) {
    for (int b, e = f(); b < 2; b++) {}
}

void element(bool e, bool *q) {
    int b, e = q[f(1)];
}

int main() {
    return 0;
}
COVE
list='a declaration declares only one name in Cove (spec 7.3); declare'
apart="$list 'e' in a separate declaration"
fails "$list" "$COVE" check names/main.cove
[ "$(grep error: <<<"$stderr")" == "names/main.cove:4:10: error: $apart, or, if 'f(…)' returns a value for each name, declare 'b' alone and then write 'b, e = f(…);'
names/main.cove:8:11: error: $apart, or, if 'lib::f(…)' returns a value for each name, declare 'b' alone and then write 'b, e = lib::f(…);'
names/main.cove:12:10: error: $apart
names/main.cove:16:14: error: $apart
names/main.cove:20:16: error: $apart
names/main.cove:24:13: error: $apart
names/main.cove:28:10: error: $apart
names/main.cove:32:15: error: $list 'e' before the loop
names/main.cove:36:10: error: $apart" ]
printf '%s\n' '(int, bool) f() { return 1, true; }' 'bool e;' 'int b, e = f();' >names/main.cove
fails "names/main.cove:3:6: error: $apart" "$COVE" check names/main.cove
[[ $stderr != *"alone"* ]]
printf '%s\n' '(int, bool) f() { return 0, true; }' 'int main() { bool e = false; int b; b, e = f(); return e ? b : 1; }' \
    >names/main.cove
"$COVE" run names/main.cove
rm -r names

# --unsaved: stdin's texts, each after a line of its size and path, replace the files cove loads, named relative to the
# project or absolute; a file cove does not load, or no text at all, changes nothing; a text shorter than its size is
# an error, and the option belongs to check.
printf 'int f() {\n    return 1;\n}\n' >source/extra.cove
cp source/extra.cove saved.cove
printf 'int f() {\n    int unused = 0;\n    return 1 +;\n}\n' >buffer.txt
size=$(wc -c <buffer.txt)
fails "source/extra.cove:3:15: error:" "$COVE" check --unsaved < <(printf '%s source/extra.cove\n' "$size"; cat buffer.txt)
[ "$status" -eq 1 ]
cmp source/extra.cove saved.cove
fails "source/extra.cove:3:15: error:" "$COVE" check --unsaved < <(printf '%s %s\n' "$size" "$PWD/source/extra.cove"; cat buffer.txt)
# A path through a symbolic link to the project names the same file.
ln -s "$PWD" ../linked
fails "source/extra.cove:3:15: error:" "$COVE" check --unsaved \
    < <(printf '%s ../linked/source/extra.cove\n' "$size"; cat buffer.txt)
rm ../linked
out=$( (printf '%s /tmp/x.cove\n' "$size"; cat buffer.txt) | "$COVE" check --unsaved 2>&1)
[ -z "$out" ]
out=$("$COVE" check --unsaved </dev/null 2>&1)
[ -z "$out" ]
# Two files, the first not ending in a newline: the second's header follows the first's last byte.
fails "source/extra.cove:3:15: error:" "$COVE" check --unsaved \
    < <(printf '3 /tmp/x.cove\nabc%s source/extra.cove\n' "$size"; cat buffer.txt)
# A module and a test file that are not on disk, as an editor's new files before their first save: module search and
# test discovery find their texts.
printf 'import fresh;\n\nint main() {\n    return fresh::zero();\n}\n' >main.buffer
printf 'int zero(void) {\n    return 0;\n}\n' >fresh.buffer
printf 'int zero(void) {\n    return nope;\n}\n' >broken.buffer
unsaved_fresh() {
    printf '%s source/main.cove\n' "$(wc -c <main.buffer)"
    cat main.buffer
    printf '%s source/fresh.cove\n' "$(wc -c <"$1")"
    cat "$1"
}
out=$("$COVE" check --unsaved < <(unsaved_fresh fresh.buffer) 2>&1)
[ -z "$out" ]
fails "source/fresh.cove:2:12: error:" "$COVE" check --unsaved < <(unsaved_fresh broken.buffer)
[ ! -e source/fresh.cove ]
printf '[[test]]\nvoid fresh() {\n    int x = 1 +;\n}\n' >test.buffer
fails "source/fresh_test.cove:3:16: error:" "$COVE" check --tests --unsaved \
    < <(printf '%s source/fresh_test.cove\n' "$(wc -c <test.buffer)"; cat test.buffer)
# An unsaved test file under a link to a directory outside the source root is found under the link's path, as a
# saved one is.
mkdir outside
ln -s ../outside source/ext
fails "source/ext/fresh_test.cove:3:16: error:" "$COVE" check --tests --unsaved \
    < <(printf '%s source/ext/fresh_test.cove\n' "$(wc -c <test.buffer)"; cat test.buffer)
rm source/ext
rmdir outside
rm -r build/debug-test  # the test build's caches, which the checks below do not expect yet
fails "cove: error: '--unsaved' needs '<bytes> <path>' lines on stdin, each followed by that many bytes" \
    "$COVE" check --unsaved < <(printf '99 source/extra.cove\n0123456789')
[ "$status" -eq 1 ]
fails "cove: error: '--unsaved' needs" "$COVE" check --unsaved < <(printf 'x source/extra.cove\n')
[ "$status" -eq 1 ]
fails "cove: error: '--unsaved' needs" "$COVE" check --unsaved < <(printf '3 \nabc')
[ "$status" -eq 1 ]
# A count that is negative, or far larger than any source file, is the same error, not an allocation that fails.
for count in -1 99999999999999 18446744073709551615; do
    fails "cove: error: '--unsaved' needs" "$COVE" check --unsaved < <(printf '%s source/extra.cove\nabc' "$count")
    [ "$status" -eq 1 ]
done
fails "'--unsaved' belongs to 'cove check'" "$COVE" emit --unsaved </dev/null
[ "$status" -eq 2 ]

# A syntax error at file scope still ends the check after pass 1, as it ends emit: the bodies before it, one with a
# type error and one with a syntax error, are not checked.
cat >source/extra.cove <<'COVE'
struct Q { int x; }

int typed() {
    Q q = {};

    return q.zz;
}

int other() { return 1 +; }

struct P { int x }
COVE
fails "source/extra.cove:11:18: error: expected ';' after declaration, found '}'" "$COVE" check
[ "$status" -eq 1 ]
[ "$(grep -c 'error:' <<<"$stderr")" -eq 1 ]

# A body that failed counts as none, so an [[inline]] call of it says Cove sees no body for it.
printf 'int broken() { return 1 +; }\n\nint user() {\n    [[inline]] return broken();\n}\n' >source/extra.cove
fails "source/extra.cove:1:26: error: expected an expression, found ';'" "$COVE" check
[[ $stderr == *"source/extra.cove:4:23: error: cannot inline 'broken()': Cove sees no body for it"* ]]

# Printing's own errors are reported, with nothing on stdout and nothing written.
printf 'struct A { struct B b; }\n\nstruct B { struct A a; }\n' >source/extra.cove
status=0
out=$("$COVE" check 2>/dev/null) || status=$?
[ "$status" -eq 1 ]
[ -z "$out" ]
fails "source/extra.cove:1:1: error: type definitions contain each other by value" "$COVE" check
[ "$(outputs)" == "$before" ]

# Test files: only --tests reads them, and it takes no lock and writes nothing but the caches.
printf 'int f() {\n    return 1;\n}\n' >source/extra.cove
cat >source/extra_test.cove <<'COVE'
import std::test;

[[test]] void adds() { int x = ; }
COVE
out=$("$COVE" check 2>&1)
[ -z "$out" ]
fails "source/extra_test.cove:3:32: error: expected an expression, found ';'" "$COVE" check --tests
[ "$status" -eq 1 ]
[ ! -e build/debug-test.lock ]
[ -z "$(find build/debug-test -type f 2>/dev/null)" ]
fails "source/extra_test.cove:3:32" timeout 20 flock build/debug-test.lock "$COVE" check --tests
[ "$status" -eq 1 ]

# A single file: nothing beside it, and nothing under the cache home but the header cache, which cove run then reads
# (docs/build/commands.md, Checking).
mkdir loose
printf 'import c "stdio.h";\n\nint main() {\n    return 0;\n}\n' >loose/one.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check one.cove)
[ "$(ls loose)" == one.cove ]
[ -n "$(stamps cache)" ]
[ -z "$(stamps cache | grep -v '^cove/c-headers/')" ]
cached=$(stamps cache/cove/c-headers)
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" run one.cove)
[ "$(stamps cache/cove/c-headers)" == "$cached" ]

fails "'--tests' belongs to 'cove check'" "$COVE" build --tests
[ "$status" -eq 2 ]
fails "'--tests' needs a project; a single file has no test files" "$COVE" check --tests loose/one.cove
[ "$status" -eq 2 ]

# A table on one line takes a second, not a minute: each place in the printed C is found by one search (next_mark).
{
    printf 'static const int TABLE[] = {'
    seq -s ', ' 200000
    printf '};\n\nint main(void) {\n    return TABLE[0] - 1;\n}\n'
} >table.cove
timeout 40 "$COVE" check table.cove

# So does a generic that nothing declares, nested in its own type arguments, whose time doubled with each level.
{
    printf 'int main(void) {\n    '
    printf 'A<%.0s' $(seq 60)
    printf int
    printf ' >%.0s' $(seq 60)
    printf ' x;\n    return 0;\n}\n'
} >levels.cove
fails "levels.cove:2:5: error: 'A' is not a declared type" timeout 40 "$COVE" check levels.cove

# So does a constant that a copy's `static_assert` reads through a chain of constants that each name the last one twice.
{
    printf 'constexpr int A0 = 1;\n'
    for i in $(seq 40); do
        printf 'constexpr int A%d = A%d - A%d + 1;\n' "$i" $((i - 1)) $((i - 1))
    done
    printf 'int f<T>() {\n    static_assert(A40 == 2);\n    return A40;\n}\n\nint main() {\n    return f<int>();\n}\n'
} >chain.cove
fails "it fails a 'static_assert'" timeout 40 "$COVE" check chain.cove

# Under a limit on address space, cove leaves out the 256 MB that its heap reserves for huge pages, which would leave
# libclang without memory. MEMORY_CAP_KB is empty for a sanitized cove, which needs terabytes of address space.
if [ -n "${MEMORY_CAP_KB:-}" ]; then
    echo 'int main(void) { return 0; }' >limited.cove
    (ulimit -Sv 300000 && "$COVE" check limited.cove)
fi

# Nesting, of brackets and of the links of a chain, is checked and formatted up to spec 7.1's limit, and an error past it.
nest() {
    printf 'int main() {\n    int a = 1;\n    a = '
    printf "$2%.0s" $(seq "$1")
    printf a
    [ -z "$3" ] || printf "$3%.0s" $(seq "$1")
    printf ';\n    return a;\n}\n'
}
for parts in '( )' 'a+' '(int)' 'a,'; do
    read -r open close <<<"$parts"
    nest 9900 "$open" "$close" >loose/deep.cove
    "$COVE" check loose/deep.cove 2>/dev/null
    "$COVE" fmt loose/deep.cove
    nest 100000 "$open" "$close" >loose/deep.cove
    fails "loose/deep.cove:3:" "$COVE" check loose/deep.cove
    [[ $stderr == *"error: this nests more than 10000 levels deep"* ]]
    fails "error: this nests more than 10000 levels deep" "$COVE" fmt loose/deep.cove
done

# The stack that takes is cove's own: the program it starts has the limit cove was started with.
printf 'import c "stdlib.h";\n\nint main() {\n    return system("ulimit -s");\n}\n' >loose/limit.cove
prints "$(ulimit -s)" "$COVE" run loose/limit.cove
