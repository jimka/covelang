# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std with elements of size 0: what divides by the size is Cove's error at the use, and the rest works.
# std's tests and tests/run cannot tell: their -Wpedantic rejects every empty struct.

# program BODY: write main.cove, whose main holds BODY, on line 27.
program() {
    cat >main.cove <<COVE
import std::deque { Deque };
import std::error { Error };
import std::hash;
import std::heap { Heap };
import std::io;
import std::list { Cap8, List, SegmentedList, SmallList };
import std::map { Map };
import std::mem::arena { Arena, Builder, Ref };
import std::ops;
import std::ordered { OrderedMap, OrderedSet };
import std::pool { Handle, Pool };
import std::random { Rng };
import std::set { Set };
import std::slice { Slice };
import std::sort;
import std::types { size_t, uint64_t };

struct Empty {}
impl ops::Eq for Empty { bool equals(const Self *other) const { return true; } }
impl ops::Ord for Empty { int compare(const Self *other) const { return 0; } }
impl hash::Hash for Empty { uint64_t hash(uint64_t seed) const { return 7; } }

int main() {
    Empty x = {};
    Arena arena, Error reserved = Arena::reserve((size_t)1 << 20);
    (void)reserved;
    $1
    arena.release();
    (void)x;

    return 0;
}
COVE
}

# refused COPY MESSAGE BODY: `cove check` reports at BODY that COPY fails the static_assert with MESSAGE.
refused() {
    program "$3"
    fails "main.cove:27:" "$COVE" check main.cove
    fails "error: '$1' cannot be copied: it fails a 'static_assert', \"$2\" (spec 8.4)" "$COVE" check main.cove
}

# works TEXT BODY: BODY prints TEXT, without undefined behavior.
works() {
    program "$2"
    prints "$1" "$COVE" run --cflag -Wno-unused --cflag -fsanitize=undefined --cflag -fno-sanitize-recover=all main.cove
}

element="an element's size must not be 0"
slot="the size of a set's key or a map's entry must not be 0"

refused 'List<struct Empty>::push' "$element" 'List<Empty> l = {}; (void)l.push(x);'
refused 'SmallList<struct Empty, struct Cap8>::push' "$element" 'SmallList<Empty, Cap8> l = {}; (void)l.push(x);'
refused 'SegmentedList<struct Empty>::push' "$element" 'SegmentedList<Empty> l = {}; _, _ = l.push(x);'
refused 'SegmentedList<struct Empty>::capacity' "$element" 'SegmentedList<Empty> l = {}; (void)l.capacity();'
refused 'SegmentedList<struct Empty>::iter' "$element" 'SegmentedList<Empty> l = {}; (void)l.iter();'
refused 'SegmentedList<struct Empty>::iter_mut' "$element" 'SegmentedList<Empty> l = {}; (void)l.iter_mut();'
refused 'SegmentedList<struct Empty>::free' "$element" 'SegmentedList<Empty> l = {}; l.free();'
refused 'Deque<struct Empty>::push_back' "$element" 'Deque<Empty> d = {}; (void)d.push_back(x);'
refused 'Deque<struct Empty>::push_front' "$element" 'Deque<Empty> d = {}; (void)d.push_front(x);'
refused 'Heap<struct Empty>::push' "$element" 'Heap<Empty> h = {}; (void)h.push(x);'
refused 'OrderedSet<struct Empty>::insert' "$slot" 'OrderedSet<Empty> s = {}; _, _ = s.insert(x);'
refused 'OrderedMap<struct Empty, struct Empty>::put' "$slot" 'OrderedMap<Empty, Empty> m = {}; (void)m.put(x, x);'
refused 'Arena::make_n<struct Empty>' "a value's size must not be 0" '(void)arena.make_n<Empty>(3);'
refused 'Builder<struct Empty>::start' "$element" '(void)Builder<Empty>::start(&arena);'

works '0 0' 'List<Empty> l = {}; _, bool found = l.pop(); io::printf("%zu %d\n", l.len(), found); l.free();'
works '1000 1 0' 'OrderedMap<int, Empty> m = {};
    for (int i = 0; i < 1000; i++) { (void)m.put(i, x); }
    io::printf("%zu %d %d\n", m.len(), m.get(999) != nullptr, m.get(1000) != nullptr); m.free();'
works '1 2' 'OrderedMap<Empty, int> m = {}; (void)m.put(x, 1); (void)m.put(x, 2);
    io::printf("%zu %d\n", m.len(), *m.get(x)); m.free();'
works '1 1' 'Empty *p = arena.make<Empty>(); Ref<Empty> r = arena.ref(p);
    io::printf("%d %d\n", p != nullptr, arena.at(r) == p);'
works '100 1 0' 'Map<int, Empty> m = {};
    for (int i = 0; i < 100; i++) { (void)m.put(i, x); }
    io::printf("%zu %d %d\n", m.len(), m.get(99) != nullptr, m.get(100) != nullptr); m.free();'
works '1 1' 'Set<Empty> s = {}; _, _ = s.insert(x); _, _ = s.insert(x);
    io::printf("%zu %d\n", s.len(), s.contains(x)); s.free();'
works '2 1' 'Pool<Empty> p = {}; Handle<Empty> a, _ = p.add(x); Handle<Empty> b, _ = p.add(x); (void)b;
    io::printf("%zu ", p.len()); p.remove(a); io::printf("%zu\n", p.len()); p.free();'
works '5 2' 'Empty xs[5]; Slice<Empty> s = xs; size_t n = 0; auto walk = s.iter();
    while (walk.next() != nullptr) { n++; }
    io::printf("%zu %zu\n", n, s[1:3].len);'
works 'ordered' 'Empty xs[500]; Slice<Empty> s = xs; sort::sort<Empty>(xs, 500); heap::heapify<Empty>(s);
    Rng rng = Rng::make(1); rng.shuffle<Empty>(s); io::printf("ordered\n");'

# A header's struct: read from the header, then from the header cache.
export XDG_CACHE_HOME=$PWD/cache
echo 'struct CEmpty {};' >empty.h
cat >header.cove <<'COVE'
import c "empty.h";
import std::list { List };

int main() {
    List<struct CEmpty> l = {};
    (void)l.push((struct CEmpty){});

    return 0;
}
COVE

for _ in read cached; do
    fails "header.cove:6:13: error: 'List<struct CEmpty>::push' cannot be copied: it fails a 'static_assert', \"$element\" (spec 8.4)" \
        "$COVE" check header.cove
    [ -n "$(ls "$(header_cache)")" ]
done
