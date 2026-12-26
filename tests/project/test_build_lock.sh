# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The lock of a build's directory (docs/build/compiling.md, Builds at once). A build is held open without timing: the
# assembler, which only the C compiler runs, opens the FIFO `gate`, and waits there until the test opens it.
printf '[project]\nname = "app"\n' >cove.project
rm -r source
mkdir source
printf 'import c "n.h";\nimport c "stdio.h";\n\nint main() {\n    printf("%%d\\n", NUMBER);\n    (void)getchar();\n\n    return 0;\n}\n' >source/main.cove
printf '#define NUMBER 1\n__asm__(".include \\"gate\\"");\n' >source/n.h
printf 'import c "stdio.h";\n\nint main() {\n    puts("loose");\n\n    return 0;\n}\n' >loose.cove

# says FILE TEXT: wait up to 60 s until FILE holds TEXT.
says() {
    for _ in $(seq 600); do
        grep -qF -- "$2" "$1" && return 0
        sleep 0.1
    done

    echo "no '$2' within 60 s in $1:" >&2
    cat "$1" >&2
    return 1
}

# On a failure, end what still runs; closing the gate ends the compilers. The suite then removes the directories.
trap 'kill -9 $(jobs -p) 2>/dev/null || true; chmod -f u+w sealed || true' EXIT

waiting="cove: note: waiting for another cove that builds here, which holds 'build/debug.lock'"
mkfifo gate
"$COVE" build 2>first &
first=$!
exec 9>gate

# While that build compiles: a check does not wait, nor does another profile's emit; a build waits, and then reads the
# sources as they are, not as they were when it started.
timeout 60 "$COVE" check
timeout 60 "$COVE" emit --release
"$COVE" build 2>second 9>&- &
second=$!
says second "$waiting"
sed -i 's/NUMBER 1/NUMBER 2/' source/n.h
rm gate
touch gate
exec 9>&-
wait "$first"
wait "$second"
[ ! -s first ]
[ "$(cat second)" = "$waiting" ]
prints 2 build/debug/app </dev/null
test -z "$(rebuilt timeout 60 "$COVE" build)"

# A build whose cove is killed leaves no lock once its compiler, which it leaves behind, has ended; until then that
# compiler could still write into the next build. The next build gives the program of the sources it reads.
rm gate
mkfifo gate
sed -i 's/NUMBER 2/NUMBER 3/' source/n.h
"$COVE" build 2>first &
first=$!
exec 9>gate
kill -9 "$first"
wait "$first" 2>/dev/null || true
"$COVE" build 2>second 9>&- &
second=$!
says second "$waiting"
sed -i 's/NUMBER 3/NUMBER 4/' source/n.h
rm gate
touch gate
exec 9>&-
wait "$second"
prints 4 build/debug/app </dev/null

# `cove run` holds the lock while it builds, not while the program runs, nor does the program hold it.
mkfifo input
"$COVE" run <input >ran &
run=$!
exec 9>input
until [ -n "$(pgrep -P "$run" -x app)" ]; do sleep 0.1; done
flock -n build/debug.lock true
timeout 60 "$COVE" build
exec 9>&-
wait "$run"
[ "$(cat ran)" = 4 ]

# A single file's build locks its C directory, and a project's lock is not its own.
flock build/debug.lock timeout 60 "$COVE" build loose.cove -o loose
prints loose ./loose
exec 9>cove-out/cove-lock
flock 9
"$COVE" build loose.cove -o loose 2>second 9>&- &
second=$!
says second "${waiting/build\/debug.lock/cove-out/cove-lock}"
exec 9>&-
wait "$second"

# A C compiler that fails without a word: cove names the C file and gives the command.
rm gate
mkfifo gate
sed -i 's/NUMBER 4/NUMBER 5/' source/n.h
"$COVE" build 2>first &
first=$!
exec 9>gate
pkill -9 -P "$first" clang
exec 9>&-
if wait "$first"; then echo "a build whose compiler was killed succeeded" >&2; exit 1; fi
grep -q "^cove: note: the C compiler printed nothing about 'build/debug/c/main.c'; its command was: /.*/clang .* -c " first
grep -q "clang' failed (Killed)" first

# A directory that cannot be written is named with its reason.
mkdir sealed
cp loose.cove sealed
chmod a-w sealed

if [ ! -w sealed ]; then  # root writes it all the same
    (cd sealed && fails "error: cannot create output directory 'cove-out': Permission denied" "$COVE" build loose.cove)
fi
