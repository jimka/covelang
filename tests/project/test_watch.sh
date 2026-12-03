# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# --watch (docs/build.md, Watching): a run at once and after each change of contents, the watched set, and cove run's
# program stopped and started again. Each watcher runs under timeout, which ends it after 300 s at the latest and, when
# killed, passes the signal on to its whole process group: the watcher, its run and its program.

watcher=

# stop_watcher: end the running watcher, if any, and wait for it.
stop_watcher() {
    if [ -n "$watcher" ]; then
        kill "$watcher" 2>/dev/null || true
        wait "$watcher" 2>/dev/null || true
        watcher=
    fi
}

trap stop_watcher EXIT

# waits N: wait up to 60 s until log holds N "waiting for changes" lines.
waits() {
    for _ in $(seq 600); do
        [ "$(grep -c 'waiting for changes' log)" -ge "$1" ] && return 0
        sleep 0.1
    done

    echo "no run $1 within 60 s:" >&2
    cat log >&2
    return 1
}

# shows PATTERN: wait up to 60 s until a line of log matches PATTERN.
shows() {
    for _ in $(seq 600); do
        grep -q "$1" log && return 0
        sleep 0.1
    done

    echo "no line '$1' within 60 s:" >&2
    cat log >&2
    return 1
}

fails "'--watch' belongs to 'build', 'run', 'test' and 'check'" "$COVE" emit --watch
[ "$status" -eq 2 ]
fails "'--watch' needs a project; a single file is not watched" "$COVE" build --watch source/main.cove
[ "$status" -eq 2 ]
fails "'--watch' checks the saved files on each change; it takes no '--unsaved'" \
    timeout 60 "$COVE" check --watch --unsaved </dev/null
[ "$status" -eq 2 ]

export COVE_PATH=$PWD/path
timeout 300 "$COVE" build --watch </dev/null >log 2>&1 &
watcher=$!

waits 1
grep -q 'waiting for changes (exit status 0)' log
prints "hello from greet" build/debug/app

# A change of contents runs again.
sed -i 's/arg %s/argument %s/' source/main.cove
waits 2
prints "$(printf 'hello from greet\nargument x')" build/debug/app x

# Same contents, other suffixes, dot-names: no run.
touch source/main.cove
echo notes >source/notes.txt
mkdir source/.cache
echo 'int x;' >source/.cache/x.cove
cp source/main.cove source/main.cove~
sleep 1.5
[ "$(grep -c 'waiting for changes' log)" -eq 2 ]

# An error, then its fix.
echo 'int oops(' >>source/main.cove
waits 3
grep -q 'waiting for changes (exit status 1)' log
sed -i '$d' source/main.cove
waits 4
[ "$(grep -c 'waiting for changes (exit status 0)' log)" -eq 3 ]

# A header in a subdirectory of source/, a new file and a removed one.
mkdir source/ffi
echo 'int glue(void);' >source/ffi/glue.h
waits 5
echo 'int unused;' >source/extra.cove
waits 6
rm source/extra.cove
waits 7

# A COVE_PATH module, imported or not, and cove.project.
echo '// edited' >>path/ab.cove
waits 8
echo '# edited' >>cove.project
waits 9
[ "$(grep -c $'\x1b' log)" -eq 0 ]

stop_watcher

# Only the arguments taken as the flag leave the runs' command line, each of them, so that no run watches too: a
# `--watch` that is an option's value stays, and the C compiler, deciding the fixture's `#if` lines, rejects it.
: >log
timeout 300 "$COVE" check --watch --watch --cflag --watch </dev/null >log 2>&1 &
watcher=$!
waits 1
grep -q 'waiting for changes (exit status' log
if pgrep -f -- 'check --watch --cflag --watch$' >/dev/null; then echo "a run watches too" >&2; exit 1; fi
stop_watcher

# cove run --watch: the program runs from where cove started, with the arguments after --, `--watch` among them, and
# a change stops it.
# Each run starts there too, so a relative COVE_PATH entry names the directory it names for the command alone.
cat >source/main.cove <<'COVE'
import extra;
import c "stdio.h";
import c "unistd.h";

int main(int argc, char **argv) {
    char dir[4096];
    extra::hello();
    printf("v1 %d %s %s\n", (int)getpid(), getcwd(dir, sizeof dir), argc > 1 ? argv[1] : "-");
    fflush(stdout);
    sleep(60);

    return 0;
}
COVE
: >log
(cd source/net && COVE_PATH=../../path exec timeout 300 "$COVE" run --watch -- --watch </dev/null >../../log 2>&1) &
watcher=$!

shows '^v1 '
first=$(awk '/^v1 /{print $2}' log)
grep -qx -- "v1 $first $(pwd -P)/source/net --watch" log

sed -i 's/v1/v2/; s/sleep(60)/sleep(0)/' source/main.cove
waits 1
grep -q "^v2 [0-9]* $(pwd -P)/source/net --watch\$" log
if kill -0 "$first" 2>/dev/null; then echo "the first program still runs" >&2; exit 1; fi
grep -q 'waiting for changes (exit status 0)' log

stop_watcher
