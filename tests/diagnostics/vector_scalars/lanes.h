#define HALF 0.5
#define TENTH 0.1
#define SUM 0.1 + 0.5
typedef float X4f __attribute__((ext_vector_type(4)));
typedef float G4f __attribute__((vector_size(16)));
struct shape { double scale; G4f place; };
