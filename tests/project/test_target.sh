# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The target (spec 2.7): the triple libclang parses C for with the build's flags picks the target files, its first
# part, with Apple's arm64 read as aarch64.
printf 'int width() { return 8; }\n' >source/group.cove
printf 'int width() { return 64; }\n' >source/group.aarch64.cove
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove

[[ $("$COVE" deps --cflag --target=aarch64-linux-gnu) == *"group (source/group.aarch64.cove)"* ]]
[[ $("$COVE" deps --cflag --target=x86_64-linux-gnu --cflag -DX) == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps --cflag --target=arm64-apple-macos14) == *"group (source/group.aarch64.cove)"* ]]

# Flags libclang cannot parse with: an import of a module with a target file cannot be resolved, one without is.
fails "source/main.cove:1:1: error: Cove cannot tell which file is module 'group': 'source/group.aarch64.cove' is a \
target file, and the target is unknown, as libclang cannot parse C with the build's C flags (spec 2.7)" \
    "$COVE" deps --cflag --target=nonsense
rm source/group.aarch64.cove
[[ $("$COVE" deps --cflag --target=nonsense) == *"group (source/group.cove)"* ]]
# With flags libclang cannot parse, every module's C file fails to parse, as Cove passes -D_DEFAULT_SOURCE, so
# the build stops before any name is placed.
fails "cove: error: libclang cannot parse C with the build's C flags" "$COVE" check --cflag --target=nonsense

# A package's compile flags are known only after the pre-pass; when they change the target, the build stops.
printf 'import c "stdio.h" pkg "x";\n\nint width() { return 8; }\n' >source/group.cove
printf '[pkg.x]\ncflags = ["--target=riscv64-linux-gnu"]\n' >>cove.project
fails "the compile flags of the program's packages change the C compiler's target from '" "$COVE" check
[[ $stderr == *"' to 'riscv64-unknown-linux-gnu', but target files were picked for '"*"'; give the target in cflags \
(spec 2.7)"* ]]
