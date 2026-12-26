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

struct pt { int x; };
enum { hdr = 9 };
typedef char num;

void note(int v);

#define TWICE(n, v) int a = (int)(v), n = (int)(v)
#define ENUML(a, k) enum { a = (k) }
#define DECLP(T, p) T p = 0
#define TAGDEFT(n, T) struct n { T x; }
#define DECLREAD(n, v) int n = *(const volatile typeof(v) *)&(v)
#define ENUMR(a, l, e) enum { a = 4 }; int l = (e)
#define STACK(n, cap) enum { n##_cap = (cap) }; long n[n##_cap] = { 0 }
#define SIZED(U, n) struct n##_s { U x; }; char n[sizeof(struct n##_s)]
