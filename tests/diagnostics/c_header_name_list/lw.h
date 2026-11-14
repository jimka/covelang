// A C header for the c_header_name_list test: names reserved for the implementation, three of which low.cove lists.
#ifndef LW_H
#define LW_H

#include "lw_sub.h"

typedef struct LwPt {
    int x;
} LwPt;

typedef int __lw_word;    // listed: a type name in low.cove and in its importers
LwPt *__lw_get(void);     // listed: typed
LwPt *__lw_hidden(void);  // not listed: hidden, passed to C when used
#define __LW_MAX 7        // listed: a macro, reachable as low::__LW_MAX

#endif
