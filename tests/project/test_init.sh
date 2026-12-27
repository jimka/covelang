# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Keep git from finding a repository above this test's directory, which would stop `cove init` running `git init`.
export GIT_CEILING_DIRECTORIES=$(dirname "$PWD")

prints "created project 'demo'" "$COVE" init demo
test -f demo/cove.project
test -f demo/source/main.cove
[ "$(cat demo/.gitignore)" == "/build/" ]

if command -v git >/dev/null; then
    test -d demo/.git
    git init -q outer
    "$COVE" init outer/inner >/dev/null
    test ! -e outer/inner/.git
fi

# The program it writes is Cove's own: no warning, and in cove fmt's layout.
(cd demo && prints "Hello, Cove" "$COVE" run && "$COVE" check -Werror && "$COVE" fmt --check)
grep -qx 'import std::io;' demo/source/main.cove
fails "cove.project already exists in 'demo'" "$COVE" init demo
fails "'my app' cannot be a project name" "$COVE" init "my app"

# An existing .gitignore gets /build/ appended once.
mkdir kept
printf 'a.o' >kept/.gitignore
"$COVE" init kept >/dev/null
[ "$(cat kept/.gitignore)" == "$(printf 'a.o\n/build/')" ]
