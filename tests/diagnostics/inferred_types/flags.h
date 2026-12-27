struct flags { unsigned on : 1; int whole; };
static struct flags shared = {1, 7};
#define WHOLE shared.whole
#define DROP(x) 1
#define INNER(x) ({ int again = 2; (x); })
#define INNER_OF(i, x) ({ int i = 2; (x); })
#define MEMBER(m) shared.m
