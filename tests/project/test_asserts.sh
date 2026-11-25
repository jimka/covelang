# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# at(0) of an empty Vec with room is past its length: only std's assert stops it.
cat >source/main.cove <<'COVE'
import net::greet;
import std::vec { Vec };
import c "stdio.h" pkg "fake";

int main() {
    Vec<int> v = {};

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
fails "Assertion" "$COVE" run

# -DNDEBUG follows -flto=auto, precedes every package and user cflag, and is not given to the link.
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O2$' build/release/obj/command
[ "$(grep -c -- -DNDEBUG build/release/obj/command)" -eq 1 ]

# So a later flag of the user's wins in both profiles.
fails "Assertion" "$COVE" run --release --cflag -UNDEBUG
prints "hello from greet" "$COVE" run --cflag -DNDEBUG

# Release cflags of one's own do not bring the asserts back.
printf '[profile.release]\ncflags = ["-O1"]\n' >>cove.project
prints "hello from greet" "$COVE" run --release
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O1$' build/release/obj/command

# asserts = true brings them back, and the changed command replaces the program just built without them.
echo 'asserts = true' >>cove.project
fails "Assertion" "$COVE" run --release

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
