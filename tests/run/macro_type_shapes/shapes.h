#pragma once

struct Forward;

#define VECTOR(T) struct { unsigned long n; T *items; }
#define POINTER(T) T *
#define PAIR(A, B) struct { A first; B second; }
#define BUFFER(n) struct { int len; char bytes[n]; }
#define NAMED(tag, T) struct tag { T x; }
#define ARRAY(T, n) struct { T items[n]; int len; }

#define EMB(T) struct { char d[sizeof(struct { T x; int y; })]; }

typedef long foo_x;

#define FORMED(name) struct { name##_x v; char sized[sizeof(name##_x)]; }

#define SIZED(T) struct { char d[2][sizeof(T)]; }

struct Aligned { int a; };
#define RAW(T) __typeof__(char[sizeof(T)])

struct plain { int x; };

#define VALUE(p) ((p)->v)
#define SAME(x) (x)
#define ITEM(vector, i) ((vector).items[(i)])
