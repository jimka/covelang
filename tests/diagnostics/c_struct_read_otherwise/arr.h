#pragma once

// Each struct but the last ones is another one after cfg.h, which low.cove imports.
#ifndef real
#define real int
#endif
#ifdef PACKED
#pragma pack(push, 1)
#endif
struct packed { char tag; long at; };
#ifdef PACKED
#pragma pack(pop)
#endif
struct arr {
#ifdef BIG
    int pre;
#endif
    int a;
};
typedef struct { real r; } cell;
struct outer { cell in; int n; };
struct bits {
    unsigned low : 3;
#ifdef BIG
    unsigned high : 4;
#else
    unsigned high : 5;
#endif
};
enum mode {
    OFF,
#ifdef BIG
    IDLE,
#endif
    ON
};
struct passed {
#ifdef BIG
    int pre;
#endif
    int a;
};
struct buffer {
    int n;
#ifndef BIG
    int more[100];
#endif
};
struct event {
    union {
        real at;
        int raw;
    };
};
// These read alike all the same, as a member only has another name or points to another type, and an enum has one name
// more.
struct renamed {
#ifdef BIG
    int __n;
    const char *next;
#else
    int n;
    char *next;
#endif
};
enum level {
    LOW,
    HIGH,
#ifdef BIG
    TOP
#endif
};
struct chain { struct arr *first; };
struct same { int n; struct arr *next; struct { int x; } in; };
