typedef long long wide __attribute__((vector_size(16)));
typedef float lanes __attribute__((vector_size(16)));
static inline lanes doubled(lanes v) { return v + v; }
union __attribute__((transparent_union)) either { lanes f; int i; };
static inline int taken(union either e) { return e.i; }
#define SAME(x) (x)
#define ITEM(x) x[0]
