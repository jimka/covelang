#ifndef LOOPS_H
#define LOOPS_H

#include <sys/queue.h>

#define FORI(i, n) for (int i = 0; i < (n); i++)
#define WHILEP(p) while ((p) != 0)
#define FORB(i, n) \
    int i##_e = (n); \
    for (int i = 0; i < i##_e; i++)
#define EACH_IF(i, n) \
    for (int i = 0; i < (n); i++) \
        if (i % 2 == 1)
#define EACH_UNLESS(i, n) \
    for (int i = 0; i < (n); i++) \
        if (i % 2 == 1) { \
        } else
#define GRID(x, y) \
    for (int x = 0; x < 3; x++) \
        for (int y = 0; y < 3; y++)
#define EACH(item, list) for (__typeof__((list)->first) item = (list)->first; item != 0; item = item->next)
#define POINTER_ONCE(T, p, value) for (T *p = (value); p != 0; p = 0)
#define ONCE(name, value) for (struct name { int v; } name = {value}; name.v != 0; name.v = 0)

struct link {
    int value;
    struct link *next;
};

struct chain {
    struct link *first;
};

struct node {
    int value;
    LIST_ENTRY(node) link;
    TAILQ_ENTRY(node) queued;
};

LIST_HEAD(node_list, node);
TAILQ_HEAD(node_queue, node);

#endif
