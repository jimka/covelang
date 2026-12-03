// A member that a function-like macro replaces, and a macro that names a variable a local may hide.
struct pt { int v[2]; };
#define at(i) v[i]
extern long cursor;
#define CUR cursor
#define HERE here
