#include <unistd.h>

struct pt { int x; int y; };
enum { SHADOWED = 100 };
#define SPACE(x) ((x) + 4)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define DROP(x) 8
#define TWICE_N (2 * N)
#define PLUS_SHADOWED(x) ((x) + SHADOWED)
#define PT_INIT { 1, 2 }
#define PT_ZERO {}
#define PT_LOCAL { n, 7 }
#define PAIR(a, b) { (a), (b) }
#define THREE { 1, 2, 3 }
static const int k = 5;
static const long wide = 6;
#define K k
#define K2 (k * 2)
#define WIDE wide
#define KSPACE(x) ((x) + k)
#define RATE 2.5
#define HALF(x) ((x) * 0.5)
#define TEXT2(x) #x
#define TEXT(x) TEXT2(x)
#define FROM_LINE(x) (__LINE__ + (x))
#define FROM_TEXT(x) (sizeof(TEXT(__LINE__)) + (x))
#define FROM_NAME(x) (sizeof(__func__) + (x))
#define FROM_ALIGN(x) __alignof__(x)
typedef int AlignedInt __attribute__((aligned(16)));
#define ALIGN_ROOM(T) (_Alignof(T) + k)
#define INNER_ROOM(T) (__builtin_offsetof(struct { char c; T m; }, m) + k)
#define LOCAL_ROOM(x) (N + (x) + k)
#define TYPED_ROOM(x) (__builtin_offsetof(struct { char c; __typeof__(x) m; }, m) + k)
#define LINE_ROOM (__LINE__ + k)
#define NAME_ROOM (sizeof(__func__) + k)
#define TEXT_ROOM(x) (sizeof(#x) + (x) + k)
#define TEXT_AND(x) (sizeof(#x) + (x))
#define PT_ROOM (__builtin_offsetof(struct pt, y) + k)
#define FRESH_ROOM (k + __COUNTER__ * 10)
#define TAGGED_ROOM(T) (__builtin_offsetof(struct tagged_##T { char c; T m; }, m) + k)
#define CHOSEN(x) __builtin_choose_expr(__builtin_constant_p(x), k, 8)
#define CHECKED(T) (8 / (8 - sizeof(T)) + k)
enum { LIMIT = 4, hidden = 7 };
struct ops { int (*close)(int); int flags; };
#define DESIGNATED(a, b) { .x = (a), .y = b }
#define HANDLERS(f) { .close = f, .flags = 3 }
#define OFFSET_OF(T, m) { .x = __builtin_offsetof(T, m) }
#define WITHIN(list) { [0] = list }
#define ITEMS(...) { .y = 1, __VA_ARGS__ }
#define OPERATE(op, a, b) { .x = (a) op (b), .y = 0 }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-empty-struct"
struct none {};
#pragma clang diagnostic pop
#define SIZE_AND(T, b) { .x = sizeof(T), .y = b }
#define HIDDEN hidden
#define LINE_ALONE (__LINE__ + 1)
