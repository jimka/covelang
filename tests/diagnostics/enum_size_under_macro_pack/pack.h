#define PACKED _Pragma("pack(1)")
#define PRAGMA(x) DO_PRAGMA(x)
#define DO_PRAGMA(x) _Pragma(#x)
#define TIGHT pack(1)
#define QUIET _Pragma("clang diagnostic push")
#define CHECK(x) unpack_id(x)
static inline int unpack_id(int x) {
    return x;
}
