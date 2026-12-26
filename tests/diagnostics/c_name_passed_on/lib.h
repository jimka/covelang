#pragma once
#include <stddef.h>
#ifdef CFG
#define MAX 2
typedef long W;
enum { STEP = 20 };
#define SPACED (1+2)
extern const int table[4];
enum { SELF = 20 };
enum { WRAPPED = 20 };
enum { limit = 20 };
extern long timer;
#define KIND long
#define TIMES(n) ((n) * 3)
#define SPACES(n) ((n)+zero)
#define MODE 2
#define FOUR (1 << 2)
#define max(a, b) ((a) > (b) ? (a) : (b))
#else
#define MAX 1
typedef int W;
enum { STEP = 10 };
#define SPACED (1 + 2)
extern const int table[];
enum { SELF = 10 };
enum { WRAPPED = 10 };
enum { limit = 10 };
extern int timer;
typedef int KIND;
#define TIMES(n) ((n) * 2)
#define SPACES(n) ((n) + zero)
#define FOUR 4
#define max(a, b) ((b) > (a) ? (b) : (a))
#endif
#define BUFFER (4 * MAX)
#define ROUND(n) ((n) / BUFFER)
#define WIDTH W
#define NEXT (STEP + 1)
#define SELF SELF
#define AFTER (SELF + 1)
#define KIND_SIZE sizeof(KIND)
#define WRAPPED (WRAPPED)
struct timer {
    int limit;
};
#define TIMER_SIZE sizeof(struct timer)
#define VALID(t) ((t).limit <= limit)
struct Range {
    int max;
};
#define RANGE_MAX(r) ((r).max)
#define LARGER(a) (max(a, 1))
#define PASTED (ST ## EP)
#define PASTE(a, b) a ## b
#define HERE (__LINE__ + 0 * sizeof(int))
extern const int zero;
#define PASTED_SPACES(n) PASTE(SPA, CES)(n)
#define TEXT(x) #x
#define TEXT_OF(x) TEXT(x)
#define MODE_TEXT TEXT_OF(MODE)
#define MODE_VALUE (MODE + 1)
#define PLUS_MODE(n) ((n) + MODE)
#define PASTED_ARGUMENTS PASTE(ST, EP)
#define PASTED_LARGER(a) (ma ## x(a, 1))
#define APPLY(f) f(1)
#define APPLIED APPLY(TIMES)
#define FIVE (FOUR + 1)
#define LIMIT_OFFSET offsetof(struct timer, limit)
#define THIRD_TIMER ((struct timer){ .limit = 3 })
#define OWN_LOCAL ({ int limit = 3; limit; })
#define OWN_LOCAL_OF(n) ({ int limit = (n); limit; })
