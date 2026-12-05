# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

here=$(pwd -P)
cc -c clib/a.c -o clib/a.o
cc -c clib/b.c -o clib/b.o
ar rcs clib/liba.a clib/a.o
ar rcs clib/libb.a clib/b.o
export COVE_PATH=path

# fake.h is in a directory on no -I, so only the package's flags find it.
mkdir inc
echo 'int a(void);' >inc/fake.h
printf 'import c "fake.h" link "m" pkg "fake";\nexport c "fake.h";\n' >path/fake.cove
cat >source/main.cove <<'END'
import fake;
import c "stdio.h" link "c";

int main() {
    printf("a is %d\n", a());

    return 0;
}
END

table='[pkg."fake"]
cflags = ["-Iinc"]
ldflags = ["-Lclib", "-la", "-lb"]'

# A [pkg.fake] table gives the flags, and pkg-config is never run.
echo "$table" >>cove.project
PKG_CONFIG=/nonexistent/pkg-config prints "a is 3" "$COVE" run
grep -q -- ' -Iinc ' build/debug/obj/command
# fake is a binding module: its export line passes fake.h on, so main sees a() without a warning (spec 2.2).
[[ $(PKG_CONFIG=/nonexistent/pkg-config "$COVE" check 2>&1) != *"is not visible here"* ]]
grep -qE -- ' -lc -lm -Lclib -la -lb -lm$' build/debug/obj/command

# Without the table, cove runs $PKG_CONFIG and shows its output; deps never asks.
printf '[project]\nname = "app"\n' >cove.project
PKG_CONFIG=/nonexistent/pkg-config fails "cannot get the flags of package 'fake' from pkg-config; install its \
development files, or give its flags in a [pkg.fake] table in cove.project" "$COVE" build
[[ $stderr == *'/nonexistent/pkg-config'* ]]
PKG_CONFIG=/nonexistent/pkg-config "$COVE" deps >/dev/null

# pkg-config's output is split by its quoting, which escapes a space with a backslash, and its warnings are shown also
# when it succeeds.
mkdir "my inc"
mv inc/fake.h "my inc/fake.h"
cat >fake-pkg-config <<'SH'
#!/bin/sh
echo "fake-pkg-config: a warning for $1" >&2
case $1 in
--cflags) printf '%s\n' "-I$(dirname "$0" | sed 's/ /\\ /g')/my\\ inc" ;;
--libs) printf '%s\n' "-L$(dirname "$0")/clib -la -lb" ;;
esac
SH
chmod +x fake-pkg-config
out=$(PKG_CONFIG="$here/fake-pkg-config" "$COVE" run 2>err)
[ "$out" = "a is 3" ]
grep -q 'fake-pkg-config: a warning for --cflags' err
mv "my inc/fake.h" inc/fake.h

# A package's requirements go to pkg-config as written, each once, all in one run per flag kind, the importer's first.
cat >log-pkg-config <<'SH'
#!/bin/sh
printf '%s\n' "$@" >>"$(dirname "$0")/pkg-config.log"
case $1 in
--cflags) echo "-I$(dirname "$0")/inc" ;;
--libs) echo "-L$(dirname "$0")/clib -la -lb" ;;
esac
SH
chmod +x log-pkg-config
printf 'import c "fake.h" link "m" pkg "fake >= 1.0";\nexport c "fake.h";\n' >path/fake.cove
sed -i 's/link "c";/link "c" pkg "fake < 2";/' source/main.cove
PKG_CONFIG="$here/log-pkg-config" prints "a is 3" "$COVE" run
logged=$'--cflags\n--\nfake < 2\nfake >= 1.0\n--libs\n--\nfake < 2\nfake >= 1.0'
[ "$(cat pkg-config.log)" = "$logged" ]
rm pkg-config.log
printf 'import c "fake.h" link "m" pkg "fake >= 1.0", "fake >= 1.0";\nexport c "fake.h";\n' >path/fake.cove
sed -i 's/pkg "fake < 2";/pkg "fake < 2", "fake >= 1.0";/' source/main.cove
PKG_CONFIG="$here/log-pkg-config" prints "a is 3" "$COVE" run
[ "$(cat pkg-config.log)" = "$logged" ]
rm pkg-config.log

# deps prints the requirement as written and asks no pkg-config.
printf 'import c "fake.h" link "m" pkg "fake >= 1.0";\nexport c "fake.h";\n' >path/fake.cove
sed -i 's/link "c" pkg .*;/link "c";/' source/main.cove
deps=$(PKG_CONFIG="$here/log-pkg-config" "$COVE" deps)
[[ $deps == *$'\n    import c "fake.h" link "m" pkg "fake >= 1.0"'* ]]
[ ! -e pkg-config.log ]

# The table is named by the package name, and its flags, given by hand, have no version to check.
echo "$table" >>cove.project
PKG_CONFIG=/nonexistent/pkg-config prints "a is 3" "$COVE" run
printf '[project]\nname = "app"\n' >cove.project

# When pkg-config refuses the installed version, its line comes first, then cove's names every requirement with one.
cat >old-pkg-config <<'SH'
#!/bin/sh
echo "Package 'fake' has version '1.0', required version is '>= 2'" >&2
exit 1
SH
chmod +x old-pkg-config
sed -i 's/pkg "fake >= 1.0"/pkg "fake >= 2"/' path/fake.cove
PKG_CONFIG="$here/old-pkg-config" fails "cannot get the flags of package 'fake' from pkg-config for 'fake >= 2'; \
install its development files in a version that meets it, or give its flags in a [pkg.fake] table in cove.project" \
    "$COVE" build
[[ $stderr == *"Package 'fake' has version '1.0', required version is '>= 2'"* ]]
sed -i 's/link "c";/link "c" pkg "fake < 1";/' source/main.cove
PKG_CONFIG="$here/old-pkg-config" fails "cannot get the flags of package 'fake' from pkg-config for 'fake < 1' and \
'fake >= 2'; install its development files in a version that meets them all, or give its flags in a [pkg.fake] \
table in cove.project" "$COVE" build
sed -i 's/link "c" pkg .*;/link "c";/' source/main.cove
sed -i 's/pkg "fake >= 2"/pkg "fake"/' path/fake.cove

command -v pkg-config >/dev/null || exit 0

mkdir pc
cat >pc/fake.pc <<END
Name: fake
Description: a package for the tests
Version: 1.0
Cflags: -I$here/inc
Libs: -L$here/clib -la -lb
END
export PKG_CONFIG_PATH=$here/pc

prints "a is 3" "$COVE" run
grep -q -- " -I$here/inc " build/debug/obj/command
grep -qE -- " -lc -lm -L$here/clib -la -lb -lm\$" build/debug/obj/command

prints "a is 3" "$COVE" run source/main.cove

deps=$("$COVE" deps)
[[ $deps == *$'\n    import c "fake.h" link "m" pkg "fake"'* ]]

# pkg-config checks a requirement against the .pc file's version, and names the installed one when it misses.
sed -i 's/pkg "fake"/pkg "fake >= 1.0"/' path/fake.cove
prints "a is 3" "$COVE" run
sed -i 's/pkg "fake >= 1.0"/pkg "fake >= 2.0"/' path/fake.cove
fails "cannot get the flags of package 'fake' from pkg-config for 'fake >= 2.0'" "$COVE" build
[[ $stderr == *1.0* ]]
sed -i 's/pkg "fake >= 2.0"/pkg "fake"/' path/fake.cove

# A table wins over pkg-config.
echo "$table" >>cove.project
"$COVE" build
grep -qE -- ' -lc -lm -Lclib -la -lb -lm$' build/debug/obj/command

# A missing package fails the build, and the now unused table is not an error.
sed -i 's/pkg "fake"/pkg "nosuch"/' path/fake.cove
fails "cannot get the flags of package 'nosuch'" "$COVE" build

# A name that starts with '-' is a package, not an option of pkg-config.
sed -i 's/pkg "nosuch"/pkg "--version"/' path/fake.cove
fails "cannot get the flags of package '--version'" "$COVE" build

# Several packages in one clause, and a package that two imports name is asked and linked once.
cat >pc/other.pc <<END
Name: other
Description: a second package for the tests
Version: 1.0
Cflags: -DOTHER
Libs:
END
printf '[project]\nname = "app"\n' >cove.project
printf 'import c "fake.h" link "m" pkg "fake", "other";\nexport c "fake.h";\n' >path/fake.cove
sed -i 's/link "c";/link "c" pkg "fake";/' source/main.cove
prints "a is 3" "$COVE" run
grep -q -- " -I$here/inc -DOTHER -O0\$" build/debug/obj/command
grep -qE -- " -lc -L$here/clib -la -lb -lm -lm\$" build/debug/obj/command
