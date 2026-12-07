// count_t, LIMIT, struct span and cont_t, each under a guard that own.h, needy.h or cont.h repeats.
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
typedef int lower_t;
int lower_value(void);
#ifndef CONT_DEFINED
#define CONT_DEFINED
typedef long cont_t;
#endif
