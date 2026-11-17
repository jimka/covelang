// A C header for the c_struct_impl_targets test: names that do not denote an unqualified struct.
union cunion {
    int i;
    float f;
};

typedef union cunion cunion;
typedef int cint;

struct cpair {
    int a;
    int b;
};

typedef struct cpair *cpair_ptr;
typedef const struct cpair cpair_const;
