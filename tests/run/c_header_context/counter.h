// A C header for the c_header_context test that, like jpeglib.h, needs <stdio.h> included before it.
typedef struct Counter {
    FILE *out;
    int count;
} Counter;

static inline int counter_put(Counter *counter, char c) {
    counter->count++;

    return fputc(c, counter->out);
}
