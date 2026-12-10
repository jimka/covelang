// Repeats lower.h's cursor_p under its own test of CURSOR_P_DEFINED: read alone, cursor_p points to an incomplete
// struct cursor, so a module that uses its members relies on lower.h.
#ifndef CURSOR_P_DEFINED
#define CURSOR_P_DEFINED
typedef struct cursor *cursor_p;
#endif
cursor_p cursor_get(void);
