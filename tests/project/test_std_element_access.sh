# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A container's plain accessors give read-only pointers (docs/std/README.md, Rules for every module), so a write
# through one is the C compiler's error at its Cove line, and storing one in a pointer to non-const its warning,
# an error under -Werror. cove test cannot see either: a test that only reads compiles with either return type. The
# same holds for the read-only walks iter() gives, and iter_mut() on a const receiver is Cove's own error.
cat >writes.cove <<'COVE'
import std::list { List, SmallList, Cap8, SegmentedList };
import std::pool { Pool, Handle };
import std::map { Map };
import std::set { Set };
import std::string { String };
import std::mem::arena { Builder, Arena, Ref };
import std::heap { Heap };
import std::deque { Deque };
import std::ordered { OrderedMap, OrderedSet };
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

void heap(const Heap<int> *c) {
    *c.peek() = 1;
    c.as_slice().data[0] = 1;
}

void deque(const Deque<int> *c) {
    *c.at(0) = 1;
    deque::Slice<const int> front, deque::Slice<const int> back = c.as_slices();
    front.data[0] = 1;
    back.data[0] = 1;
}

int *kept(const List<int> *c) { return c.at(0); }

void walks(const Map<int, int> *m, const Set<int> *s, const List<int> *v, const SmallList<int, Cap8> *w,
           const Heap<int> *h, const Deque<int> *d) {
    m.iter().next().value = 1;
    *s.iter().next() = 1;
    *v.iter().next() = 1;
    *w.iter().next() = 1;
    *h.iter().next() = 1;
    *d.iter().next() = 1;
}

void segmented(const SegmentedList<int> *c) {
    *c.at(0) = 1;
    *c.iter().next() = 1;
}

void ordered(const OrderedMap<int, int> *m, const OrderedSet<int> *s) {
    *m.get(1) = 1;
    m.first().value = 1;
    m.last().value = 1;
    m.iter().next().value = 1;
    m.iter_from(1).next().value = 1;
    *s.first() = 1;
    *s.last() = 1;
    *s.iter().next() = 1;
    *s.iter_from(1).next() = 1;
}

void arena(const Arena *a, Ref<int> r) { *a.at(r) = 1; }

int main() { return 0; }
COVE

# The file has more errors than clang's default limit of 20, after which it stops reporting.
fails "error: read-only variable is not assignable" "$COVE" build --cflag -Werror --cflag -ferror-limit=0 writes.cove

for line in 13 14 15 19 20 21 24 26 28 30 33 34 38 40 41 48 49 50 51 52 53 57 58 $(seq 62 70) 73; do
    [[ $stderr == *"writes.cove:$line:"*": error: read-only variable is not assignable"* ]] ||
        { echo "no read-only error at writes.cove:$line" >&2; exit 1; }
done

[[ $stderr == *"writes.cove:44:"*"returning 'const int *' from a function with result type 'int *' discards qualifiers"* ]] ||
    { echo "no discards-qualifiers error at writes.cove:44" >&2; exit 1; }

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
