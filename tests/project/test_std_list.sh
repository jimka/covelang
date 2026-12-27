# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std::list's push and reserve are written inline, so their copies carry the hint (spec 8.5): without it, gcc -O2 calls
# them out of line and the list's address escapes into them. _grow, the growth path, is never inlined. make test
# cannot see either in the tests' results.
cat >copies.cove <<'COVE'
import std::list { List, SmallList, Cap4 };

int main() {
    List<int> v = {};
    SmallList<int, Cap4> small = {};
    bool failed = v.reserve(1).failed() || v.push(1).failed() || small.reserve(1).failed() || small.push(1).failed();
    v.free();
    small.free();

    return failed;
}
COVE
"$COVE" emit copies.cove -d c

for function in List__push List__reserve SmallList__push SmallList__reserve; do
    grep -q "^\[\[maybe_unused\]\] static inline struct std__error__Error std__list__${function}__int" c/copies.c
done

grep -q '^\[\[gnu::noinline\]\] struct std__list___grow__ret std__list___grow(' c/std__list.c

# A program that reads one past the end of a $1. It imports only std::list, which passes on size_t.
past_the_end() {
    printf 'import std::list { List, SmallList, Cap8 };\n\nint main() {\n    %s v = {};\n\n    if (v.reserve(8).failed()) {\n        return 1;\n    }\n\n    list::size_t past = v.len();\n    (void)v.at(past);\n    v.free();\n\n    return 0;\n}\n' "$1" >past.cove
}

# A SmallList's at(len()) is caught by an assert, which NDEBUG removes.
past_the_end 'SmallList<int, Cap8>'
fails "$(at_fails 'impl<T, C> SmallList<')" "$COVE" run past.cove
"$COVE" run --cflag -DNDEBUG past.cove

# A List's is checked in every build, and names the line of the call.
past_the_end 'List<int>'
fails "past.cove:11: index 0 is past the end of a List of length 0" "$COVE" run past.cove
fails "past.cove:11: index 0 is past the end of a List of length 0" "$COVE" run --cflag -DNDEBUG past.cove
