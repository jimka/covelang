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
#define PICK(i) ((i) ? width : width)
#define FIELD(i) (cursor[i])
#define LEN(p) ((p)->width)
#define BUMP(i) do { cursor += (i); } while (0)
extern long width;
struct box { int width; };
struct shelf { struct box *top; };
static inline struct box *header_box(void) { static struct box box = { 5 }; return &box; }
#define CHECKED_BOX(i) (crates[i].width ? header_box() : header_box())
#define PICK_BOX(i, p) (crates[i].width ? (p) : (p))
#define PICK_OUTER(i) (crates[i].width ? outer_box : outer_box)
#define TOP_OR(s, i) (crates[i].width ? (s)->top : (s)->top)
#define CRATE(i) (crates[i].width)
#define CRATE_0 (crates[0].width)
#endif
