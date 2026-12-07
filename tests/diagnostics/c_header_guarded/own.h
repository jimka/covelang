// Compiles alone, and declares count_t, LIMIT and struct span there; after lower.h its guards skip them.
#ifndef COUNT_DEFINED
#define COUNT_DEFINED
typedef long count_t;
#endif
#ifndef LIMIT
#define LIMIT 8
#endif
#ifndef SPAN_DEFINED
#define SPAN_DEFINED
struct span { int first; int last; };
#endif
int own_value(void);
