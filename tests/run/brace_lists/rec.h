// A C struct with an array member and an anonymous union, filled from a Cove list with its inner braces.
struct c_rec {
    int a[2];
    union {
        int i;
        float f;
    };
    int z;
};
