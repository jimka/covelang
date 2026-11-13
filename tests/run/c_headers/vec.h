// A C header for the c_headers test: a typedef name cove knows only from here, and a struct with an anonymous member.
#ifndef VEC_H
#define VEC_H

typedef struct Vec {
    int x;
    int y;
    union {
        int tag;
        unsigned bits;
    };
} Vec;

static inline Vec *vec_first(Vec *list) {
    return list;
}

#endif
