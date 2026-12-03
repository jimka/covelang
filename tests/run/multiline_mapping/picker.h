// A C header for the multiline_mapping run test: a struct whose function-pointer member a function-like macro of the
// same name replaces, so that a call through the member is a macro call.
#ifndef PICKER_H
#define PICKER_H

struct Picker {
    int (*pick)(int);
};

static inline int picker_same(int value) {
    return value;
}

#define pick(x) pick(x)  // expands to itself, so the C stays a call through the member

#endif
#define SAME(x) (x)
#define CALL SAME
