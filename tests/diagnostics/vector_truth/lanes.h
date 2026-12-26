typedef float X4f __attribute__((ext_vector_type(4)));
typedef int X4i __attribute__((ext_vector_type(4)));
typedef int V4i __attribute__((vector_size(16)));
extern X4f xf;
extern X4i xi;
extern V4i vi;
#define NOT(x) !x
