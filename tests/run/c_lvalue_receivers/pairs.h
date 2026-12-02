// A C header for the c_lvalue_receivers test: a global, macros that expand to an lvalue or to a value, and a vector
// global (spec 3.4 step 6).
#ifndef PAIRS_H
#define PAIRS_H

struct cpair {
    int a;
    int b;
};

[[maybe_unused]] static struct cpair first_pair = { 1, 2 };
[[maybe_unused]] static struct cpair g_pairs[2] = { { 3, 4 }, { 5, 6 } };

[[maybe_unused]] static struct cpair make_pair(void) {
    return (struct cpair){ 7, 8 };
}

typedef float cfloat4 __attribute__((vector_size(16)));

[[maybe_unused]] static cfloat4 first_vec = { 1, 2, 3, 4 };

#define FIRST (g_pairs[0])
#define ONE 1
#define PAIR_AT(i) (g_pairs[i])
#define GET() (make_pair())

#endif
