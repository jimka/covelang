source "$(dirname "$0")/lib.sh"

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

both=$(printf 'main.o\nnet__greet.o')

test "$(rebuilt "$COVE" build)" = "$both"
test "$(ls build/debug/obj)" = "$(printf 'command\nmain.d\nmain.o\nmain.sum\nnet__greet.d\nnet__greet.o\nnet__greet.sum')"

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

echo '#error broken' >>source/net/greet.cove
fails "C compiler 'cc' failed" "$COVE" build --cc cc
[[ $stderr == *broken* ]]
test ! -e build/debug/app
test -z "$(find build/debug/obj -name '*.log')"
sed -i '/#error/d' source/net/greet.cove
"$COVE" build

# A failed build with new flags must not leave objects that a build with the old flags would keep.
printf '#ifdef BREAK\n#error broken\n#endif\n' >>source/main.cove
fails "broken" "$COVE" build -j 2 --cflag -DBREAK
test "$(rebuilt "$COVE" build)" = "$both"

# An object compiled in a failed build has no record, so reverting its edit compiles it again.
sed -i 's/from edited/from reverted/' source/net/greet.cove
echo '#error stop' >>source/main.cove
fails "stop" "$COVE" build -j 2
sed -i 's/from reverted/from edited/' source/net/greet.cove
sed -i '/#error stop/d' source/main.cove
prints "hello from edited" "$COVE" run

printf '[project]\nname = "app"\n[build]\ncflags = ["-Wall"]\n' >cove.project
sed -i 's/^void hello() {$/&\n    int spare = 0;/' source/net/greet.cove
err=$("$COVE" build 2>&1 >/dev/null)
[[ $err == *"unused variable"* ]]
test -z "$(find build/debug/obj -name '*.log')"

# A missing compiler fails every parallel compile the same way; its message is printed once.
fails "C compiler 'no-such-cc' failed" "$COVE" build -j 2 --cc no-such-cc
[ "$(grep -c 'No such file' <<<"$stderr")" -eq 1 ]

# -MP adds a rule per header to the .d files, which must not make every build a full one.
"$COVE" build --cflag -MP
test -z "$(rebuilt "$COVE" build --cflag -MP)"

"$COVE" build -j 1
fails "'-j' needs a positive number" "$COVE" build -j 0
test "$status" -eq 2
fails "'-j' needs a positive number" "$COVE" build -j x
test "$status" -eq 2

"$COVE" build source/main.cove -d out -o single -j 2
prints "hello from edited" ./single
test ! -e obj
test ! -e out/obj
