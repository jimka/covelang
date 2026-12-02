// C types and macros Cove cannot type, and an enum without a name.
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
