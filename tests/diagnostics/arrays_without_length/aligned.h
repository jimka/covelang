#define ALO(x) [__alignof__(x)] = 1
struct Flexible {
    int n;
    int d[];
};
