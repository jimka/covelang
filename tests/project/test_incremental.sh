source "$(dirname "$0")/lib.sh"

# rebuilt CMD...: run CMD, which must succeed, and print the debug objects it compiled, sorted, one per line.
rebuilt() {
    touch marker
    "$@" >/dev/null
    find build/debug/obj -name '*.o' -newer marker -printf '%f\n' | sort
}

both=$(printf 'main.o\nnet__greet.o')

test "$(rebuilt "$COVE" build)" = "$both"
test "$(ls build/debug/obj)" = "$(printf 'command\nmain.d\nmain.o\nnet__greet.d\nnet__greet.o')"

test -z "$(rebuilt "$COVE" build)"
test ! build/debug/app -nt marker
test ! build/debug/c/main.c -nt marker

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

touch marker
"$COVE" build --release
test -f build/release/obj/main.o
test -z "$(find build/debug/obj -newer marker)"

rm build/debug/app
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
