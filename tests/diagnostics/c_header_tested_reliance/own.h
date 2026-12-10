// Repeats lower.h's count_t under its own test of COUNT_DEFINED and uses it: read alone, it declares count_t and
// everything else the C file gives it.
#ifndef COUNT_DEFINED
#define COUNT_DEFINED
typedef long count_t;
#endif
count_t own_value(void);
