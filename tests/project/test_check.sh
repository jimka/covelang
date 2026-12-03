# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check (docs/build.md, Checking): what cove emit reports, every function body's errors, the test build with
# --tests, and nothing written but the C header cache and the C names cache.

# outputs: each file under build/ with its time, but the caches, which a check may rewrite.
outputs() {
    stamps build | grep -v '^debug/c/cove-c-headers.cache ' | grep -v '^debug/c/cove-c-probe.cache ' |
        grep -v '^debug/c/cove-c-kept.cache ' | grep -v '^debug/c/cove-c-macros.cache ' |
        grep -v '^debug/c/cove-c-enums.cache '
}

# No error: no output, status 0, and the build's caches are the only files written.
out=$("$COVE" check 2>&1)
[ -z "$out" ]
[ -f build/debug/c/cove-c-headers.cache ]
[ -z "$(find build -type f ! -name cove-c-headers.cache ! -name cove-c-probe.cache ! -name cove-c-kept.cache \
    ! -name cove-c-macros.cache ! -name cove-c-enums.cache)" ]

# After a build, a check leaves the build's files as they were, whatever it reports, and reuses its header cache.
"$COVE" build >/dev/null
before=$(outputs)
cache=$(stamps build/debug/c | grep '^cove-c-headers.cache ')
"$COVE" check
[ "$(outputs)" == "$before" ]
[ "$(stamps build/debug/c | grep '^cove-c-headers.cache ')" == "$cache" ]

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
[ -f build/debug-test/c/cove-c-headers.cache ]
[ -z "$(find build/debug-test -type f ! -name cove-c-headers.cache ! -name cove-c-probe.cache \
    ! -name cove-c-kept.cache ! -name cove-c-macros.cache ! -name cove-c-enums.cache)" ]
fails "source/extra_test.cove:3:32" timeout 20 flock build/debug-test.lock "$COVE" check --tests
[ "$status" -eq 1 ]

# A single file: nothing beside it; its header cache is cove run's, beside the compiler's target (docs/build.md, Checking).
mkdir loose
printf 'import c "stdio.h";\n\nint main() {\n    return 0;\n}\n' >loose/one.cove
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" check one.cove)
[ "$(ls loose)" == one.cove ]
[ "$(stamps cache | sed 's/ .*//' | grep -v '^cove/target/')" == "cove/run/$(ls cache/cove/run)/c/cove-c-headers.cache" ]
[ "$(ls cache/cove/target | wc -l)" -eq 1 ]
cached=$(stamps cache | grep 'cove-c-headers.cache ')
(cd loose && XDG_CACHE_HOME="$PWD/../cache" "$COVE" run one.cove)
[ "$(stamps cache | grep 'cove-c-headers.cache ')" == "$cached" ]

fails "'--tests' belongs to 'cove check'" "$COVE" build --tests
[ "$status" -eq 2 ]
fails "'--tests' needs a project; a single file has no test files" "$COVE" check --tests loose/one.cove
[ "$status" -eq 2 ]
