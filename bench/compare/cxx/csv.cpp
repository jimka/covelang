// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// zsv's loop for the CSV read work (docs/performance.md), on in->text. run.py compiles zsv.c with the run's flags
// beside this file.
#include "../source/foreign.h"

#include <atomic>
#include <cstring>

// zsv.h is C alone: C++ has no `restrict`, and needs the linkage said.
#define restrict __restrict
extern "C" {
#include "zsv.h"
}
#undef restrict

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** What one pass reads and counts. */
struct Pass {
    const char *text;
    size_t left;
    zsv_parser parser;
    uint64_t counts;
    size_t bytes;
};

/** Gives zsv the next bytes of the text, as fread does. zsv always copies its input into its own buffer. */
size_t read_text(void *out, size_t size, size_t count, void *stream) {
    Pass *pass = static_cast<Pass *>(stream);
    size_t n = size * count < pass->left ? size * count : pass->left;
    std::memcpy(out, pass->text, n);
    pass->text += n;
    pass->left -= n;

    return n / size;
}

/** Counts a row and its fields' bytes. */
void count_row(void *context) {
    Pass *pass = static_cast<Pass *>(context);
    size_t fields = zsv_cell_count(pass->parser);
    pass->counts += CSV_ROW + fields;

    for (size_t i = 0; i < fields; i++) {
        pass->bytes += zsv_get_cell(pass->parser, i).len;
    }
}

}  // namespace

/** Every row of in->text by zsv's fast engine, n times; the counts and bytes foreign.h says. */
extern "C" void zsv_csv_read(Inputs *in, size_t n) {
    static unsigned char buffer[1 << 18];  // 256 KiB, zsv's own default
    Pass pass = {};

    for (size_t i = 0; i < n; i++) {
        pass = {in->text, in->text_len, nullptr, 0, 0};
        zsv_opts options = {};
        options.read = read_text;
        options.stream = &pass;
        options.row_handler = count_row;
        options.ctx = &pass;
        options.buff = buffer;
        options.buffsize = sizeof(buffer);
        options.scan_engine = ZSV_SCAN_ENGINE_FAST;
        pass.parser = zsv_new(&options);

        while (zsv_parse_more(pass.parser) == zsv_status_ok) {
        }

        zsv_finish(pass.parser);
        zsv_delete(pass.parser);
        keep(&pass);
    }

    in->result = pass.counts;
    in->out_len = pass.bytes;
}
