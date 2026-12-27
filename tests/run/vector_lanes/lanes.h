#include <stdint.h>
typedef long long wide __attribute__((vector_size(16)));
typedef float lanes __attribute__((vector_size(16)));
typedef char letters __attribute__((vector_size(16)));
static inline wide sum(wide a, wide b) { return a + b; }
#define ITEM(x) x[0]
