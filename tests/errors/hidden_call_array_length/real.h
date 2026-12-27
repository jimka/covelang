#define ID(x) x

static inline int real(int x) {
    return x;
}

#define real(x) ((x) + 1)
