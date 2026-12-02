#ifndef VECS_H
#define VECS_H
#define QVEC(T) struct qvec_##T
#define DECLARE_COUNT(name) int name = 0
struct qvec_int { int n; };
#endif
