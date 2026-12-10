// Asks need.h for need_x after lower.h did, so need.h's later entry, the one this header opens, declares need_x with
// lower.h's lower_t: this header relies on lower.h.
#define NEED_X
#include "need.h"
int later_value(void);
