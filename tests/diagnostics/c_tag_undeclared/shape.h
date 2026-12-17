// A C header for the c_tag_undeclared test: it only declares struct shape, and declares a function that returns one
// and a variable of it, which C allows in declarations.
struct shape;
struct shape made(void);
extern struct shape outside;
