typedef int number;
typedef int row[4];
typedef int handler(int);
struct point { int x; };

#define A_FIRST counts[0]
#define A_BOTH on_a, on_b
#define A_KNOWN __builtin_constant_p(limit)
#define A_SPLIT int before; int totals
#define TABLE counts
#define EVENT on_a
#define LIMIT limit
#define TOTALS totals

#define NUMBER /* a comment */ number
#define ROW row
#define HANDLER handler
#define POINT struct point
#define LONGS unsigned long
#define TEXT const char *
#define FOUR int[4]
#define ALIGNED _Alignas(16) int
#define MARKED int __attribute__((unused))
#define OLD [[maybe_unused]] int
#define SAME typeof((short)0)
#define SHARED _Atomic int
#define WIDE __extension__ long long
#define KEPT static int
#define SIZED int __attribute__((mode(DI)))
#define PAIR struct { int a; int b; }
#define DIGRAPHS struct <% int a; int b; %>
#define KIND enum { KIND_A = 4 }
#define OWN struct own { int q; }
#define OWN_REF struct own
#define type int
