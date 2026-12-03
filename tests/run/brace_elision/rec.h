// A C struct with an array member and an anonymous union, filled by brace elision from a Cove list.
struct c_rec {
    int a[2];
    union {
        int i;
        float f;
    };
    int z;
};
