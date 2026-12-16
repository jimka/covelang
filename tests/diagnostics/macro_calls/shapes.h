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
#define DECLARE_FN(name) int name(void) { return 1; }
#define STATEMENT(x) do { (void)(x); } while (0)
#define TAIL(x) ((x) + 1);
#define RUN(stmt) do { stmt; } while (0)
#define ID(x) x
#define CAT(a, b) a##b
#define HALF(x) ((_Float16)(x))
/* clang declares struct __NSConstantString_tag itself, which C cannot name */
typedef typeof(*(__NSConstantString *)0) ns_tag_t;
#define NS_LENGTH (ns.length)
#define ns_count length
/* a tag of the record's name written in a header is another, incomplete one, as in C */
struct __NSConstantString_tag *ns_named(void);
#endif
