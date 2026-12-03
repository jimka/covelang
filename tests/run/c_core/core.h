#define SQUARE(x) ((x) * (x))
#define TYPE_NAME(x) _Generic((x), int: "int", double: "double", default: "other")
