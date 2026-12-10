// Repeats lower.h's cont_t under a test on a continued #if line, its only test of another header's macro.
#if !defined(CONT_ONLY) && \
    !defined(CONT_DEFINED)
#define CONT_DEFINED
typedef long cont_t;
#endif
