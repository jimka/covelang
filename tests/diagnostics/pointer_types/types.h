#ifndef TYPES_H
#define TYPES_H

#define ID(x) (x)
#define DROP(x) 0
#define OR_NIL(x) (x ? nullptr : nullptr)
#define SUM 1 + 2
#define SET(a, b) a = b
#define DOUBLED(x, n) ((x), n * 2)
#define PICK(c, x) (c ? x : nullptr)
#define MEMBER(x) (x)->n
#define LOOSE 1 ? 0 : 1
#define EITHER(x) (x ? names : names)
#define ANY_OF(x) (x ? any : any)
#define LENGTH(s) length(s)
#define FIRST(s) first(s)

// Which turns off nothing that Cove reports.
#pragma clang diagnostic ignored "-Wincompatible-pointer-types"
#pragma clang diagnostic ignored "-Wcompare-distinct-pointer-types"

typedef void (*handler)(int);

static inline int length(const unsigned char *s) { return s != 0; }
static inline int first(int *s) { return s != 0; }
struct fwd;

void none();
void forward(struct fwd *p);

typedef union { int *ints; long *longs; } either __attribute__((transparent_union));
static inline void take(either e) { (void)e; }

#endif
