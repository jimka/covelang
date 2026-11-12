# Helpers for tests/project/test_*.sh. Each script runs with `bash -e` in a fresh copy of tests/project/fixture,
# with $COVE set to the compiler, and sources this file first.

trap 'echo "failed at line $LINENO" >&2' ERR

# fails TEXT CMD...: CMD must exit non-zero and print TEXT on stderr. Sets $status and $stderr to CMD's.
fails() {
    local text=$1
    shift
    status=0
    stderr=$("$@" 2>&1 >/dev/null) || status=$?

    if [ "$status" -eq 0 ] || [[ $stderr != *"$text"* ]]; then
        printf 'expected %s to fail with "%s", got status %s:\n%s\n' "$*" "$text" "$status" "$stderr" >&2
        return 1
    fi
}

# prints TEXT CMD...: CMD must succeed and print exactly TEXT on stdout.
prints() {
    local text=$1 out
    shift
    out=$("$@") || { echo "$* failed" >&2; return 1; }

    if [ "$out" != "$text" ]; then
        printf 'expected %s to print:\n%s\ngot:\n%s\n' "$*" "$text" "$out" >&2
        return 1
    fi
}
