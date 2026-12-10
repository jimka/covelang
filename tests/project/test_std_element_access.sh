# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A container's plain accessors give read-only pointers (docs/std/README.md, Rules for every module), so a write
# through one is the C compiler's error at its Cove line, and storing one in a pointer to non-const its warning,
# an error under -Werror. cove test cannot see either: a test that only reads compiles with either return type.
cat >writes.cove <<'COVE'
import std::list { List, SmallList, Cap8 };
import std::pool { Pool, Handle };
import std::map { Map };
import std::string { String };
import std::mem::arena { Builder };
import std::types;

void list(const List<int> *c) {
    *c.at(0) = 1;
    c.data()[0] = 1;
    *c.last() = 1;
}

void small(const SmallList<int, Cap8> *c) {
    *c.at(0) = 1;
    c.data()[0] = 1;
    *c.last() = 1;
}

void pool(const Pool<int> *c, Handle<int> h) { *c.at(h) = 1; }

void map(const Map<int, int> *c) { *c.get(1) = 1; }

void string(const String *c) { c.data()[0] = 'a'; }

void builder(const Builder<int> *c) { c.data()[0] = 1; }

int *kept(const List<int> *c) { return c.at(0); }

int main() { return 0; }
COVE

fails "error: read-only variable is not assignable" "$COVE" build --cflag -Werror writes.cove

for line in 9 10 11 15 16 17 20 22 24 26; do
    [[ $stderr == *"writes.cove:$line:"*": error: read-only variable is not assignable"* ]] ||
        { echo "no read-only error at writes.cove:$line" >&2; exit 1; }
done

[[ $stderr == *"writes.cove:28:"*"returning 'const int *' from a function with result type 'int *' discards qualifiers"* ]] ||
    { echo "no discards-qualifiers error at writes.cove:28" >&2; exit 1; }
