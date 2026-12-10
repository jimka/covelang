// Needs stdio.h included first, and includes stddef.h and stdarg.h, which expand stdio.h's __need_ macros only in the
// entries stdio.h opened: it tests no macro of another header, so it is not read alone.
#include <stddef.h>
#include <stdarg.h>
void log_to(FILE *f, size_t n, va_list rest);
