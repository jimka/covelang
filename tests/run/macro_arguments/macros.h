// `signed char`, as whether plain `char` is signed depends on the target.
#define AS_CHAR(x) (signed char)x
#define CHAR_OF(x) ((signed char)(x))
#define THROUGH(x) AS_CHAR(x)
#define KEEP(x) (x)
#define ALONE(x) x
#define AT(x) x[0]
#define NEGATIVE(x) -x
#define SIZE(x) sizeof x
#define VALUE(x) x.v
#define TWICE(x) x + x
#define AS_INT(x) (int)x
#define LONG_SUM 1 + 0x100000000
#define MORE(x) (x + 7)
#define IS_128(x) (x == 128)
static int data[4] = { 10, 20, 30, 40 };
static int *base = data;
static int counter;
#define STEPPED(x) (counter++, (signed char)x)
struct Num { int v; };
#define LONG_OF(x) (long)x
#define TIMES(x, y) x * y
#define DOUBLE(x) x * 2
#define NSUM n + 2
#define PLUS(x) 1 + x
#define CHOOSE(a, b, c) a ? b : c
#define PAIR counter++, counter += 2
#define LISTED c, l
#define FIRST_OF(x, ...) x
#define FIRST(args) FIRST_OF(args)
#define AND_MORE(x, ...) x __VA_OPT__(+ (char)__VA_ARGS__)
#pragma clang diagnostic ignored "-Wgnu-conditional-omitted-operand"
#define OTHERWISE(x, y) x ?: y
