#ifndef RECORD_H
#define RECORD_H

struct record { int a; };
enum mark { MARK };

// Another meaning than in macros.h, which the generics of elsewhere.cove have.
#undef LOOKED_AT
#define LOOKED_AT(x, y) ((void)(x), (void)(y))

#endif
