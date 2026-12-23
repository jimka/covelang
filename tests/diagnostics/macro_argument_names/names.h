// Function-like macros a macro call's argument may name or call, two functions a macro hides, and members macros
// replace.
#define TWICE(x) ((x) * 2)
#define APPLY(f, x) f(x)
#define ID(x) x

static inline int use(int x) {
    return x;
}

static inline int halve(int x) {
    return x / 2;
}

#define halve(x) ((x) / 2)

#define FWD(f, x) APPLY(f, x)
#define BOTH(f) (f(1) + sizeof f)
#define CALL3(f) f(3)
#define DROP(x) 0
#define AP2(f, g) f(g(1))
#define JOIN(f, a) f a
#define PAREN3 (3)
#define SELF(c) (0 ? SELF(c) : (c))
#define DROPN(x) 0
#define TWO(f, a) f a + f
#define SUM3(a, b, c) ((a) + (b) + (c))
#define LP (
#define CAT(a, b) a##b
#define twin(x) ((x) + 1)
#define NONE(x)
#define J2(f, a) f a NONE

static inline int choose_impl(int a) {
    return a;
}

#define choose(a) choose_impl(a)
#define PX(f) (CAT(MY, f) + f(1))
#define MYTWICE 5
#define FA(f, a) ((void)(a), f a)
#define AT(f, x) (f(x) + __LINE__)
#define CNT(f, x) (f(x) + __COUNTER__)
#define G0() APPLY
#define SELFC(x) SELFC(x)
#define SIZED(f, s, x) (sizeof(s) + f(x))
#define SAID(f, x) (sizeof("__cove_called__ __cove_name_0__") + f(x))
#define CAT2(a, b) CAT(a, b)
#define PICK_1(f) f(1)
#define SEL(f) CAT2(PICK_, __LINE__)(f)

struct pt { int v[2]; };
#define at(i) v[i]
struct ops { int (*twice)(int); int (*isdig)(int); };
#define twice(x) ((x) * 2)
#define isdig(a) (0 ? isdig(a) : (a))
struct selfs { int (*SELFT)(int); };
#define SELFT(x) SELFT(x)
