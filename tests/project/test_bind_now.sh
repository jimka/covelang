# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# bind_now FILE: 1 if the executable FILE binds every function at start-up, else 0.
bind_now() {
    readelf -d "$1" | grep -c 'FLAGS_1).*NOW' || true
}

# A project's debug build binds at start-up, with -Wl,-z,now after Cove's other link flags and before -lm.
prints "hello from greet" "$COVE" run
[ "$(bind_now build/debug/app)" -eq 1 ]
grep -q -- ' -Wl,-z,now -lm$' build/debug/obj/command

# So does its release build.
"$COVE" build --release
[ "$(bind_now build/release/app)" -eq 1 ]

# A single file binds at start-up too, and its --cflags come after the flag, so -Wl,-z,lazy restores lazy binding;
# clang warns at each compile that -Wl,-z,lazy is unused there.
"$COVE" build source/main.cove -o one
[ "$(bind_now one)" -eq 1 ]
"$COVE" build source/main.cove -o lazy --cflag -Wl,-z,lazy 2>/dev/null
[ "$(bind_now lazy)" -eq 0 ]

# So does a project's.
"$COVE" build --cflag -Wl,-z,lazy 2>/dev/null
[ "$(bind_now build/debug/app)" -eq 0 ]

# [build]'s ldflags come after the flag as well, so -Wl,-z,lazy there restores lazy binding.
printf '[build]\nldflags = ["-Wl,-z,lazy"]\n' >>cove.project
prints "hello from greet" "$COVE" run
[ "$(bind_now build/debug/app)" -eq 0 ]
