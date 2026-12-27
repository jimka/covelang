struct pt { int x; int y; };
#define MANY 1, 2, 3
#define PAIR 1, 2
#define ENTRY(x) { #x, x }
#define TWICE(x) x, x
#define PT(a) { a, a }
#define VERSION "1.2"
#define CALLS twice(1), 2
