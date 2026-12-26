#ifndef S_H
#define S_H
struct s { double a; double b; };
struct twin { int n; };
struct passed { double a; };
struct point { int w; };
#endif
struct opaque { int hidden; };
struct opaque *make_opaque(void);
