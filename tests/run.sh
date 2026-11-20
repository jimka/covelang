#!/usr/bin/env bash
# Runs the compiler test suite: tests/run.sh path/to/cove
#
#   tests/run/<name>/     a program; `cove run` on main.cove must print expected.txt
#   tests/errors/<name>/  an invalid program; `cove emit` on main.cove must fail with the text in `expect` on stderr
#   tests/diagnostics/<name>/  `cove emit` (plus options in an optional `flags` file) must print exactly the diagnostic lines in expected.txt, paths relative to the test directory, and fail only if one is an error
#   tests/deps/<name>.expected   `cove deps` output for tests/run/<name>/main.cove
#   tests/project/test_<name>.sh  a bash script run with `bash -e` and $COVE set, in a fresh copy of tests/project/fixture

set -u

# The developer's own module search path and pkg-config program must not change the results.
unset COVE_PATH COVE_HOME PKG_CONFIG

COVE=$(realpath "$1")
cd "$(dirname "$0")/.."

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# cove run keeps its header cache under XDG_CACHE_HOME; the tests must not read or fill the developer's.
export XDG_CACHE_HOME="$TMP/cache"

pass=0
fail=0

# The generated C must be free of diagnostics: C23 requires one for every constraint violation, and a warning counts.
STRICT_C=(--cflag -pedantic-errors --cflag -Werror)

report_failure() {
    fail=$((fail + 1))
    echo "FAIL $1"
    sed 's/^/    /' "$TMP/stderr"
}

for dir in tests/run/*/; do
    name="run/$(basename "$dir")"
    actual=$("$COVE" run "$dir/main.cove" "${STRICT_C[@]}" 2>"$TMP/stderr")

    if [ $? -eq 0 ] && [ "$actual" == "$(cat "$dir/expected.txt")" ]; then
        pass=$((pass + 1))
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for dir in tests/errors/*/; do
    name="errors/$(basename "$dir")"
    "$COVE" emit "$dir/main.cove" -d "$TMP/out" >/dev/null 2>"$TMP/stderr"
    status=$?

    if [ $status -ne 0 ] && grep -qF -- "$(cat "$dir/expect")" "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        echo "expected failure containing: $(cat "$dir/expect")" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for dir in tests/diagnostics/*/; do
    [ -d "$dir" ] || continue
    name="diagnostics/$(basename "$dir")"
    flags=$(cat "$dir/flags" 2>/dev/null)

    # $flags is unquoted on purpose: it holds zero or more separate options.
    "$COVE" emit "$dir/main.cove" -d "$TMP/out" $flags >/dev/null 2>"$TMP/stderr"
    status=$?
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$TMP/stderr" | sed "s|^$dir||")
    should_fail=0
    grep -q ': error: ' "$dir/expected.txt" && should_fail=1

    if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ]; then
        pass=$((pass + 1))
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for expected in tests/deps/*.expected; do
    name="deps/$(basename "$expected" .expected)"
    "$COVE" deps "tests/run/$(basename "$expected" .expected)/main.cove" >"$TMP/actual" 2>"$TMP/stderr"

    if diff "$TMP/actual" "$expected" >>"$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

for script in tests/project/test_*.sh; do
    name="project/$(basename "$script" .sh)"
    path="$PWD/$script"
    rm -rf "$TMP/project"
    cp -r tests/project/fixture "$TMP/project"

    if (cd "$TMP/project" && COVE="$COVE" bash -e "$path") >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
