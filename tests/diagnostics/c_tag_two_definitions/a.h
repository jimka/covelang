// The first definition of struct node; b.h defines it again under the same include guard, so main, whose C file reads
// both headers, reads this one.
#ifndef NODE_H
#define NODE_H

struct node {
    int x;
};

#endif
