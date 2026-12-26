#pragma once

#define DEF(n, v) int n = (int)(v)
#define ARRN(len, n) int arr_##n[(len)], n = (int)sizeof(arr_##n)
#define DECL(T, n) T n
#define DECLT(n, v) typeof(v) n = (v)
#define TYDEF(n, T) typedef T n
#define EV(n, a, v) enum n { a = 4 } v
#define ENUMV(a, e, v) enum { a = 4 } v = (e)
#define TAGDEF(n) struct n { int x; }
#define TAGDEFS(n) struct n { int x; };
#define TAGV(n, v, T) struct n { T x; } v
#define UNTAGGED(v, T) struct { T x; } v
#define TAGSIZE(n, v, size) struct n { char c[7]; } v; int v##_size = (int)(size)
#define TYSIZE(n, T, v, size) typedef T n; int v = (int)(size)

#define BLOCKUSE(n, e) do { int n = 4; note(e); } while (0)
#define PTRUSE(n, e) do { long n = 1; note(e); } while (0)
#define FORI(i, n) for (int i = 0; i < (n); i++)
#define LOOPUSE(i, n, e) for (int i = 0; i < (n); i++) note(e)
#define INNER_ENUM(a, e) do { enum { a = 6 }; note(e); } while (0)
#define INNER_TYPE(n, e) do { typedef char n; note(e); } while (0)
#define DECLARE_FN(f) int f(void)
#define SQUARE(x) ((x) * (x))
#define PTR(T) T *
#define TYPEOF(x) __typeof__(x)

#define GUARD(l) int *l##_guard = &(l)
#define LENGTH_OF(a) unsigned long a##_len = sizeof(a) / sizeof((a)[0])
#define COPY(x) __typeof__(x) x##_copy = (x)
#define LET(n, v, m, e) int n = (v), m = (e)
#define EACH(p, head, e) for (struct link *p = (head); p != 0; p = p->next) { e; }
#define MAKE(T, n) T n = { .value = 1 }; T *n##_ptr = &n
#define NEW(T, p) T *p = (T *)&(T){ 0 }
#define FN_POINTER(R, n, A) R (*n)(A) = 0
#define BUFFER_AND(n, l, e) long n[4] = { 1 }; int l = (e)
#define EACH_BOTH(T, p, a, b, e, g) do { for (T *p = (a); p; p = 0) { e; } for (T *p = (b); p; p = 0) { g; } } while (0)
#define FOR_ARRAY(p, a, e) for (typeof(&(a)[0]) p = (a); p < (a) + sizeof(a) / sizeof((a)[0]); p++) { e; }
#define STEPS(i, n, e) for (int i = 0; i < (n) * 2 - 1; i++) { e; }

struct link { int value; struct link *next; };
struct pt { int x; };
enum { hdr = 9 };
typedef char num;

void note(int v);
