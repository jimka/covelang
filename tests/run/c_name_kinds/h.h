// A typedef and a function-like macro of one name: C reads the macro only where `(` follows the name.
typedef int T;
#define T(x) ((x) + 1)

struct P {
    int v;
};

typedef struct P Thing;
#define Thing(x) ((struct P){ (x) })
