# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The answers a check gets from libclang and those a later check reads from the caches give one index. Each program of
# tests/run, tests/diagnostics and tests/errors that has a header of its own, whose questions no other program asked,
# is checked twice, two programs at a time. None names the in-memory C file, which no editor can open and whose path, the
# cache's, would order its lines, nor a probe's typedef, nor a place without a file as one with a type.
export XDG_CACHE_HOME=$PWD/xdg

twice() {
    local out answers flags
    out=$PWD/$(basename "$(dirname "$1")").$(basename "$1")
    cd "$1"
    flags=$(cat flags 2>/dev/null) || true

    for answers in asked cached; do
        "$COVE" check --index main.cove $flags >"$out.$answers" 2>&1 || true
    done

    diff "$out.asked" "$out.cached" >&2
}
export -f twice

tests=$(cd "$(dirname "$0")/.." && pwd)
for header in "$tests"/{run,diagnostics,errors}/*/*.h; do
    dirname "$header"
done | sort -u >programs
xargs -P 2 -I{} bash -ec 'twice {}' <programs
[ "$(cat ./*.asked | grep -c '^cdecl')" -gt 1000 ]
if grep -lE 'cove-c-headers\.c|__cove_type_|^type[[:space:]]+0[[:space:]]' ./*.cached >&2; then exit 1; fi
