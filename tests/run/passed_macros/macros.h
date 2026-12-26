#include <stddef.h>
#define STR(x) #x
#define STR_ALL(...) #__VA_ARGS__
#define BYTES(x) sizeof(#x)
#define ALIAS STR
#define CAT(a, b) a##b
#define ADD_N(x) (x + n)
#define ADD_ONE(x) (x + 1)
#define TYPE_SIZE(T) sizeof(T)
#define OFFSET(T, m) offsetof(T, m)
#define PASS(m, x) m(x)
#define PASS_TWO(m, x, y) m(x, y)
#define PASS_ALL(m, ...) m(__VA_ARGS__)
#define AND_VALUE(m, x) sizeof(m(x)) + sizeof(x)
#define CAST_SUM(t, a, b) ((t)a + (b))
#define CAST_LIST(t, a, b) { (t)a, b }
