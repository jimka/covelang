# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std::vec's push and reserve are written inline, so their copies carry the hint (spec 8.5): without it, gcc -O2 calls
# them out of line and the vector's address escapes into them. grow, the growth path, is never inlined. make test
# cannot see either in the tests' results.
cat >copies.cove <<'COVE'
import std::vec { Vec, SmallVec, Cap4 };

int main() {
    Vec<int> v = {};
    SmallVec<int, Cap4> small = {};
    bool failed = v.reserve(1).failed() || v.push(1).failed() || small.reserve(1).failed() || small.push(1).failed();
    v.free();
    small.free();

    return failed;
}
COVE
"$COVE" emit copies.cove -d c

for function in Vec__push Vec__reserve SmallVec__push SmallVec__reserve; do
    grep -q "^\[\[maybe_unused\]\] static inline struct std__error__Error std__vec__${function}__int" c/copies.c
done

grep -q '^\[\[gnu::noinline\]\] struct std__vec__grow__ret std__vec__grow(' c/std__vec.c

# at(len()) is caught by an assert, which NDEBUG removes. The program imports only std::vec, which passes on size_t.
for container in 'Vec<int>' 'SmallVec<int, Cap8>'; do
    printf 'import std::vec { Vec, SmallVec, Cap8 };\n\nint main() {\n    %s v = {};\n\n    if (v.reserve(8).failed()) {\n        return 1;\n    }\n\n    vec::size_t past = v.len();\n    (void)v.at(past);\n    v.free();\n\n    return 0;\n}\n' "$container" >past.cove
    fails "Assertion" "$COVE" run past.cove
    "$COVE" run past.cove --cflag -DNDEBUG
done

# An element aligned above an allocator's blocks does not compile.
for container in 'Vec<Wide>' 'SmallVec<Wide, Cap4>'; do
    printf 'import std::vec { Vec, SmallVec, Cap4 };\n\nstruct Wide {\n    alignas(32) char c;\n}\n\nint main() {\n    %s v = {};\n\n    return v.reserve(8).failed();\n}\n' "$container" >wide.cove
    fails "static assertion failed" "$COVE" build wide.cove -o wide
done
