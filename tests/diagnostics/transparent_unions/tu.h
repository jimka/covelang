struct Wrap { int *p; };
struct Other { int *p; };
typedef union { int *ints; const long *longs; struct Wrap wrap; } Target __attribute__((__transparent_union__));
typedef const void *Reader(Target);
static inline const void *target_address(Target t) { return t.ints; }
typedef union { int *ints; long *longs; } Plain __attribute__((aligned(8)));
static inline const void *plain_address(Plain p) { return p.ints; }
typedef float Lanes8 __attribute__((vector_size(32)));
typedef union { Lanes8 *wide; } Wide __attribute__((__transparent_union__));
static inline const void *wide_address(Wide w) { return w.wide; }
