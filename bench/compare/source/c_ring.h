// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The C contender of the deque comparisons (docs/performance.md): the ring buffer a C programmer writes, a power-of-two
// capacity with free-running head and tail counters, grown by realloc through the ring's address. Compiled as C by
// cove's build with the run's flags, as third_party/rapidhash.h is.
#pragma once                          // cove's generated files include it more than once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "foreign.h"

/** A ring of ints: tail - head elements from data[head & mask]; zero-initialized, it is empty with no block. */
typedef struct CRing {
    int *data;
    size_t head;                      // the front's counter; data[head & mask] is the front element
    size_t tail;                      // one past the back's counter
    size_t mask;                      // the capacity minus 1, once data is not null
} CRing;

/**
 * Doubles r's capacity, at least to 4: realloc, then the back run of a wrapped ring past the old end. Out of line, as
 * std's `_grow` is; unlike it, it takes the ring's address, as C code does.
 */
__attribute__((noinline)) static bool c_ring_grow(CRing *r) {
    size_t cap = r->data != NULL ? r->mask + 1 : 0;
    size_t len = r->tail - r->head;
    size_t grown = cap != 0 ? 2 * cap : 4;
    int *data = realloc(r->data, grown * sizeof(int));

    if (data == NULL) {
        return false;
    }

    size_t head = cap != 0 ? r->head & r->mask : 0;

    if (head + len > cap) {
        memcpy(data + cap, data, (head + len - cap) * sizeof(int));
    }

    *r = (CRing){ data, head, head + len, grown - 1 };

    return true;
}

/** Appends x at the back, growing first when full; false if realloc fails. */
static inline bool c_ring_push_back(CRing *r, int x) {
    if ((r->data == NULL || r->tail - r->head == r->mask + 1) && !c_ring_grow(r)) {
        return false;
    }

    r->data[r->tail++ & r->mask] = x;

    return true;
}

/** Puts x at the front, growing first when full; false if realloc fails. */
static inline bool c_ring_push_front(CRing *r, int x) {
    if ((r->data == NULL || r->tail - r->head == r->mask + 1) && !c_ring_grow(r)) {
        return false;
    }

    r->data[--r->head & r->mask] = x;

    return true;
}

/** Takes the front element off into *x; false when empty. */
static inline bool c_ring_pop_front(CRing *r, int *x) {
    if (r->tail == r->head) {
        return false;
    }

    *x = r->data[r->head++ & r->mask];

    return true;
}

/** The address of element i, counted from the front. */
static inline const int *c_ring_at(const CRing *r, size_t i) {
    return &r->data[(r->head + i) & r->mask];
}
