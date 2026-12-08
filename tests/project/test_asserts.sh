# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# at(0) of an empty List with room is past its length: only std's assert stops it.
cat >source/main.cove <<'COVE'
import net::greet;
import std::list { List };
import c "stdio.h" pkg "fake";

int main() {
    List<int> v = {};

    if (v.reserve(8).failed()) {
        return 1;
    }

    (void)v.at(0);
    greet::hello();
    v.free();

    return 0;
}
COVE
cat >>cove.project <<'TOML'
[pkg.fake]
cflags = ["-DFAKE"]
[build]
cflags = ["-Wall"]
TOML

# Release has no asserts; debug keeps them.
prints "hello from greet" "$COVE" run --release
fails "/std/list.cove:103: at: assertion failed: i < self._len" "$COVE" run

# -DNDEBUG follows -flto=auto, precedes every package and user cflag, and is not given to the link.
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O2$' build/release/obj/command
[ "$(grep -c -- -DNDEBUG build/release/obj/command)" -eq 1 ]

# So a later flag of the user's wins in both profiles.
fails "/std/list.cove:103: at: assertion failed: i < self._len" "$COVE" run --release --cflag -UNDEBUG
prints "hello from greet" "$COVE" run --cflag -DNDEBUG

# Release cflags of one's own do not bring the asserts back.
printf '[profile.release]\ncflags = ["-O1"]\n' >>cove.project
prints "hello from greet" "$COVE" run --release
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O1$' build/release/obj/command

# asserts = true brings them back, and the changed command replaces the program just built without them.
echo 'asserts = true' >>cove.project
fails "/std/list.cove:103: at: assertion failed: i < self._len" "$COVE" run --release

# The debug profile may drop them, which compiles each of its objects again.
"$COVE" build
printf '[profile.debug]\nasserts = false\n' >>cove.project
test "$(rebuilt "$COVE" build)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
prints "hello from greet" "$COVE" run

# libclang gets the flag too: it finds a listed name that the header declares only under NDEBUG.
printf '#ifdef NDEBUG\nextern int __release_only;\n#endif\n' >source/build.h
printf 'import c "build.h" { __release_only };\n\nint main() {\n    return 0;\n}\n' >source/main.cove
printf '[project]\nname = "app"\n' >cove.project
"$COVE" build --release
fails "__release_only" "$COVE" build

# An assert of one's own over two lines, in a method, and through std::libc, names the Cove function and its condition
# as written; under NDEBUG its condition is not evaluated, as in C.
cat >source/main.cove <<'COVE'
import std::io;
import std::libc;
import c "assert.h";

struct Box {
    int x;
}

int calls = 0;

int counted() {
    calls++;

    return 1;
}

impl Box {
    void check() const {
        assert(counted() == 1);
        libc::assert(self.x == 1);
        assert(self.x ==
               2);
    }
}

int main() {
    Box box = { 1 };
    box.check();
    io::printf("%d\n", calls);

    return 0;
}
COVE
fails "source/main.cove:21: check: assertion failed: self.x == 2" "$COVE" run
grep -q '^_Noreturn void cove_assert__(' build/debug/c/cove_types.h
test -f build/debug/c/cove-assert.c
prints 0 "$COVE" run --cflag -DNDEBUG
test "$(cat build/debug/c/cove_types.h build/debug/c/main.c | grep -c cove_assert__)" = 0
test ! -e build/debug/c/cove-assert.c
sed -i 's/libc::assert(self.x == 1)/libc::assert(self.x == 3)/' source/main.cove
fails "source/main.cove:20: check: assertion failed: self.x == 3" "$COVE" run

# A Cove function named assert is an ordinary call.
printf 'import std::io;\n\nvoid assert(bool ok) {\n    io::printf(ok ? "held\\n" : "failed\\n");\n}\n\nint main() {\n    assert(1 == 2);\n\n    return 0;\n}\n' >source/main.cove
prints failed "$COVE" run

# An assert macro of a header of one's own, even one named assert.h, keeps its meaning; a program that prints no
# assert has no helper.
printf '#include <stdio.h>\n#define assert(e) ((e) ? (void)0 : (void)puts("soft"))\n' >source/assert.h
printf 'import c "assert.h";\n\nint main() {\n    assert(1 == 2);\n\n    return 0;\n}\n' >source/main.cove
prints soft "$COVE" run
test "$(grep -c cove_assert__ build/debug/c/cove_types.h)" = 0
test ! -e build/debug/c/cove-assert.c

# So does one of a system directory that `<assert.h>` does not name, even in a file named assert.h.
rm source/assert.h
mkdir -p sys/vendor
printf '#include <stdio.h>\n#define assert(e) ((e) ? (void)0 : (void)puts("logged"))\n' >sys/vendor/assert.h
printf 'import c "vendor/assert.h";\n\nint main() {\n    assert(1 == 2);\n\n    return 0;\n}\n' >source/main.cove
prints logged "$COVE" run --cflag "-isystem$PWD/sys"
test ! -e build/debug/c/cove-assert.c
