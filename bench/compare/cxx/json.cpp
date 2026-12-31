// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// yyjson's loops for the JSON works (docs/performance.md), on the document at in->text. run.py compiles yyjson.c with
// the run's flags beside this file.
#include "../source/foreign.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

#include "yyjson.h"

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** Adds what json_sums counts of a value, and of all in it, to in. */
void add_sums(Inputs *in, yyjson_val *value) {
    in->result += JSON_VALUE;

    if (yyjson_is_num(value)) {
        double number = yyjson_get_num(value);
        uint64_t bits;
        std::memcpy(&bits, &number, sizeof(bits));
        in->result += bits;
    } else if (yyjson_is_str(value)) {
        in->out_len += yyjson_get_len(value);
    } else if (yyjson_is_arr(value)) {
        size_t i, count;
        yyjson_val *item;
        yyjson_arr_foreach(value, i, count, item) { add_sums(in, item); }
    } else if (yyjson_is_obj(value)) {
        size_t i, count;
        yyjson_val *key, *member;
        yyjson_obj_foreach(value, i, count, key, member) {
            in->out_len += yyjson_get_len(key);
            add_sums(in, member);
        }
    }
}

}  // namespace

/** yyjson_read of in->text and yyjson_doc_free, n times; the items or members of the last document's root. */
extern "C" void yyjson_parse(Inputs *in, size_t n) {
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        yyjson_doc *doc = yyjson_read(in->text, in->text_len, 0);
        len = yyjson_get_len(yyjson_doc_get_root(doc));
        keep(&len);
        yyjson_doc_free(doc);
    }

    in->result = len;
}

/** What json_sums says, of the document that yyjson reads. */
extern "C" void yyjson_sums(Inputs *in, size_t) {
    yyjson_doc *doc = yyjson_read(in->text, in->text_len, 0);
    in->result = 0;
    in->out_len = 0;

    if (doc != nullptr) {
        add_sums(in, yyjson_doc_get_root(doc));
    }

    yyjson_doc_free(doc);
}

/** yyjson_read, then a yyjson_obj_get for each field of json_fields, n times. */
extern "C" void yyjson_fields(Inputs *in, size_t n) {
    uint64_t sum = 0;

    for (size_t k = 0; k < n; k++) {
        yyjson_doc *doc = yyjson_read(in->text, in->text_len, 0);
        yyjson_val *statuses = yyjson_obj_get(yyjson_doc_get_root(doc), "statuses");
        size_t i, count;
        yyjson_val *status;
        sum = 0;
        yyjson_arr_foreach(statuses, i, count, status) {
            sum += yyjson_get_uint(yyjson_obj_get(status, "id"));
            sum += yyjson_get_len(yyjson_obj_get(status, "text"));
            sum += yyjson_get_len(yyjson_obj_get(yyjson_obj_get(status, "user"), "screen_name"));
            sum += yyjson_get_uint(yyjson_obj_get(status, "retweet_count"));
        }
        keep(&sum);
        yyjson_doc_free(doc);
    }

    in->result = sum;
}

/** yyjson_write, compact, of the document at in->map and free, n times; the last text's length. */
extern "C" void yyjson_write_compact(Inputs *in, size_t n) {
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        char *text = yyjson_write((yyjson_doc *)in->map, 0, &len);
        keep(text);
        std::free(text);
    }

    in->result = len;
}

/** The document of in->text for yyjson_write_compact. */
extern "C" void *yyjson_new(const Inputs *in) { return yyjson_read(in->text, in->text_len, 0); }

/** Frees what yyjson_new gave. */
extern "C" void yyjson_delete(void *doc) { yyjson_doc_free((yyjson_doc *)doc); }

/**
 * Lets this process's malloc keep the memory it frees, for every contender alike. By default glibc returns blocks of a
 * document's size to the kernel at each free, so that a parse's time is mostly the page faults of the next one.
 */
extern "C" void keep_freed_memory(void) {
    mallopt(M_MMAP_THRESHOLD, 1 << 30);  // 1 GiB, above every block here
    mallopt(M_TRIM_THRESHOLD, 1 << 30);
}
