struct Wrap { int *p; };
typedef union { int *ints; const long *longs; struct Wrap wrap; } Target __attribute__((__transparent_union__));
union [[gnu::transparent_union]] Spelled { int *ints; unsigned *units; };
typedef const void *Reader(Target);
static inline const void *target_address(Target t) { return t.ints; }
static inline const void *spelled_address(union Spelled s) { return s.ints; }
