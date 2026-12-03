// A scalar type Cove cannot see, an aggregate it cannot see, functions returning them, and a brace-list macro.
typedef _Float16 half;
half make_half(void);
typedef char wide __attribute__((vector_size(128)));
wide make_wide(void);
#define PAIR_INIT { 1, 2 }
