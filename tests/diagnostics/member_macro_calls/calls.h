// A member that a function-like macro replaces, one it hides, and a call Cove cannot type.
struct pt { int v[2]; };
#define at(i) v[i]
struct ops { int (*twice)(int); };
#define twice(x) ((x) * 2)
#define CAT(a, b) a##b
#define APPLY(f, x) f(x)
