#define LEN 4
#define PICK(a, b) ((a) > (b) ? (a) : (b))
extern int count;
#define COUNT count
#define SPACE(x) ((x) + 4)
static const int k = 5;
#define K k
#define KSPACE(x) ((x) + k)
extern const int far;
#define FAR far
static const volatile int noisy = 5;
#define NOISY noisy
int side(void);
#define SIDE (side(), 5)
#define HALF(x) ((x) * 0.5)
#define COVE_NAME cove_name
#define WIRE_ROOM(n) ((n) * sizeof(wire_word))
#define ID(x) (x)
