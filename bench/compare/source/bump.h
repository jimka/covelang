// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The C contender of the arena works (docs/performance.md): a bump allocator over one buffer as C programs write one,
// an offset and a capacity, which arena_test.cove compiles with std's flags.
#pragma once                          // cove's generated headers include it more than once
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

/** A buffer of cap bytes at base, of which the first used are allocated; used = 0 frees everything. */
typedef struct Bump {
    char *base;
    size_t used;
    size_t cap;
} Bump;

/** size bytes aligned to align, a power of two, after the last allocation; aborts when they do not fit. */
static inline void *bump_alloc(Bump *b, size_t size, size_t align) {
    size_t start = (b->used + align - 1) & ~(align - 1);

    if (start > b->cap || size > b->cap - start) {
        fputs("bump: out of memory\n", stderr);
        abort();
    }

    b->used = start + size;

    return b->base + start;
}
