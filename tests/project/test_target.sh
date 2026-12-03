# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The target (spec 2.7): the triple the C compiler prints for -dumpmachine with the build's flags picks the target files,
# asked once per compiler and flags and kept in the cache home. fake-cc prints $TRIPLE, or the triple of its last
# --target= flag, for -dumpmachine, counting those runs, and otherwise runs cc without its --target= flags.
export XDG_CACHE_HOME=$PWD/cache
cat >fake-cc <<'SH'
#!/bin/sh
triple=$TRIPLE
for arg; do
    case $arg in --target=*) triple=${arg#--target=} ;; esac
done
for arg; do
    shift
    case $arg in
    -dumpmachine) echo asked >>"$(dirname "$0")/asked"; echo "$triple"; exit 0 ;;
    --target=*) ;;
    *) set -- "$@" "$arg" ;;
    esac
done
exec cc "$@"
SH
chmod +x fake-cc
asked() {
    wc -l <asked 2>/dev/null || echo 0
}
fake=(--cc "$PWD/fake-cc")

printf 'int width() { return 8; }\n' >source/group.cove
printf 'int width() { return 64; }\n' >source/group.aarch64.cove
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove

[[ $(TRIPLE=aarch64-linux-gnu "$COVE" deps "${fake[@]}") == *"group (source/group.aarch64.cove)"* ]]
[[ $(TRIPLE=x86_64-pc-linux-gnu "$COVE" deps "${fake[@]}" --cflag -DX) == *"group (source/group.cove)"* ]]
[[ $(TRIPLE=arm64-apple-macos14 "$COVE" deps "${fake[@]}" --cflag -DM) == *"group (source/group.aarch64.cove)"* ]]

# The answer is kept by the compiler and its flags: asked again with other flags, not with the same ones, and on every
# run without a cache home.
before=$(asked)
[[ $(TRIPLE=ignored "$COVE" deps "${fake[@]}") == *"group (source/group.aarch64.cove)"* ]]
[ "$(asked)" -eq "$before" ]
TRIPLE=aarch64-linux-gnu env -u XDG_CACHE_HOME -u HOME "$COVE" deps "${fake[@]}" >/dev/null
TRIPLE=aarch64-linux-gnu env -u XDG_CACHE_HOME -u HOME "$COVE" deps "${fake[@]}" >/dev/null
[ "$(asked)" -eq $((before + 2)) ]

# A cache home that cannot be written is none: the run asks and goes on, and says nothing of it.
[ -z "$(TRIPLE=aarch64-linux-gnu HOME=/dev/null env -u XDG_CACHE_HOME "$COVE" deps "${fake[@]}" 2>&1 >/dev/null)" ]
[ "$(asked)" -eq $((before + 3)) ]

# A compiler that cannot answer: an import of a module with a target file cannot be resolved, one without is.
fails "source/main.cove:1:1: error: Cove cannot tell which file is module 'group': 'source/group.aarch64.cove' is a \
target file, and the target is unknown, as the C compiler 'cove-no-such-compiler' could not be started: No such file or \
directory (spec 2.7)" \
    "$COVE" deps --cc cove-no-such-compiler
rm source/group.aarch64.cove
[[ $("$COVE" deps --cc cove-no-such-compiler) == *"group (source/group.cove)"* ]]

# A package's compile flags are known only after the pre-pass; when they change the target, the build stops.
printf 'import c "stdio.h" pkg "x";\n\nint width() { return 8; }\n' >source/group.cove
printf '[pkg.x]\ncflags = ["--target=aarch64-linux-gnu"]\n' >>cove.project
rm -r cache
TRIPLE=x86_64-linux-gnu fails "the compile flags of the program's packages change the C compiler's target from \
'x86_64-linux-gnu' to 'aarch64-linux-gnu', but target files were picked for 'x86_64-linux-gnu'; give the target in \
cflags (spec 2.7)" "$COVE" check "${fake[@]}"
