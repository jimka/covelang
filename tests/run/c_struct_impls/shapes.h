// A C header for the c_struct_impls tests: a struct named by its tag, one named only by a typedef, an opaque one that
// the header declares but never defines, and a macro that expands to a pointer to a struct.
#ifndef SHAPES_H
#define SHAPES_H

struct cpair {
    int a;
    int b;
};

typedef struct {
    int w;
    int h;
} csize;

typedef struct handle handle;

[[maybe_unused]] static struct cpair first_pair = { 7, 8 };

#define FIRST_PAIR (&first_pair)

#endif
