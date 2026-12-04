// C types and macros Cove cannot type, and an enum without a name, whose type libclang reads with it.
_Float16 half_get(void);
struct hs { _Float16 h; };
typedef _Float16 half;
#define DECLARE_LIKE(name, like) typeof(like) name
struct mm { int a; };
#define broken a.b
struct box { enum { BOX_A, BOX_B } kind; };
extern enum { LONE_A } lone;
#define FIVE 5
#define NOTHING ((void *)0)
#define badcall(x) a.zz(x)
#define T_LOCAL t
#define LOC_TWICE (loc * 2)
int count_get(void);
#define ID(x) (x)
enum { width = 4 };
#define WIDTH width
#define NOP ((void)0)
#define LOCAL_N lone_n
#define LOCAL_Z lone_z
#define NAMES_RED red_local
#define HALF_LOCAL hl
