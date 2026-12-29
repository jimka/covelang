# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

fails "'-o' needs a source file; a project's executable is build/<profile>/<name>" "$COVE" build -o x
[ "$status" -eq 2 ]
fails "'-d' needs a source file; a project's generated C goes to build/<profile>/c" "$COVE" build -d x
[ "$status" -eq 2 ]
fails "'--root' needs a source file; a project's sources are in source/" "$COVE" build --root x
[ "$status" -eq 2 ]
fails "'clean' takes no file" "$COVE" clean x.cove
[ "$status" -eq 2 ]
fails "'--release' needs a project; a single file has no profiles; '--cflag -O2' builds one optimized" "$COVE" build --release x.cove
[ "$status" -eq 2 ]
fails "'--c-visibility' needs 'strict' or 'transitive', not 'loose'" "$COVE" build --c-visibility loose
[ "$status" -eq 2 ]

# Each option belongs to the commands, and the mode, it takes effect in; any other use is an error.
fails "'-o' belongs to 'cove build'" "$COVE" run -o x source/main.cove
[ "$status" -eq 2 ]
fails "'-j' belongs to 'cove build', 'cove run' and 'cove test'" "$COVE" emit -j 2 source/main.cove
[ "$status" -eq 2 ]
fails "'-d' belongs to 'cove emit' and 'cove build'" "$COVE" check -d out source/main.cove
[ "$status" -eq 2 ]
fails "'--' belongs to 'cove run'" "$COVE" build -- a
[ "$status" -eq 2 ]
fails "'--watch' belongs to 'cove build', 'cove run', 'cove test' and 'cove check'" "$COVE" emit --watch
[ "$status" -eq 2 ]
mkdir build
touch build/kept
fails "'--release' belongs to 'cove deps', 'cove emit', 'cove check', 'cove build', 'cove run', 'cove test', \
'cove query' and 'cove fmt'" "$COVE" clean --release
[ "$status" -eq 2 ]
fails "cove: error: the option '--cc' is gone: Cove builds with '" "$COVE" init --cc gcc fresh
[[ $stderr == *"', the clang of the LLVM installation its libclang comes from (docs/build.md)"* ]]
[ "$status" -eq 2 ]
test -e build/kept
test ! -e fresh
"$COVE" build -j 2 source/main.cove -d out -o single
prints "hello from greet" ./single
prints "hello from greet" "$COVE" run -j 2 source/main.cove

# Outside any project: the fixture's cove.project must not be found by walking up.
outside=$(mktemp -d)
trap 'rm -rf "$outside"' EXIT
cd "$outside"
fails "no cove.project found" "$COVE" build
[ "$status" -eq 1 ]
fails "'-o' needs a source file" "$COVE" build -o x
[ "$status" -eq 2 ]
fails "usage: cove" "$COVE"
[ "$status" -eq 2 ]
