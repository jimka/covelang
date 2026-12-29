# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

cc -c clib/a.c -o clib/a.o
cc -c clib/b.c -o clib/b.o
ar rcs clib/liba.a clib/a.o
ar rcs clib/libb.a clib/b.o
export COVE_PATH=path

cat >>cove.project <<'END'
[build]
ldflags = ["-Lclib"]
libs = ["c"]
END
cat >source/main.cove <<'END'
import std::io;
import ab;
import c "ab.h" link "a";

int main() {
    io::printf("a is %d\n", a());

    return 0;
}
END

prints "a is 3" "$COVE" run
grep -qE -- ' -Lclib -la -lb -lc -lm$' build/debug/obj/command

prints "a is 3" "$COVE" run --cflag -Lclib source/main.cove

deps=$("$COVE" deps)
[[ $deps == *$'\n    import c "ab.h" link "a", "b"'* ]]

# In a project too, a --cflag reaches the link, after cove.project's own link flags.
sed -i 's/^ldflags = .*/ldflags = ["-Lother"]/' cove.project
prints "a is 3" "$COVE" run --cflag -Lclib
grep -qE -- ' -Lother -Lclib -la -lb -lc -lm$' build/debug/obj/command

# A name that a header declares and nothing defines: the linker's error, then a note at the import that names no library.
mkdir unlinked
cat >unlinked/main.cove <<'END'
import std::io;
import c "ab.h";
import c "other.h";

int main() {
    io::printf("%d %d\n", a(), a() + b());

    return 0;
}
END
echo 'int c_only(void);' >unlinked/other.h
echo 'int a(void); int b(void);' >unlinked/ab.h
fails "unlinked/main.cove:2:1: note: 'ab.h' declares 'a', which nothing the program links defines; name its library on the import line, with 'link \"x\"' for '-lx' or 'pkg \"x\"' for a pkg-config package (spec 2.4)" \
    "$COVE" build unlinked/main.cove
[[ $stderr == *'undefined reference to `a'"'"* ]]
[ "$(grep -c 'nothing the program links' <<<"$stderr")" -eq 1 ]

# The import names the library, so what is missing is not that; and a name of Cove's own is no header's.
sed -i 's/"ab.h"/& link "a"/' unlinked/main.cove
fails 'undefined reference to `b'"'" "$COVE" build --cflag -Lclib unlinked/main.cove
[[ $stderr != *'nothing the program links'* ]]
sed -i 's/link "a"/link "a", "b"/' unlinked/main.cove
prints "3 5" "$COVE" run --cflag -Lclib unlinked/main.cove
