typedef float X4f __attribute__((ext_vector_type(4)));
typedef int X4i __attribute__((ext_vector_type(4)));
static X4f xf = { 0, 2, 3, 4 };
static X4i xi = { 1, 0, -1, 0 };
struct HX { X4f v; };
#define ID(x) (x)
