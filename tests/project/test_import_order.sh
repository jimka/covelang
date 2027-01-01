# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The order of a file's module imports means nothing (spec 2.4): a header that two library directories hold is the one
# of the directory that COVE_PATH names first, whichever directory's module is imported first. What the order of the C
# headers decides is tested in tests/run/import_order.

mkdir one two
printf '#define SIZE 1\n' >one/size.h
printf '#define SIZE 2\n' >two/size.h
printf 'int from_one(void) {\n    return 0;\n}\n' >one/in_one.cove
printf 'int from_two(void) {\n    return 0;\n}\n' >two/in_two.cove
export COVE_PATH=$PWD/one:$PWD/two

for order in 'in_one in_two' 'in_two in_one'; do
    printf 'import %s;\n' $order >main.cove
    printf 'import std::io;\nimport c "size.h";\n\nint main(void) {\n    io::printf("%%d\\n", SIZE + in_one::from_one() + in_two::from_two());\n}\n' >>main.cove
    prints 1 "$COVE" run main.cove
    COVE_PATH=$PWD/two:$PWD/one prints 2 "$COVE" run main.cove
done
