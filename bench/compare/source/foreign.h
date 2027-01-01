// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The inputs every contender reads, and the C++, Rust and Zig contenders, which cxx/compare.cpp, rust/src/lib.rs and
// zig/compare.zig define (docs/performance.md). Rust's and Zig's `Inputs` repeat this struct by hand, field by field.
#pragma once                          // cove's generated headers include it more than once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Where the io loops' texts of item k start: a number's at k * LINE_TEXT_STRIDE, a line's at k * DIAGNOSTIC_STRIDE. */
enum {
    LINE_TEXT_STRIDE = 8,      // room for a line or column number's text, at most 5,000, and a null byte
    DIAGNOSTIC_STRIDE = 96,    // room for the longest diagnostic, 70 bytes with a 14-byte key, and a null byte
    ORDERED_RANGE = 16,        // the entries an ordered map's range work reads from each key it starts at
    RANDOM_SEED = 42,          // the seed every random work's generator starts from, once per call
    RANDOM_BOUND = 1000,       // the bound of the random below work: a small bound, as dice and indexes have
    TIME_TEXT_STRIDE = 40,     // room for a time's RFC 3339 text and a null byte: time::BUFFER_SIZE
    CSV_NUMBERS = 5,           // worldcitiespop.csv's column Latitude, which Longitude follows
};

/** What each value of a JSON document adds to a sums loop's result, so that a missing one shows: a large odd number. */
#define JSON_VALUE 0x9E3779B97F4A7C15u

/** What each row of a CSV text adds to a read loop's result: more than any text of the works has fields. */
#define CSV_ROW ((uint64_t)1 << 32)

/** What each field adds to out_len in a loop that reads Protocol Buffers: more than any message has bytes of text. */
#define PROTOBUF_FIELD ((uint64_t)1 << 32)

/** The items that the Protocol Buffers works write. */
#define PROTOBUF_ITEMS ((size_t)2000)

/** An item of the Protocol Buffers works, whose fields have the numbers 1 to 6 in this order. */
typedef struct ProtobufItem {
    int32_t id;
    const char *name;
    size_t name_len;
    double price;
    const int32_t *tags;    // packed
    size_t tag_count;
    bool in_stock;
    int64_t updated;
} ProtobufItem;

/** A heap work's record of 32 bytes, ordered by key alone. */
typedef struct HeapRecord {
    int64_t key;
    uint64_t payload[3];
} HeapRecord;

/** A segmented list work's element of 32 bytes: element i holds i in every field. */
typedef struct Object {
    uint64_t a;
    uint64_t b;
    uint64_t c;
    uint64_t d;
} Object;

/** What every loop reads, filled once by harness::prepare, then the case fields and the answer of the last iteration. */
typedef struct Inputs {
    const int *ints;                  // sort: int_count random ints
    int *sorted;                      // sort: where each loop sorts its copy
    size_t int_count;
    const HeapRecord *records;        // heap: int_count records, records[i].key = ints[i]
    HeapRecord *popped;               // heap: where each record loop pops its records
    const int64_t *integers;          // fmt: number_count integers of every length from 1 to 19 digits
    const double *doubles;            // fmt: number_count finite random doubles
    size_t number_count;
    const char *integer_texts;        // parse: format_int's text of integers[i] at i * text_stride, null-terminated
    const size_t *integer_lengths;
    const char *double_texts;         // parse: format_double's text of doubles[i], likewise
    const size_t *double_lengths;
    size_t text_stride;
    const int64_t *times;             // time: number_count Times, nanoseconds from 1970 to 2100, each nanosecond odd
    const char *time_texts;           // time: times[i]'s UTC RFC 3339 text, null-terminated, at i * TIME_TEXT_STRIDE
    const size_t *time_lengths;
    const char *const *keys;          // map: 2 * key_count keys, the identifiers or the medium keys; the first
                                      // key_count are in the maps
    const size_t *key_lengths;
    size_t key_count;
    const uint64_t *numbers;          // map: key_count distinct random keys for put
    const char *path;                 // builder: a diagnostic's file name, "source/module/file.cove"
    size_t path_len;
    const int *lines;                 // builder: number_count line numbers from 1 to 5,000
    const int *columns;               // builder: number_count column numbers from 1 to 120
    const char *line_texts;           // io: the decimal text of lines[k], null-terminated, at k * LINE_TEXT_STRIDE
    const size_t *line_text_lengths;
    const char *column_texts;         // io: the decimal text of columns[k], likewise
    const size_t *column_text_lengths;
    const char *diagnostics;          // io: item k's line with no newline, null-terminated, at k * DIAGNOSTIC_STRIDE
    const size_t *diagnostic_lengths;
    const char *sink;                 // io: the file every write loop opens, /dev/null when timed
    const char *fs_dir;               // fs: a directory holding `file`, 65,536 bytes, and `list/` of 1,000 empty files
    const unsigned char *bytes;       // hashes and crc32: 4 KiB of random bytes
    const uint32_t *indexes;          // deque: index_count random indexes below 100,000
    size_t index_count;               // a power of two
    const uint64_t *bit_a;            // bit sets: bit_count bits in 64-bit words, each set with odds 1/2
    const uint64_t *bit_b;            // the same, other bits
    const uint64_t *bit_sparse;       // each bit set with odds 1/100
    const uint32_t *bit_indices;      // bit_count random integers below bit_count
    size_t bit_count;
    const uint32_t *element_indexes;  // segmented list: element_index_count random indexes below element_count
    size_t element_index_count;       // a power of two
    size_t element_count;             // the elements of every segmented list work's sequence: 1,000,000
    const uint64_t *wide;             // ordered maps: 2 * wide_count distinct random keys, the first wide_count in them
    size_t wide_count;                // 1,000,000
    const float *matrices;            // math: 2 * math_count column-major 4×4 matrices, the first math_count invertible
    const float *affine;              // math: math_count affine matrices, a translation of a rotation of a scaling
    const float *rigid;               // math: math_count rigid matrices, a translation of a rotation
    const float *quats;               // math: 2 * math_count unit quaternions, (x, y, z, w)
    const float *points;              // math: math_count points (x, y, z, 1), (x, y, z) of length 1
    const float *angles;              // math: math_count angles in radians, from 0.1 to 3
    const float *packed_points;       // math: the same points as (x, y, z) alone, 12 bytes each; 32-byte aligned
    const double *matrices_d;         // math: the same seven in double, from the same values; 32-byte aligned
    const double *affine_d;
    const double *rigid_d;
    const double *quats_d;
    const double *points_d;
    const double *angles_d;
    const double *packed_points_d;
    size_t math_count;                // 1,024; float arrays 16-byte aligned
    float *math_out;                  // math: a loop's outputs, room for math_count 4×4 matrices
    double *math_out_d;
    uint64_t *random_words;           // random: random_count words a loop draws, or their bytes for fill
    double *random_fractions;         // random: random_count fractions a loop draws
    int *random_ints;                 // random: where each shuffle loop copies and shuffles ints[0..random_count)
    size_t random_count;              // 4,096
    char *encoded;                    // encoding: a loop's output, room for three times the 4 KiB it encodes
    // The case fields, set by a benchmark before each comparison.
    size_t byte_count;                // 16 or 4096
    const char *text;                 // a 64 KiB text, ASCII, Cyrillic or words; an encoding loop's input
    size_t text_len;
    const char *needle;
    size_t needle_len;
    size_t key_base;                  // 0 for hits, key_count for misses
    void *map;                        // the contender's map, built before its comparison, hashed or ordered
    size_t list_len;                  // list: the ints of the list a loop builds
    size_t chunk_len;                 // list: the ints each extend appends
    size_t heap_size;                 // heap hold: the pairs held, 1000 or 100000
    size_t deque_len;                 // deque: 1000 for the queue, 100000 for the pushes and the reads
    void *sequence;                   // segmented list: the contender's sequence, built before an at or iter comparison
    // The answer of each loop's last iteration.
    uint64_t result;
    char out[32];                     // fmt::BUFFER_SIZE: a formatting loop's last text
    size_t out_len;
} Inputs;

/** A contender: runs n iterations of its work on in, then writes its last answer into in. */
typedef void (*Loop)(Inputs *in, size_t n);

void cxx_sort(Inputs *in, size_t n);
void cxx_sort_by(Inputs *in, size_t n);
void cxx_stable_sort(Inputs *in, size_t n);
void cxx_map_get(Inputs *in, size_t n);
void cxx_absl_map_get(Inputs *in, size_t n);
void cxx_map_walk(Inputs *in, size_t n);
void cxx_absl_map_walk(Inputs *in, size_t n);
void cxx_map_put(Inputs *in, size_t n);
void cxx_absl_map_put(Inputs *in, size_t n);
void cxx_format_int(Inputs *in, size_t n);
void cxx_format_double(Inputs *in, size_t n);
void cxx_parse_int(Inputs *in, size_t n);
void cxx_parse_double(Inputs *in, size_t n);
void cxx_hash(Inputs *in, size_t n);
void cxx_find(Inputs *in, size_t n);
void cxx_rfind(Inputs *in, size_t n);
void cxx_find_any(Inputs *in, size_t n);
void cxx_to_hex(Inputs *in, size_t n);
void cxx_to_base64(Inputs *in, size_t n);
void cxx_from_base64(Inputs *in, size_t n);
void cxx_append_line_absl(Inputs *in, size_t n);
void cxx_append_line_std(Inputs *in, size_t n);
void cxx_printf_line_fmt(Inputs *in, size_t n);
void cxx_fresh_line_fmt(Inputs *in, size_t n);
void cxx_append_lines_absl(Inputs *in, size_t n);
void cxx_append_lines_std(Inputs *in, size_t n);
void cxx_printf_lines_fmt(Inputs *in, size_t n);
void cxx_arena_nodes(Inputs *in, size_t n);
void cxx_arena_copy(Inputs *in, size_t n);
void cxx_list_insert_remove(Inputs *in, size_t n);
void cxx_list_extend(Inputs *in, size_t n);
void cxx_heap_ints(Inputs *in, size_t n);
void cxx_heap_records(Inputs *in, size_t n);
void cxx_heap_hold(Inputs *in, size_t n);
void cxx_deque_steady(Inputs *in, size_t n);
void cxx_deque_push_back(Inputs *in, size_t n);
void cxx_deque_push_front(Inputs *in, size_t n);
void cxx_deque_reads(Inputs *in, size_t n);
void cxx_bits_insert(Inputs *in, size_t n);
void cxx_bits_contains(Inputs *in, size_t n);
void cxx_bits_union(Inputs *in, size_t n);
void cxx_bits_count(Inputs *in, size_t n);
void cxx_bits_walk_sparse(Inputs *in, size_t n);
void cxx_bits_walk_dense(Inputs *in, size_t n);
void cxx_segmented_push(Inputs *in, size_t n);
void cxx_segmented_push_objects(Inputs *in, size_t n);
void cxx_segmented_at(Inputs *in, size_t n);
void cxx_segmented_iter(Inputs *in, size_t n);
void cxx_ordered_put(Inputs *in, size_t n);
void cxx_ordered_get(Inputs *in, size_t n);
void cxx_ordered_walk(Inputs *in, size_t n);
void cxx_ordered_range(Inputs *in, size_t n);
void cxx_ordered_get_str(Inputs *in, size_t n);
void cxx_absl_ordered_put(Inputs *in, size_t n);
void cxx_absl_ordered_get(Inputs *in, size_t n);
void cxx_absl_ordered_walk(Inputs *in, size_t n);
void cxx_absl_ordered_range(Inputs *in, size_t n);
void cxx_absl_ordered_get_str(Inputs *in, size_t n);
void cxx_pieces_ofstream(Inputs *in, size_t n);
void cxx_lines_ofstream(Inputs *in, size_t n);
void cxx_format_fmt_print(Inputs *in, size_t n);
void cxx_read_file_ifstream(Inputs *in, size_t n);
void cxx_list_directory_iterator(Inputs *in, size_t n);
void cxx_normalize_lexically(Inputs *in, size_t n);
void cxx_fork_execv(Inputs *in, size_t n);
void cxx_mutex_lock(Inputs *in, size_t n);
void cxx_mutex_lock_4(Inputs *in, size_t n);
void cxx_spawn_join(Inputs *in, size_t n);
void cxx_random_bits(Inputs *in, size_t n);
void cxx_random_below(Inputs *in, size_t n);
void cxx_random_fraction(Inputs *in, size_t n);
void cxx_random_shuffle(Inputs *in, size_t n);
void cxx_format_rfc3339(Inputs *in, size_t n);
void rust_sort(Inputs *in, size_t n);
void rust_sort_by(Inputs *in, size_t n);
void rust_stable_sort(Inputs *in, size_t n);
void rust_map_get_sip(Inputs *in, size_t n);
void rust_map_get_fold(Inputs *in, size_t n);
void rust_map_walk_sip(Inputs *in, size_t n);
void rust_map_walk_fold(Inputs *in, size_t n);
void rust_map_put_sip(Inputs *in, size_t n);
void rust_map_put_fold(Inputs *in, size_t n);
void rust_format_int_itoa(Inputs *in, size_t n);
void rust_format_int_display(Inputs *in, size_t n);
void rust_format_double_zmij(Inputs *in, size_t n);
void rust_format_double_debug(Inputs *in, size_t n);
void rust_parse_int(Inputs *in, size_t n);
void rust_parse_double(Inputs *in, size_t n);
void rust_hash_fold(Inputs *in, size_t n);
void rust_hash_sip(Inputs *in, size_t n);
void rust_crc32fast(Inputs *in, size_t n);
void rust_crc32_zlib_rs(Inputs *in, size_t n);
void rust_validate(Inputs *in, size_t n);
void rust_count(Inputs *in, size_t n);
void rust_find_memmem(Inputs *in, size_t n);
void rust_find_str(Inputs *in, size_t n);
void rust_rfind_memmem(Inputs *in, size_t n);
void rust_rfind_str(Inputs *in, size_t n);
void rust_find_any_memchr3(Inputs *in, size_t n);
void rust_find_any_table(Inputs *in, size_t n);
void rust_to_hex(Inputs *in, size_t n);
void rust_from_hex(Inputs *in, size_t n);
void rust_to_base64(Inputs *in, size_t n);
void rust_from_base64(Inputs *in, size_t n);
void rust_to_url(Inputs *in, size_t n);
void rust_from_url(Inputs *in, size_t n);
void rust_append_line(Inputs *in, size_t n);
void rust_printf_line(Inputs *in, size_t n);
void rust_fresh_line(Inputs *in, size_t n);
void rust_append_lines(Inputs *in, size_t n);
void rust_printf_lines(Inputs *in, size_t n);
void rust_arena_nodes(Inputs *in, size_t n);
void rust_arena_copy(Inputs *in, size_t n);
void rust_list_insert_remove(Inputs *in, size_t n);
void rust_list_extend(Inputs *in, size_t n);
void rust_heap_ints(Inputs *in, size_t n);
void rust_heap_records(Inputs *in, size_t n);
void rust_heap_hold(Inputs *in, size_t n);
void rust_deque_steady(Inputs *in, size_t n);
void rust_deque_push_back(Inputs *in, size_t n);
void rust_deque_push_front(Inputs *in, size_t n);
void rust_deque_reads(Inputs *in, size_t n);
void rust_bits_insert(Inputs *in, size_t n);
void rust_bits_contains(Inputs *in, size_t n);
void rust_bits_union(Inputs *in, size_t n);
void rust_bits_count(Inputs *in, size_t n);
void rust_bits_walk_sparse(Inputs *in, size_t n);
void rust_bits_walk_dense(Inputs *in, size_t n);
void rust_segmented_push(Inputs *in, size_t n);
void rust_segmented_push_objects(Inputs *in, size_t n);
void rust_segmented_at(Inputs *in, size_t n);
void rust_segmented_iter(Inputs *in, size_t n);
void rust_ordered_put(Inputs *in, size_t n);
void rust_ordered_get(Inputs *in, size_t n);
void rust_ordered_walk(Inputs *in, size_t n);
void rust_ordered_range(Inputs *in, size_t n);
void rust_ordered_get_str(Inputs *in, size_t n);
void rust_pieces_bufwriter(Inputs *in, size_t n);
void rust_lines_bufwriter(Inputs *in, size_t n);
void rust_format_bufwriter(Inputs *in, size_t n);
void rust_read_file(Inputs *in, size_t n);
void rust_command_status(Inputs *in, size_t n);
void rust_mutex_lock(Inputs *in, size_t n);
void rust_mutex_lock_4(Inputs *in, size_t n);
void rust_spawn_join(Inputs *in, size_t n);
void rust_list_read_dir(Inputs *in, size_t n);
void rust_random_bits(Inputs *in, size_t n);
void rust_random_below(Inputs *in, size_t n);
void rust_random_fraction(Inputs *in, size_t n);
void rust_random_shuffle(Inputs *in, size_t n);
void rust_random_fill(Inputs *in, size_t n);
void rust_format_rfc3339(Inputs *in, size_t n);
void rust_parse_rfc3339(Inputs *in, size_t n);
void zig_sort(Inputs *in, size_t n);
void zig_sort_by(Inputs *in, size_t n);
void zig_stable_sort(Inputs *in, size_t n);
void zig_map_get(Inputs *in, size_t n);
void zig_map_walk(Inputs *in, size_t n);
void zig_map_put(Inputs *in, size_t n);
void zig_format_int(Inputs *in, size_t n);
void zig_format_double(Inputs *in, size_t n);
void zig_parse_int(Inputs *in, size_t n);
void zig_parse_double(Inputs *in, size_t n);
void zig_hash_xxh3(Inputs *in, size_t n);
void zig_hash_wyhash(Inputs *in, size_t n);
void zig_hash_sip(Inputs *in, size_t n);
void zig_crc32(Inputs *in, size_t n);
void zig_validate(Inputs *in, size_t n);
void zig_count(Inputs *in, size_t n);
void zig_find(Inputs *in, size_t n);
void zig_rfind(Inputs *in, size_t n);
void zig_find_any(Inputs *in, size_t n);
void zig_from_hex(Inputs *in, size_t n);
void zig_to_base64(Inputs *in, size_t n);
void zig_from_base64(Inputs *in, size_t n);
void zig_from_url(Inputs *in, size_t n);
void zig_append_line(Inputs *in, size_t n);
void zig_print_line(Inputs *in, size_t n);
void zig_fresh_line(Inputs *in, size_t n);
void zig_append_lines(Inputs *in, size_t n);
void zig_print_lines(Inputs *in, size_t n);
void zig_arena_nodes_fixed(Inputs *in, size_t n);
void zig_arena_copy_fixed(Inputs *in, size_t n);
void zig_list_insert_remove(Inputs *in, size_t n);
void zig_list_extend(Inputs *in, size_t n);
void zig_heap_ints(Inputs *in, size_t n);
void zig_heap_records(Inputs *in, size_t n);
void zig_heap_hold(Inputs *in, size_t n);
void zig_deque_steady(Inputs *in, size_t n);
void zig_deque_push_back(Inputs *in, size_t n);
void zig_deque_push_front(Inputs *in, size_t n);
void zig_deque_reads(Inputs *in, size_t n);
void zig_bits_insert(Inputs *in, size_t n);
void zig_bits_contains(Inputs *in, size_t n);
void zig_bits_union(Inputs *in, size_t n);
void zig_bits_count(Inputs *in, size_t n);
void zig_bits_walk_sparse(Inputs *in, size_t n);
void zig_bits_walk_dense(Inputs *in, size_t n);
void zig_ordered_put(Inputs *in, size_t n);
void zig_ordered_get(Inputs *in, size_t n);
void zig_ordered_walk(Inputs *in, size_t n);
void zig_ordered_range(Inputs *in, size_t n);
void zig_ordered_get_str(Inputs *in, size_t n);
void zig_pieces_writer(Inputs *in, size_t n);
void zig_lines_writer(Inputs *in, size_t n);
void zig_format_writer(Inputs *in, size_t n);
void zig_read_file_alloc(Inputs *in, size_t n);
void zig_spawn_wait(Inputs *in, size_t n);
void zig_mutex_lock(Inputs *in, size_t n);
void zig_mutex_lock_4(Inputs *in, size_t n);
void zig_spawn_join(Inputs *in, size_t n);
void zig_list_iterate(Inputs *in, size_t n);
void zig_normalize_resolve(Inputs *in, size_t n);
void zig_random_bits(Inputs *in, size_t n);
void zig_random_below(Inputs *in, size_t n);
void zig_random_fraction(Inputs *in, size_t n);
void zig_random_shuffle(Inputs *in, size_t n);
void zig_random_fill(Inputs *in, size_t n);

// The math works' contenders, each writing its last iteration's outputs to math_out or math_out_d (math_test.cove):
// glm in its default configuration and in its SIMD one (cxx/math_glm.cpp, compiled twice), DirectXMath, float only, and
// glam.
void cxx_math_glm_mat4_product(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform(Inputs *in, size_t n);
void cxx_math_glm_mat4_inverse(Inputs *in, size_t n);
void cxx_math_glm_mat4_inverse_affine(Inputs *in, size_t n);
void cxx_math_glm_mat4_transpose(Inputs *in, size_t n);
void cxx_math_glm_mat4_determinant(Inputs *in, size_t n);
void cxx_math_glm_mat3_inverse(Inputs *in, size_t n);
void cxx_math_glm_quat_product(Inputs *in, size_t n);
void cxx_math_glm_quat_rotate(Inputs *in, size_t n);
void cxx_math_glm_quat_to_mat4(Inputs *in, size_t n);
void cxx_math_glm_quat_slerp(Inputs *in, size_t n);
void cxx_math_glm_vec3_normalize(Inputs *in, size_t n);
void cxx_math_glm_vec3_cross(Inputs *in, size_t n);
void cxx_math_glm_rotation(Inputs *in, size_t n);
void cxx_math_glm_look_at(Inputs *in, size_t n);
void cxx_math_glm_perspective(Inputs *in, size_t n);
void cxx_math_glm_sincos(Inputs *in, size_t n);
void cxx_math_glm_mat4_product_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_inverse_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_inverse_affine_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_transpose_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_determinant_d(Inputs *in, size_t n);
void cxx_math_glm_mat3_inverse_d(Inputs *in, size_t n);
void cxx_math_glm_quat_product_d(Inputs *in, size_t n);
void cxx_math_glm_quat_rotate_d(Inputs *in, size_t n);
void cxx_math_glm_quat_to_mat4_d(Inputs *in, size_t n);
void cxx_math_glm_quat_slerp_d(Inputs *in, size_t n);
void cxx_math_glm_vec3_normalize_d(Inputs *in, size_t n);
void cxx_math_glm_vec3_cross_d(Inputs *in, size_t n);
void cxx_math_glm_rotation_d(Inputs *in, size_t n);
void cxx_math_glm_look_at_d(Inputs *in, size_t n);
void cxx_math_glm_perspective_d(Inputs *in, size_t n);
void cxx_math_glm_sincos_d(Inputs *in, size_t n);
void cxx_math_glm_vec3_normalize_all(Inputs *in, size_t n);
void cxx_math_glm_vec3_length_all(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_points(Inputs *in, size_t n);
void cxx_math_glm_mat3_transform_all(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_all(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_matrices(Inputs *in, size_t n);
void cxx_math_glm_mat4_affine_all(Inputs *in, size_t n);
void cxx_math_glm_vec3_normalize_all_d(Inputs *in, size_t n);
void cxx_math_glm_vec3_length_all_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_points_d(Inputs *in, size_t n);
void cxx_math_glm_mat3_transform_all_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_all_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_transform_matrices_d(Inputs *in, size_t n);
void cxx_math_glm_mat4_affine_all_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_product(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_inverse(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_inverse_affine(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transpose(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_determinant(Inputs *in, size_t n);
void cxx_math_glm_simd_mat3_inverse(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_product(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_rotate(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_to_mat4(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_slerp(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_normalize(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_cross(Inputs *in, size_t n);
void cxx_math_glm_simd_rotation(Inputs *in, size_t n);
void cxx_math_glm_simd_look_at(Inputs *in, size_t n);
void cxx_math_glm_simd_perspective(Inputs *in, size_t n);
void cxx_math_glm_simd_sincos(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_product_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_inverse_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_inverse_affine_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transpose_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_determinant_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat3_inverse_d(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_product_d(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_rotate_d(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_to_mat4_d(Inputs *in, size_t n);
void cxx_math_glm_simd_quat_slerp_d(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_normalize_d(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_cross_d(Inputs *in, size_t n);
void cxx_math_glm_simd_rotation_d(Inputs *in, size_t n);
void cxx_math_glm_simd_look_at_d(Inputs *in, size_t n);
void cxx_math_glm_simd_perspective_d(Inputs *in, size_t n);
void cxx_math_glm_simd_sincos_d(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_normalize_all(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_length_all(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_points(Inputs *in, size_t n);
void cxx_math_glm_simd_mat3_transform_all(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_all(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_matrices(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_affine_all(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_normalize_all_d(Inputs *in, size_t n);
void cxx_math_glm_simd_vec3_length_all_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_points_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat3_transform_all_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_all_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_transform_matrices_d(Inputs *in, size_t n);
void cxx_math_glm_simd_mat4_affine_all_d(Inputs *in, size_t n);
void cxx_math_dxm_mat4_product(Inputs *in, size_t n);
void cxx_math_dxm_mat4_transform(Inputs *in, size_t n);
void cxx_math_dxm_mat4_inverse(Inputs *in, size_t n);
void cxx_math_dxm_mat4_transpose(Inputs *in, size_t n);
void cxx_math_dxm_mat4_determinant(Inputs *in, size_t n);
void cxx_math_dxm_quat_product(Inputs *in, size_t n);
void cxx_math_dxm_quat_rotate(Inputs *in, size_t n);
void cxx_math_dxm_quat_to_mat4(Inputs *in, size_t n);
void cxx_math_dxm_quat_slerp(Inputs *in, size_t n);
void cxx_math_dxm_vec3_normalize(Inputs *in, size_t n);
void cxx_math_dxm_vec3_cross(Inputs *in, size_t n);
void cxx_math_dxm_rotation(Inputs *in, size_t n);
void cxx_math_dxm_look_at(Inputs *in, size_t n);
void cxx_math_dxm_perspective(Inputs *in, size_t n);
void cxx_math_dxm_sincos(Inputs *in, size_t n);
void cxx_math_dxm_sincos_est(Inputs *in, size_t n);
void cxx_math_dxm_vec3_length_all(Inputs *in, size_t n);
void cxx_math_dxm_mat4_transform_points(Inputs *in, size_t n);
void cxx_math_dxm_mat3_transform_all(Inputs *in, size_t n);
void cxx_math_dxm_mat4_transform_all(Inputs *in, size_t n);
void cxx_math_dxm_mat4_transform_matrices(Inputs *in, size_t n);
void cxx_math_dxm_mat4_affine_all(Inputs *in, size_t n);
void rust_math_mat4_product(Inputs *in, size_t n);
void rust_math_mat4_transform(Inputs *in, size_t n);
void rust_math_mat4_inverse(Inputs *in, size_t n);
void rust_math_mat4_inverse_affine(Inputs *in, size_t n);
void rust_math_mat4_transpose(Inputs *in, size_t n);
void rust_math_mat4_determinant(Inputs *in, size_t n);
void rust_math_mat3_inverse(Inputs *in, size_t n);
void rust_math_quat_product(Inputs *in, size_t n);
void rust_math_quat_rotate(Inputs *in, size_t n);
void rust_math_quat_to_mat4(Inputs *in, size_t n);
void rust_math_quat_slerp(Inputs *in, size_t n);
void rust_math_vec3_normalize(Inputs *in, size_t n);
void rust_math_vec3_cross(Inputs *in, size_t n);
void rust_math_rotation(Inputs *in, size_t n);
void rust_math_look_at(Inputs *in, size_t n);
void rust_math_perspective(Inputs *in, size_t n);
void rust_math_mat4_product_d(Inputs *in, size_t n);
void rust_math_mat4_transform_d(Inputs *in, size_t n);
void rust_math_mat4_inverse_d(Inputs *in, size_t n);
void rust_math_mat4_inverse_affine_d(Inputs *in, size_t n);
void rust_math_mat4_transpose_d(Inputs *in, size_t n);
void rust_math_mat4_determinant_d(Inputs *in, size_t n);
void rust_math_mat3_inverse_d(Inputs *in, size_t n);
void rust_math_quat_product_d(Inputs *in, size_t n);
void rust_math_quat_rotate_d(Inputs *in, size_t n);
void rust_math_quat_to_mat4_d(Inputs *in, size_t n);
void rust_math_quat_slerp_d(Inputs *in, size_t n);
void rust_math_vec3_normalize_d(Inputs *in, size_t n);
void rust_math_vec3_cross_d(Inputs *in, size_t n);
void rust_math_rotation_d(Inputs *in, size_t n);
void rust_math_look_at_d(Inputs *in, size_t n);
void rust_math_perspective_d(Inputs *in, size_t n);
void rust_math_mat4_transform_all(Inputs *in, size_t n);
void rust_math_mat4_transform_matrices(Inputs *in, size_t n);
void rust_math_mat4_affine_all(Inputs *in, size_t n);
void rust_math_mat4_transform_all_d(Inputs *in, size_t n);
void rust_math_mat4_transform_matrices_d(Inputs *in, size_t n);
void rust_math_mat4_affine_all_d(Inputs *in, size_t n);
void rust_math_vec3_normalize_all(Inputs *in, size_t n);
void rust_math_vec3_length_all(Inputs *in, size_t n);
void rust_math_vec3_transform_point(Inputs *in, size_t n);
void rust_math_vec3_transform_all(Inputs *in, size_t n);
void rust_math_vec3a_normalize_all(Inputs *in, size_t n);
void rust_math_vec3a_length_all(Inputs *in, size_t n);
void rust_math_vec3a_transform_point(Inputs *in, size_t n);
void rust_math_vec3a_transform_all(Inputs *in, size_t n);
void rust_math_vec3_normalize_all_d(Inputs *in, size_t n);
void rust_math_vec3_length_all_d(Inputs *in, size_t n);
void rust_math_vec3_transform_point_d(Inputs *in, size_t n);
void rust_math_vec3_transform_all_d(Inputs *in, size_t n);

// The maps of the get loops, built from in's keys before a comparison and freed after it.
void *cxx_map_new(const Inputs *in);
void cxx_map_free(void *map);
void *cxx_absl_map_new(const Inputs *in);
void cxx_absl_map_free(void *map);
void *rust_map_new_sip(const Inputs *in);
void *rust_map_new_fold(const Inputs *in);
void rust_map_free_sip(void *map);
void rust_map_free_fold(void *map);
void *zig_map_new(const Inputs *in);
void zig_map_free(void *map);

// The ordered maps of the get, walk and range loops, built before a comparison and freed after it: of in's wide keys,
// wide[k] mapped to k for every k below wide_count, and, for get_str, of in's identifiers, key i mapped to i.
void *cxx_ordered_new(const Inputs *in);
void cxx_ordered_free(void *map);
void *cxx_ordered_str_new(const Inputs *in);
void cxx_ordered_str_free(void *map);
void *cxx_absl_ordered_new(const Inputs *in);
void cxx_absl_ordered_free(void *map);
void *cxx_absl_ordered_str_new(const Inputs *in);
void cxx_absl_ordered_str_free(void *map);
void *rust_ordered_new(const Inputs *in);
void rust_ordered_free(void *map);
void *rust_ordered_str_new(const Inputs *in);
void rust_ordered_str_free(void *map);
void *zig_ordered_new(const Inputs *in);
void zig_ordered_free(void *map);
void *zig_ordered_str_new(const Inputs *in);
void zig_ordered_str_free(void *map);

// The sequences of the segmented list's at and iter loops, element_count elements 0 and up, built before a
// comparison and freed after it: libstdc++'s std::deque and Rust's Vec.
void *cxx_segmented_new(const Inputs *in);
void cxx_segmented_free(void *sequence);
void *rust_segmented_new(const Inputs *in);
void rust_segmented_free(void *sequence);

// The JSON works, on the document at in's text. The parse loops free each document and give the length of its root. The
// sums loops parse once and write in result JSON_VALUE for each value plus the bits of each number as a double, a sum
// that no order of an object's members changes, and in out_len the bytes of the keys and strings, decoded.
void yyjson_parse(Inputs *in, size_t n);
void yyjson_sums(Inputs *in, size_t n);
void yyjson_fields(Inputs *in, size_t n);
void yyjson_write_compact(Inputs *in, size_t n);
void *yyjson_new(const Inputs *in);
void yyjson_delete(void *doc);
void rust_json_parse(Inputs *in, size_t n);
void rust_json_sums(Inputs *in, size_t n);
void zig_json_parse(Inputs *in, size_t n);
void zig_json_sums(Inputs *in, size_t n);
void keep_freed_memory(void);

// The CSV works, on the rows of in's text. The read loops write in result CSV_ROW for each row plus the count of all
// fields, and in out_len the bytes of the fields: decoded by the crate, as they stand in the text by zsv's fast engine.
// The numbers loop writes in result the bits of the sum of columns CSV_NUMBERS and the next of all rows but the first.
void zsv_csv_read(Inputs *in, size_t n);
void rust_csv_read(Inputs *in, size_t n);
void rust_csv_numbers(Inputs *in, size_t n);
// The write loop writes the rows of in's map, which rust_csv_new reads from the text, and gives in result the bytes
// written. rust_csv_written gives the last text, valid until the next write.
void rust_csv_write(Inputs *in, size_t n);
void *rust_csv_new(const Inputs *in);
const char *rust_csv_written(const void *rows);
void rust_csv_free(void *rows);

// The TOML works, on the document at in's text, as the JSON works above. The sums loops write in result the count of
// values, the root and each table and array included, and in out_len the bytes of the keys and strings, decoded.
void tomlc17_parse(Inputs *in, size_t n);
void tomlc17_sums(Inputs *in, size_t n);
void rust_toml_parse(Inputs *in, size_t n);
void rust_toml_sums(Inputs *in, size_t n);

// The INI works, on the text at in's text. The read loops go over it n times, and write in result the last count of
// entries, or 0 on an error, and in out_len the bytes of their names and values. The sums loops do so once, and count
// the name of each entry's section too.
void inih_read(Inputs *in, size_t n);
void inih_sums(Inputs *in, size_t n);

// The XML works, on the document at in's text. The read loops go over the whole document n times, and write in result
// the last count of elements times XML_ELEMENT plus attributes; pugixml's, which builds a tree, the length of the
// root's name. The sums loops do so once, and write in out_len the bytes of the attributes' values and of the text,
// decoded. The events loop steps over the attributes and counts the elements alone. expat_accepts says whether expat
// finds a text of len bytes well-formed.
#define XML_ELEMENT ((uint64_t)1 << 32)
void expat_xml_read(Inputs *in, size_t n);
void expat_xml_sums(Inputs *in, size_t n);
bool expat_accepts(const char *text, size_t len);
void pugi_xml_read(Inputs *in, size_t n);
void pugi_xml_sums(Inputs *in, size_t n);
void rust_xml_read(Inputs *in, size_t n);
void rust_xml_events(Inputs *in, size_t n);
void rust_xml_sums(Inputs *in, size_t n);

// The Protocol Buffers works. The read loops go over the message at in's text n times. They write in result the sum of
// its numbers, a double by its bits, and in out_len PROTOBUF_FIELD for each field, a packed run counting as one, plus
// the bytes of its texts. The write loops write PROTOBUF_ITEMS items from in's map, or copy the map tile at in's text
// field by field, and give in result the bytes written; pz_written gives the last ones, valid until the next write.
// pz_accepts says whether protozero finds a message without groups right, as far as it looks without a schema.
void pz_read_items(Inputs *in, size_t n);
void pz_read_tile(Inputs *in, size_t n);
void pz_read_packed(Inputs *in, size_t n);
void pz_write_items(Inputs *in, size_t n);
void pz_copy_tile(Inputs *in, size_t n);
const char *pz_written(void);
bool pz_accepts(const char *text, size_t len);

// The works of generated Protocol Buffers code. The decode loops decode the message at in's text n times into what each
// side has for it, and write in result 1 when it is right. The encode loops write in's map, n times, and give in result
// the bytes written; the written functions give the last ones, valid until the next write. The new functions make that
// map from the message at in's text. upb's takes its schema, a FileDescriptorSet of one file, and the message's name
// there, and gives null when either is wrong. upb_messages_accept says whether upb finds a message right.
void *upb_messages_new(const Inputs *in, const char *schema, size_t schema_len, const char *name);
void upb_messages_free(void *messages);
void upb_messages_decode(Inputs *in, size_t n);
void upb_messages_encode(Inputs *in, size_t n);
const char *upb_messages_written(const void *messages);
bool upb_messages_accept(const void *messages, const char *text, size_t len);
void *rust_messages_new(const Inputs *in, bool is_tile);
void rust_messages_free(void *messages);
void rust_items_decode(Inputs *in, size_t n);
void rust_items_encode(Inputs *in, size_t n);
void rust_tile_decode(Inputs *in, size_t n);
void rust_tile_encode(Inputs *in, size_t n);
const char *rust_messages_written(const void *messages);

// Each side's sizeof(Inputs), which the same-answer tests compare.
size_t cxx_inputs_size(void);
size_t rust_inputs_size(void);
size_t zig_inputs_size(void);

#ifdef __cplusplus
}
#endif
