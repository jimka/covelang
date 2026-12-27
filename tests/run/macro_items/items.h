struct pt { int x; int y; };
#define MANY 1, 2, 3
#define ONE 1
#define SUM 1 + 2
#define EMPTY
#define LAST (void)0, 3
#define TWICE(x) x, x
#define ID(x) x
#define ROW 1, "abc"
#define PT(a) { a, a }
#define PTS { 1, 2 }, { 3, 4 }
#define AT5 [5] = 1
#define TRAIL 1, 2,
#define VERSION "1.2"
#define NAMES "a", "b"
#define ENTRY(f) { #f, f }
#define ITEM(n, p) { n, p }
#define TWO_CALLS twice(1), 2
#define CALL twice(4)
#define NEXT (BLK + 1)
#define TWO_NEXT BLK, BLK + 1
#define SIZE_OF(T) ((int)sizeof(T))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CALLBACK on_event
#define CASTED ((int (*)(int))on_event)
#define PLACED [3] = CALLBACK
#define NO_ITEM EMPTY
#define ALIGNED_AT(x) [__alignof__(x)] = 1
#define ALIGNMENT(x) __alignof__(x)
#define ADDRESS_X &origin.x
#define SECOND_POINT &origins[1].y
