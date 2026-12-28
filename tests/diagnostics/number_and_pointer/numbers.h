#ifndef NUMBERS_H
#define NUMBERS_H

#define NUM 5
#define ZERO 0
#define DROP(x) 0
#define ID(x) x

enum level { LOW, HIGH };

static inline int c_takes(int *p) { return p == 0; }

#endif
