// A public file that low.h includes, for the module_c_visibility test: with strict visibility low.h does not make its
// names visible.
#ifndef LOW_PART_H
#define LOW_PART_H

struct part_s { int p; };
int part_value(void);

#endif
