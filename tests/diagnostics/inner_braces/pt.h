// A C struct a Cove list fills, and a vector type wider than Cove models.
struct c_pt {
    int xy[2];
    int z;
};
typedef char wide __attribute__((vector_size(128)));
#define FIRST 0
#define WORD(i) words[i]
#define WORD0 words[0]
static char header_word[8];
#define HEADER_WORD header_word
#define FIRST_OF(a, b) a
#define KIND(x) _Generic((x), int: "int", default: "other")
