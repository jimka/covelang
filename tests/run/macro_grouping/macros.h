#define SUM 1 + 2
#define WHOLE (1 + 2)
#define NEGATED -1
#define NEXT base + 1
#define ADDS(a, b) a + b
#define AFTER n + 1
static int data[4] = { 1, 2, 3, 4 };
static int *base = data;
#define TIMEOUT 60 * 1000
#define PICK(a, b) (a) < (b) ? (a) : (b)
struct Log { int level; };
static struct Log g_log = { 5 };
static void *current = &g_log;
#define LOG &g_log
#define CURRENT (struct Log *)current
typedef float Lanes __attribute__((vector_size(16)));
static Lanes lanes = { 1, 2, 3, 4 };
static Lanes *lanes_at = &lanes;
#define LANES *lanes_at
struct Num { int v; };
static struct Num num = { 7 };
static struct Num *num_at = &num;
#define NUM *num_at
#define FIRST 0
#define NOTHING ((void *)0)
#define LARGER(a, b) ((a) > (b) ? (a) : (b))
