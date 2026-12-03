// A C struct a Cove list fills, and a vector type wider than Cove models.
struct c_pt {
    int xy[2];
    int z;
};
typedef char wide __attribute__((vector_size(128)));
