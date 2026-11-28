# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# lto_lines PROFILE: how many of the profile's two stored commands, compile and link, hold -flto=auto.
lto_lines() {
    grep -c -- ' -flto=auto' "build/$1/obj/command" || true
}

# Release compiles and links with LTO by default; debug does not.
prints "hello from greet" "$COVE" run --release
[ "$(lto_lines release)" -eq 2 ]

# The flag follows the -I options and precedes the profile's cflags in the compile command and -lm in the link.
grep -q -- ' -I source -g -gdwarf-4 -gno-column-info -flto=auto -DNDEBUG -O2$' build/release/obj/command
grep -q -- ' -flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib -lm$' build/release/obj/command
prints "hello from greet" "$COVE" run
[ "$(lto_lines debug)" -eq 0 ]

# Custom release cflags replace -O2 but keep LTO, which still precedes the user's flags of both commands.
cat >>cove.project <<'END'
[build]
ldflags = ["-L."]
[profile.release]
cflags = ["-O1"]
ldflags = ["-Lsource"]
END
"$COVE" build --release
[ "$(lto_lines release)" -eq 2 ]
grep -q -- ' -flto=auto -DNDEBUG -O1$' build/release/obj/command
grep -q -- ' -flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib -L\. -Lsource -lm$' build/release/obj/command

# lto = false removes it, and the changed commands compile both objects again.
echo 'lto = false' >>cove.project
before=$(stamps build/release/obj)
prints "hello from greet" "$COVE" run --release
[ "$(lto_lines release)" -eq 0 ]
[ "$(comm -13 <(echo "$before") <(stamps build/release/obj) | grep -c '\.o ')" -eq 2 ]

# The debug profile may turn it on.
printf '[profile.debug]\nlto = true\n' >>cove.project
prints "hello from greet" "$COVE" run
[ "$(lto_lines debug)" -eq 2 ]
