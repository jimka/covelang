#ifndef VA_H
#define VA_H
/* AArch64's __builtin_va_list is clang's own struct __va_list, which this header reaches first through typeof */
typedef typeof(*(__builtin_va_list *)0) va_t;
#endif
