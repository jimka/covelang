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
fails "'nosuchcc' could not be started" "$COVE" build
"$COVE" build --cc cc

cat >cove.project <<'END'
[project]
name = "app"
[build]
libs = ["nosuchlib"]
END
fails "nosuchlib" "$COVE" build
