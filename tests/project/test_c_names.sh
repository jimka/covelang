# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

warning="'printf' is a C name, not a Cove declaration (warn_c_names)"
printf 'import std::libc;\nint main() { printf("hi\\n"); return 0; }\n' >source/main.cove

# The project's key turns the warnings on for cove check, which the VS Code extension runs.
printf '[build]\nwarn_c_names = true\n' >>cove.project
stderr=$("$COVE" check 2>&1)
[[ $stderr == *"source/main.cove:2:14: warning: $warning"* ]]

# Without the key nothing warns, and --warn-c-names turns the warnings on for one command.
printf '[project]\nname = "app"\n' >cove.project
stderr=$("$COVE" check 2>&1)
[[ $stderr != *"is a C name"* ]]
stderr=$("$COVE" check --warn-c-names 2>&1)
[[ $stderr == *"$warning"* ]]

# -Werror makes them errors.
printf '[build]\nwarn_c_names = true\n' >>cove.project
fails "$warning [-Werror]" "$COVE" check -Werror

# A module from COVE_PATH is not checked, only the source root's modules.
printf 'import std::libc;\nvoid shout() { printf("HI\\n"); }\n' >path/cwrap.cove
printf 'import cwrap;\nint main() { cwrap::shout(); return 0; }\n' >source/main.cove
stderr=$(COVE_PATH=path "$COVE" check 2>&1)
[[ $stderr != *"is a C name"* ]]

# A test file is not checked, while the module it tests is.
printf 'import std::libc;\nvoid hello() { printf("hello\\n"); }\n' >source/util.cove
printf 'import std::libc;\nimport std::test;\nimport util;\n[[test]] void prints() { printf("x\\n"); }\n' \
    >source/util_test.cove
stderr=$("$COVE" check --tests 2>&1)
[[ $stderr == *"source/util.cove:2:16: warning: $warning"* ]]
[[ $(grep -c 'util_test\.cove:.*is a C name' <<<"$stderr" || true) == 0 ]]

# The key takes only true or false.
printf '[project]\nname = "app"\n[build]\nwarn_c_names = "yes"\n' >cove.project
fails "'warn_c_names' must be true or false" "$COVE" check
