// A function with internal linkage, which no other translation unit's declaration of its name meets.
static inline double min_of(double a, double b) {
    return a < b ? a : b;
}
