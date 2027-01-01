// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

//! The Rust contenders of the comparisons with std (docs/performance.md): one loop per work, declared in
//! source/foreign.h, each running n iterations and writing its last answer into the Inputs it is given. The harness's
//! arrays are read without bounds checks, as Cove and C++ read them; the contenders' own code keeps its checks. Each
//! loop reads its slices from Inputs in every iteration, after keep, as the Cove and C++ loops read their fields, so
//! the compiler cannot move a length test out of the loop on any side.

use std::cell::RefCell;
use std::cmp::{Ordering as CmpOrdering, Reverse};
use std::collections::{BTreeMap, BinaryHeap, HashMap, VecDeque};
use std::ffi::{c_char, c_void, CStr};
use std::fs::File;
use std::fmt::Debug;
use std::fmt::Write as _;
use std::hash::{BuildHasher, DefaultHasher, Hasher, RandomState};
use std::io::{BufWriter, Write};
use std::ptr;
use std::slice;
use std::str;
use std::sync::atomic::{compiler_fence, Ordering};

use base64::{engine::general_purpose::STANDARD, Engine};
use bit_set::BitSet;
use bumpalo::Bump;
use foldhash::fast::FixedState;
use percent_encoding::{percent_decode, percent_encode, AsciiSet, NON_ALPHANUMERIC};
use quick_xml::{escape::resolve_predefined_entity, events::Event, XmlVersion};
use rand::rngs::SmallRng;
use rand::seq::SliceRandom;
use rand::{Rng, RngExt, SeedableRng};
use glam::{Affine3A, DAffine3, DMat3, DMat4, DQuat, DVec3, DVec4, Mat3, Mat3A, Mat4, Quat, Vec3, Vec3A, Vec4};

/// The room for a formatting loop's last text: fmt::BUFFER_SIZE, as foreign.h's `out`.
const OUT_SIZE: usize = 32;

/// The lines of a generated file in the builder works, as builder_test.cove's FILE_LINES.
const FILE_LINES: usize = 1000;

/// The entries an ordered map's range work reads from each key it starts at: foreign.h's ORDERED_RANGE.
const ORDERED_RANGE: usize = 16;

/// Where time i's text starts: foreign.h's TIME_TEXT_STRIDE, room for an RFC 3339 text and a null byte.
const TIME_TEXT_STRIDE: usize = 40;

/// What percent_encode escapes: all but the characters that std::encoding's URL_COMPONENT keeps.
const URL_ESCAPED: &AsciiSet = &NON_ALPHANUMERIC.remove(b'-').remove(b'.').remove(b'_').remove(b'~');

/// The seed every random work's generator starts from, once per call: foreign.h's RANDOM_SEED.
const RANDOM_SEED: u64 = 42;

/// The bound of the random below work: foreign.h's RANDOM_BOUND.
const RANDOM_BOUND: u64 = 1000;

/// foreign.h's HeapRecord: a heap work's record of 32 bytes, ordered by key alone, the least on top.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct HeapRecord {
    key: i64,
    payload: [u64; 3],
}

/// foreign.h's Object: a segmented list work's element of 32 bytes, element i holding i in every field.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Object {
    a: u64,
    b: u64,
    c: u64,
    d: u64,
}

/// What every loop reads: foreign.h's `Inputs`, field by field, in the same order and with the same types.
#[repr(C)]
pub struct Inputs {
    ints: *const i32,
    sorted: *mut i32,
    int_count: usize,
    records: *const HeapRecord,
    popped: *mut HeapRecord,
    integers: *const i64,
    doubles: *const f64,
    number_count: usize,
    integer_texts: *const u8,
    integer_lengths: *const usize,
    double_texts: *const u8,
    double_lengths: *const usize,
    text_stride: usize,
    times: *const i64,
    time_texts: *const u8,
    time_lengths: *const usize,
    keys: *const *const u8,
    key_lengths: *const usize,
    key_count: usize,
    numbers: *const u64,
    path: *const u8,
    path_len: usize,
    lines: *const i32,
    columns: *const i32,
    line_texts: *const u8,
    line_text_lengths: *const usize,
    column_texts: *const u8,
    column_text_lengths: *const usize,
    diagnostics: *const u8,
    diagnostic_lengths: *const usize,
    sink: *const c_char,
    fs_dir: *const c_char,
    bytes: *const u8,
    indexes: *const u32,
    index_count: usize,
    bit_a: *const u64,
    bit_b: *const u64,
    bit_sparse: *const u64,
    bit_indices: *const u32,
    bit_count: usize,
    element_indexes: *const u32,
    element_index_count: usize,
    element_count: usize,
    wide: *const u64,
    wide_count: usize,
    matrices: *const f32,
    affine: *const f32,
    rigid: *const f32,
    quats: *const f32,
    points: *const f32,
    angles: *const f32,
    packed_points: *const f32,
    matrices_d: *const f64,
    affine_d: *const f64,
    rigid_d: *const f64,
    quats_d: *const f64,
    points_d: *const f64,
    angles_d: *const f64,
    packed_points_d: *const f64,
    math_count: usize,
    math_out: *mut f32,
    math_out_d: *mut f64,
    random_words: *mut u64,
    random_fractions: *mut f64,
    random_ints: *mut i32,
    random_count: usize,
    encoded: *mut u8,
    byte_count: usize,
    text: *const u8,
    text_len: usize,
    needle: *const u8,
    needle_len: usize,
    key_base: usize,
    map: *mut c_void,
    list_len: usize,
    chunk_len: usize,
    heap_size: usize,
    deque_len: usize,
    sequence: *mut c_void,
    result: u64,
    out: [u8; OUT_SIZE],
    out_len: usize,
}

/// Where keep stores its pointer, as std::bench's sink.
static mut SINK: *const c_void = ptr::null();

/// What std::bench::keep does: the compiler assumes that what `p` points to is read and changed here.
#[inline(always)]
fn keep<T>(p: *const T) {
    // SAFETY: a volatile store of a pointer to a static that nothing else reads or writes.
    unsafe { ptr::write_volatile(&raw mut SINK, p as *const c_void) };
    compiler_fence(Ordering::SeqCst);
}

/// sort_unstable of a copy of in.ints, n times; the last copy stays sorted in in.sorted.
#[no_mangle]
pub unsafe extern "C" fn rust_sort(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for _ in 0..n {
        let ints = slice::from_raw_parts(inp.ints, inp.int_count);
        let sorted = slice::from_raw_parts_mut(inp.sorted, inp.int_count);
        sorted.copy_from_slice(ints);
        sorted.sort_unstable();
        keep(sorted.as_ptr());
    }
}

/// sort_unstable_by of a copy of in.ints, descending by a closure, n times; the last copy stays sorted in in.sorted.
#[no_mangle]
pub unsafe extern "C" fn rust_sort_by(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for _ in 0..n {
        let ints = slice::from_raw_parts(inp.ints, inp.int_count);
        let sorted = slice::from_raw_parts_mut(inp.sorted, inp.int_count);
        sorted.copy_from_slice(ints);
        sorted.sort_unstable_by(|a, b| b.cmp(a));
        keep(sorted.as_ptr());
    }
}

/// sort, driftsort, of a copy of in.ints, n times; the last copy stays sorted in in.sorted.
#[no_mangle]
pub unsafe extern "C" fn rust_stable_sort(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for _ in 0..n {
        let ints = slice::from_raw_parts(inp.ints, inp.int_count);
        let sorted = slice::from_raw_parts_mut(inp.sorted, inp.int_count);
        sorted.copy_from_slice(ints);
        sorted.sort();
        keep(sorted.as_ptr());
    }
}

/// list_test.cove's checksum of items from start: the running value times 31 plus each int as u32, in order.
fn checksum(start: u64, items: &[i32]) -> u64 {
    items.iter().fold(start, |h, &x| h.wrapping_mul(31).wrapping_add(x as u32 as u64))
}

/// Vec::insert of i at the middle of a Vec of the first list_len of in.ints, then Vec::remove there, n times; the
/// checksum of the Vec, started from the sum of the removed ints, each as u32.
#[no_mangle]
pub unsafe extern "C" fn rust_list_insert_remove(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut v: Vec<i32> = slice::from_raw_parts(inp.ints, inp.list_len).to_vec();
    let mut sum: u64 = 0;

    for i in 0..n {
        let k = v.len() / 2;
        v.insert(k, i as i32);
        keep(v.as_ptr());
        sum += v.remove(k) as u32 as u64;
        keep(v.as_ptr());
    }

    inp.result = checksum(sum, &v);
}

/// One Vec kept across iterations: each iteration clears it and appends the first list_len of in.ints with
/// Vec::extend_from_slice, chunk_len at a time; the checksum of the last Vec, from 0.
#[no_mangle]
pub unsafe extern "C" fn rust_list_extend(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut v: Vec<i32> = Vec::new();

    for _ in 0..n {
        v.clear();
        let mut at = 0;

        while at < inp.list_len {
            v.extend_from_slice(slice::from_raw_parts(inp.ints.add(at), inp.chunk_len));
            keep(v.as_ptr());
            at += inp.chunk_len;
        }
    }

    inp.result = checksum(0, &v);
}

impl PartialEq for HeapRecord {
    fn eq(&self, other: &Self) -> bool {
        self.key == other.key
    }
}

impl Eq for HeapRecord {}

impl PartialOrd for HeapRecord {
    fn partial_cmp(&self, other: &Self) -> Option<CmpOrdering> {
        Some(self.cmp(other))
    }
}

/// The order of keys reversed, so that BinaryHeap, which gives the greatest first, gives the least key first.
impl Ord for HeapRecord {
    fn cmp(&self, other: &Self) -> CmpOrdering {
        other.key.cmp(&self.key)
    }
}

/// heap_test.cove's Pair: a key and the value it carries, ordered by key alone, reversed as HeapRecord's.
#[derive(Clone, Copy)]
struct Pair {
    key: u64,
    #[allow(dead_code)] // carried with its key and never read, as std's and C++'s pairs carry it
    value: u64,
}

impl PartialEq for Pair {
    fn eq(&self, other: &Self) -> bool {
        self.key == other.key
    }
}

impl Eq for Pair {}

impl PartialOrd for Pair {
    fn partial_cmp(&self, other: &Self) -> Option<CmpOrdering> {
        Some(self.cmp(other))
    }
}

impl Ord for Pair {
    fn cmp(&self, other: &Self) -> CmpOrdering {
        other.key.cmp(&self.key)
    }
}

/// The keys raised in the hold works, heap_test.cove's KEY_MASK: a key and each raise in 0..65535.
const KEY_MASK: u64 = 0xFFFF;

/// The pops and pushes per pair held, heap_test.cove's HOLD_POPS.
const HOLD_POPS: usize = 10;

/// n times, a BinaryHeap<Reverse<i32>> with capacity int_count, every one of in.ints pushed, then each popped into
/// in.sorted; the middle popped int as u32.
#[no_mangle]
pub unsafe extern "C" fn rust_heap_ints(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for _ in 0..n {
        let ints = slice::from_raw_parts(inp.ints, inp.int_count);
        let sorted = slice::from_raw_parts_mut(inp.sorted, inp.int_count);
        let mut h = BinaryHeap::with_capacity(ints.len());

        for &x in ints {
            h.push(Reverse(x));
        }

        for out in sorted.iter_mut() {
            *out = h.pop().map_or(0, |Reverse(x)| x);
        }

        keep(sorted.as_ptr());
    }

    inp.result = *inp.sorted.add(inp.int_count / 2) as u32 as u64;
}

/// rust_heap_ints with HeapRecord's reversed order, in.records and in.popped; the middle popped key.
#[no_mangle]
pub unsafe extern "C" fn rust_heap_records(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for _ in 0..n {
        let records = slice::from_raw_parts(inp.records, inp.int_count);
        let popped = slice::from_raw_parts_mut(inp.popped, inp.int_count);
        let mut h = BinaryHeap::with_capacity(records.len());

        for &r in records {
            h.push(r);
        }

        for out in popped.iter_mut() {
            *out = h.pop().unwrap_or(HeapRecord { key: 0, payload: [0; 3] });
        }

        keep(popped.as_ptr());
    }

    inp.result = (*inp.popped.add(inp.int_count / 2)).key as u64;
}

/// n times, a BinaryHeap<Pair> with capacity heap_size + 1, the hold of heap_test.cove's std_heap_hold; the sum of
/// the keys popped.
#[no_mangle]
pub unsafe extern "C" fn rust_heap_hold(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut sum: u64 = 0;

    for _ in 0..n {
        let ints = slice::from_raw_parts(inp.ints, inp.int_count);
        let mut h = BinaryHeap::with_capacity(inp.heap_size + 1);
        sum = 0;

        for (k, &x) in ints[..inp.heap_size].iter().enumerate() {
            h.push(Pair { key: x as u32 as u64 & KEY_MASK, value: k as u64 });
        }

        for k in 0..HOLD_POPS * inp.heap_size {
            let Some(mut p) = h.pop() else { break };
            sum += p.key;
            p.key += ints[k % ints.len()] as u32 as u64 & KEY_MASK;
            h.push(p);
        }

        keep(&sum);
    }

    inp.result = sum;
}

/// From in.deque_len - 1 elements, pops the front n times, pushing two at the back while under in.deque_len.
#[no_mangle]
pub unsafe extern "C" fn rust_deque_steady(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut q = VecDeque::new();
    let mut sum: u64 = 0;

    for i in 0..inp.deque_len.saturating_sub(1) {
        q.push_back(i as i32);
    }

    for _ in 0..n {
        let x = q.pop_front().unwrap_or(0);
        sum += x as u32 as u64;

        if q.len() < inp.deque_len {
            q.push_back(x.wrapping_add(1));
            q.push_back(x.wrapping_add(2));
        }
    }

    inp.result = sum;
}

/// n times, a fresh VecDeque<i32> given in.deque_len pushes at one end by `push`, of 0 and up; the last deque's
/// length plus its element at index len / 8, as u32.
unsafe fn deque_pushes<F: Fn(&mut VecDeque<i32>, i32)>(inp: *mut Inputs, n: usize, push: F) {
    let inp = &mut *inp;
    let mut answer: u64 = 0;

    for _ in 0..n {
        let mut q = VecDeque::new();

        for k in 0..inp.deque_len {
            push(&mut q, k as i32);
        }

        keep(&q);
        answer = (q.len() as i32).wrapping_add(q[q.len() / 8]) as u32 as u64;
    }

    inp.result = answer;
}

/// deque_pushes at the back.
#[no_mangle]
pub unsafe extern "C" fn rust_deque_push_back(inp: *mut Inputs, n: usize) {
    deque_pushes(inp, n, |q, x| q.push_back(x));
}

/// deque_pushes at the front.
#[no_mangle]
pub unsafe extern "C" fn rust_deque_push_front(inp: *mut Inputs, n: usize) {
    deque_pushes(inp, n, |q, x| q.push_front(x));
}

/// A VecDeque<i32> of in.deque_len / 2 rounds of a push of i at the back and of -i at the front, then n reads at
/// in.indexes, read through the raw pointer without a bounds check, while the deque keeps its own; the sum of the
/// elements read, each as u32.
#[no_mangle]
pub unsafe extern "C" fn rust_deque_reads(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut q = VecDeque::new();

    for k in 0..inp.deque_len / 2 {
        q.push_back(k as i32);
        q.push_front(-(k as i32));
    }

    let mut sum: u64 = 0;

    for i in 0..n {
        sum += q[*inp.indexes.add(i & (inp.index_count - 1)) as usize] as u32 as u64;
    }

    inp.result = sum;
}

/// The bit set works' sets: two random halves, a sparse set, and the target of the writes, which starts as `a`.
struct Bits {
    a: BitSet<u64>,
    b: BitSet<u64>,
    sparse: BitSet<u64>,
    target: BitSet<u64>,
}

thread_local! {
    /// The sets, filled from the inputs' words on first use.
    static BITS: RefCell<Option<Bits>> = const { RefCell::new(None) };
}

/// A BitSet<u64> of in.bit_count bits holding the set bits of the words at `words`, copied into its storage.
unsafe fn bits_of(inp: &Inputs, words: *const u64) -> BitSet<u64> {
    let mut s: BitSet<u64> = BitSet::default();
    s.get_mut().grow(inp.bit_count, false);
    let storage = s.get_mut().storage_mut();
    let len = storage.len();
    storage.copy_from_slice(slice::from_raw_parts(words, len));
    s
}

/// `work` on the sets, filled from in's words on the first call.
unsafe fn with_bits<R>(inp: &Inputs, work: impl FnOnce(&mut Bits) -> R) -> R {
    BITS.with_borrow_mut(|bits| {
        let bits = bits.get_or_insert_with(|| Bits {
            a: bits_of(inp, inp.bit_a),
            b: bits_of(inp, inp.bit_b),
            sparse: bits_of(inp, inp.bit_sparse),
            target: bits_of(inp, inp.bit_a),
        });
        work(bits)
    })
}

/// n times, every one of in.bit_indices inserted into the target; the answer is its len.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_insert(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = with_bits(inp, |bits| {
        for _ in 0..n {
            keep(&bits.target);

            for k in 0..inp.bit_count {
                bits.target.insert(*inp.bit_indices.add(k) as usize);
            }
        }

        bits.target.len() as u64
    });
}

/// n times, a test of every one of in.bit_indices in `a`; the answer is the last pass's hits.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_contains(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = with_bits(inp, |bits| {
        let mut hits = 0u64;

        for _ in 0..n {
            keep(&bits.a);
            hits = 0;

            for k in 0..inp.bit_count {
                hits += bits.a.contains(*inp.bit_indices.add(k) as usize) as u64;
            }
        }

        hits
    });
}

/// n times, `b`'s elements added to the target by union_with; the answer is its len.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_union(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = with_bits(inp, |bits| {
        for _ in 0..n {
            keep(&bits.target);
            bits.target.union_with(&bits.b);
        }

        bits.target.len() as u64
    });
}

/// n times, `a`'s len, the answer.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_count(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = with_bits(inp, |bits| {
        let mut count = 0u64;

        for _ in 0..n {
            keep(&bits.a);
            count = bits.a.len() as u64;
        }

        count
    });
}

/// n times, the sum of the elements of `s` by iter(); the answer is the sum.
fn bits_walk(n: usize, s: &BitSet<u64>) -> u64 {
    let mut sum = 0u64;

    for _ in 0..n {
        keep(s);
        sum = s.iter().map(|e| e as u64).sum();
        keep(&sum);
    }

    sum
}

/// bits_walk of the sparse set.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_walk_sparse(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    inp.result = with_bits(inp, |bits| bits_walk(n, &bits.sparse));
}

/// bits_walk of `a`, a random half.
#[no_mangle]
pub unsafe extern "C" fn rust_bits_walk_dense(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    inp.result = with_bits(inp, |bits| bits_walk(n, &bits.a));
}

/// n times, a fresh Vec<T> given in.element_count pushes of `element(k)`, then dropped; the last Vec's middle element,
/// read by `answer`.
unsafe fn segmented_pushes<T>(inp: *mut Inputs, n: usize, element: impl Fn(usize) -> T, answer: impl Fn(&T) -> u64) {
    let inp = &mut *inp;
    let mut last = 0;

    for _ in 0..n {
        let mut v = Vec::new();

        for k in 0..inp.element_count {
            v.push(element(k));
        }

        keep(v.as_ptr());
        last = answer(&v[inp.element_count / 2]);
    }

    inp.result = last;
}

/// segmented_pushes of u32.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_push(inp: *mut Inputs, n: usize) {
    segmented_pushes(inp, n, |k| k as u32, |x| *x as u64);
}

/// segmented_pushes of Objects; the answer is the middle element's d.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_push_objects(inp: *mut Inputs, n: usize) {
    let object = |k: usize| Object { a: k as u64, b: k as u64, c: k as u64, d: k as u64 };
    segmented_pushes(inp, n, object, |x| x.d);
}

/// A boxed Vec<u32> of in.element_count elements 0 and up.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_new(inp: *const Inputs) -> *mut c_void {
    let v: Vec<u32> = (0..(*inp).element_count as u32).collect();

    Box::into_raw(Box::new(v)) as *mut c_void
}

/// Frees a Vec of rust_segmented_new.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_free(sequence: *mut c_void) { drop(Box::from_raw(sequence as *mut Vec<u32>)); }

/// n reads of in.sequence, a Vec<u32>, by checked indexing at in.element_indexes, wrapping; the sum of the reads.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_at(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let v = &*(inp.sequence as *const Vec<u32>);
    let mut sum: u64 = 0;

    for i in 0..n {
        sum += v[*inp.element_indexes.add(i & (inp.element_index_count - 1)) as usize] as u64;
    }

    inp.result = sum;
}

/// n times, the sum of in.sequence's elements through iter(); the last sum.
#[no_mangle]
pub unsafe extern "C" fn rust_segmented_iter(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let v = &*(inp.sequence as *const Vec<u32>);
    let mut sum: u64 = 0;

    for _ in 0..n {
        keep(v);
        sum = 0;

        for x in v.iter() {
            sum += *x as u64;
        }

        keep(&sum);
    }

    inp.result = sum;
}

/// A boxed BTreeMap of in's wide keys, wide[k] mapped to k for every k below wide_count.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_new(inp: *const Inputs) -> *mut c_void {
    let inp = &*inp;
    let mut m: BTreeMap<u64, u64> = BTreeMap::new();

    for (k, key) in slice::from_raw_parts(inp.wide, inp.wide_count).iter().enumerate() {
        m.insert(*key, k as u64);
    }

    Box::into_raw(Box::new(m)) as *mut c_void
}

/// Frees a map of rust_ordered_new.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_free(map: *mut c_void) { drop(Box::from_raw(map as *mut BTreeMap<u64, u64>)); }

/// n times, a new BTreeMap of wide[k] to k for every k below wide_count, then its length.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_put(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0usize;

    for _ in 0..n {
        keep(inp.wide);
        let wide = slice::from_raw_parts(inp.wide, inp.wide_count);
        let mut m: BTreeMap<u64, u64> = BTreeMap::new();

        for k in 0..inp.wide_count {
            m.insert(*wide.get_unchecked(k), k as u64);
        }

        len = m.len();
        keep(&len);
    }

    inp.result = len as u64;
}

/// The get of wide key key_base + i % wide_count for each i below n in in's map, a BTreeMap; the last value, or
/// u64::MAX.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_get(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const BTreeMap<u64, u64>);
    let mut found: Option<&u64> = None;

    for i in 0..n {
        found = m.get(&*inp.wide.add(inp.key_base + i % inp.wide_count));
        keep(found.map_or(ptr::null(), |v| v as *const u64));
    }

    inp.result = found.map_or(u64::MAX, |v| *v);
}

/// n times, the sum of the values of in's map, a BTreeMap, in key order through values(); the last sum.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_walk(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const BTreeMap<u64, u64>);
    let mut sum = 0u64;

    for _ in 0..n {
        keep(m);
        sum = 0;

        for v in m.values() {
            sum += *v;
        }

        keep(&sum);
    }

    inp.result = sum;
}

/// For each i below n, range from wide key wide_count + i % wide_count, a key in no map, in in's map, a BTreeMap, and
/// the values of up to ORDERED_RANGE entries from there; the sum of them all.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_range(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const BTreeMap<u64, u64>);
    let mut sum = 0u64;

    for i in 0..n {
        for (_, v) in m.range(*inp.wide.add(inp.wide_count + i % inp.wide_count)..).take(ORDERED_RANGE) {
            sum += *v;
        }

        keep(&sum);
    }

    inp.result = sum;
}

/// The identifiers, all 2 * key_count of them, and a BTreeMap of the first key_count, key i mapped to i.
struct RustOrderedStr {
    keys: Vec<&'static [u8]>,
    map: BTreeMap<&'static [u8], u32>,
}

/// A boxed RustOrderedStr of in's identifiers.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_str_new(inp: *const Inputs) -> *mut c_void {
    let inp = &*inp;
    let keys: Vec<&'static [u8]> = (0..2 * inp.key_count)
        .map(|i| slice::from_raw_parts(*inp.keys.add(i), *inp.key_lengths.add(i)))
        .collect();
    let mut map = BTreeMap::new();

    for (i, key) in keys.iter().take(inp.key_count).enumerate() {
        map.insert(*key, i as u32);
    }

    Box::into_raw(Box::new(RustOrderedStr { keys, map })) as *mut c_void
}

/// Frees a map of rust_ordered_str_new.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_str_free(map: *mut c_void) { drop(Box::from_raw(map as *mut RustOrderedStr)); }

/// The get of key key_base + i % key_count for each i below n in in's map, a RustOrderedStr; the last value, or
/// u64::MAX.
#[no_mangle]
pub unsafe extern "C" fn rust_ordered_get_str(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const RustOrderedStr);
    let mut found: Option<&u32> = None;

    for i in 0..n {
        found = m.map.get(*m.keys.get_unchecked(inp.key_base + i % inp.key_count));
        keep(found.map_or(ptr::null(), |v| v as *const u32));
    }

    inp.result = found.map_or(u64::MAX, |v| *v as u64);
}

/// The keys, all 2 * key_count of them, and a map of the first key_count, key i mapped to i.
struct RustMap<S> {
    keys: Vec<&'static [u8]>,
    map: HashMap<&'static [u8], u32, S>,
}

/// A RustMap of in's keys, boxed.
unsafe fn build<S: BuildHasher + Default>(inp: *const Inputs) -> *mut c_void {
    let inp = &*inp;
    let keys: Vec<&'static [u8]> = (0..2 * inp.key_count)
        .map(|i| slice::from_raw_parts(*inp.keys.add(i), *inp.key_lengths.add(i)))
        .collect();
    let mut map = HashMap::with_hasher(S::default());

    for (i, key) in keys.iter().take(inp.key_count).enumerate() {
        map.insert(*key, i as u32);
    }

    Box::into_raw(Box::new(RustMap { keys, map })) as *mut c_void
}

/// The get of key key_base + i % key_count for each i below n in in's map, a RustMap; the last value, or u64::MAX.
unsafe fn get<S: BuildHasher>(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const RustMap<S>);
    let mut found: Option<&u32> = None;

    for i in 0..n {
        found = m.map.get(*m.keys.get_unchecked(inp.key_base + i % inp.key_count));
        keep(found.map_or(ptr::null(), |v| v as *const u32));
    }

    inp.result = found.map_or(u64::MAX, |v| *v as u64);
}

/// n times, the sum of the values of in's map, a RustMap, through values(); the last sum.
unsafe fn walk<S: BuildHasher>(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let m = &*(inp.map as *const RustMap<S>);
    let mut sum = 0u64;

    for _ in 0..n {
        keep(m);
        sum = 0;

        for v in m.map.values() {
            sum += *v as u64;
        }

        keep(&sum);
    }

    inp.result = sum;
}

/// n times, a new HashMap of numbers[k] to k for every k below key_count, with no reserve, then its length.
unsafe fn put<S: BuildHasher + Default>(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0usize;

    for _ in 0..n {
        keep(inp.numbers);
        let numbers = slice::from_raw_parts(inp.numbers, inp.key_count);
        let mut m: HashMap<u64, u64, S> = HashMap::with_hasher(S::default());

        for k in 0..inp.key_count {
            m.insert(*numbers.get_unchecked(k), k as u64);
        }

        len = m.len();
        keep(&len);
    }

    inp.result = len as u64;
}

/// A boxed RustMap of in's keys with SipHash-1-3 under random keys, Rust's default (RandomState).
#[no_mangle]
pub unsafe extern "C" fn rust_map_new_sip(inp: *const Inputs) -> *mut c_void { build::<RandomState>(inp) }

/// A boxed RustMap of in's keys with foldhash's fixed seed (FixedState).
#[no_mangle]
pub unsafe extern "C" fn rust_map_new_fold(inp: *const Inputs) -> *mut c_void { build::<FixedState>(inp) }

/// Frees a map of rust_map_new_sip.
#[no_mangle]
pub unsafe extern "C" fn rust_map_free_sip(map: *mut c_void) { drop(Box::from_raw(map as *mut RustMap<RandomState>)); }

/// Frees a map of rust_map_new_fold.
#[no_mangle]
pub unsafe extern "C" fn rust_map_free_fold(map: *mut c_void) { drop(Box::from_raw(map as *mut RustMap<FixedState>)); }

/// get over a map of rust_map_new_sip.
#[no_mangle]
pub unsafe extern "C" fn rust_map_get_sip(inp: *mut Inputs, n: usize) { get::<RandomState>(inp, n); }

/// get over a map of rust_map_new_fold.
#[no_mangle]
pub unsafe extern "C" fn rust_map_get_fold(inp: *mut Inputs, n: usize) { get::<FixedState>(inp, n); }

/// walk over a map of rust_map_new_sip.
#[no_mangle]
pub unsafe extern "C" fn rust_map_walk_sip(inp: *mut Inputs, n: usize) { walk::<RandomState>(inp, n); }

/// walk over a map of rust_map_new_fold.
#[no_mangle]
pub unsafe extern "C" fn rust_map_walk_fold(inp: *mut Inputs, n: usize) { walk::<FixedState>(inp, n); }

/// put into HashMaps with RandomState.
#[no_mangle]
pub unsafe extern "C" fn rust_map_put_sip(inp: *mut Inputs, n: usize) { put::<RandomState>(inp, n); }

/// put into HashMaps with FixedState.
#[no_mangle]
pub unsafe extern "C" fn rust_map_put_fold(inp: *mut Inputs, n: usize) { put::<FixedState>(inp, n); }

/// Copies the len bytes at text, a formatter's last text, into in.out.
unsafe fn set_out(inp: &mut Inputs, text: *const u8, len: usize) {
    ptr::copy_nonoverlapping(text, inp.out.as_mut_ptr(), len);
    inp.out_len = len;
}

/// itoa of integers[i % number_count] for each i below n; the last text goes into in.out.
#[no_mangle]
pub unsafe extern "C" fn rust_format_int_itoa(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut buffer = itoa::Buffer::new();
    let (mut at, mut len) = (ptr::null(), 0usize);

    for i in 0..n {
        let s = buffer.format(*inp.integers.add(i % inp.number_count));
        (at, len) = (s.as_ptr(), s.len());
        keep(at);
        keep(&len);
    }

    set_out(inp, at, len);
}

/// Display of each integer, written into in.out, as rust_format_int_itoa.
#[no_mangle]
pub unsafe extern "C" fn rust_format_int_display(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0usize;

    for i in 0..n {
        let mut w: &mut [u8] = &mut inp.out[..];
        let _ = write!(w, "{}", *inp.integers.add(i % inp.number_count));
        len = OUT_SIZE - w.len();
        keep(inp.out.as_ptr());
        keep(&len);
    }

    inp.out_len = len;
}

/// zmij's shortest text of doubles[i % number_count] for each i below n; the last text goes into in.out.
#[no_mangle]
pub unsafe extern "C" fn rust_format_double_zmij(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut buffer = zmij::Buffer::new();
    let (mut at, mut len) = (ptr::null(), 0usize);

    for i in 0..n {
        let s = buffer.format(*inp.doubles.add(i % inp.number_count));
        (at, len) = (s.as_ptr(), s.len());
        keep(at);
        keep(&len);
    }

    set_out(inp, at, len);
}

/// Debug of each double, the shortest digits, written into in.out, as rust_format_double_zmij.
#[no_mangle]
pub unsafe extern "C" fn rust_format_double_debug(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0usize;

    for i in 0..n {
        let mut w: &mut [u8] = &mut inp.out[..];
        let _ = write!(w, "{:?}", *inp.doubles.add(i % inp.number_count));
        len = OUT_SIZE - w.len();
        keep(inp.out.as_ptr());
        keep(&len);
    }

    inp.out_len = len;
}

/// str::parse::<T> of the text i % number_count at texts, ASCII, with the lengths at lengths, for each i below n;
/// the last value.
unsafe fn parse<T: str::FromStr<Err: Debug>>(inp: &Inputs, texts: *const u8, lengths: *const usize, n: usize) -> T {
    let mut value = "0".parse::<T>(); // a start of the loop's type, which no run keeps, since n is never 0

    for i in 0..n {
        let k = i % inp.number_count;
        let text = slice::from_raw_parts(texts.add(k * inp.text_stride), *lengths.add(k));
        value = str::from_utf8_unchecked(text).parse::<T>();
        keep(&value);
    }

    value.expect("a text that parses")
}

/// parse of integer_texts; the last value as bits.
#[no_mangle]
pub unsafe extern "C" fn rust_parse_int(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    inp.result = parse::<i64>(inp, inp.integer_texts, inp.integer_lengths, n) as u64;
}

/// parse of double_texts; the last value's bits.
#[no_mangle]
pub unsafe extern "C" fn rust_parse_double(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    inp.result = parse::<f64>(inp, inp.double_texts, inp.double_lengths, n).to_bits();
}

/// jiff's Display of the Timestamp of times[i % number_count] for each i below n, into a stack buffer; the last text
/// goes into in.out.
#[no_mangle]
pub unsafe extern "C" fn rust_format_rfc3339(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut text = [0u8; TIME_TEXT_STRIDE];
    let mut len = 0usize;

    for i in 0..n {
        let t = jiff::Timestamp::from_nanosecond(*inp.times.add(i % inp.number_count) as i128).unwrap();
        let mut w: &mut [u8] = &mut text[..];
        let _ = write!(w, "{}", t);
        len = TIME_TEXT_STRIDE - w.len();
        keep(text.as_ptr());
        keep(&len);
    }

    inp.out[..len].copy_from_slice(&text[..len]);
    inp.out_len = len;
}

/// jiff's FromStr of time_texts' text i % number_count into a Timestamp for each i below n; the sum of their
/// nanoseconds, wrapping.
#[no_mangle]
pub unsafe extern "C" fn rust_parse_rfc3339(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut sum = 0u64;

    for i in 0..n {
        let k = i % inp.number_count;
        let text = slice::from_raw_parts(inp.time_texts.add(k * TIME_TEXT_STRIDE), *inp.time_lengths.add(k));
        let t: jiff::Timestamp = str::from_utf8_unchecked(text).parse().unwrap();
        sum = sum.wrapping_add(t.as_nanosecond() as i64 as u64);
        keep(&sum);
    }

    inp.result = sum;
}

/// foldhash's hasher with its fixed seed: one write of in.byte_count bytes, then finish, n times; the last hash.
#[no_mangle]
pub unsafe extern "C" fn rust_hash_fold(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut h = 0u64;

    for _ in 0..n {
        keep(inp.bytes);
        let bytes = slice::from_raw_parts(inp.bytes, inp.byte_count);
        let mut hasher = FixedState::default().build_hasher();
        hasher.write(bytes);
        h = hasher.finish();
        keep(&h);
    }

    inp.result = h;
}

/// DefaultHasher::new, SipHash-1-3 with the zero key: one write of in.byte_count bytes, then finish, n times.
#[no_mangle]
pub unsafe extern "C" fn rust_hash_sip(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut h = 0u64;

    for _ in 0..n {
        keep(inp.bytes);
        let bytes = slice::from_raw_parts(inp.bytes, inp.byte_count);
        let mut hasher = DefaultHasher::new();
        hasher.write(bytes);
        h = hasher.finish();
        keep(&h);
    }

    inp.result = h;
}

/// crc32fast's hash of in.byte_count bytes, n times; the last CRC.
#[no_mangle]
pub unsafe extern "C" fn rust_crc32fast(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut crc = 0u32;

    for _ in 0..n {
        keep(inp.bytes);
        let bytes = slice::from_raw_parts(inp.bytes, inp.byte_count);
        crc = crc32fast::hash(bytes);
        keep(&crc);
    }

    inp.result = crc as u64;
}

/// zlib-rs's crc32 from 0, as rust_crc32fast.
#[no_mangle]
pub unsafe extern "C" fn rust_crc32_zlib_rs(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut crc = 0u32;

    for _ in 0..n {
        keep(inp.bytes);
        let bytes = slice::from_raw_parts(inp.bytes, inp.byte_count);
        crc = zlib_rs::crc32::crc32(0, bytes);
        keep(&crc);
    }

    inp.result = crc as u64;
}

/// str::from_utf8 of in.text, n times; 1 if the last found it valid, else 0.
#[no_mangle]
pub unsafe extern "C" fn rust_validate(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut ok = false;

    for _ in 0..n {
        keep(inp.text);
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        ok = str::from_utf8(text).is_ok();
        keep(&ok);
    }

    inp.result = ok as u64;
}

/// chars().count() of in.text, which is valid UTF-8, n times; the last count.
#[no_mangle]
pub unsafe extern "C" fn rust_count(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut points = 0usize;

    for _ in 0..n {
        keep(inp.text);
        let text = str::from_utf8_unchecked(slice::from_raw_parts(inp.text, inp.text_len));
        points = text.chars().count();
        keep(&points);
    }

    inp.result = points as u64;
}

/// memchr::memmem::find of in.needle in in.text, n times; the last index, or u64::MAX for none.
#[no_mangle]
pub unsafe extern "C" fn rust_find_memmem(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        let needle = slice::from_raw_parts(inp.needle, inp.needle_len);
        at = memchr::memmem::find(text, needle);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// str::find, as rust_find_memmem; both texts are ASCII.
#[no_mangle]
pub unsafe extern "C" fn rust_find_str(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = str::from_utf8_unchecked(slice::from_raw_parts(inp.text, inp.text_len));
        let needle = str::from_utf8_unchecked(slice::from_raw_parts(inp.needle, inp.needle_len));
        at = text.find(needle);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// memchr::memmem::rfind, as rust_find_memmem.
#[no_mangle]
pub unsafe extern "C" fn rust_rfind_memmem(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        let needle = slice::from_raw_parts(inp.needle, inp.needle_len);
        at = memchr::memmem::rfind(text, needle);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// str::rfind, as rust_find_str; both texts are ASCII.
#[no_mangle]
pub unsafe extern "C" fn rust_rfind_str(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = str::from_utf8_unchecked(slice::from_raw_parts(inp.text, inp.text_len));
        let needle = str::from_utf8_unchecked(slice::from_raw_parts(inp.needle, inp.needle_len));
        at = text.rfind(needle);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// memchr::memchr3 of in.needle's three bytes in in.text, n times; the last index, or u64::MAX for none.
#[no_mangle]
pub unsafe extern "C" fn rust_find_any_memchr3(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        let set = slice::from_raw_parts(inp.needle, inp.needle_len);
        at = memchr::memchr3(set[0], set[1], set[2], text);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// iter().position over a [bool; 256] table of in.needle's bytes, built per search, as rust_find_any_memchr3.
#[no_mangle]
pub unsafe extern "C" fn rust_find_any_table(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut at = None;

    for _ in 0..n {
        keep(inp.text);
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        let set = slice::from_raw_parts(inp.needle, inp.needle_len);
        let mut table = [false; 256];

        for &b in set {
            table[b as usize] = true;
        }

        at = text.iter().position(|&b| table[b as usize]);
        keep(&at);
    }

    inp.result = at.map_or(u64::MAX, |i| i as u64);
}

/// hex::encode_to_slice of in.text into in.encoded, n times; the digits written.
#[no_mangle]
pub unsafe extern "C" fn rust_to_hex(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        len = 2 * inp.text_len;
        let out = slice::from_raw_parts_mut(inp.encoded, len);
        hex::encode_to_slice(slice::from_raw_parts(inp.text, inp.text_len), out).unwrap();
        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// hex::decode_to_slice of in.text into in.encoded, n times; the bytes written.
#[no_mangle]
pub unsafe extern "C" fn rust_from_hex(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        len = inp.text_len / 2;
        let out = slice::from_raw_parts_mut(inp.encoded, len);
        hex::decode_to_slice(slice::from_raw_parts(inp.text, inp.text_len), out).unwrap();
        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// base64's STANDARD.encode_slice of in.text into in.encoded, n times; the characters written.
#[no_mangle]
pub unsafe extern "C" fn rust_to_base64(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        let out = slice::from_raw_parts_mut(inp.encoded, inp.text_len.div_ceil(3) * 4);
        len = STANDARD.encode_slice(slice::from_raw_parts(inp.text, inp.text_len), out).unwrap();
        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// base64's STANDARD.decode_slice of in.text into in.encoded, n times; the bytes written.
#[no_mangle]
pub unsafe extern "C" fn rust_from_base64(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        let out = slice::from_raw_parts_mut(inp.encoded, inp.text_len.div_ceil(4) * 3);
        len = STANDARD.decode_slice(slice::from_raw_parts(inp.text, inp.text_len), out).unwrap();
        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// percent_encoding::percent_encode of in.text into in.encoded, n times, a piece of text at a time; the bytes written.
#[no_mangle]
pub unsafe extern "C" fn rust_to_url(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        len = 0;

        for piece in percent_encode(slice::from_raw_parts(inp.text, inp.text_len), URL_ESCAPED) {
            ptr::copy_nonoverlapping(piece.as_ptr(), inp.encoded.add(len), piece.len());
            len += piece.len();
        }

        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// percent_encoding::percent_decode of in.text into in.encoded, n times, a byte at a time; the bytes written.
#[no_mangle]
pub unsafe extern "C" fn rust_from_url(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        keep(inp.text);
        len = 0;

        for byte in percent_decode(slice::from_raw_parts(inp.text, inp.text_len)) {
            *inp.encoded.add(len) = byte;
            len += 1;
        }

        keep(inp.encoded);
    }

    inp.result = len as u64;
}

/// The 64-bit FNV-1a hash of `bytes`, a builder loop's answer, as builder_test.cove's.
fn fnv1a(bytes: &[u8]) -> u64 {
    let mut h: u64 = 0xcbf29ce484222325;

    for &b in bytes {
        h ^= b as u64;
        h = h.wrapping_mul(0x100000001b3);
    }

    h
}

/// The diagnostic's file name.
unsafe fn path_of(inp: &Inputs) -> &str { str::from_utf8_unchecked(slice::from_raw_parts(inp.path, inp.path_len)) }

/// Item k's identifier, a line number and a column number.
unsafe fn item(inp: &Inputs, k: usize) -> (&str, i32, i32) {
    let key = str::from_utf8_unchecked(slice::from_raw_parts(*inp.keys.add(k), *inp.key_lengths.add(k)));

    (key, *inp.lines.add(k), *inp.columns.add(k))
}

/// The diagnostic line of item k, `path:line:column: error: unknown name 'key'\n`, by eight pushes to s.
unsafe fn push_line(s: &mut String, inp: &Inputs, k: usize) {
    let (key, line, column) = item(inp, k);
    let mut digits = itoa::Buffer::new();
    s.push_str(path_of(inp));
    s.push(':');
    s.push_str(digits.format(line));
    s.push(':');
    s.push_str(digits.format(column));
    s.push_str(": error: unknown name '");
    s.push_str(key);
    s.push_str("'\n");
}

/// The same line by write!.
unsafe fn write_line(s: &mut String, inp: &Inputs, k: usize) {
    let (key, line, column) = item(inp, k);
    write!(s, "{}:{}:{}: error: unknown name '{}'\n", path_of(inp), line, column, key).unwrap();
}

/// Line j of a generated file, of item k, `    struct m__key cove_vj__ = m__make(line, column);\n`, by pushes.
unsafe fn push_c_line(s: &mut String, inp: &Inputs, j: usize, k: usize) {
    let (key, line, column) = item(inp, k);
    let mut digits = itoa::Buffer::new();
    s.push_str("    struct m__");
    s.push_str(key);
    s.push_str(" cove_v");
    s.push_str(digits.format(j as i32));
    s.push_str("__ = m__make(");
    s.push_str(digits.format(line));
    s.push_str(", ");
    s.push_str(digits.format(column));
    s.push_str(");\n");
}

/// The same line by write!.
unsafe fn write_c_line(s: &mut String, inp: &Inputs, j: usize, k: usize) {
    let (key, line, column) = item(inp, k);
    write!(s, "    struct m__{} cove_v{}__ = m__make({}, {});\n", key, j as i32, line, column).unwrap();
}

/// The line of item i % number_count for each i below n, by `append` into one String cleared per line; its hash.
unsafe fn line_loop(inp: *mut Inputs, n: usize, append: impl Fn(&mut String, &Inputs, usize)) {
    let inp = &mut *inp;
    let mut s = String::new();

    for i in 0..n {
        s.clear();
        append(&mut s, inp, i % inp.number_count);
        keep(s.as_ptr());
    }

    inp.result = fnv1a(s.as_bytes());
}

/// n files of FILE_LINES lines, file i's line j of item (i + j) % number_count, each by `append` into a fresh String.
unsafe fn file_loop(inp: *mut Inputs, n: usize, append: impl Fn(&mut String, &Inputs, usize, usize)) {
    let inp = &mut *inp;

    for i in 0..n {
        let mut s = String::new();

        for j in 0..FILE_LINES {
            append(&mut s, inp, j, (i + j) % inp.number_count);
        }

        keep(s.as_ptr());

        if i == n - 1 {
            inp.result = fnv1a(s.as_bytes());
        }
    }
}

/// push_str with itoa of each line into one String, as std_append_line.
#[no_mangle]
pub unsafe extern "C" fn rust_append_line(inp: *mut Inputs, n: usize) {
    line_loop(inp, n, |s, inp, k| push_line(s, inp, k));
}

/// write! of each line into one String, as std_printf_line.
#[no_mangle]
pub unsafe extern "C" fn rust_printf_line(inp: *mut Inputs, n: usize) {
    line_loop(inp, n, |s, inp, k| write_line(s, inp, k));
}

/// push_str with itoa of each line into a fresh String, as std_fresh_line.
#[no_mangle]
pub unsafe extern "C" fn rust_fresh_line(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    for i in 0..n {
        let mut s = String::new();
        push_line(&mut s, inp, i % inp.number_count);
        keep(s.as_ptr());

        if i == n - 1 {
            inp.result = fnv1a(s.as_bytes());
        }
    }
}

/// push_str with itoa of each line of each file, as std_append_lines.
#[no_mangle]
pub unsafe extern "C" fn rust_append_lines(inp: *mut Inputs, n: usize) {
    file_loop(inp, n, |s, inp, j, k| push_c_line(s, inp, j, k));
}

/// write! of each line of each file, as std_printf_lines.
#[no_mangle]
pub unsafe extern "C" fn rust_printf_lines(inp: *mut Inputs, n: usize) {
    file_loop(inp, n, |s, inp, j, k| write_c_line(s, inp, j, k));
}

/// The io works' buffer: 64 KiB, io_test.cove's WRITE_BUFFER, as large on every side.
const WRITE_BUFFER: usize = 65536;

/// Where item k's number texts start, and its diagnostic line: foreign.h's LINE_TEXT_STRIDE and DIAGNOSTIC_STRIDE.
const LINE_TEXT_STRIDE: usize = 8;
const DIAGNOSTIC_STRIDE: usize = 96;

/// Item k's text at `texts` + k * stride, of length lengths[k].
unsafe fn text_of<'a>(texts: *const u8, lengths: *const usize, stride: usize, k: usize) -> &'a [u8] {
    slice::from_raw_parts(texts.add(k * stride), *lengths.add(k))
}

/// A BufWriter of WRITE_BUFFER bytes over the file at in.sink, created or truncated.
unsafe fn open_sink(inp: &Inputs) -> BufWriter<File> {
    let path = CStr::from_ptr(inp.sink).to_str().expect("a UTF-8 path");

    BufWriter::with_capacity(WRITE_BUFFER, File::create(path).expect("the sink opens"))
}

/// Each line of item i % number_count for i below n, by `write` to a BufWriter over in.sink, then a flush; the
/// bytes written.
unsafe fn write_loop(inp: *mut Inputs, n: usize, write: impl Fn(&mut BufWriter<File>, &Inputs, usize)) {
    let inp = &mut *inp;
    let mut out = open_sink(inp);
    let mut written: u64 = 0;

    for i in 0..n {
        let k = i % inp.number_count;
        write(&mut out, inp, k);
        written += *inp.diagnostic_lengths.add(k) as u64 + 1;
    }

    out.flush().expect("the sink takes every byte");
    inp.result = written;
}

/// write_all of each of the eight pieces of each line, as std_pieces_writer.
#[no_mangle]
pub unsafe extern "C" fn rust_pieces_bufwriter(inp: *mut Inputs, n: usize) {
    write_loop(inp, n, |out, inp, k| {
        let (key, _, _) = item(inp, k);
        let _ = out.write_all(path_of(inp).as_bytes());
        let _ = out.write_all(b":");
        let _ = out.write_all(text_of(inp.line_texts, inp.line_text_lengths, LINE_TEXT_STRIDE, k));
        let _ = out.write_all(b":");
        let _ = out.write_all(text_of(inp.column_texts, inp.column_text_lengths, LINE_TEXT_STRIDE, k));
        let _ = out.write_all(b": error: unknown name '");
        let _ = out.write_all(key.as_bytes());
        let _ = out.write_all(b"'\n");
    });
}

/// write_all of each line, then of its newline, as std_lines_writer.
#[no_mangle]
pub unsafe extern "C" fn rust_lines_bufwriter(inp: *mut Inputs, n: usize) {
    write_loop(inp, n, |out, inp, k| {
        let _ = out.write_all(text_of(inp.diagnostics, inp.diagnostic_lengths, DIAGNOSTIC_STRIDE, k));
        let _ = out.write_all(b"\n");
    });
}

/// write! of each line, as std_format_writer.
#[no_mangle]
pub unsafe extern "C" fn rust_format_bufwriter(inp: *mut Inputs, n: usize) {
    write_loop(inp, n, |out, inp, k| {
        let (key, line, column) = item(inp, k);
        let _ = write!(out, "{}:{}:{}: error: unknown name '{}'\n", path_of(inp), line, column, key);
    });
}

/// The arena works' capacity: 1 MiB, std's arena's GUARD_SIZE, as large as std's and the C contender's.
const ARENA_SIZE: usize = 1 << 20;

/// The nodes of a chain, freed by one reset, as arena_test.cove's CHAIN.
const CHAIN: usize = 1024;

/// arena_test.cove's 16-byte list node.
#[repr(C)]
struct Node {
    next: *const Node,
    value: u64,
}

thread_local! {
    /// The one Bump every arena loop reuses, as the Cove and C loops reuse theirs, so that no loop pays for its chunk.
    static BUMP: RefCell<Bump> = RefCell::new(Bump::with_capacity(ARENA_SIZE));
}

/// Bump::alloc of n linked nodes, reset every CHAIN nodes, as std_nodes.
#[no_mangle]
pub unsafe extern "C" fn rust_arena_nodes(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = BUMP.with_borrow_mut(|bump| {
        let mut prev: *const Node = ptr::null();
        let mut sum = 0u64;

        for i in 0..n {
            let node: *const Node = bump.alloc(Node { next: prev, value: i as u64 });
            keep(node);
            prev = node;

            if i % CHAIN == CHAIN - 1 {
                sum += (*(*prev).next).value;
                prev = ptr::null();
                bump.reset();
            }
        }

        bump.reset();
        sum
    });
}

/// Bump::alloc_str of each identifier, reset after each pass, as std_copy.
#[no_mangle]
pub unsafe extern "C" fn rust_arena_copy(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;

    inp.result = BUMP.with_borrow_mut(|bump| {
        let mut sum = 0u64;
        let mut k = 0usize;

        for _ in 0..n {
            let key = str::from_utf8_unchecked(slice::from_raw_parts(*inp.keys.add(k), *inp.key_lengths.add(k)));
            let copy = bump.alloc_str(key);
            sum += *copy.as_bytes().get_unchecked(0) as u64;
            keep(copy.as_ptr());
            k += 1;

            if k == inp.key_count {
                k = 0;
                bump.reset();
            }
        }

        bump.reset();
        sum
    });
}

/// in.fs_dir joined with a name, as a path for std::fs.
unsafe fn fs_path(inp: &Inputs, name: &str) -> std::path::PathBuf {
    std::path::Path::new(CStr::from_ptr(inp.fs_dir).to_str().unwrap_unchecked()).join(name)
}

/// std::fs::read of in.fs_dir's `file`, n times; the bytes read.
#[no_mangle]
pub unsafe extern "C" fn rust_read_file(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let path = fs_path(inp, "file");
    let mut total: u64 = 0;

    for _ in 0..n {
        let bytes = std::fs::read(&path).expect("the file reads");
        keep(bytes.as_ptr());
        total += bytes.len() as u64;
    }

    inp.result = total;
}

/// read_dir of in.fs_dir's `list`, with each entry's file_type, n times; the regular files seen.
#[no_mangle]
pub unsafe extern "C" fn rust_list_read_dir(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let path = fs_path(inp, "list");
    let mut files: u64 = 0;

    for _ in 0..n {
        for entry in std::fs::read_dir(&path).expect("the directory opens") {
            let entry = entry.expect("the directory reads");
            keep(&entry);
            files += entry.file_type().expect("the kind is known").is_file() as u64;
        }
    }

    inp.result = files;
}

/// Command::status of /bin/true, which starts it and waits, n times; the children that exited with 0.
#[no_mangle]
pub unsafe extern "C" fn rust_command_status(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut succeeded: u64 = 0;

    for _ in 0..n {
        let status = std::process::Command::new("/bin/true").status().expect("/bin/true starts");
        succeeded += status.success() as u64;
    }

    inp.result = succeeded;
}

/// std::sync::Mutex's lock, an add and the guard's drop, n times in one thread; the counter.
#[no_mangle]
pub unsafe extern "C" fn rust_mutex_lock(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let lock = std::sync::Mutex::new(0u64);

    for _ in 0..n {
        *lock.lock().expect("the mutex is not poisoned") += 1;
    }

    inp.result = lock.into_inner().expect("the mutex is not poisoned");
}

/// Four scoped threads sharing n adds under one std::sync::Mutex: n / 4 each, the first n % 4 one more; the counter.
#[no_mangle]
pub unsafe extern "C" fn rust_mutex_lock_4(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let lock = std::sync::Mutex::new(0u64);

    std::thread::scope(|s| {
        for k in 0..4 {
            let steps = n / 4 + (k < n % 4) as usize;
            let lock = &lock;

            s.spawn(move || {
                for _ in 0..steps {
                    *lock.lock().expect("the mutex is not poisoned") += 1;
                }
            });
        }
    });

    inp.result = lock.into_inner().expect("the mutex is not poisoned");
}

/// std::thread::spawn of a thread that gives 1, which join returns and the loop adds, n times; the counter.
#[no_mangle]
pub unsafe extern "C" fn rust_spawn_join(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut count: u64 = 0;

    for _ in 0..n {
        count += std::thread::spawn(|| 1u64).join().expect("the thread does not panic");
    }

    inp.result = count;
}

/// SmallRng's next_u64 into random_words, n times, from a generator seeded once per call; the last word.
#[no_mangle]
pub unsafe extern "C" fn rust_random_bits(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let words = slice::from_raw_parts_mut(inp.random_words, inp.random_count);
    let mut rng = SmallRng::seed_from_u64(RANDOM_SEED);

    for _ in 0..n {
        for w in words.iter_mut() {
            *w = rng.next_u64();
        }

        keep(words.as_ptr());
    }

    inp.result = words[words.len() - 1];
}

/// random_range below RANDOM_BOUND into random_words, n times, as rust_random_bits.
#[no_mangle]
pub unsafe extern "C" fn rust_random_below(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let words = slice::from_raw_parts_mut(inp.random_words, inp.random_count);
    let mut rng = SmallRng::seed_from_u64(RANDOM_SEED);

    for _ in 0..n {
        for w in words.iter_mut() {
            *w = rng.random_range(0..RANDOM_BOUND);
        }

        keep(words.as_ptr());
    }

    inp.result = words[words.len() - 1];
}

/// random::<f64> into random_fractions, n times, as rust_random_bits; the last fraction's bits.
#[no_mangle]
pub unsafe extern "C" fn rust_random_fraction(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let fractions = slice::from_raw_parts_mut(inp.random_fractions, inp.random_count);
    let mut rng = SmallRng::seed_from_u64(RANDOM_SEED);

    for _ in 0..n {
        for f in fractions.iter_mut() {
            *f = rng.random::<f64>();
        }

        keep(fractions.as_ptr());
    }

    inp.result = fractions[fractions.len() - 1].to_bits();
}

/// shuffle of a copy of ints' first random_count into random_ints, n times, as rust_random_bits; the last int.
#[no_mangle]
pub unsafe extern "C" fn rust_random_shuffle(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let source = slice::from_raw_parts(inp.ints, inp.random_count);
    let ints = slice::from_raw_parts_mut(inp.random_ints, inp.random_count);
    let mut rng = SmallRng::seed_from_u64(RANDOM_SEED);

    for _ in 0..n {
        ints.copy_from_slice(source);
        ints.shuffle(&mut rng);
        keep(ints.as_ptr());
    }

    inp.result = ints[ints.len() - 1] as u64;
}

/// fill_bytes of random_words' random_count * 8 bytes, n times, as rust_random_bits; the last word.
#[no_mangle]
pub unsafe extern "C" fn rust_random_fill(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let bytes = slice::from_raw_parts_mut(inp.random_words as *mut u8, inp.random_count * 8);
    let mut rng = SmallRng::seed_from_u64(RANDOM_SEED);

    for _ in 0..n {
        rng.fill_bytes(bytes);
        keep(bytes.as_ptr());
    }

    inp.result = *inp.random_words.add(inp.random_count - 1);
}

/// Runs n iterations of pass, one over every input, keeping the math works' inputs and outputs in each; the answer is
/// math_count, the outputs those of the last iteration.
unsafe fn each_pass(inp: *mut Inputs, n: usize, mut pass: impl FnMut(&Inputs)) {
    for _ in 0..n {
        let i = &*inp;
        keep(i.math_out);
        keep(i.math_out_d);
        keep(i.matrices);
        keep(i.matrices_d);
        keep(i.affine);
        keep(i.affine_d);
        keep(i.quats);
        keep(i.quats_d);
        keep(i.points);
        keep(i.points_d);
        keep(i.angles);
        keep(i.angles_d);
        keep(i.packed_points);
        keep(i.packed_points_d);
        pass(i);
    }

    (*inp).result = (*inp).math_count as u64;
}

/// Runs n iterations of body for every k below math_count.
unsafe fn each_math(inp: *mut Inputs, n: usize, mut body: impl FnMut(&Inputs, usize)) {
    each_pass(inp, n, |i| {
        for k in 0..i.math_count {
            body(i, k);
        }
    });
}

/// Runs n iterations of `out[k] = body(&items[k])` for every k below math_count, over slices, as Rust code over two
/// arrays is written, so LLVM may compute several items at once.
unsafe fn each_item<I, O>(inp: *mut Inputs, n: usize, items: *const I, out: *mut O, body: impl Fn(&I) -> O) {
    each_pass(inp, n, |i| {
        let items = std::slice::from_raw_parts(items, i.math_count);
        let out = std::slice::from_raw_parts_mut(out, i.math_count);

        for (r, item) in out.iter_mut().zip(items) {
            *r = body(item);
        }
    });
}

/// glam's loops of the math works for one element type, in a module of their own: its scalar, glam's types for it, how
/// a four-lane vector becomes a 3-vector, glam's camera module for it, Inputs' fields of it, then the loops' names in
/// the order of foreign.h. A 3-vector goes out as three lanes of a four-lane item. The last three loops are whole-array
/// works', one of which reads its 3-vectors packed, as glam's type of three lanes.
macro_rules! math_loops {
    ($t:ty, $mat4:ty, $vec4:ty, $vec3:ty, $quat:ty, $mat3:ty, $affine:ty, $to3:expr, $camera:ident,
     $matrices:ident, $affine_in:ident, $quats:ident, $points:ident, $angles:ident, $out:ident,
     $product:ident, $transform:ident, $inverse:ident, $inverse_affine:ident, $transpose:ident, $determinant:ident,
     $mat3_inverse:ident, $quat_product:ident, $quat_rotate:ident, $quat_to_mat4:ident, $quat_slerp:ident,
     $normalize:ident, $cross:ident, $rotation:ident, $look_at:ident, $perspective:ident, $packed3:ty,
     $packed_points:ident, $transform_all:ident, $transform_matrices:ident, $affine_all:ident) => {
        use super::*;

        /// Matrix k of a field of 4×4 matrices.
        unsafe fn matrix_at(p: *const $t, k: usize) -> $mat4 {
            *(p as *const $mat4).add(k)
        }

        /// The products of the first math_count matrices with the next math_count.
        #[no_mangle]
        pub unsafe extern "C" fn $product(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = matrix_at(i.$matrices, k) * matrix_at(i.$matrices, i.math_count + k);
                *(i.$out as *mut $mat4).add(k) = r;
            });
        }

        /// The first matrix times every point.
        #[no_mangle]
        pub unsafe extern "C" fn $transform(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = matrix_at(i.$matrices, 0) * *(i.$points as *const $vec4).add(k);
                *(i.$out as *mut $vec4).add(k) = r;
            });
        }

        /// The inverse of each of the first math_count matrices.
        #[no_mangle]
        pub unsafe extern "C" fn $inverse(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| *(i.$out as *mut $mat4).add(k) = matrix_at(i.$matrices, k).inverse());
        }

        /// The inverse of each affine matrix, through glam's affine type.
        #[no_mangle]
        pub unsafe extern "C" fn $inverse_affine(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let a = <$affine>::from_mat4(matrix_at(i.$affine_in, k)).inverse();
                *(i.$out as *mut $mat4).add(k) = <$mat4>::from(a);
            });
        }

        /// The transpose of each matrix.
        #[no_mangle]
        pub unsafe extern "C" fn $transpose(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| *(i.$out as *mut $mat4).add(k) = matrix_at(i.$matrices, k).transpose());
        }

        /// The determinant of each matrix.
        #[no_mangle]
        pub unsafe extern "C" fn $determinant(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| *i.$out.add(k) = matrix_at(i.$matrices, k).determinant());
        }

        /// The inverse of each matrix's upper left 3×3, stored as nine packed elements.
        #[no_mangle]
        pub unsafe extern "C" fn $mat3_inverse(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = <$mat3>::from_mat4(matrix_at(i.$matrices, k)).inverse().to_cols_array();
                ptr::copy_nonoverlapping(r.as_ptr(), i.$out.add(9 * k), 9);
            });
        }

        /// Quaternion k of a field of quaternions, (x, y, z, w).
        unsafe fn quat_at(p: *const $t, k: usize) -> $quat {
            <$quat>::from_vec4(*(p as *const $vec4).add(k))
        }

        /// Point k's (x, y, z).
        unsafe fn point_at(p: *const $t, k: usize) -> $vec3 {
            let to3: fn($vec4) -> $vec3 = $to3;

            to3(*(p as *const $vec4).add(k))
        }

        /// Stores a 3-vector as item k of out, a stride of four lanes.
        unsafe fn put3(out: *mut $t, k: usize, v: $vec3) {
            *out.add(4 * k) = v.x;
            *out.add(4 * k + 1) = v.y;
            *out.add(4 * k + 2) = v.z;
        }

        /// The products of the first math_count quaternions with the next math_count.
        #[no_mangle]
        pub unsafe extern "C" fn $quat_product(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = quat_at(i.$quats, k) * quat_at(i.$quats, i.math_count + k);
                *(i.$out as *mut $vec4).add(k) = <$vec4>::from(r);
            });
        }

        /// Each quaternion's rotation of each point.
        #[no_mangle]
        pub unsafe extern "C" fn $quat_rotate(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| put3(i.$out, k, quat_at(i.$quats, k) * point_at(i.$points, k)));
        }

        /// Each quaternion's rotation matrix.
        #[no_mangle]
        pub unsafe extern "C" fn $quat_to_mat4(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| *(i.$out as *mut $mat4).add(k) = <$mat4>::from_quat(quat_at(i.$quats, k)));
        }

        /// The slerp 0.3 of the way from each of the first math_count quaternions to its partner.
        #[no_mangle]
        pub unsafe extern "C" fn $quat_slerp(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = quat_at(i.$quats, k).slerp(quat_at(i.$quats, i.math_count + k), 0.3);
                *(i.$out as *mut $vec4).add(k) = <$vec4>::from(r);
            });
        }

        /// Each point's (x, y, z) normalized.
        #[no_mangle]
        pub unsafe extern "C" fn $normalize(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| put3(i.$out, k, point_at(i.$points, k).normalize()));
        }

        /// The cross product of each point with the point as far from the end.
        #[no_mangle]
        pub unsafe extern "C" fn $cross(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                put3(i.$out, k, point_at(i.$points, k).cross(point_at(i.$points, i.math_count - 1 - k)))
            });
        }

        /// The rotation by each angle about each point's (x, y, z), a unit axis.
        #[no_mangle]
        pub unsafe extern "C" fn $rotation(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let axis = point_at(i.$points, k).into();
                *(i.$out as *mut $mat4).add(k) = <$mat4>::from_axis_angle(axis, *i.$angles.add(k));
            });
        }

        /// A right-handed view from 5 times each point toward the point as far from the end, y up.
        #[no_mangle]
        pub unsafe extern "C" fn $look_at(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let eye = (point_at(i.$points, k) * 5.0).into();
                let center = point_at(i.$points, i.math_count - 1 - k).into();
                let r = glam::$camera::rh::view::look_at_mat4(eye, center, <$vec4>::Y.truncate());
                *(i.$out as *mut $mat4).add(k) = r;
            });
        }

        /// A right-handed perspective with depth 0 to 1 for each angle as the field of view, 16:9, from 0.1 to 100.
        #[no_mangle]
        pub unsafe extern "C" fn $perspective(inp: *mut Inputs, n: usize) {
            each_math(inp, n, |i, k| {
                let r = glam::$camera::rh::proj::directx::perspective(*i.$angles.add(k), 16.0 / 9.0, 0.1, 100.0);
                *(i.$out as *mut $mat4).add(k) = r;
            });
        }

        /// The first matrix times every point, over arrays of four-lane vectors.
        #[no_mangle]
        pub unsafe extern "C" fn $transform_all(inp: *mut Inputs, n: usize) {
            let m = matrix_at((*inp).$matrices, 0);

            each_item(inp, n, (*inp).$points as *const $vec4, (*inp).$out as *mut $vec4, |p| m * *p);
        }

        /// The first matrix times every affine one.
        #[no_mangle]
        pub unsafe extern "C" fn $transform_matrices(inp: *mut Inputs, n: usize) {
            let m = matrix_at((*inp).$matrices, 0);

            each_item(inp, n, (*inp).$affine_in as *const $mat4, (*inp).$out as *mut $mat4, |a| m * *a);
        }

        /// The matrix that scales by each point, rotates by each quaternion and translates by each point.
        #[no_mangle]
        pub unsafe extern "C" fn $affine_all(inp: *mut Inputs, n: usize) {
            each_pass(inp, n, |i| {
                let points = std::slice::from_raw_parts(i.$packed_points as *const $packed3, i.math_count);
                let quats = std::slice::from_raw_parts(i.$quats as *const $quat, i.math_count);
                let out = std::slice::from_raw_parts_mut(i.$out as *mut $mat4, i.math_count);

                for ((r, p), q) in out.iter_mut().zip(points).zip(quats) {
                    *r = <$mat4>::from_scale_rotation_translation(*p, *q, *p);
                }
            });
        }
    };
}

/// glam's loops of the whole-array works over one of its 3-vector types, each over arrays of that type with a matrix
/// copied to a local first: the types, the method for a point, Inputs' fields, then the loops' names.
macro_rules! array_loops {
    ($vec3:ty, $mat3:ty, $mat4:ty, $point:ident, $points:ident, $affine_in:ident, $out:ident,
     $normalize_all:ident, $length_all:ident, $transform_points:ident, $transform_all:ident) => {
        use super::*;

        /// Each point normalized.
        #[no_mangle]
        pub unsafe extern "C" fn $normalize_all(inp: *mut Inputs, n: usize) {
            each_item(inp, n, (*inp).$points as *const $vec3, (*inp).$out as *mut $vec3, |p| p.normalize());
        }

        /// Each point's length.
        #[no_mangle]
        pub unsafe extern "C" fn $length_all(inp: *mut Inputs, n: usize) {
            each_item(inp, n, (*inp).$points as *const $vec3, (*inp).$out, |p| p.length());
        }

        /// The first affine matrix times every point.
        #[no_mangle]
        pub unsafe extern "C" fn $transform_points(inp: *mut Inputs, n: usize) {
            let m = *((*inp).$affine_in as *const $mat4);

            each_item(inp, n, (*inp).$points as *const $vec3, (*inp).$out as *mut $vec3, |p| m.$point(*p));
        }

        /// The first affine matrix's upper left 3×3 times every point.
        #[no_mangle]
        pub unsafe extern "C" fn $transform_all(inp: *mut Inputs, n: usize) {
            let m = <$mat3>::from_mat4(*((*inp).$affine_in as *const $mat4));

            each_item(inp, n, (*inp).$points as *const $vec3, (*inp).$out as *mut $vec3, |p| m * *p);
        }
    };
}

/// glam's float loops.
mod math_f32 {
    math_loops!(f32, Mat4, Vec4, Vec3A, Quat, Mat3A, Affine3A, Vec3A::from_vec4, camera, matrices, affine, quats,
                points, angles, math_out, rust_math_mat4_product, rust_math_mat4_transform, rust_math_mat4_inverse,
                rust_math_mat4_inverse_affine, rust_math_mat4_transpose, rust_math_mat4_determinant,
                rust_math_mat3_inverse, rust_math_quat_product, rust_math_quat_rotate, rust_math_quat_to_mat4,
                rust_math_quat_slerp, rust_math_vec3_normalize, rust_math_vec3_cross, rust_math_rotation,
                rust_math_look_at, rust_math_perspective, Vec3, packed_points, rust_math_mat4_transform_all,
                rust_math_mat4_transform_matrices, rust_math_mat4_affine_all);
}

/// glam's double loops.
mod math_f64 {
    math_loops!(f64, DMat4, DVec4, DVec3, DQuat, DMat3, DAffine3, DVec4::truncate, dcamera, matrices_d, affine_d,
                quats_d, points_d, angles_d, math_out_d, rust_math_mat4_product_d, rust_math_mat4_transform_d,
                rust_math_mat4_inverse_d, rust_math_mat4_inverse_affine_d, rust_math_mat4_transpose_d,
                rust_math_mat4_determinant_d, rust_math_mat3_inverse_d, rust_math_quat_product_d,
                rust_math_quat_rotate_d, rust_math_quat_to_mat4_d, rust_math_quat_slerp_d, rust_math_vec3_normalize_d,
                rust_math_vec3_cross_d, rust_math_rotation_d, rust_math_look_at_d, rust_math_perspective_d, DVec3,
                packed_points_d, rust_math_mat4_transform_all_d, rust_math_mat4_transform_matrices_d,
                rust_math_mat4_affine_all_d);
}

/// glam's whole-array loops over Vec3, three floats.
mod arrays_vec3 {
    array_loops!(Vec3, Mat3, Mat4, transform_point3, packed_points, affine, math_out, rust_math_vec3_normalize_all,
                 rust_math_vec3_length_all, rust_math_vec3_transform_point, rust_math_vec3_transform_all);
}

/// glam's whole-array loops over Vec3A, three floats in a four-lane vector.
mod arrays_vec3a {
    array_loops!(Vec3A, Mat3A, Mat4, transform_point3a, points, affine, math_out, rust_math_vec3a_normalize_all,
                 rust_math_vec3a_length_all, rust_math_vec3a_transform_point, rust_math_vec3a_transform_all);
}

/// glam's whole-array loops over DVec3, three doubles.
mod arrays_dvec3 {
    array_loops!(DVec3, DMat3, DMat4, transform_point3, packed_points_d, affine_d, math_out_d,
                 rust_math_vec3_normalize_all_d, rust_math_vec3_length_all_d, rust_math_vec3_transform_point_d,
                 rust_math_vec3_transform_all_d);
}

/// serde_json's from_slice of in.text into a Value and its drop, n times; the items or members of the last root.
#[no_mangle]
pub unsafe extern "C" fn rust_json_parse(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        let text = slice::from_raw_parts(inp.text, inp.text_len);
        let root: serde_json::Value = serde_json::from_slice(text).unwrap();
        len = match &root {
            serde_json::Value::Array(items) => items.len(),
            serde_json::Value::Object(members) => members.len(),
            _ => 0,
        };
        keep(&len);
    }

    inp.result = len as u64;
}

/// foreign.h's JSON_VALUE, which each value adds to a sums loop's result.
const JSON_VALUE: u64 = 0x9E3779B97F4A7C15;

/// Adds what foreign.h's sums loops count of a value, and of all in it, to in.
fn add_json_sums(inp: &mut Inputs, value: &serde_json::Value) {
    inp.result = inp.result.wrapping_add(JSON_VALUE);

    match value {
        serde_json::Value::Number(number) => {
            inp.result = inp.result.wrapping_add(number.as_f64().unwrap().to_bits());
        }
        serde_json::Value::String(text) => inp.out_len += text.len(),
        serde_json::Value::Array(items) => items.iter().for_each(|item| add_json_sums(inp, item)),
        serde_json::Value::Object(members) => {
            for (key, member) in members {
                inp.out_len += key.len();
                add_json_sums(inp, member);
            }
        }
        _ => {}
    }
}

/// The sums of the document that serde_json reads (foreign.h).
#[no_mangle]
pub unsafe extern "C" fn rust_json_sums(inp: *mut Inputs, _n: usize) {
    let inp = &mut *inp;
    let root: serde_json::Value = serde_json::from_slice(slice::from_raw_parts(inp.text, inp.text_len)).unwrap();
    inp.result = 0;
    inp.out_len = 0;
    add_json_sums(inp, &root);
}

/// foreign.h's CSV_ROW, which each row adds to a CSV read loop's result.
const CSV_ROW: u64 = 1 << 32;

/// foreign.h's CSV_NUMBERS: the first of the two columns that the CSV numbers work sums.
const CSV_NUMBERS: usize = 5;

/// The csv crate's reader of in.text: no header, and rows of any length, as std's reader is asked to read them.
unsafe fn csv_reader(inp: &Inputs) -> csv::Reader<&[u8]> {
    csv::ReaderBuilder::new()
        .has_headers(false)
        .flexible(true)
        .from_reader(slice::from_raw_parts(inp.text, inp.text_len))
}

/// Every row of in.text into one ByteRecord, n times; the counts and bytes foreign.h says.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_read(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut counts = 0;
    let mut bytes = 0;

    for _ in 0..n {
        let mut reader = csv_reader(inp);
        let mut record = csv::ByteRecord::new();
        counts = 0;
        bytes = 0;

        while reader.read_byte_record(&mut record).unwrap() {
            counts += CSV_ROW + record.len() as u64;
            bytes += record.iter().map(|field| field.len()).sum::<usize>();
        }

        keep(&bytes);
    }

    inp.result = counts;
    inp.out_len = bytes;
}

/// The sum of two columns of numbers of in.text, n times.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_numbers(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut sum = 0.0;

    for _ in 0..n {
        let mut reader = csv_reader(inp);
        let mut record = csv::ByteRecord::new();
        reader.read_byte_record(&mut record).unwrap(); // the header
        sum = 0.0;

        while reader.read_byte_record(&mut record).unwrap() {
            for column in CSV_NUMBERS..CSV_NUMBERS + 2 {
                sum += std::str::from_utf8(&record[column]).unwrap().parse::<f64>().unwrap();
            }
        }

        keep(&sum);
    }

    inp.result = sum.to_bits();
}

/// The rows of a CSV text, and where rust_csv_write writes them.
pub struct CsvRows {
    records: Vec<csv::ByteRecord>,
    written: Vec<u8>,
}

/// The rows of in.text for rust_csv_write.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_new(inp: *const Inputs) -> *mut CsvRows {
    let inp = &*inp;
    let records = csv_reader(inp).byte_records().map(|record| record.unwrap()).collect();

    Box::into_raw(Box::new(CsvRows { records, written: Vec::with_capacity(2 * inp.text_len) }))
}

/// write_byte_record of each row at in.map into its cleared Vec, n times; the bytes of the last text.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_write(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let rows = &mut *(inp.map as *mut CsvRows);

    for _ in 0..n {
        let mut out = std::mem::take(&mut rows.written);
        out.clear();
        let mut writer = csv::WriterBuilder::new().flexible(true).from_writer(out);

        for record in &rows.records {
            writer.write_byte_record(record).unwrap();
        }

        rows.written = writer.into_inner().unwrap();
        keep(rows.written.as_ptr());
    }

    inp.result = rows.written.len() as u64;
}

/// The last text that rust_csv_write wrote.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_written(rows: *const CsvRows) -> *const u8 { (*rows).written.as_ptr() }

/// Frees what rust_csv_new gave.
#[no_mangle]
pub unsafe extern "C" fn rust_csv_free(rows: *mut CsvRows) { drop(Box::from_raw(rows)); }

/// The toml crate's parse of in.text into a Table and its drop, n times; the members of the last root.
#[no_mangle]
pub unsafe extern "C" fn rust_toml_parse(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut len = 0;

    for _ in 0..n {
        let text = str::from_utf8(slice::from_raw_parts(inp.text, inp.text_len)).unwrap();
        let root: toml::Table = text.parse().unwrap();
        len = root.len();
        keep(&len);
    }

    inp.result = len as u64;
}

/// Adds what foreign.h's TOML sums loops count of a table, and of all in it, to inp.
fn add_toml_table(inp: &mut Inputs, table: &toml::Table) {
    inp.result += 1;

    for (key, value) in table {
        inp.out_len += key.len();
        add_toml_sums(inp, value);
    }
}

/// Adds what foreign.h's TOML sums loops count of a value, and of all in it, to inp.
fn add_toml_sums(inp: &mut Inputs, value: &toml::Value) {
    match value {
        toml::Value::Table(table) => add_toml_table(inp, table),
        toml::Value::Array(items) => {
            inp.result += 1;
            items.iter().for_each(|item| add_toml_sums(inp, item));
        }
        toml::Value::String(text) => {
            inp.result += 1;
            inp.out_len += text.len();
        }
        _ => inp.result += 1,
    }
}

/// The sums of the document that the toml crate reads (foreign.h).
#[no_mangle]
pub unsafe extern "C" fn rust_toml_sums(inp: *mut Inputs, _n: usize) {
    let inp = &mut *inp;
    let text = str::from_utf8(slice::from_raw_parts(inp.text, inp.text_len)).unwrap();
    let root: toml::Table = text.parse().unwrap();
    inp.result = 0;
    inp.out_len = 0;
    add_toml_table(inp, &root);
}

/// foreign.h's XML_ELEMENT.
const XML_ELEMENT: u64 = 1 << 32;

/// The document at in.text.
unsafe fn xml_text(inp: &Inputs) -> &'static str {
    str::from_utf8(slice::from_raw_parts(inp.text, inp.text_len)).unwrap()
}

/// quick-xml's events of in.text, and each start tag's attributes, n times; the last counts.
#[no_mangle]
pub unsafe extern "C" fn rust_xml_read(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut items = 0;

    for _ in 0..n {
        let mut reader = quick_xml::Reader::from_str(xml_text(inp));
        items = 0;

        loop {
            match reader.read_event().unwrap() {
                Event::Start(tag) | Event::Empty(tag) => {
                    items += XML_ELEMENT;

                    for attribute in tag.attributes().with_checks(false) {
                        keep(&attribute.unwrap());
                        items += 1;
                    }
                }
                Event::Eof => break,
                _ => {}
            }
        }

        keep(&items);
    }

    inp.result = items;
}

/// quick-xml's events of in.text alone, n times; the last count of elements.
#[no_mangle]
pub unsafe extern "C" fn rust_xml_events(inp: *mut Inputs, n: usize) {
    let inp = &mut *inp;
    let mut elements = 0;

    for _ in 0..n {
        let mut reader = quick_xml::Reader::from_str(xml_text(inp));
        elements = 0;

        loop {
            match reader.read_event().unwrap() {
                Event::Start(_) | Event::Empty(_) => elements += 1,
                Event::Eof => break,
                _ => {}
            }
        }

        keep(&elements);
    }

    inp.result = elements;
}

/// The sums of the document that quick-xml reads (foreign.h).
#[no_mangle]
pub unsafe extern "C" fn rust_xml_sums(inp: *mut Inputs, _n: usize) {
    let inp = &mut *inp;
    let mut reader = quick_xml::Reader::from_str(xml_text(inp));
    let mut depth = 0;
    inp.result = 0;
    inp.out_len = 0;

    loop {
        let event = reader.read_event().unwrap();

        match &event {
            Event::Start(tag) | Event::Empty(tag) => {
                depth += matches!(event, Event::Start(_)) as usize;
                inp.result += XML_ELEMENT;

                for attribute in tag.attributes() {
                    inp.result += 1;
                    inp.out_len += attribute.unwrap().normalized_value(XmlVersion::Explicit1_0).unwrap().len();
                }
            }
            Event::End(_) => depth -= 1,
            Event::Text(text) if depth > 0 => inp.out_len += text.xml10_content().unwrap().len(),
            Event::CData(text) => inp.out_len += text.xml10_content().unwrap().len(),
            Event::GeneralRef(name) => {
                inp.out_len += match name.resolve_char_ref().unwrap() {
                    Some(c) => c.len_utf8(),
                    None => resolve_predefined_entity(&name.decode().unwrap()).unwrap().len(),
                };
            }
            Event::Eof => break,
            _ => {}
        }
    }
}

/// The items' message, as prost-build would write it for messages_test.cove's schema.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Catalog {
    #[prost(message, repeated, tag = "1")]
    items: Vec<Item>,
}

/// An item, foreign.h's ProtobufItem.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Item {
    #[prost(int32, tag = "1")]
    id: i32,
    #[prost(string, tag = "2")]
    name: String,
    #[prost(double, tag = "3")]
    price: f64,
    #[prost(int32, repeated, tag = "4")]
    tags: Vec<i32>,
    #[prost(bool, tag = "5")]
    in_stock: bool,
    #[prost(int64, tag = "6")]
    updated: i64,
}

/// A map tile.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Tile {
    #[prost(message, repeated, tag = "3")]
    layers: Vec<Layer>,
}

/// A layer of a map tile.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Layer {
    #[prost(uint32, required, tag = "15")]
    version: u32,
    #[prost(string, required, tag = "1")]
    name: String,
    #[prost(message, repeated, tag = "2")]
    features: Vec<Feature>,
    #[prost(string, repeated, tag = "3")]
    keys: Vec<String>,
    #[prost(message, repeated, tag = "4")]
    values: Vec<Value>,
    #[prost(uint32, optional, tag = "5")]
    extent: Option<u32>,
}

/// A feature of a map tile, whose type is an enum's number.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Feature {
    #[prost(uint64, optional, tag = "1")]
    id: Option<u64>,
    #[prost(uint32, repeated, tag = "2")]
    tags: Vec<u32>,
    #[prost(int32, optional, tag = "3")]
    r#type: Option<i32>,
    #[prost(uint32, repeated, tag = "4")]
    geometry: Vec<u32>,
}

/// A value of a map tile, one field of several types.
#[derive(Clone, PartialEq, prost::Message)]
pub struct Value {
    #[prost(string, optional, tag = "1")]
    string_value: Option<String>,
    #[prost(float, optional, tag = "2")]
    float_value: Option<f32>,
    #[prost(double, optional, tag = "3")]
    double_value: Option<f64>,
    #[prost(int64, optional, tag = "4")]
    int_value: Option<i64>,
    #[prost(uint64, optional, tag = "5")]
    uint_value: Option<u64>,
    #[prost(sint64, optional, tag = "6")]
    sint_value: Option<i64>,
    #[prost(bool, optional, tag = "7")]
    bool_value: Option<bool>,
}

/// What the encode loops write, of which one is in use, and where.
#[derive(Default)]
pub struct Messages {
    items: Catalog,
    tile: Tile,
    written: Vec<u8>,
}

/// The message at in.text, which must be right.
unsafe fn decode_message<M: prost::Message + Default>(inp: &Inputs) -> M {
    M::decode(slice::from_raw_parts(inp.text as *const u8, inp.text_len)).unwrap()
}

/// The map of the encode loops, with the message at in.text.
#[no_mangle]
pub unsafe extern "C" fn rust_messages_new(inp: *const Inputs, is_tile: bool) -> *mut Messages {
    let mut messages = Messages::default();

    if is_tile {
        messages.tile = decode_message(&*inp);
    } else {
        messages.items = decode_message(&*inp);
    }

    Box::into_raw(Box::new(messages))
}

/// Frees what rust_messages_new gave.
#[no_mangle]
pub unsafe extern "C" fn rust_messages_free(messages: *mut Messages) { drop(Box::from_raw(messages)); }

/// Decodes the message at in.text and drops it, n times.
unsafe fn decode_times<M: prost::Message + Default>(inp: &mut Inputs, n: usize) {
    for _ in 0..n {
        keep(&decode_message::<M>(inp));
    }

    inp.result = 1;
}

/// Encodes a message into a cleared Vec, which keeps its memory, n times; the bytes of the last text.
fn encode_times<M: prost::Message>(written: &mut Vec<u8>, message: &M, n: usize) -> u64 {
    for _ in 0..n {
        written.clear();
        message.encode(written).unwrap();
        keep(written.as_ptr());
    }

    written.len() as u64
}

/// prost's decoding of the items.
#[no_mangle]
pub unsafe extern "C" fn rust_items_decode(inp: *mut Inputs, n: usize) { decode_times::<Catalog>(&mut *inp, n); }

/// prost's decoding of the map tile.
#[no_mangle]
pub unsafe extern "C" fn rust_tile_decode(inp: *mut Inputs, n: usize) { decode_times::<Tile>(&mut *inp, n); }

/// prost's encoding of the items.
#[no_mangle]
pub unsafe extern "C" fn rust_items_encode(inp: *mut Inputs, n: usize) {
    let messages = &mut *((*inp).map as *mut Messages);
    (*inp).result = encode_times(&mut messages.written, &messages.items, n);
}

/// prost's encoding of the map tile.
#[no_mangle]
pub unsafe extern "C" fn rust_tile_encode(inp: *mut Inputs, n: usize) {
    let messages = &mut *((*inp).map as *mut Messages);
    (*inp).result = encode_times(&mut messages.written, &messages.tile, n);
}

/// The last text that an encode loop wrote.
#[no_mangle]
pub unsafe extern "C" fn rust_messages_written(messages: *const Messages) -> *const u8 { (*messages).written.as_ptr() }

/// The size of Inputs, which must be foreign.h's.
#[no_mangle]
pub extern "C" fn rust_inputs_size() -> usize { std::mem::size_of::<Inputs>() }
