// A C header for the vector_types test: a vector typedef in gcc's attribute form and a function over it.
#ifndef SIMD_H
#define SIMD_H

typedef float f4 __attribute__((vector_size(16)));

static inline f4 f4_scale(f4 v, float k) {
    return v * k;
}

#endif
