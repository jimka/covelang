# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std::pool has nothing to compile, so it adds no C file of its own.
cat >copies.cove <<'COVE'
import std::pool { Pool, Handle };

int main() {
    Pool<int> q = {};
    Handle<int> added, pool::Error e = q.add(1);
    (void)added;
    q.free();

    return e.failed();
}
COVE
"$COVE" emit copies.cove -d c
test -e c/copies.c
test ! -e c/std__pool.c

# add is written inline, so its copies carry the hint (spec 8.5), which make test cannot see in the tests' results.
grep -q '^\[\[maybe_unused\]\] static inline struct std__pool__Pool__add__int__unsigned_int__ret std__pool__Pool__add__int__unsigned_int(' c/copies.c

# A handle is typed: one of another item type is Cove's error at the argument (spec 7.1).
printf 'import std::pool { Pool, Handle };\n\nint main() {\n    Pool<int> q = {};\n    Handle<long> other = {};\n    q.remove(other);\n\n    return 0;\n}\n' >typed.cove
fails "typed.cove:6:14: error: cannot convert 'struct Handle<long, unsigned int>' to 'struct Handle<int, unsigned int>'" "$COVE" build typed.cove -o typed

# Of stdint.h, only uint32_t is passed on.
printf 'import std::pool;\n\npool::int32_t other = 0;\n' >passed_on.cove
fails "int32_t" "$COVE" emit passed_on.cove -d c
