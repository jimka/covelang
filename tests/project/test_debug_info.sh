# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

debug='-g -gdwarf-4 -gno-column-info'
cache=build/debug/c/cove-c-headers.cache

# g_lines PROFILE: how many of the profile's two stored commands hold a -g flag.
g_lines() {
    grep -c -- ' -g' "build/$1/obj/command" || true
}

# sections FILE: how many debug sections the executable FILE has; compressed FILE: how many are compressed.
sections() {
    readelf -S -W "$1" | grep -c ' \.debug_' || true
}
compressed() {
    readelf -S -W "$1" | grep -cE ' \.debug_[a-z_]+ .* C ' || true
}

# dwarf FILE: the DWARF version of FILE's first compilation unit.
dwarf() {
    readelf --debug-dump=info "$1" | sed -n 's/^ *Version: *//p' | head -n 1
}

# Both profiles include debug information by default: DWARF 4 without columns, in both commands, before the user's
# flags, with the sections compressed at link.
prints "hello from greet" "$COVE" run
grep -q -- " -I source $debug -O0\$" build/debug/obj/command
grep -q -- " $debug -Wl,--compress-debug-sections=zlib -lm\$" build/debug/obj/command
[ "$(compressed build/debug/app)" -gt 0 ]
[ "$(dwarf build/debug/app)" = 4 ]
[[ $(addr2line -e build/debug/app "$(nm build/debug/app | sed -n 's/ T main$//p')") == *source/main.cove:4 ]]
"$COVE" build --release
grep -q -- " -I source $debug -flto=auto -DNDEBUG -O2\$" build/release/obj/command
grep -q -- " -flto=auto $debug -Wl,--compress-debug-sections=zlib -lm\$" build/release/obj/command
[ "$(dwarf build/release/app)" = 4 ]

# --no-debug-info leaves the flags out of both commands, compiles each object again and keeps the header cache.
before=$(find "$cache" -printf '%T@\n')
test "$(rebuilt "$COVE" build --no-debug-info)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
[ "$(g_lines debug)" -eq 0 ]
[ "$(sections build/debug/app)" -eq 0 ]
test "$(find "$cache" -printf '%T@\n')" = "$before"

# A flag of the user's comes after and wins.
"$COVE" build --cflag -gdwarf-5
[ "$(dwarf build/debug/app)" = 5 ]

# debug_info = false does the same in a profile, also under link-time optimization, whose link would otherwise write
# debug information for objects compiled without it.
printf '[profile.release]\ndebug_info = false\n' >>cove.project
"$COVE" build --release
[ "$(g_lines release)" -eq 0 ]
[ "$(sections build/release/app)" -eq 0 ]

# A single file has no profile: debug information unless --no-debug-info.
"$COVE" build source/main.cove -o one
[ "$(compressed one)" -gt 0 ]
"$COVE" build source/main.cove -o one --no-debug-info
[ "$(sections one)" -eq 0 ]
