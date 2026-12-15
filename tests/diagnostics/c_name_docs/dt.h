/* Twice its argument. */
int twice(int x);
int log_to(const char *format, ...);
struct pair { int a; int b; };
typedef struct { long q; } box_t;
typedef struct pair pair_t;
typedef long count_t;
enum mode { READ, WRITE };
#define LIMIT 4
#define SQ(x) ((x) * (x))
#define TWO_FIELDS int c; int d;
struct quad { TWO_FIELDS };
#define LENS struct sized { int len; }; struct other { int len; }; int len(const struct sized *s);
LENS
typedef struct sized sized_t;
