#ifdef HUGE
#define TWO 1 + 1
#define SUM (1 + 1)
#define MINUS -1
#define CAST (int)2
#define count_t 1
#define size_kind 4
#define SIZE sizeof(int)
#else
#define TWO 2
#define SUM 2
#define MINUS (-1)
#define CAST 2
#define count_t 2
#define size_kind 4
#define SIZE sizeof(unsigned)
#endif
#define SUFFIX(x) x##_t
#define INIT(x) x##_init()
#define KIND(x) x##_kind
