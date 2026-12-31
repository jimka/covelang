// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tomlc17's loops for the TOML works (docs/performance.md), on the document at in->text. run.py compiles tomlc17.c with
// the run's flags beside this file.
#include "../source/foreign.h"

#include <atomic>

#include "tomlc17.h"

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** Adds what foreign.h's TOML sums loops count of a value, and of all in it, to in. */
void add_sums(Inputs *in, const toml_datum_t &value) {
    in->result++;

    if (value.type == TOML_STRING) {
        in->out_len += (size_t)value.u.str.len;
    } else if (value.type == TOML_ARRAY) {
        for (int32_t i = 0; i < value.u.arr.size; i++) {
            add_sums(in, value.u.arr.elem[i]);
        }
    } else if (value.type == TOML_TABLE) {
        for (int32_t i = 0; i < value.u.tab.size; i++) {
            in->out_len += (size_t)value.u.tab.len[i];
            add_sums(in, value.u.tab.value[i]);
        }
    }
}

}  // namespace

/** toml_parse of in->text and toml_free, n times; the members of the last document's root. */
extern "C" void tomlc17_parse(Inputs *in, size_t n) {
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        toml_result_t result = toml_parse(in->text, (int)in->text_len);
        len = result.ok ? (size_t)result.toptab.u.tab.size : 0;
        keep(&len);
        toml_free(result);
    }

    in->result = len;
}

/** What foreign.h's TOML sums loops say, of the document that tomlc17 reads. */
extern "C" void tomlc17_sums(Inputs *in, size_t) {
    toml_result_t result = toml_parse(in->text, (int)in->text_len);
    in->result = 0;
    in->out_len = 0;

    if (result.ok) {
        add_sums(in, result.toptab);
    }

    toml_free(result);
}
