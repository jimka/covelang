#define TWICE(x) ((x) * 2)
#define APPLY(f, x) f(x)
#define ID(x) x

static inline int use(int x) {
    return x;
}

static inline int halve(int x) {
    return x / 2;
}

#define halve(x) ((x) / 2)
