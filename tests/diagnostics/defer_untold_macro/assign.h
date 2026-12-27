static int kept = 1;
#define SET(p) (*(p) = kept)
#define THROUGH(p) SET(p)
#define OWN(p) do { int kept = 5; *(p) = kept; } while (0)
