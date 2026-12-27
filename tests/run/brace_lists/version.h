#define VERSION "1.2"
#define ID(x) x
#define TEXT(x) #x
#define EXPANDED(x) TEXT(x)
#define FIRST(a, b) a
#define ALLOC(x) __builtin_malloc(sizeof(x))
#define KIND(x) _Generic((x), int: "int", default: "other")
#define CHOOSE(c, a, b) __builtin_choose_expr(c, a, b)
