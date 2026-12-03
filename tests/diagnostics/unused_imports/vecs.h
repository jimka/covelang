#ifndef VECS_H
#define VECS_H
struct vecs_int { int n; };
#define VECS(T) struct vecs_##T
#define VECS_DECLARE(T, name) struct vecs_##T name = { 0 }
#define VECS_EMPTY(T) ((struct vecs_##T){ 0 })
#define VECS_TOTAL() counts_total()
#define VECS_FIRST(p) ((p)[0])
#define VECS_AT(T) ((struct vecs_int *)(unsigned T)0)
#endif
