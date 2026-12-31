// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The C++ contenders of the comparisons with std (docs/performance.md): one loop per work, declared in foreign.h, each
// running n iterations and writing its last answer into the Inputs it is given.
#include "../source/foreign.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory_resource>
#include <mutex>
#include <queue>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>

#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"

// {fmt} header-only, so that it is compiled with the run's flags like the other header contenders.
#define FMT_HEADER_ONLY
#include <fmt/format.h>

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** The keys as views, all 2 * key_count of them, and a map of the first key_count, key i mapped to i. */
template <class Map> struct KeyMap {
    std::vector<std::string_view> keys;
    Map map;
};

using CxxMap = KeyMap<std::unordered_map<std::string_view, uint32_t>>;
using AbslMap = KeyMap<absl::flat_hash_map<std::string_view, uint32_t>>;
using CxxOrderedStr = KeyMap<std::map<std::string_view, uint32_t>>;
using AbslOrderedStr = KeyMap<absl::btree_map<std::string_view, uint32_t>>;
using CxxOrdered = std::map<uint64_t, uint64_t>;
using AbslOrdered = absl::btree_map<uint64_t, uint64_t>;

/** A KeyMap of in's keys. */
template <class M> void *build(const Inputs *in) {
    auto *m = new M;

    for (size_t i = 0; i < 2 * in->key_count; i++) {
        m->keys.emplace_back(in->keys[i], in->key_lengths[i]);
    }

    for (size_t i = 0; i < in->key_count; i++) {
        m->map.emplace(m->keys[i], static_cast<uint32_t>(i));
    }

    return m;
}

/** The get of key key_base + i % key_count for each i below n in in's map, a KeyMap; the last value, or UINT64_MAX. */
template <class M> void get(Inputs *in, size_t n) {
    auto *m = static_cast<const M *>(in->map);
    const uint32_t *found = nullptr;

    for (size_t i = 0; i < n; i++) {
        auto it = m->map.find(m->keys[in->key_base + i % in->key_count]);
        found = it == m->map.end() ? nullptr : &it->second;
        keep(found);
    }

    in->result = found == nullptr ? UINT64_MAX : *found;
}

/** n times, the sum of the values of in's map, a KeyMap, through a range-for; the last sum. */
template <class M> void walk(Inputs *in, size_t n) {
    auto *m = static_cast<const M *>(in->map);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        keep(m);
        sum = 0;

        for (const auto &kv : m->map) {
            sum += kv.second;
        }

        keep(&sum);
    }

    in->result = sum;
}

/** n times, a new Map of numbers[k] to k for every k below key_count, with no reserve, then its length. */
template <class Map> void put(Inputs *in, size_t n) {
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->numbers);
        Map m;

        for (size_t k = 0; k < in->key_count; k++) {
            m.emplace(in->numbers[k], k);
        }

        len = m.size();
        keep(&len);
    }

    in->result = len;
}

/** An ordered map of in's wide keys, wide[k] mapped to k for every k below wide_count. */
template <class M> void *ordered_build(const Inputs *in) {
    auto *m = new M;

    for (size_t k = 0; k < in->wide_count; k++) {
        m->emplace(in->wide[k], k);
    }

    return m;
}

/**
 * The find of wide key key_base + i % wide_count for each i below n in in's map, an M; the last value, or UINT64_MAX.
 */
template <class M> void ordered_get(Inputs *in, size_t n) {
    auto *m = static_cast<const M *>(in->map);
    const uint64_t *found = nullptr;

    for (size_t i = 0; i < n; i++) {
        auto it = m->find(in->wide[in->key_base + i % in->wide_count]);
        found = it == m->end() ? nullptr : &it->second;
        keep(found);
    }

    in->result = found == nullptr ? UINT64_MAX : *found;
}

/** n times, the sum of the values of in's map, an M, in key order through a range-for; the last sum. */
template <class M> void ordered_walk(Inputs *in, size_t n) {
    auto *m = static_cast<const M *>(in->map);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        keep(m);
        sum = 0;

        for (const auto &kv : *m) {
            sum += kv.second;
        }

        keep(&sum);
    }

    in->result = sum;
}

/**
 * For each i below n, lower_bound of wide key wide_count + i % wide_count, a key in no map, in in's map, an M, and the
 * values of up to ORDERED_RANGE entries from there; the sum of them all.
 */
template <class M> void ordered_range(Inputs *in, size_t n) {
    auto *m = static_cast<const M *>(in->map);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        auto it = m->lower_bound(in->wide[in->wide_count + i % in->wide_count]);

        for (size_t k = 0; k < ORDERED_RANGE && it != m->end(); k++, ++it) {
            sum += it->second;
        }

        keep(&sum);
    }

    in->result = sum;
}

/** n times, a new M of wide[k] to k for every k below wide_count, then its length. */
template <class M> void ordered_put(Inputs *in, size_t n) {
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->wide);
        M m;

        for (size_t k = 0; k < in->wide_count; k++) {
            m.emplace(in->wide[k], k);
        }

        len = m.size();
        keep(&len);
    }

    in->result = len;
}

/**
 * std::to_chars with no format, for a double the shortest text that reads back, of values[i % number_count] for each
 * i below n; the last text stays in in->out.
 */
template <class T> void format(Inputs *in, size_t n, const T *values) {
    char *end = in->out;

    for (size_t i = 0; i < n; i++) {
        end = std::to_chars(in->out, in->out + sizeof(in->out), values[i % in->number_count]).ptr;
        keep(in->out);
        keep(&end);
    }

    in->out_len = static_cast<size_t>(end - in->out);
}

/**
 * std::from_chars, base 10 or chars_format::general, of the text i % number_count at texts, with the lengths at
 * lengths, for each i below n; the last value.
 */
template <class T> T parse(Inputs *in, size_t n, const char *texts, const size_t *lengths) {
    T value = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = i % in->number_count;
        const char *text = texts + k * in->text_stride;
        std::from_chars_result r = std::from_chars(text, text + lengths[k], value);
        keep(&value);
        keep(&r);
    }

    return value;
}

/** The lines of a generated file in the builder works, as builder_test.cove's FILE_LINES. */
constexpr size_t FILE_LINES = 1000;

/** The 64-bit FNV-1a hash of the len bytes at data, a builder loop's answer, as builder_test.cove's. */
uint64_t fnv1a(const char *data, size_t len) {
    uint64_t h = 0xcbf29ce484222325;

    for (size_t i = 0; i < len; i++) {
        h ^= static_cast<unsigned char>(data[i]);
        h *= 0x100000001b3;
    }

    return h;
}

/** Item k's identifier; Abseil 20220623's own string_view is another type, which its calls construct. */
std::string_view key_of(const Inputs *in, size_t k) { return {in->keys[k], in->key_lengths[k]}; }

/** The diagnostic line of item k, `path:line:column: error: unknown name 'key'\n`, by one StrAppend to s. */
void append_line_absl(std::string &s, const Inputs *in, size_t k) {
    absl::StrAppend(&s, absl::string_view(in->path, in->path_len), ":", in->lines[k], ":", in->columns[k],
                    ": error: unknown name '", absl::string_view(in->keys[k], in->key_lengths[k]), "'\n");
}

/** The same line by eight appends to s, the numbers by std::to_string. */
void append_line_std(std::string &s, const Inputs *in, size_t k) {
    s += std::string_view(in->path, in->path_len);
    s += ':';
    s += std::to_string(in->lines[k]);
    s += ':';
    s += std::to_string(in->columns[k]);
    s += ": error: unknown name '";
    s += key_of(in, k);
    s += "'\n";
}

/** The same line by format_to into buffer. */
void format_line(fmt::memory_buffer &buffer, const Inputs *in, size_t k) {
    fmt::format_to(std::back_inserter(buffer), "{}:{}:{}: error: unknown name '{}'\n",
                   std::string_view(in->path, in->path_len), in->lines[k], in->columns[k], key_of(in, k));
}

/** Line j of a generated file, of item k, `    struct m__key cove_vj__ = m__make(line, column);\n`, by StrAppend. */
void append_c_line_absl(std::string &s, const Inputs *in, size_t j, size_t k) {
    absl::StrAppend(&s, "    struct m__", absl::string_view(in->keys[k], in->key_lengths[k]), " cove_v",
                    static_cast<int>(j), "__ = m__make(", in->lines[k], ", ", in->columns[k], ");\n");
}

/** The same line by appends to s, the numbers by std::to_string. */
void append_c_line_std(std::string &s, const Inputs *in, size_t j, size_t k) {
    s += "    struct m__";
    s += key_of(in, k);
    s += " cove_v";
    s += std::to_string(static_cast<int>(j));
    s += "__ = m__make(";
    s += std::to_string(in->lines[k]);
    s += ", ";
    s += std::to_string(in->columns[k]);
    s += ");\n";
}

/** The line of item i % number_count for each i below n, by append into one string cleared per line; its hash. */
template <auto append> void line_loop(Inputs *in, size_t n) {
    std::string s;

    for (size_t i = 0; i < n; i++) {
        s.clear();
        append(s, in, i % in->number_count);
        keep(s.data());
    }

    in->result = fnv1a(s.data(), s.size());
}

/** n files of FILE_LINES lines, file i's line j of item (i + j) % number_count, each by append into a fresh string. */
template <auto append> void file_loop(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        std::string s;

        for (size_t j = 0; j < FILE_LINES; j++) {
            append(s, in, j, (i + j) % in->number_count);
        }

        keep(s.data());

        if (i == n - 1) {
            in->result = fnv1a(s.data(), s.size());
        }
    }
}

/** The arena works' buffer: 1 MiB, std's arena's GUARD_SIZE, as large as std's and the C contender's. */
constexpr size_t ARENA_SIZE = size_t{1} << 20;

/** The nodes of a chain, freed by one release, as arena_test.cove's CHAIN. */
constexpr size_t CHAIN = 1024;

/** arena_test.cove's 16-byte list node. */
struct Node {
    Node *next;
    uint64_t value;
};

/** The memory of every monotonic_buffer_resource, so that no loop pays for allocating it. */
alignas(16) unsigned char arena_buffer[ARENA_SIZE];

/** A resource over arena_buffer that never asks for more, as std's arena has one reservation. */
std::pmr::monotonic_buffer_resource arena_resource() {
    return std::pmr::monotonic_buffer_resource(arena_buffer, sizeof(arena_buffer), std::pmr::null_memory_resource());
}

/** list_test.cove's checksum of v from start: the running value times 31 plus each int as uint32_t, in order. */
uint64_t checksum(uint64_t start, const std::vector<int> &v) {
    uint64_t h = start;

    for (int x : v) {
        h = h * 31 + static_cast<uint32_t>(x);
    }

    return h;
}

/** heap_test.cove's Pair: a key and the value it carries, ordered by key alone. */
struct Pair {
    uint64_t key;
    uint64_t value;
};

/** Whether a's key is greater than b's, so that a priority_queue ordered by it has the least key on top. */
struct KeyGreater {
    template <class T> bool operator()(const T &a, const T &b) const { return a.key > b.key; }
};

/** A priority_queue of T ordered by Greater over a std::vector reserved for n elements, so the least is on top. */
template <class T, class Greater> std::priority_queue<T, std::vector<T>, Greater> reserved_queue(size_t n) {
    std::vector<T> storage;
    storage.reserve(n);

    return std::priority_queue<T, std::vector<T>, Greater>(Greater(), std::move(storage));
}

/** The keys raised in the hold works, heap_test.cove's KEY_MASK: a key and each raise in 0..65535. */
constexpr uint32_t KEY_MASK = 0xFFFF;

/** The pops and pushes per pair held, heap_test.cove's HOLD_POPS. */
constexpr size_t HOLD_POPS = 10;

/** The io works' buffer: 64 KiB, io_test.cove's WRITE_BUFFER, as large on every side. */
constexpr size_t WRITE_BUFFER = 65536;

/** Opens out on in->sink, binary, over the WRITE_BUFFER bytes at buffer, set before it opens, as libstdc++ needs. */
void open_sink(std::ofstream &out, char *buffer, const Inputs *in) {
    out.rdbuf()->pubsetbuf(buffer, WRITE_BUFFER);
    out.open(in->sink, std::ios::binary);

    if (!out) {
        std::fprintf(stderr, "compare.cpp: cannot open %s\n", in->sink);
        std::abort();
    }
}

/** Item k's text at `texts` + k * stride, of length lengths[k]. */
std::string_view text_of(const char *texts, const size_t *lengths, size_t stride, size_t k) {
    return {texts + k * stride, lengths[k]};
}

/**
 * n times, a fresh std::deque<int> given in->deque_len pushes at one end by Push, of 0 and up; the last deque's length
 * plus its element at index len / 8, as uint32_t.
 */
template <void (*Push)(std::deque<int> &, int)> void deque_pushes(Inputs *in, size_t n) {
    uint64_t answer = 0;

    for (size_t i = 0; i < n; i++) {
        std::deque<int> q;

        for (size_t k = 0; k < in->deque_len; k++) {
            Push(q, static_cast<int>(k));
        }

        keep(&q);
        answer = static_cast<uint32_t>(static_cast<int>(q.size()) + q[q.size() / 8]);
    }

    in->result = answer;
}

/** Pushes x at the back of q. */
void deque_push_back(std::deque<int> &q, int x) { q.push_back(x); }

/** Pushes x at the front of q. */
void deque_push_front(std::deque<int> &q, int x) { q.push_front(x); }

/** The bit set works' bits, harness.cove's BIT_COUNT; each work checks that in->bit_count is the same. */
constexpr size_t BIT_COUNT = 1 << 20;

/** A set of BIT_COUNT bits, whose words libstdc++ keeps first and in order, as the inputs hold them. */
using Bits = std::bitset<BIT_COUNT>;
static_assert(sizeof(Bits) == BIT_COUNT / 8, "std::bitset holds only its words");

/** The sets: two random halves, a sparse set, and the target of the writes, which starts as bits_a. */
Bits bits_a;
Bits bits_b;
Bits bits_sparse;
Bits bits_target;

/** Fills the sets from in's words on the first call. */
void load_bits(const Inputs *in) {
    static const bool loaded = [in] {
        if (in->bit_count != BIT_COUNT) {
            std::fprintf(stderr, "compare.cpp: %zu bits, not %zu\n", in->bit_count, BIT_COUNT);
            std::abort();
        }

        std::memcpy(&bits_a, in->bit_a, sizeof(Bits));
        std::memcpy(&bits_b, in->bit_b, sizeof(Bits));
        std::memcpy(&bits_sparse, in->bit_sparse, sizeof(Bits));
        std::memcpy(&bits_target, in->bit_a, sizeof(Bits));

        return true;
    }();
    (void)loaded;
}

/** n times, the sum of the elements of s, walked by _Find_first and _Find_next; the answer is the sum. */
void bits_walk(Inputs *in, size_t n, const Bits &s) {
    for (size_t i = 0; i < n; i++) {
        keep(&s);
        uint64_t sum = 0;

        for (size_t e = s._Find_first(); e < s.size(); e = s._Find_next(e)) {
            sum += e;
        }

        in->result = sum;
    }
}

/**
 * n times, a fresh std::deque<T> given in->element_count pushes of element k, then destroyed; the last deque's middle
 * element, read by Answer.
 */
template <class T, T (*Element)(size_t), uint64_t (*Answer)(const T &)> void segmented_pushes(Inputs *in, size_t n) {
    uint64_t answer = 0;

    for (size_t i = 0; i < n; i++) {
        std::deque<T> q;

        for (size_t k = 0; k < in->element_count; k++) {
            q.push_back(Element(k));
        }

        keep(&q);
        answer = Answer(q[in->element_count / 2]);
    }

    in->result = answer;
}

/** Element k of the uint32_t pushes. */
uint32_t segmented_u32(size_t k) { return static_cast<uint32_t>(k); }

/** The answer of a uint32_t element: itself. */
uint64_t segmented_u32_answer(const uint32_t &x) { return x; }

/** Element k of the Object pushes: k in every field. */
Object segmented_object(size_t k) { return Object{k, k, k, k}; }

/** The answer of an Object: its d. */
uint64_t segmented_object_answer(const Object &x) { return x.d; }

} // namespace

/** std::sort of a copy of in->ints, n times; the last copy stays sorted in in->sorted. */
extern "C" void cxx_sort(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        std::memcpy(in->sorted, in->ints, in->int_count * sizeof(int));
        std::sort(in->sorted, in->sorted + in->int_count);
        keep(in->sorted);
    }
}

/** std::sort of a copy of in->ints, descending by a lambda, n times; the last copy stays sorted in in->sorted. */
extern "C" void cxx_sort_by(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        std::memcpy(in->sorted, in->ints, in->int_count * sizeof(int));
        std::sort(in->sorted, in->sorted + in->int_count, [](int a, int b) { return a > b; });
        keep(in->sorted);
    }
}

/** std::stable_sort of a copy of in->ints, n times; the last copy stays sorted in in->sorted. */
extern "C" void cxx_stable_sort(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        std::memcpy(in->sorted, in->ints, in->int_count * sizeof(int));
        std::stable_sort(in->sorted, in->sorted + in->int_count);
        keep(in->sorted);
    }
}

/**
 * std::vector's insert at the middle of in->list_len of in->ints, then erase there, n times; the checksum of the
 * vector, started from the erased sum.
 */
extern "C" void cxx_list_insert_remove(Inputs *in, size_t n) {
    std::vector<int> v(in->ints, in->ints + in->list_len);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = v.size() / 2;
        v.insert(v.begin() + static_cast<ptrdiff_t>(k), static_cast<int>(i));
        keep(v.data());
        sum += static_cast<uint32_t>(v[k]);
        v.erase(v.begin() + static_cast<ptrdiff_t>(k));
        keep(v.data());
    }

    in->result = checksum(sum, v);
}

/**
 * One std::vector kept across iterations: each iteration clears it and appends the first in->list_len of in->ints by
 * range insert at the end, in->chunk_len at a time; the checksum of the last vector, from 0.
 */
extern "C" void cxx_list_extend(Inputs *in, size_t n) {
    std::vector<int> v;

    for (size_t i = 0; i < n; i++) {
        v.clear();

        for (size_t at = 0; at < in->list_len; at += in->chunk_len) {
            v.insert(v.end(), in->ints + at, in->ints + at + in->chunk_len);
            keep(v.data());
        }
    }

    in->result = checksum(0, v);
}

/**
 * n times, a std::priority_queue<int> by std::greater over a reserved vector, every one of in->ints pushed, then each
 * popped into in->sorted; the middle popped int as uint32_t.
 */
extern "C" void cxx_heap_ints(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        auto q = reserved_queue<int, std::greater<int>>(in->int_count);

        for (size_t k = 0; k < in->int_count; k++) {
            q.push(in->ints[k]);
        }

        for (size_t k = 0; k < in->int_count; k++) {
            in->sorted[k] = q.top();
            q.pop();
        }

        keep(in->sorted);
    }

    in->result = static_cast<uint32_t>(in->sorted[in->int_count / 2]);
}

/** cxx_heap_ints with HeapRecord by KeyGreater, in->records and in->popped; the middle popped key. */
extern "C" void cxx_heap_records(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        auto q = reserved_queue<HeapRecord, KeyGreater>(in->int_count);

        for (size_t k = 0; k < in->int_count; k++) {
            q.push(in->records[k]);
        }

        for (size_t k = 0; k < in->int_count; k++) {
            in->popped[k] = q.top();
            q.pop();
        }

        keep(in->popped);
    }

    in->result = static_cast<uint64_t>(in->popped[in->int_count / 2].key);
}

/**
 * n times, a std::priority_queue<Pair> by KeyGreater over a vector reserved for heap_size + 1, the hold of
 * heap_test.cove's std_heap_hold; the sum of the keys popped.
 */
extern "C" void cxx_heap_hold(Inputs *in, size_t n) {
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        auto q = reserved_queue<Pair, KeyGreater>(in->heap_size + 1);
        sum = 0;

        for (size_t k = 0; k < in->heap_size; k++) {
            q.push(Pair{static_cast<uint32_t>(in->ints[k]) & KEY_MASK, k});
        }

        for (size_t k = 0; k < HOLD_POPS * in->heap_size; k++) {
            Pair p = q.top();
            q.pop();
            sum += p.key;
            p.key += static_cast<uint32_t>(in->ints[k % in->int_count]) & KEY_MASK;
            q.push(p);
        }

        keep(&sum);
    }

    in->result = sum;
}

/** From in->deque_len - 1 elements, pops the front n times, pushing two at the back while under in->deque_len. */
extern "C" void cxx_deque_steady(Inputs *in, size_t n) {
    std::deque<int> q;
    uint64_t sum = 0;

    for (size_t i = 0; i + 1 < in->deque_len; i++) {
        q.push_back(static_cast<int>(i));
    }

    for (size_t i = 0; i < n; i++) {
        int x = q.front();
        q.pop_front();
        sum += static_cast<uint32_t>(x);

        if (q.size() < in->deque_len) {
            q.push_back(x + 1);
            q.push_back(x + 2);
        }
    }

    in->result = sum;
}

/** deque_pushes at the back. */
extern "C" void cxx_deque_push_back(Inputs *in, size_t n) { deque_pushes<deque_push_back>(in, n); }

/** deque_pushes at the front. */
extern "C" void cxx_deque_push_front(Inputs *in, size_t n) { deque_pushes<deque_push_front>(in, n); }

/**
 * A std::deque<int> of in->deque_len / 2 rounds of a push of i at the back and of -i at the front, then n reads at
 * in->indexes; the sum of the elements read, each as uint32_t.
 */
extern "C" void cxx_deque_reads(Inputs *in, size_t n) {
    std::deque<int> q;

    for (size_t k = 0; k < in->deque_len / 2; k++) {
        q.push_back(static_cast<int>(k));
        q.push_front(-static_cast<int>(k));
    }

    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        sum += static_cast<uint32_t>(q[in->indexes[i & (in->index_count - 1)]]);
    }

    in->result = sum;
}

/** n times, every one of in->bit_indices set in the target by the unchecked operator[]; the answer is its count. */
extern "C" void cxx_bits_insert(Inputs *in, size_t n) {
    load_bits(in);

    for (size_t i = 0; i < n; i++) {
        keep(&bits_target);

        for (size_t k = 0; k < in->bit_count; k++) {
            bits_target[in->bit_indices[k]] = true;
        }
    }

    in->result = bits_target.count();
}

/** n times, a test of every one of in->bit_indices in bits_a by operator[]; the answer is the last pass's hits. */
extern "C" void cxx_bits_contains(Inputs *in, size_t n) {
    load_bits(in);
    uint64_t hits = 0;

    for (size_t i = 0; i < n; i++) {
        keep(&bits_a);
        hits = 0;

        for (size_t k = 0; k < in->bit_count; k++) {
            hits += bits_a[in->bit_indices[k]];
        }
    }

    in->result = hits;
}

/** n times, bits_b ORed into the target; the answer is its count. */
extern "C" void cxx_bits_union(Inputs *in, size_t n) {
    load_bits(in);

    for (size_t i = 0; i < n; i++) {
        keep(&bits_target);
        bits_target |= bits_b;
    }

    in->result = bits_target.count();
}

/** n times, bits_a's count, the answer. */
extern "C" void cxx_bits_count(Inputs *in, size_t n) {
    load_bits(in);

    for (size_t i = 0; i < n; i++) {
        keep(&bits_a);
        in->result = bits_a.count();
    }
}

/** bits_walk of the sparse set. */
extern "C" void cxx_bits_walk_sparse(Inputs *in, size_t n) {
    load_bits(in);
    bits_walk(in, n, bits_sparse);
}

/** bits_walk of bits_a, a random half. */
extern "C" void cxx_bits_walk_dense(Inputs *in, size_t n) {
    load_bits(in);
    bits_walk(in, n, bits_a);
}

/** segmented_pushes of uint32_t. */
extern "C" void cxx_segmented_push(Inputs *in, size_t n) {
    segmented_pushes<uint32_t, segmented_u32, segmented_u32_answer>(in, n);
}

/** segmented_pushes of Objects. */
extern "C" void cxx_segmented_push_objects(Inputs *in, size_t n) {
    segmented_pushes<Object, segmented_object, segmented_object_answer>(in, n);
}

/** A std::deque<uint32_t> of in->element_count elements 0 and up. */
extern "C" void *cxx_segmented_new(const Inputs *in) {
    auto *q = new std::deque<uint32_t>;

    for (size_t k = 0; k < in->element_count; k++) {
        q->push_back(static_cast<uint32_t>(k));
    }

    return q;
}

/** Frees a deque of cxx_segmented_new. */
extern "C" void cxx_segmented_free(void *sequence) { delete static_cast<std::deque<uint32_t> *>(sequence); }

/** n reads of in->sequence by operator[] at in->element_indexes, wrapping; the sum of the elements read. */
extern "C" void cxx_segmented_at(Inputs *in, size_t n) {
    const auto &q = *static_cast<const std::deque<uint32_t> *>(in->sequence);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        sum += q[in->element_indexes[i & (in->element_index_count - 1)]];
    }

    in->result = sum;
}

/** n times, the sum of in->sequence's elements through a range-for; the last sum. */
extern "C" void cxx_segmented_iter(Inputs *in, size_t n) {
    const auto *q = static_cast<const std::deque<uint32_t> *>(in->sequence);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        keep(q);
        sum = 0;

        for (uint32_t x : *q) {
            sum += x;
        }

        keep(&sum);
    }

    in->result = sum;
}

/** A std::map of in's wide keys. */
extern "C" void *cxx_ordered_new(const Inputs *in) { return ordered_build<CxxOrdered>(in); }

/** Frees a map of cxx_ordered_new. */
extern "C" void cxx_ordered_free(void *map) { delete static_cast<CxxOrdered *>(map); }

/** An absl::btree_map of in's wide keys. */
extern "C" void *cxx_absl_ordered_new(const Inputs *in) { return ordered_build<AbslOrdered>(in); }

/** Frees a map of cxx_absl_ordered_new. */
extern "C" void cxx_absl_ordered_free(void *map) { delete static_cast<AbslOrdered *>(map); }

/** A std::map of in's identifiers. */
extern "C" void *cxx_ordered_str_new(const Inputs *in) { return build<CxxOrderedStr>(in); }

/** Frees a map of cxx_ordered_str_new. */
extern "C" void cxx_ordered_str_free(void *map) { delete static_cast<CxxOrderedStr *>(map); }

/** An absl::btree_map of in's identifiers. */
extern "C" void *cxx_absl_ordered_str_new(const Inputs *in) { return build<AbslOrderedStr>(in); }

/** Frees a map of cxx_absl_ordered_str_new. */
extern "C" void cxx_absl_ordered_str_free(void *map) { delete static_cast<AbslOrderedStr *>(map); }

/** put into std::maps. */
extern "C" void cxx_ordered_put(Inputs *in, size_t n) { ordered_put<CxxOrdered>(in, n); }

/** put into absl::btree_maps. */
extern "C" void cxx_absl_ordered_put(Inputs *in, size_t n) { ordered_put<AbslOrdered>(in, n); }

/** get over a map of cxx_ordered_new. */
extern "C" void cxx_ordered_get(Inputs *in, size_t n) { ordered_get<CxxOrdered>(in, n); }

/** get over a map of cxx_absl_ordered_new. */
extern "C" void cxx_absl_ordered_get(Inputs *in, size_t n) { ordered_get<AbslOrdered>(in, n); }

/** walk over a map of cxx_ordered_new. */
extern "C" void cxx_ordered_walk(Inputs *in, size_t n) { ordered_walk<CxxOrdered>(in, n); }

/** walk over a map of cxx_absl_ordered_new. */
extern "C" void cxx_absl_ordered_walk(Inputs *in, size_t n) { ordered_walk<AbslOrdered>(in, n); }

/** range over a map of cxx_ordered_new. */
extern "C" void cxx_ordered_range(Inputs *in, size_t n) { ordered_range<CxxOrdered>(in, n); }

/** range over a map of cxx_absl_ordered_new. */
extern "C" void cxx_absl_ordered_range(Inputs *in, size_t n) { ordered_range<AbslOrdered>(in, n); }

/** get over a map of cxx_ordered_str_new. */
extern "C" void cxx_ordered_get_str(Inputs *in, size_t n) { get<CxxOrderedStr>(in, n); }

/** get over a map of cxx_absl_ordered_str_new. */
extern "C" void cxx_absl_ordered_get_str(Inputs *in, size_t n) { get<AbslOrderedStr>(in, n); }

/** A map of in's keys, a std::unordered_map with std::hash. */
extern "C" void *cxx_map_new(const Inputs *in) { return build<CxxMap>(in); }

/** Frees a map of cxx_map_new. */
extern "C" void cxx_map_free(void *map) { delete static_cast<CxxMap *>(map); }

/** A map of in's keys, an absl::flat_hash_map with absl::Hash. */
extern "C" void *cxx_absl_map_new(const Inputs *in) { return build<AbslMap>(in); }

/** Frees a map of cxx_absl_map_new. */
extern "C" void cxx_absl_map_free(void *map) { delete static_cast<AbslMap *>(map); }

/** get over a map of cxx_map_new. */
extern "C" void cxx_map_get(Inputs *in, size_t n) { get<CxxMap>(in, n); }

/** get over a map of cxx_absl_map_new. */
extern "C" void cxx_absl_map_get(Inputs *in, size_t n) { get<AbslMap>(in, n); }

/** walk over a map of cxx_map_new. */
extern "C" void cxx_map_walk(Inputs *in, size_t n) { walk<CxxMap>(in, n); }

/** walk over a map of cxx_absl_map_new. */
extern "C" void cxx_absl_map_walk(Inputs *in, size_t n) { walk<AbslMap>(in, n); }

/** put into std::unordered_maps. */
extern "C" void cxx_map_put(Inputs *in, size_t n) { put<std::unordered_map<uint64_t, uint64_t>>(in, n); }

/** put into absl::flat_hash_maps. */
extern "C" void cxx_absl_map_put(Inputs *in, size_t n) { put<absl::flat_hash_map<uint64_t, uint64_t>>(in, n); }

/** format of the integers. */
extern "C" void cxx_format_int(Inputs *in, size_t n) { format(in, n, in->integers); }

/** format of the doubles, the shortest text that reads back. */
extern "C" void cxx_format_double(Inputs *in, size_t n) { format(in, n, in->doubles); }

/** parse of the integers' texts; the last value as bits. */
extern "C" void cxx_parse_int(Inputs *in, size_t n) {
    in->result = static_cast<uint64_t>(parse<int64_t>(in, n, in->integer_texts, in->integer_lengths));
}

/** parse of the doubles' texts; the last value's bits. */
extern "C" void cxx_parse_double(Inputs *in, size_t n) {
    in->result = std::bit_cast<uint64_t>(parse<double>(in, n, in->double_texts, in->double_lengths));
}

/** std::format_to_n of times[i % number_count] as a sys_time in nanoseconds, `{:%FT%TZ}`, into a stack buffer. */
extern "C" void cxx_format_rfc3339(Inputs *in, size_t n) {
    char text[TIME_TEXT_STRIDE];
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        std::chrono::sys_time<std::chrono::nanoseconds> t{std::chrono::nanoseconds{in->times[i % in->number_count]}};
        len = static_cast<size_t>(std::format_to_n(text, TIME_TEXT_STRIDE - 1, "{:%FT%TZ}", t).out - text);
        text[len] = '\0';
        keep(text);
        keep(&len);
    }

    std::memcpy(in->out, text, len);
    in->out_len = len;
}

/** std::hash<std::string_view> of in->byte_count bytes, n times; the last hash. */
extern "C" void cxx_hash(Inputs *in, size_t n) {
    size_t h = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->bytes);
        h = std::hash<std::string_view>{}(std::string_view(reinterpret_cast<const char *>(in->bytes), in->byte_count));
        keep(&h);
    }

    in->result = h;
}

/** std::string_view::find of in->needle in in->text, n times; the last index, or UINT64_MAX for none. */
extern "C" void cxx_find(Inputs *in, size_t n) {
    size_t at = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);
        at = std::string_view(in->text, in->text_len).find(std::string_view(in->needle, in->needle_len));
        keep(&at);
    }

    in->result = at == std::string_view::npos ? UINT64_MAX : at;
}

/** std::string_view::rfind, as cxx_find. */
extern "C" void cxx_rfind(Inputs *in, size_t n) {
    size_t at = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);
        at = std::string_view(in->text, in->text_len).rfind(std::string_view(in->needle, in->needle_len));
        keep(&at);
    }

    in->result = at == std::string_view::npos ? UINT64_MAX : at;
}

/** std::string_view::find_first_of the bytes of in->needle, as cxx_find. */
extern "C" void cxx_find_any(Inputs *in, size_t n) {
    size_t at = 0;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);
        at = std::string_view(in->text, in->text_len).find_first_of(std::string_view(in->needle, in->needle_len));
        keep(&at);
    }

    in->result = at == std::string_view::npos ? UINT64_MAX : at;
}

/** absl::StrAppend of each line into one string, as std_append_line. */
extern "C" void cxx_append_line_absl(Inputs *in, size_t n) { line_loop<append_line_absl>(in, n); }

/** std::string's += of each line's pieces, as std_append_line. */
extern "C" void cxx_append_line_std(Inputs *in, size_t n) { line_loop<append_line_std>(in, n); }

/** fmt::format_to of each line into one memory_buffer cleared per line, as std_printf_line. */
extern "C" void cxx_printf_line_fmt(Inputs *in, size_t n) {
    fmt::memory_buffer buffer;

    for (size_t i = 0; i < n; i++) {
        buffer.clear();
        format_line(buffer, in, i % in->number_count);
        keep(buffer.data());
    }

    in->result = fnv1a(buffer.data(), buffer.size());
}

/** fmt::format_to of each line into a fresh memory_buffer, as std_fresh_line. */
extern "C" void cxx_fresh_line_fmt(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        fmt::memory_buffer buffer;
        format_line(buffer, in, i % in->number_count);
        keep(buffer.data());

        if (i == n - 1) {
            in->result = fnv1a(buffer.data(), buffer.size());
        }
    }
}

/** absl::StrAppend of each line of each file, as std_append_lines. */
extern "C" void cxx_append_lines_absl(Inputs *in, size_t n) { file_loop<append_c_line_absl>(in, n); }

/** std::string's += of each line's pieces of each file, as std_append_lines. */
extern "C" void cxx_append_lines_std(Inputs *in, size_t n) { file_loop<append_c_line_std>(in, n); }

/** fmt::format_to of each line of each file into a fresh memory_buffer per file, as std_printf_lines. */
extern "C" void cxx_printf_lines_fmt(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        fmt::memory_buffer buffer;

        for (size_t j = 0; j < FILE_LINES; j++) {
            size_t k = (i + j) % in->number_count;
            fmt::format_to(std::back_inserter(buffer), "    struct m__{} cove_v{}__ = m__make({}, {});\n",
                           key_of(in, k), static_cast<int>(j), in->lines[k], in->columns[k]);
        }

        keep(buffer.data());

        if (i == n - 1) {
            in->result = fnv1a(buffer.data(), buffer.size());
        }
    }
}

/** monotonic_buffer_resource's allocate of n linked nodes, released every CHAIN nodes, as std_nodes. */
extern "C" void cxx_arena_nodes(Inputs *in, size_t n) {
    std::pmr::monotonic_buffer_resource resource = arena_resource();
    Node *prev = nullptr;
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        Node *node = static_cast<Node *>(resource.allocate(sizeof(Node), alignof(Node)));
        node->next = prev;
        node->value = i;
        prev = node;
        keep(node);

        if (i % CHAIN == CHAIN - 1) {
            sum += prev->next->value;
            prev = nullptr;
            resource.release();
        }
    }

    in->result = sum;
}

/** monotonic_buffer_resource's allocate and memcpy of each identifier, released after each pass, as std_copy. */
extern "C" void cxx_arena_copy(Inputs *in, size_t n) {
    std::pmr::monotonic_buffer_resource resource = arena_resource();
    uint64_t sum = 0;
    size_t k = 0;

    for (size_t i = 0; i < n; i++) {
        size_t len = in->key_lengths[k];
        char *copy = static_cast<char *>(resource.allocate(len, 1));
        std::memcpy(copy, in->keys[k], len);
        sum += static_cast<unsigned char>(copy[0]);
        keep(copy);
        k++;

        if (k == in->key_count) {
            k = 0;
            resource.release();
        }
    }

    in->result = sum;
}

/** std::ofstream's << of the eight pieces of each line, as std_pieces_writer; the bytes written. */
extern "C" void cxx_pieces_ofstream(Inputs *in, size_t n) {
    static char buffer[WRITE_BUFFER];
    std::ofstream out;
    open_sink(out, buffer, in);
    uint64_t written = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = i % in->number_count;
        out << std::string_view(in->path, in->path_len) << ':'
            << text_of(in->line_texts, in->line_text_lengths, LINE_TEXT_STRIDE, k) << ':'
            << text_of(in->column_texts, in->column_text_lengths, LINE_TEXT_STRIDE, k)
            << std::string_view(": error: unknown name '") << key_of(in, k) << std::string_view("'\n");
        written += in->diagnostic_lengths[k] + 1;
    }

    out.close();
    in->result = written;
}

/** std::ofstream's << of each line and its newline, as std_lines_writer. */
extern "C" void cxx_lines_ofstream(Inputs *in, size_t n) {
    static char buffer[WRITE_BUFFER];
    std::ofstream out;
    open_sink(out, buffer, in);
    uint64_t written = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = i % in->number_count;
        out << text_of(in->diagnostics, in->diagnostic_lengths, DIAGNOSTIC_STRIDE, k) << '\n';
        written += in->diagnostic_lengths[k] + 1;
    }

    out.close();
    in->result = written;
}

/** fmt::print of each line to a FILE with a stdio buffer of WRITE_BUFFER bytes, as std_format_writer. */
extern "C" void cxx_format_fmt_print(Inputs *in, size_t n) {
    static char buffer[WRITE_BUFFER];
    std::FILE *out = std::fopen(in->sink, "w");

    if (out == nullptr) {
        std::fprintf(stderr, "compare.cpp: cannot open %s\n", in->sink);
        std::abort();
    }

    std::setvbuf(out, buffer, _IOFBF, WRITE_BUFFER);
    uint64_t written = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = i % in->number_count;
        fmt::print(out, "{}:{}:{}: error: unknown name '{}'\n", std::string_view(in->path, in->path_len),
                   in->lines[k], in->columns[k], key_of(in, k));
        written += in->diagnostic_lengths[k] + 1;
    }

    std::fclose(out);
    in->result = written;
}

/** std::ifstream and rdbuf into a std::ostringstream, the compiler's read of a whole file, n times; the bytes read. */
extern "C" void cxx_read_file_ifstream(Inputs *in, size_t n) {
    std::string path = std::string(in->fs_dir) + "/file";
    uint64_t total = 0;

    for (size_t i = 0; i < n; i++) {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        std::string bytes = text.str();
        keep(bytes.data());
        total += bytes.size();
    }

    in->result = total;
}

/** std::filesystem::directory_iterator over in->fs_dir's list, with each entry's kind, n times; the files seen. */
extern "C" void cxx_list_directory_iterator(Inputs *in, size_t n) {
    std::filesystem::path path = std::filesystem::path(in->fs_dir) / "list";
    uint64_t files = 0;

    for (size_t i = 0; i < n; i++) {
        for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(path)) {
            keep(entry.path().c_str());
            files += entry.is_regular_file();
        }
    }

    in->result = files;
}

/** The paths of the normalize work, of the compiler's shapes, as fs_test.cove's NORMALIZE_PATHS. */
const char *const normalize_paths[] = {
    "source/net/../lib/./x.cove",
    "/usr/lib/cove/std/../std/io.cove",
    "build/obj/../obj/lib/x.o",
    "./source/main.cove",
    "/home/user/project/source/../build/cache/x.cove.h",
    "lib//std/./string/search.x86_64.cove",
    "../covelang/lib/std/fs.cove",
    "/tmp/cove-build-ab12cd/obj/./main.o",
};

/** lexically_normal of each of normalize_paths, n times; the bytes of the results. */
extern "C" void cxx_normalize_lexically(Inputs *in, size_t n) {
    uint64_t total = 0;

    for (size_t i = 0; i < n; i++) {
        for (const char *p : normalize_paths) {
            std::filesystem::path clean = std::filesystem::path(p).lexically_normal();
            keep(clean.c_str());
            total += clean.native().size();
        }
    }

    in->result = total;
}

/**
 * fork, execv of /bin/true and waitpid, as the C++ compiler starts its programs, n times; the children that exited
 * with 0. C++'s standard library has no process API.
 */
extern "C" void cxx_fork_execv(Inputs *in, size_t n) {
    static char program[] = "/bin/true";
    char *const argv[] = { program, nullptr };
    uint64_t succeeded = 0;

    for (size_t i = 0; i < n; i++) {
        pid_t pid = fork();

        if (pid == 0) {
            execv(program, argv);
            _exit(127);    // the shell's status for a program that could not be run
        }

        int status = 0;

        if (pid < 0 || waitpid(pid, &status, 0) != pid) {
            std::abort();
        }

        succeeded += WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    in->result = succeeded;
}

/** std::mutex's lock, an add and unlock, n times in one thread; the counter. */
extern "C" void cxx_mutex_lock(Inputs *in, size_t n) {
    std::mutex lock;
    uint64_t count = 0;

    for (size_t i = 0; i < n; i++) {
        std::lock_guard<std::mutex> guard(lock);
        count++;
    }

    in->result = count;
}

/** Four std::threads sharing n adds under one std::mutex: n / 4 each, the first n % 4 one more; the counter. */
extern "C" void cxx_mutex_lock_4(Inputs *in, size_t n) {
    std::mutex lock;
    uint64_t count = 0;
    std::thread threads[4];

    for (size_t k = 0; k < 4; k++) {
        size_t steps = n / 4 + (k < n % 4 ? 1 : 0);

        threads[k] = std::thread([&lock, &count, steps] {
            for (size_t i = 0; i < steps; i++) {
                std::lock_guard<std::mutex> guard(lock);
                count++;
            }
        });
    }

    for (std::thread &t : threads) {
        t.join();
    }

    in->result = count;
}

/** A std::thread that adds 1, then join, n times; the counter. */
extern "C" void cxx_spawn_join(Inputs *in, size_t n) {
    uint64_t count = 0;

    for (size_t i = 0; i < n; i++) {
        std::thread t([&count] { count++; });
        t.join();
    }

    in->result = count;
}

/** mt19937_64's words into random_words, n times, from a generator seeded once per call; the last word. */
extern "C" void cxx_random_bits(Inputs *in, size_t n) {
    std::mt19937_64 g(RANDOM_SEED);
    uint64_t *out = in->random_words;    // the slice, read once, as Rust's and Zig's loops take it
    size_t count = in->random_count;

    for (size_t i = 0; i < n; i++) {
        for (size_t k = 0; k < count; k++) {
            out[k] = g();
        }

        keep(out);
    }

    in->result = in->random_words[in->random_count - 1];
}

/** uniform_int_distribution's values below RANDOM_BOUND into random_words, n times, as cxx_random_bits. */
extern "C" void cxx_random_below(Inputs *in, size_t n) {
    std::mt19937_64 g(RANDOM_SEED);
    std::uniform_int_distribution<uint64_t> below(0, RANDOM_BOUND - 1);
    uint64_t *out = in->random_words;
    size_t count = in->random_count;

    for (size_t i = 0; i < n; i++) {
        for (size_t k = 0; k < count; k++) {
            out[k] = below(g);
        }

        keep(out);
    }

    in->result = in->random_words[in->random_count - 1];
}

/** uniform_real_distribution's doubles in [0, 1) into random_fractions, n times, as cxx_random_bits; the last's bits. */
extern "C" void cxx_random_fraction(Inputs *in, size_t n) {
    std::mt19937_64 g(RANDOM_SEED);
    std::uniform_real_distribution<double> fraction(0.0, 1.0);
    double *out = in->random_fractions;
    size_t count = in->random_count;

    for (size_t i = 0; i < n; i++) {
        for (size_t k = 0; k < count; k++) {
            out[k] = fraction(g);
        }

        keep(out);
    }

    std::memcpy(&in->result, &in->random_fractions[in->random_count - 1], sizeof(double));
}

/** std::shuffle of a copy of ints' first random_count into random_ints, n times, as cxx_random_bits; the last int. */
extern "C" void cxx_random_shuffle(Inputs *in, size_t n) {
    std::mt19937_64 g(RANDOM_SEED);

    for (size_t i = 0; i < n; i++) {
        std::copy(in->ints, in->ints + in->random_count, in->random_ints);
        std::shuffle(in->random_ints, in->random_ints + in->random_count, g);
        keep(in->random_ints);
    }

    in->result = (uint64_t)in->random_ints[in->random_count - 1];
}

/** absl::BytesToHexString of in->text, which returns a new std::string, n times; the last text in in->encoded. */
extern "C" void cxx_to_hex(Inputs *in, size_t n) {
    std::string text;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);
        text = absl::BytesToHexString(absl::string_view(in->text, in->text_len));
        keep(text.data());
    }

    in->result = text.copy(in->encoded, text.size());
}

/** absl::Base64Escape of in->text into one std::string, as cxx_to_hex. */
extern "C" void cxx_to_base64(Inputs *in, size_t n) {
    std::string text;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);
        absl::Base64Escape(absl::string_view(in->text, in->text_len), &text);
        keep(text.data());
    }

    in->result = text.copy(in->encoded, text.size());
}

/** absl::Base64Unescape of in->text into one std::string, as cxx_to_hex; 0 bytes when it does not decode. */
extern "C" void cxx_from_base64(Inputs *in, size_t n) {
    std::string bytes;

    for (size_t i = 0; i < n; i++) {
        keep(in->text);

        if (!absl::Base64Unescape(absl::string_view(in->text, in->text_len), &bytes)) {
            bytes.clear();
        }

        keep(bytes.data());
    }

    in->result = bytes.copy(in->encoded, bytes.size());
}

/** The size of Inputs, which must be the Cove side's. */
extern "C" size_t cxx_inputs_size(void) { return sizeof(Inputs); }
