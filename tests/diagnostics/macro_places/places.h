#ifndef PLACES_H
#define PLACES_H
extern int five;
#define A (B + 1)
#define OPEN (
#define LATER 3
#define LIM 8
#define foo(x) (x)
struct P {
    int bar;
};
#define F(a) (a)
#pragma push_macro("F")
#undef F
#define F(a, b) (a + b)
#pragma pop_macro("F")
#define V 1
#pragma push_macro("V")
#undef V
#define V 2
#pragma pop_macro("V")
#endif
