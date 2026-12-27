# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The cast an error about a comparison names is written into each line of tests/diagnostics/comparison_casts that has
# one, `(Mine *)a` for `a`: `cove check` must take the line then, and still refuse the lines whose error names none.
cp -r "$(dirname "$0")/../diagnostics/comparison_casts" casts
cd casts
left=0

while IFS= read -r error; do
    line=${error#main.cove:}
    line=${line%%:*}
    cast=$(sed -n "s/.*as in '\(.*\)' (C23.*/\1/p" <<<"$error")
    operand=${cast#*\*)}

    if [ -z "$cast" ] || [ "$operand" == "(…)" ]; then
        left=$((left + 1))
    else
        sed -i "${line}s/\b$operand\b/$cast/" main.cove
    fi
done <expected.txt

[ "$left" -gt 0 ] && [ "$left" -lt "$(wc -l <expected.txt)" ]
fails "cast one first" "$COVE" check main.cove
[ "$(grep -c ': error: ' <<<"$stderr")" -eq "$left" ] || { echo "$stderr" >&2; exit 1; }
