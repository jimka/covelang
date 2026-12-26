#ifndef NAMES_H
#define NAMES_H
typedef int num;
enum level { LOW = 1 };
extern int limit;
extern int counter;
int fn(int x);
#define TWICE(x) ((x) * 2)
#define ID(x) (x)
#define SIZE(T) sizeof(T)
#define VIA(x) (limit + (x))
#define STR(x) #x
#define DECLARE_COUNTER(name) int name = 0
#define DECLARE_INIT(name, v) int name = (v)
#define DECLARE_READ(name, v) __typeof__(v) name = *(const volatile __typeof__(v) *)&(v)
#define DECLARE_AFTER(v, name) int first = (v), name = 1
#endif
