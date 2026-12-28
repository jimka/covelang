# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

both=$(printf 'main.o\nnet__greet.o')

test "$(rebuilt "$COVE" build)" = "$both"
test "$(ls build/debug/obj)" = "$(printf 'command\nmain.d\nmain.o\nmain.sum\nnet__greet.d\nnet__greet.o\nnet__greet.sum\nobjects')"

before=$(stamps build/debug)
test -z "$(rebuilt "$COVE" build)"
test "$(stamps build/debug)" = "$before"

# Only content counts: an input touched without a change compiles nothing.
touch build/debug/c/main.c
before=$(stamps build/debug)
test -z "$(rebuilt "$COVE" build)"
test "$(stamps build/debug)" = "$before"

# Times do not count either: an object and an executable dated in the future, as after the clock steps back, are rebuilt.
touch -d '+1 hour' build/debug/obj/net__greet.o build/debug/app
sed -i 's/from greet/from edited/' source/net/greet.cove
test "$(rebuilt "$COVE" build)" = net__greet.o
prints "hello from edited" "$COVE" run

test "$(rebuilt "$COVE" build --cflag -DX)" = "$both"
test "$(rebuilt "$COVE" build)" = "$both"

printf '[build]\nlibs = ["m"]\n' >>cove.project
test "$(rebuilt "$COVE" build)" = "$both"

rm build/debug/app
test -z "$(rebuilt "$COVE" build)"
test -x build/debug/app

rm build/debug/obj/main.d
test "$(rebuilt "$COVE" build)" = main.o

# A file the dependency file lists that is gone, such as a deleted header, compiles the object again.
sed -i '1s|: |: gone.h |' build/debug/obj/main.d
test "$(rebuilt "$COVE" build)" = main.o

before=$(stamps build/debug/obj)
"$COVE" build --release
test -f build/release/obj/main.o
test "$(stamps build/debug/obj)" = "$before"

# An error only the C compiler finds: a call of a function its attribute forbids calling.
printf '[[gnu::error("broken")]] void forbidden(void);\n\nvoid calls_forbidden() {\n    forbidden();\n}\n' \
    >>source/net/greet.cove
fails "/clang' failed (exit status 1)" "$COVE" build
[[ $stderr == *broken* ]]
test ! -e build/debug/app
test -z "$(find build/debug/obj -name '*.log')"
sed -i '/forbidden/,$d' source/net/greet.cove
"$COVE" build

# A program that cannot be started, and a compile whose log cannot be written, say why; root writes anywhere.
"$COVE" build
chmod -x build/debug/app
fails "cannot run '$(pwd -P)/build/debug/app': Permission denied" "$COVE" run
chmod +x build/debug/app

if [ "$(id -u)" != 0 ]; then
    sed -i 's/from edited/from locked/' source/net/greet.cove
    chmod a-w build/debug/obj
    fails "could not be started: cannot write 'build/debug/obj/net__greet.log': Permission denied" "$COVE" build
    chmod u+w build/debug/obj
    sed -i 's/from locked/from edited/' source/net/greet.cove
fi

# A failed build with new flags must not leave objects that a build with the old flags would keep.
printf '#ifdef BREAK\n[[gnu::error("broken")]] void breaks(void);\n\nvoid calls_breaks() {\n    breaks();\n}\n#endif\n' \
    >>source/main.cove
fails "broken" "$COVE" build -j 2 --cflag -DBREAK
test "$(rebuilt "$COVE" build)" = "$both"

# An object compiled in a failed build has no record, so reverting its edit compiles it again.
sed -i 's/from edited/from reverted/' source/net/greet.cove
printf '[[gnu::error("stop")]] void stops(void);\n\nvoid calls_stops() {\n    stops();\n}\n' >>source/main.cove
fails "stop" "$COVE" build -j 2
sed -i 's/from reverted/from edited/' source/net/greet.cove
sed -i '/void stops/,$d' source/main.cove
prints "hello from edited" "$COVE" run

printf '[project]\nname = "app"\n[build]\ncflags = ["-Wall"]\n' >cove.project
sed -i 's/^void hello() {$/&\n    int spare = 0;/' source/net/greet.cove
err=$("$COVE" build 2>&1 >/dev/null)
[[ $err == *"unused variable"* ]]
test -z "$(find build/debug/obj -name '*.log')"

# A flag clang does not know fails every parallel compile the same way; its message is printed once. libclang still
# parses with it, so Cove decides the `#if` lines first.
fails "/clang' failed (exit status 1)" "$COVE" build -j 2 --cflag -fno-such-flag
[ "$(grep -c 'unknown argument' <<<"$stderr")" -eq 1 ]

# -MP adds a rule per header to the .d files, which must not make every build a full one.
"$COVE" build --cflag -MP
test -z "$(rebuilt "$COVE" build --cflag -MP)"

"$COVE" build -j 1
fails "'-j' needs a positive number" "$COVE" build -j 0
test "$status" -eq 2
fails "'-j' needs a positive number" "$COVE" build -j x
test "$status" -eq 2

# A single file compiles as a project does: at most -j files at once, into obj beside its C, only what changed.
"$COVE" build source/main.cove -d out -o single -j 2
prints "hello from edited" ./single
test ! -e obj
test -f out/obj/main.o -a -f out/obj/net__greet.o
before=$(stamps out/obj)
"$COVE" build source/main.cove -d out -o single
test "$(stamps out/obj)" = "$before"
sed -i 's/from edited/from single/' source/net/greet.cove
"$COVE" build source/main.cove -d out -o single
prints "hello from single" ./single
[ "$(comm -13 <(echo "$before") <(stamps out/obj) | grep -c '\.o ')" -eq 1 ]
sed -i 's/from single/from edited/' source/net/greet.cove

# A header the dependency file lists that cannot be read once its object compiled is a warning: that object is compiled
# again on every build. clang lists the missing file that -fdepfile-entry names.
gone=(--cflag -Xclang --cflag -fdepfile-entry=source/gone.h)
err=$("$COVE" build "${gone[@]}" 2>&1 >/dev/null)
[[ $err == *"warning: cannot read 'source/gone.h', which 'build/debug/c/main.c' depends on, so it is compiled again \
on every build"* ]]
fails "error: cannot read 'source/gone.h'" "$COVE" build "${gone[@]}" -Werror
test ! -e build/debug/app

# Dependency files name paths as make reads them: a project directory with a space, and headers whose directories hold
# a space, a '#', a '$' and a ':', which ends no rule, so that a second build compiles nothing.
mkdir "my proj"
cp -r source cove.project "my proj"
cd "my proj"
headers=()

for dir in 'a b' 'c#1' '$x' 'k:l'; do
    mkdir "$dir"
    echo "int in_$((${#headers[@]} / 2))(void);" >"$dir/odd.h"
    headers+=(--cflag "-include$PWD/$dir/odd.h")
done

"$COVE" build "${headers[@]}"
test -z "$(rebuilt "$COVE" build "${headers[@]}")"
test -s build/debug/obj/main.sum
grep -qF 'a\ b/odd.h' build/debug/obj/main.d
cd ..

# A header saved while its program compiles is compiled by the next build, which reads what cove read, not what the
# header holds by then. The compiler, not libclang, opens the FIFO `gate`, once it has read every header, and waits there
# until the test opens it.
# The header is found in the source root, by a flag with a leading `./`, and beside a single file, whose root is `.`.
saved_while_compiling() {
    local header=$1 exe=$2
    shift 2
    rm -rf build gate "$exe"
    printf '#define NUMBER 1\n__asm__(".include \\"gate\\"");\n' >"$header"
    mkfifo gate
    "$COVE" build "$@" &
    build=$!
    exec 9>gate
    sed -i 's/NUMBER 1/NUMBER 2/' "$header"
    exec 9>&-
    wait "$build"
    rm gate
    touch gate
    prints 1 "./$exe"
    test "$(rebuilt "$COVE" build "$@")" = main.o
    prints 2 "./$exe"
    test -z "$(rebuilt "$COVE" build "$@")"
    rm "$header"
}

mkdir saved
cd saved
mkdir source include
printf '[project]\nname = "saved"\n' >cove.project
printf 'import c "n.h";\nimport c "stdio.h";\n\nint main() {\n    printf("%%d\\n", NUMBER);\n\n    return 0;\n}\n' >source/main.cove
saved_while_compiling source/n.h build/debug/saved
saved_while_compiling include/n.h build/debug/saved --cflag -I./include
cp source/main.cove .
saved_while_compiling n.h main main.cove -d build/debug

# An importer that reads only an element of an array compiles again when the array's length changes, which its module's
# header declares, and not when a value does.
rm -rf case
mkdir -p case/source
cd case
printf '[project]\nname = "case"\n' >cove.project
printf 'int t[] = { 1, 2, 3 };\n' >source/m.cove
printf 'import m;\n\nint main() {\n    return m::t[0] - 1;\n}\n' >source/main.cove
"$COVE" build
sed -i 's/2, 3/2, 4/' source/m.cove
test "$(rebuilt "$COVE" build)" = m.o
sed -i 's/2, 4/2, 4, 5/' source/m.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'm.o\nmain.o')"
cd ..
