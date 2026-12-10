// Entered once per #include with the parts its includer asks for, as clang's stddef.h is with __need_ macros, so it has
// no include guard: lower.h asks for every part, own.h for part A only.
#if !defined(NEED_A) && !defined(NEED_B)
#define NEED_A
#define NEED_B
#endif

#ifdef NEED_A
#include "need_a.h"
#endif

#ifdef NEED_B
#include "need_b.h"
#endif

#undef NEED_A
#undef NEED_B
