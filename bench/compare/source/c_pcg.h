// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The C contender of the random bits comparison (docs/performance.md): PCG64 DXSM, NumPy's recommended PCG64DXSM,
// the generator std::random's choice of xoshiro256++ was measured against, so the choice can be checked again on any
// machine. Its step and output follow NumPy's pcg64.h (pcg_cm_random_r, MIT), from O'Neill's PCG. Compiled as C by
// cove's build with the run's flags, as c_ring.h is.
#pragma once                          // cove's generated files include it more than once
#include <stdint.h>

/** PCG64's 128-bit state and its increment, which is odd. */
typedef struct C_Pcg64 {
    unsigned __int128 state;
    unsigned __int128 inc;
} C_Pcg64;

/** PCG's "cheap multiplier", one 64-bit constant for both the step and the DXSM output, as NumPy's pcg64.h. */
static const uint64_t C_PCG_MULTIPLIER = 0xda942042e4dd58b5u;

/** The next of four SplitMix64 steps from *seed, with the constants of std::random's make. */
static inline uint64_t c_pcg64_splitmix(uint64_t *seed) {
    *seed += 0x9E3779B97F4A7C15u;    // SplitMix64's golden-ratio increment
    uint64_t z = *seed;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;    // SplitMix64's first mixer
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;    // and its second

    return z ^ (z >> 31);
}

/** Seeds g: its state from the first two of four SplitMix64 steps of seed, its increment from the last two, odd. */
static inline void c_pcg64_seed(C_Pcg64 *g, uint64_t seed) {
    uint64_t s0 = c_pcg64_splitmix(&seed);
    uint64_t s1 = c_pcg64_splitmix(&seed);
    uint64_t s2 = c_pcg64_splitmix(&seed);
    uint64_t s3 = c_pcg64_splitmix(&seed);

    g->state = (unsigned __int128)s0 << 64 | s1;
    g->inc = ((unsigned __int128)s2 << 64 | s3) | 1;    // an LCG's increment must be odd for the full period
}

/** The next 64 bits: DXSM's output of the state before the step, then the LCG step, as NumPy's pcg_cm_random_r. */
static inline uint64_t c_pcg64_next(C_Pcg64 *g) {
    uint64_t hi = (uint64_t)(g->state >> 64);
    uint64_t lo = (uint64_t)g->state | 1;    // DXSM multiplies by the low half made odd

    hi ^= hi >> 32;                          // DXSM: xorshift by half the word
    hi *= C_PCG_MULTIPLIER;
    hi ^= hi >> 48;                          // then by three quarters of it
    hi *= lo;
    g->state = g->state * C_PCG_MULTIPLIER + g->inc;

    return hi;
}
