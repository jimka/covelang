// A scalar type Cove cannot see, an aggregate it cannot see, functions returning them, and brace-list macros.
typedef _Float16 half;
half make_half(void);
typedef char wide __attribute__((vector_size(128)));
wide make_wide(void);
#define PAIR_INIT { 1, 2 }
#define WORDS_INIT { "a", "b" }
extern int more;
#define PAIR_AND_MORE { 1, 2 }, more
enum { LIMIT = 4 };
#define FIX(t, x, y) { .a = (t)x + (y) }
#define FIXED(t, a, b) ((t)a + (b))
struct Tagged { int a; };
#define TAG_SIZE(tag) { .a = sizeof(struct tag) }
