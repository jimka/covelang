#include <stdio.h>
#include <string.h>

#define TWICE(x) ((x) * 2)
#define SHOW(f, s, x) (puts(s), f(x))
#define SIZED(f, s, x) (strlen(s) * 10 + f(x))
#define LEN(s) strlen(s)
#define SAID(f, x) (puts("__cove_called__ __cove_name_0__"), f(x))
#define CAT(a, b) a##b
#define CAT2(a, b) CAT(a, b)
#define PICK_12(f) f(13)
#define SEL(f) CAT2(PICK_, __LINE__)(f)
