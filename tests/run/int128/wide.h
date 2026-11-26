// A C header for the int128 test: a struct member and functions whose types are typedefs of __int128.
#ifndef WIDE_H
#define WIDE_H

// __extension__ because gcc's -pedantic-errors rejects __int128 in a header that is not a system header.
__extension__ typedef unsigned __int128 wide_t;
__extension__ typedef __int128 signed_wide_t;

typedef struct Acc {
    wide_t sum;
} Acc;

static inline wide_t wide_square(unsigned long long x) {
    return (wide_t)x * x;
}

static inline signed_wide_t wide_negate(long long x) {
    return -(signed_wide_t)x;
}

#endif
