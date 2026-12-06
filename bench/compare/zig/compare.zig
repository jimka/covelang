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

/// What every loop reads: foreign.h's `Inputs`, field by field, in the same order and with the same types.
const Inputs = extern struct {
    ints: [*c]const i32,
    sorted: [*c]i32,
    int_count: usize,
    integers: [*c]const i64,
    doubles: [*c]const f64,
    number_count: usize,
    integer_texts: [*c]const u8,
    integer_lengths: [*c]const usize,
    double_texts: [*c]const u8,
    double_lengths: [*c]const usize,
    text_stride: usize,
    keys: [*c]const [*c]const u8,
    key_lengths: [*c]const usize,
    key_count: usize,
    numbers: [*c]const u64,
    bytes: [*c]const u8,
    byte_count: usize,
    text: [*c]const u8,
    text_len: usize,
    needle: [*c]const u8,
    needle_len: usize,
    key_base: usize,
    map: ?*anyopaque,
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

/// The size of Inputs, which must be foreign.h's.
export fn zig_inputs_size() usize {
    return @sizeOf(Inputs);
}
