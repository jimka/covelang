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
