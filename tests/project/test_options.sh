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
fails "'--release' needs a project; a single file has no profiles" "$COVE" build --release x.cove
[ "$status" -eq 2 ]
fails "'--c-visibility' needs 'strict' or 'transitive', not 'loose'" "$COVE" build --c-visibility loose
[ "$status" -eq 2 ]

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
