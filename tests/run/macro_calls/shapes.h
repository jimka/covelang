#ifndef SHAPES_H
#define SHAPES_H
#include <stdlib.h>
struct vec_int { int n; int *items; };
#define VEC(T) struct vec_##T
#define FIRST(list) ((list)[0])
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MAKE_DIV() div(17, 5)
#define DECLARE_COUNTER(name) int name = 0
#define DECLARE_INIT(name, value) int name = (value)
#define DECLARE_AFTER(v, name) int tmp = (v), name [[maybe_unused]]
#define DECLARE_FN(name) int name(void) { return 1; }
#define STATEMENT(x) do { (void)(x); } while (0)
#define CAT(a, b) a##b
#endif
