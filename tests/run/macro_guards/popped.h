#ifndef POPPED_H
#define POPPED_H
#define V 1
#pragma push_macro("V")
#undef V
#define V 2
#pragma pop_macro("V")
#endif
