#!/usr/bin/env bash
# Runs the compiler test suite: tests/run.sh path/to/cove
#
#   tests/run/<name>/     a program; `cove run` on main.cove must print expected.txt
#   tests/errors/<name>/  an invalid program; `cove emit` on main.cove must fail with the text in `expect` on stderr
#   tests/deps/<name>.expected   `cove deps` output for tests/run/<name>/main.cove

set -u

COVE=$(realpath "$1")
cd "$(dirname "$0")/.."

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

pass=0
fail=0

report_failure() {
    fail=$((fail + 1))
    echo "FAIL $1"
    sed 's/^/    /' "$TMP/stderr"
}

for dir in tests/run/*/; do
    name="run/$(basename "$dir")"
    actual=$("$COVE" run "$dir/main.cove" 2>"$TMP/stderr")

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

for expected in tests/deps/*.expected; do
    name="deps/$(basename "$expected" .expected)"
    "$COVE" deps "tests/run/$(basename "$expected" .expected)/main.cove" >"$TMP/actual" 2>"$TMP/stderr"

    if diff "$TMP/actual" "$expected" >>"$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
