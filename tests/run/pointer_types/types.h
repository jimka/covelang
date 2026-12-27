#ifndef TYPES_H
#define TYPES_H

#define ID(x) (x)
#define DROP(x) 0
#define OR_NIL(x) (x ? nullptr : nullptr)

typedef void (*handler)(int);
enum level { LOW, HIGH };
struct fwd;

_Noreturn static inline void die(int status) { while (status || 1) {} }
static inline struct fwd *opaque(void) { return 0; }
static inline int is_null(struct fwd *p) { return p == 0; }

#endif
