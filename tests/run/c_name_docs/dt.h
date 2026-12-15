/* Twice its argument. */
static inline int twice(int x) { return 2 * x; }
static inline int log_to(const char *format, ...) { return format[0]; }
struct pair { int a; int b; };
typedef struct { long q; } box_t;
typedef long count_t;
enum mode { READ, WRITE };
#define LIMIT 4
#define SQ(x) ((x) * (x))
