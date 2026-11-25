# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

here=$(pwd -P)
three=$'hello from greet\nhello from extra\nhello from std'
export COVE_PATH=/nonexistent::path COVE_HOME=home

mkdir -p source/std
cp path/std/text.cove source/std/text.cove
cat >source/main.cove <<'END'
import net::greet;
import extra;
import std::text;

int main() {
    greet::hello();
    extra::hello();
    text::hello();

    return 0;
}
END

# The source root shadows path/net, extra comes from COVE_PATH, std only from the system directory.
prints "$three" "$COVE" run

# Relative entries mean the directory cove starts in.
(cd source && export COVE_PATH=../path COVE_HOME=../home && prints "$three" "$COVE" run)

deps=$("$COVE" deps)
[[ $deps == *"$here/path/extra.cove"* && $deps == *"$here/home/std/text.cove"* ]]

COVE_HOME=nohome fails "cannot find module 'std::text' (looked for '$here/nohome/std/text.cove')" "$COVE" build

sed -i 's/^import extra;/import absent;/' source/main.cove
fails "cannot find module 'absent' (looked for 'source/absent.cove', '/nonexistent/absent.cove', '$here/path/absent.cove', '$here/home/absent.cove')" "$COVE" build
sed -i 's/^import absent;/import extra;/' source/main.cove

fails "'std' is reserved for system modules" "$COVE" deps source/std/text.cove --root source

# The default system directory is beside the executable.
mkdir -p inst/bin inst/lib/cove
cp "$COVE" inst/bin/cove
cp -r home/std inst/lib/cove/std
(unset COVE_HOME; prints "$three" "$here/inst/bin/cove" run)
