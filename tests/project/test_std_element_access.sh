# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A container's plain accessors give read-only pointers (docs/std/README.md, Rules for every module), so a write
# through one is the C compiler's error at its Cove line, and storing one in a pointer to non-const its warning,
# an error under -Werror. cove test cannot see either: a test that only reads compiles with either return type. The
# same holds for the read-only walks iter() gives, and iter_mut() on a const receiver is Cove's own error.
cat >writes.cove <<'COVE'
import std::list { List, SmallList, Cap8 };
import std::pool { Pool, Handle };
import std::map { Map };
import std::set { Set };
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

void walks(const Map<int, int> *m, const Set<int> *s, const List<int> *v, const SmallList<int, Cap8> *w) {
    m.iter().next().value = 1;
    *s.iter().next() = 1;
    *v.iter().next() = 1;
    *w.iter().next() = 1;
}

int main() { return 0; }
COVE

fails "error: read-only variable is not assignable" "$COVE" build --cflag -Werror writes.cove

for line in 10 11 12 16 17 18 21 23 25 27 32 33 34 35; do
    [[ $stderr == *"writes.cove:$line:"*": error: read-only variable is not assignable"* ]] ||
        { echo "no read-only error at writes.cove:$line" >&2; exit 1; }
done

[[ $stderr == *"writes.cove:29:"*"returning 'const int *' from a function with result type 'int *' discards qualifiers"* ]] ||
    { echo "no discards-qualifiers error at writes.cove:29" >&2; exit 1; }

cat >walk_mut.cove <<'COVE'
import std::map { Map };

int main() {
    Map<int, int> m = {};
    const Map<int, int> *c = &m;
    auto it = c.iter_mut();
    (void)it;

    return 0;
}
COVE

fails "walk_mut.cove:6:17: error: method 'iter_mut' is not const, so it cannot be called on a const receiver" \
    "$COVE" emit walk_mut.cove
