#ifndef S_H
#define S_H
struct s { double a; double b; };
#endif
struct opaque { int hidden; };
struct opaque *make_opaque(void);
