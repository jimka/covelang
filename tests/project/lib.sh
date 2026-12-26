# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Helpers for tests/project/test_*.sh. Each script runs with `bash -e` in a fresh copy of tests/project/fixture,
# with $COVE set to the compiler, and sources this file first.

trap 'echo "failed at line $LINENO" >&2' ERR

# fails TEXT CMD...: CMD must exit non-zero and print TEXT on stderr, and no report of AddressSanitizer, its leak
# checker or a debug_checked cove's own UBSan, which names cove's sources (src/) or libstdc++'s headers: CMD may end by
# a signal, as `cove run` of a program that aborts does, so a report ending cove by one (tests/run.sh) is told by its
# text, and a program's own UBSan report, which names its Cove or C file, is not one. Sets $status and $stderr to CMD's.
fails() {
    local text=$1
    shift
    status=0
    stderr=$("$@" 2>&1 >/dev/null) || status=$?

    if [ "$status" -eq 0 ] || [[ $stderr != *"$text"* ]] || [[ $stderr == *"ERROR: AddressSanitizer"* ]] ||
        [[ $stderr == *"ERROR: LeakSanitizer"* ]] ||
        [[ $stderr == *"UndefinedBehaviorSanitizer: undefined-behavior src/"* ]] ||
        [[ $stderr == *"UndefinedBehaviorSanitizer: undefined-behavior "*"/include/c++/"* ]]; then
        printf 'expected %s to fail with "%s", got status %s:\n%s\n' "$*" "$text" "$status" "$stderr" >&2
        return 1
    fi
}

# capped CMD...: run CMD under tests/run.sh's memory cap (MEMORY_CAP_KB, none when unset or empty), so a command
# whose memory runs away fails in seconds, and with no core file, as such a command aborts.
capped() {
    (
        ulimit -Sc 0
        [ -z "${MEMORY_CAP_KB:-}" ] || ulimit -Sv "$MEMORY_CAP_KB"
        exec "$@"
    )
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

# index_rows ARGS...: the rows of the index that `cove check ARGS` prints, each with its places in full and its tabs as
# `|` (tools/docs/cove_index.py), with cove's status.
index_rows() {
    local printed status=0
    printed=$("$COVE" check "$@") || status=$?
    [ -z "$printed" ] || python3 -B "$(dirname "${BASH_SOURCE[0]}")/../../tools/docs/cove_index.py" <<<"$printed" | tr '\t' '|'

    return "$status"
}

# lacks ARGS...: grep with ARGS, as `lacks -qF TEXT FILE`, must find no match. `! grep` cannot stop a `bash -e`
# script, which ignores the status of a command that `!` negates.
lacks() {
    if grep "$@"; then
        echo "expected no match: grep $*" >&2
        return 1
    fi
}

# warns NAME CMD...: CMD must succeed; print yes if it warns that NAME's result is unused, else no.
warns() {
    local name=$1 err
    shift
    err=$("$@" 2>&1 >/dev/null) || return 1
    [[ $err == *"result of '$name()' is unused"* ]] && echo yes || echo no
}

# stamps DIR: print each file under DIR with its modification time, sorted; a file that was written shows a new time.
stamps() {
    find "$1" -type f -printf '%P %T@\n' 2>/dev/null | sort
}

# rebuilt CMD...: run CMD, which must succeed, and print the debug objects it compiled, sorted, one per line.
rebuilt() {
    local before
    before=$(stamps build/debug/obj)
    "$@" >/dev/null
    comm -13 <(echo "$before") <(stamps build/debug/obj) | sed -n 's/\.o .*/.o/p'
}

# fixes: run the Python program on stdin, a table of test_index_*.sh, in the new directory fixes, where it imports
# fixes.py, which writes the modules its files import there, and tools/docs/gen_api.py.
fixes() {
    local here
    here=$(realpath "$(dirname "$0")")
    mkdir -p fixes/lib
    cat >fixes/table.py
    (cd fixes && PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$here:$here/../../tools/docs" python3 table.py)
}

# header_cache: the directory of the C header cache, which every cove of this XDG_CACHE_HOME shares.
header_cache() {
    echo "$XDG_CACHE_HOME/cove/c-headers"
}

# Prints `/std/list.cove:<line>: at: assertion failed: i < self._len`, what the index check of `at` in the impl of
# std::list whose line starts with $1 reports. The line is read from the source, as a doc comment above it moves it;
# where the source has none, the status is 1.
at_fails() {
    awk -v head="$1" 'index($0, head) == 1 { found = 1 } found && /assert\(i < self\._len\)/ {
        print "/std/list.cove:" NR ": at: assertion failed: i < self._len"; printed = 1; exit } END { exit !printed }' \
        "$(dirname "$0")/../../lib/std/list.cove"
}
