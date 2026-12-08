// Repeats lower.h's handle_t under its own test of HANDLE_T_DEFINED, but struct handle is complete only through
// lower.h: read alone, handle_t names an incomplete type, so a module that uses its members relies on lower.h.
#ifndef HANDLE_T_DEFINED
#define HANDLE_T_DEFINED
typedef struct handle handle_t;
#endif
int handle_id(const handle_t *h);
