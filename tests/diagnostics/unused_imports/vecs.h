#ifndef VECS_H
#define VECS_H
struct vecs_int { int n; };
#define VECS(T) struct vecs_##T
#define VECS_DECLARE(T, name) struct vecs_##T name = { 0 }
#define VECS_EMPTY(T) ((struct vecs_##T){ 0 })
#endif
