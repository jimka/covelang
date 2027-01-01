#include <stdarg.h>
#include <stdio.h>
int log_checked(const char *format, va_list args) __attribute__((format(printf, 1, 0)));
int log_plain(const char *format, va_list args);
int next_int(va_list *args);
#define FIRST_INT(list) va_arg(list, int)
#define TAKE_INT(into, list) ((into) = va_arg(list, int))
#define ARGS_INT() va_arg(args, int)
#define NEXT(pointer) ((pointer)++)
#define FORMAT_SET (format != 0)
#define READS(kind, list) va_##kind(list, int)
#define APPLY(macro, list) macro(list, int)
#define BEGIN(list, last) va_start(list, last)
#define END(list) va_end(list)
#define FIRST(last) ({ va_list l_; va_start(l_, last); int first_ = va_arg(l_, int); va_end(l_); first_; })
