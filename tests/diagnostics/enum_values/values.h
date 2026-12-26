#define ID(x) (x)
#define USES_K (K + 1)
#define ADDK(x) (K * 0 + K + (x))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
struct Point { int x; int y; };
#define KIND(x) _Generic((x), struct Point: 1, default: 2)
#define ROUND_UP(n, m) (((n) + (m) - 1) / (m) * (m))
