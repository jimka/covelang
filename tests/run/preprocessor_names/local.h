#ifndef LOCAL_H
#define LOCAL_H

typedef struct {
    int n;
} local_t;

static inline int local_get(const local_t *l) {
    return l->n;
}

#define LIMIT 3
#define u8 unsigned char

#endif
