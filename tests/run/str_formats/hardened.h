#include <stdarg.h>
#include <stdio.h>

/* As glibc's printf with _FORTIFY_SOURCE: a macro of the function's name calls one without a format attribute. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
static inline int hardened_checked(int level, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int written = vprintf(format, args);
    va_end(args);
    return level + written;
}
#pragma clang diagnostic pop

int hardened(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define hardened(...) hardened_checked(1, __VA_ARGS__)

struct bits {
    unsigned long wide : 40;
};
