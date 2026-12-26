# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# --watch (docs/build/commands.md, Watching): a run at once and after each change of contents, the watched set, the line
# naming what changed, cove run's program stopped and started again, and the list of what a run read. Each watcher runs
# under timeout, which ends it after 300 s at the latest and, when killed, passes the signal on to its whole process
# group: the watcher, its run and its program.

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

fails "'--watch' belongs to 'cove build', 'cove run', 'cove test' and 'cove check'" "$COVE" emit --watch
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

# Same contents, other suffixes, dot-names: no run, as the changed lines checked below show.
touch source/main.cove
echo notes >source/notes.txt
mkdir source/.cache
echo 'int x;' >source/.cache/x.cove
cp source/main.cove source/main.cove~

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

# A COVE_PATH module the program imports, and cove.project; a module of that directory that none imports starts no run,
# as the changed lines checked below show.
sed -i '1i import extra;' source/main.cove
waits 8
echo '// edited' >>path/extra.cove
waits 9
echo '// edited' >>path/ab.cove
echo '# edited' >>cove.project
waits 10

# A header the C compiler finds through an -I flag, outside source/.
mkdir inc
echo 'int glue2(void);' >inc/glue2.h
printf '[build]\ncflags = ["-Iinc"]\n' >>cove.project
waits 11
sed -i '1i import c "glue2.h";' source/main.cove
waits 12
echo 'int glue3(void);' >>inc/glue2.h
waits 13

# A module the run looked for and did not find: created in source/ or in a COVE_PATH directory, it starts a run.
sed -i '1i import later;' source/main.cove
waits 14
grep -q 'waiting for changes (exit status 1)' log
echo 'int later_value;' >source/later.cove
waits 15
sed -i 's/^import later;/import later2;/' source/main.cove
waits 16
echo 'int later2_value;' >path/later2.cove
waits 17
[ "$(grep -c 'waiting for changes (exit status 1)' log)" -eq 3 ]
sed -i '/^import later2;/d; /^import c "glue2.h";/d; /^import extra;/d' source/main.cove
waits 18

# A header that only the header note's recheck reads, in that -I directory: `isalpha`, called without its header,
# finds this ctype.h first, which declares nothing, so its error has no note. Creating the header starts no run, as no
# run read it yet; declaring `isalpha` there starts one, whose error has the note. The header it includes is watched
# too: defining the macro there that hides `isalpha` starts a run, whose error has no note again.
printf '%s\n' "// Named like the C library's header, this header declares nothing." '#include "ctype_body.h"' >inc/ctype.h
echo "// Included by ctype.h; it defines nothing." >inc/ctype_body.h
sed -i 's/return 0;/return isalpha(argc);/' source/main.cove
waits 19
[ "$(grep -c 'waiting for changes (exit status 1)' log)" -eq 4 ]
if grep -q "knows 'isalpha'" log; then echo "a note while ctype.h declares nothing" >&2; exit 1; fi
printf '%s\n' '#ifndef HIDE_ISALPHA' 'int isalpha(int);' '#endif' >>inc/ctype.h
waits 20
grep -q "note: the C compiler knows 'isalpha' as a function of the C library that \"ctype.h\" declares" log
echo '#define HIDE_ISALPHA' >inc/ctype_body.h
waits 21
[ "$(grep -c "knows 'isalpha'" log)" -eq 1 ]

[ "$(grep -c $'\x1b' log)" -eq 0 ]

# Each run after the first names the one file whose change started it, so no file above that starts no run was taken
# for a change, alone or beside another.
prints "changed: source/main.cove
changed: source/main.cove
changed: source/main.cove
changed: source/ffi/glue.h
changed: source/extra.cove
changed: source/extra.cove
changed: source/main.cove
changed: $PWD/path/extra.cove
changed: cove.project
changed: cove.project
changed: source/main.cove
changed: inc/glue2.h
changed: source/main.cove
changed: source/later.cove
changed: source/main.cove
changed: $PWD/path/later2.cove
changed: source/main.cove
changed: source/main.cove
changed: inc/ctype.h
changed: inc/ctype_body.h" grep '^changed: ' log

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
import c "stdlib.h";
import c "unistd.h";

int main(int argc, char **argv) {
    char dir[4096];
    printf("watch list %s\n", getenv("COVE_WATCH_LIST") != nullptr ? "seen" : "unseen");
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
grep -qx 'watch list unseen' log
first=$(awk '/^v1 /{print $2}' log)
grep -qx -- "v1 $first $(pwd -P)/source/net --watch" log

sed -i 's/v1/v2/; s/sleep(60)/sleep(0)/' source/main.cove
waits 1
grep -qx 'changed: source/main.cove' log
grep -q "^v2 [0-9]* $(pwd -P)/source/net --watch\$" log
if kill -0 "$first" 2>/dev/null; then echo "the first program still runs" >&2; exit 1; fi
grep -q 'waiting for changes (exit status 0)' log

stop_watcher

# The list of what a run read, which each run writes where COVE_WATCH_LIST says: cove test's scan of a file it does not
# test adds what that file imports, and a run whose '#if' decision fails keeps the headers that run included.
printf '[[test]] void t() {}\n' >source/a_test.cove
printf 'import extra;\n#if 0\n[[test]] void s() {}\n#endif\n' >source/scratch.cove
COVE_WATCH_LIST=$PWD/list "$COVE" test >/dev/null
grep -qx "$PWD/path/extra.cove" list
rm source/a_test.cove source/scratch.cove
mkdir guard
echo '#error broken' >guard/guard.h
cp source/main.cove main.saved
{ echo 'import c "guard.h";'; cat main.saved; printf '#if 1\n#endif\n'; } >source/main.cove
if COVE_WATCH_LIST=$PWD/list "$COVE" build --cflag -Iguard 2>/dev/null; then exit 1; fi
grep -q 'guard/guard.h$' list

# A header saved while its program compiles: the run that the save starts compiles it. The compiler opens the FIFO
# `gate` once it has read the headers, and waits there until the save (test_incremental.sh).
mkdir saved saved/source
cd saved
printf '[project]\nname = "saved"\n' >cove.project
printf 'import c "n.h";\nimport c "stdio.h";\n\nint main() {\n    printf("%%d\\n", NUMBER);\n\n    return 0;\n}\n' >source/main.cove
printf '#define NUMBER 1\n__asm__(".include \\"gate\\"");\n' >source/n.h
mkfifo gate
timeout 300 "$COVE" run --watch </dev/null >log 2>&1 &
watcher=$!
exec 9>gate
sed -i 's/NUMBER 1/NUMBER 2/' source/n.h
rm gate
touch gate
exec 9>&-
waits 2
grep -qx 'changed: source/n.h' log
grep -qx 2 log
stop_watcher
