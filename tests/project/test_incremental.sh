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
fails "C compiler 'cc' failed" "$COVE" build --cc cc
[[ $stderr == *broken* ]]
test ! -e build/debug/app
test -z "$(find build/debug/obj -name '*.log')"
sed -i '/forbidden/,$d' source/net/greet.cove
"$COVE" build

# A compiler that cannot start, and one a signal ends, are told apart from one that fails. A file with no `#if` needs
# no compiler before its compile.
printf 'int main() {\n    return 0;\n}\n' >plain.cove
fails "C compiler 'cove-no-such-cc' could not be started: No such file or directory" "$COVE" build plain.cove \
    --cc cove-no-such-cc
printf '#!/bin/sh\ncase " $* " in *" -c "*) kill -9 $$ ;; esac\nexec cc "$@"\n' >kill-cc
chmod +x kill-cc
fails "C compiler '$PWD/kill-cc' failed (Killed)" "$COVE" build --cc "$PWD/kill-cc"

# A program that cannot be started, and a compile whose log cannot be written, say why; root writes anywhere.
"$COVE" build
chmod -x build/debug/app
fails "cannot run '$(pwd -P)/build/debug/app': Permission denied" "$COVE" run
chmod +x build/debug/app

if [ "$(id -u)" != 0 ]; then
    sed -i 's/from edited/from locked/' source/net/greet.cove
    chmod a-w build/debug/obj
    fails "C compiler 'cc' could not be started: cannot write 'build/debug/obj/net__greet.log': Permission denied" \
        "$COVE" build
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

# A missing compiler fails every parallel compile the same way; its message is printed once. The wrapper preprocesses
# and names its target, so that Cove can decide the `#if` lines, and runs a compiler that is missing for the rest, which
# the wrapper's shell reports with exit status 127: a compiler that ran and failed.
printf '#!/bin/sh\ncase " $* " in *" -E "*|*" -dumpmachine "*) exec cc "$@" ;; esac\nexec no-such-cc "$@"\n' >half-cc
chmod +x half-cc
fails "C compiler '$PWD/half-cc' failed (exit status 127)" "$COVE" build -j 2 --cc "$PWD/half-cc"
[ "$(grep -c 'not found' <<<"$stderr")" -eq 1 ]

# The stamp names the compiler's files: an edit of the wrapper compiles every object again.
printf '#!/bin/sh\nexec cc "$@"\n' >wrap-cc
chmod +x wrap-cc
"$COVE" build --cc "$PWD/wrap-cc"
test -z "$(rebuilt "$COVE" build --cc "$PWD/wrap-cc")"
echo '# edited' >>wrap-cc
test "$(rebuilt "$COVE" build --cc "$PWD/wrap-cc")" = "$both"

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

# A header the dependency file lists that is gone once its object compiled is a warning: that object is compiled again
# on every build. The wrapper removes it after compiling main.c.
cp source/main.cove main.saved
sed -i '1i import c "gone.h";' source/main.cove
echo '#define GONE 1' >source/gone.h
printf '#!/bin/sh\ncc "$@" || exit\ncase " $* " in *"/main.c "*) rm -f source/gone.h ;; esac\n' >rm-cc
chmod +x rm-cc
err=$("$COVE" build --cc "$PWD/rm-cc" 2>&1 >/dev/null)
[[ $err == *"warning: cannot read 'source/gone.h', which 'build/debug/c/main.c' depends on, so it is compiled again \
on every build"* ]]
echo '#define GONE 1' >source/gone.h
fails "error: cannot read 'source/gone.h'" "$COVE" build --cc "$PWD/rm-cc" -Werror
test ! -e build/debug/app
cp main.saved source/main.cove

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
