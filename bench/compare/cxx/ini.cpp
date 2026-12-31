// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// inih's loops for the INI works (docs/performance.md), on the text at in->text. run.py compiles ini.c beside this
// file, with the options that make it read std::ini's default dialect.
#include "../source/foreign.h"

#include <atomic>
#include <cstring>

#include "ini.h"

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** What the handlers count. */
struct Counts {
    uint64_t entries = 0;
    size_t bytes = 0;
};

/** Counts an entry, with the bytes of its name and value. inih gives texts without a length. */
int count_entry(void *user, const char *, const char *name, const char *value) {
    Counts *counts = static_cast<Counts *>(user);
    counts->entries++;
    counts->bytes += strlen(name) + strlen(value);

    return 1;
}

/** Counts an entry as count_entry does, with the bytes of its section's name too. */
int count_all(void *user, const char *section, const char *name, const char *value) {
    static_cast<Counts *>(user)->bytes += strlen(section);

    return count_entry(user, section, name, value);
}

/** Reads in->text once with a handler and writes what it counted in in; no entry when inih reports an error. */
void read(Inputs *in, ini_handler handler) {
    Counts counts;
    int error = ini_parse_string_length(in->text, in->text_len, handler, &counts);
    in->result = error == 0 ? counts.entries : 0;
    in->out_len = counts.bytes;
}

}  // namespace

/** ini_parse_string_length of in->text, n times; what foreign.h's INI read loops say. */
extern "C" void inih_read(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        read(in, count_entry);
        keep(in);
    }
}

/** What foreign.h's INI sums loops say. */
extern "C" void inih_sums(Inputs *in, size_t) {
    read(in, count_all);
}
