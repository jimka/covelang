# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A script's first line is `#!/usr/bin/env -S cove run`: `env` must find this cove, which keeps its builds here.
export PATH="$(dirname "$COVE"):$PATH"
export XDG_CACHE_HOME=$PWD/xdg
mkdir tools

# A module the script imports may start with an interpreter line too.
printf '#!/usr/bin/env -S cove run\nint twice(int n) { return 2 * n; }\n' >tools/helper.cove

cat >tools/my-tool <<'END'
#!/usr/bin/env -S cove run
import std::io;
import std::string;
import helper;

int main(int argc, char **argv) {
    for (int i = 0; i < argc; i++) {
        io::write_line(string::view(argv[i]));
    }

    io::printf("%d\n", helper::twice(argc));

    return 0;
}
END

chmod +x tools/my-tool
prints "$(printf 'tools/my-tool\na\n-v\n--\nx\n10')" tools/my-tool a -v -- x

# A second run of an unchanged script compiles and links nothing.
before=$(stamps xdg/cove/run | grep -E '/(obj|bin)/')
test -n "$before"
tools/my-tool >/dev/null
test "$(stamps xdg/cove/run | grep -E '/(obj|bin)/')" = "$before"

# An edit of a module the script imports is seen by the next run.
sed -i 's/2 \* n/3 * n/' tools/helper.cove
prints "$(printf 'tools/my-tool\n3')" tools/my-tool

# cove's options go before the file; everything after it is the program's.
prints "$(printf 'tools/my-tool\n--cflag\n-DX\n9')" "$COVE" run --cflag -DUNUSED tools/my-tool --cflag -DX

# The program's exit status is the script's.
printf '#!%s run\nint main() { return 7; }\n' "$COVE" >seven
chmod +x seven
status=0
./seven || status=$?
test "$status" = 7

# `env` and cove each replace themselves, so the program has the process the shell started.
cat >pid <<'END'
#!/usr/bin/env -S cove run
import std::io;
import c "unistd.h";

int main() {
    io::printf("%d\n", (int)getpid());

    return 0;
}
END

chmod +x pid
./pid >pid.out &
started=$!
wait "$started"
test "$(cat pid.out)" = "$started"

# The interpreter line still counts as a line, so diagnostics keep their line numbers.
printf '#!/usr/bin/env -S cove run\nint main() {\n    return 0 0;\n}\n' >broken
chmod +x broken
fails "broken:3:" ./broken

# Only `#!` at the very start of a file is an interpreter line; anywhere else it is a preprocessor line Cove rejects,
# while a preprocessor line it reads is kept.
printf ' #!/usr/bin/env -S cove run\nint main() { return 0; }\n' >spaced.cove
fails "'#' is not a preprocessor line Cove reads" "$COVE" run spaced.cove
printf 'int main() { return 0; }\n#!/usr/bin/env -S cove run\n' >second.cove
fails "'#' is not a preprocessor line Cove reads" "$COVE" run second.cove
printf 'import c "stdlib.h";\nint main() {\n#pragma GCC diagnostic warning "-Wformat"\n    return EXIT_SUCCESS;\n}\n' >include.cove
"$COVE" run include.cove

# A file without .cove is the module main.
[[ $("$COVE" deps tools/my-tool) == *"main ("* ]]
cp tools/my-tool tools/my-tool.cove
fails "not a valid module name segment" "$COVE" run tools/my-tool.cove
rm tools/my-tool.cove

# `cove build` would write the executable over the script, named like it.
cp tools/my-tool saved
(cd tools && fails "would replace the source file" "$COVE" build my-tool)
cmp saved tools/my-tool
"$COVE" build tools/my-tool -o built
prints "$(printf './built\n3')" ./built

# Two runs of one script started at once take turns building, and both run.
rm -rf xdg
tools/my-tool one >one.out &
first=$!
tools/my-tool one >two.out &
second=$!
wait "$first"
wait "$second"
test "$(cat one.out)" = "$(printf 'tools/my-tool\none\n6')"
cmp one.out two.out

# cove gives up the lock when it becomes the program, so a run whose program is still running holds up no other.
cat >waiter <<'END'
#!/usr/bin/env -S cove run
import std::io;
import std::string;

int main(int argc, char **argv) {
    if (argc > 1) {
        io::write_line("waiting");

        if (io::stdout.flush().failed()) {
            return 1;
        }

        io::File *hold, io::Error e = io::open_file(argv[1].to_str(), io::READ);

        if (e.failed() || hold.close().failed()) {
            return 1;
        }
    }

    return 0;
}
END

chmod +x waiter
mkfifo hold
timeout 60 ./waiter hold >held.out &
held=$!

for _ in $(seq 600); do
    [[ -s held.out ]] && break
    sleep 0.1
done

test -s held.out
timeout 20 ./waiter
# Opening the fifo is all the waiter waits for. A write could find it already closed, and SIGPIPE would end this shell
# with no report.
: >hold
wait "$held"

# Without a usable cache home, the script builds in a temporary directory, which is gone once the program runs; a
# temporary directory that does not exist is an error saying so.
mkdir tmp
prints "$(printf 'tools/my-tool\na\n6')" env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/tmp" "$COVE" run tools/my-tool a
test -z "$(ls -A tmp)"
fails 'cove: error: cannot create a temporary directory: No such file or directory' \
    env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/missing" "$COVE" run tools/my-tool a

# A native program inherits no descriptor on its own executable, cached or from a temporary directory: its shell lists
# the program's descriptors, and none points at the program's bin/fds.
printf 'import std::libc;\n\nint main(void) {\n    return system("ls -l /proc/$PPID/fd");\n}\n' >fds.cove
fds=$("$COVE" run fds.cove)
[[ $fds == *' 0 -> '* && $fds != *bin/fds* ]] || { printf '%s\n' "$fds"; exit 1; }
fds=$(env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/tmp" "$COVE" run fds.cove)
[[ $fds == *' 0 -> '* && $fds != *bin/fds* ]] || { printf '%s\n' "$fds"; exit 1; }

# A program built with ThreadSanitizer, whose runtime starts it again where the addresses are too random for it or the
# stack has no limit, runs from the cache and from a temporary directory, with its name, exit status and signal. A run
# may miss the race that `race` asks for, so only the program's own ending or the report's status, 66, is required.
cat >threads.cove <<'END'
import std::io;
import std::error;
import std::libc;
import std::string;
import std::thread;

struct Adder {
    int *total;
};

impl thread::Task for Adder {
    void run() {
        *self.total += 1;
    }
}

int main(int argc, char **argv) {
    int totals[2] = { 0 };
    bool race = argc > 1 && string::view(argv[1]) == "race";
    Adder first = { &totals[0] };
    Adder second = { &totals[race ? 0 : 1] };
    thread::Thread a, error::Error e = thread::spawn(&first);
    thread::Thread b, error::Error f = thread::spawn(&second);

    if (e.failed() || f.failed()) {
        return 1;
    }

    a.join();
    b.join();

    if (argc > 1 && !race) {
        abort();
    }

    io::printf("%s %d\n", argv[0], argc);

    return 3;
}
END

# threads PROGRAM...: PROGRAM, which `cove run` of threads.cove is, does as its arguments ask.
threads() {
    status=0
    out=$("$@") || status=$?
    [[ $status = 3 && $out = 'threads.cove 1' ]]
    status=0
    out=$("$@" race 2>race.err) || status=$?
    [[ $out = 'threads.cove 2' ]]
    [[ $status = 3 ]] || { [[ $status = 66 ]] && grep -q 'WARNING: ThreadSanitizer: data race' race.err; }
    status=0
    (ulimit -Sc 0; exec "$@" abort) 2>/dev/null || status=$?
    test "$status" = 134
}

# A machine may lack the runtime or refuse the memory layout it needs, as an empty program shows.
printf 'int main(void) {\n    return 0;\n}\n' >empty.cove
if "$COVE" build --cflag -fsanitize=thread empty.cove -o empty >/dev/null 2>&1 && ./empty >/dev/null 2>&1; then
    for stack in "$(ulimit -Ss)" "$(ulimit -Hs)"; do
        # AddressSanitizer, in a checked cove, refuses at random to start with an unlimited stack.
        if [ "$stack" = unlimited ] && grep -q __asan_init "$COVE"; then
            continue
        fi
        (
            ulimit -Ss "$stack"
            threads "$COVE" run --cflag -fsanitize=thread threads.cove
            threads env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/tmp" "$COVE" run --cflag -fsanitize=thread \
                threads.cove
        )
        test -z "$(ls -A tmp)"
    done
else
    echo 'skipped: ThreadSanitizer is not available'
fi

# A program the kernel starts through an interpreter runs, from the cache and from a temporary directory: here a shell
# script that a linker of the test's writes in place of the executable, as QEMU's user mode starts one built for another
# architecture through binfmt_misc. A dynamic loader that does not exist is an error saying so.
cat >fake-ld <<'SH'
#!/bin/sh
# Writes a shell script where a linker would write the executable.
while [ $# -gt 0 ]; do
    [ "$1" = -o ] && out=$2
    shift
done
printf '#!/bin/sh\necho "interpreted $*"\n' >"$out"
chmod +x "$out"
SH
chmod +x fake-ld
printf 'int main(void) {\n    return 0;\n}\n' >interpreted.cove
linked=(--cflag -Qunused-arguments --cflag "--ld-path=$PWD/fake-ld")
prints 'interpreted a b' "$COVE" run "${linked[@]}" interpreted.cove a b
prints 'interpreted a b' env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/tmp" "$COVE" run "${linked[@]}" \
    interpreted.cove a b
test -z "$(ls -A tmp)"
fails "': its dynamic loader or interpreter does not exist" \
    "$COVE" run --cflag -Qunused-arguments --cflag -Wl,--dynamic-linker=/nonexistent/ld.so interpreted.cove
# So does a project's program, and a project's test program, which start through execvp.
mkdir -p loaderless/source
printf '[project]\nname = "loaderless"\n\n[build]\nldflags = ["-Wl,--dynamic-linker=/nonexistent/ld.so"]\n' \
    >loaderless/cove.project
printf 'int main(void) {\n    return 0;\n}\n' >loaderless/source/main.cove
printf 'import std::test;\n\n[[test]] void runs() {}\n' >loaderless/source/main_test.cove
(cd loaderless && fails "/build/debug/loaderless': its dynamic loader or interpreter does not exist" "$COVE" run)
(cd loaderless && fails "cannot start test 'main_test::runs': its dynamic loader or interpreter does not exist" \
    "$COVE" test)

# A first run whose program has an error, and whose cache directory is new, reports the error alone: the answers of
# libclang it asked are kept in the directory it makes.
printf 'size_t size(void) {\n    return 0;\n}\n' >undeclared.cove
fails "'size_t' is not a declared type" "$COVE" run undeclared.cove
[[ $stderr != *'cannot write'* ]]
