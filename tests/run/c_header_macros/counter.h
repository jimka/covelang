// A C header for the c_header_macros run test: an object-like macro that expands to a pointer.
#ifndef COUNTER_H
#define COUNTER_H

struct Counter {
    int hits;
};

static inline struct Counter *counter_get(void) {
    static struct Counter counter = { 3 };

    return &counter;
}

#define COUNTER (counter_get())  // a call, not a constant: typed struct Counter *

#endif
