// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

//! The Zig contenders of the comparisons with std (docs/performance.md): one loop per work, declared in
//! source/foreign.h, each running n iterations of a function of Zig's standard library and writing its last answer
//! into the Inputs it is given. ReleaseFast removes every safety check, bounds, overflow and `unreachable` alike, in
//! the loops and in Zig's standard library, which is compiled from source with them. Each loop reads its slices from
//! Inputs in every iteration, after keep, as the Cove, C++ and Rust loops read their fields, so the compiler cannot move
//! a length test out of the loop on any side.

const std = @import("std");

/// The allocator of Zig's maps: the C library's malloc, which std's maps and every other contender's use.
const c_allocator = std.heap.c_allocator;

/// The room for a formatting loop's last text: fmt::BUFFER_SIZE, as foreign.h's `out`.
const OUT_SIZE: usize = 32;

/// foreign.h's HeapRecord: a heap work's record of 32 bytes, ordered by key alone.
const HeapRecord = extern struct {
    key: i64,
    payload: [3]u64,
};

/// What every loop reads: foreign.h's `Inputs`, field by field, in the same order and with the same types.
const Inputs = extern struct {
    ints: [*c]const i32,
    sorted: [*c]i32,
    int_count: usize,
    records: [*c]const HeapRecord,
    popped: [*c]HeapRecord,
    integers: [*c]const i64,
    doubles: [*c]const f64,
    number_count: usize,
    integer_texts: [*c]const u8,
    integer_lengths: [*c]const usize,
    double_texts: [*c]const u8,
    double_lengths: [*c]const usize,
    text_stride: usize,
    times: [*c]const i64,
    time_texts: [*c]const u8,
    time_lengths: [*c]const usize,
    keys: [*c]const [*c]const u8,
    key_lengths: [*c]const usize,
    key_count: usize,
    numbers: [*c]const u64,
    path: [*c]const u8,
    path_len: usize,
    lines: [*c]const i32,
    columns: [*c]const i32,
    line_texts: [*c]const u8,
    line_text_lengths: [*c]const usize,
    column_texts: [*c]const u8,
    column_text_lengths: [*c]const usize,
    diagnostics: [*c]const u8,
    diagnostic_lengths: [*c]const usize,
    sink: [*c]const u8,
    fs_dir: [*c]const u8,
    bytes: [*c]const u8,
    indexes: [*c]const u32,
    index_count: usize,
    bit_a: [*c]const u64,
    bit_b: [*c]const u64,
    bit_sparse: [*c]const u64,
    bit_indices: [*c]const u32,
    bit_count: usize,
    element_indexes: [*c]const u32,
    element_index_count: usize,
    element_count: usize,
    wide: [*c]const u64,
    wide_count: usize,
    matrices: [*c]const f32,
    affine: [*c]const f32,
    rigid: [*c]const f32,
    quats: [*c]const f32,
    points: [*c]const f32,
    angles: [*c]const f32,
    packed_points: [*c]const f32,
    matrices_d: [*c]const f64,
    affine_d: [*c]const f64,
    rigid_d: [*c]const f64,
    quats_d: [*c]const f64,
    points_d: [*c]const f64,
    angles_d: [*c]const f64,
    packed_points_d: [*c]const f64,
    math_count: usize,
    math_out: [*c]f32,
    math_out_d: [*c]f64,
    random_words: [*c]u64,
    random_fractions: [*c]f64,
    random_ints: [*c]i32,
    random_count: usize,
    encoded: [*c]u8,
    byte_count: usize,
    text: [*c]const u8,
    text_len: usize,
    needle: [*c]const u8,
    needle_len: usize,
    key_base: usize,
    map: ?*anyopaque,
    list_len: usize,
    chunk_len: usize,
    heap_size: usize,
    deque_len: usize,
    sequence: ?*anyopaque,
    result: u64,
    out: [OUT_SIZE]u8,
    out_len: usize,
};

/// Where keep stores its pointer, as std::bench's sink.
var sink: ?*const anyopaque = null;

/// What std::bench::keep does: the compiler assumes that what `p` points to is read and changed here. Zig has no
/// fence builtin; the empty `asm` with a memory clobber does what the signal fence does.
inline fn keep(p: anytype) void {
    @as(*volatile ?*const anyopaque, &sink).* = @ptrCast(p);
    asm volatile ("" ::: .{ .memory = true });
}

/// mem.sortUnstable, pdqsort, of a copy of in.ints, n times; the last copy stays sorted in in.sorted.
export fn zig_sort(in: *Inputs, n: usize) void {
    for (0..n) |_| {
        const sorted = in.sorted[0..in.int_count];
        @memcpy(sorted, in.ints[0..in.int_count]);
        std.mem.sortUnstable(i32, sorted, {}, std.sort.asc(i32));
        keep(sorted.ptr);
    }
}

/// mem.sortUnstable of a copy of in.ints, descending by sort.desc's comparator, n times, as zig_sort.
export fn zig_sort_by(in: *Inputs, n: usize) void {
    for (0..n) |_| {
        const sorted = in.sorted[0..in.int_count];
        @memcpy(sorted, in.ints[0..in.int_count]);
        std.mem.sortUnstable(i32, sorted, {}, std.sort.desc(i32));
        keep(sorted.ptr);
    }
}

/// mem.sort, the stable block sort after WikiSort, of a copy of in.ints, n times, as zig_sort.
export fn zig_stable_sort(in: *Inputs, n: usize) void {
    for (0..n) |_| {
        const sorted = in.sorted[0..in.int_count];
        @memcpy(sorted, in.ints[0..in.int_count]);
        std.mem.sort(i32, sorted, {}, std.sort.asc(i32));
        keep(sorted.ptr);
    }
}

/// The keys, all 2 * key_count of them, and a StringHashMap of the first key_count, key i mapped to i.
const ZigMap = struct {
    keys: [][]const u8,
    map: std.StringHashMap(u32),
};

/// A ZigMap of in's keys, allocated with c_allocator.
export fn zig_map_new(in: *const Inputs) ?*anyopaque {
    const keys = c_allocator.alloc([]const u8, 2 * in.key_count) catch @panic("out of memory");

    for (keys, 0..) |*key, i| {
        key.* = in.keys[i][0..in.key_lengths[i]];
    }

    var map = std.StringHashMap(u32).init(c_allocator);

    for (keys[0..in.key_count], 0..) |key, i| {
        map.put(key, @intCast(i)) catch @panic("out of memory");
    }

    const m = c_allocator.create(ZigMap) catch @panic("out of memory");
    m.* = .{ .keys = keys, .map = map };

    return m;
}

/// Frees a map of zig_map_new.
export fn zig_map_free(map: ?*anyopaque) void {
    const m: *ZigMap = @ptrCast(@alignCast(map));
    m.map.deinit();
    c_allocator.free(m.keys);
    c_allocator.destroy(m);
}

/// getPtr of key key_base + i % key_count for each i below n in in's map, a ZigMap; the last value, or maxInt(u64).
export fn zig_map_get(in: *Inputs, n: usize) void {
    const m: *const ZigMap = @ptrCast(@alignCast(in.map));
    var found: ?*u32 = null;

    for (0..n) |i| {
        found = m.map.getPtr(m.keys[in.key_base + i % in.key_count]);
        keep(found);
    }

    in.result = if (found) |value| value.* else std.math.maxInt(u64);
}

/// n times, the sum of the values of in's map, a ZigMap, through valueIterator; the last sum.
export fn zig_map_walk(in: *Inputs, n: usize) void {
    const m: *const ZigMap = @ptrCast(@alignCast(in.map));
    var sum: u64 = 0;

    for (0..n) |_| {
        keep(m);
        sum = 0;
        var it = m.map.valueIterator();

        while (it.next()) |value| {
            sum += value.*;
        }

        keep(&sum);
    }

    in.result = sum;
}

/// n times, a new AutoArrayHashMapUnmanaged of numbers[k] to k for every k below key_count, with no reserve, then
/// its count.
export fn zig_map_put(in: *Inputs, n: usize) void {
    var len: usize = 0;

    for (0..n) |_| {
        keep(in.numbers);
        const numbers = in.numbers[0..in.key_count];
        var m: std.AutoArrayHashMapUnmanaged(u64, u64) = .empty;

        for (numbers, 0..) |number, k| {
            m.put(c_allocator, number, k) catch @panic("out of memory");
        }

        len = m.count();
        keep(&len);
        m.deinit(c_allocator);
    }

    in.result = len;
}

/// The entries an ordered map's range work reads from each key it starts at: foreign.h's ORDERED_RANGE.
const ORDERED_RANGE: usize = 16;

/// The ordered map of the u64 works: Zig's Treap, a balanced search tree whose nodes the caller allocates.
const WideTreap = std.Treap(u64, std.math.order);

/// A node of a WideTreap with its value, allocated with c_allocator.
const WideItem = struct {
    node: WideTreap.Node,
    value: u64,
};

/// The value of the WideItem that holds `node`.
fn wideValue(node: *WideTreap.Node) *u64 {
    const item: *WideItem = @fieldParentPtr("node", node);

    return &item.value;
}

/// Adds `key` with `value` to `treap` when it is not there, in a WideItem from c_allocator.
fn widePut(treap: *WideTreap, key: u64, value: u64) void {
    var entry = treap.getEntryFor(key);

    if (entry.node) |node| {
        wideValue(node).* = value;
    } else {
        const item = c_allocator.create(WideItem) catch @panic("out of memory");
        item.value = value;
        entry.set(&item.node);
    }
}

/// Frees `node` and every node under it, each the field `node` of an `Item` from c_allocator.
fn freeItems(comptime Item: type, node: anytype) void {
    const n = node orelse return;
    freeItems(Item, n.children[0]);
    freeItems(Item, n.children[1]);
    c_allocator.destroy(@as(*Item, @fieldParentPtr("node", n)));
}

/// A WideTreap of in's wide keys, wide[k] mapped to k for every k below wide_count.
export fn zig_ordered_new(in: *const Inputs) ?*anyopaque {
    const treap = c_allocator.create(WideTreap) catch @panic("out of memory");
    treap.* = .{};

    for (in.wide[0..in.wide_count], 0..) |key, k| {
        widePut(treap, key, k);
    }

    return treap;
}

/// Frees a treap of zig_ordered_new.
export fn zig_ordered_free(map: ?*anyopaque) void {
    const treap: *WideTreap = @ptrCast(@alignCast(map));
    freeItems(WideItem, treap.root);
    c_allocator.destroy(treap);
}

/// n times, a new WideTreap of wide[k] to k for every k below wide_count, then its node count.
export fn zig_ordered_put(in: *Inputs, n: usize) void {
    var len: usize = 0;

    for (0..n) |_| {
        keep(in.wide);
        var treap: WideTreap = .{};
        len = 0;

        for (in.wide[0..in.wide_count], 0..) |key, k| {
            var entry = treap.getEntryFor(key);

            if (entry.node == null) {
                const item = c_allocator.create(WideItem) catch @panic("out of memory");
                item.value = k;
                entry.set(&item.node);
                len += 1;
            }
        }

        keep(&len);
        freeItems(WideItem, treap.root);
    }

    in.result = len;
}

/// getEntryFor of wide key key_base + i % wide_count for each i below n in in's map, a WideTreap; the last value, or
/// maxInt(u64).
export fn zig_ordered_get(in: *Inputs, n: usize) void {
    const treap: *WideTreap = @ptrCast(@alignCast(in.map));
    var found: ?*u64 = null;

    for (0..n) |i| {
        const entry = treap.getEntryFor(in.wide[in.key_base + i % in.wide_count]);
        found = if (entry.node) |node| wideValue(node) else null;
        keep(found);
    }

    in.result = if (found) |value| value.* else std.math.maxInt(u64);
}

/// n times, the sum of the values of in's map, a WideTreap, in key order through inorderIterator; the last sum.
export fn zig_ordered_walk(in: *Inputs, n: usize) void {
    const treap: *WideTreap = @ptrCast(@alignCast(in.map));
    var sum: u64 = 0;

    for (0..n) |_| {
        keep(treap);
        sum = 0;
        var it = treap.inorderIterator();

        while (it.next()) |node| {
            sum += wideValue(node).*;
        }

        keep(&sum);
    }

    in.result = sum;
}

/// For each i below n, the first node of in's map, a WideTreap, not less than wide key wide_count + i % wide_count, a
/// key in no map, and the values of up to ORDERED_RANGE nodes from there through next(); the sum of them all. A Treap
/// has no lower bound: getEntryFor's miss ends under the key's predecessor or successor, and next() of the
/// predecessor is the successor.
export fn zig_ordered_range(in: *Inputs, n: usize) void {
    const treap: *WideTreap = @ptrCast(@alignCast(in.map));
    var sum: u64 = 0;

    for (0..n) |i| {
        const key = in.wide[in.wide_count + i % in.wide_count];
        const entry = treap.getEntryFor(key);
        var node: ?*WideTreap.Node = entry.node orelse if (entry.context.inserted_under) |under|
            (if (key < under.key) under else under.next())
        else
            null;
        var k: usize = 0;

        while (k < ORDERED_RANGE) : (k += 1) {
            const current = node orelse break;
            sum += wideValue(current).*;
            node = current.next();
        }

        keep(&sum);
    }

    in.result = sum;
}

/// Orders two identifiers by their bytes, a prefix first, as std's Str does.
fn orderBytes(a: []const u8, b: []const u8) std.math.Order {
    return std.mem.order(u8, a, b);
}

/// The ordered map of the identifier work: a Treap of byte strings.
const StrTreap = std.Treap([]const u8, orderBytes);

/// A node of a StrTreap with its value, allocated with c_allocator.
const StrItem = struct {
    node: StrTreap.Node,
    value: u32,
};

/// The identifiers, all 2 * key_count of them, and a StrTreap of the first key_count, key i mapped to i.
const ZigOrderedStr = struct {
    keys: [][]const u8,
    treap: StrTreap,
};

/// A ZigOrderedStr of in's identifiers, allocated with c_allocator.
export fn zig_ordered_str_new(in: *const Inputs) ?*anyopaque {
    const keys = c_allocator.alloc([]const u8, 2 * in.key_count) catch @panic("out of memory");

    for (keys, 0..) |*key, i| {
        key.* = in.keys[i][0..in.key_lengths[i]];
    }

    const m = c_allocator.create(ZigOrderedStr) catch @panic("out of memory");
    m.* = .{ .keys = keys, .treap = .{} };

    for (keys[0..in.key_count], 0..) |key, i| {
        var entry = m.treap.getEntryFor(key);
        const item = c_allocator.create(StrItem) catch @panic("out of memory");
        item.value = @intCast(i);
        entry.set(&item.node);
    }

    return m;
}

/// Frees a map of zig_ordered_str_new.
export fn zig_ordered_str_free(map: ?*anyopaque) void {
    const m: *ZigOrderedStr = @ptrCast(@alignCast(map));
    freeItems(StrItem, m.treap.root);
    c_allocator.free(m.keys);
    c_allocator.destroy(m);
}

/// getEntryFor of key key_base + i % key_count for each i below n in in's map, a ZigOrderedStr; the last value, or
/// maxInt(u64).
export fn zig_ordered_get_str(in: *Inputs, n: usize) void {
    const m: *ZigOrderedStr = @ptrCast(@alignCast(in.map));
    var found: ?*u32 = null;

    for (0..n) |i| {
        const entry = m.treap.getEntryFor(m.keys[in.key_base + i % in.key_count]);
        found = if (entry.node) |node| &@as(*StrItem, @fieldParentPtr("node", node)).value else null;
        keep(found);
    }

    in.result = if (found) |value| value.* else std.math.maxInt(u64);
}

/// Copies text, a formatter's last text, into in.out.
fn setOut(in: *Inputs, text: []const u8) void {
    @memcpy(in.out[0..text.len], text);
    in.out_len = text.len;
}

/// fmt.printInt of integers[i % number_count], base 10, into in.out for each i below n.
export fn zig_format_int(in: *Inputs, n: usize) void {
    var len: usize = 0;

    for (0..n) |i| {
        len = std.fmt.printInt(&in.out, in.integers[i % in.number_count], 10, .lower, .{});
        keep(&in.out);
        keep(&len);
    }

    in.out_len = len;
}

/// fmt.float.render's shortest text of doubles[i % number_count] for each i below n; the last text goes into in.out.
/// render needs min_buffer_size bytes whatever the value, more than in.out holds.
export fn zig_format_double(in: *Inputs, n: usize) void {
    var buffer: [std.fmt.float.min_buffer_size]u8 = undefined;
    var text: []const u8 = "";

    for (0..n) |i| {
        text = std.fmt.float.render(&buffer, in.doubles[i % in.number_count], .{}) catch unreachable;
        keep(text.ptr);
        keep(&text.len);
    }

    setOut(in, text);
}

/// fmt.parseInt of integer_texts' text i % number_count, base 10, for each i below n; the last value as bits.
export fn zig_parse_int(in: *Inputs, n: usize) void {
    var value: std.fmt.ParseIntError!i64 = 0;

    for (0..n) |i| {
        const k = i % in.number_count;
        value = std.fmt.parseInt(i64, in.integer_texts[k * in.text_stride ..][0..in.integer_lengths[k]], 10);
        keep(&value);
    }

    in.result = @bitCast(value catch unreachable);
}

/// fmt.parseFloat of double_texts' text i % number_count for each i below n; the last value's bits.
export fn zig_parse_double(in: *Inputs, n: usize) void {
    var value: std.fmt.ParseFloatError!f64 = 0;

    for (0..n) |i| {
        const k = i % in.number_count;
        value = std.fmt.parseFloat(f64, in.double_texts[k * in.text_stride ..][0..in.double_lengths[k]]);
        keep(&value);
    }

    in.result = @bitCast(value catch unreachable);
}

/// hash.XxHash3 of in.byte_count bytes with seed 0, n times; the last hash.
export fn zig_hash_xxh3(in: *Inputs, n: usize) void {
    var h: u64 = 0;

    for (0..n) |_| {
        keep(in.bytes);
        h = std.hash.XxHash3.hash(0, in.bytes[0..in.byte_count]);
        keep(&h);
    }

    in.result = h;
}

/// hash.Wyhash with seed 0, as zig_hash_xxh3.
export fn zig_hash_wyhash(in: *Inputs, n: usize) void {
    var h: u64 = 0;

    for (0..n) |_| {
        keep(in.bytes);
        h = std.hash.Wyhash.hash(0, in.bytes[0..in.byte_count]);
        keep(&h);
    }

    in.result = h;
}

/// SipHash64(1, 3) of in.byte_count bytes with the zero key, as std's siphash13 and Rust's DefaultHasher::new, n
/// times; the last hash.
export fn zig_hash_sip(in: *Inputs, n: usize) void {
    const zero_key: [16]u8 = @splat(0);
    var h: u64 = 0;

    for (0..n) |_| {
        keep(in.bytes);
        h = std.crypto.auth.siphash.SipHash64(1, 3).toInt(in.bytes[0..in.byte_count], &zero_key);
        keep(&h);
    }

    in.result = h;
}

/// hash.Crc32 of in.byte_count bytes, n times; the last CRC.
export fn zig_crc32(in: *Inputs, n: usize) void {
    var crc: u32 = 0;

    for (0..n) |_| {
        keep(in.bytes);
        crc = std.hash.Crc32.hash(in.bytes[0..in.byte_count]);
        keep(&crc);
    }

    in.result = crc;
}

/// unicode.utf8ValidateSlice of in.text, n times; 1 if the last found it valid, else 0.
export fn zig_validate(in: *Inputs, n: usize) void {
    var ok = false;

    for (0..n) |_| {
        keep(in.text);
        ok = std.unicode.utf8ValidateSlice(in.text[0..in.text_len]);
        keep(&ok);
    }

    in.result = @intFromBool(ok);
}

/// unicode.utf8CountCodepoints of in.text, which is valid UTF-8, n times; the last count.
export fn zig_count(in: *Inputs, n: usize) void {
    var points: usize = 0;

    for (0..n) |_| {
        keep(in.text);
        points = std.unicode.utf8CountCodepoints(in.text[0..in.text_len]) catch unreachable;
        keep(&points);
    }

    in.result = points;
}

/// mem.find of in.needle in in.text, n times; the last index, or maxInt(u64) for none.
export fn zig_find(in: *Inputs, n: usize) void {
    var at: ?usize = null;

    for (0..n) |_| {
        keep(in.text);
        at = std.mem.find(u8, in.text[0..in.text_len], in.needle[0..in.needle_len]);
        keep(&at);
    }

    in.result = at orelse std.math.maxInt(u64);
}

/// mem.findLast, as zig_find.
export fn zig_rfind(in: *Inputs, n: usize) void {
    var at: ?usize = null;

    for (0..n) |_| {
        keep(in.text);
        at = std.mem.findLast(u8, in.text[0..in.text_len], in.needle[0..in.needle_len]);
        keep(&at);
    }

    in.result = at orelse std.math.maxInt(u64);
}

/// mem.findAny of in.needle's bytes, as zig_find.
export fn zig_find_any(in: *Inputs, n: usize) void {
    var at: ?usize = null;

    for (0..n) |_| {
        keep(in.text);
        at = std.mem.findAny(u8, in.text[0..in.text_len], in.needle[0..in.needle_len]);
        keep(&at);
    }

    in.result = at orelse std.math.maxInt(u64);
}

/// fmt.hexToBytes of in.text into in.encoded, n times; the bytes written, 0 on failure.
export fn zig_from_hex(in: *Inputs, n: usize) void {
    var len: usize = 0;

    for (0..n) |_| {
        keep(in.text);
        const bytes = std.fmt.hexToBytes(in.encoded[0 .. in.text_len / 2], in.text[0..in.text_len]);
        len = if (bytes) |b| b.len else |_| 0;
        keep(in.encoded);
    }

    in.result = len;
}

/// base64.standard.Encoder of in.text into in.encoded, n times; the characters written.
export fn zig_to_base64(in: *Inputs, n: usize) void {
    const encoder = std.base64.standard.Encoder;
    var len: usize = 0;

    for (0..n) |_| {
        keep(in.text);
        len = encoder.encode(in.encoded[0..encoder.calcSize(in.text_len)], in.text[0..in.text_len]).len;
        keep(in.encoded);
    }

    in.result = len;
}

/// base64.standard.Decoder of in.text into in.encoded, n times; the bytes written, 0 on failure.
export fn zig_from_base64(in: *Inputs, n: usize) void {
    const decoder = std.base64.standard.Decoder;
    var len: usize = 0;

    for (0..n) |_| {
        keep(in.text);
        const text = in.text[0..in.text_len];
        len = decoder.calcSizeForSlice(text) catch 0;
        decoder.decode(in.encoded[0..len], text) catch {
            len = 0;
        };
        keep(in.encoded);
    }

    in.result = len;
}

/// Uri.percentDecodeBackwards of in.text into the end of in.encoded's first in.text_len bytes, n times; the bytes
/// written, moved to in.encoded's start after the last.
export fn zig_from_url(in: *Inputs, n: usize) void {
    var bytes: []u8 = in.encoded[0..0];

    for (0..n) |_| {
        keep(in.text);
        bytes = std.Uri.percentDecodeBackwards(in.encoded[0..in.text_len], in.text[0..in.text_len]);
        keep(in.encoded);
    }

    std.mem.copyForwards(u8, in.encoded[0..bytes.len], bytes);
    in.result = bytes.len;
}

/// The lines of a generated file in the builder works, as builder_test.cove's FILE_LINES.
const FILE_LINES: usize = 1000;

/// The 64-bit FNV-1a hash of `bytes`, a builder loop's answer, as builder_test.cove's.
fn fnv1a(bytes: []const u8) u64 {
    var h: u64 = 0xcbf29ce484222325;

    for (bytes) |b| {
        h ^= b;
        h *%= 0x100000001b3;
    }

    return h;
}

/// Item k's identifier.
fn keyOf(in: *const Inputs, k: usize) []const u8 {
    return in.keys[k][0..in.key_lengths[k]];
}

/// The longest decimal text of an i32, `-2147483648`.
const INT_TEXT: usize = 11;

/// The bytes of a diagnostic line besides its path and key: 27 of text and two numbers.
const LINE_EXTRA: usize = 27 + 2 * INT_TEXT;

/// The bytes of a generated line besides its key: 39 of text and three numbers.
const C_LINE_EXTRA: usize = 39 + 3 * INT_TEXT;

/// Appends `bytes` to `list` within its capacity, which the caller reserved.
fn put(list: *std.ArrayList(u8), bytes: []const u8) void {
    list.appendSliceBounded(bytes) catch @panic("the line outgrew its capacity");
}

/// Appends the decimal text of `value` to `list`, written by fmt.printInt straight into its spare capacity, as put.
fn putInt(list: *std.ArrayList(u8), value: i32) void {
    if (list.unusedCapacitySlice().len < INT_TEXT) @panic("the line outgrew its capacity");

    list.items.len += std.fmt.printInt(list.unusedCapacitySlice(), value, 10, .lower, .{});
}

/// The line of item k, `path:line:column: error: unknown name 'key'\n`, by eight appends to `list`, as
/// builder_test.cove's append_line.
fn putLine(list: *std.ArrayList(u8), in: *const Inputs, k: usize) void {
    put(list, in.path[0..in.path_len]);
    put(list, ":");
    putInt(list, in.lines[k]);
    put(list, ":");
    putInt(list, in.columns[k]);
    put(list, ": error: unknown name '");
    put(list, keyOf(in, k));
    put(list, "'\n");
}

/// Line j of a generated file, of item k, `    struct m__key cove_vj__ = m__make(line, column);\n`, to `list`,
/// as builder_test.cove's append_c_line.
fn putCLine(list: *std.ArrayList(u8), in: *const Inputs, j: usize, k: usize) void {
    put(list, "    struct m__");
    put(list, keyOf(in, k));
    put(list, " cove_v");
    putInt(list, @intCast(j));
    put(list, "__ = m__make(");
    putInt(list, in.lines[k]);
    put(list, ", ");
    putInt(list, in.columns[k]);
    put(list, ");\n");
}

/// The line of item i % number_count for each i below n, by appends to one ArrayList(u8) cleared per line, its
/// capacity reserved once per line, as std_append_line; the last line's hash.
export fn zig_append_line(in: *Inputs, n: usize) void {
    var list: std.ArrayList(u8) = .empty;
    defer list.deinit(c_allocator);

    for (0..n) |i| {
        const k = i % in.number_count;
        list.clearRetainingCapacity();
        list.ensureUnusedCapacity(c_allocator, in.path_len + in.key_lengths[k] + LINE_EXTRA) catch {
            @panic("out of memory");
        };
        putLine(&list, in, k);
        keep(list.items.ptr);
    }

    in.result = fnv1a(list.items);
}

/// The same lines by appends, each to a fresh ArrayList(u8) over a stack array (initBuffer), as std_fresh_line; the
/// last line's hash.
export fn zig_fresh_line(in: *Inputs, n: usize) void {
    for (0..n) |i| {
        var buffer: [256]u8 = undefined;
        var list = std.ArrayList(u8).initBuffer(&buffer);
        putLine(&list, in, i % in.number_count);
        keep(list.items.ptr);

        if (i == n - 1) {
            in.result = fnv1a(list.items);
        }
    }
}

/// n files of FILE_LINES lines by appends, each into a fresh ArrayList(u8), its capacity reserved once per line, as
/// std_append_lines.
export fn zig_append_lines(in: *Inputs, n: usize) void {
    for (0..n) |i| {
        var list: std.ArrayList(u8) = .empty;
        defer list.deinit(c_allocator);

        for (0..FILE_LINES) |j| {
            const k = (i + j) % in.number_count;
            list.ensureUnusedCapacity(c_allocator, in.key_lengths[k] + C_LINE_EXTRA) catch @panic("out of memory");
            putCLine(&list, in, j, k);
        }

        keep(list.items.ptr);

        if (i == n - 1) {
            in.result = fnv1a(list.items);
        }
    }
}

/// ArrayList(u8).print of the line of item i % number_count, `path:line:column: error: unknown name 'key'\n`, for
/// each i below n, into one list cleared per line, as std_printf_line; the last line's hash.
export fn zig_print_line(in: *Inputs, n: usize) void {
    var list: std.ArrayList(u8) = .empty;
    defer list.deinit(c_allocator);

    for (0..n) |i| {
        const k = i % in.number_count;
        list.clearRetainingCapacity();
        list.print(c_allocator, "{s}:{d}:{d}: error: unknown name '{s}'\n", .{
            in.path[0..in.path_len], in.lines[k], in.columns[k], keyOf(in, k),
        }) catch @panic("out of memory");
        keep(list.items.ptr);
    }

    in.result = fnv1a(list.items);
}

/// ArrayList(u8).print of n files of FILE_LINES lines, file i's line j of item (i + j) % number_count,
/// `    struct m__key cove_vj__ = m__make(line, column);\n`, each into a fresh list, as std_printf_lines.
export fn zig_print_lines(in: *Inputs, n: usize) void {
    for (0..n) |i| {
        var list: std.ArrayList(u8) = .empty;
        defer list.deinit(c_allocator);

        for (0..FILE_LINES) |j| {
            const k = (i + j) % in.number_count;
            list.print(c_allocator, "    struct m__{s} cove_v{d}__ = m__make({d}, {d});\n", .{
                keyOf(in, k), j, in.lines[k], in.columns[k],
            }) catch @panic("out of memory");
        }

        keep(list.items.ptr);

        if (i == n - 1) {
            in.result = fnv1a(list.items);
        }
    }
}

/// The arena works' capacity: 1 MiB, std's arena's GUARD_SIZE, as large as std's and the C contender's.
const ARENA_SIZE: usize = 1 << 20;

/// The nodes of a chain, freed by one reset, as arena_test.cove's CHAIN.
const CHAIN: usize = 1024;

/// arena_test.cove's 16-byte list node.
const Node = extern struct {
    next: ?*const Node,
    value: u64,
};

/// The memory of the FixedBufferAllocator, so that no loop pays for allocating it.
var fixed_buffer: [ARENA_SIZE]u8 align(16) = undefined;

/// The FixedBufferAllocator every arena loop reuses.
var fixed = std.heap.FixedBufferAllocator.init(&fixed_buffer);

/// Frees everything fixed allocated.
fn resetFixed() void {
    fixed.reset();
}

/// Allocator.create of n linked nodes from `allocator`, freed by `reset` every CHAIN nodes, as std_nodes.
fn nodes(in: *Inputs, n: usize, allocator: std.mem.Allocator, comptime reset: fn () void) void {
    var prev: ?*const Node = null;
    var sum: u64 = 0;

    for (0..n) |i| {
        const node = allocator.create(Node) catch @panic("out of memory");
        node.* = .{ .next = prev, .value = i };
        keep(node);
        prev = node;

        if (i % CHAIN == CHAIN - 1) {
            sum += prev.?.next.?.value;
            prev = null;
            reset();
        }
    }

    reset();
    in.result = sum;
}

/// Allocator.dupe of each identifier into `allocator`, freed by `reset` after each pass, as std_copy.
fn copies(in: *Inputs, n: usize, allocator: std.mem.Allocator, comptime reset: fn () void) void {
    var sum: u64 = 0;
    var k: usize = 0;

    for (0..n) |_| {
        const copy = allocator.dupe(u8, keyOf(in, k)) catch @panic("out of memory");
        sum += copy[0];
        keep(copy.ptr);
        k += 1;

        if (k == in.key_count) {
            k = 0;
            reset();
        }
    }

    reset();
    in.result = sum;
}

/// FixedBufferAllocator's create of n linked nodes, as std_nodes.
export fn zig_arena_nodes_fixed(in: *Inputs, n: usize) void {
    nodes(in, n, fixed.allocator(), resetFixed);
}

/// FixedBufferAllocator's dupe of each identifier, as std_copy.
export fn zig_arena_copy_fixed(in: *Inputs, n: usize) void {
    copies(in, n, fixed.allocator(), resetFixed);
}

/// list_test.cove's checksum of items from start: the running value times 31 plus each int as u32, in order.
fn checksum(start: u64, items: []const i32) u64 {
    var h = start;

    for (items) |x| {
        h = h *% 31 +% @as(u32, @bitCast(x));
    }

    return h;
}

/// ArrayList(i32).insert of i at the middle of a list of the first list_len of in.ints, then orderedRemove there, n
/// times; the checksum of the list, started from the sum of the removed ints, each as u32.
export fn zig_list_insert_remove(in: *Inputs, n: usize) void {
    var list: std.ArrayList(i32) = .empty;
    defer list.deinit(c_allocator);
    list.appendSlice(c_allocator, in.ints[0..in.list_len]) catch @panic("out of memory");
    var sum: u64 = 0;

    for (0..n) |i| {
        const k = list.items.len / 2;
        list.insert(c_allocator, k, @intCast(i)) catch @panic("out of memory");
        keep(list.items.ptr);
        sum += @as(u32, @bitCast(list.orderedRemove(k)));
        keep(list.items.ptr);
    }

    in.result = checksum(sum, list.items);
}

/// One ArrayList(i32) kept across iterations: each iteration clears it, keeping its capacity, and appends the first
/// list_len of in.ints with appendSlice, chunk_len at a time; the checksum of the last list, from 0.
export fn zig_list_extend(in: *Inputs, n: usize) void {
    var list: std.ArrayList(i32) = .empty;
    defer list.deinit(c_allocator);

    for (0..n) |_| {
        list.clearRetainingCapacity();
        var at: usize = 0;

        while (at < in.list_len) : (at += in.chunk_len) {
            list.appendSlice(c_allocator, in.ints[at .. at + in.chunk_len]) catch @panic("out of memory");
            keep(list.items.ptr);
        }
    }

    in.result = checksum(0, list.items);
}

/// heap_test.cove's Pair: a key and the value it carries, ordered by key alone.
const Pair = struct {
    key: u64,
    value: u64,
};

/// The keys raised in the hold works, heap_test.cove's KEY_MASK: a key and each raise in 0..65535.
const KEY_MASK: u64 = 0xFFFF;

/// The pops and pushes per pair held, heap_test.cove's HOLD_POPS.
const HOLD_POPS: usize = 10;

/// The order of two ints for PriorityQueue: .lt when `a` pops first, so the least int pops first.
fn intOrder(_: void, a: i32, b: i32) std.math.Order {
    return std.math.order(a, b);
}

/// The order of two values with a `key` for PriorityQueue, by key alone, the least key popping first.
fn keyOrder(comptime T: type) fn (void, T, T) std.math.Order {
    return struct {
        fn order(_: void, a: T, b: T) std.math.Order {
            return std.math.order(a.key, b.key);
        }
    }.order;
}

/// n times, a PriorityQueue(i32) with capacity int_count, every one of in.ints pushed, then each popped into
/// in.sorted; the middle popped int as u32.
export fn zig_heap_ints(in: *Inputs, n: usize) void {
    for (0..n) |_| {
        var q: std.PriorityQueue(i32, void, intOrder) = .empty;
        defer q.deinit(c_allocator);
        q.ensureTotalCapacityPrecise(c_allocator, in.int_count) catch @panic("out of memory");

        for (in.ints[0..in.int_count]) |x| {
            q.push(c_allocator, x) catch @panic("out of memory");
        }

        for (in.sorted[0..in.int_count]) |*out| {
            out.* = q.pop() orelse 0;
        }

        keep(in.sorted);
    }

    in.result = @as(u32, @bitCast(in.sorted[in.int_count / 2]));
}

/// zig_heap_ints with HeapRecord by key, in.records and in.popped; the middle popped key.
export fn zig_heap_records(in: *Inputs, n: usize) void {
    for (0..n) |_| {
        var q: std.PriorityQueue(HeapRecord, void, keyOrder(HeapRecord)) = .empty;
        defer q.deinit(c_allocator);
        q.ensureTotalCapacityPrecise(c_allocator, in.int_count) catch @panic("out of memory");

        for (in.records[0..in.int_count]) |r| {
            q.push(c_allocator, r) catch @panic("out of memory");
        }

        for (in.popped[0..in.int_count]) |*out| {
            out.* = q.pop() orelse .{ .key = 0, .payload = .{ 0, 0, 0 } };
        }

        keep(in.popped);
    }

    in.result = @bitCast(in.popped[in.int_count / 2].key);
}

/// n times, a PriorityQueue(Pair) with capacity heap_size + 1, the hold of heap_test.cove's std_heap_hold; the sum
/// of the keys popped.
export fn zig_heap_hold(in: *Inputs, n: usize) void {
    var sum: u64 = 0;

    for (0..n) |_| {
        var q: std.PriorityQueue(Pair, void, keyOrder(Pair)) = .empty;
        defer q.deinit(c_allocator);
        q.ensureTotalCapacityPrecise(c_allocator, in.heap_size + 1) catch @panic("out of memory");
        sum = 0;

        for (in.ints[0..in.heap_size], 0..) |x, k| {
            q.push(c_allocator, .{ .key = @as(u32, @bitCast(x)) & KEY_MASK, .value = k }) catch @panic("out of memory");
        }

        for (0..HOLD_POPS * in.heap_size) |k| {
            var p = q.pop() orelse break;
            sum += p.key;
            p.key += @as(u32, @bitCast(in.ints[k % in.int_count])) & KEY_MASK;
            q.push(c_allocator, p) catch @panic("out of memory");
        }

        keep(&sum);
    }

    in.result = sum;
}

/// From in.deque_len - 1 elements, pops the front n times, pushing two at the back while under in.deque_len.
export fn zig_deque_steady(in: *Inputs, n: usize) void {
    var q: std.Deque(i32) = .empty;
    defer q.deinit(c_allocator);
    var sum: u64 = 0;

    for (0..in.deque_len -| 1) |i| {
        q.pushBack(c_allocator, @intCast(i)) catch @panic("out of memory");
    }

    for (0..n) |_| {
        const x = q.popFront() orelse 0;
        sum += @as(u32, @bitCast(x));

        if (q.len < in.deque_len) {
            q.pushBack(c_allocator, x +% 1) catch @panic("out of memory");
            q.pushBack(c_allocator, x +% 2) catch @panic("out of memory");
        }
    }

    in.result = sum;
}

/// n times, a fresh Deque(i32) given in.deque_len pushes at the back, or at the front if `front`, of 0 and up; the
/// last deque's length plus its element at index len / 8, as u32.
fn dequePushes(in: *Inputs, n: usize, comptime front: bool) void {
    var answer: u64 = 0;

    for (0..n) |_| {
        var q: std.Deque(i32) = .empty;
        defer q.deinit(c_allocator);

        for (0..in.deque_len) |k| {
            if (front) {
                q.pushFront(c_allocator, @intCast(k)) catch @panic("out of memory");
            } else {
                q.pushBack(c_allocator, @intCast(k)) catch @panic("out of memory");
            }
        }

        keep(&q);
        answer = @as(u32, @bitCast(@as(i32, @intCast(q.len)) +% q.at(q.len / 8)));
    }

    in.result = answer;
}

/// dequePushes at the back.
export fn zig_deque_push_back(in: *Inputs, n: usize) void {
    dequePushes(in, n, false);
}

/// dequePushes at the front.
export fn zig_deque_push_front(in: *Inputs, n: usize) void {
    dequePushes(in, n, true);
}

/// A Deque(i32) of in.deque_len / 2 rounds of a push of i at the back and of -i at the front, then n reads at
/// in.indexes; the sum of the elements read, each as u32.
export fn zig_deque_reads(in: *Inputs, n: usize) void {
    var q: std.Deque(i32) = .empty;
    defer q.deinit(c_allocator);

    for (0..in.deque_len / 2) |k| {
        const x: i32 = @intCast(k);
        q.pushBack(c_allocator, x) catch @panic("out of memory");
        q.pushFront(c_allocator, -x) catch @panic("out of memory");
    }

    var sum: u64 = 0;

    for (0..n) |i| {
        sum += @as(u32, @bitCast(q.at(in.indexes[i & (in.index_count - 1)])));
    }

    in.result = sum;
}

/// The bit set works' sets: two random halves, a sparse set, and the target of the writes, which starts as bits_a;
/// filled from the inputs' words by loadBits.
var bits_a: std.DynamicBitSet = undefined;
var bits_b: std.DynamicBitSet = undefined;
var bits_sparse: std.DynamicBitSet = undefined;
var bits_target: std.DynamicBitSet = undefined;

/// Whether loadBits has filled the sets.
var bits_loaded = false;

/// A DynamicBitSet of in.bit_count bits holding the set bits of the words at `words`, copied into its masks, which
/// are usize, 64 bits on every target bench-compare runs on.
fn bitsOf(in: *const Inputs, words: [*c]const u64) std.DynamicBitSet {
    var s = std.DynamicBitSet.initEmpty(c_allocator, in.bit_count) catch @panic("out of memory");
    const masks = in.bit_count / @bitSizeOf(std.DynamicBitSet.MaskInt);
    const from: [*]const std.DynamicBitSet.MaskInt = @ptrCast(words);
    @memcpy(s.unmanaged.masks[0..masks], from[0..masks]);
    return s;
}

/// Fills the sets from in's words on the first call.
fn loadBits(in: *const Inputs) void {
    if (bits_loaded) return;

    bits_a = bitsOf(in, in.bit_a);
    bits_b = bitsOf(in, in.bit_b);
    bits_sparse = bitsOf(in, in.bit_sparse);
    bits_target = bitsOf(in, in.bit_a);
    bits_loaded = true;
}

/// n times, every one of in.bit_indices set in the target; the answer is its count.
export fn zig_bits_insert(in: *Inputs, n: usize) void {
    loadBits(in);

    for (0..n) |_| {
        keep(&bits_target);

        for (0..in.bit_count) |k| {
            bits_target.set(in.bit_indices[k]);
        }
    }

    in.result = bits_target.count();
}

/// n times, a test of every one of in.bit_indices in bits_a by isSet; the answer is the last pass's hits.
export fn zig_bits_contains(in: *Inputs, n: usize) void {
    loadBits(in);
    var hits: u64 = 0;

    for (0..n) |_| {
        keep(&bits_a);
        hits = 0;

        for (0..in.bit_count) |k| {
            hits += @intFromBool(bits_a.isSet(in.bit_indices[k]));
        }
    }

    in.result = hits;
}

/// n times, bits_b's elements added to the target by setUnion; the answer is its count.
export fn zig_bits_union(in: *Inputs, n: usize) void {
    loadBits(in);

    for (0..n) |_| {
        keep(&bits_target);
        bits_target.setUnion(bits_b);
    }

    in.result = bits_target.count();
}

/// n times, bits_a's count, the answer.
export fn zig_bits_count(in: *Inputs, n: usize) void {
    loadBits(in);

    for (0..n) |_| {
        keep(&bits_a);
        in.result = bits_a.count();
    }
}

/// n times, the sum of the elements of `s` by its iterator; the answer is the sum.
fn bitsWalk(in: *Inputs, n: usize, s: *const std.DynamicBitSet) void {
    for (0..n) |_| {
        keep(s);
        var sum: u64 = 0;
        var it = s.iterator(.{});

        while (it.next()) |e| {
            sum += e;
        }

        in.result = sum;
    }
}

/// bitsWalk of the sparse set.
export fn zig_bits_walk_sparse(in: *Inputs, n: usize) void {
    loadBits(in);
    bitsWalk(in, n, &bits_sparse);
}

/// bitsWalk of bits_a, a random half.
export fn zig_bits_walk_dense(in: *Inputs, n: usize) void {
    loadBits(in);
    bitsWalk(in, n, &bits_a);
}

/// The io works' buffer: 64 KiB, io_test.cove's WRITE_BUFFER, as large on every side.
const WRITE_BUFFER: usize = 65536;

/// Where item k's number texts start, and its diagnostic line: foreign.h's LINE_TEXT_STRIDE and DIAGNOSTIC_STRIDE.
const LINE_TEXT_STRIDE: usize = 8;
const DIAGNOSTIC_STRIDE: usize = 96;

/// Item k's text at `texts` + k * stride, of length lengths[k].
fn textOf(texts: [*c]const u8, lengths: [*c]const usize, stride: usize, k: usize) []const u8 {
    return texts[k * stride ..][0..lengths[k]];
}

/// The buffer of the io loops' File.Writer, which they share, one at a time.
var write_buffer: [WRITE_BUFFER]u8 = undefined;

/// How a loop writes item k's line to a writer.
const WriteLine = fn (*std.Io.Writer, *const Inputs, usize) std.Io.Writer.Error!void;

/// Each line of item i % number_count for i below n, by `write` to a streaming File.Writer over write_buffer on the
/// file at in.sink, created or truncated, then a flush and a close; the bytes written. The `Io` is Zig's single
/// threaded one, as a program without an event loop of its own would take.
fn writeLoop(in: *Inputs, n: usize, comptime write: WriteLine) void {
    const io = std.Io.Threaded.global_single_threaded.io();
    const file = std.Io.Dir.cwd().createFile(io, std.mem.span(in.sink), .{}) catch @panic("the sink opens");
    defer file.close(io);
    var writer = file.writerStreaming(io, &write_buffer);
    var written: u64 = 0;

    for (0..n) |i| {
        const k = i % in.number_count;
        write(&writer.interface, in, k) catch @panic("the sink takes every byte");
        written += in.diagnostic_lengths[k] + 1;
    }

    writer.interface.flush() catch @panic("the sink takes every byte");
    in.result = written;
}

/// The eight pieces of item k's line, by writeAll and writeByte, as std_pieces_writer.
fn writePieces(w: *std.Io.Writer, in: *const Inputs, k: usize) std.Io.Writer.Error!void {
    try w.writeAll(in.path[0..in.path_len]);
    try w.writeByte(':');
    try w.writeAll(textOf(in.line_texts, in.line_text_lengths, LINE_TEXT_STRIDE, k));
    try w.writeByte(':');
    try w.writeAll(textOf(in.column_texts, in.column_text_lengths, LINE_TEXT_STRIDE, k));
    try w.writeAll(": error: unknown name '");
    try w.writeAll(keyOf(in, k));
    try w.writeAll("'\n");
}

/// Item k's line by writeAll, then its newline by writeByte, as std_lines_writer.
fn writeLine(w: *std.Io.Writer, in: *const Inputs, k: usize) std.Io.Writer.Error!void {
    try w.writeAll(textOf(in.diagnostics, in.diagnostic_lengths, DIAGNOSTIC_STRIDE, k));
    try w.writeByte('\n');
}

/// Item k's line by print, whose format is parsed at compile time, as std_format_writer.
fn printLine(w: *std.Io.Writer, in: *const Inputs, k: usize) std.Io.Writer.Error!void {
    try w.print("{s}:{d}:{d}: error: unknown name '{s}'\n", .{
        in.path[0..in.path_len], in.lines[k], in.columns[k], keyOf(in, k),
    });
}

/// File.Writer's writeAll and writeByte of each line's eight pieces, as std_pieces_writer.
export fn zig_pieces_writer(in: *Inputs, n: usize) void {
    writeLoop(in, n, writePieces);
}

/// File.Writer's writeAll of each line and writeByte of its newline, as std_lines_writer.
export fn zig_lines_writer(in: *Inputs, n: usize) void {
    writeLoop(in, n, writeLine);
}

/// File.Writer's print of each line, as std_format_writer.
export fn zig_format_writer(in: *Inputs, n: usize) void {
    writeLoop(in, n, printLine);
}

/// in.fs_dir joined with a name, null-terminated, in a buffer of the caller's.
fn fsPath(in: *const Inputs, name: []const u8, buffer: []u8) []const u8 {
    return std.fmt.bufPrint(buffer, "{s}/{s}", .{ std.mem.span(in.fs_dir), name }) catch @panic("the path fits");
}

/// Dir.readFileAlloc of in.fs_dir's `file` with c_allocator, n times; the bytes read.
export fn zig_read_file_alloc(in: *Inputs, n: usize) void {
    const io = std.Io.Threaded.global_single_threaded.io();
    var buffer: [4096]u8 = undefined;
    const path = fsPath(in, "file", &buffer);
    var total: u64 = 0;

    for (0..n) |_| {
        const bytes = std.Io.Dir.cwd().readFileAlloc(io, path, c_allocator, .unlimited) catch @panic("the file reads");
        keep(bytes.ptr);
        total += bytes.len;
        c_allocator.free(bytes);
    }

    in.result = total;
}

/// Dir.iterate over in.fs_dir's `list`, with each entry's kind, n times; the regular files seen.
export fn zig_list_iterate(in: *Inputs, n: usize) void {
    const io = std.Io.Threaded.global_single_threaded.io();
    var buffer: [4096]u8 = undefined;
    const path = fsPath(in, "list", &buffer);
    var files: u64 = 0;

    for (0..n) |_| {
        var dir = std.Io.Dir.cwd().openDir(io, path, .{ .iterate = true }) catch @panic("the directory opens");
        defer dir.close(io);
        var it = dir.iterate();

        while (it.next(io) catch @panic("the directory reads")) |entry| {
            keep(entry.name.ptr);
            files += @intFromBool(entry.kind == .file);
        }
    }

    in.result = files;
}

/// fs.path.resolveAllocPosix of each of NORMALIZE_PATHS with c_allocator, n times; the bytes of the results.
export fn zig_normalize_resolve(in: *Inputs, n: usize) void {
    var total: u64 = 0;

    for (0..n) |_| {
        for (NORMALIZE_PATHS) |p| {
            const clean = std.fs.path.resolveAllocPosix(c_allocator, &.{p}) catch @panic("the path fits");
            keep(clean.ptr);
            total += clean.len;
            c_allocator.free(clean);
        }
    }

    in.result = total;
}

/// The paths of the normalize work, of the compiler's shapes, as fs_test.cove's NORMALIZE_PATHS.
const NORMALIZE_PATHS = [_][]const u8{
    "source/net/../lib/./x.cove",
    "/usr/lib/cove/std/../std/io.cove",
    "build/obj/../obj/lib/x.o",
    "./source/main.cove",
    "/home/user/project/source/../build/cache/x.cove.h",
    "lib//std/./string/search.x86_64.cove",
    "../covelang/lib/std/fs.cove",
    "/tmp/cove-build-ab12cd/obj/./main.o",
};

/// process.spawn of /bin/true and Child.wait, n times; the children that exited with 0. Spawning allocates and passes
/// the environment, which the global single-threaded Io has neither of, so the loop makes a Threaded Io over the C
/// allocator and C's environment, as a program's main is given one.
export fn zig_spawn_wait(in: *Inputs, n: usize) void {
    const environ: [*:null]const ?[*:0]const u8 = @ptrCast(std.c.environ);
    const options: std.Io.Threaded.InitOptions = .{ .environ = .{ .block = .{ .slice = std.mem.span(environ) } } };
    var threaded: std.Io.Threaded = .init(c_allocator, options);
    defer threaded.deinit();
    const io = threaded.io();
    var succeeded: u64 = 0;

    for (0..n) |_| {
        var child = std.process.spawn(io, .{ .argv = &.{"/bin/true"} }) catch @panic("/bin/true starts");
        const term = child.wait(io) catch @panic("/bin/true is waited for");
        succeeded += @intFromBool(term.success());
    }

    in.result = succeeded;
}

/// std.Io.Mutex's lockUncancelable, an add and unlock, n times in one thread; the counter. The mutex waits and wakes
/// through an Io, which the loop makes, a Threaded one over the C allocator: the global single-threaded Io supports no
/// concurrency.
export fn zig_mutex_lock(in: *Inputs, n: usize) void {
    var threaded: std.Io.Threaded = .init(c_allocator, .{});
    defer threaded.deinit();
    const io = threaded.io();
    var lock: std.Io.Mutex = .init;
    var count: u64 = 0;

    for (0..n) |_| {
        lock.lockUncancelable(io);
        count += 1;
        lock.unlock(io);
    }

    in.result = count;
}

/// What the four threads of zig_mutex_lock_4 share: the mutex, the counter it guards and the Io it waits through.
const Locked = struct {
    lock: std.Io.Mutex = .init,
    count: u64 = 0,
    io: std.Io,
};

/// One thread's adds of zig_mutex_lock_4: steps times lockUncancelable, an add and unlock.
fn addLocked(shared: *Locked, steps: usize) void {
    for (0..steps) |_| {
        shared.lock.lockUncancelable(shared.io);
        shared.count += 1;
        shared.lock.unlock(shared.io);
    }
}

/// Four std.Threads sharing n adds under one std.Io.Mutex: n / 4 each, the first n % 4 one more; the counter.
export fn zig_mutex_lock_4(in: *Inputs, n: usize) void {
    var threaded: std.Io.Threaded = .init(c_allocator, .{});
    defer threaded.deinit();
    var shared: Locked = .{ .io = threaded.io() };
    var threads: [4]std.Thread = undefined;

    for (&threads, 0..) |*t, k| {
        const steps = n / 4 + @intFromBool(k < n % 4);
        t.* = std.Thread.spawn(.{}, addLocked, .{ &shared, steps }) catch @panic("a thread starts");
    }

    for (threads) |t| {
        t.join();
    }

    in.result = shared.count;
}

/// The spawn work's thread: one add to the counter, read after the join.
fn addOne(count: *u64) void {
    count.* += 1;
}

/// std.Thread.spawn of a thread that adds 1, then join, n times; the counter.
export fn zig_spawn_join(in: *Inputs, n: usize) void {
    var count: u64 = 0;

    for (0..n) |_| {
        const t = std.Thread.spawn(.{}, addOne, .{&count}) catch @panic("a thread starts");
        t.join();
    }

    in.result = count;
}

/// The seed every random work's generator starts from, once per call: foreign.h's RANDOM_SEED.
const RANDOM_SEED: u64 = 42;

/// The bound of the random below work: foreign.h's RANDOM_BOUND.
const RANDOM_BOUND: u64 = 1000;

/// DefaultPrng's next into random_words, n times, from a generator seeded once per call; the last word.
export fn zig_random_bits(in: *Inputs, n: usize) void {
    const words = in.random_words[0..in.random_count];
    var prng = std.Random.DefaultPrng.init(RANDOM_SEED);

    for (0..n) |_| {
        for (words) |*w| {
            w.* = prng.next();
        }

        keep(words.ptr);
    }

    in.result = words[words.len - 1];
}

/// uintLessThan below RANDOM_BOUND through DefaultPrng's Random into random_words, n times, as zig_random_bits.
export fn zig_random_below(in: *Inputs, n: usize) void {
    const words = in.random_words[0..in.random_count];
    var prng = std.Random.DefaultPrng.init(RANDOM_SEED);
    const random = prng.random();

    for (0..n) |_| {
        for (words) |*w| {
            w.* = random.uintLessThan(u64, RANDOM_BOUND);
        }

        keep(words.ptr);
    }

    in.result = words[words.len - 1];
}

/// float(f64) through DefaultPrng's Random into random_fractions, n times, as zig_random_bits; the last's bits.
export fn zig_random_fraction(in: *Inputs, n: usize) void {
    const fractions = in.random_fractions[0..in.random_count];
    var prng = std.Random.DefaultPrng.init(RANDOM_SEED);
    const random = prng.random();

    for (0..n) |_| {
        for (fractions) |*f| {
            f.* = random.float(f64);
        }

        keep(fractions.ptr);
    }

    in.result = @bitCast(fractions[fractions.len - 1]);
}

/// shuffle through DefaultPrng's Random of a copy of ints' first random_count into random_ints, n times, as
/// zig_random_bits; the last int.
export fn zig_random_shuffle(in: *Inputs, n: usize) void {
    const ints = in.random_ints[0..in.random_count];
    var prng = std.Random.DefaultPrng.init(RANDOM_SEED);
    const random = prng.random();

    for (0..n) |_| {
        @memcpy(ints, in.ints[0..in.random_count]);
        random.shuffle(i32, ints);
        keep(ints.ptr);
    }

    in.result = @bitCast(@as(i64, ints[ints.len - 1]));
}

/// DefaultPrng's fill of random_words' random_count * 8 bytes, n times, as zig_random_bits; the last word.
export fn zig_random_fill(in: *Inputs, n: usize) void {
    const bytes = @as([*]u8, @ptrCast(in.random_words))[0 .. in.random_count * 8];
    var prng = std.Random.DefaultPrng.init(RANDOM_SEED);

    for (0..n) |_| {
        prng.fill(bytes);
        keep(bytes.ptr);
    }

    in.result = in.random_words[in.random_count - 1];
}

/// How the JSON loops parse: as the other contenders, a key given twice is no error.
const json_options: std.json.ParseOptions = .{ .duplicate_field_behavior = .use_last };

/// json.parseFromSlice of in.text into a json.Value and its deinit, n times; the items or members of the last root.
export fn zig_json_parse(in: *Inputs, n: usize) void {
    var len: usize = 0;

    for (0..n) |_| {
        const text = in.text[0..in.text_len];
        const parsed = std.json.parseFromSlice(std.json.Value, c_allocator, text, json_options) catch unreachable;
        len = switch (parsed.value) {
            .array => |items| items.items.len,
            .object => |members| members.count(),
            else => 0,
        };
        keep(&len);
        parsed.deinit();
    }

    in.result = len;
}

/// foreign.h's JSON_VALUE, which each value adds to a sums loop's result.
const JSON_VALUE: u64 = 0x9E3779B97F4A7C15;

/// Adds what foreign.h's sums loops count of a value, and of all in it, to in.
fn addJsonSums(in: *Inputs, value: std.json.Value) void {
    in.result +%= JSON_VALUE;

    switch (value) {
        .integer => |number| in.result +%= @bitCast(@as(f64, @floatFromInt(number))),
        .float => |number| in.result +%= @bitCast(number),
        .number_string => |text| in.result +%= @bitCast(std.fmt.parseFloat(f64, text) catch unreachable),
        .string => |text| in.out_len += text.len,
        .array => |items| for (items.items) |item| addJsonSums(in, item),
        .object => |members| {
            var walk = members.iterator();

            while (walk.next()) |member| {
                in.out_len += member.key_ptr.len;
                addJsonSums(in, member.value_ptr.*);
            }
        },
        else => {},
    }
}

/// The sums of the document that std.json reads (foreign.h).
export fn zig_json_sums(in: *Inputs, n: usize) void {
    _ = n;
    const text = in.text[0..in.text_len];
    const parsed = std.json.parseFromSlice(std.json.Value, c_allocator, text, json_options) catch unreachable;
    defer parsed.deinit();
    in.result = 0;
    in.out_len = 0;
    addJsonSums(in, parsed.value);
}

/// The size of Inputs, which must be foreign.h's.
export fn zig_inputs_size() usize {
    return @sizeOf(Inputs);
}
