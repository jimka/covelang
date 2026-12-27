#include <stddef.h>

struct opaque;
struct cell { int value; int flag : 3; const int *seen; _Atomic int hits; };
enum mode { MODE_A = 1, MODE_B = 4 };
typedef float lanes4 __attribute__((ext_vector_type(4)));
typedef int mask4 __attribute__((ext_vector_type(4)));

#define CELL(c) ((c).value)
#define FLAG(c) (c).flag
#define CURRENT (*current_cell())
#define ZERO 0
#define EMPTY_POINTER ((void *)0)
#define AT(x) x[0]
#define TARGET(x) *x
#define VALUE(x) x->value
#define THROUGH(x) AT(x)
#define BYTES(x) (char *)x
#define NEXT p + 1
#define SAME(x) x == 9
#define ROW n + rows
#define SCALE(x) (int){3} x
#define SHADOW(x) __extension__({ int p = 4; x; })
#define BOTH(a, b) a[0] + (b)
#define DROP(a, b) 0
#define STORE(x) do { x; } while (0)
#define NAMED(name, value) int name = value
#define SELECT(a, op, b) a op b
#define KEEP(x) x
#define EMPTY
#define LATER(x) x EMPTY
#define PICK(n) A##n
#define CHOSEN() AT
#define MEMBER(x) x.value
#define FIXED(name, number) constexpr int name = number
#define SUM(first, ...) first + sum(0, __VA_ARGS__)

static constexpr int NOTHING = 0;

static inline int sum(int start, int more) { return start + more; }

static inline struct cell *current_cell(void) { static struct cell c; return &c; }
static inline struct opaque *no_opaque(void) { return (struct opaque *)0; }
