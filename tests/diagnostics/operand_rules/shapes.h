#define DROPPED(x) 0
#define USED(x) (x)
#define WIDTH (sizeof(int))
#define NEXT(p) ((p) + 1)
#define SPAN 4
#define PLACED(x, y) x[y]
#define BYTES(x) (char *)x
#define KEPT(l, r) l = r
#define OR(a, b) a || b
#define RESULT(x) do { if (x) break; else (void)(1 ? 0 : x); } while (0)
struct pair { int a, b; };
#define LITERAL (struct pair){ 1, 2 }
#define AT(x) x[0]
#define BOTH(a, b) a[0] + (b)
#define ZERO 0
#define TOTAL 1 + 2
#define PLUS(x) (x + 0)
#define VALUE(x) x.a
static inline int whole(int i) { return i; }
#define FLAG(c) (c).a
#define WIDE(c) (c).wide
struct bits { unsigned a : 3; const int wide; };
#define STORE(x) do { x; } while (0)
#define NAMED(name, value) int name = value
#define ROW 1 + shared
extern int *_Atomic shared;
extern _Float16 half;
enum side { LEFT, RIGHT };
#define ONE 1
#define ADDED(x) 1 + (x)
