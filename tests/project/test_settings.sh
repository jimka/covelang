# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

cat >>cove.project <<'END'
[profile.release]
cflags = ["-O2", "-DGREETING=\"release\""]
END
prints "hello from greet" "$COVE" run
prints "release from greet" "$COVE" run --release
test -x build/release/app
prints "cli from greet" "$COVE" run --cflag '-DGREETING="cli"'

cat >cove.project <<'END'
[project]
name = "app"
[build]
cflags = ["-DGREETING=\"file\""]
END
prints "file from greet" "$COVE" run

cat >cove.project <<'END'
[project]
name = "app"
[build]
cc = "nosuchcc"
END
fails "cove.project:4: 'cc' is no longer a setting: Cove builds with the clang of the LLVM installation its libclang \
comes from (docs/build.md)" "$COVE" build

# $CC is not read: the build compiles with the clang of libclang's LLVM installation whatever it names.
cat >cove.project <<'END'
[project]
name = "app"
END
CC=/nonexistent prints "hello from greet" "$COVE" run
grep -q 'bin/clang' build/debug/obj/command
if grep -q nonexistent build/debug/obj/command; then exit 1; fi

cat >cove.project <<'END'
[project]
name = "app"
[build]
libs = ["nosuchlib"]
END
fails "nosuchlib" "$COVE" build
