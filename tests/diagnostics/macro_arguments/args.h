#ifndef ARGS_H
#define ARGS_H
#include <stddef.h>
#include <stdarg.h>
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define NONE() 0
#define OPT(x) (0 x)
#define AT_LEAST_TWO(a, b, ...) ((a) + (b))
#define MAYBE(x, ...) pick(x __VA_OPT__(,) __VA_ARGS__)
#define GETF(s, f) ((s).f)
#define CONTAINER(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define DECLARE(n) int n = 0
#define NAME(x) #x
#define CAST(T, x) ((T)x)
#define FWD(...) show(__VA_ARGS__)
#define SPLIT(a, b) ((a) + sizeof #b)
struct pair_c { int a; int b; };
static inline int show(struct pair_c p) { return p.a; }
static inline int pick(int x, ...) { return x; }
#endif
