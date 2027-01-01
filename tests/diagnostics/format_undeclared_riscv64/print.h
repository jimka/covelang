#include <stdarg.h>
int vprintf(const char *format, va_list args);
int vsnprintf(char *buffer, unsigned long size, const char *format, va_list args);
typedef void *c_handle;
