#include <stddef.h>
typedef int over_int __attribute__((aligned(16)));
typedef long under_long __attribute__((aligned(2)));
struct Header { char c; over_int n; };
#define SIZE(x) sizeof(x)
#define ALIGN(x) __alignof__(x)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define OFFSET(T, m) offsetof(T, m)
#define OBJECT(x) __builtin_object_size(&(x), 0)
#define PADDED(x) __typeof__(char[(sizeof(x) + __alignof__(x) - 1) / __alignof__(x) * __alignof__(x)])
#define FLAG(s) ((s).flag)
#define SAME(x, T) __builtin_types_compatible_p(__typeof__(x), T)
#define HOLDER(T) struct { char bytes[sizeof(T)]; T item; }
#define ARRAY_LIKE(T) __typeof__(char[sizeof(T)])
#define WIDTH 5
