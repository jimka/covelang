# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Pruning of the directories `cove run` builds files in (docs/build/commands.md, Scripts).
export XDG_CACHE_HOME=$PWD/xdg
run=$XDG_CACHE_HOME/cove/run
printf 'int main(void) {\n    return 0;\n}\n' >tool.cove

# build_dir NAME MIB SCRIPT AGE: a directory of MIB sparse MiB, last run AGE ago, with its lock file. SCRIPT is the path
# it records, or `-` for none, as in one from before cove recorded it.
build_dir() {
    mkdir -p "$run/$1/bin"
    truncate -s "$2M" "$run/$1/bin/tool"
    [[ $3 == - ]] || printf %s "$3" >"$run/$1/script"
    : >"$run/$1.lock"
    find "$run/$1" -exec touch -d "$4 ago" {} +
}

# edited_run: run tool.cove after an edit that changes the size of its directory, so that cove counts and may prune.
edited_run() {
    printf '// edited\nint more_%s(void) {\n    return 0;\n}\n' "$((++edits))" >>tool.cove
    "$COVE" run tool.cove
}

# left DIR...: these directories and the one of tool.cove are there, and no other.
left() {
    local own names
    own=$(grep -lzxF "$PWD/tool.cove" "$run"/*/script)
    own=$(basename "$(dirname "$own")")
    names=$(printf '%s\n' "$own" "$@" | sort)
    test "$(cd "$run" && ls -d -- */ | tr -d / | sort)" = "$names"
}

# Paths that are easily misread: one with newlines, also at its end, and one that is not UTF-8.
odd=$PWD/$'two\nlines\n'
bytes=$PWD/$'\xff.cove'
touch here.cove "$odd" "$bytes"

# Above 1 GiB: first the directories whose script is gone, then those run longest ago, until 768 MiB are left. One that
# a run holds stays, as does the run's own. The first run finds no `size`, so it measures every directory.
#
# name        MiB  script              last run     kept
rows=(
    "gone       100  $PWD/gone.cove      1minute    no"
    "gone-dir   100  $PWD/no/gone.cove   2minutes   no"
    "locked     300  $PWD/gone.cove      9days      yes"
    "unrecorded 100  -                   5days      no"
    "older      200  $PWD/here.cove      3days      no"
    "recent     300  $PWD/here.cove      1hour      yes"
    "unrecorded-recent 100 -             2hours     yes"
)
kept=()

for row in "${rows[@]}"; do
    read -r name size script age keep <<<"$row"
    build_dir "$name" "$size" "$script" "$age"
    [[ $keep == no ]] || kept+=("$name")
done

exec 9>"$run/locked.lock"
flock 9
"$COVE" run tool.cove
exec 9>&-
left "${kept[@]}"
total=$(cat "$run/size")
test "$total" -gt $((700 << 20))
test "$total" -lt $((768 << 20))

# The run counts what its directory grew by, and prunes nothing while the count is at most 1 GiB.
build_dir gone 1 "$PWD/gone.cove" 1day
edited_run
left "${kept[@]}" gone
test "$(cat "$run/size")" -gt "$total"

# A run of an unchanged script neither counts nor prunes, whatever the count, but it is the directory's last run.
echo $((2 << 30)) >"$run/size"
own=$(grep -lzxF "$PWD/tool.cove" "$run"/*/script)
touch -d '9 days ago' "$own"
"$COVE" run tool.cove
left "${kept[@]}" gone
test "$(cat "$run/size")" = $((2 << 30))
test -n "$(find "$own" -mtime -1)"

# A count that is too high, as after directories were removed by hand, is measured again and prunes nothing.
edited_run
left "${kept[@]}" gone
test "$(cat "$run/size")" -lt $((768 << 20))

# A script whose path is odd is there all the same: the directory without one, run later than both, goes before them.
rm -r "$run"
build_dir odd 100 "$odd" 1day
build_dir bytes 100 "$bytes" 1day
printf %s "$odd" >"$run/odd/script"
build_dir gone 900 "$PWD/gone.cove" 1hour
"$COVE" run tool.cove
left odd bytes

# A run that waits for the lock of a directory that is then removed, as pruning does, makes the directory again.
own=$(dirname "$(grep -lzxF "$PWD/tool.cove" "$run"/*/script)")
exec 9>"$own.lock"
flock 9
timeout 60 "$COVE" run tool.cove 9>&- &
waiting=$!

for _ in $(seq 600); do
    [[ $(ls -l "/proc/$waiting/fd" "/proc/$(pgrep -P "$waiting")/fd" 2>/dev/null) == *"$own.lock"* ]] && break
    sleep 0.1
done

rm -r "$own"
exec 9>&-
wait "$waiting"
test -x "$own/bin/tool"
