// The c_tag_definitions tests' first definition of struct node. b.h defines it again under the same include guard, so
// a module that imports both, as main does, reads this one, and a module that imports b.h alone reads b.h's.
#ifndef NODE_H
#define NODE_H

struct node {
    int x;
};

typedef struct db db;

#endif
