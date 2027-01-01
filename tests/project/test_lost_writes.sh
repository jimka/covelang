# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# A file cove cannot write whole is an error, and a source file keeps its text.
source "$(dirname "$0")/lib.sh"

# full CMD...: run CMD where no file can grow, as on a full disk: every write to a file fails.
full() {
    (
        trap '' XFSZ
        ulimit -f 0
        "$@"
    )
}

mkdir -p fmt/source
cd fmt
printf '[project]\nname = "fmt"\n' >cove.project
printf 'int  main(void) { return 0; }\n' >wide.txt
cp wide.txt source/main.cove

# cove fmt leaves the source, and no file beside it, and does not list it as formatted.
fails "cannot write 'source/main.cove': File too large" full "$COVE" fmt
test -z "$(full "$COVE" fmt 2>/dev/null)"
cmp wide.txt source/main.cove
test "$(ls -A source)" = main.cove

# So with a file that may not be written, though its directory may.
chmod 400 source/main.cove
fails "cannot write 'source/main.cove': Permission denied" "$COVE" fmt
cmp wide.txt source/main.cove

# A directory that takes no new file has no place for the new text, which the error says.
chmod 600 source/main.cove
chmod 500 source
fails "cannot write 'source/main.cove': its directory takes no new file: Permission denied" "$COVE" fmt
chmod 700 source
cmp wide.txt source/main.cove

# A formatted file keeps its mode, and a symbolic link stays one.
chmod 750 source/main.cove
mv source/main.cove real.cove
ln -s ../real.cove source/main.cove
prints source/main.cove "$COVE" fmt
test -L source/main.cove
test "$(cat real.cove)" = "$(printf 'int main(void) {\n    return 0;\n}')"
test "$(stat -c %a real.cove)" = 750
test "$(ls -A . source | tr '\n' ' ')" = '.: cove.project real.cove source wide.txt  source: main.cove '

# Generated C that is cut short is an error too, as is a names file, and the next run writes them again.
fails "cannot write 'build/debug/c/" full "$COVE" emit
"$COVE" build
echo 'int more(void) { return 1; }' >>source/main.cove
fails "File too large" full "$COVE" build
"$COVE" build
grep -q more build/debug/c/*.c

# cove init leaves no part of a file, which a later init would take for the user's.
mkdir ../new
fails "cannot write '../new/source/main.cove': File too large" full "$COVE" init ../new
test -z "$(find ../new -type f)"

# cove.project comes last, so an init that stopped before it can run again.
mkdir ../new/.gitignore
fails "cannot write '../new/.gitignore'" "$COVE" init ../new
rmdir ../new/.gitignore
"$COVE" init ../new
test -s ../new/cove.project

# A symbolic link to a file that is not there is not replaced by a file.
mkdir ../linked
ln -s gone ../linked/.gitignore
fails "cannot write '../linked/.gitignore': No such file or directory" "$COVE" init ../linked
test -L ../linked/.gitignore

# A run directory that cannot note its script is left alone; the program is built in a temporary one.
echo 'int main() { return 0; }' >alone.cove
"$COVE" run alone.cove
runs=${XDG_CACHE_HOME:-$HOME/.cache}/cove/run
dir=$(dirname "$(grep -lx "$PWD/alone.cove" "$runs"/*/script)")
chmod 400 "$dir/script"
before=$(stamps "$dir")
echo 'int main() { return 3; }' >alone.cove
fails "" "$COVE" run alone.cove
test "$status" = 3
test "$(stamps "$dir")" = "$before"

# What cove prints is lost where stdout cannot take it.
for args in "help" "fmt --print source/main.cove" "check --index" "query def main" "deps"; do
    fails "cannot write to stdout" sh -c "'$COVE' $args >/dev/full"
done
