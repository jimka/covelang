// Object-like macros for the c_header_macros test: one that is an expression has the type of its expansion (spec 2.4).
#ifndef CONSTS_H
#define CONSTS_H

#include "more.h"

struct Point {
    int x;
};

extern struct Point origin;
int shadowed(void);

#define C_INT 42
#define C_FLOAT 1.5f
#define C_ULONG ((unsigned long)7)
#define C_STR "hello"
#define C_SUM (C_INT + 1)     // uses another macro
#define shadowed 2.5          // hides the function of the same name
#define C_PAREN_STR ("x")
#define C_VAR origin          // not a constant, typed all the same
#define C_ADDR (&origin)      // a pointer
#define C_NULL ((void *)0)    // NULL's expansion
#define C_TYPE unsigned long  // not an expression: no Cove type
#define C_CALL(x) (x)         // function-like: typed by its expansion of each call

#endif
