source "$(dirname "$0")/lib.sh"

"$COVE"
prints "hello from greet" build/debug/app

rm -r build
(cd source/net && "$COVE")
prints "hello from greet" build/debug/app

prints "$(printf 'hello from greet\narg a\narg b')" "$COVE" run -- a b

"$COVE" clean
test ! -e build
"$COVE" clean

"$COVE" emit
test -f build/debug/c/main.c
test -f build/debug/c/net__greet.c
test ! -e build/debug/app
"$COVE" deps | grep -qF source/net/greet.cove

# Diagnostics name files relative to the project directory, wherever cove starts.
printf 'int a__b;\n' >>source/net/greet.cove
(cd source/net && fails "source/net/greet.cove:10:5: error: identifier 'a__b'" "$COVE")
