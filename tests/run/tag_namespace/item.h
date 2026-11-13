// A C header for the tag_namespace test: a function that shares its name with a struct tag, as POSIX `stat` does.
#ifndef ITEM_H
#define ITEM_H

struct item {
    int n;
};

static inline int item(struct item *p) {
    p->n *= 2;

    return p->n;
}

#endif
