// Asks need.h for need_x, whose declaration uses lower.h's lower_t.
typedef int lower_t;
#define NEED_X
#include "need.h"
int lower_value(void);
