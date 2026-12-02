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

# A macro a -D flag defines is a C name of every module, typed as a header's `#define` is, also in a module with no C
# of its own; a later -U flag removes it (spec 2.4).
printf '[project]\nname = "app"\n' >cove.project
rm -rf source/*
printf 'int f([[exact]] int x) { return x; }\n\nint main() { return f(BUF); }\n' >source/main.cove
"$COVE" check --cflag -DBUF=64
"$COVE" check --cflag -D --cflag BUF=64
"$COVE" check --cflag -DBUF=64u
fails "argument 1 of 'f' has type 'double', and its [[exact]] parameter of type 'int' takes no conversion" \
    "$COVE" check --cflag -DBUF=2.5
fails "'BUF' is not declared" "$COVE" check --cflag -DBUF=64 --cflag -UBUF
printf 'int f([[exact]] int x) { return x; }\n\nint main() { return f(SQ(3)); }\n' >source/main.cove
"$COVE" check --cflag '-DSQ(x)=((x)*(x))'
printf 'int main() {\n    int BUF = 0;\n\n    return BUF;\n}\n' >source/main.cove
fails "a '-D' flag defines it as a macro, which replaces it in the generated C" "$COVE" check --cflag -DBUF=64
