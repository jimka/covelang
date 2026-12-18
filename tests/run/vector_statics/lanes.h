// A C header for the vector_statics test: a vector typedef in gcc's attribute form.
#ifndef LANES_H
#define LANES_H

typedef float lanes4 __attribute__((vector_size(16)));

#endif
